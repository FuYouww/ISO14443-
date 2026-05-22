#ifndef BASIC_COMMUNICATION_H
#define BASIC_COMMUNICATION_H

#include <QObject>
#include <QString>
#include <QtSerialPort/QSerialPort>
#include <QtSerialPort/QSerialPortInfo>
#include <QByteArray>
#include <QReadWriteLock>
#include <QThread>

// 长度字段位置
enum class LengthLocation
{
    AfterFrameHead,    // 帧头后
    BeforeFrameTail,   // 帧尾前
    BeforeChecknum     // 校验位前
};

// 长度计算规则
enum class LengthRule
{
    DataOnly,          // 仅数据段长度（商家协议默认：CMD+DATA总长度）
    HoleFrame,         // 全帧总长度
    DataPlusOne        // 数据段+1
};

// 校验类型
enum class ChecksumType {
    None,
    XOR,
    Sum8,
    CRC16_MODBUS,
    CRC16_CCITT,
    PN532_Special
};

// 帧配置结构体（万能协议适配，默认值100%对齐商家协议）
struct frameConfig
{
    QString frameHead = "AA";               // 商家协议固定帧头0xAA
    QString frameTail = "BB";                // 商家协议固定帧尾0xBB
    QString stationId = "00";                // 设备地址，默认0x00（单机模式通用地址）
    ChecksumType frameParity = ChecksumType::XOR; // 商家协议固定异或校验
    bool hasLengthField = true;              // 商家协议必须启用长度域
    LengthLocation lengthlocation = LengthLocation::AfterFrameHead;
    int lengthFieldBytes = 1;                 // 商家协议长度域固定1字节
    LengthRule lengthrule = LengthRule::DataOnly;
    bool sendReceiveDepart = false;

    // 工具函数（const安全，绝不修改原成员变量）
    int getFrameHeadLength() const {
        QString cleanHex = frameHead;
        cleanHex.remove(" ");
        QByteArray head = QByteArray::fromHex(cleanHex.toLatin1());
        return head.isEmpty() ? 1 : head.size();
    }
    int getStationIdLength() const {
        QString cleanHex = stationId;
        cleanHex.remove(" ");
        QByteArray id = QByteArray::fromHex(cleanHex.toLatin1());
        return id.isEmpty() ? 1 : id.size();
    }
    int getFrameTailLength() const {
        QString cleanHex = frameTail;
        cleanHex.remove(" ");
        QByteArray tail = QByteArray::fromHex(cleanHex.toLatin1());
        return tail.isEmpty() ? 1 : tail.size();
    }
    int frameParityLength() const {
        switch(frameParity){
        case ChecksumType::CRC16_CCITT:
        case ChecksumType::CRC16_MODBUS:
        case ChecksumType::PN532_Special: return 2;
        case ChecksumType::None: return 0;
        default: return 1;
        }
    }

    // 预解析帧头帧尾，避免循环内重复计算
    QByteArray getFrameHeadBytes() const {
        QString cleanHex = frameHead;
        cleanHex.remove(" ");
        return QByteArray::fromHex(cleanHex.toLatin1());
    }
    QByteArray getFrameTailBytes() const {
        QString cleanHex = frameTail;
        cleanHex.remove(" ");
        return QByteArray::fromHex(cleanHex.toLatin1());
    }
    QByteArray getStationIdBytes() const {
        QString cleanHex = stationId;
        cleanHex.remove(" ");
        return QByteArray::fromHex(cleanHex.toLatin1());
    }
};

class basic_communication : public QObject
{
    Q_OBJECT
public:
    // 线程安全单例
    static basic_communication* getInstance();

    // 串口基础操作
    QStringList getAllCom();
    bool openCom(const QString &portName, int baudrate,
                 QSerialPort::DataBits dataBits = QSerialPort::Data8,
                 QSerialPort::StopBits stopBits = QSerialPort::OneStop,
                 QSerialPort::Parity parity = QSerialPort::NoParity);
    void closeCom();
    bool isOpenCom();

    // 数据收发
    void sendData(const QByteArray &data);
    QByteArray readAllBuffer();
    void clearReceiveBuffer();

    // 协议配置
    void setFrameConfig(const frameConfig &config);
    frameConfig getFrameConfig();

    // 核心通用协议引擎（100%匹配商家协议）
    QByteArray buildGeneralFrame(const QByteArray &cmdData); // 组帧
    bool parseGeneralFrame(const QByteArray &recvFrame, QByteArray &payload); // 解帧
    QByteArray waitCompleteFrame(int timeout = 2000); // 等待完整帧

private:
    explicit basic_communication(QObject *parent = nullptr);
    ~basic_communication() override = default;
    // 禁止拷贝
    basic_communication(const basic_communication&) = delete;
    basic_communication& operator=(const basic_communication&) = delete;

    // 校验算法实现
    quint8 calcXOR(const QByteArray &data);
    quint8 calcSum8(const QByteArray &data);
    quint16 calcCRC16_MODBUS(const QByteArray &data);
    quint16 calcCRC16_CCITT(const QByteArray &data);

private slots:
    void readDataPort();
    void handleError(QSerialPort::SerialPortError error);

signals:
    // 【新增修复】日志输出信号，和其他模块统一，解决编译错误
    void logOutput(const QString &content, const QString &level = "INFO");
    // 数据接收信号
    void dataReceived(const QByteArray& newData);
    // 串口状态信号
    void comStateChanged(bool isOpen);
    // 错误信号（仅用于真正的错误）
    void errorOccurred(const QString &errorMeg);
    // 商家协议状态码反馈
    void frameStatusChanged(quint8 statusCode, const QString &statusDesc);

private:
    QSerialPort *m_serialPort;
    frameConfig m_frameConfig;
    QByteArray m_receiveBuffer;
    QReadWriteLock m_rwLock; // 读写锁，避免死锁
    bool m_isOpening = false; // 串口打开防重入标记
};

#endif // BASIC_COMMUNICATION_H
