#ifndef FILE_OPERATION_H
#define FILE_OPERATION_H

#include <QObject>
#include "basic_communication.h"
#include<QTreeWidget>

class file_operation : public QObject
{
    Q_OBJECT
public:
    // 读卡器传输模式枚举
    enum ReaderMode {
        MODE_STANDARD_APDU,       // 标准APDU透传模式（适用于ACR122U等专业读卡器）
        MODE_DESFIRE_NATIVE_0X28  // DESFire原生透传模式（适用于你的当前读卡器）
    };
    Q_ENUM(ReaderMode)

    explicit file_operation(basic_communication *comm, QObject *parent = nullptr);
    // 模式切换接口
    void setReaderMode(ReaderMode mode);
    ReaderMode currentReaderMode() const;
    // 核心接口（对应UI块操作按钮）
    // 集成式读卡：和调试助手完全一致的MF_Read命令
    bool mfReadCard(quint8 blockAddr, quint8 blockCount = 1, bool isKeyA = true, const QByteArray &key = QByteArray::fromHex("FFFFFFFFFFFF"));
    // 集成式写卡：MF_Write命令
    bool mfWriteCard(quint8 blockAddr, const QByteArray &blockData, bool isKeyA = true, const QByteArray &key = QByteArray::fromHex("FFFFFFFFFFFF"));

    //cpu卡操作
    bool resetCard(bool isTypeA = true);
    bool externalAuth(const QByteArray &authData);
    bool selectMF();
    // bool createDF(const QString &fdName);
    bool selectDF(const QByteArray &fdId);
    bool createDF(quint16 fileId,quint16 fileLen);
    bool createKeyFile(quint16 fuleId,quint8 KeyType,const QByteArray &key);
    QByteArray readBinary(quint16 offset, quint8 len);
    bool writeBinary(quint16 offset, const QByteArray &data);
    bool eraseFile(quint16 fileId);
    QByteArray sendAPDU(const QByteArray &apdu);


    //文件系统管理

signals:
    void logOutput(const QString &content, const QString &level = "INFO");
    void cardResetSuccess(const QByteArray &atr);
    void binaryDataUpdated(const QByteArray &data);
    void readCardSuccess(const QByteArray &uid, const QByteArray &blockData); // 读卡成功信号
    void writeCardSuccess(const QByteArray &uid); // 写卡成功信号

private:
    basic_communication *m_comm;
    ReaderMode m_readerMode;  // 当前读卡器模式
    QByteArray sendFileCmd(const QByteArray &apdu);
};

#endif // FILE_OPERATION_H
