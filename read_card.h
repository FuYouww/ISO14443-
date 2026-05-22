#ifndef READ_CARD_H
#define READ_CARD_H

#include <QObject>
#include "basic_communication.h"

class read_card : public QObject
{
    Q_OBJECT
public:
    explicit read_card(basic_communication *comm, QObject *parent = nullptr);

    void findUIDTypeA();
    void findUIDTypeB();

signals:
    void logOutput(const QString &content, const QString &level);
    void cardFound();

private:
    basic_communication *m_comm;
    QByteArray sendCmd(const QByteArray &cmd);
};

#endif // READ_CARD_H
