#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <qtablewidget.h>
#include "basic_communication.h"
#include "read_card.h"
#include "chunk_operation.h"
#include "file_operation.h"
#include <QStandardItemModel>
#include <QStandardItem>
#include <QHash>
#include "iso14443_adapter.h"
QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void refreshSerialPort();
    void openSerialPort();
    void closeSerialPort();
    void updateFrameConfig();

    void onSerialStateChange(bool isopen);
    void onSerialDataReceive(const QByteArray &data);
    void onSerialError(const QString& errorMsg);

    void clearLog();
    void saveLog();
    void appendLog(const QString &content, const QString &level="INFO");

    void sendFindTypeA();
    void sendFindTypeB();

    // 文件系统树视图（高优先级）
    void onRefreshTreeClicked();
    void onCreateDFClicked();
    void onSelectDFClicked();
    void onSelectMFClicked();
    // CPU卡文件操作（高优先级，实际已在file_operation中实现，此处为UI绑定）
    // 注：createKeyFile如果UI有按钮，一并添加
    // 读卡器硬件操作（高优先级）
    void onReadMachineIdClicked();
    void onResetMachineIdClicked();
    void onReadSerialNumberClicked();
    void onResetSerialNumberClicked();
    void onLedOnClicked();
    void onLedOffClicked();
    void onBuzzerOnClicked();
    void onBuzzerOffClicked();
    void onApplyWorkModeClicked();
    // 自定义命令配置集相关槽函数
    void onApplyCmdConfig();       // 生效配置
    void onSaveCmdConfig();       // 生效配置
    void onResetCmdConfig();       // 重置为默认值
    void onCmdTableItemChanged(QTableWidgetItem *item); // 表格单元格编辑校验
    bool sendHardwareCmd(quint8 cmd, const QByteArray &extraData);
    // 从表格收集有效配置，返回 <行号, 命令字> 和 错误列表
    QHash<int, quint8> collectValidCmdCodes(QStringList *errors = nullptr);
    void refreshCmdTable();  // 刷新表格显示
private:
    Ui::MainWindow *ui;
    basic_communication *m_serialPortManager;
    read_card *m_reader;
    chunk_operation *m_chunkOp;
    file_operation *m_fileOp;
    QStandardItemModel *m_fileSystemModel;
    QStandardItem *m_rootItem; // 根节点（MF）
    ISO14443Adapter *m_isoAdapter = nullptr;  // 适配器指针

    void onISO14443ModeToggled(bool enabled);  // 模式切换
    void onSendISO14443Cmd();                    // 发送标准命令
    void onFullReadISO14443();                   // 一键完整读卡
    void onProtocolStep(const QString &step, const QByteArray &tx, const QByteArray &rx);
    void initUI();
    void initConnect();
    bool m_isOperating; // 操作互斥标记，防止并发操作
    void setAllOperationWidgetEnabled(bool isEnable); // 按钮批量控制函数
    void setTableViewCmdSetInit();
    //用户修改命令集后将命令集存储在这个变量中
    QStringList cmdset;
    QStringList coreset;

};

#endif // MAINWINDOW_H
