#ifndef CLIPBOARDMANAGER_H
#define CLIPBOARDMANAGER_H

#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QQueue>
#include <QSet>
#include <QTimer>

class QClipboard;
class QImage;

class ClipboardManager : public QObject
{
    Q_OBJECT
public:
    explicit ClipboardManager(QObject *parent = nullptr);
    ~ClipboardManager() override;

    QJsonArray history() const;
    void applyRemote(const QJsonObject &payload, const QString &source);
    void restore(const QString &id);
    void remove(const QString &id);
    void clear();

signals:
    void localClipboard(const QJsonObject &payload);
    void historyChanged();
    void error(const QString &message);

private:
    void captureClipboard();
    QJsonObject readClipboard(QString *problem) const;
    bool validate(const QJsonObject &input, QJsonObject *output,
                  QImage *image, QString *problem) const;
    void setClipboard(const QJsonObject &payload, const QImage &image);
    void appendHistory(const QJsonObject &payload, const QString &source,
                       const QImage &image);
    void loadIndex();
    void saveIndex();
    void rememberId(const QString &id);
    QString payloadPath(const QString &id) const;
    static QByteArray fingerprint(const QJsonObject &payload);

    QClipboard *m_clipboard;
    QJsonArray m_history;
    QSet<QString> m_historyIds;
    QSet<QString> m_recentIds;
    QQueue<QString> m_recentOrder;
    QString m_directory;
    QByteArray m_lastFingerprint;
    QTimer m_captureTimer;
    QTimer m_saveTimer;
    bool m_applying = false;
    bool m_dirty = false;
};

#endif
