#ifndef CMD_CONFIG_MANAGER_H
#define CMD_CONFIG_MANAGER_H

#include <QObject>
#include <QReadWriteLock>
#include <QString>
#include <QByteArray>

// 命令功能枚举，1:1对应UI表格的每一行，可按需扩展
enum class CmdFunction : int
{
    ReadCardUID = 0,    // 读取卡UID
    HaltCard,           // 休眠卡
    VerifyKey,          // 验证密钥
    ReadBlock,          // 读块
    WriteBlock,         // 写块
    InitValueBlock,     // 初始化值块
    DecrementValue,    // 减值
    IncrementValue,    // 增值
    FuncMax             // 功能数量上限，用于遍历，新增功能请加在此行之前
};

// 命令项结构体，对应UI表格一行数据
struct CmdItem
{
    CmdFunction func;           // 功能枚举
    QString funcName;           // 功能名称（UI表格第一列，只读）
    quint8 cmdCode;             // 当前配置的命令字（UI表格第二列，可编辑）
    quint8 defaultCmdCode;      // 默认命令字（UI表格第三列，只读，兼容原商家协议）
    QString description;        // 功能描述，用于日志提示
};

class CmdConfigManager : public QObject
{
    Q_OBJECT
public:
    // 线程安全单例，全局唯一入口
    static CmdConfigManager* getInstance();

    // 核心读写接口
    quint8 getCmdCode(CmdFunction func);               // 获取指定功能的命令字
    bool setCmdCode(CmdFunction func, quint8 cmdCode); // 修改指定功能的命令字
    CmdItem getCmdItem(CmdFunction func);               // 获取完整命令项
    QList<CmdItem> getAllCmdItems();                    // 获取所有命令配置列表

    // 配置管理接口
    void resetAllToDefault();       // 全部重置为默认值
    void resetFuncToDefault(CmdFunction func); // 单个功能重置为默认值
    bool saveConfig();               // 保存配置到本地文件
    bool loadConfig();               // 从本地文件加载配置
    // 获取配置文件路径（解决编译错误）
    QString configFilePath() const { return m_configFilePath; }

    // 批量设置，用于事务性更新
    bool setCmdCodeBatch(const QHash<CmdFunction, quint8> &changes);
private:
    explicit CmdConfigManager(QObject *parent = nullptr);
    ~CmdConfigManager() override = default;
    // 禁止拷贝
    CmdConfigManager(const CmdConfigManager&) = delete;
    CmdConfigManager& operator=(const CmdConfigManager&) = delete;

    // 初始化默认配置（完全兼容原商家协议）
    void initDefaultConfig();

private:
    QReadWriteLock m_rwLock;        // 读写锁，保证线程安全
    QList<CmdItem> m_cmdConfigList; // 内存中的命令配置列表
    QString m_configFilePath;        // 本地配置文件路径

signals:
    // 配置变更信号，通知UI和业务层同步更新
    void configChanged(CmdFunction func, const CmdItem &newItem);
    void allConfigReset();
    void logOutput(const QString &content, const QString &level = "INFO");
};

#endif // CMD_CONFIG_MANAGER_H
