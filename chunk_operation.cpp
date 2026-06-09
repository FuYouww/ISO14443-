#include "chunk_operation.h"
#include <QCoreApplication>
#include <algorithm>
#include "chunk_operation.h"
#include <QCoreApplication>
#include <algorithm>
// 新增：引入命令配置管理头文件
#include "cmd_config_manager.h"

chunk_operation::chunk_operation(basic_communication *comm, QObject *parent)
    : QObject(parent), m_comm(comm)
{}

QByteArray chunk_operation::sendChunkCmd(const QByteArray &cmdData, int timeout)
{
    if (!m_comm->isOpenCom()) {
        emit logOutput("串口未打开，无法执行操作", "ERROR");
        return {};
    }

    m_comm->clearReceiveBuffer();
    QCoreApplication::processEvents();

    QByteArray frame = m_comm->buildGeneralFrame(cmdData);
    emit logOutput("发送帧: " + frame.toHex(' '), "SEND");

    m_comm->sendData(frame);
    QByteArray respFrame = m_comm->waitCompleteFrame(timeout);

    if (respFrame.isEmpty()) {
        emit logOutput("操作响应超时", "ERROR");
        return {};
    }

    QByteArray payload;
    if (!m_comm->parseGeneralFrame(respFrame, payload)) {
        emit logOutput("响应帧解帧失败", "ERROR");
        return {};
    }

    emit logOutput("解帧成功，有效数据: " + payload.toHex(' '), "RECV");
    return payload;
}

QString chunk_operation::parseErrorCode(quint8 errorCode)
{
    switch (errorCode) {
    case 0x00: return "命令执行成功";
    case 0x01: return "命令操作失败";
    case 0x80: return "参数设置成功";
    case 0x81: return "参数设置失败";
    case 0x82: return "通讯超时";
    case 0x83: return "卡不存在/无卡";
    case 0x84: return "接收卡数据出错";
    case 0x85: return "密码认证没通过";
    case 0x89: return "输入参数/格式错误";
    case 0x8F: return "指令代码不存在";
    default: return QString("未知状态码 0x%1").arg(errorCode, 2, 16, QChar('0'));
    }
}

quint8 chunk_operation::calcGlobalBlockAddr(int sector, int block)
{
    return static_cast<quint8>(sector * 4 + block);
}

// ==================== 读取卡号 UID（0x25 GET_SNR）====================
bool chunk_operation::readCardUID()
{
    emit logOutput("开始读取卡片 UID", "INFO");

    // 方法1：使用0x25命令
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QByteArray cmd;
    cmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::ReadCardUID)));
    cmd.append(static_cast<char>(0x26));   // Mode
    cmd.append(static_cast<char>(0x00));   // Mode
    // ✅ 获取实际配置的命令字
    quint8 cmdCode = cmdMgr->getCmdCode(CmdFunction::ReadCardUID);

    // ✅ 新增：显示当前配置
    emit logOutput(QString("【配置检查】读取卡UID当前命令字: 0x%1 (默认值: 0x%2)")
                       .arg(cmdCode, 2, 16, QChar('0'))
                       .arg(cmdMgr->getCmdItem(CmdFunction::ReadCardUID).defaultCmdCode, 2, 16, QChar('0')),
                   "INFO");
    QByteArray payload = sendChunkCmd(cmd, 2000);
    if (payload.size() >= 4) {
        // 假设payload最后4字节是UID（需要反转）
        QByteArray uid = payload.right(4);
        std::reverse(uid.begin(), uid.end());
        emit logOutput("0x25读取 UID 成功：" + uid.toHex(' ').toUpper(), "INFO");
        emit uidReadSuccess(uid);
        return true;
    } else {
        emit logOutput("0x25命令失败，状态码: " + (payload.isEmpty() ? "无响应" : QString("0x%1").arg(static_cast<quint8>(payload[0]), 2, 16, QChar('0'))), "WARN");
    }

    // 方法2：通过读块0获取UID（标准M1卡方式）
    emit logOutput("尝试通过读块0获取UID...", "INFO");
    QByteArray blockData = readBlock(0, 0, true, QByteArray::fromHex("FFFFFFFFFFFF"));
    if (blockData.size() >= 4) {
        QByteArray uid = blockData.left(4);  // 块0前4字节是UID
        std::reverse(uid.begin(), uid.end()); // 反转字节序（读卡器返回顺序通常为大端）
        emit logOutput("读块0获取 UID 成功：" + uid.toHex(' ').toUpper(), "INFO");
        emit uidReadSuccess(uid);
        return true;
    } else {
        emit logOutput("读块0失败，无法获取UID", "ERROR");
        return false;
    }
}

// ==================== Halt 休眠卡 ====================
bool chunk_operation::haltCard()
{
    emit logOutput("执行 Halt 休眠卡", "INFO");
    QByteArray cmd;
    // 修改：从配置管理器动态获取命令字，替换硬编码0x06
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    cmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::HaltCard)));
    QByteArray payload = sendChunkCmd(cmd);
    if (payload.isEmpty()) return false;
    emit logOutput("休眠卡成功", "INFO");
    emit haltSuccess();
    return true;
}

// ==================== 验证密钥 ====================
bool chunk_operation::verifyKey(int sector, int block, bool isKeyA, const QByteArray &key)
{
    emit logOutput(QString("验证扇区%1块%2密钥").arg(sector).arg(block), "INFO");
    if (key.size() != 6) {
        emit logOutput("密钥必须 6 字节", "ERROR");
        return false;
    }
    quint8 addr = calcGlobalBlockAddr(sector, block);
    QByteArray cmd;
    // 修改：从配置管理器动态获取命令字，替换硬编码0x20
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    cmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::VerifyKey)));
    cmd.append(isKeyA ? 0x00 : 0x02);
    cmd.append(0x01);
    cmd.append(addr);
    cmd.append(key);
    QByteArray payload = sendChunkCmd(cmd);
    if (payload.size() != 20) return false;
    emit logOutput("密钥验证成功", "INFO");
    emit verifyKeySuccess();
    return true;
}

// ==================== 读块（0x20 MF_Read）====================
QByteArray chunk_operation::readBlock(int sector, int block, bool isKeyA, const QByteArray &key)
{
    emit logOutput(QString("读取扇区%1块%2").arg(sector).arg(block), "INFO");
    if (key.size() != 6) {
        emit logOutput("密钥必须 6 字节", "ERROR");
        return {};
    }
    quint8 addr = calcGlobalBlockAddr(sector, block);
    QByteArray cmd;
    // 修改：从配置管理器动态获取命令字，替换硬编码0x20
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    cmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::ReadBlock)));
    cmd.append(isKeyA ? 0x00 : 0x02);
    cmd.append(0x01);
    cmd.append(addr);
    cmd.append(key);
    QByteArray payload = sendChunkCmd(cmd, 2000);
    if (payload.size() != 20) {
        emit logOutput("读块返回长度错误", "ERROR");
        return {};
    }
    QByteArray uid = payload.left(4);
    QByteArray data = payload.mid(4, 16);
    emit logOutput("读块成功，数据：" + data.toHex(' ').toUpper(), "INFO");
    emit blockDataUpdated(uid, data);
    return data;
}

// ==================== 写块（0x21 MF_Write）====================
bool chunk_operation::writeBlock(int sector, int block, bool isKeyA, const QByteArray &key, const QByteArray &data)
{
    if (key.size() != 6 || data.size() != 16) {
        emit logOutput("密钥6字节 / 数据16字节", "ERROR");
        return false;
    }
    quint8 addr = calcGlobalBlockAddr(sector, block);
    if (addr == 0 || addr > 63) {
        emit logOutput("块地址非法", "ERROR");
        return false;
    }
    QByteArray cmd;
    // 修改：从配置管理器动态获取命令字，替换硬编码0x21
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    cmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::WriteBlock)));
    cmd.append(isKeyA ? 0x00 : 0x02);
    cmd.append(0x01);
    cmd.append(addr);
    cmd.append(key);
    cmd.append(data);
    QByteArray payload = sendChunkCmd(cmd);
    if (payload.size() < 4) return false;
    QByteArray uid = payload.left(4);
    emit logOutput("写块成功", "INFO");
    emit writeBlockSuccess(uid);
    return true;
}

// ==================== 初始化值块（0x22 MF_InitVal）====================
// bool chunk_operation::initValueBlock(int sector,bool isKeyA, const QByteArray &key, quint32 initValue)
// {
//     if (key.size() != 6 || sector <0 || sector>15) {
//         emit logOutput("参数非法", "ERROR");
//         return false;
//     }
//     QByteArray cmd;
//     CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
//     cmd.append(static_cast<char>(cmdMgr->getCmdCode(CmdFunction::InitValueBlock)));
//     cmd.append(isKeyA ? 0x00 : 0x02);
//     cmd.append(sector);
//     cmd.append(key);
//     cmd.append(static_cast<char>(initValue & 0xFF));
//     cmd.append(static_cast<char>((initValue >> 8) & 0xFF));
//     cmd.append(static_cast<char>((initValue >> 16) & 0xFF));
//     cmd.append(static_cast<char>((initValue >> 24) & 0xFF));
//     QByteArray payload = sendChunkCmd(cmd);
//     if (payload.size() <4) return false;
//     QByteArray uid = payload.left(4);
//     emit logOutput("值块初始化成功", "INFO");
//     emit valueBlockInitSuccess(uid);
//     return true;
// }
bool chunk_operation::initValueBlock(int sector, int block, bool isKeyA,
                                     const QByteArray &key, quint32 initValue)
{
    // 参数校验
    if (key.size() != 6) {
        emit logOutput("错误：密钥长度必须为6字节", "ERROR");
        return false;
    }
    if (block < 0 || block > 3) {
        emit logOutput("错误：块号必须在0-3之间", "ERROR");
        return false;
    }

    // 构造标准值块格式（16字节）
    QByteArray valueBlock;
    valueBlock.reserve(16);

    // 字节0-3: Value (小端序)
    valueBlock.append(static_cast<char>(initValue & 0xFF));
    valueBlock.append(static_cast<char>((initValue >> 8) & 0xFF));
    valueBlock.append(static_cast<char>((initValue >> 16) & 0xFF));
    valueBlock.append(static_cast<char>((initValue >> 24) & 0xFF));

    // 字节4-7: ~Value (按位取反)
    valueBlock.append(static_cast<char>(~(initValue) & 0xFF));
    valueBlock.append(static_cast<char>((~(initValue) >> 8) & 0xFF));
    valueBlock.append(static_cast<char>((~(initValue) >> 16) & 0xFF));
    valueBlock.append(static_cast<char>((~(initValue) >> 24) & 0xFF));

    // 字节8-11: Value (重复)
    valueBlock.append(valueBlock.mid(0, 4));

    // 字节12-15: Adr + ~Adr + Adr + ~Adr（
    quint8 adr = static_cast<quint8>(block);  // 通常用块号作为地址，或用0x00
    valueBlock.append(static_cast<char>(adr));        // Adr
    valueBlock.append(static_cast<char>(~adr));       // ~Adr
    valueBlock.append(static_cast<char>(adr));        // Adr
    valueBlock.append(static_cast<char>(~adr));       // ~Adr

    emit logOutput(QString("构造值块数据 [%1字节]: %2 (Value=%3, Adr=0x%4)")
                       .arg(valueBlock.size())
                       .arg(QString(valueBlock.toHex(' ')))
                       .arg(initValue)
                       .arg(adr, 2, 16, QChar('0')), "DEBUG");

    // 使用 MF_Write (0x21) 写入
    return writeBlock(sector, block, isKeyA, key, valueBlock);
}
bool chunk_operation::decrementValue(int sector, int block, bool isKeyA,
                                     const QByteArray &key, quint32 delta)
{
    emit logOutput(QString("软件减值：扇区%1块%2，减量=%3").arg(sector).arg(block).arg(delta), "INFO");
    // 1. 读取当前值块数据
    QByteArray currentData = readBlock(sector, block, isKeyA, key);
    if (currentData.size() != 16) {
        emit logOutput("读块失败，无法执行减值操作", "ERROR");
        return false;
    }
    // 2. 解析当前数值（小端序，字节0-3）
    quint32 currentValue = static_cast<quint8>(currentData[0])
                           | (static_cast<quint8>(currentData[1]) << 8)
                           | (static_cast<quint8>(currentData[2]) << 16)
                           | (static_cast<quint8>(currentData[3]) << 24);
    emit logOutput(QString("当前值=%1").arg(currentValue), "DEBUG");
    // 3. 计算新值（注意：值块要求非负，可自行处理下溢）
    quint32 newValue;
    if (delta > currentValue) {
        emit logOutput("警告：减量超出当前值，结果归零", "WARN");
        newValue = 0;
    } else {
        newValue = currentValue - delta;
    }
    emit logOutput(QString("新值=%1").arg(newValue), "DEBUG");
    // 4. 构造新的16字节值块数据
    QByteArray newBlock = buildValueBlockData(newValue,static_cast<quint8>(block));
    // 5. 写回
    bool ok = writeBlock(sector, block, isKeyA, key, newBlock);
    if (ok) {
        emit logOutput("减值成功", "INFO");
        // 获取UID（可从刚才的读块信号中获取，或者从读写缓存）
        // 假设 readBlock 内部会发射 blockDataUpdated，其中的UID可暂存。
        // 为简化，我们从读块返回的uid中获取（需要额外处理）。
        // 此处简单起见，直接发射信号，uid可以传空或从临时变量获取。
        // 建议在类内增加成员来暂存最近一次读到的UID，这里演示省略。
        // 注意：实际业务中上层可自行监听 blockDataUpdated 信号的uid。
        // 若需要，可使用 QTimer::singleShot 延迟发射。
        // 本示例仅发射信号，uid传空（实际应补全）。
        // emit valueDecremented(uid, newValue);
        // 告知上层：软实现后，建议让上层监听 blockDataUpdated 来自行计算。
    } else {
        emit logOutput("写块失败，减值未完成", "ERROR");
    }
    return ok;
}
// ==================== 增值（软件实现） ====================
bool chunk_operation::incrementValue(int sector, int block, bool isKeyA,
                                     const QByteArray &key, quint32 delta)
{
    emit logOutput(QString("软件增值：扇区%1块%2，增量=%3").arg(sector).arg(block).arg(delta), "INFO");
    // 1. 读取当前值块
    QByteArray currentData = readBlock(sector, block, isKeyA, key);
    if (currentData.size() != 16) {
        emit logOutput("读块失败，无法执行增值操作", "ERROR");
        return false;
    }
    // 2. 解析当前值
    quint32 currentValue = static_cast<quint8>(currentData[0])
                           | (static_cast<quint8>(currentData[1]) << 8)
                           | (static_cast<quint8>(currentData[2]) << 16)
                           | (static_cast<quint8>(currentData[3]) << 24);
    emit logOutput(QString("当前值=%1").arg(currentValue), "DEBUG");
    // 3. 计算新值（注意：值块最大值为0xFFFFFFFE，上溢处理可根据业务决定）
    quint32 newValue = currentValue + delta;
    // 可选：检查上溢
    if (newValue < currentValue) {
        emit logOutput("警告：增值导致上溢，结果钳位为0xFFFFFFFE", "WARN");
        newValue = 0xFFFFFFFE;
    }
    emit logOutput(QString("新值=%1").arg(newValue), "DEBUG");
    // 4. 构造新值块
    QByteArray newBlock = buildValueBlockData(newValue,static_cast<quint8>(block));
    // 5. 写回
    bool ok = writeBlock(sector, block, isKeyA, key, newBlock);
    if (ok) {
        emit logOutput("增值成功", "INFO");
    } else {
        emit logOutput("写块失败，增值未完成", "ERROR");
    }
    return ok;
}
QByteArray chunk_operation::buildValueBlockData(quint32 value,quint8 adr )
{
    QByteArray data;
    data.reserve(16);
    // 字节 0-3: 小端序值
    for (int i = 0; i < 4; ++i)
        data.append(static_cast<char>((value >> (i * 8)) & 0xFF));
    // 字节 4-7: 小端序 ~值
    for (int i = 0; i < 4; ++i)
        data.append(static_cast<char>(~((value >> (i * 8)) & 0xFF)));
    // 字节 8-11: 重复值
    // 实际可以简单复用 bytes 0-3
    data.append(data.mid(0, 4));
    // 字节 12-15: Adr + ~Adr + Adr + ~Adr
    data.append(static_cast<char>(adr));
    data.append(static_cast<char>(~adr));
    data.append(static_cast<char>(adr));
    data.append(static_cast<char>(~adr));
    return data;
}
