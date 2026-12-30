#ifndef LANSYNC_H
#define LANSYNC_H

#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QScopedPointer>

class LanSyncPrivate;

// All operations run asynchronously in the owning (normally GUI) thread.
class LanSync : public QObject
{
    Q_OBJECT
public:
    explicit LanSync(QObject *parent = nullptr);
    ~LanSync() override;
    void start();
    QString deviceId() const;
    QString deviceName() const;
    void setDeviceName(const QString &name);
    void setSyncEnabled(bool enabled);
    void setPeerEnabled(const QString &id, bool enabled);
    void sendClipboard(const QJsonObject &payload);
    void sendFiles(const QStringList &paths, const QStringList &peerIds);
    void setReceiveDirectory(const QString &directory);
    bool appendFileHash() const;
    void setAppendFileHash(bool enabled);
    void setAcceptFiles(bool enabled);

signals:
    void peersChanged(const QJsonArray &peers);
    void clipboardReceived(const QJsonObject &payload, const QString &source);
    void transferProgress(const QString &id, const QString &label,
                          qint64 done, qint64 total, const QString &status);
    void notification(const QString &message);
    void error(const QString &message);

private:
    QScopedPointer<LanSyncPrivate> d;
};

#endif
