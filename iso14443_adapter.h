#ifndef ISO14443_ADAPTER_H
#define ISO14443_ADAPTER_H

#include <QObject>
#include "basic_communication.h"

// ISO14443标准命令码
namespace ISO14443 {
constexpr quint8 REQA     = 0x26;
constexpr quint8 WUPA     = 0x52;
constexpr quint8 ANTICOLL_CL1 = 0x93; // 需配合0x20
constexpr quint8 SELECT_CL1   = 0x93; // 需配合0x70
constexpr quint8 AUTH_A   = 0x60;
constexpr quint8 AUTH_B   = 0x61;
constexpr quint8 READ     = 0x30;
constexpr quint8 WRITE    = 0xA0;
constexpr quint8 DECREMENT= 0xC0;
constexpr quint8 INCREMENT= 0xC1;
constexpr quint8 RESTORE  = 0xC2;
constexpr quint8 TRANSFER = 0xB0;
constexpr quint8 HLTA     = 0x50;
}

class ISO14443Adapter : public QObject
{
    Q_OBJECT
public:
    explicit ISO14443Adapter(basic_communication *comm, QObject *parent = nullptr);

    // ========== 标准ISO14443接口 ==========

    // Type A 初始化
    bool requestA(QByteArray &atqa);           // REQA → ATQA
    bool wakeUpA(QByteArray &atqa);            // WUPA → ATQA
    bool antiCollision(int cascadeLevel, QByteArray &uid);
    bool select(int cascadeLevel, const QByteArray &uid, quint8 &sak);
    bool halt();

    // MIFARE Classic
    bool authenticate(int block, bool useKeyA, const QByteArray &key);
    bool readBlock(int block, QByteArray &data);
    bool writeBlock(int block, const QByteArray &data);
    bool decrement(int block, quint32 value);
    bool increment(int block, quint32 value);

    // 状态查询
    bool isAuthenticated() const { return m_authenticated; }
    int lastAuthBlock() const { return m_lastAuthBlock; }
    QByteArray currentUID() const { return m_uid; }

    // 一键完整流程（方便UI调用）
    bool fullReadCard(int sector, int block, bool useKeyA,
                      const QByteArray &key, QByteArray &uid, QByteArray &data);
    bool fullWriteCard(int sector, int block, bool useKeyA,
                       const QByteArray &key, const QByteArray &data);

signals:
    // 协议步骤日志（用于UI展示ISO14443流程）
    void protocolStep(const QString &step, const QByteArray &tx, const QByteArray &rx);
    void logOutput(const QString &content, const QString &level = "INFO");
    void errorOccurred(const QString &error);

private:
    // ========== 内部：映射到现有厂商命令 ==========

    QByteArray sendVendorCmd(const QByteArray &cmdData, int timeout = 2000);
    bool parseVendorStatus(const QByteArray &payload, QString &desc);

    // 状态
    basic_communication *m_comm;
    bool m_authenticated = false;
    int m_lastAuthBlock = -1;
    QByteArray m_uid;
    QByteArray m_currentKey;
    bool m_useKeyA = true;

    // CRC-A计算（标准ISO14443 CRC）
    quint16 calcCRC_A(const QByteArray &data);
};

#endif
