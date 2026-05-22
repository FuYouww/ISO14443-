#ifndef CHUNK_OPERATION_H
#define CHUNK_OPERATION_H

#include <QObject>
#include "basic_communication.h"

class chunk_operation : public QObject
{
    Q_OBJECT
public:
    explicit chunk_operation(basic_communication *comm, QObject *parent = nullptr);

    // ==================== 接口声明 100% 对齐实现 ====================
    bool     readCardUID();        // 读UID（返回bool，内部发信号）
    bool     haltCard();
    bool     verifyKey(int sector, int block, bool isKeyA, const QByteArray &key);
    QByteArray readBlock(int sector, int block, bool isKeyA, const QByteArray &key);
    bool     writeBlock(int sector, int block, bool isKeyA, const QByteArray &key, const QByteArray &data);
    bool     initValueBlock(int sector, int block,bool isKeyA, const QByteArray &key, quint32 initValue);
    /**
     * @brief 值块减值操作 (0x23)
     * @param sector 扇区号 (0-15)
     * @param block 块号 (0-3，但值块通常为1或2，块3为控制块)
     * @param isKeyA 是否使用KeyA认证
     * @param key 6字节密钥
     * @param value 减去的数值（4字节无符号整数，小端序）
     * @return 操作是否成功
     * @note 命令参数为4字节值，非16字节值块格式！参见PDF第18页
     */
    bool decrementValue(int sector, int block, bool isKeyA, const QByteArray &key, quint32 value);

    /**
     * @brief 值块增值操作 (0x24)
     * @note 同decrementValue，执行加法操作
     */
    bool incrementValue(int sector, int block, bool isKeyA, const QByteArray &key, quint32 delta);
    // 工具函数：构造16字节值块格式（用于0x21直接写入场景）
    static QByteArray buildValueBlockData(quint32 value,quint8 adr = 0x00);
signals:
    void logOutput(const QString &content, const QString &level = "INFO");
    void blockDataUpdated(const QByteArray &uid, const QByteArray &blockData);
    void uidReadSuccess(const QByteArray &uid);
    void haltSuccess();
    void verifyKeySuccess();
    void writeBlockSuccess(const QByteArray &uid);
    void valueBlockInitSuccess(const QByteArray &uid);
    void valueDecremented(const QByteArray &uid, quint32 newValue);
    void valueIncremented(const QByteArray &uid, quint32 newValue);
private:
    QByteArray sendChunkCmd(const QByteArray &cmdData, int timeout = 2000);
    QString    parseErrorCode(quint8 errorCode);
    quint8     calcGlobalBlockAddr(int sector, int block);

private:
    basic_communication *m_comm;
};

#endif // CHUNK_OPERATION_H
