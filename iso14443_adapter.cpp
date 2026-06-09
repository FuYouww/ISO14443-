#include "iso14443_adapter.h"
#include "cmd_config_manager.h"
#include <QElapsedTimer>
#include <algorithm>

ISO14443Adapter::ISO14443Adapter(basic_communication *comm, QObject *parent)
    : QObject(parent), m_comm(comm) {}

// ========== 标准ISO14443接口实现 ==========

bool ISO14443Adapter::requestA(QByteArray &atqa)
{
    emit protocolStep("REQA (0x26)", QByteArray(1, ISO14443::REQA), QByteArray());

    // 映射到厂商命令：0x25 0x26 0x00（读UID命令，Mode=0x26）
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QByteArray vendorCmd;
    vendorCmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::ReadCardUID))); // 0x25
    vendorCmd.append(static_cast<char>(0x26));  // Mode = REQA
    vendorCmd.append(static_cast<char>(0x00));

    QByteArray payload = sendVendorCmd(vendorCmd, 2000);

    // 构造标准ATQA响应
    if (!payload.isEmpty() && payload.size() >= 4) {
        m_uid = payload.right(4);
        std::reverse(m_uid.begin(), m_uid.end());

        // 模拟ATQA：MIFARE Classic 1K = 0x0400
        atqa = QByteArray(2, 0x00);
        atqa[0] = 0x04;
        atqa[1] = 0x00;

        emit protocolStep("ATQA", QByteArray(1, ISO14443::REQA), atqa);
        emit logOutput(QString("REQA成功，ATQA=0x%1, UID=%2")
                           .arg(QString(atqa.toHex(' ').toUpper()))
                           .arg(QString(m_uid.toHex(' ').toUpper())), "INFO");
        return true;
    }

    emit errorOccurred("REQA失败：无卡响应");
    return false;
}

bool ISO14443Adapter::antiCollision(int cascadeLevel, QByteArray &uid)
{
    QByteArray tx;
    tx.append(ISO14443::ANTICOLL_CL1);
    tx.append(0x20);  // NVB = 0x20 (7 bits)

    emit protocolStep(QString("ANTICOLL CL%1 (0x93 0x20)").arg(cascadeLevel), tx, QByteArray());

    // 映射：使用已有的UID（厂商模块内部已完成防冲突）
    if (m_uid.isEmpty()) {
        emit errorOccurred("防冲突失败：未执行REQA");
        return false;
    }

    uid = m_uid;

    QByteArray rx = uid.left(4);  // 模拟返回UID片段
    emit protocolStep(QString("ANTICOLL响应 UID"), tx, rx);
    return true;
}

bool ISO14443Adapter::select(int cascadeLevel, const QByteArray &uid, quint8 &sak)
{
    QByteArray tx;
    tx.append(ISO14443::SELECT_CL1);
    tx.append(0x70);  // SELECT命令
    tx.append(uid);
    // CRC-A由内部计算追加

    emit protocolStep(QString("SELECT CL%1 (0x93 0x70)").arg(cascadeLevel), tx, QByteArray());

    // 映射：厂商模块内部已完成选卡
    sak = 0x08;  // MIFARE Classic 1K SAK

    QByteArray rx(1, sak);
    emit protocolStep("SAK", tx, rx);
    emit logOutput(QString("SELECT成功，SAK=0x%1，卡片类型: MIFARE Classic 1K")
                       .arg(sak, 2, 16, QChar('0')), "INFO");
    return true;
}

bool ISO14443Adapter::authenticate(int block, bool useKeyA, const QByteArray &key)
{
    QByteArray tx;
    tx.append(useKeyA ? ISO14443::AUTH_A : ISO14443::AUTH_B);
    tx.append(static_cast<char>(block));
    // CRC-A

    emit protocolStep(QString("AUTH-%1 (0x%2) 块%3")
                          .arg(useKeyA ? "A" : "B")
                          .arg(useKeyA ? ISO14443::AUTH_A : ISO14443::AUTH_B, 2, 16, QChar('0'))
                          .arg(block), tx, QByteArray());

    // ===== 核心：映射到厂商认证命令 =====
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QByteArray vendorCmd;
    vendorCmd.append(cmdMgr->getCmdCode(CmdFunction::VerifyKey)); // 0x20
    vendorCmd.append(useKeyA ? 0x00 : 0x02);
    vendorCmd.append(0x01);
    vendorCmd.append(static_cast<char>(block));
    vendorCmd.append(key);

    QByteArray payload = sendVendorCmd(vendorCmd, 2000);

    if (payload.size() == 20) {  // 厂商认证成功返回20字节
        m_authenticated = true;
        m_lastAuthBlock = block;
        m_currentKey = key;
        m_useKeyA = useKeyA;

        // 模拟三次认证完成（实际厂商内部完成）
        QByteArray rx = QByteArray::fromHex("00000000");  // 模拟随机数响应
        emit protocolStep("AUTH响应 (三次认证完成)", tx, rx);
        emit logOutput(QString("AUTH成功，块%1已认证").arg(block), "INFO");
        return true;
    }

    m_authenticated = false;
    emit errorOccurred(QString("AUTH失败，块%1认证未通过").arg(block));
    return false;
}

bool ISO14443Adapter::readBlock(int block, QByteArray &data)
{
    if (!m_authenticated) {
        emit errorOccurred("READ失败：未认证，请先执行AUTH");
        return false;
    }

    QByteArray tx;
    tx.append(ISO14443::READ);
    tx.append(static_cast<char>(block));
    // CRC-A

    emit protocolStep(QString("READ (0x30) 块%1").arg(block), tx, QByteArray());

    // ===== 映射到厂商读块命令 =====
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QByteArray vendorCmd;
    vendorCmd.append(cmdMgr->getCmdCode(CmdFunction::ReadBlock)); // 0x20
    vendorCmd.append(m_useKeyA ? 0x00 : 0x02);
    vendorCmd.append(0x01);
    vendorCmd.append(static_cast<char>(block));
    vendorCmd.append(m_currentKey);

    QByteArray payload = sendVendorCmd(vendorCmd, 2000);

    if (payload.size() == 20) {
        data = payload.mid(4, 16);  // 提取16字节块数据

        emit protocolStep("READ响应 (16字节数据)", tx, data);
        emit logOutput(QString("READ成功，块%1数据: %2").arg(QString::number(block)).arg(QString(data.toHex(' '))), "INFO");
        return true;
    }

    emit errorOccurred(QString("READ失败，块%1读取错误").arg(block));
    return false;
}

bool ISO14443Adapter::writeBlock(int block, const QByteArray &data)
{
    if (!m_authenticated) {
        emit errorOccurred("WRITE失败：未认证");
        return false;
    }
    if (data.size() != 16) {
        emit errorOccurred("WRITE失败：数据必须为16字节");
        return false;
    }

    QByteArray tx;
    tx.append(ISO14443::WRITE);
    tx.append(static_cast<char>(block));
    // CRC-A，然后发送16字节数据+CRC

    emit protocolStep(QString("WRITE (0xA0) 块%1").arg(block), tx, QByteArray());

    // ===== 映射到厂商写块命令 =====
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QByteArray vendorCmd;
    vendorCmd.append(cmdMgr->getCmdCode(CmdFunction::WriteBlock)); // 0x21
    vendorCmd.append(m_useKeyA ? 0x00 : 0x02);
    vendorCmd.append(0x01);
    vendorCmd.append(static_cast<char>(block));
    vendorCmd.append(m_currentKey);
    vendorCmd.append(data);

    QByteArray payload = sendVendorCmd(vendorCmd, 2000);

    if (payload.size() >= 4) {
        emit protocolStep("WRITE响应 (ACK)", tx, QByteArray(1, 0x0A));
        emit logOutput(QString("WRITE成功，块%1").arg(block), "INFO");
        return true;
    }

    emit errorOccurred(QString("WRITE失败，块%1").arg(block));
    return false;
}

bool ISO14443Adapter::halt()
{
    QByteArray tx(1, ISO14443::HLTA);
    // CRC-A

    emit protocolStep("HLTA (0x50)", tx, QByteArray());

    // 映射到厂商休眠命令
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QByteArray vendorCmd;
    vendorCmd.append(cmdMgr->getCmdCode(CmdFunction::HaltCard)); // 0x06

    sendVendorCmd(vendorCmd, 1000);

    m_authenticated = false;
    m_lastAuthBlock = -1;

    emit protocolStep("HLTA完成，卡片休眠", tx, QByteArray());
    return true;
}

// ========== 一键完整流程 ==========

bool ISO14443Adapter::fullReadCard(int sector, int block, bool useKeyA,
                                   const QByteArray &key, QByteArray &uid, QByteArray &data)
{
    QByteArray atqa;
    quint8 sak;

    // 标准ISO14443流程
    if (!requestA(atqa)) return false;
    if (!antiCollision(1, uid)) return false;
    if (!select(1, uid, sak)) return false;
    if (!authenticate(sector * 4 + block, useKeyA, key)) return false;
    if (!readBlock(sector * 4 + block, data)) return false;
    halt();

    return true;
}

// ========== 内部工具 ==========

QByteArray ISO14443Adapter::sendVendorCmd(const QByteArray &cmdData, int timeout)
{
    if (!m_comm->isOpenCom()) {
        emit errorOccurred("串口未打开");
        return QByteArray();
    }

    m_comm->clearReceiveBuffer();

    QByteArray frame = m_comm->buildGeneralFrame(cmdData);
    m_comm->sendData(frame);

    QByteArray respFrame = m_comm->waitCompleteFrame(timeout);
    if (respFrame.isEmpty()) {
        emit errorOccurred("响应超时");
        return QByteArray();
    }

    QByteArray payload;
    if (!m_comm->parseGeneralFrame(respFrame, payload)) {
        emit errorOccurred("解帧失败");
        return QByteArray();
    }

    return payload;
}

quint16 ISO14443Adapter::calcCRC_A(const QByteArray &data)
{
    quint16 crc = 0x6363;
    for (quint8 c : data) {
        crc ^= c;
        for (int i = 0; i < 8; i++) {
            crc = (crc & 0x0001) ? ((crc >> 1) ^ 0x8408) : (crc >> 1);
        }
    }
    return crc;
}
