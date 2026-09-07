#include <QtTest>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QMimeData>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>

#include "clipboardmanager.h"

class ClipboardManagerTest : public QObject
{
    Q_OBJECT

private:
    ClipboardManager *manager = nullptr;
    QString storageDirectory;

    static QJsonObject textPayload(const QString &text)
    {
        return QJsonObject{
            {QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {QStringLiteral("kind"), QStringLiteral("text")},
            {QStringLiteral("text"), text},
            {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}
        };
    }

    static bool containsId(const QJsonArray &history, const QString &id)
    {
        for (const QJsonValue &entry : history) {
            if (entry.toObject().value(QStringLiteral("id")).toString() == id)
                return true;
        }
        return false;
    }

private slots:
    void init()
    {
        // Each case has its own Qt test-data directory, never the production profile.
        QCoreApplication::setApplicationName(QStringLiteral("ClipboardTest-")
                                            + QUuid::createUuid().toString(QUuid::WithoutBraces));
        storageDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QVERIFY(!storageDirectory.isEmpty());
        QVERIFY(storageDirectory.contains(QCoreApplication::applicationName()));
        QApplication::clipboard()->clear();
        manager = new ClipboardManager;
        QCOMPARE(manager->history().size(), 0);
    }

    void cleanup()
    {
        delete manager;
        manager = nullptr;
        QApplication::clipboard()->clear();
        if (!storageDirectory.isEmpty()) {
            // Guard cleanup using the unique directory created for this test case.
            QVERIFY(storageDirectory.contains(QCoreApplication::applicationName()));
            QVERIFY(!QDir(storageDirectory).exists() || QDir(storageDirectory).removeRecursively());
        }
    }

    void remoteTextAndMetadata()
    {
        QSignalSpy local(manager, &ClipboardManager::localClipboard);
        const QJsonObject payload = textPayload(QString::fromUtf8("跨设备复制\nsecond line"));
        manager->applyRemote(payload, QStringLiteral("Laptop A"));
        QCOMPARE(QApplication::clipboard()->text(), payload.value(QStringLiteral("text")).toString());
        QCOMPARE(manager->history().size(), 1);
        const QJsonObject entry = manager->history().first().toObject();
        QCOMPARE(entry.value(QStringLiteral("id")).toString(), payload.value(QStringLiteral("id")).toString());
        QCOMPARE(entry.value(QStringLiteral("kind")).toString(), QStringLiteral("text"));
        QCOMPARE(entry.value(QStringLiteral("source")).toString(), QStringLiteral("Laptop A"));
        QVERIFY(!entry.value(QStringLiteral("preview")).toString().isEmpty());
        QVERIFY(!entry.value(QStringLiteral("timestamp")).toString().isEmpty());
        QTest::qWait(30);
        QCOMPARE(local.count(), 0);
    }

    void remoteHtml()
    {
        QJsonObject payload = textPayload(QStringLiteral("Formatted text"));
        payload.insert(QStringLiteral("html"), QStringLiteral("<p><b>Formatted</b> text</p>"));
        QSignalSpy local(manager, &ClipboardManager::localClipboard);
        manager->applyRemote(payload, QStringLiteral("Desktop"));
        const QMimeData *mime = QApplication::clipboard()->mimeData();
        QVERIFY(mime);
        QCOMPARE(mime->text(), QStringLiteral("Formatted text"));
        QCOMPARE(mime->html(), payload.value(QStringLiteral("html")).toString());
        QTest::qWait(30);
        QCOMPARE(local.count(), 0);
    }

    void remoteImage()
    {
        QImage original(17, 9, QImage::Format_ARGB32);
        original.fill(QColor(30, 80, 160, 255));
        original.setPixelColor(8, 4, QColor(255, 0, 100, 96));
        QByteArray encoded;
        QBuffer buffer(&encoded);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(original.save(&buffer, "PNG"));
        QJsonObject payload = textPayload(QString());
        payload.remove(QStringLiteral("text"));
        payload.insert(QStringLiteral("kind"), QStringLiteral("image"));
        payload.insert(QStringLiteral("image"), QString::fromLatin1(encoded.toBase64()));
        QSignalSpy local(manager, &ClipboardManager::localClipboard);
        manager->applyRemote(payload, QStringLiteral("Image sender"));
        const QImage actual = QApplication::clipboard()->image().convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(actual, original);
        QCOMPARE(manager->history().size(), 1);
        QTest::qWait(30);
        QCOMPARE(local.count(), 0);
    }

    void duplicateIdIsIgnored()
    {
        QJsonObject payload = textPayload(QStringLiteral("Original"));
        manager->applyRemote(payload, QStringLiteral("A"));
        payload.insert(QStringLiteral("text"), QStringLiteral("Replay with different content"));
        manager->applyRemote(payload, QStringLiteral("B"));
        QCOMPARE(manager->history().size(), 1);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Original"));
    }

    void remoteDoesNotSuppressNextLocalCopy()
    {
        QSignalSpy local(manager, &ClipboardManager::localClipboard);
        manager->applyRemote(textPayload(QStringLiteral("Remote")), QStringLiteral("A"));
        QApplication::clipboard()->setText(QStringLiteral("Immediately following local copy"));
        QTRY_COMPARE(local.count(), 1);
        QCOMPARE(local.first().first().toJsonObject().value(QStringLiteral("text")).toString(),
                 QStringLiteral("Immediately following local copy"));
        QCOMPARE(manager->history().size(), 2);
    }

    void restoreCreatesNewEventExactlyOnce()
    {
        const QJsonObject first = textPayload(QStringLiteral("Restore me"));
        manager->applyRemote(first, QStringLiteral("A"));
        manager->applyRemote(textPayload(QStringLiteral("Current clipboard")), QStringLiteral("B"));
        QSignalSpy local(manager, &ClipboardManager::localClipboard);
        manager->restore(first.value(QStringLiteral("id")).toString());
        QTRY_COMPARE(local.count(), 1);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Restore me"));
        const QJsonObject restored = local.first().first().toJsonObject();
        QCOMPARE(restored.value(QStringLiteral("text")).toString(), QStringLiteral("Restore me"));
        QVERIFY(restored.value(QStringLiteral("id")) != first.value(QStringLiteral("id")));
        QVERIFY(!QUuid(restored.value(QStringLiteral("id")).toString()).isNull());
        QTest::qWait(50);
        QCOMPARE(local.count(), 1);
    }

    void historyLimitAndPersistentReload()
    {
        QStringList identifiers;
        for (int i = 0; i < 1005; ++i) {
            const QJsonObject payload = textPayload(QStringLiteral("History entry %1").arg(i));
            identifiers.append(payload.value(QStringLiteral("id")).toString());
            manager->applyRemote(payload, QStringLiteral("History sender"));
            if (i == 1000)
                QCOMPARE(manager->history().size(), 1000);
        }
        QCOMPARE(manager->history().size(), 1000);
        for (int i = 0; i < 5; ++i)
            QVERIFY(!containsId(manager->history(), identifiers.at(i)));
        QVERIFY(containsId(manager->history(), identifiers.last()));
        delete manager;
        QApplication::clipboard()->setText(QStringLiteral("Replaced before reloading history"));
        manager = new ClipboardManager;
        QCOMPARE(manager->history().size(), 1000);
        QVERIFY(containsId(manager->history(), identifiers.last()));
        manager->restore(identifiers.last());
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("History entry 1004"));
        QCOMPARE(manager->history().size(), 1000);
    }

    void malformedPayloadsDoNotReplaceClipboard()
    {
        manager->applyRemote(textPayload(QStringLiteral("Keep this")), QStringLiteral("A"));
        QList<QJsonObject> invalid;
        invalid.append(QJsonObject{});
        QJsonObject wrongKind = textPayload(QStringLiteral("Bad kind"));
        wrongKind.insert(QStringLiteral("kind"), QStringLiteral("unsupported"));
        invalid.append(wrongKind);
        QJsonObject wrongId = textPayload(QStringLiteral("Bad identifier"));
        wrongId.insert(QStringLiteral("id"), QStringLiteral("../../outside"));
        invalid.append(wrongId);
        QJsonObject badImage = textPayload(QString());
        badImage.remove(QStringLiteral("text"));
        badImage.insert(QStringLiteral("kind"), QStringLiteral("image"));
        badImage.insert(QStringLiteral("image"), QString::fromLatin1(QByteArray("not a PNG").toBase64()));
        invalid.append(badImage);
        QJsonObject badText = textPayload(QStringLiteral("Bad text type"));
        badText.insert(QStringLiteral("text"), QJsonArray{42});
        invalid.append(badText);
        for (const QJsonObject &payload : invalid) {
            manager->applyRemote(payload, QStringLiteral("Malformed sender"));
            QCOMPARE(manager->history().size(), 1);
            QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Keep this"));
        }
    }

    void removeClearAndPersistentReload()
    {
        const QJsonObject first = textPayload(QStringLiteral("First"));
        const QJsonObject second = textPayload(QStringLiteral("Second"));
        manager->applyRemote(first, QStringLiteral("A"));
        manager->applyRemote(second, QStringLiteral("A"));
        QSignalSpy local(manager, &ClipboardManager::localClipboard);
        manager->remove(first.value(QStringLiteral("id")).toString());
        QCOMPARE(manager->history().size(), 1);
        QVERIFY(containsId(manager->history(), second.value(QStringLiteral("id")).toString()));
        delete manager;
        manager = new ClipboardManager;
        QCOMPARE(manager->history().size(), 1);
        QVERIFY(containsId(manager->history(), second.value(QStringLiteral("id")).toString()));
        manager->clear();
        QCOMPARE(manager->history().size(), 0);
        delete manager;
        manager = new ClipboardManager;
        QCOMPARE(manager->history().size(), 0);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Second"));
        QCOMPARE(local.count(), 0);
    }
};

int main(int argc, char **argv)
{
    // Offscreen uses an in-process clipboard: these tests never modify the real desktop clipboard.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        return 2;
    QCoreApplication::setOrganizationName(QStringLiteral("CrossDeviceClipboardTests"));
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir settings;
    if (!settings.isValid())
        return 3;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings.path());
    ClipboardManagerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_clipboardmanager.moc"
