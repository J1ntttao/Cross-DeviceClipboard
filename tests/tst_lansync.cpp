#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QSettings>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>
#include <QtEndian>
#include "lansync.h"

class LanSyncTest : public QObject
{
    Q_OBJECT

    static int connectedCount(const QJsonArray &peers)
    {
        int result = 0;
        for (const QJsonValue &peer : peers)
            if (peer.toObject().value(QStringLiteral("connected")).toBool()) ++result;
        return result;
    }

    static bool completed(const QSignalSpy &progress, const QString &status)
    {
        for (const QList<QVariant> &event : progress)
            if (event.at(4).toString() == status) return true;
        return false;
    }

    static QHostAddress lanAddress()
    {
        for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
            if (!(iface.flags() & QNetworkInterface::IsUp)
                || !(iface.flags() & QNetworkInterface::IsRunning)
                || (iface.flags() & QNetworkInterface::IsLoopBack)) continue;
            for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
                const quint32 ip = entry.ip().toIPv4Address();
                if ((ip & 0xff000000U) == 0x0a000000U
                    || (ip & 0xfff00000U) == 0xac100000U
                    || (ip & 0xffff0000U) == 0xc0a80000U
                    || (ip & 0xffff0000U) == 0xa9fe0000U)
                    return entry.ip();
            }
        }
        return QHostAddress();
    }

private slots:
    void threeNodesClipboardFilesAndDisabledPeers()
    {
        const QHostAddress address = lanAddress();
        if (address.isNull()) QSKIP("A private IPv4 LAN interface is required for this integration test.");
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QString aId = QStringLiteral("10000000-0000-4000-8000-000000000001");
        const QString bId = QStringLiteral("20000000-0000-4000-8000-000000000002");
        const QString cId = QStringLiteral("30000000-0000-4000-8000-000000000003");
        const QString fakeId = QStringLiteral("00000000-0000-4000-8000-000000000004");
        const QStringList allowed{aId, bId, cId, fakeId};
        QUdpSocket observer;
        observer.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(observer.bind(QHostAddress::AnyIPv4, 45454,
                              QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint));
        QHash<QString, quint16> ports;
        QHash<QString, QHostAddress> discoveredAddresses;
        connect(&observer, &QUdpSocket::readyRead, this, [&] {
            while (observer.hasPendingDatagrams()) {
                QByteArray bytes(int(observer.pendingDatagramSize()), Qt::Uninitialized);
                QHostAddress sender;
                observer.readDatagram(bytes.data(), bytes.size(), &sender);
                const QJsonObject message = QJsonDocument::fromJson(bytes).object();
                const QString id = message.value(QStringLiteral("id")).toString();
                if (allowed.contains(id)) {
                    ports.insert(id, quint16(message.value(QStringLiteral("port")).toInt()));
                    discoveredAddresses.insert(id, sender);
                }
            }
        });
        QSettings().setValue(QStringLiteral("network/deviceId"), aId);
        LanSync a;
        QSettings().setValue(QStringLiteral("network/deviceId"), bId);
        LanSync b;
        QSettings().setValue(QStringLiteral("network/deviceId"), cId);
        LanSync c;
        a.setDeviceName(QStringLiteral("Integration A"));
        b.setDeviceName(QStringLiteral("Integration B"));
        c.setDeviceName(QStringLiteral("Integration C"));
        b.setReceiveDirectory(data.path() + QStringLiteral("/received-b"));
        c.setReceiveDirectory(data.path() + QStringLiteral("/received-c"));
        QJsonArray aPeers, bPeers, cPeers;
        auto watch = [&](LanSync &node, QJsonArray &snapshot) {
            LanSync *nodePtr = &node;
            QJsonArray *snapshotPtr = &snapshot;
            connect(&node, &LanSync::peersChanged, this, [&, nodePtr, snapshotPtr](const QJsonArray &peers) {
                *snapshotPtr = peers;
                // Never send integration-test contents to a real app found on the same LAN.
                for (const QJsonValue &value : peers) {
                    const QJsonObject peer = value.toObject();
                    const QString id = peer.value(QStringLiteral("id")).toString();
                    if (!allowed.contains(id) && peer.value(QStringLiteral("enabled")).toBool())
                        nodePtr->setPeerEnabled(id, false);
                }
            });
        };
        watch(a, aPeers); watch(b, bPeers); watch(c, cPeers);
        QSignalSpy receivedA(&a, &LanSync::clipboardReceived);
        QSignalSpy receivedB(&b, &LanSync::clipboardReceived);
        QSignalSpy receivedC(&c, &LanSync::clipboardReceived);
        QSignalSpy progressB(&b, &LanSync::transferProgress);
        QSignalSpy progressC(&c, &LanSync::transferProgress);
        QSignalSpy errorsA(&a, &LanSync::error);
        QSignalSpy errorsB(&b, &LanSync::error);
        QSignalSpy errorsC(&c, &LanSync::error);
        a.start(); b.start(); c.start();
        QVERIFY2(errorsA.isEmpty(), qPrintable(errorsA.isEmpty() ? QString() : errorsA.first().first().toString()));
        QVERIFY2(errorsB.isEmpty(), qPrintable(errorsB.isEmpty() ? QString() : errorsB.first().first().toString()));
        QVERIFY2(errorsC.isEmpty(), qPrintable(errorsC.isEmpty() ? QString() : errorsC.first().first().toString()));
        QTimer diagnostic;
        diagnostic.setSingleShot(true);
        connect(&diagnostic, &QTimer::timeout, this, [&] {
            if (connectedCount(aPeers) != 2)
                qDebug() << "Discovery diagnostic" << address << ports
                         << QJsonDocument(aPeers).toJson(QJsonDocument::Compact)
                         << QJsonDocument(bPeers).toJson(QJsonDocument::Compact)
                         << QJsonDocument(cPeers).toJson(QJsonDocument::Compact);
        });
        diagnostic.start(5000);
        QTRY_COMPARE_WITH_TIMEOUT(connectedCount(aPeers), 2, 12000);
        QTRY_COMPARE_WITH_TIMEOUT(connectedCount(bPeers), 2, 12000);
        QTRY_COMPARE_WITH_TIMEOUT(connectedCount(cPeers), 2, 12000);
        diagnostic.stop();
        const QJsonObject payload{{QStringLiteral("id"), QUuid::createUuid().toString()},
                                  {QStringLiteral("kind"), QStringLiteral("text")},
                                  {QStringLiteral("text"), QStringLiteral("Three-node copy")}};
        a.sendClipboard(payload);
        QTRY_COMPARE(receivedB.count(), 1);
        QTRY_COMPARE(receivedC.count(), 1);
        QCOMPARE(receivedA.count(), 0);
        QCOMPARE(receivedB.first().first().toJsonObject(), payload);
        QCOMPARE(receivedC.first().first().toJsonObject(), payload);

        QByteArray contents(300001, Qt::Uninitialized);
        for (int i = 0; i < contents.size(); ++i) contents[i] = char((i * 37) & 0xff);
        const QString sourcePath = data.path() + QStringLiteral("/payload.bin");
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write(contents), qint64(contents.size()));
        source.close();
        QVERIFY(b.appendFileHash());
        c.setAppendFileHash(false);
        QVERIFY(!QSettings().value("files/appendHash", true).toBool());
        a.sendFiles(QStringList{sourcePath}, QStringList{bId, cId});
        QTRY_VERIFY_WITH_TIMEOUT(completed(progressB, QString::fromUtf8("接收完成")), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(completed(progressC, QString::fromUtf8("接收完成")), 15000);
        for (const QString &folder : QStringList{QStringLiteral("/received-b"), QStringLiteral("/received-c")}) {
            QDir dir(data.path() + folder);
            const QStringList names = dir.entryList(QDir::Files);
            QCOMPARE(names.size(), 1);
            const QString hash = QString::fromLatin1(
                QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex().left(8));
            QCOMPARE(names.first(), folder.endsWith('b') ? "payload_" + hash + ".bin"
                                                        : QStringLiteral("payload.bin"));
            QFile received(dir.filePath(names.first()));
            QVERIFY(received.open(QIODevice::ReadOnly));
            QCOMPARE(QCryptographicHash::hash(received.readAll(), QCryptographicHash::Sha256),
                     QCryptographicHash::hash(contents, QCryptographicHash::Sha256));
        }

        progressC.clear();
        a.sendFiles(QStringList{sourcePath}, QStringList{cId});
        QTRY_VERIFY_WITH_TIMEOUT(completed(progressC, QString::fromUtf8("接收完成")), 15000);
        QVERIFY(QFileInfo::exists(data.path() + QStringLiteral("/received-c/payload (1).bin")));
        receivedB.clear(); receivedC.clear();
        b.setSyncEnabled(false);
        a.sendClipboard(payload);
        QTRY_COMPARE(receivedC.count(), 1);
        QTest::qWait(100);
        QCOMPARE(receivedB.count(), 0);
        receivedC.clear();
        b.sendClipboard(payload);
        QTest::qWait(100);
        QCOMPARE(receivedC.count(), 0);
        b.setSyncEnabled(true);
        a.setPeerEnabled(cId, false);
        a.sendClipboard(payload);
        QTRY_COMPARE(receivedB.count(), 1);
        QTest::qWait(100);
        QCOMPARE(receivedC.count(), 0);

        // Use the advertised TCP endpoint to verify framing bounds at the wire boundary.
        QTRY_VERIFY_WITH_TIMEOUT(ports.value(aId) != 0, 5000);
        QTcpSocket malformed;
        malformed.setProxy(QNetworkProxy::NoProxy);
        malformed.connectToHost(discoveredAddresses.value(aId, address), ports.value(aId));
        QTRY_COMPARE(malformed.state(), QAbstractSocket::ConnectedState);
        char header[4];
        qToBigEndian<quint32>(16 * 1024 * 1024 + 1, reinterpret_cast<uchar *>(header));
        QCOMPARE(malformed.write(header, 4), qint64(4));
        QTRY_COMPARE(malformed.state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(receivedA.count(), 0);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("CrossDeviceClipboardTests"));
    QCoreApplication::setApplicationName(QStringLiteral("NetworkTest-")
                                        + QUuid::createUuid().toString(QUuid::WithoutBraces));
    QTemporaryDir settings;
    if (!settings.isValid()) return 2;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings.path());
    qRegisterMetaType<QJsonArray>();
    qRegisterMetaType<QJsonObject>();
    LanSyncTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_lansync.moc"
