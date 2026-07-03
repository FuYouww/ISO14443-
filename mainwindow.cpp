// 读卡器硬件命令常量（假设商家协议）
#define CMD_READ_ID        0x01
#define CMD_RESET_ID       0x02
#define CMD_READ_SN        0x03
#define CMD_RESET_SN       0x04
#define CMD_LED_ON         0x08
#define CMD_LED_OFF        0x09
#define CMD_BUZZER_ON      0x0A
#define CMD_BUZZER_OFF     0x0B
#define CMD_SET_MODE_FIND  0x0C
#define CMD_SET_MODE_CMD   0x0D


#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QMessageBox>
#include <QFileDialog>
#include <QDateTime>
#include <QCoreApplication>
#include <QFile>
#include <QInputDialog>
#include <QOperatingSystemVersion>
#include <QSysInfo>
#include "cmd_config_manager.h"
// 新增：操作互斥标记，防止并发操作导致死机
#define LOCK_OPERATION() if(m_isOperating) { appendLog("操作正在执行中，请勿重复点击", "WARN"); return; } m_isOperating = true; setAllOperationWidgetEnabled(false);
#define UNLOCK_OPERATION() m_isOperating = false; setAllOperationWidgetEnabled(true);

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_serialPortManager(basic_communication::getInstance())
    , m_reader(new read_card(m_serialPortManager, this))
    , m_isOperating(false) // 初始化操作互斥标记
{
    ui->setupUi(this);
    m_chunkOp = new chunk_operation(m_serialPortManager, this);
    m_fileOp = new file_operation(m_serialPortManager, this);
    setWindowTitle("通用NFC读卡器 - 万能协议版");
    initUI();
    initConnect();
    setTableViewCmdSetInit();
}

MainWindow::~MainWindow()
{
    // 退出前先关闭串口，释放资源
    m_serialPortManager->closeCom();
    delete ui;
}

void MainWindow::initUI()
{
    m_fileSystemModel = new QStandardItemModel(this);
    m_rootItem = new QStandardItem("主文件（MF）");
    m_rootItem->setData("MF", Qt::UserRole); // 存储类型
    m_fileSystemModel->appendRow(m_rootItem);
    ui->treeView_file->setModel(m_fileSystemModel);
    ui->treeView_file->expandAll();

    // 串口参数下拉框初始化
    ui->comboBox_rate->addItems({"9600","19200","38400","57600","115200"});
    ui->comboBox_rate->setCurrentText("9600"); // 【协议强制默认】115200波特率
    ui->comboBox_data->addItems({"5","6","7","8"});
    ui->comboBox_data->setCurrentText("8"); // 【协议固定】8位数据位
    ui->comboBox_stop->addItems({"1","1.5","2"});
    ui->comboBox_stop->setCurrentText("1"); // 【协议固定】1位停止位
    ui->comboBox_pairy->addItems({"无","奇校验","偶校验"});
    ui->comboBox_pairy->setCurrentText("无"); // 【协议默认】无校验

    // 协议配置下拉框初始化
    ui->comboBox_frame_check->addItems({"无","异或校验","8位和校验","CRC16-MODBUS","CRC16_CCITT"});
    ui->comboBox_frame_check->setCurrentText("异或校验"); // 【协议固定】异或校验
    ui->comboBox_deal_location->addItems({"帧头后","帧尾前","校验位前"});
    ui->comboBox_deal_location->setCurrentText("帧头后"); // 【协议固定】长度域在帧头后
    ui->comboBox_deal_rule->addItems({"数据段长度","全帧总长度","数据段+1"});
    ui->comboBox_deal_rule->setCurrentText("数据段长度"); // 【协议固定】长度=CMD+DATA总长度

    refreshSerialPort();
    ui->pushButton_con_close->setEnabled(false);
    ui->lineEdit_frame_content->setText("AA"); // 【协议固定】帧头0xAA
    ui->lineEdit_frame_content_tail->setText("BB"); // 【协议固定】帧尾0xBB
    ui->checkBox_length->setChecked(true); // 【协议固定】启用长度域

     initCmdModeCombo();
    //命令集长度初始化
    //ui->tableWidget_cmd_set->
    // 初始状态：串口未打开，禁用所有卡操作按钮
    setAllOperationWidgetEnabled(false);
}
void MainWindow::initCmdModeCombo()
{
    ui->comboBox_cmd_mode->clear();
    // 填充下拉框：value 关联 CmdMode 枚举
    ui->comboBox_cmd_mode->addItem("自定义集成命令（厂商协议）",
                                   static_cast<int>(CmdMode::CustomIntegration));
    ui->comboBox_cmd_mode->addItem("ISO14443标准命令（标准帧）",
                                   static_cast<int>(CmdMode::ISO14443Standard));
    ui->comboBox_cmd_mode->addItem("自定义帧结构（扩展）",
                                   static_cast<int>(CmdMode::CustomFrame));

    // 默认选中自定义集成（兼容现有逻辑）
    ui->comboBox_cmd_mode->setCurrentIndex(0);

    // 初始状态：只显示厂商命令表格
    ui->tableWidget_iso14443cmd_set->setVisible(false);
    ui->tableWidget_cmd_set->setVisible(true);
}
void MainWindow::setTableViewCmdSetInit()
{
    // 获取配置管理器单例
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();
    QList<CmdItem> cmdList = cmdMgr->getAllCmdItems();

    // 表格初始化：行数=功能数量，列数固定3列
    ui->tableWidget_cmd_set->setRowCount(cmdList.size());
    ui->tableWidget_cmd_set->setColumnCount(4);
    ui->tableWidget_cmd_set->setMinimumHeight(270);

    // 列标题
    QStringList columItem={"功能名称","命令字","默认值","实现方式"};
    ui->tableWidget_cmd_set->setHorizontalHeaderLabels(columItem);

    // 循环填充表格
    for(int i=0; i<cmdList.size(); i++)
    {
        const CmdItem &item = cmdList[i];
        // 第一列：功能名称（只读）
        QTableWidgetItem *nameItem = new QTableWidgetItem(item.funcName);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        ui->tableWidget_cmd_set->setItem(i, 0, nameItem);

        // 第二列：当前命令字（可编辑，十六进制显示）
        QTableWidgetItem *cmdItem = new QTableWidgetItem(QString("%1").arg(item.cmdCode, 2, 16, QChar('0')).toUpper());
        ui->tableWidget_cmd_set->setItem(i, 1, cmdItem);

        // 第三列：默认值（只读，十六进制显示）
        QTableWidgetItem *defItem = new QTableWidgetItem(QString("%1").arg(item.defaultCmdCode, 2, 16, QChar('0')).toUpper());
        defItem->setFlags(defItem->flags() & ~Qt::ItemIsEditable);
        ui->tableWidget_cmd_set->setItem(i, 2, defItem);

        QTableWidgetItem *implItem = new QTableWidgetItem();
        switch(item.func) {
        case CmdFunction::DecrementValue:
        case CmdFunction::IncrementValue:
        case CmdFunction::InitValueBlock:
            implItem->setText("软件模拟(依赖写块)");
            implItem->setToolTip("此功能通过软件实现，实际发送的是'写块'命令(0x21)，修改本行命令字无效");
            implItem->setFlags(implItem->flags() & ~Qt::ItemIsEditable);
            implItem->setBackground(QColor(255, 255, 200)); // 黄色背景警示
            break;
        default:
            implItem->setText("硬件命令");
            implItem->setToolTip("直接发送对应命令字到读卡器");
        }
        ui->tableWidget_cmd_set->setItem(i, 3, implItem);
    }

    // 表格优化
    ui->tableWidget_cmd_set->horizontalHeader()->setStretchLastSection(true);

    // 绑定单元格编辑信号
    connect(ui->tableWidget_cmd_set, &QTableWidget::itemChanged, this, &MainWindow::onCmdTableItemChanged, Qt::UniqueConnection);

    // 系统命令集表格原有逻辑完全不变
    ui->tableWidget_core_set->setRowCount(6);
    ui->tableWidget_core_set->setColumnCount(3);
    QStringList columItem1={"功能名称","命令字","默认值"};
    ui->tableWidget_core_set->setHorizontalHeaderLabels(columItem);
    QStringList rowItem1 = {
        "读卡器复位",
        "设置波特率",
        "获取固件版本",
        "蜂鸣器控制",
        "天线开关控制",
        "读卡器重启"
    };
    QStringList defaultCmd1 = {
        "01", "02", "07", "08", "09", "0A"
    };
    for(int i=0; i<rowItem1.size(); i++)
    {
        QTableWidgetItem *nameItem = new QTableWidgetItem(rowItem1[i]);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        ui->tableWidget_core_set->setItem(i, 0, nameItem);
        QTableWidgetItem *cmdItem = new QTableWidgetItem(defaultCmd1[i]);
        ui->tableWidget_core_set->setItem(i, 1, cmdItem);
        QTableWidgetItem *defItem = new QTableWidgetItem(defaultCmd1[i]);
        defItem->setFlags(defItem->flags() & ~Qt::ItemIsEditable);
        ui->tableWidget_core_set->setItem(i, 2, defItem);
    }
    ui->tableWidget_core_set->horizontalHeader()->setStretchLastSection(true);
    ui->tableWidget_core_set->setMinimumHeight(180);
}
void MainWindow::setISO14443CmdTableInit()
{
    // 定义ISO14443标准命令库（含数据段模板）
    m_isoCmdList = {
        {"REQA",          0x26, "",                    "请求A型卡，无数据段",       false},
        {"WUPA",          0x52, "",                    "唤醒A型卡，无数据段",       false},
        {"ANTICOLL_CL1",  0x93, "nvb:1",               "防冲突循环1（NVB=0x20）",   false},
        {"SELECT_CL1",    0x93, "uid:4",               "选卡循环1（4字节UID）",       false},
        {"AUTH_A",        0x60, "block:1,key:6",       "认证KeyA（块号+6字节密钥）", false},
        {"AUTH_B",        0x61, "block:1,key:6",       "认证KeyB（块号+6字节密钥）", false},
        {"READ",          0x30, "block:1",             "读块（1字节块地址）",         true},
        {"WRITE",         0xA0, "block:1,data:16",     "写块（块地址+16字节数据）",   true},
        {"HLTA",          0x50, "",                    "休眠卡，无数据段",           false},
        {"DECREMENT",     0xC0, "block:1,value:4",     "减值（块地址+4字节数值）",    true},
        {"INCREMENT",     0xC1, "block:1,value:4",     "增值（块地址+4字节数值）",    true}
    };

    QTableWidget *table = ui->tableWidget_iso14443cmd_set;
    table->clear();
    table->setRowCount(m_isoCmdList.size());
    table->setColumnCount(5);
    table->setHorizontalHeaderLabels({"命令名称", "命令码", "数据段模板", "需认证", "描述"});

    for (int i = 0; i < m_isoCmdList.size(); ++i) {
        const ISO14443CmdItem &item = m_isoCmdList[i];

        // 第0列：命令名称（只读）
        QTableWidgetItem *nameItem = new QTableWidgetItem(item.name);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        table->setItem(i, 0, nameItem);

        // 第1列：命令码（十六进制，只读）
        QTableWidgetItem *codeItem = new QTableWidgetItem(
            QString("0x%1").arg(item.isoCode, 2, 16, QChar('0')).toUpper());
        codeItem->setFlags(codeItem->flags() & ~Qt::ItemIsEditable);
        table->setItem(i, 1, codeItem);

        // 第2列：数据段模板（只读，用于提示用户需要填什么参数）
        QTableWidgetItem *tmplItem = new QTableWidgetItem(item.dataTemplate);
        tmplItem->setFlags(tmplItem->flags() & ~Qt::ItemIsEditable);
        tmplItem->setBackground(QColor(230, 240, 255)); // 淡蓝底提示
        table->setItem(i, 2, tmplItem);

        // 第3列：是否需要前置认证
        QTableWidgetItem *authItem = new QTableWidgetItem(item.needAuth ? "是" : "否");
        authItem->setFlags(authItem->flags() & ~Qt::ItemIsEditable);
        table->setItem(i, 3, authItem);

        // 第4列：描述
        QTableWidgetItem *descItem = new QTableWidgetItem(item.description);
        descItem->setFlags(descItem->flags() & ~Qt::ItemIsEditable);
        table->setItem(i, 4, descItem);
    }

    table->horizontalHeader()->setStretchLastSection(true);
    table->resizeColumnsToContents();
    table->setMinimumHeight(300);

    appendLog(QString("ISO14443命令表格已加载，共%1条标准命令").arg(m_isoCmdList.size()), "INFO");
}
void MainWindow::onCmdModeChanged(int index)
{
    CmdMode mode = static_cast<CmdMode>(ui->comboBox_cmd_mode->currentData().toInt());

    appendLog(QString("=== 命令模式切换为：%1 ===").arg(ui->comboBox_cmd_mode->currentText()), "INFO");

    switch (mode) {
    case CmdMode::CustomIntegration:
        // 显示厂商命令表格，隐藏ISO表格
        ui->tableWidget_cmd_set->setVisible(true);
        ui->tableWidget_iso14443cmd_set->setVisible(false);
        break;

    case CmdMode::ISO14443Standard:
        // 显示ISO表格，隐藏厂商表格
        ui->tableWidget_cmd_set->setVisible(false);
        ui->tableWidget_iso14443cmd_set->setVisible(true);
        setISO14443CmdTableInit();  // 刷新/初始化ISO命令集
        break;

    case CmdMode::CustomFrame:
        // 预留：可在此启用自定义模板编辑器
        ui->tableWidget_cmd_set->setVisible(false);
        ui->tableWidget_iso14443cmd_set->setVisible(true);
        appendLog("自定义帧结构模式：当前使用ISO14443表格作为基础，支持模板编辑", "WARN");
        setISO14443CmdTableInit();
        break;
    }
}
// ==================== 【核心】数据段构建：根据模板字符串生成二进制数据段 ====================
QByteArray MainWindow::buildDataSegment(const QString &templateStr,
                                        const QHash<QString, QByteArray> &fieldValues)
{
    QByteArray segment;
    if (templateStr.isEmpty()) return segment;

    // 模板格式： "fieldName:length,fieldName2:length2"
    QStringList fields = templateStr.split(",", Qt::SkipEmptyParts);

    for (const QString &field : fields) {
        QStringList parts = field.split(":");
        if (parts.size() != 2) continue;

        QString fieldName = parts[0].trimmed();
        int fieldLen = parts[1].trimmed().toInt();

        QByteArray value = fieldValues.value(fieldName);

        // 如果用户未提供，尝试从UI控件自动获取
        if (value.isEmpty()) {
            value = collectFieldValues(templateStr).value(fieldName);
        }

        // 按指定长度截取或填充
        if (value.size() > fieldLen) {
            value = value.left(fieldLen); // 截断
        } else if (value.size() < fieldLen) {
            value.append(QByteArray(fieldLen - value.size(), '\x00')); // 补零
        }

        segment.append(value);
    }

    return segment;
}

// 辅助：从现有UI控件自动提取参数字段（兼容现有UI）
QHash<QString, QByteArray> MainWindow::collectFieldValues(const QString &templateStr)
{
    QHash<QString, QByteArray> values;

    // 根据模板中出现的字段名，从现有UI控件提取
    if (templateStr.contains("block")) {
        int sector = ui->spinBox_sectors->value();
        int block = ui->spinBox_block_number->value();
        quint8 addr = static_cast<quint8>(sector * 4 + block);
        values.insert("block", QByteArray(1, static_cast<char>(addr)));
        values.insert("blkAddr", QByteArray(1, static_cast<char>(addr))); // 别名兼容
    }

    if (templateStr.contains("key")) {
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text() : ui->lineEdit_key_B->text();
        keyStr.remove(" ");
        values.insert("key", QByteArray::fromHex(keyStr.toLatin1()));
    }

    if (templateStr.contains("data")) {
        QString dataStr = ui->lineEdit_write_chunk->text().remove(" ");
        values.insert("data", QByteArray::fromHex(dataStr.toLatin1()));
    }

    if (templateStr.contains("value")) {
        quint32 val = ui->lineEdit_value_change->text().toUInt();
        QByteArray valBytes;
        valBytes.append(static_cast<char>(val & 0xFF));
        valBytes.append(static_cast<char>((val >> 8) & 0xFF));
        valBytes.append(static_cast<char>((val >> 16) & 0xFF));
        valBytes.append(static_cast<char>((val >> 24) & 0xFF));
        values.insert("value", valBytes); // 小端序4字节
    }

    if (templateStr.contains("mode")) {
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        values.insert("mode", QByteArray(1, isKeyA ? '\x00' : '\x02'));
    }

    if (templateStr.contains("uid")) {
        // 从显示框或缓存获取UID（简化处理）
        QString uidStr = ui->textEdit_data_show->toPlainText().remove(" ").left(8);
        values.insert("uid", QByteArray::fromHex(uidStr.toLatin1()));
    }

    if (templateStr.contains("nvb")) {
        values.insert("nvb", QByteArray(1, '\x20')); // 防冲突默认NVB=0x20
    }

    return values;
}
void MainWindow::onSendCommandClicked()
{
    LOCK_OPERATION();

    CmdMode mode = static_cast<CmdMode>(ui->comboBox_cmd_mode->currentData().toInt());
    int currentRow = -1;

    if (mode == CmdMode::CustomIntegration) {
        currentRow = ui->tableWidget_cmd_set->currentRow();
    } else {
        currentRow = ui->tableWidget_iso14443cmd_set->currentRow();
    }

    if (currentRow < 0) {
        appendLog("请先选择一条命令", "WARN");
        UNLOCK_OPERATION();
        return;
    }

    switch (mode) {
    case CmdMode::CustomIntegration: {
        // 模式0：走现有厂商命令流程（复用 CmdConfigManager）
        CmdFunction func = static_cast<CmdFunction>(currentRow);
        quint8 cmdCode = CmdConfigManager::getInstance()->getCmdCode(func);
        appendLog(QString("发送自定义集成命令：功能=%1, 命令字=0x%2")
                      .arg(currentRow).arg(cmdCode, 2, 16, QChar('0')), "INFO");
        // 此处可复用现有按钮逻辑，或调用 chunk_operation 的对应接口
        // 示例：直接通过 sendChunkCmd 发送（需要暴露接口或反射调用）
        break;
    }

    case CmdMode::ISO14443Standard: {
        // 模式1：构建ISO14443标准数据段并发送
        if (currentRow >= m_isoCmdList.size()) break;
        const ISO14443CmdItem &item = m_isoCmdList[currentRow];

        // 检查认证状态
        if (item.needAuth && m_isoAdapter && !m_isoAdapter->isAuthenticated()) {
            appendLog("该命令需要前置认证，请先执行 AUTH_A / AUTH_B", "ERROR");
            UNLOCK_OPERATION();
            return;
        }

        // 构建数据段：CMD + 参数
        QByteArray dataSegment;
        dataSegment.append(static_cast<char>(item.isoCode));
        dataSegment.append(buildDataSegment(item.dataTemplate, QHash<QString, QByteArray>()));

        appendLog(QString("构建ISO14443数据段：CMD=0x%1, DATA=%2")
                      .arg(item.isoCode, 2, 16, QChar('0'))
                      .arg(QString::fromLatin1(dataSegment.toHex(' '))), "SEND");

        // 发送方式A：直接通过 basic_communication 发送原始帧（标准短帧）
        // 发送方式B：通过 ISO14443Adapter 发送（推荐，含协议步骤日志）
        if (m_isoAdapter) {
            // 根据命令类型调用对应适配器接口
            switch (item.isoCode) {
            case 0x26: { // REQA
                QByteArray atqa;
                m_isoAdapter->requestA(atqa);
                break;
            }
            case 0x60: { // AUTH_A
                int block = ui->spinBox_sectors->value() * 4 + ui->spinBox_block_number->value();
                QString keyStr = ui->radioButton_keyA_chunk->isChecked() ?
                                     ui->lineEdit_key_A->text() : ui->lineEdit_key_B->text();
                keyStr.remove(" ");
                m_isoAdapter->authenticate(block, true, QByteArray::fromHex(keyStr.toLatin1()));
                break;
            }
            case 0x30: { // READ
                int block = ui->spinBox_sectors->value() * 4 + ui->spinBox_block_number->value();
                QByteArray data;
                m_isoAdapter->readBlock(block, data);
                break;
            }
            case 0xA0: { // WRITE
                int block = ui->spinBox_sectors->value() * 4 + ui->spinBox_block_number->value();
                QString dataStr = ui->lineEdit_write_chunk->text().remove(" ");
                m_isoAdapter->writeBlock(block, QByteArray::fromHex(dataStr.toLatin1()));
                break;
            }
            case 0x50: { // HLTA
                m_isoAdapter->halt();
                break;
            }
            default:
                // 未适配的命令直接透传
                m_serialPortManager->sendData(dataSegment);
                break;
            }
        }
        break;
    }

    case CmdMode::CustomFrame:
        appendLog("自定义帧结构模式：请使用数据段模板编辑器配置字段", "INFO");
        break;
    }

    UNLOCK_OPERATION();
}
void MainWindow::initConnect()
{
    // 基础串口操作按钮
    connect(ui->pushButton_com_open, &QPushButton::clicked, this, &MainWindow::openSerialPort, Qt::QueuedConnection);
    connect(ui->pushButton_con_close, &QPushButton::clicked, this, &MainWindow::closeSerialPort, Qt::QueuedConnection);
    connect(ui->pushButton_reclear, &QPushButton::clicked, this, &MainWindow::refreshSerialPort, Qt::QueuedConnection);
    connect(ui->pushButton_clear, &QPushButton::clicked, this, &MainWindow::clearLog, Qt::QueuedConnection);
    connect(ui->pushButton_save, &QPushButton::clicked, this, &MainWindow::saveLog, Qt::QueuedConnection);


    connect(m_serialPortManager, &basic_communication::comStateChanged, this, &MainWindow::onSerialStateChange, Qt::QueuedConnection);
    connect(m_serialPortManager, &basic_communication::errorOccurred, this, &MainWindow::onSerialError, Qt::QueuedConnection);

    m_isoAdapter = new ISO14443Adapter(m_serialPortManager, this);
    // 绑定协议步骤日志
    connect(m_isoAdapter, &ISO14443Adapter::protocolStep,
            this, &MainWindow::onProtocolStep, Qt::QueuedConnection);
    connect(m_isoAdapter, &ISO14443Adapter::logOutput,
            this, &MainWindow::appendLog, Qt::QueuedConnection);
    connect(m_isoAdapter, &ISO14443Adapter::errorOccurred,
            this, [this](const QString &err){ appendLog(err, "ERROR"); }, Qt::QueuedConnection);
    // 寻卡操作
    connect(ui->pushButton_typeA_findcard, &QPushButton::clicked, this, &MainWindow::sendFindTypeA, Qt::QueuedConnection);
    connect(ui->pushButton_typeB_findcard, &QPushButton::clicked, this, &MainWindow::sendFindTypeB, Qt::QueuedConnection);

    // 全局日志信号绑定
    connect(m_reader, &read_card::logOutput, this, &MainWindow::appendLog, Qt::QueuedConnection);
    connect(m_chunkOp, &chunk_operation::logOutput, this, &MainWindow::appendLog, Qt::QueuedConnection);
    connect(m_fileOp, &file_operation::logOutput, this, &MainWindow::appendLog, Qt::QueuedConnection);

    // 数据更新信号绑定
    connect(m_chunkOp, &chunk_operation::blockDataUpdated, this, [this](const QByteArray &uid, const QByteArray &blockData){
        QString showText = QString("卡号：%1\n块数据：%2")
                               .arg(QString::fromLatin1(uid.toHex(' ')).toUpper())
                               .arg(QString::fromLatin1(blockData.toHex(' ')).toUpper());
        ui->textEdit_data_show->setText(showText);
        appendLog(QString("读卡数据已更新到显示框，卡号:%1").arg(QString::fromLatin1(uid.toHex(' ')).toUpper()), "INFO");
    }, Qt::QueuedConnection);

    connect(m_fileOp, &file_operation::binaryDataUpdated, this, [this](const QByteArray &data){
        ui->textEdit_data_show->setText(data.toHex(' '));
        appendLog("二进制数据已更新到显示框", "INFO");
    }, Qt::QueuedConnection);

    connect(m_fileOp, &file_operation::cardResetSuccess, this, [this](const QByteArray &atr){
        appendLog("卡复位成功，ATR: " + atr.toHex(' '), "INFO");
    }, Qt::QueuedConnection);

    // -------------------------- 块操作UI按钮绑定--------------------------
    // 1. 读取卡号UID按钮
    connect(ui->btn_readUID, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行读取卡UID操作 ===", "INFO");
        bool result = m_chunkOp->readCardUID();
        appendLog(QString("读取卡UID操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    // 2. halt休眠卡按钮
    connect(ui->btn_haltCard, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行Halt休眠卡操作 ===", "INFO");
        bool result = m_chunkOp->haltCard();
        appendLog(QString("Halt休眠卡操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    // 3. 验证密钥按钮
    connect(ui->pushButton_verifykey, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行密钥验证操作 ===", "INFO");

        // 1. 获取UI参数
        int sector = ui->spinBox_sectors->value();
        int block = ui->spinBox_block_number->value();
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        quint8 globalBlockAddr = static_cast<quint8>(sector * 4 + block);

        // 2. 读取密钥并转换
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text().remove(" ") : ui->lineEdit_key_B->text().remove(" ");
        QByteArray key = QByteArray::fromHex(keyStr.toLatin1());

        // 3. 输出详细参数到日志
        appendLog(QString("操作参数：扇区=%1，块号=%2，全局块地址=%3，密钥类型=%4，密钥内容=%5")
                      .arg(sector).arg(block).arg(globalBlockAddr)
                      .arg(isKeyA ? "KEYA" : "KEYB").arg(keyStr), "INFO");

        // 4. 合法性校验
        if (key.size() != 6) {
            appendLog("验证失败：密钥长度错误，必须为6字节（12个十六进制字符）", "ERROR");
            UNLOCK_OPERATION();
            return;
        }

        // 5. 执行验证
        bool result = m_chunkOp->verifyKey(sector, block, isKeyA, key);
        appendLog(QString("密钥验证操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    // 4. 读块按钮
    connect(ui->pushButton_read_card, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行读块操作 ===", "INFO");

        // 1. 获取UI参数
        int sector = ui->spinBox_sectors->value();
        int block = ui->spinBox_block_number->value();
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        quint8 globalBlockAddr = static_cast<quint8>(sector * 4 + block);

        // 2. 读取密钥
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text().remove(" ") : ui->lineEdit_key_B->text().remove(" ");
        QByteArray key = QByteArray::fromHex(keyStr.toLatin1());

        // 3. 输出详细参数
        appendLog(QString("操作参数：扇区=%1，块号=%2，全局块地址=%3，密钥类型=%4，密钥内容=%5")
                      .arg(sector).arg(block).arg(globalBlockAddr)
                      .arg(isKeyA ? "KEYA" : "KEYB").arg(keyStr), "INFO");

        // 4. 合法性校验
        if (key.size() != 6) {
            appendLog("读块失败：密钥长度错误，必须为6字节（12个十六进制字符）", "ERROR");
            UNLOCK_OPERATION();
            return;
        }
        if (globalBlockAddr > 63) {
            appendLog("读块失败：块地址超出范围，M1 S50卡最大块地址为63", "ERROR");
            UNLOCK_OPERATION();
            return;
        }

        // 5. 清空显示框，执行读块
        ui->textEdit_data_show->clear();
        QByteArray result = m_chunkOp->readBlock(sector, block, isKeyA, key);
        appendLog(QString("读块操作完成，结果:%1").arg(result.isEmpty() ? "失败" : "成功"), result.isEmpty() ? "ERROR" : "INFO");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    // 5. 写块按钮
    connect(ui->pushButton_write_card, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行写块操作 ===", "INFO");

        // 1. 获取UI参数
        int sector = ui->spinBox_sectors->value();
        int block = ui->spinBox_block_number->value();
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        quint8 globalBlockAddr = static_cast<quint8>(sector * 4 + block);

        // 2. 读取密钥和写卡数据
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text().remove(" ") : ui->lineEdit_key_B->text().remove(" ");
        QByteArray key = QByteArray::fromHex(keyStr.toLatin1());
        QString dataStr = ui->lineEdit_write_chunk->text().remove(" ");
        QByteArray writeData = QByteArray::fromHex(dataStr.toLatin1());

        // 3. 输出详细参数
        appendLog(QString("操作参数：扇区=%1，块号=%2，全局块地址=%3，密钥类型=%4，密钥内容=%5，待写入数据=%6")
                      .arg(sector).arg(block).arg(globalBlockAddr)
                      .arg(isKeyA ? "KEYA" : "KEYB").arg(keyStr).arg(dataStr), "INFO");

        // 4. 合法性校验
        if (key.size() != 6) {
            appendLog("写块失败：密钥长度错误，必须为6字节（12个十六进制字符）", "ERROR");
            UNLOCK_OPERATION();
            return;
        }
        if (writeData.size() != 16) {
            appendLog(QString("写块失败：数据长度错误，必须为16字节，当前长度%1字节").arg(writeData.size()), "ERROR");
            UNLOCK_OPERATION();
            return;
        }
        if (globalBlockAddr == 0) {
            appendLog("写块失败：禁止写入扇区0块0，该块为厂商只读块", "ERROR");
            UNLOCK_OPERATION();
            return;
        }
        if (globalBlockAddr > 63) {
            appendLog("写块失败：块地址超出范围，M1 S50卡最大块地址为63", "ERROR");
            UNLOCK_OPERATION();
            return;
        }
        if (block == 3) {
            appendLog("WARN：当前操作的是扇区密钥控制块，错误操作会导致扇区永久锁死", "WARN");
        }

        // 5. 执行写块
        bool result = m_chunkOp->writeBlock(sector, block, isKeyA, key, writeData);
        appendLog(QString("写块操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    // 6. 初始化值块按钮
    connect(ui->pushButton_initialize, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行值块初始化操作 ===", "INFO");

        // 1. 获取UI参数
        int sector = ui->spinBox_sectors->value();
        int block=ui->spinBox_block_number->value();
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text().remove(" ") : ui->lineEdit_key_B->text().remove(" ");
        QByteArray key = QByteArray::fromHex(keyStr.toLatin1());

        // 2. 输出参数
        appendLog(QString("操作参数：扇区=%1，密钥类型=%2，密钥内容=%3")
                      .arg(sector).arg(isKeyA ? "KEYA" : "KEYB").arg(keyStr), "INFO");

        // 3. 合法性校验
        if (key.size() != 6) {
            appendLog("初始化失败：密钥长度错误，必须为6字节（12个十六进制字符）", "ERROR");
            UNLOCK_OPERATION();
            return;
        }
        if (sector < 0 || sector > 15) {
            appendLog("初始化失败：扇区号超出范围，M1 S50卡最大扇区号为15", "ERROR");
            UNLOCK_OPERATION();
            return;
        }

        // 4. 弹窗获取初始值
        bool ok = false;
        quint32 initValue = QInputDialog::getInt(this, "初始化值块", "请输入初始值（4字节整数）", 0, -2147483647, 2147483647, 1, &ok);
        if (!ok) {
            appendLog("用户取消初始化操作", "INFO");
            UNLOCK_OPERATION();
            return;
        }
        appendLog(QString("待写入初始值：%1（0x%2）").arg(initValue).arg(initValue, 8, 16, QChar('0')), "INFO");

        // 5. 执行初始化
        bool result = m_chunkOp->initValueBlock(sector, 1,isKeyA, key, initValue);
        appendLog(QString("值块初始化操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);
    connect(ui->pushButton_decrement, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 执行值块减值操作 ===", "INFO");

        int sector = ui->spinBox_sectors->value();
        int block = ui->spinBox_block_number->value();
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text() : ui->lineEdit_key_B->text();
        keyStr.remove(" ");
        QByteArray key = QByteArray::fromHex(keyStr.toLatin1());

        // 获取减值数值（从lineEdit_value_change或spinBox）
        quint32 decValue = ui->lineEdit_value_change->text().toUInt();

        bool ret = m_chunkOp->decrementValue(sector, block, isKeyA, key, decValue);
        UNLOCK_OPERATION();
    });
    connect(ui->pushButton_increment, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 执行值块增值操作 ===", "INFO");

        int sector = ui->spinBox_sectors->value();
        int block = ui->spinBox_block_number->value();
        bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
        QString keyStr = isKeyA ? ui->lineEdit_key_A->text() : ui->lineEdit_key_B->text();
        keyStr.remove(" ");
        QByteArray key = QByteArray::fromHex(keyStr.toLatin1());

        // 获取减值数值（从lineEdit_value_change或spinBox）
        quint32 decValue = ui->lineEdit_value_change->text().toUInt();

        bool ret = m_chunkOp->incrementValue(sector, block, isKeyA, key, decValue);
        UNLOCK_OPERATION();
    });
    connect(m_chunkOp, &chunk_operation::valueDecremented, this,
            [this](const QByteArray &uid, quint32 newVal){
                appendLog(QString("减值完成 - UID:%1 当前值:%2").arg(QString(uid.toHex(' '))).arg(QString(newVal)), "INFO");
            });
    // -------------------------- 文件系统卡操作按钮绑定 --------------------------
    connect(ui->btn_reset_card, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        bool isTypeA = ui->radioButton_protocol_A->isChecked();
        appendLog(QString("=== 开始执行%1卡复位操作 ===").arg(isTypeA ? "TypeA" : "TypeB"), "INFO");
        bool result = m_fileOp->resetCard(isTypeA);
        appendLog(QString("卡复位操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    connect(ui->btn_external_auth, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行外部认证操作 ===", "INFO");
        QString hexStr = ui->textEdit_data_show->toPlainText().remove(" ");
        QByteArray authData = QByteArray::fromHex(hexStr.toLatin1());
        appendLog(QString("认证数据：%1").arg(hexStr), "INFO");
        bool result = m_fileOp->externalAuth(authData);
        appendLog(QString("外部认证操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);
    connect(ui->btn_select_mf, &QPushButton::clicked,
            this, &MainWindow::onSelectMFClicked, Qt::QueuedConnection);
    connect(ui->btn_read_binary, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行读二进制操作 ===", "INFO");
        quint16 offset = 0;
        quint8 len = 16;
        appendLog(QString("操作参数：偏移量=0x%1，长度=%2字节").arg(offset, 4, 16, QChar('0')).arg(len), "INFO");
        QByteArray result = m_fileOp->readBinary(offset, len);
        appendLog(QString("读二进制操作完成，结果:%1").arg(result.isEmpty() ? "失败" : "成功"), result.isEmpty() ? "ERROR" : "INFO");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    connect(ui->btn_write_binary, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行写二进制操作 ===", "INFO");
        quint16 offset = 0;
        QString hexStr = ui->textEdit_data_show->toPlainText().remove(" ");
        QByteArray data = QByteArray::fromHex(hexStr.toLatin1());
        appendLog(QString("操作参数：偏移量=0x%1，数据长度=%2字节，数据内容=%3")
                      .arg(offset, 4, 16, QChar('0')).arg(data.size()).arg(hexStr), "INFO");
        bool result = m_fileOp->writeBinary(offset, data);
        appendLog(QString("写二进制操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    connect(ui->btn_erase_file, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行擦除文件操作 ===", "INFO");
        quint16 fileId = ui->spinBox_target_file_id->value();
        appendLog(QString("操作参数：文件ID=0x%1").arg(fileId, 4, 16, QChar('0')), "INFO");
        bool result = m_fileOp->eraseFile(fileId);
        appendLog(QString("擦除文件操作完成，结果:%1").arg(result ? "成功" : "失败"), result ? "INFO" : "ERROR");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    connect(ui->btn_apdu_send, &QPushButton::clicked, this, [this](){
        LOCK_OPERATION();
        appendLog("=== 开始执行自定义APDU发送 ===", "INFO");
        QString apduStr = ui->lineEdit_apdu_cmd->text().remove(" ");
        QByteArray apdu = QByteArray::fromHex(apduStr.toLatin1());
        appendLog(QString("APDU指令：%1").arg(apduStr), "INFO");
        QByteArray resp = m_fileOp->sendAPDU(apdu);
        appendLog(QString("APDU响应：%1").arg(QString::fromLatin1(resp.toHex(' '))), resp.isEmpty() ? "ERROR" : "RECV");
        UNLOCK_OPERATION();
    }, Qt::QueuedConnection);

    // -------------------------- 结果回调绑定 --------------------------
    // 读取UID成功弹窗
    connect(m_chunkOp, &chunk_operation::uidReadSuccess, this, [this](const QByteArray &uid){
        QString uidStr = QString::fromLatin1(uid.toHex(' ')).toUpper();
        QMessageBox::information(this, "读取成功", QString("卡UID：%1").arg(uidStr));
    }, Qt::QueuedConnection);

    connect(ui->groupBox_sys_cmd,&QGroupBox::toggled,this,[this](const bool &ischeckable){
            ui->groupBox_sys_cmd->setMaximumHeight(ischeckable?16777215 : 30);
    });
    connect(ui->groupBox_core_cmd,&QGroupBox::toggled,this,[this](const bool &ischeckable){
        ui->groupBox_core_cmd->setMaximumHeight(ischeckable?16777215 : 30);
    });
    // 配置管理器日志输出绑定
    connect(CmdConfigManager::getInstance(), &CmdConfigManager::logOutput, this, &MainWindow::appendLog, Qt::QueuedConnection);
    // 配置变更后自动同步到表格
    connect(CmdConfigManager::getInstance(), &CmdConfigManager::allConfigReset, this, [this]{
        ui->tableWidget_cmd_set->blockSignals(true);
        QList<CmdItem> cmdList = CmdConfigManager::getInstance()->getAllCmdItems();
        for(int i=0; i<cmdList.size(); i++){
            ui->tableWidget_cmd_set->item(i, 1)->setText(QString("%1").arg(cmdList[i].cmdCode, 2, 16, QChar('0')).toUpper());
        }
        ui->tableWidget_cmd_set->blockSignals(false);
    }, Qt::QueuedConnection);

    // 生效配置按钮绑定
    connect(ui->btn_apply_cmd_config, &QPushButton::clicked, this, &MainWindow::onApplyCmdConfig, Qt::QueuedConnection);
    // 保存配置按钮绑定
    connect(ui->btn_save_cmd_config, &QPushButton::clicked, this, &MainWindow::onSaveCmdConfig, Qt::QueuedConnection);
    // 重置默认按钮绑定
    connect(ui->btn_reset_cmd_config, &QPushButton::clicked, this, &MainWindow::onResetCmdConfig, Qt::QueuedConnection);
    // === 文件树 ===
    connect(ui->btn_refresh_tree, &QPushButton::clicked,
            this, &MainWindow::onRefreshTreeClicked, Qt::QueuedConnection);
    connect(ui->btn_create_df, &QPushButton::clicked,
            this, &MainWindow::onCreateDFClicked, Qt::QueuedConnection);
    connect(ui->btn_select_df, &QPushButton::clicked,
            this, &MainWindow::onSelectDFClicked, Qt::QueuedConnection);
    // ===== 全局响应状态码监听 =====
    connect(m_serialPortManager, &basic_communication::frameStatusChanged,
            this, [this](quint8 statusCode, const QString &statusDesc){
                appendLog(QString("【帧状态】状态码: 0x%1 (%2)")
                              .arg(statusCode, 2, 16, QChar('0')).arg(statusDesc), "STATUS");
            }, Qt::QueuedConnection);
    // === 读卡器硬件操作 ===
    connect(ui->pushButton_read_id, &QPushButton::clicked,
            this, &MainWindow::onReadMachineIdClicked, Qt::QueuedConnection);
    connect(ui->pushButton_reset_id, &QPushButton::clicked,
            this, &MainWindow::onResetMachineIdClicked, Qt::QueuedConnection);
    connect(ui->pushButton_read_number, &QPushButton::clicked,
            this, &MainWindow::onReadSerialNumberClicked, Qt::QueuedConnection);
    connect(ui->pushButton_reste_number, &QPushButton::clicked,
            this, &MainWindow::onResetSerialNumberClicked, Qt::QueuedConnection);
    connect(ui->pushButton_led_open, &QPushButton::clicked,
            this, &MainWindow::onLedOnClicked, Qt::QueuedConnection);
    connect(ui->pushButton_led_close, &QPushButton::clicked,
            this, &MainWindow::onLedOffClicked, Qt::QueuedConnection);
    connect(ui->pushButton_buzzer_open, &QPushButton::clicked,
            this, &MainWindow::onBuzzerOnClicked, Qt::QueuedConnection);
    connect(ui->pushButton_buzzer_close, &QPushButton::clicked,
            this, &MainWindow::onBuzzerOffClicked, Qt::QueuedConnection);
    connect(ui->pushButton_read_card_apply, &QPushButton::clicked,
            this, &MainWindow::onApplyWorkModeClicked, Qt::QueuedConnection);
    // ========== 命令模式切换（comboBox_cmd_mode）==========
    connect(ui->comboBox_cmd_mode, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onCmdModeChanged, Qt::QueuedConnection);

    // 标准命令发送按钮
    connect(ui->pushButton_iso_send, &QPushButton::clicked,
            this, &MainWindow::onSendISO14443Cmd, Qt::QueuedConnection);

    // 一键完整读卡
    connect(ui->pushButton_iso_fullread, &QPushButton::clicked,
            this, &MainWindow::onFullReadISO14443, Qt::QueuedConnection);
}
void MainWindow::onSelectMFClicked()
{
    LOCK_OPERATION();
    appendLog("=== 选择主文件 MF ===", "INFO");
    bool ok = m_fileOp->selectMF();
    appendLog(ok ? "选择主文件成功" : "选择主文件失败", ok ? "INFO" : "ERROR");
    UNLOCK_OPERATION();
}
// ==================== 新增：操作按钮互斥控制 ====================
void MainWindow::setAllOperationWidgetEnabled(bool isEnable)
{
    // 卡操作按钮批量控制
    ui->pushButton_verifykey->setEnabled(isEnable);
    ui->pushButton_read_card->setEnabled(isEnable);
    ui->pushButton_write_card->setEnabled(isEnable);
    ui->pushButton_initialize->setEnabled(isEnable);
    ui->btn_readUID->setEnabled(isEnable);
    ui->btn_haltCard->setEnabled(isEnable);
    ui->pushButton_typeA_findcard->setEnabled(isEnable);
    ui->pushButton_typeB_findcard->setEnabled(isEnable);
    ui->btn_reset_card->setEnabled(isEnable);
    ui->btn_external_auth->setEnabled(isEnable);
    ui->btn_read_binary->setEnabled(isEnable);
    ui->btn_write_binary->setEnabled(isEnable);
    ui->btn_erase_file->setEnabled(isEnable);
    ui->btn_apdu_send->setEnabled(isEnable);
}

// ==================== 日志输出增强 ====================
void MainWindow::appendLog(const QString &content, const QString &level)
{
    // 日志限幅：避免UI卡死，最多保留1000行日志
    if (ui->textEdit_show->document()->blockCount() > 1000) {
        ui->textEdit_show->clear();
    }

    QString time = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz"); // 增加毫秒，精准定位时序
    QString log = QString("[%1] %2: %3").arg(time, level, content);

    // 按级别设置颜色
    if      (level == "ERROR") ui->textEdit_show->append(QString("<font color=red>%1</font>").arg(log));
    else if (level == "WARN")  ui->textEdit_show->append(QString("<font color=orange>%1</font>").arg(log));
    else if (level == "RECV")  ui->textEdit_show->append(QString("<font color=blue>%1</font>").arg(log));
    else if (level == "SEND")  ui->textEdit_show->append(QString("<font color=green>%1</font>").arg(log));
    else                       ui->textEdit_show->append(log);

    // 自动滚动到底部
    ui->textEdit_show->moveCursor(QTextCursor::End);
}

// ==================== 串口相关函数增强 ====================
void MainWindow::refreshSerialPort()
{
    ui->comboBox_com->clear();
    QStringList portList = m_serialPortManager->getAllCom();
    ui->comboBox_com->addItems(portList);
    appendLog("串口列表刷新完成，共识别到" + QString::number(portList.size()) + "个串口设备", "INFO");
}

void MainWindow::openSerialPort()
{
    LOCK_OPERATION();
    appendLog("=== 开始执行串口打开操作 ===", "INFO");

    // 1. 更新协议配置
    updateFrameConfig();

    // 2. 获取串口参数
    QString portFullName = ui->comboBox_com->currentText();
    QString portName = portFullName.split(" ").first();
    int baudRate = ui->comboBox_rate->currentText().toInt();

    QSerialPort::DataBits dataBits = QSerialPort::Data8;
    QSerialPort::StopBits stopBits = QSerialPort::OneStop;
    QSerialPort::Parity parity = QSerialPort::NoParity;

    if(ui->comboBox_data->currentText()=="5") dataBits=QSerialPort::Data5;
    else if(ui->comboBox_data->currentText()=="6") dataBits=QSerialPort::Data6;
    else if(ui->comboBox_data->currentText()=="7") dataBits=QSerialPort::Data7;

    if(ui->comboBox_stop->currentText()=="1.5") stopBits=QSerialPort::OneAndHalfStop;
    else if(ui->comboBox_stop->currentText()=="2") stopBits=QSerialPort::TwoStop;

    if(ui->comboBox_pairy->currentText()=="奇校验") parity=QSerialPort::OddParity;
    else if(ui->comboBox_pairy->currentText()=="偶校验") parity=QSerialPort::EvenParity;

    // 3. 【协议强制校验】输出完整参数到日志，方便定位问题
    appendLog(QString("串口参数：设备名=%1，波特率=%2，数据位=%3，停止位=%4，校验位=%5")
                  .arg(portName).arg(baudRate).arg(ui->comboBox_data->currentText())
                  .arg(ui->comboBox_stop->currentText()).arg(ui->comboBox_pairy->currentText()), "INFO");

    // 4. 【协议级拦截】无效参数直接拦截
    if (portName.isEmpty() || portName.contains("未识别到读卡器")) {
        appendLog("串口打开失败：未选择有效串口设备", "ERROR");
        QMessageBox::warning(this, "错误", "未选择有效串口设备");
        UNLOCK_OPERATION();
        return;
    }

    // 【协议提示】数据位非8位时警告
    if (dataBits != QSerialPort::Data8) {
        appendLog("WARN：协议规定数据位固定为8位，非8位参数可能导致通讯失败", "WARN");
    }

    // 5. Linux系统权限提示（兼容修复后的代码）
    if (QSysInfo::kernelType().compare("linux", Qt::CaseInsensitive) == 0) {
        if (portName.startsWith("ttyUSB") || portName.startsWith("ttyACM")) {
            appendLog("WARN：Linux系统操作USB串口需dialout权限，失败请执行：sudo usermod -aG dialout $USER 后重启系统", "WARN");
        }
    }

    // 6. 执行串口打开
    bool isOpen = m_serialPortManager->openCom(portName, baudRate, dataBits, stopBits, parity);
    if (isOpen) {
        appendLog("✅ 串口打开成功", "INFO");
        setAllOperationWidgetEnabled(true);
    } else {
        appendLog("❌ 串口打开失败", "ERROR");
        QMessageBox::warning(this, "错误", "串口打开失败，请检查：\n1. 设备是否被其他程序占用\n2. 用户是否有串口操作权限\n3. 串口参数是否与设备匹配");
    }

    UNLOCK_OPERATION();
}

void MainWindow::closeSerialPort()
{
    appendLog("=== 开始执行串口关闭操作 ===", "INFO");
    m_serialPortManager->closeCom();
    // 关闭串口后禁用所有卡操作按钮
    setAllOperationWidgetEnabled(false);
    appendLog("串口已关闭", "INFO");
}

// ==================== 协议配置更新 ====================
void MainWindow::updateFrameConfig()
{
    frameConfig cfg;
    cfg.frameHead = ui->lineEdit_frame_content->text().trimmed();
    cfg.frameTail = ui->lineEdit_frame_content_tail->text().trimmed();
    cfg.hasLengthField = ui->checkBox_length->isChecked();
    cfg.lengthFieldBytes = 1;

    QString check = ui->comboBox_frame_check->currentText();
    if(check == "无") cfg.frameParity = ChecksumType::None;
    else if(check == "异或校验") cfg.frameParity = ChecksumType::XOR;
    else if(check == "8位和校验") cfg.frameParity = ChecksumType::Sum8;
    else if(check == "CRC16-MODBUS") cfg.frameParity = ChecksumType::CRC16_MODBUS;
    else if(check == "CRC16_CCITT") cfg.frameParity = ChecksumType::CRC16_CCITT;

    if(ui->comboBox_deal_location->currentText()=="帧头后") cfg.lengthlocation = LengthLocation::AfterFrameHead;
    else if(ui->comboBox_deal_location->currentText()=="帧尾前") cfg.lengthlocation = LengthLocation::BeforeFrameTail;
    else cfg.lengthlocation = LengthLocation::BeforeChecknum;

    if(ui->comboBox_deal_rule->currentText()=="数据段长度") cfg.lengthrule = LengthRule::DataOnly;
    else if(ui->comboBox_deal_rule->currentText()=="全帧总长度") cfg.lengthrule = LengthRule::HoleFrame;
    else cfg.lengthrule = LengthRule::DataPlusOne;

    m_serialPortManager->setFrameConfig(cfg);
    appendLog(QString("协议配置已更新：帧头=%1，帧尾=%2，长度域=%3，校验方式=%4")
                  .arg(cfg.frameHead).arg(cfg.frameTail)
                  .arg(cfg.hasLengthField ? "启用" : "禁用").arg(ui->comboBox_frame_check->currentText()), "INFO");
}

// ==================== 串口状态回调 ====================
void MainWindow::onSerialStateChange(bool isopen)
{
    ui->pushButton_com_open->setEnabled(!isopen);
    ui->pushButton_con_close->setEnabled(isopen);
    ui->label_statu_com_show->setText(isopen ? "已连接" : "未连接");
    ui->label_statu_com_show->setStyleSheet(isopen ? "color:green" : "color:black");
    appendLog(QString("串口状态变更：%1").arg(isopen ? "已连接" : "未连接"), "INFO");
}

// ==================== 串口数据接收回调（默认关闭，避免UI卡死） ====================
void MainWindow::onSerialDataReceive(const QByteArray &data)
{
    // 仅调试时开启，避免高频输出导致UI卡死
    // appendLog("接收原始数据: " + data.toHex(' '), "RECV");
}

// ==================== 串口错误回调增强 ====================
void MainWindow::onSerialError(const QString& errorMsg)
{
    appendLog("串口底层错误：" + errorMsg, "ERROR");
    // 致命错误自动关闭串口
    if (errorMsg.contains("输入/输出错误") || errorMsg.contains("权限") || errorMsg.contains("不存在")) {
        closeSerialPort();
    }
}

// ==================== 日志操作 ====================
void MainWindow::clearLog()
{
    ui->textEdit_show->clear();
    appendLog("日志已清空", "INFO");
}

void MainWindow::saveLog()
{
    QString path = QFileDialog::getSaveFileName(this, "保存日志", QCoreApplication::applicationDirPath(), "日志文件 (*.log *.txt)");
    if(!path.isEmpty())
    {
        QFile file(path);
        if(file.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            file.write(ui->textEdit_show->toPlainText().toUtf8());
            file.close();
            appendLog("日志保存成功，保存路径：" + path, "INFO");
        }
        else
        {
            appendLog("日志保存失败：" + file.errorString(), "ERROR");
        }
    }
}

// ==================== 寻卡操作 ====================
void MainWindow::sendFindTypeA()
{
    LOCK_OPERATION();
    appendLog("=== 开始执行TypeA寻卡操作 ===", "INFO");
    m_reader->findUIDTypeA();
    UNLOCK_OPERATION();
}

void MainWindow::sendFindTypeB()
{
    LOCK_OPERATION();
    appendLog("=== 开始执行TypeB寻卡操作 ===", "INFO");
    m_reader->findUIDTypeB();
    UNLOCK_OPERATION();
}
// ==================== 新增：自定义命令配置集槽函数 ====================
// 单元格编辑校验：仅允许输入合法的1字节十六进制数
// ==================== 自定义命令配置集槽函数 ====================
// 单元格编辑校验：适配itemChanged信号的参数，从item中获取行列信息
void MainWindow::onCmdTableItemChanged(QTableWidgetItem *item)
{
    if (!item) return;
    int row = item->row();
    int column = item->column();

    // 仅处理命令字列（第二列，column=1）
    if (column != 1) return;

    QString input = item->text().trimmed().remove(" ");
    // 校验：必须是1-2位十六进制字符
    bool ok = false;
    quint8 cmdCode = input.toUInt(&ok, 16);

    if (!ok || input.length() > 2) {
        // 输入非法，恢复原值
        CmdItem oldItem = CmdConfigManager::getInstance()->getCmdItem(static_cast<CmdFunction>(row));
        item->setText(QString("%1").arg(oldItem.cmdCode, 2, 16, QChar('0')).toUpper());
        appendLog(QString("第%1行命令字输入非法，仅支持1字节十六进制数（00-FF）").arg(row+1), "ERROR");
        return;
    }

    // 输入合法，格式化显示为2位大写十六进制
    item->setText(QString("%1").arg(cmdCode, 2, 16, QChar('0')).toUpper());
}
QHash<int, quint8> MainWindow::collectValidCmdCodes(QStringList *errors)
{
    QHash<int, quint8> result;
    int rowCount = ui->tableWidget_cmd_set->rowCount();

    for (int i = 0; i < rowCount; i++) {
        QTableWidgetItem *item = ui->tableWidget_cmd_set->item(i, 1);
        if (!item) continue;

        bool ok = false;
        quint8 cmdCode = item->text().toUInt(&ok, 16);
        if (!ok) {
            if (errors) {
                *errors << QString("第%1行(%2): 非法十六进制").arg(i+1).arg(item->text());
            }
            continue;  // ✅ 跳过非法的，不中断
        }
        result.insert(i, cmdCode);
    }
    return result;
}

// ==================== 辅助：刷新表格显示 ====================
void MainWindow::refreshCmdTable()
{
    ui->tableWidget_cmd_set->blockSignals(true);
    QList<CmdItem> cmdList = CmdConfigManager::getInstance()->getAllCmdItems();
    for (int i = 0; i < cmdList.size() && i < ui->tableWidget_cmd_set->rowCount(); i++) {
        QTableWidgetItem *item = ui->tableWidget_cmd_set->item(i, 1);
        if (item) {
            item->setText(QString("%1").arg(cmdList[i].cmdCode, 2, 16, QChar('0')).toUpper());
        }
    }
    ui->tableWidget_cmd_set->blockSignals(false);
}
void MainWindow::onApplyCmdConfig()
{
    LOCK_OPERATION();
    appendLog("=== 开始生效自定义命令配置 ===", "INFO");

    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();

    // 1. 收集表格中的有效配置
    QStringList errors;
    QHash<int, quint8> validCodes = collectValidCmdCodes(&errors);

    // 2. 如果有非法输入，拒绝全部（保持原子性）
    if (!errors.isEmpty()) {
        appendLog("❌ 以下行配置非法，未做任何修改：\n" + errors.join("\n"), "ERROR");
        QMessageBox::warning(this, "配置失败",
                             "以下行包含非法字符，请修正后重试：\n" + errors.join("\n"));
        UNLOCK_OPERATION();
        return;
    }

    // 3. 检查是否有实际变化
    bool hasChanges = false;
    for (auto it = validCodes.begin(); it != validCodes.end(); ++it) {
        quint8 current = cmdMgr->getCmdCode(static_cast<CmdFunction>(it.key()));
        if (current != it.value()) {
            hasChanges = true;
            break;
        }
    }

    if (!hasChanges) {
        appendLog("ℹ️ 没有需要生效的修改", "INFO");
        QMessageBox::information(this, "提示", "当前配置与内存一致，无需生效");
        UNLOCK_OPERATION();
        return;
    }

    // 4. 批量更新到内存（需要CmdConfigManager支持批量，或者逐个设置）
    bool allOk = true;
    for (auto it = validCodes.begin(); it != validCodes.end(); ++it) {
        if (!cmdMgr->setCmdCode(static_cast<CmdFunction>(it.key()), it.value())) {
            allOk = false;
        }
    }

    if (allOk) {
        appendLog(QString("✅ 已生效%1项配置到内存（未保存到文件）").arg(validCodes.size()), "INFO");
        QMessageBox::information(this, "成功",
                                 QString("已生效%1项配置。\n⚠️ 重启后丢失，请手动点击【保存配置】持久化！").arg(validCodes.size()));
    } else {
        appendLog("❌ 部分配置生效失败", "ERROR");
        QMessageBox::warning(this, "警告", "部分配置生效失败，请查看日志");
    }

    UNLOCK_OPERATION();
}

// ==================== 【重构】保存配置：只写文件，不同步表格 ====================
void MainWindow::onSaveCmdConfig()
{
    // ❌ 不要 LOCK_OPERATION，这不是卡片操作，不占用硬件
    // 也不要同步表格，假设用户已经点过"生效"了

    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();

    appendLog("=== 保存配置到本地文件 ===", "INFO");

    if (cmdMgr->saveConfig()) {
        QString path = cmdMgr->configFilePath();  // ✅ 现在有这个接口了
        appendLog("✅ 配置已保存: " + path, "INFO");
        QMessageBox::information(this, "成功", "配置已持久化保存到：\n" + path);
    } else {
        appendLog("❌ 保存失败，路径: " + cmdMgr->configFilePath(), "ERROR");
        QMessageBox::critical(this, "严重错误",
                              "保存到文件失败！\n请检查程序目录是否有写入权限。\n"
                              "当前内存中的配置将在重启后丢失。");
    }
}

// ==================== 【重构】重置默认：恢复出厂+立即保存 ====================
void MainWindow::onResetCmdConfig()
{
    QMessageBox::StandardButton btn = QMessageBox::question(this, "确认重置",
                                                            "确定重置所有命令为默认值吗？\n此操作会立即保存到文件。");
    if (btn != QMessageBox::Yes) return;

    LOCK_OPERATION();
    CmdConfigManager *cmdMgr = CmdConfigManager::getInstance();

    cmdMgr->resetAllToDefault();

    // 重置后立即保存，避免用户忘记点保存
    if (cmdMgr->saveConfig()) {
        appendLog("✅ 已重置为默认值并保存", "INFO");
        refreshCmdTable();  // 刷新UI显示
        QMessageBox::information(this, "成功", "已恢复默认配置并保存");
    } else {
        appendLog("❌ 重置成功但保存失败", "ERROR");
        QMessageBox::warning(this, "警告", "配置已重置，但文件保存失败！");
    }

    UNLOCK_OPERATION();
}

void MainWindow::onRefreshTreeClicked()
{
    LOCK_OPERATION();
    appendLog("=== 刷新文件树 ===", "INFO");
    bool ok = m_fileOp->selectMF();
    if (ok) {
        appendLog("主文件选择成功，树结构保留", "INFO");
        ui->treeView_file->expandAll();
    } else {
        appendLog("主文件选择失败", "ERROR");
    }
    UNLOCK_OPERATION();
}

void MainWindow::onCreateDFClicked()
{
    LOCK_OPERATION();

    // 读取文件ID（十六进制文本→整数）
    QString idStr = ui->lineEdit_file_id->text().trimmed();
    bool ok;
    quint16 fileId = idStr.toUInt(&ok, 16);
    if (!ok || idStr.length() != 4) {
        appendLog("文件ID必须是4位十六进制（如 0001）", "ERROR");
        UNLOCK_OPERATION();
        return;
    }

    // 读取文件长度（保留原来的spinBox）
    quint16 fileLen = static_cast<quint16>(ui->spinBox_file_len_create->value());

    bool success = m_fileOp->createDF(fileId, fileLen);

    if (success) {
        // 更新树形控件
        QStandardItem *dfItem = new QStandardItem(
            QString("DF 0x%1").arg(fileId, 4, 16, QChar('0'))
            );
        dfItem->setData(QByteArray::fromHex(idStr.toLatin1()), Qt::UserRole); // 可选存储原始FID
        m_rootItem->appendRow(dfItem);
        ui->treeView_file->expandAll();
        appendLog("建立DF成功，ID: 0x" + idStr, "INFO");
    } else {
        appendLog("建立DF失败", "ERROR");
    }

    UNLOCK_OPERATION();
}
void MainWindow::onSelectDFClicked()
{
    LOCK_OPERATION();
    QString dfName = ui->lineEdit_df_name->text().trimmed();
    // 假设当前DF ID从某处获取，这里使用固定示例
    QByteArray dfId = QByteArray::fromHex("0001");
    bool ok = m_fileOp->selectDF(dfId);
    if (ok) {
        appendLog("选择DF成功：" + dfName, "INFO");
    } else {
        appendLog("选择DF失败", "ERROR");
    }
    UNLOCK_OPERATION();
}
// 辅助函数：发送单字节命令并等待响应
bool MainWindow::sendHardwareCmd(quint8 cmd, const QByteArray &extraData = QByteArray())
{
    QByteArray frame;
    frame.append(static_cast<char>(cmd));
    frame.append(extraData);
    QByteArray fullFrame = m_serialPortManager->buildGeneralFrame(frame);
    m_serialPortManager->clearReceiveBuffer();
    m_serialPortManager->sendData(fullFrame);
    QByteArray resp = m_serialPortManager->waitCompleteFrame(2000);
    if (resp.isEmpty()) {
        appendLog("硬件命令超时", "ERROR");
        return false;
    }
    QByteArray payload;
    if (!m_serialPortManager->parseGeneralFrame(resp, payload)) {
        appendLog("解析响应失败", "ERROR");
        return false;
    }
    appendLog("响应: " + payload.toHex(' '), "INFO");
    return true;
}
void MainWindow::onReadMachineIdClicked()
{
    LOCK_OPERATION();
    // 从核心命令表格获取命令字（如果存在且行足够）
    // 简化：直接使用硬编码
    quint8 cmd = CMD_READ_ID;
    sendHardwareCmd(cmd);
    UNLOCK_OPERATION();
}

void MainWindow::onResetMachineIdClicked()
{
    LOCK_OPERATION();
    // 重置可能需要额外参数（如新ID），这里只发命令
    quint8 cmd = CMD_RESET_ID;
    QByteArray newId = QByteArray::fromHex("AABBCCDD"); // 假设从界面获取
    sendHardwareCmd(cmd, newId);
    UNLOCK_OPERATION();
}

void MainWindow::onReadSerialNumberClicked()
{
    LOCK_OPERATION();
    quint8 cmd = CMD_READ_SN;
    sendHardwareCmd(cmd);
    UNLOCK_OPERATION();
}

void MainWindow::onResetSerialNumberClicked()
{
    LOCK_OPERATION();
    quint8 cmd = CMD_RESET_SN;
    // 可能无额外数据
    sendHardwareCmd(cmd);
    UNLOCK_OPERATION();
}

void MainWindow::onLedOnClicked()
{
    LOCK_OPERATION();
    quint8 cmd = CMD_LED_ON;
    // 可选：获取闪烁周期、次数（假设有UI lineEdit_led_cycle, lineEdit_led_times）
    int cycle = ui->lineEdit_led_cycle->text().toInt();
    int times = ui->lineEdit_led_times->text().toInt();
    QByteArray extra;
    extra.append(static_cast<char>(cycle & 0xFF));
    extra.append(static_cast<char>(times & 0xFF));
    sendHardwareCmd(cmd, extra);
    UNLOCK_OPERATION();
}

void MainWindow::onLedOffClicked()
{
    LOCK_OPERATION();
    quint8 cmd = CMD_LED_OFF;
    sendHardwareCmd(cmd);
    UNLOCK_OPERATION();
}

void MainWindow::onBuzzerOnClicked()
{
    LOCK_OPERATION();
    quint8 cmd = CMD_BUZZER_ON;
    int cycle = ui->lineEdit_buzzer_cycle->text().toInt(); // 假设有对应输入框
    int times = ui->lineEdit_buzzer_times->text().toInt();
    QByteArray extra;
    extra.append(static_cast<char>(cycle & 0xFF));
    extra.append(static_cast<char>(times & 0xFF));
    sendHardwareCmd(cmd, extra);
    UNLOCK_OPERATION();
}

void MainWindow::onBuzzerOffClicked()
{
    LOCK_OPERATION();
    quint8 cmd = CMD_BUZZER_OFF;
    sendHardwareCmd(cmd);
    UNLOCK_OPERATION();
}

void MainWindow::onApplyWorkModeClicked()
{
    LOCK_OPERATION();
    // 从UI获取当前选中的工作模式（假设有个 comboBox_work_mode）
    int modeIndex = ui->comboBox_op_mode->currentIndex(); // 0=寻卡模式，1=命令模式
    quint8 cmd = (modeIndex == 0) ? CMD_SET_MODE_FIND : CMD_SET_MODE_CMD;
    sendHardwareCmd(cmd);
    appendLog("工作模式已应用", "INFO");
    UNLOCK_OPERATION();
}
void MainWindow::onProtocolStep(const QString &step, const QByteArray &tx, const QByteArray &rx)
{
    QString txStr = tx.isEmpty() ? "-" : QString::fromLatin1(tx.toHex(' ')).toUpper();
    QString rxStr = rx.isEmpty() ? "-" : QString::fromLatin1(rx.toHex(' ')).toUpper();
    appendLog(QString("[ISO14443] %1 | TX=%2 | RX=%3").arg(step, txStr, rxStr), "DEBUG");
}
// ==================== ISO14443模式切换 ====================
void MainWindow::onISO14443ModeToggled(bool enabled)
{
    if (enabled) {
        appendLog("ISO14443标准模式已启用", "INFO");
        // 初始化适配器（如果未创建）
        if (!m_isoAdapter) {
            m_isoAdapter = new ISO14443Adapter(m_serialPortManager, this);
            connect(m_isoAdapter, &ISO14443Adapter::protocolStep,
                    this, &MainWindow::onProtocolStep, Qt::QueuedConnection);
            connect(m_isoAdapter, &ISO14443Adapter::logOutput,
                    this, &MainWindow::appendLog, Qt::QueuedConnection);
        }
    } else {
        appendLog("ISO14443标准模式已关闭，使用厂商集成命令", "INFO");
    }
}

// ==================== 发送ISO14443标准命令 ====================
void MainWindow::onSendISO14443Cmd()
{
    LOCK_OPERATION();

    if (!m_isoAdapter) {
        appendLog("请先启用ISO14443模式", "ERROR");
        UNLOCK_OPERATION();
        return;
    }

    // 获取当前选中的命令行
    int row = ui->tableWidget_iso14443cmd_set->currentRow();
    if (row < 0 || row >= m_isoCmdList.size()) {
        appendLog("请先选择一条ISO14443命令", "WARN");
        UNLOCK_OPERATION();
        return;
    }

    const ISO14443CmdItem &item = m_isoCmdList[row];

    // 根据命令类型调用适配器接口
    switch (item.isoCode) {
    case 0x26: { // REQA
        QByteArray atqa;
        m_isoAdapter->requestA(atqa);
        break;
    }
    case 0x52: { // WUPA
        // 类似REQA
        break;
    }
    case 0x93: { // ANTICOLL / SELECT
        if (item.name.contains("ANTICOLL")) {
            QByteArray uid;
            m_isoAdapter->antiCollision(1, uid);
        } else {
            quint8 sak;
            QByteArray uid = QByteArray::fromHex(ui->textEdit_data_show->toPlainText().remove(" ").left(8).toLatin1());
            m_isoAdapter->select(1, uid, sak);
        }
        break;
    }
    case 0x60: { // AUTH_A
        int block = ui->spinBox_sectors->value() * 4 + ui->spinBox_block_number->value();
        QString keyStr = ui->lineEdit_key_A->text().remove(" ");
        m_isoAdapter->authenticate(block, true, QByteArray::fromHex(keyStr.toLatin1()));
        break;
    }
    case 0x30: { // READ
        int block = ui->spinBox_sectors->value() * 4 + ui->spinBox_block_number->value();
        QByteArray data;
        m_isoAdapter->readBlock(block, data);
        break;
    }
    case 0xA0: { // WRITE
        int block = ui->spinBox_sectors->value() * 4 + ui->spinBox_block_number->value();
        QString dataStr = ui->lineEdit_write_chunk->text().remove(" ");
        m_isoAdapter->writeBlock(block, QByteArray::fromHex(dataStr.toLatin1()));
        break;
    }
    case 0x50: { // HLTA
        m_isoAdapter->halt();
        break;
    }
    default:
        appendLog("未实现的ISO14443命令: " + item.name, "ERROR");
    }

    UNLOCK_OPERATION();
}

// ==================== 一键完整ISO14443读卡流程 ====================
void MainWindow::onFullReadISO14443()
{
    LOCK_OPERATION();

    if (!m_isoAdapter) {
        appendLog("请先启用ISO14443模式", "ERROR");
        UNLOCK_OPERATION();
        return;
    }

    int sector = ui->spinBox_sectors->value();
    int block = ui->spinBox_block_number->value();
    bool isKeyA = ui->radioButton_keyA_chunk->isChecked();
    QString keyStr = isKeyA ? ui->lineEdit_key_A->text() : ui->lineEdit_key_B->text();
    keyStr.remove(" ");

    QByteArray uid, data;
    bool ok = m_isoAdapter->fullReadCard(sector, block, isKeyA,
                                         QByteArray::fromHex(keyStr.toLatin1()),
                                         uid, data);

    if (ok) {
        QString uidStr = QString::fromLatin1(uid.toHex(' ')).toUpper();
        QString dataStr = QString::fromLatin1(data.toHex(' ')).toUpper();
        ui->textEdit_data_show->setText(QString("UID: %1\n数据: %2").arg(uidStr, dataStr));
        appendLog("ISO14443完整读卡成功", "INFO");
    } else {
        appendLog("ISO14443完整读卡失败", "ERROR");
    }

    UNLOCK_OPERATION();
}
