#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QSystemTrayIcon>

int main(int argc, char *argv[])
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("CrossDeviceClipboard");
    QCoreApplication::setApplicationName("CrossDeviceClipboard");
    QCoreApplication::setApplicationVersion("1.0.0");
    QApplication::setApplicationDisplayName(QStringLiteral("局域剪贴板"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("同局域网多设备剪贴板同步与文件传输"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption("background", QStringLiteral("在系统托盘后台启动")));
    parser.process(app);
    const QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!QDir().mkpath(dataPath))
    {
        QMessageBox::critical(nullptr, QStringLiteral("无法启动"),
                              QStringLiteral("无法创建应用数据目录：") + dataPath);
        return 1;
    }
    const QString serverName =
        "CrossDeviceClipboard-" +
        QString::fromLatin1(QCryptographicHash::hash(dataPath.toUtf8(), QCryptographicHash::Sha256)
                                .toHex()
                                .left(20));
    QLockFile lock(dataPath + "/instance.lock");
    if (!lock.tryLock(100))
    {
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (socket.waitForConnected(1000))
        {
            socket.write("show");
            socket.waitForBytesWritten(500);
        }
        return 0;
    }
    MainWindow window;
    QLocalServer server;
    QLocalServer::removeServer(serverName);
    if (server.listen(serverName))
    {
        QObject::connect(&server, &QLocalServer::newConnection, &window,
                         [&]
                         {
                             while (server.hasPendingConnections())
                             {
                                 auto *socket = server.nextPendingConnection();
                                 socket->disconnectFromServer();
                                 socket->deleteLater();
                             }
                             window.showFromTray();
                         });
    }
    if (!parser.isSet("background") || !QSystemTrayIcon::isSystemTrayAvailable())
        window.show();
    return app.exec();
}
