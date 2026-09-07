#include "mainwindow.h"
#include "clipboardmanager.h"
#include "lansync.h"
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFontDatabase>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QUuid>

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyh.ttc"));
    QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyhbd.ttc"));
    app.setFont(QFont(QStringLiteral("Microsoft YaHei"), 10));
    QTemporaryDir settings;
    app.setOrganizationName("CrossDeviceClipboardTests");
    app.setApplicationName("UiSmoke-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings().setValue("sync/enabled", false);
    QSettings().setValue("files/accept", false);
    QSettings().setValue("files/directory", settings.path());
    const QString output = app.arguments().value(1, QDir::currentPath());
    QDir().mkpath(output);
    int result = 0;
    {
        MainWindow window;
        window.show();
        app.processEvents();
        auto *network = window.findChild<LanSync *>();
        auto *clipboard = window.findChild<ClipboardManager *>();
        auto *tabs = window.findChild<QTabWidget *>();
        if (!network || !clipboard || !tabs || tabs->count() != 3) return 1;
        network->peersChanged(QJsonArray{
            QJsonObject{{"id", "demo-1"}, {"name", QStringLiteral("办公室电脑")}, {"address", "192.168.1.12"}, {"connected", true}, {"enabled", true}},
            QJsonObject{{"id", "demo-2"}, {"name", "ThinkPad"}, {"address", "192.168.1.15"}, {"connected", true}, {"enabled", true}}});
        clipboard->applyRemote(QJsonObject{{"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"kind", "text"}, {"text", QStringLiteral("这是一条界面验证记录：在一台电脑复制，在所有已连接设备上粘贴。")},
            {"timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}}, QStringLiteral("办公室电脑"));
        network->transferProgress("demo-transfer", QStringLiteral("发送 项目资料.zip → ThinkPad"), 1048576, 2097152, QStringLiteral("发送中"));
        for (int i = 0; i < tabs->count(); ++i) {
            tabs->setCurrentIndex(i);
            app.processEvents();
            if (!window.grab().save(output + QString("/window-%1.png").arg(i))) result = 2;
        }
        window.resize(900, 620);
        app.processEvents();
        if (!window.grab().save(output + "/window-minimum.png")) result = 3;
    }
    const QString testData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (QFileInfo(testData).fileName() == app.applicationName()) QDir(testData).removeRecursively();
    return result;
}
