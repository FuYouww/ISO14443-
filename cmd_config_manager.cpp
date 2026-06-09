#include "cmd_config_manager.h"
#include <QCoreApplication>
#include <QSettings>
#include <QDir>

CmdConfigManager* CmdConfigManager::getInstance()
{
    static CmdConfigManager instance;
    return &instance;
}

CmdConfigManager::CmdConfigManager(QObject *parent)
    : QObject(parent)
{
    // 初始化配置文件路径：程序运行目录/config/cmd_config.ini
    QString appDir = QCoreApplication::applicationDirPath();
    QDir configDir(appDir + "/config");
    if (!configDir.exists()) {
        configDir.mkpath(".");
    }
    m_configFilePath = configDir.filePath("cmd_config.ini");

    // 初始化默认配置
    initDefaultConfig();
    // 启动时加载本地配置
    loadConfig();
}

// 初始化默认配置，兼容原商家协议命令字
void CmdConfigManager::initDefaultConfig()
{
    QWriteLocker lock(&m_rwLock);
    m_cmdConfigList.clear();

    m_cmdConfigList.append({
        CmdFunction::ReadCardUID,
        "读取卡UID",
        0x25,
        0x25,
        "读取卡片UID序列号"
    });

    m_cmdConfigList.append({
        CmdFunction::HaltCard,
        "休眠卡",
        0x06,
        0x06,
        "休眠当前卡片"
    });

    m_cmdConfigList.append({
        CmdFunction::VerifyKey,
        "验证密钥",
        0x20,
        0x20,
        "验证扇区密钥"
    });

    m_cmdConfigList.append({
        CmdFunction::ReadBlock,
        "读块",
        0x20,
        0x20,
        "读取指定块数据"
    });

    m_cmdConfigList.append({
        CmdFunction::WriteBlock,
        "写块",
        0x21,
        0x21,
        "写入指定块数据"
    });

    m_cmdConfigList.append({
        CmdFunction::InitValueBlock,
        "初始化",
        0x22,
        0x22,
        "初始化值块"
    });
    m_cmdConfigList.append({
        CmdFunction::DecrementValue,
        "减值操作",
        0x23,        // 默认命令字，符合Mifare标准
        0x23,        // 默认命令字
        "值块减值操作，参数为4字节小端序数值"  // 关键注释：区分16字节存储格式
    });
    m_cmdConfigList.append({
        CmdFunction::IncrementValue,
        "增值操作",
        0x24,
        0x24,
        "值块增值操作，参数为4字节小端序数值"
    });
}

// 线程安全获取命令字
quint8 CmdConfigManager::getCmdCode(CmdFunction func)
{
    QReadLocker lock(&m_rwLock);
    int index = static_cast<int>(func);
    if (index < 0 || index >= m_cmdConfigList.size()) {
        emit logOutput(QString("获取命令字失败：功能枚举%1非法").arg(index), "ERROR");
        return 0x00;
    }
    return m_cmdConfigList[index].cmdCode;
}

// 修改命令字
bool CmdConfigManager::setCmdCode(CmdFunction func, quint8 cmdCode)
{
    QWriteLocker lock(&m_rwLock);
    int index = static_cast<int>(func);
    if (index < 0 || index >= m_cmdConfigList.size()) {
        emit logOutput(QString("修改命令字失败：功能枚举%1非法").arg(index), "ERROR");
        return false;
    }

    m_cmdConfigList[index].cmdCode = cmdCode;
    lock.unlock();

    emit logOutput(QString("功能[%1]命令字已更新为0x%2")
                       .arg(m_cmdConfigList[index].funcName)
                       .arg(cmdCode, 2, 16, QChar('0')), "INFO");
    emit configChanged(func, m_cmdConfigList[index]);
    return true;
}

// 获取完整命令项
CmdItem CmdConfigManager::getCmdItem(CmdFunction func)
{
    QReadLocker lock(&m_rwLock);
    int index = static_cast<int>(func);
    if (index < 0 || index >= m_cmdConfigList.size()) {
        return {};
    }
    return m_cmdConfigList[index];
}

// 获取所有配置
QList<CmdItem> CmdConfigManager::getAllCmdItems()
{
    QReadLocker lock(&m_rwLock);
    return m_cmdConfigList;
}

// 全部重置为默认值
void CmdConfigManager::resetAllToDefault()
{
    QWriteLocker lock(&m_rwLock);
    for (int i = 0; i < m_cmdConfigList.size(); i++) {
        m_cmdConfigList[i].cmdCode = m_cmdConfigList[i].defaultCmdCode;
    }
    lock.unlock();

    emit logOutput("所有命令配置已重置为默认值", "INFO");
    emit allConfigReset();
}

// 单个功能重置为默认值
void CmdConfigManager::resetFuncToDefault(CmdFunction func)
{
    QWriteLocker lock(&m_rwLock);
    int index = static_cast<int>(func);
    if (index < 0 || index >= m_cmdConfigList.size()) {
        return;
    }
    m_cmdConfigList[index].cmdCode = m_cmdConfigList[index].defaultCmdCode;
    lock.unlock();

    emit logOutput(QString("功能[%1]已重置为默认命令字0x%2")
                       .arg(m_cmdConfigList[index].funcName)
                       .arg(m_cmdConfigList[index].defaultCmdCode, 2, 16, QChar('0')), "INFO");
    emit configChanged(func, m_cmdConfigList[index]);
}

// 保存配置到本地
bool CmdConfigManager::saveConfig()
{
    QReadLocker lock(&m_rwLock);
    QSettings settings(m_configFilePath, QSettings::IniFormat);
    settings.setIniCodec("UTF-8");
    settings.beginGroup("CmdConfig");

    for (const CmdItem &item : m_cmdConfigList) {
        settings.setValue(item.funcName, item.cmdCode);
    }

    settings.endGroup();
    settings.sync();

    if (settings.status() != QSettings::NoError) {
        lock.unlock();
        emit logOutput("命令配置保存失败", "ERROR");
        return false;
    }

    lock.unlock();
    emit logOutput("命令配置已保存到本地", "INFO");
    return true;
}

// 从本地加载配置
bool CmdConfigManager::loadConfig()
{
    QWriteLocker lock(&m_rwLock);
    QSettings settings(m_configFilePath, QSettings::IniFormat);
    settings.beginGroup("CmdConfig");

    bool hasConfig = false;
    for (int i = 0; i < m_cmdConfigList.size(); i++) {
        CmdItem &item = m_cmdConfigList[i];
        if (settings.contains(item.funcName)) {
            bool ok = false;
            quint8 cmdCode = settings.value(item.funcName).toUInt(&ok);
            if (ok) {
                item.cmdCode = cmdCode;
                hasConfig = true;
            }
        }
    }

    settings.endGroup();
    lock.unlock();

    if (hasConfig) {
        emit logOutput("本地命令配置加载成功", "INFO");
        emit allConfigReset();
    }
    return hasConfig;
}
// 批量设置命令字，保证事务性（全部成功或全部失败）
bool CmdConfigManager::setCmdCodeBatch(const QHash<CmdFunction, quint8> &changes)
{
    if (changes.isEmpty()) {
        emit logOutput("批量更新：无变更项", "WARN");
        return true;
    }

    // 先校验所有键值合法性
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        int index = static_cast<int>(it.key());
        if (index < 0 || index >= m_cmdConfigList.size()) {
            emit logOutput(QString("批量更新失败：功能枚举%1非法").arg(index), "ERROR");
            return false;
        }
    }

    // 批量写入
    QWriteLocker lock(&m_rwLock);
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        int index = static_cast<int>(it.key());
        m_cmdConfigList[index].cmdCode = it.value();
    }
    lock.unlock();

    // 批量通知
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        int index = static_cast<int>(it.key());
        emit logOutput(QString("批量更新：功能[%1]命令字=0x%2")
                           .arg(m_cmdConfigList[index].funcName)
                           .arg(it.value(), 2, 16, QChar('0')), "INFO");
        emit configChanged(it.key(), m_cmdConfigList[index]);
    }

    emit logOutput(QString("批量更新完成，共%1项").arg(changes.size()), "INFO");
    return true;
}
