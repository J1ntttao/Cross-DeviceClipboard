#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QHash>
#include <QJsonArray>
#include <QMainWindow>
class ClipboardManager;
class LanSync;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QSystemTrayIcon;
class QTabWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT

  public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    void showFromTray();

  protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

  private:
    void buildUi();
    void buildTray();
    void refreshHistory();
    void updatePeers(const QJsonArray &peers);
    void sendFiles(const QStringList &paths);
    void updateTransfer(const QString &id, const QString &label, qint64 done, qint64 total,
                        const QString &status);
    void notify(const QString &message, bool isError = false);
    void setSync(bool enabled);
    QString selectedHistoryId() const;
    ClipboardManager *m_clipboard = nullptr;
    LanSync *m_network = nullptr;
    QLineEdit *m_search = nullptr;
    QListWidget *m_history = nullptr;
    QLabel *m_historyCount = nullptr;
    QLabel *m_peerCount = nullptr;
    QLabel *m_emptyHistory = nullptr;
    QTreeWidget *m_devices = nullptr;
    QTreeWidget *m_transfers = nullptr;
    QTabWidget *m_tabs = nullptr;
    QCheckBox *m_sync = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    QHash<QString, QTreeWidgetItem *> m_transferItems;
    QJsonArray m_peers;
    bool m_closeToTray = true;
};
#endif // MAINWINDOW_H
