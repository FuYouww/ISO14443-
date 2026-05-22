#include "basic_communication.h"
#include <QElapsedTimer>
#include <QCoreApplication>

basic_communication* basic_communication::getInstance()
{
    static basic_communication instance;
    return &instance;
}

basic_communication::basic_communication(QObject *parent)
    : QObject(parent)
{
    m_serialPort = new QSerialPort(this);
    // 信号槽绑定：队列连接，彻底避免跨线程死锁
    connect(m_serialPort, &QSerialPort::readyRead, this, &basic_communication::readDataPort, Qt::QueuedConnection);
    connect(m_serialPort, &QSerialPort::errorOccurred, this, &basic_communication::handleError, Qt::QueuedConnection);
}

// 串口枚举：过滤无用ttyS串口，优先显示USB读卡器
QStringList basic_communication::getAllCom()
{
    QStringList portList;
    QStringList usbPortList;
    QStringList otherPortList;

    for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts()) {
        if (info.portName().isEmpty()) continue;

        QString portName = info.portName();
        // 过滤主板预留的无用ttyS*串口
        if (portName.startsWith("ttyS")) continue;

        QString showName = portName;
        // 标记USB读卡器设备
        if (info.manufacturer().contains("USB", Qt::CaseInsensitive)
            || portName.startsWith("ttyUSB")
            || portName.startsWith("ttyACM")) {
            showName += " [USB读卡器]";
            usbPortList.append(showName);
        } else {
            otherPortList.append(showName);
        }
    }

    portList << usbPortList << otherPortList;
    return portList.isEmpty() ? QStringList{"未识别到读卡器"} : portList;
}

// ==================== 串口打开：先打开再设置参数，修复成功信息误报 ====================
bool basic_communication::openCom(const QString &portName, int baudrate,
                                  QSerialPort::DataBits dataBits,
                                  QSerialPort::StopBits stopBits,
                                  QSerialPort::Parity parity)
{
    // 防重入保护
    if (m_isOpening) return false;
    m_isOpening = true;

    // 先关闭已有串口
    closeCom();
    QCoreApplication::processEvents(QEventLoop::AllEvents); // 处理未完成事件，避免卡死

    // 提取纯设备名，去除UI里的标记文本
    QString purePortName = portName.split(" ").first();
    m_serialPort->setPortName(purePortName);

    // Qt强制规范：先打开串口，再设置参数
    bool isOpen = m_serialPort->open(QIODevice::ReadWrite);
    if (!isOpen) {
        QString errorStr = m_serialPort->errorString();
        emit errorOccurred(QString("串口打开失败：%1").arg(errorStr));
        m_isOpening = false;
        emit comStateChanged(false);
        return false;
    }

    // 打开成功后，设置串口参数
    bool paramOk = true;
    paramOk &= m_serialPort->setBaudRate(baudrate);
    paramOk &= m_serialPort->setDataBits(dataBits);
    paramOk &= m_serialPort->setStopBits(stopBits);
    paramOk &= m_serialPort->setParity(parity);
    paramOk &= m_serialPort->setFlowControl(QSerialPort::NoFlowControl);

    // 参数设置失败处理
    if (!paramOk) {
        emit errorOccurred("串口参数设置失败，请检查参数是否合法");
        m_serialPort->close();
        m_isOpening = false;
        emit comStateChanged(false);
        return false;
    }

    // 清空缓冲区，避免脏数据干扰
    m_serialPort->clear();
    clearReceiveBuffer();

    m_isOpening = false;
    emit comStateChanged(true);
    // 【修复】成功信息用logOutput输出，不再用errorOccurred错误信号
    emit logOutput(QString("串口打开成功，波特率:%1，数据位:%2，停止位:%3，校验位:%4")
                       .arg(baudrate).arg(dataBits).arg(stopBits).arg(parity), "INFO");
    return true;
}

// 关闭串口
void basic_communication::closeCom()
{
    if (m_serialPort->isOpen()) {
        m_serialPort->clear();
        m_serialPort->close();
    }
    clearReceiveBuffer();
    m_isOpening = false;
    emit comStateChanged(false);
    emit logOutput("串口已关闭", "INFO");
}

// 串口状态查询
bool basic_communication::isOpenCom()
{
    return m_serialPort->isOpen() && !m_isOpening;
}

// 发送数据
void basic_communication::sendData(const QByteArray &data)
{
    if (isOpenCom()) {
        m_serialPort->write(data);
        m_serialPort->flush(); // 强制刷新，确保数据立即发送
        emit logOutput("串口发送数据: " + QString::fromLatin1(data.toHex(' ')), "SEND");
    }
}

// 清空并读取全部缓冲区
QByteArray basic_communication::readAllBuffer()
{
    QWriteLocker lock(&m_rwLock);
    QByteArray data = m_receiveBuffer;
    m_receiveBuffer.clear();
    return data;
}

// 手动清空接收缓冲区
void basic_communication::clearReceiveBuffer()
{
    QWriteLocker lock(&m_rwLock);
    m_receiveBuffer.clear();
}

// 设置协议配置
void basic_communication::setFrameConfig(const frameConfig &config)
{
    QWriteLocker lock(&m_rwLock);
    m_frameConfig = config;
    emit logOutput("协议配置已更新", "INFO");
}

// 获取当前协议配置
frameConfig basic_communication::getFrameConfig()
{
    QReadLocker lock(&m_rwLock);
    return m_frameConfig;
}

// ==================== 串口数据接收回调 ====================
void basic_communication::readDataPort()
{
    QByteArray newData = m_serialPort->readAll();
    if (newData.isEmpty()) return;

    // 线程安全写入缓冲区
    QWriteLocker lock(&m_rwLock);
    m_receiveBuffer.append(newData);
    lock.unlock();

    // 输出接收的原始数据，方便调试
    emit logOutput("串口接收原始数据: " + QString::fromLatin1(newData.toHex(' ')), "RECV");
    emit dataReceived(newData);
}

// ==================== 串口错误处理 ====================
void basic_communication::handleError(QSerialPort::SerialPortError error)
{
    // 严格过滤无错误、打开过程中的临时信号，绝对不误报
    if (error == QSerialPort::NoError
        || error == QSerialPort::OpenError
        || m_isOpening) {
        return;
    }

    QString errorStr = m_serialPort->errorString();
    // 过滤无关的临时警告
    if (errorStr.contains("Device is already open", Qt::CaseInsensitive)) {
        return;
    }

    emit errorOccurred(QString("串口底层错误：%1").arg(errorStr));
    // 致命错误自动关闭串口
    if (error == QSerialPort::ResourceError || error == QSerialPort::PermissionError) {
        closeCom();
    }
}

// ==================== 校验算法实现（100%匹配商家协议） ====================
// 异或校验（商家协议BCC校验：除STX、ETX外所有字节异或）
quint8 basic_communication::calcXOR(const QByteArray &data)
{
    quint8 res = 0x00;
    for (char c : data) {
        res ^= static_cast<quint8>(c);
    }
    return res;
}

// 8位和校验
quint8 basic_communication::calcSum8(const QByteArray &data)
{
    quint8 res = 0x00;
    for (char c : data) {
        res += static_cast<quint8>(c);
    }
    return res;
}

// MODBUS CRC16校验
quint16 basic_communication::calcCRC16_MODBUS(const QByteArray &data)
{
    quint16 crc = 0xFFFF;
    for (quint8 c : data) {
        crc ^= c;
        for (int i = 0; i < 8; i++) {
            crc = (crc & 0x0001) ? ((crc >> 1) ^ 0xA001) : (crc >> 1);
        }
    }
    return crc;
}

// CCITT CRC16校验
quint16 basic_communication::calcCRC16_CCITT(const QByteArray &data)
{
    quint16 crc = 0x1D0F;
    for (quint8 c : data) {
        crc ^= (static_cast<quint16>(c) << 8);
        for (int i = 0; i < 8; i++) {
            crc = (crc & 0x8000) ? ((crc << 1) ^ 0x1021) : (crc << 1);
        }
    }
    return crc;
}

// ==================== 核心组帧函数====================
// 商家协议帧格式：STX(AA) → STATION ID → DATA LENGTH → CMD/DATA → BCC → ETX(BB)
QByteArray basic_communication::buildGeneralFrame(const QByteArray &cmdData)
{
    QByteArray frame;
    frameConfig config = getFrameConfig();

    // 1. 预解析帧头、设备地址、帧尾
    QByteArray head = config.getFrameHeadBytes();
    QByteArray stationId = config.getStationIdBytes();
    QByteArray tail = config.getFrameTailBytes();

    // 2. 写入帧头 STX
    frame.append(head);

    // 3. 写入设备地址 STATION ID
    frame.append(stationId);

    // 4. 计算并写入长度域 DATA LENGTH
    if (config.hasLengthField) {
        int dataLen = 0;
        switch (config.lengthrule) {
        case LengthRule::DataOnly:
            dataLen = cmdData.size(); // 商家协议：长度=CMD+DATA的字节数
            break;
        case LengthRule::HoleFrame:
            dataLen = head.size() + stationId.size() + config.lengthFieldBytes
                      + cmdData.size() + config.frameParityLength() + tail.size();
            break;
        case LengthRule::DataPlusOne:
            dataLen = cmdData.size() + 1;
            break;
        }

        // 写入长度值
        if (config.lengthFieldBytes == 1) {
            frame.append(static_cast<char>(static_cast<quint8>(dataLen)));
        } else {
            frame.append(static_cast<char>(static_cast<quint8>((dataLen >> 8) & 0xFF)));
            frame.append(static_cast<char>(static_cast<quint8>(dataLen & 0xFF)));
        }
    }

    // 5. 写入业务数据 CMD + DATA
    frame.append(cmdData);

    // 6. 计算并写入校验位 BCC（商家协议：除STX、ETX外所有字节异或）
    QByteArray checkData = frame.mid(head.size());
    if (config.frameParity != ChecksumType::None) {
        switch (config.frameParity) {
        case ChecksumType::XOR:
            frame.append(static_cast<char>(calcXOR(checkData)));
            break;
        case ChecksumType::Sum8:
            frame.append(static_cast<char>(calcSum8(checkData)));
            break;
        case ChecksumType::CRC16_MODBUS: {
            quint16 crc = calcCRC16_MODBUS(checkData);
            frame.append(static_cast<char>(static_cast<quint8>(crc & 0xFF)));
            frame.append(static_cast<char>(static_cast<quint8>((crc >> 8) & 0xFF)));
            break;
        }
        case ChecksumType::CRC16_CCITT: {
            quint16 crc = calcCRC16_CCITT(checkData);
            frame.append(static_cast<char>(static_cast<quint8>((crc >> 8) & 0xFF)));
            frame.append(static_cast<char>(static_cast<quint8>(crc & 0xFF)));
            break;
        }
        default:
            break;
        }
    }

    // 7. 写入帧尾 ETX
    frame.append(tail);

    return frame;
}

// ==================== 核心解帧函数（100%匹配商家协议） ====================
// 商家返回帧格式：STX(AA) → STATION ID → DATA LENGTH → STATUS → DATA → BCC → ETX(BB)
bool basic_communication::parseGeneralFrame(const QByteArray &recvFrame, QByteArray &payload)
{
    payload.clear();
    frameConfig config = getFrameConfig();

    // 1. 预解析帧头、设备地址、帧尾
    QByteArray head = config.getFrameHeadBytes();
    QByteArray stationId = config.getStationIdBytes();
    QByteArray tail = config.getFrameTailBytes();

    // 帧合法性校验
    if (head.isEmpty() || tail.isEmpty()) {
        emit errorOccurred("解帧失败：帧头帧尾配置无效");
        return false;
    }

    // 2. 基础帧校验：帧头帧尾匹配
    if (!recvFrame.startsWith(head) || !recvFrame.endsWith(tail)) {
        emit errorOccurred("解帧失败：帧头帧尾不匹配");
        return false;
    }

    // 3. 最小帧长度校验（商家最小返回帧：AA 00 02 00 80 82 BB，共7字节）
    int minFrameLen = head.size() + stationId.size() + config.lengthFieldBytes
                      + 1 /*STATUS状态字节*/ + config.frameParityLength() + tail.size();
    if (recvFrame.size() < minFrameLen) {
        emit errorOccurred(QString("解帧失败：帧长度不足，最小要求%1字节，实际%2字节")
                               .arg(minFrameLen).arg(recvFrame.size()));
        return false;
    }

    // 4. BCC校验验证（商家协议规范）
    int checkEndPos = recvFrame.size() - tail.size() - config.frameParityLength();
    if (checkEndPos <= head.size()) {
        emit errorOccurred("解帧失败：帧格式错误，校验位位置无效");
        return false;
    }
    QByteArray checkData = recvFrame.mid(head.size(), checkEndPos - head.size());
    QByteArray recvCheck = recvFrame.mid(checkEndPos, config.frameParityLength());

    if (config.frameParity != ChecksumType::None) {
        QByteArray calcCheck;
        switch (config.frameParity) {
        case ChecksumType::XOR:
            calcCheck.append(static_cast<char>(calcXOR(checkData)));
            break;
        case ChecksumType::Sum8:
            calcCheck.append(static_cast<char>(calcSum8(checkData)));
            break;
        case ChecksumType::CRC16_MODBUS: {
            quint16 crc = calcCRC16_MODBUS(checkData);
            calcCheck.append(static_cast<char>(static_cast<quint8>(crc & 0xFF)));
            calcCheck.append(static_cast<char>(static_cast<quint8>((crc >> 8) & 0xFF)));
            break;
        }
        case ChecksumType::CRC16_CCITT: {
            quint16 crc = calcCRC16_CCITT(checkData);
            calcCheck.append(static_cast<char>(static_cast<quint8>((crc >> 8) & 0xFF)));
            calcCheck.append(static_cast<char>(static_cast<quint8>(crc & 0xFF)));
            break;
        }
        default:
            break;
        }

        // 校验比对
        if (calcCheck != recvCheck) {
            emit errorOccurred(QString("解帧失败：校验不匹配，计算值:%1，接收值:%2")
                                   .arg(QString::fromLatin1(calcCheck.toHex(' ')))
                                   .arg(QString::fromLatin1(recvCheck.toHex(' '))));
            return false;
        }
    }

    // 5. 解析长度域，定位数据起始位置
    int pos = head.size() + stationId.size(); // 跳过帧头+设备地址
    if (pos >= recvFrame.size()) {
        emit errorOccurred("解帧失败：帧长度不足，无法解析长度域");
        return false;
    }

    int dataTotalLen = 0;
    if (config.hasLengthField) {
        if (config.lengthFieldBytes == 1) {
            dataTotalLen = static_cast<quint8>(recvFrame[pos++]);
        } else {
            if (pos + 1 >= recvFrame.size()) {
                emit errorOccurred("解帧失败：长度域解析错误");
                return false;
            }
            dataTotalLen = (static_cast<quint8>(recvFrame[pos]) << 8) | static_cast<quint8>(recvFrame[pos+1]);
            pos += 2;
        }
    }

    // 6. 解析STATUS状态字节（商家返回包第1个字节是状态码）
    if (dataTotalLen < 1 || pos >= recvFrame.size()) {
        emit errorOccurred("解帧失败：返回包无状态字节，格式错误");
        return false;
    }
    quint8 statusCode = static_cast<quint8>(recvFrame[pos++]);
    int payloadLen = dataTotalLen - 1; // 减去状态字节，剩余为有效业务数据

    // 7. 提取有效payload
    if (payloadLen > 0 && pos + payloadLen <= recvFrame.size()) {
        payload = recvFrame.mid(pos, payloadLen);
    }

    // 8. 状态码解析与信号发送（完整对齐商家协议文档）
    QString statusDesc;
    switch (statusCode) {
    case 0x00: statusDesc = "命令执行成功"; break;
    case 0x01: statusDesc = "命令操作失败"; break;
    case 0x80: statusDesc = "参数设置成功"; break;
    case 0x81: statusDesc = "参数设置失败"; break;
    case 0x82: statusDesc = "通讯超时"; break;
    case 0x83: statusDesc = "卡不存在/无卡"; break;
    case 0x84: statusDesc = "接收卡数据出错"; break;
    case 0x85: statusDesc = "密码认证没通过"; break;
    case 0x86:
    case 0x87: statusDesc = "未知错误"; break;
    case 0x89: statusDesc = "输入参数/格式错误"; break;
    case 0x8F: statusDesc = "指令代码不存在"; break;
    default: statusDesc = QString("未知状态码 0x%1").arg(statusCode, 2, 16, QChar('0')); break;
    }
    emit frameStatusChanged(statusCode, statusDesc);
    emit logOutput(QString("帧解析完成，状态码:0x%1，描述:%2").arg(statusCode, 2, 16, QChar('0')).arg(statusDesc), "INFO");

    return true;
}

// ==================== 【最终修复】等待完整帧函数，解决编译错误+超时+死机 ====================
QByteArray basic_communication::waitCompleteFrame(int timeout)
{
    QElapsedTimer timer;
    timer.start();

    // 提前预解析帧头帧尾，避免循环内重复计算
    frameConfig config = getFrameConfig();
    QByteArray head = config.getFrameHeadBytes();
    QByteArray tail = config.getFrameTailBytes();

    // 帧头帧尾无效直接返回
    if (head.isEmpty() || tail.isEmpty()) {
        emit errorOccurred("等待帧失败：帧头帧尾配置无效");
        return {};
    }

    // 发送前强制清空缓冲区+处理事件，确保无脏数据
    clearReceiveBuffer();
    QCoreApplication::processEvents(QEventLoop::AllEvents);

    // 循环等待完整帧
    while (timer.elapsed() < timeout) {
        // 锁范围最小化，仅读取缓冲区时加锁，用完立即释放
        QReadLocker lock(&m_rwLock);
        QByteArray bufferCopy = m_receiveBuffer;
        lock.unlock();

        // 严格按协议格式找完整帧，兼容前导脏字节
        int headIdx = bufferCopy.indexOf(head);
        if (headIdx == -1) {
            // 没有帧头，强制处理事件循环，让串口接收信号正常触发
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            QThread::msleep(2);
            continue;
        }

        // 从帧头后找帧尾
        int tailIdx = bufferCopy.indexOf(tail, headIdx + head.size());
        if (tailIdx == -1) {
            // 有帧头无帧尾，继续等待
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            QThread::msleep(2);
            continue;
        }

        // 找到完整帧，二次校验后从缓冲区移除已处理数据
        QWriteLocker writeLock(&m_rwLock);
        headIdx = m_receiveBuffer.indexOf(head);
        tailIdx = m_receiveBuffer.indexOf(tail, headIdx + head.size());
        if (headIdx == -1 || tailIdx == -1) {
            continue;
        }

        // 提取完整帧
        QByteArray completeFrame = m_receiveBuffer.mid(headIdx, tailIdx - headIdx + tail.size());
        // 移除已处理的帧，保留未处理的后续数据
        m_receiveBuffer.remove(0, tailIdx + tail.size());
        writeLock.unlock();

        // 【修复】用正确的logOutput信号输出，解决编译错误
        emit logOutput(QString("提取到完整帧: %1").arg(QString::fromLatin1(completeFrame.toHex(' '))), "RECV");
        return completeFrame;
    }

    // 超时处理，输出当前缓冲区内容，方便定位问题
    QReadLocker lock(&m_rwLock);
    QString bufferContent = QString::fromLatin1(m_receiveBuffer.toHex(' '));
    lock.unlock();

    emit errorOccurred(QString("等待完整帧超时，超时时间:%1ms，当前缓冲区内容:%2").arg(timeout).arg(bufferContent));
    return {};
}
