#include "read_card.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

read_card::read_card(basic_communication *comm, QObject *parent)
    : QObject(parent), m_comm(comm) {}

QByteArray read_card::sendCmd(const QByteArray &cmd)
{
    if (!m_comm->isOpenCom()) return {};

    // 自动使用通用协议组帧
    QByteArray frame = m_comm->buildGeneralFrame(cmd);
    emit logOutput("发送帧: " + frame.toHex(' '), "SEND");

    m_comm->readAllBuffer();
    m_comm->sendData(frame);

    QByteArray resp = m_comm->waitCompleteFrame(800);
    if (resp.isEmpty()) {
        emit logOutput("超时无响应", "ERROR");
        return {};
    }

    emit logOutput("接收帧: " + resp.toHex(' '), "RECV");
    QByteArray payload;
    m_comm->parseGeneralFrame(resp, payload);
    return payload;
}

// read_card.cpp
void read_card::findUIDTypeA()
{
    emit logOutput("开始寻卡 TypeA", "INFO");
    QByteArray cmd = QByteArray::fromHex("01 02");
    QByteArray data = sendCmd(cmd);
    if (!data.isEmpty() && data.size() >= 1 && static_cast<quint8>(data[0]) == 0x00) {
        // 状态码0x00才是成功，剩余数据是UID（但此命令返回85可能不是UID）
        emit logOutput("寻卡成功 UID: " + data.mid(1).toHex(' '), "INFO");
        emit cardFound();
    } else {
        emit logOutput("寻卡失败，状态码: " + (data.isEmpty() ? QString("无响应") : QString("0x%1").arg(static_cast<quint8>(data[0]), 2, 16, QChar('0'))), "ERROR");
    }
}

// TypeB 寻卡
void read_card::findUIDTypeB()
{
    emit logOutput("开始寻卡 TypeB", "INFO");
    QByteArray cmd = QByteArray::fromHex("01 03");
    QByteArray data = sendCmd(cmd);
    if (!data.isEmpty()) {
        emit logOutput("寻卡成功 PUPI: " + data.toHex(' '), "INFO");
        emit cardFound();
    }
}
