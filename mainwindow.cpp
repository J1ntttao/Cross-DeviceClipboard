#include "mainwindow.h"
#include "autostart.h"
#include "clipboardmanager.h"
#include "lansync.h"
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace
{
QIcon clipboardIcon()
{
    QPixmap pixmap(64, 64);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#2563eb"));
    p.drawRoundedRect(2, 2, 60, 60, 15, 15);
    p.setPen(QPen(Qt::white, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(19, 17, 27, 34, 4, 4);
    p.setBrush(QColor("#2563eb"));
    p.drawRoundedRect(26, 13, 13, 8, 3, 3);
    p.drawLine(26, 31, 39, 31);
    p.drawLine(26, 39, 36, 39);
    return QIcon(pixmap);
}
QLabel *description(const QString &text)
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("muted", true);
    return label;
}
QString sizeText(qint64 size)
{
    if (size < 1024)
        return QString::number(size) + " B";
    if (size < 1024 * 1024)
        return QString::number(size / 1024.0, 'f', 1) + " KB";
    if (size < 1024LL * 1024 * 1024)
        return QString::number(size / (1024.0 * 1024), 'f', 1) + " MB";
    return QString::number(size / (1024.0 * 1024 * 1024), 'f', 2) + " GB";
}
} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    m_network = new LanSync(this);
    m_clipboard = new ClipboardManager(this);
    setWindowTitle(tr("局域剪贴板 · Cross-Device Clipboard"));
    setWindowIcon(clipboardIcon());
    resize(1120, 760);
    setMinimumSize(900, 620);
    setAcceptDrops(true);
    buildUi();
    buildTray();
    connect(m_clipboard, &ClipboardManager::localClipboard, m_network, &LanSync::sendClipboard);
    connect(m_network, &LanSync::clipboardReceived, m_clipboard, &ClipboardManager::applyRemote);
    connect(m_clipboard, &ClipboardManager::historyChanged, this, &MainWindow::refreshHistory);
    connect(m_network, &LanSync::peersChanged, this, &MainWindow::updatePeers);
    connect(m_network, &LanSync::transferProgress, this, &MainWindow::updateTransfer);
    connect(m_network, &LanSync::notification, this, [this](const QString &s) { notify(s); });
    connect(m_network, &LanSync::error, this, [this](const QString &s) { notify(s, true); });
    connect(m_clipboard, &ClipboardManager::error, this,
            [this](const QString &s) { notify(s, true); });
    refreshHistory();
    restoreGeometry(QSettings().value("window/geometry").toByteArray());
    QTimer::singleShot(0, m_network, &LanSync::start);
}
MainWindow::~MainWindow()
{
    QSettings().setValue("window/geometry", saveGeometry());
}

void MainWindow::buildUi()
{
    setStyleSheet(QStringLiteral(
        "QMainWindow { background: #f4f7fc; }"
        "QWidget { color: #1e293b; font-family: 'Microsoft YaHei', 'Noto Sans CJK SC'; font-size: "
        "13px; }"
        "QLabel[muted='true'] { color: #64748b; }"
        "QLabel#title { font-size: 25px; font-weight: 700; color: #0f172a; }"
        "QGroupBox { background: white; border: 1px solid #e2e8f0; border-radius: 10px; "
        "margin-top: 12px; padding: 18px 12px 12px; font-weight: 600; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 5px; }"
        "QLineEdit { background: white; border: 1px solid #cbd5e1; border-radius: 6px; padding: "
        "8px; selection-background-color: #2563eb; }"
        "QLineEdit:focus { border-color: #2563eb; }"
        "QPushButton { background: white; border: 1px solid #cbd5e1; border-radius: 6px; padding: "
        "8px 14px; }"
        "QPushButton:hover { background: #eff6ff; border-color: #93c5fd; }"
        "QPushButton:disabled { color: #94a3b8; background: #f1f5f9; }"
        "QPushButton[primary='true'] { background: #2563eb; color: white; border-color: #2563eb; "
        "font-weight: 600; }"
        "QPushButton[primary='true']:hover { background: #1d4ed8; }"
        "QListWidget, QTreeWidget { border: 1px solid #e2e8f0; border-radius: 7px; background: "
        "white; outline: none; }"
        "QListWidget::item { border-bottom: 1px solid #f1f5f9; padding: 12px 10px; }"
        "QListWidget::item:selected, QTreeWidget::item:selected { background: #e8f0ff; color: "
        "#1e40af; }"
        "QTreeWidget::item { padding: 8px 3px; }"
        "QHeaderView::section { background: #f8fafc; border: none; padding: 8px; color: #64748b; }"
        "QTabWidget::pane { border: 1px solid #e2e8f0; border-radius: 8px; background: white; }"
        "QTabBar::tab { background: transparent; border: none; padding: 12px 22px; color: #64748b; "
        "margin-right: 4px; }"
        "QTabBar::tab:selected { color: #2563eb; font-weight: 600; border-bottom: 3px solid "
        "#2563eb; }"
        "QCheckBox { spacing: 8px; padding: 5px 0; }"
        "QStatusBar { color: #64748b; background: #edf2f9; padding: 4px; }"));
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(24, 20, 24, 12);
    layout->setSpacing(18);
    auto *header = new QHBoxLayout;
    auto *logo = new QLabel;
    logo->setPixmap(windowIcon().pixmap(48, 48));
    header->addWidget(logo);
    auto *titles = new QVBoxLayout;
    auto *title = new QLabel(tr("局域剪贴板"));
    title->setObjectName("title");
    titles->addWidget(title);
    titles->addWidget(description(tr("复制一次，在你的所有电脑上粘贴。")));
    header->addLayout(titles, 1);
    m_sync = new QCheckBox(tr("同步已开启"));
    m_sync->setChecked(QSettings().value("sync/enabled", true).toBool());
    header->addWidget(m_sync);
    connect(m_sync, &QCheckBox::toggled, this, &MainWindow::setSync);
    layout->addLayout(header);
    auto *splitter = new QSplitter;
    auto *devicesBox = new QGroupBox(tr("局域网设备"));
    devicesBox->setMinimumWidth(260);
    auto *deviceLayout = new QVBoxLayout(devicesBox);
    m_peerCount = description(tr("正在自动发现同网段设备…"));
    deviceLayout->addWidget(m_peerCount);
    m_devices = new QTreeWidget;
    m_devices->setColumnCount(2);
    m_devices->setHeaderLabels({tr("设备 / 地址"), tr("状态")});
    m_devices->setRootIsDecorated(false);
    m_devices->setSelectionMode(QAbstractItemView::NoSelection);
    m_devices->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_devices->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    deviceLayout->addWidget(m_devices, 1);
    deviceLayout->addWidget(
        description(tr("同网段设备会自动连接。取消勾选可停止与该设备同步和传输文件。")));
    deviceLayout->addWidget(
        description(tr("未找到设备时，请确认两端均已启动，并允许应用通过专用网络防火墙。")));
    connect(m_devices, &QTreeWidget::itemChanged, this,
            [this](QTreeWidgetItem *item, int column)
            {
                if (column != 0)
                    return;
                const QString id = item->data(0, Qt::UserRole).toString();
                const bool enabled = item->checkState(0) == Qt::Checked;
                // Rebuilding the peer list must wait until the checkbox event is finished.
                QTimer::singleShot(0, m_network,
                                   [this, id, enabled] { m_network->setPeerEnabled(id, enabled); });
            });
    splitter->addWidget(devicesBox);
    m_tabs = new QTabWidget;
    auto *historyPage = new QWidget;
    auto *historyLayout = new QVBoxLayout(historyPage);
    historyLayout->setContentsMargins(18, 18, 18, 18);
    auto *historyTop = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("搜索记录内容或来源设备"));
    m_search->setClearButtonEnabled(true);
    historyTop->addWidget(m_search, 1);
    m_historyCount = description(QString());
    historyTop->addWidget(m_historyCount);
    historyLayout->addLayout(historyTop);
    m_emptyHistory = description(QString());
    m_emptyHistory->setAlignment(Qt::AlignCenter);
    historyLayout->addWidget(m_emptyHistory);
    m_history = new QListWidget;
    m_history->setWordWrap(true);
    m_history->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    historyLayout->addWidget(m_history, 1);
    auto *historyActions = new QHBoxLayout;
    auto *restore = new QPushButton(tr("复制并同步"));
    restore->setProperty("primary", true);
    auto *remove = new QPushButton(tr("删除记录"));
    auto *clear = new QPushButton(tr("清空历史"));
    historyActions->addWidget(restore);
    historyActions->addWidget(remove);
    historyActions->addStretch();
    historyActions->addWidget(clear);
    historyLayout->addLayout(historyActions);
    historyLayout->addWidget(description(
        tr("双击记录即可再次复制。历史仅保存在本机，最多 1000 条，超出后自动删除最早记录。")));
    connect(m_search, &QLineEdit::textChanged, this, &MainWindow::refreshHistory);
    auto restoreSelected = [this]
    {
        const QString id = selectedHistoryId();
        if (!id.isEmpty())
            m_clipboard->restore(id);
    };
    connect(restore, &QPushButton::clicked, this, restoreSelected);
    connect(m_history, &QListWidget::itemDoubleClicked, this,
            [restoreSelected](QListWidgetItem *) { restoreSelected(); });
    connect(remove, &QPushButton::clicked, this,
            [this]
            {
                const QString id = selectedHistoryId();
                if (!id.isEmpty())
                    m_clipboard->remove(id);
            });
    connect(clear, &QPushButton::clicked, m_clipboard, &ClipboardManager::clear);
    connect(m_history, &QListWidget::itemSelectionChanged, this,
            [this, restore, remove]
            {
                restore->setEnabled(m_history->currentItem() != nullptr);
                remove->setEnabled(m_history->currentItem() != nullptr);
            });
    restore->setEnabled(false);
    remove->setEnabled(false);
    m_tabs->addTab(historyPage, tr("剪贴板历史"));
    auto *filesPage = new QWidget;
    auto *filesLayout = new QVBoxLayout(filesPage);
    filesLayout->setContentsMargins(18, 18, 18, 18);
    auto *send = new QPushButton(tr("选择文件并发送"));
    send->setProperty("primary", true);
    filesLayout->addWidget(send, 0, Qt::AlignLeft);
    filesLayout->addWidget(description(
        tr("发送给左侧所有已勾选且在线的设备。支持多选文件，也可以将文件直接拖入窗口。")));
    m_transfers = new QTreeWidget;
    m_transfers->setColumnCount(3);
    m_transfers->setHeaderLabels({tr("文件 / 设备"), tr("进度"), tr("状态")});
    m_transfers->setRootIsDecorated(false);
    m_transfers->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_transfers->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_transfers->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    filesLayout->addWidget(m_transfers, 1);
    filesLayout->addWidget(description(
        tr("文件分块传输并校验完整性；同名文件自动另存。单文件最大 10 GB，文件夹请先压缩。")));
    connect(send, &QPushButton::clicked, this,
            [this] { sendFiles(QFileDialog::getOpenFileNames(this, tr("选择要发送的文件"))); });
    m_tabs->addTab(filesPage, tr("文件传输"));
    auto *settingsPage = new QWidget;
    auto *settingsLayout = new QVBoxLayout(settingsPage);
    settingsLayout->setContentsMargins(20, 22, 20, 20);
    auto *form = new QFormLayout;
    form->setVerticalSpacing(16);
    auto *name = new QLineEdit(m_network->deviceName());
    name->setMaxLength(64);
    form->addRow(tr("本机名称"), name);
    connect(name, &QLineEdit::editingFinished, this,
            [this, name]
            {
                if (!name->text().trimmed().isEmpty())
                    m_network->setDeviceName(name->text().trimmed());
                name->setText(m_network->deviceName());
            });
    auto *autostart = new QCheckBox(tr("登录系统后自动在托盘启动"));
    autostart->setChecked(AutoStart::isEnabled());
    form->addRow(tr("开机自启"), autostart);
    connect(autostart, &QCheckBox::toggled, this,
            [this, autostart](bool enabled)
            {
                QString error;
                if (!AutoStart::setEnabled(enabled, &error))
                {
                    QSignalBlocker blocker(autostart);
                    autostart->setChecked(AutoStart::isEnabled());
                    notify(error, true);
                }
                else
                    notify(enabled ? tr("已开启开机自启") : tr("已关闭开机自启"));
            });
    auto *tray = new QCheckBox(tr("关闭窗口时继续在系统托盘运行"));
    m_closeToTray = QSettings().value("window/closeToTray", true).toBool();
    tray->setChecked(m_closeToTray);
    form->addRow(tr("后台运行"), tray);
    connect(tray, &QCheckBox::toggled, this,
            [this](bool checked)
            {
                m_closeToTray = checked;
                QSettings().setValue("window/closeToTray", checked);
            });
    auto *accept = new QCheckBox(tr("自动接收已勾选设备发送的文件"));
    accept->setChecked(QSettings().value("files/accept", true).toBool());
    m_network->setAcceptFiles(accept->isChecked());
    form->addRow(tr("接收文件"), accept);
    connect(accept, &QCheckBox::toggled, this,
            [this](bool checked)
            {
                QSettings().setValue("files/accept", checked);
                m_network->setAcceptFiles(checked);
            });
    auto *appendHash = new QCheckBox(tr("在文件名末尾添加哈希（SHA-256 前 8 位）"));
    appendHash->setChecked(m_network->appendFileHash());
    form->addRow(tr("接收文件名"), appendHash);
    connect(appendHash, &QCheckBox::toggled, m_network, &LanSync::setAppendFileHash);
    QString defaultDirectory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (defaultDirectory.isEmpty())
        defaultDirectory = QDir::homePath();
    defaultDirectory += "/CrossDeviceClipboard";
    auto *directory =
        new QLineEdit(QSettings().value("files/directory", defaultDirectory).toString());
    directory->setReadOnly(true);
    directory->setToolTip(directory->text());
    m_network->setReceiveDirectory(directory->text());
    auto *directoryRow = new QHBoxLayout;
    directoryRow->addWidget(directory, 1);
    auto *browse = new QPushButton(tr("更改"));
    auto *open = new QPushButton(tr("打开"));
    directoryRow->addWidget(browse);
    directoryRow->addWidget(open);
    form->addRow(tr("保存位置"), directoryRow);
    connect(browse, &QPushButton::clicked, this,
            [this, directory]
            {
                const QString path = QFileDialog::getExistingDirectory(
                    this, tr("选择接收文件保存位置"), directory->text());
                if (path.isEmpty())
                    return;
                directory->setText(path);
                directory->setToolTip(path);
                QSettings().setValue("files/directory", path);
                m_network->setReceiveDirectory(path);
            });
    connect(open, &QPushButton::clicked, this,
            [this, directory]
            {
                if (!QDir().mkpath(directory->text()) ||
                    !QDesktopServices::openUrl(QUrl::fromLocalFile(directory->text())))
                    notify(tr("无法打开接收目录，请检查目录权限。"), true);
            });
    settingsLayout->addLayout(form);
    settingsLayout->addSpacing(22);
    settingsLayout->addWidget(description(
        tr("连接方式：同网段自动发现，无需服务器或账号。设备名称和偏好会在本机保存。")));
    settingsLayout->addWidget(description(tr("请仅在可信局域网启用：剪贴板和文件以未加密方式在已连"
                                             "接设备间传输，新发现设备默认参与同步。")));
    settingsLayout->addStretch();
    auto *quit = new QPushButton(tr("退出应用"));
    settingsLayout->addWidget(quit, 0, Qt::AlignRight);
    connect(quit, &QPushButton::clicked, qApp, &QApplication::quit);
    m_tabs->addTab(settingsPage, tr("设置"));
    splitter->addWidget(m_tabs);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({285, 755});
    layout->addWidget(splitter, 1);
    setCentralWidget(central);
    setSync(m_sync->isChecked());
    statusBar()->showMessage(tr("启动后自动发现设备 · 剪贴板记录上限 1000 条"));
}

void MainWindow::buildTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray = new QSystemTrayIcon(windowIcon(), this);
    auto *menu = new QMenu(this);
    menu->addAction(tr("打开局域剪贴板"), this, &MainWindow::showFromTray);
    auto *sync = menu->addAction(tr("开启剪贴板同步"));
    sync->setCheckable(true);
    sync->setChecked(m_sync->isChecked());
    connect(sync, &QAction::toggled, m_sync, &QCheckBox::setChecked);
    connect(m_sync, &QCheckBox::toggled, sync, &QAction::setChecked);
    menu->addSeparator();
    menu->addAction(tr("退出"), qApp, &QApplication::quit);
    m_tray->setContextMenu(menu);
    m_tray->setToolTip(tr("局域剪贴板 — 双击打开"));
    connect(m_tray, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason)
            {
                if (reason == QSystemTrayIcon::DoubleClick || reason == QSystemTrayIcon::Trigger)
                    showFromTray();
            });
    m_tray->show();
}
void MainWindow::setSync(bool enabled)
{
    m_sync->setText(enabled ? tr("同步已开启") : tr("同步已暂停"));
    m_network->setSyncEnabled(enabled);
    QSettings().setValue("sync/enabled", enabled);
    statusBar()->showMessage(enabled ? tr("正在同步到已连接且勾选的设备")
                                     : tr("剪贴板同步已暂停，本机历史仍会记录"),
                             6000);
}
QString MainWindow::selectedHistoryId() const
{
    const auto *item = m_history->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}
void MainWindow::refreshHistory()
{
    const QString selected = selectedHistoryId();
    const QJsonArray entries = m_clipboard->history();
    const QString query = m_search->text().trimmed();
    m_history->clear();
    for (const auto &value : entries)
    {
        const auto entry = value.toObject();
        const QString preview = entry.value("preview").toString();
        const QString source = entry.value("source").toString();
        if (!query.isEmpty() && !preview.contains(query, Qt::CaseInsensitive) &&
            !source.contains(query, Qt::CaseInsensitive))
            continue;
        const QString kind = entry.value("kind").toString() == "image" ? tr("图片") : tr("文字");
        const QString stamp =
            QDateTime::fromString(entry.value("timestamp").toString(), Qt::ISODate)
                .toLocalTime()
                .toString("MM-dd HH:mm:ss");
        const QString text = preview.simplified().left(170);
        auto *item = new QListWidgetItem(
            QString("%1\n%2  ·  %3  ·  %4")
                .arg(text.isEmpty() ? tr("（空文本）") : text, kind, stamp, source),
            m_history);
        item->setData(Qt::UserRole, entry.value("id").toString());
        item->setToolTip(preview.toHtmlEscaped());
        if (entry.value("id").toString() == selected)
            m_history->setCurrentItem(item);
    }
    m_historyCount->setText(query.isEmpty()
                                ? tr("%1 / 1000 条").arg(entries.size())
                                : tr("%1 / %2 条").arg(m_history->count()).arg(entries.size()));
    m_emptyHistory->setText(
        entries.isEmpty() ? tr("还没有剪贴板记录\n复制文字、富文本或图片后，记录会出现在这里。")
                          : tr("没有匹配的记录"));
    m_emptyHistory->setVisible(m_history->count() == 0);
}
void MainWindow::updatePeers(const QJsonArray &peers)
{
    m_peers = peers;
    QSignalBlocker blocker(m_devices);
    m_devices->clear();
    int online = 0;
    for (const auto &value : peers)
    {
        const auto peer = value.toObject();
        const bool connected = peer.value("connected").toBool();
        const bool enabled = peer.value("enabled").toBool(true);
        if (connected && enabled)
            ++online;
        auto *item = new QTreeWidgetItem(m_devices);
        item->setText(0, peer.value("name").toString() + "\n" + peer.value("address").toString());
        item->setText(1, !enabled ? tr("已停用") : connected ? tr("在线") : tr("连接中"));
        item->setForeground(1, QColor(connected && enabled ? "#059669" : "#94a3b8"));
        item->setData(0, Qt::UserRole, peer.value("id").toString());
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(0, enabled ? Qt::Checked : Qt::Unchecked);
    }
    m_peerCount->setText(peers.isEmpty()
                             ? tr("正在自动发现同网段设备…")
                             : tr("%1 台设备可同步 · 共发现 %2 台").arg(online).arg(peers.size()));
}
void MainWindow::sendFiles(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    QStringList targets, files;
    for (const auto &value : m_peers)
    {
        const auto peer = value.toObject();
        if (peer.value("enabled").toBool(true) && peer.value("connected").toBool())
            targets << peer.value("id").toString();
    }
    if (targets.isEmpty())
    {
        notify(tr("暂无可发送的设备，请等待设备上线并勾选。"), true);
        return;
    }
    for (const auto &path : paths)
    {
        if (QFileInfo(path).isFile())
            files << path;
        else
            notify(tr("已跳过文件夹或不存在的文件：%1").arg(QFileInfo(path).fileName()), true);
    }
    if (files.isEmpty())
        return;
    m_tabs->setCurrentIndex(1);
    m_network->sendFiles(files, targets);
}
void MainWindow::updateTransfer(const QString &id, const QString &label, qint64 done, qint64 total,
                                const QString &status)
{
    auto *item = m_transferItems.value(id, nullptr);
    if (!item)
    {
        item = new QTreeWidgetItem;
        m_transfers->insertTopLevelItem(0, item);
        m_transferItems.insert(id, item);
    }
    item->setText(0, label);
    item->setToolTip(0, label);
    item->setText(1, tr("%1 / %2").arg(sizeText(done), sizeText(total)));
    item->setText(2, status);
}
void MainWindow::notify(const QString &message, bool isError)
{
    statusBar()->showMessage(message, isError ? 15000 : 7000);
    if (m_tray && (!isVisible() || isError))
        m_tray->showMessage(tr("局域剪贴板"), message,
                            isError ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information,
                            5000);
}
void MainWindow::showFromTray()
{
    showNormal();
    raise();
    activateWindow();
}
void MainWindow::closeEvent(QCloseEvent *event)
{
    QSettings().setValue("window/geometry", saveGeometry());
    if (m_closeToTray && m_tray && QSystemTrayIcon::isSystemTrayAvailable())
    {
        hide();
        event->ignore();
    }
    else
    {
        event->accept();
        qApp->quit();
    }
}
void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        for (const auto &url : event->mimeData()->urls())
            if (url.isLocalFile())
            {
                event->acceptProposedAction();
                return;
            }
}
void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList files;
    for (const auto &url : event->mimeData()->urls())
        if (url.isLocalFile())
            files << url.toLocalFile();
    sendFiles(files);
    event->acceptProposedAction();
}
