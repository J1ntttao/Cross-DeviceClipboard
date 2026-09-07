#include "clipboardmanager.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QMimeData>
#include <QPixmap>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextDocumentFragment>
#include <QUuid>

namespace {
const qint64 MaxPayloadBytes = 16 * 1024 * 1024;
const qint64 MaxImagePixels = 16 * 1024 * 1024;
const int MaxImageDimension = 8192;
const int MaxHistory = 1000;

QString normalizedId(const QString &id)
{
    const QUuid uuid(id);
    return uuid.isNull() ? QString() : uuid.toString(QUuid::WithoutBraces);
}

bool validImageSize(const QSize &size)
{
    return size.isValid() && size.width() <= MaxImageDimension
            && size.height() <= MaxImageDimension
            && qint64(size.width()) * size.height() <= MaxImagePixels;
}

QString nowString()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}
}

ClipboardManager::ClipboardManager(QObject *parent)
    : QObject(parent), m_clipboard(QApplication::clipboard()),
      m_directory(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                  + QStringLiteral("/history"))
{
    m_captureTimer.setSingleShot(true);
    m_captureTimer.setInterval(40);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(250);
    connect(&m_captureTimer, &QTimer::timeout, this, &ClipboardManager::captureClipboard);
    connect(&m_saveTimer, &QTimer::timeout, this, &ClipboardManager::saveIndex);
    loadIndex();
    // Do not publish the clipboard that was present before this application started.
    connect(m_clipboard, &QClipboard::dataChanged, this, [this] {
        if (!m_applying)
            m_captureTimer.start();
    });
}

ClipboardManager::~ClipboardManager()
{
    saveIndex();
}

QJsonArray ClipboardManager::history() const
{
    return m_history;
}

QByteArray ClipboardManager::fingerprint(const QJsonObject &payload)
{
    QJsonObject content;
    content.insert(QStringLiteral("kind"), payload.value(QStringLiteral("kind")));
    content.insert(QStringLiteral("text"), payload.value(QStringLiteral("text")));
    content.insert(QStringLiteral("html"), payload.value(QStringLiteral("html")));
    content.insert(QStringLiteral("image"), payload.value(QStringLiteral("image")));
    return QCryptographicHash::hash(QJsonDocument(content).toJson(QJsonDocument::Compact),
                                    QCryptographicHash::Sha256);
}

QJsonObject ClipboardManager::readClipboard(QString *problem) const
{
    const QMimeData *mime = m_clipboard->mimeData(QClipboard::Clipboard);
    if (!mime || mime->hasUrls())
        return QJsonObject();
    QJsonObject payload;
    if (mime->hasImage()) {
        QImage image = qvariant_cast<QImage>(mime->imageData());
        if (image.isNull())
            image = qvariant_cast<QPixmap>(mime->imageData()).toImage();
        if (image.isNull())
            return payload;
        if (!validImageSize(image.size())) {
            *problem = tr("图片过大：最多支持 8192 像素边长、1600 万像素。");
            return payload;
        }
        QByteArray png;
        QBuffer buffer(&png);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
            *problem = tr("无法编码剪贴板图片。");
            return payload;
        }
        if (png.size() > (MaxPayloadBytes - 1024) * 3 / 4) {
            *problem = tr("剪贴板图片超过 16 MiB 传输上限。");
            return payload;
        }
        payload.insert(QStringLiteral("kind"), QStringLiteral("image"));
        payload.insert(QStringLiteral("image"), QString::fromLatin1(png.toBase64()));
    } else if (mime->hasText() || mime->hasHtml()) {
        const QString text = mime->hasText() ? mime->text()
            : QTextDocumentFragment::fromHtml(mime->html()).toPlainText();
        const QString html = mime->hasHtml() ? mime->html() : QString();
        if (text.isEmpty() && html.isEmpty())
            return payload;
        if (qint64(text.size()) + html.size() > MaxPayloadBytes) {
            *problem = tr("剪贴板内容超过 16 MiB 传输上限。");
            return payload;
        }
        payload.insert(QStringLiteral("kind"), QStringLiteral("text"));
        payload.insert(QStringLiteral("text"), text);
        if (!html.isEmpty())
            payload.insert(QStringLiteral("html"), html);
    } else {
        return payload;
    }
    payload.insert(QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces));
    payload.insert(QStringLiteral("timestamp"), nowString());
    return payload;
}

bool ClipboardManager::validate(const QJsonObject &input, QJsonObject *output,
                                QImage *image, QString *problem) const
{
    const QString id = normalizedId(input.value(QStringLiteral("id")).toString());
    const QString kind = input.value(QStringLiteral("kind")).toString();
    if (id.isEmpty() || (kind != QLatin1String("text") && kind != QLatin1String("image"))) {
        *problem = tr("已忽略格式无效的剪贴板内容。");
        return false;
    }
    if (QJsonDocument(input).toJson(QJsonDocument::Compact).size() > MaxPayloadBytes) {
        *problem = tr("剪贴板内容超过 16 MiB 传输上限。");
        return false;
    }
    QJsonObject result;
    result.insert(QStringLiteral("id"), id);
    result.insert(QStringLiteral("kind"), kind);
    QDateTime timestamp = QDateTime::fromString(input.value(QStringLiteral("timestamp")).toString(),
                                               Qt::ISODateWithMs);
    if (!timestamp.isValid())
        timestamp = QDateTime::currentDateTimeUtc();
    result.insert(QStringLiteral("timestamp"), timestamp.toUTC().toString(Qt::ISODateWithMs));
    if (kind == QLatin1String("text")) {
        const QString text = input.value(QStringLiteral("text")).toString();
        const QString html = input.value(QStringLiteral("html")).toString();
        if (text.isEmpty() && html.isEmpty()) {
            *problem = tr("已忽略空的剪贴板内容。");
            return false;
        }
        result.insert(QStringLiteral("text"), text.isEmpty() && !html.isEmpty()
                      ? QTextDocumentFragment::fromHtml(html).toPlainText() : text);
        if (!html.isEmpty())
            result.insert(QStringLiteral("html"), html);
    } else {
        const QByteArray png = QByteArray::fromBase64(input.value(QStringLiteral("image"))
                                                     .toString().toLatin1());
        if (!png.startsWith(QByteArray::fromHex("89504e470d0a1a0a"))) {
            *problem = tr("收到的图片不是有效 PNG。");
            return false;
        }
        QBuffer buffer;
        buffer.setData(png);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "PNG");
        if (!validImageSize(reader.size())) {
            *problem = tr("收到的图片尺寸无效或超过限制。");
            return false;
        }
        *image = reader.read();
        if (image->isNull() || !validImageSize(image->size())) {
            *problem = tr("收到的 PNG 图片已损坏。");
            return false;
        }
        result.insert(QStringLiteral("image"), QString::fromLatin1(png.toBase64()));
    }
    if (QJsonDocument(result).toJson(QJsonDocument::Compact).size() > MaxPayloadBytes) {
        *problem = tr("剪贴板内容超过 16 MiB 传输上限。");
        return false;
    }
    *output = result;
    return true;
}

void ClipboardManager::captureClipboard()
{
    if (m_applying)
        return;
    QString problem;
    const QJsonObject input = readClipboard(&problem);
    if (!problem.isEmpty()) {
        emit error(problem);
        return;
    }
    if (input.isEmpty()) {
        m_lastFingerprint.clear();
        return;
    }
    QJsonObject payload;
    QImage image;
    if (!validate(input, &payload, &image, &problem)) {
        emit error(problem);
        return;
    }
    const QByteArray hash = fingerprint(payload);
    if (hash == m_lastFingerprint)
        return;
    m_lastFingerprint = hash;
    appendHistory(payload, tr("本机"), image);
    emit localClipboard(payload);
}

void ClipboardManager::setClipboard(const QJsonObject &payload, const QImage &image)
{
    m_captureTimer.stop();
    m_applying = true;
    QMimeData *mime = new QMimeData;
    if (payload.value(QStringLiteral("kind")).toString() == QLatin1String("image")) {
        mime->setImageData(image);
    } else {
        mime->setText(payload.value(QStringLiteral("text")).toString());
        if (payload.contains(QStringLiteral("html")))
            mime->setHtml(payload.value(QStringLiteral("html")).toString());
    }
    m_clipboard->setMimeData(mime, QClipboard::Clipboard);
    // Some platforms emit a delayed notification or normalize the clipboard data.
    // Fingerprint the actual readback as well as guarding synchronous notifications.
    QString ignored;
    const QJsonObject actual = readClipboard(&ignored);
    m_lastFingerprint = fingerprint(actual.isEmpty() ? payload : actual);
    m_applying = false;
}

void ClipboardManager::applyRemote(const QJsonObject &input, const QString &source)
{
    const QString id = normalizedId(input.value(QStringLiteral("id")).toString());
    if (m_historyIds.contains(id) || m_recentIds.contains(id))
        return;
    QString problem;
    QJsonObject payload;
    QImage image;
    if (!validate(input, &payload, &image, &problem)) {
        emit error(problem);
        return;
    }
    rememberId(id);
    setClipboard(payload, image);
    appendHistory(payload, source.left(200), image);
}

void ClipboardManager::rememberId(const QString &id)
{
    if (m_recentIds.contains(id))
        return;
    m_recentIds.insert(id);
    m_recentOrder.enqueue(id);
    while (m_recentOrder.size() > 4096)
        m_recentIds.remove(m_recentOrder.dequeue());
}

QString ClipboardManager::payloadPath(const QString &id) const
{
    const QString safeId = normalizedId(id);
    return safeId.isEmpty() ? QString() : m_directory + QLatin1Char('/') + safeId + QStringLiteral(".json");
}

void ClipboardManager::appendHistory(const QJsonObject &payload, const QString &source,
                                     const QImage &image)
{
    const QString id = payload.value(QStringLiteral("id")).toString();
    if (m_historyIds.contains(id))
        return;
    rememberId(id);
    if (!QDir().mkpath(m_directory)) {
        emit error(tr("无法创建剪贴板历史目录。"));
        return;
    }
    QSaveFile file(payloadPath(id));
    const QByteArray bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        emit error(tr("无法保存剪贴板历史：%1").arg(file.errorString()));
        return;
    }
    QJsonObject metadata;
    metadata.insert(QStringLiteral("id"), id);
    metadata.insert(QStringLiteral("kind"), payload.value(QStringLiteral("kind")));
    metadata.insert(QStringLiteral("timestamp"), payload.value(QStringLiteral("timestamp")));
    metadata.insert(QStringLiteral("source"), source);
    if (image.isNull()) {
        metadata.insert(QStringLiteral("preview"), payload.value(QStringLiteral("text")).toString()
                        .left(240).simplified());
    } else {
        metadata.insert(QStringLiteral("preview"), tr("图片 %1 × %2").arg(image.width()).arg(image.height()));
        metadata.insert(QStringLiteral("width"), image.width());
        metadata.insert(QStringLiteral("height"), image.height());
    }
    m_history.prepend(metadata);
    m_historyIds.insert(id);
    while (m_history.size() > MaxHistory) {
        const QString oldId = m_history.last().toObject().value(QStringLiteral("id")).toString();
        m_history.removeLast();
        m_historyIds.remove(oldId);
        QFile::remove(payloadPath(oldId));
    }
    m_dirty = true;
    m_saveTimer.start();
    emit historyChanged();
}

void ClipboardManager::restore(const QString &requestedId)
{
    const QString id = normalizedId(requestedId);
    if (!m_historyIds.contains(id))
        return;
    QFile file(payloadPath(id));
    if (!file.open(QIODevice::ReadOnly) || file.size() > MaxPayloadBytes) {
        file.close();
        remove(id);
        emit error(tr("该历史记录无法读取，已移除。"));
        return;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    file.close();
    QString problem;
    QJsonObject payload;
    QImage image;
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
            || !validate(document.object(), &payload, &image, &problem)
            || payload.value(QStringLiteral("id")).toString() != id) {
        remove(id);
        emit error(tr("该历史记录已损坏，已移除。"));
        return;
    }
    payload.insert(QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces));
    payload.insert(QStringLiteral("timestamp"), nowString());
    setClipboard(payload, image);
    appendHistory(payload, tr("本机 · 历史恢复"), image);
    emit localClipboard(payload);
}

void ClipboardManager::remove(const QString &requestedId)
{
    const QString id = normalizedId(requestedId);
    for (int i = 0; i < m_history.size(); ++i) {
        if (m_history.at(i).toObject().value(QStringLiteral("id")).toString() == id) {
            m_history.removeAt(i);
            m_historyIds.remove(id);
            QFile::remove(payloadPath(id));
            m_dirty = true;
            m_saveTimer.start();
            emit historyChanged();
            return;
        }
    }
}

void ClipboardManager::clear()
{
    for (const QJsonValue &value : m_history)
        QFile::remove(payloadPath(value.toObject().value(QStringLiteral("id")).toString()));
    m_history = QJsonArray();
    m_historyIds.clear();
    m_dirty = true;
    saveIndex();
    emit historyChanged();
}

void ClipboardManager::loadIndex()
{
    QFile file(m_directory + QStringLiteral("/index.json"));
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) {
        QTimer::singleShot(0, this, [this] { emit error(tr("无法读取剪贴板历史索引。")); });
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isArray()) {
        QTimer::singleShot(0, this, [this] { emit error(tr("剪贴板历史索引已损坏。")); });
        return;
    }
    const QJsonArray entries = document.array();
    for (const QJsonValue &value : entries) {
        const QJsonObject entry = value.toObject();
        const QString id = normalizedId(entry.value(QStringLiteral("id")).toString());
        const QString kind = entry.value(QStringLiteral("kind")).toString();
        const QFileInfo info(payloadPath(id));
        if (id.isEmpty() || m_historyIds.contains(id) || !info.isFile()
                || info.size() <= 0 || info.size() > MaxPayloadBytes
                || (kind != QLatin1String("text") && kind != QLatin1String("image")))
            continue;
        QJsonObject clean;
        clean.insert(QStringLiteral("id"), id);
        clean.insert(QStringLiteral("kind"), kind);
        clean.insert(QStringLiteral("preview"), entry.value(QStringLiteral("preview")).toString().left(240));
        clean.insert(QStringLiteral("source"), entry.value(QStringLiteral("source")).toString().left(200));
        clean.insert(QStringLiteral("timestamp"), entry.value(QStringLiteral("timestamp")).toString().left(40));
        if (kind == QLatin1String("image")) {
            clean.insert(QStringLiteral("width"), entry.value(QStringLiteral("width")).toInt());
            clean.insert(QStringLiteral("height"), entry.value(QStringLiteral("height")).toInt());
        }
        if (m_history.size() >= MaxHistory) {
            QFile::remove(info.filePath());
            continue;
        }
        m_history.append(clean);
        m_historyIds.insert(id);
    }
    m_dirty = true;
    m_saveTimer.start();
}

void ClipboardManager::saveIndex()
{
    if (!m_dirty)
        return;
    if (!QDir().mkpath(m_directory)) {
        emit error(tr("无法创建剪贴板历史目录。"));
        return;
    }
    QSaveFile file(m_directory + QStringLiteral("/index.json"));
    const QByteArray bytes = QJsonDocument(m_history).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        emit error(tr("无法保存剪贴板历史索引：%1").arg(file.errorString()));
        return;
    }
    m_dirty = false;
}
