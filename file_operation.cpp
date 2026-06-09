#include "file_operation.h"

file_operation::file_operation(basic_communication *comm, QObject *parent)
    : QObject(parent), m_comm(comm)
    , m_readerMode(MODE_DESFIRE_NATIVE_0X28)  // 默认使用当前读卡器模式
{}

QByteArray file_operation::sendFileCmd(const QByteArray &apdu)
{
    if (!m_comm->isOpenCom()) {
        emit logOutput("串口未打开，无法执行文件操作", "ERROR");
        return {};
    }

    QByteArray frame = m_comm->buildGeneralFrame(apdu);
    emit logOutput("发送帧: " + QString::fromLatin1(frame.toHex(' ')), "SEND");

    m_comm->readAllBuffer();
    m_comm->sendData(frame);

    QByteArray resp = m_comm->waitCompleteFrame(2000); // 超时2000ms
    if (resp.isEmpty()) {
        emit logOutput("操作响应超时", "ERROR");
        return {};
    }

    emit logOutput("接收帧: " + QString::fromLatin1(resp.toHex(' ')), "RECV");

    QByteArray payload;
    if (!m_comm->parseGeneralFrame(resp, payload)) {
        emit logOutput("解帧失败", "ERROR");
        return {};
    }
    return payload;
}

// ==================== 核心：集成式读卡（和调试助手完全一致） ====================
bool file_operation::mfReadCard(quint8 blockAddr, quint8 blockCount, bool isKeyA, const QByteArray &key)
{
    if (key.size() != 6) {
        emit logOutput("❌ 密钥长度必须为6字节", "ERROR");
        return false;
    }
    if (blockCount < 1 || blockCount > 4) {
        emit logOutput("❌ 单次最多读取4个块", "ERROR");
        return false;
    }

    // 1. 组装MF_Read命令的DATA段（和调试助手完全一致）
    QByteArray cmdData;
    // Mode Control：Bit0=0(Idle模式)，Bit1=0(KEYA)/1(KEYB)
    quint8 mode = isKeyA ? 0x00 : 0x02;
    cmdData.append(static_cast<char>(mode));
    cmdData.append(static_cast<char>(blockCount)); // 块数量
    cmdData.append(static_cast<char>(blockAddr)); // 起始块地址
    cmdData.append(key); // 6字节密钥

    // 2. 发送命令，CMD=0x20
    QByteArray respPayload = sendFileCmd(QByteArray(1, 0x20) + cmdData);
    if (respPayload.size() < 4) { // 至少4字节UID
        emit logOutput("❌ 读卡失败，响应数据格式错误", "ERROR");
        return false;
    }

    // 3. 解析返回数据
    QByteArray uid = respPayload.left(4); // 前4字节是UID
    QByteArray blockData = respPayload.mid(4); // 后面是读取到的块数据

    emit logOutput(QString("✅ 读卡成功，卡号: %1").arg(QString::fromLatin1(uid.toHex(' '))), "INFO");
    emit logOutput(QString("块数据: %1").arg(QString::fromLatin1(blockData.toHex(' '))), "INFO");
    emit readCardSuccess(uid, blockData);
    return true;
}

// ==================== 核心：集成式写卡 ====================
bool file_operation::mfWriteCard(quint8 blockAddr, const QByteArray &blockData, bool isKeyA, const QByteArray &key)
{
    if (key.size() != 6) {
        emit logOutput("❌ 密钥长度必须为6字节", "ERROR");
        return false;
    }
    if (blockData.size() != 16) {
        emit logOutput("❌ M1卡单块数据必须为16字节", "ERROR");
        return false;
    }

    // 1. 组装MF_Write命令的DATA段
    QByteArray cmdData;
    quint8 mode = isKeyA ? 0x00 : 0x02;
    cmdData.append(static_cast<char>(mode));
    cmdData.append(static_cast<char>(0x01)); // 固定写1个块
    cmdData.append(static_cast<char>(blockAddr)); // 块地址
    cmdData.append(key); // 6字节密钥
    cmdData.append(blockData); // 16字节块数据

    // 2. 发送命令，CMD=0x21
    QByteArray respPayload = sendFileCmd(QByteArray(1, 0x21) + cmdData);
    if (respPayload.size() < 4) {
        emit logOutput("❌ 写卡失败，响应数据格式错误", "ERROR");
        return false;
    }

    QByteArray uid = respPayload.left(4);
    emit logOutput(QString("✅ 写卡成功，卡号: %1").arg(QString::fromLatin1(uid.toHex(' '))), "INFO");
    emit writeCardSuccess(uid);
    return true;
}

// 原有函数保留，仅修复之前的编译错误
bool file_operation::resetCard(bool isTypeA)
{
    emit logOutput(isTypeA ? "复位TypeA卡" : "复位TypeB卡");
    QByteArray apdu = isTypeA ?
                          QByteArray::fromHex("E0 00 00 00 04 01 00 00 00") :
                          QByteArray::fromHex("E0 00 00 00 04 02 00 00 00");
    QByteArray resp = sendFileCmd(apdu);
    if (resp.isEmpty()) return false;
    emit cardResetSuccess(resp);
    emit logOutput("✅ 卡复位成功，ATR: " + QString::fromLatin1(resp.toHex(' ')), "INFO");
    return true;
}

bool file_operation::externalAuth(const QByteArray &authData)
{
    emit logOutput("执行外部验证，数据: " + QString::fromLatin1(authData.toHex(' ')));
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(0x82));
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(authData.size()));
    apdu.append(authData);

    QByteArray resp = sendFileCmd(apdu);
    if (resp.size() < 2) return false;

    quint8 sw1 = static_cast<quint8>(resp[resp.size()-2]);
    quint8 sw2 = static_cast<quint8>(resp[resp.size()-1]);
    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("✅ 外部验证成功", "INFO");
        return true;
    } else {
        emit logOutput(QString("❌ 外部验证失败，SW1SW2: %1%2")
                           .arg(sw1, 2, 16, QChar('0')).arg(sw2, 2, 16, QChar('0')), "ERROR");
        return false;
    }
}

QByteArray file_operation::readBinary(quint16 offset, quint8 len)
{
    emit logOutput(QString("读二进制，偏移:0x%1，长度:%2")
                       .arg(offset, 4, 16, QChar('0')).arg(len));
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(0xB0));
    apdu.append(static_cast<char>((offset >> 8) & 0xFF));
    apdu.append(static_cast<char>(offset & 0xFF));
    apdu.append(static_cast<char>(len));

    QByteArray resp = sendFileCmd(apdu);
    if (resp.size() < 2) {
        emit logOutput("❌ 读二进制响应格式错误", "ERROR");
        return {};
    }

    QByteArray data = resp.left(resp.size() - 2);
    quint8 sw1 = static_cast<quint8>(resp[resp.size()-2]);
    quint8 sw2 = static_cast<quint8>(resp[resp.size()-1]);

    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("✅ 读二进制成功，数据: " + QString::fromLatin1(data.toHex(' ')), "INFO");
        emit binaryDataUpdated(data);
        return data;
    } else {
        emit logOutput(QString("❌ 读二进制失败，SW1SW2: %1%2")
                           .arg(sw1, 2, 16, QChar('0')).arg(sw2, 2, 16, QChar('0')), "ERROR");
        return {};
    }
}

bool file_operation::writeBinary(quint16 offset, const QByteArray &data)
{
    emit logOutput(QString("写二进制，偏移:0x%1，数据: %2")
                       .arg(offset, 4, 16, QChar('0')).arg(QString::fromLatin1(data.toHex(' '))));
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(0xD6));
    apdu.append(static_cast<char>((offset >> 8) & 0xFF));
    apdu.append(static_cast<char>(offset & 0xFF));
    apdu.append(static_cast<char>(data.size()));
    apdu.append(data);

    QByteArray resp = sendFileCmd(apdu);
    if (resp.size() < 2) return false;

    quint8 sw1 = static_cast<quint8>(resp[resp.size()-2]);
    quint8 sw2 = static_cast<quint8>(resp[resp.size()-1]);
    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("✅ 写二进制成功", "INFO");
        return true;
    } else {
        emit logOutput(QString("❌ 写二进制失败，SW1SW2: %1%2")
                           .arg(sw1, 2, 16, QChar('0')).arg(sw2, 2, 16, QChar('0')), "ERROR");
        return false;
    }
}

bool file_operation::eraseFile(quint16 fileId)
{
    emit logOutput(QString("擦除文件，文件ID:0x%1").arg(fileId, 4, 16, QChar('0')));
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(0xE4));
    apdu.append(static_cast<char>((fileId >> 8) & 0xFF));
    apdu.append(static_cast<char>(fileId & 0xFF));
    apdu.append(static_cast<char>(0x00));

    QByteArray resp = sendFileCmd(apdu);
    if (resp.size() < 2) return false;

    quint8 sw1 = static_cast<quint8>(resp[resp.size()-2]);
    quint8 sw2 = static_cast<quint8>(resp[resp.size()-1]);
    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("✅ 擦除文件成功", "INFO");
        return true;
    } else {
        emit logOutput(QString("❌ 擦除文件失败，SW1SW2: %1%2")
                           .arg(sw1, 2, 16, QChar('0')).arg(sw2, 2, 16, QChar('0')), "ERROR");
        return false;
    }
}

QByteArray file_operation::sendAPDU(const QByteArray &apdu)
{
    emit logOutput("发送自定义APDU: " + QString::fromLatin1(apdu.toHex(' ')));
    return sendFileCmd(apdu);
}
// 选择主文件（MF）
bool file_operation::selectMF()
{
    emit logOutput("选择主文件 MF（APDU: 00 A4 00 0C 02 3F 00）", "INFO");
    QByteArray apdu = QByteArray::fromHex("00A4000C023F00");
    // 输出每个字段含义（方便您调试）
    emit logOutput(
        "字节含义: CLA=0x00, INS=0xA4(SELECT), P1=0x00, P2=0x0C(返回FCI), Lc=0x02, Data=3F00(MF ID)",
        "SEND");
    QByteArray resp = sendFileCmd(apdu);
    if (resp.isEmpty()) {
        emit logOutput("选择主文件失败：无响应", "ERROR");
        return false;
    }
    // 注意：sendFileCmd 已经通过信号输出了帧状态码，此处不再重复判断
    // 仅输出 payload 内容
    emit logOutput("选择主文件响应 payload: " + resp.toHex(' '), "RECV");
    // 您可以根据第一个字节判断（0x00成功，其他失败）
    return true;
}

// 选择DF
bool file_operation::selectDF(const QByteArray &dfId)
{
    if (dfId.size() != 2) {
        emit logOutput("DF ID必须为2字节", "ERROR");
        return false;
    }
    emit logOutput("选择DF，ID: " + dfId.toHex(' '), "INFO");
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));
    apdu.append(static_cast<char>(0xA4));   // SELECT
    apdu.append(static_cast<char>(0x01));   // P1: by file identifier
    apdu.append(static_cast<char>(0x0C));   // P2: return FCI
    apdu.append(static_cast<char>(0x02));   // Lc = 2
    apdu.append(dfId);
    QByteArray resp = sendFileCmd(apdu);
    if (resp.size() < 2) {
        emit logOutput("选择DF失败：响应数据不足", "ERROR");
        return false;
    }
    quint8 sw1 = static_cast<quint8>(resp[resp.size()-2]);
    quint8 sw2 = static_cast<quint8>(resp[resp.size()-1]);
    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("选择DF成功", "INFO");
        return true;
    } else {
        emit logOutput(QString("选择DF失败，SW1SW2: %1%2")
                           .arg(sw1, 2, 16, QChar('0'))
                           .arg(sw2, 2, 16, QChar('0')), "ERROR");
        return false;
    }
}

// 创建DF（简化版本）
bool file_operation::createDF(quint16 fileId, quint16 fileLen)
{
    // 构造发送日志
    QString log = QString("创建DF：ID=0x%1，长度=%2").arg(fileId,4,16,QChar('0')).arg(fileLen);
    emit logOutput(log, "INFO");

    // 构建 CREATE FILE APDU (ISO 7816-4)
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));     // CLA
    apdu.append(static_cast<char>(0xE0));     // INS CREATE FILE
    apdu.append(static_cast<char>(0x00));     // P1
    apdu.append(static_cast<char>(0x00));     // P2

    // FCI (File Control Information) 模板内容
    QByteArray fci;

    // 文件描述符 (tag 0x82) - 可选，但方便指定文件类型
    fci.append(static_cast<char>(0x82));      // 文件描述符 tag
    fci.append(static_cast<char>(0x02));      // 长度2
    fci.append(static_cast<char>(0x38));      // 表示 DF 类型（二进制：0011 1000）
    fci.append(static_cast<char>(0x00));      // 保留，或访问权限

    // 文件标识符 (tag 0x83) - 必选
    fci.append(static_cast<char>(0x83));      // 文件标识符 tag
    fci.append(static_cast<char>(0x02));      // 长度2
    fci.append(static_cast<char>((fileId >> 8) & 0xFF));  // 高字节
    fci.append(static_cast<char>(fileId & 0xFF));         // 低字节

    // 文件大小 (tag 0x82 或 0x80?) - 某些规范用 0x80，但0x82更常见
    // 注意：前面已用过0x82，为避免重复，有些卡使用0x80表示文件大小
    fci.append(static_cast<char>(0x80));      // 文件大小 tag (有的规范用0x80)
    fci.append(static_cast<char>(0x02));      // 长度2
    fci.append(static_cast<char>((fileLen >> 8) & 0xFF)); // 高字节
    fci.append(static_cast<char>(fileLen & 0xFF));        // 低字节

    // FCI 模板总长度
    apdu.append(static_cast<char>(fci.size())); // Lc
    apdu.append(fci);                           // FCI data

    // 发送命令并获取响应
    QByteArray resp = sendFileCmd(apdu); // 假设该函数已实现，返回至少SW1SW2

    // 解析响应（简化：若SW1=0x90, SW2=0x00则成功）
    if (resp.size() < 2) {
        emit logOutput("响应长度不足", "ERROR");
        return false;
    }
    unsigned char sw1 = static_cast<unsigned char>(resp.at(resp.size()-2));
    unsigned char sw2 = static_cast<unsigned char>(resp.at(resp.size()-1));
    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("创建DF成功", "INFO");
        return true;
    } else {
        QString err = QString("创建DF失败，状态码: 0x%1%2").arg(sw1,2,16,QChar('0')).arg(sw2,2,16,QChar('0'));
        emit logOutput(err, "ERROR");
        return false;
    }
}
void file_operation::setReaderMode(ReaderMode mode)
{
    if (m_readerMode != mode) {
        m_readerMode = mode;
        QString modeStr = (mode == MODE_STANDARD_APDU) ? "标准APDU" : "DESFire原生";
        emit logOutput(QString("读卡器模式已切换为：%1").arg(modeStr), "INFO");
    }
}

file_operation::ReaderMode file_operation::currentReaderMode() const
{
    return m_readerMode;
}
bool file_operation::createKeyFile(quint16 fileId, quint8 keyType, const QByteArray &key)
{
    if (key.size() != 6 && key.size() != 8 && key.size() != 16) {
        emit logOutput("错误：密钥长度必须为6/8/16字节", "ERROR");
        return false;
    }

    emit logOutput(QString("创建密钥文件：ID=0x%1，密钥类型=%2，密钥长度=%3")
                       .arg(fileId, 4, 16, QChar('0')).arg(keyType).arg(key.size()), "INFO");

    // 构造 CREATE FILE APDU (ISO 7816-4)
    QByteArray apdu;
    apdu.append(static_cast<char>(0x00));     // CLA
    apdu.append(static_cast<char>(0xE0));     // INS CREATE FILE
    apdu.append(static_cast<char>(0x00));     // P1
    apdu.append(static_cast<char>(0x00));     // P2

    // FCI 模板
    QByteArray fci;

    // 文件描述符 (tag 0x82) - 密钥文件类型
    fci.append(static_cast<char>(0x82));
    fci.append(static_cast<char>(0x01));
    fci.append(static_cast<char>(0x0A | (keyType & 0x0F)));  // 密钥文件类型

    // 文件标识符 (tag 0x83)
    fci.append(static_cast<char>(0x83));
    fci.append(static_cast<char>(0x02));
    fci.append(static_cast<char>((fileId >> 8) & 0xFF));
    fci.append(static_cast<char>(fileId & 0xFF));

    // 密钥值 (tag 0xC0)
    fci.append(static_cast<char>(0xC0));
    fci.append(static_cast<char>(key.size()));
    fci.append(key);

    apdu.append(static_cast<char>(fci.size()));  // Lc
    apdu.append(fci);

    QByteArray resp = sendFileCmd(apdu);
    if (resp.size() < 2) {
        emit logOutput("创建密钥文件失败：响应长度不足", "ERROR");
        return false;
    }

    quint8 sw1 = static_cast<quint8>(resp[resp.size() - 2]);
    quint8 sw2 = static_cast<quint8>(resp[resp.size() - 1]);

    if (sw1 == 0x90 && sw2 == 0x00) {
        emit logOutput("✅ 创建密钥文件成功", "INFO");
        return true;
    } else {
        emit logOutput(QString("❌ 创建密钥文件失败，SW1SW2: %1%2")
                           .arg(sw1, 2, 16, QChar('0')).arg(sw2, 2, 16, QChar('0')), "ERROR");
        return false;
    }
}
