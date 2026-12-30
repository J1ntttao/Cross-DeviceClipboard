#include "lansync.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QQueue>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QSet>
#include <QSettings>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>
#include <QtEndian>
#include <algorithm>

namespace {
const quint16 DiscoveryPort = 45454;
const quint16 PreferredTcpPort = 45455;
const quint32 MaxFrame = 16 * 1024 * 1024;
const qint64 MaxFile = Q_INT64_C(10) * 1024 * 1024 * 1024;
const qint64 ChunkSize = 48 * 1024;
const qint64 WriteWatermark = 256 * 1024;
const char Protocol[] = "CrossDeviceClipboard/1";
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
QString uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool validId(const QString &id) { return !QUuid(id).isNull(); }
bool privateIpv4(quint32 ip)
{
    return (ip & 0xff000000U) == 0x0a000000U
        || (ip & 0xfff00000U) == 0xac100000U
        || (ip & 0xffff0000U) == 0xc0a80000U
        || (ip & 0xffff0000U) == 0xa9fe0000U;
}

struct Peer {
    QString id, name;
    QHostAddress address;
    quint16 port = 0;
    qint64 lastSeen = 0;
    qint64 lastAttempt = 0;
    QTcpSocket *socket = nullptr;
};
struct OutgoingFile {
    QString id, path, label;
    QSharedPointer<QFile> file;
    QSharedPointer<QCryptographicHash> hash;
    qint64 size = 0, sent = 0, lastActive = 0;
    enum Phase { Queued, AwaitAccept, Sending, AwaitDone } phase = Queued;
};
struct IncomingFile {
    QString id, path, label;
    QSharedPointer<QTemporaryFile> file;
    bool appendHash = true;
    QSharedPointer<QCryptographicHash> hash;
    qint64 size = 0, received = 0, lastActive = 0;
};
struct Connection {
    QString peerId, expectedId;
    QByteArray buffer;
    bool outgoing = false;
    qint64 lastSeen = now(), opened = now();
    QQueue<QSharedPointer<OutgoingFile>> outgoingFiles;
    QHash<QString, QSharedPointer<IncomingFile>> incomingFiles;
};
}

class LanSyncPrivate
{
public:
    explicit LanSyncPrivate(LanSync *owner) : q(owner), udp(owner), server(owner), timer(owner)
    {
        // LAN traffic must never be sent through a system or application proxy.
        udp.setProxy(QNetworkProxy::NoProxy);
        server.setProxy(QNetworkProxy::NoProxy);
        QSettings settings;
        id = settings.value("network/deviceId").toString();
        if (!validId(id)) { id = uuid(); settings.setValue("network/deviceId", id); }
        name = settings.value("network/deviceName", QHostInfo::localHostName()).toString().left(80);
        const QStringList saved = settings.value("network/disabledPeers").toStringList();
        for (const QString &peer : saved) disabled.insert(peer);
        receiveDirectory = settings.value("files/receiveDirectory",
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
            + "/Cross-DeviceClipboard").toString();
        acceptFiles = settings.value("files/accept", true).toBool();
        appendHash = settings.value("files/appendHash", true).toBool();
        syncEnabled = settings.value("network/syncEnabled", true).toBool();
        QObject::connect(&udp, &QUdpSocket::readyRead, q, [this] { readDiscovery(); });
        QObject::connect(&server, &QTcpServer::newConnection, q, [this] {
            while (server.hasPendingConnections()) {
                QTcpSocket *socket = server.nextPendingConnection();
                if (!isLocalSubnet(socket->peerAddress()) || connections.size() >= 64) {
                    socket->abort(); socket->deleteLater(); continue;
                }
                attach(socket, false, QString());
                hello(socket);
            }
        });
        QObject::connect(&timer, &QTimer::timeout, q, [this] { tick(); });
    }

    ~LanSyncPrivate()
    {
        timer.stop();
        for (QTcpSocket *socket : connections.keys()) {
            QObject::disconnect(socket, nullptr, q, nullptr);
            socket->abort();
            delete socket;
        }
    }

    LanSync *q;
    QUdpSocket udp;
    QTcpServer server;
    QTimer timer;
    QString id, name, receiveDirectory;
    bool started = false, syncEnabled = true, acceptFiles = true;
    bool appendHash = true;
    QSet<QString> disabled, seenIds;
    QQueue<QString> recentIds;
    QHash<QString, Peer> peers;
    QHash<QTcpSocket *, QSharedPointer<Connection>> connections;
    mutable QList<QNetworkAddressEntry> cachedAddresses;
    mutable qint64 interfacesRefreshed = 0;
    int ticks = 0;

    QList<QNetworkAddressEntry> addresses() const
    {
        // Enumerating Windows adapters can be slow, especially with VPN adapters.
        // Share a short-lived snapshot across broadcasts and socket validation.
        if (interfacesRefreshed && now() - interfacesRefreshed < 5000) return cachedAddresses;
        interfacesRefreshed = now();
        QList<QNetworkAddressEntry> result;
        for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
            const auto flags = iface.flags();
            if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
                || (flags & QNetworkInterface::IsLoopBack)) continue;
            for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
                if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol
                    && privateIpv4(entry.ip().toIPv4Address()) && entry.prefixLength() > 0
                    && entry.prefixLength() < 32) result.append(entry);
            }
        }
        cachedAddresses = result;
        return cachedAddresses;
    }

    bool isLocalSubnet(const QHostAddress &address) const
    {
        bool ok = false;
        const quint32 ip = address.toIPv4Address(&ok);
        if (!ok || !privateIpv4(ip)) return false;
        const auto entries = addresses();
        for (const auto &entry : entries) {
            const quint32 mask = entry.netmask().toIPv4Address();
            if ((ip & mask) == (entry.ip().toIPv4Address() & mask)
                && ip != entry.broadcast().toIPv4Address() && (ip & ~mask) != 0) return true;
        }
        return false;
    }

    bool enabled(const QString &peerId) const { return !disabled.contains(peerId); }

    void publishPeers()
    {
        QJsonArray result;
        QStringList keys = peers.keys();
        std::sort(keys.begin(), keys.end(), [this](const QString &a, const QString &b) {
            return peers.value(a).name.localeAwareCompare(peers.value(b).name) < 0;
        });
        for (const QString &key : keys) {
            const Peer &peer = peers[key];
            result.append(QJsonObject{{"id", peer.id}, {"name", peer.name},
                {"address", peer.address.toString()}, {"connected", peer.socket != nullptr},
                {"enabled", enabled(peer.id)}});
        }
        emit q->peersChanged(result);
    }

    bool send(QTcpSocket *socket, const QJsonObject &object)
    {
        if (socket->state() != QAbstractSocket::ConnectedState) return false;
        const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Compact);
        if (data.isEmpty() || quint32(data.size()) > MaxFrame) return false;
        // Bound queued clipboard data even when a remote device stops reading.
        if (socket->bytesToWrite() > 2 * qint64(MaxFrame)) return false;
        char header[4];
        qToBigEndian<quint32>(quint32(data.size()), reinterpret_cast<uchar *>(header));
        return socket->write(header, 4) == 4 && socket->write(data) == data.size();
    }

    void hello(QTcpSocket *socket)
    {
        send(socket, QJsonObject{{"type", "hello"}, {"protocol", Protocol},
            {"id", id}, {"name", name}, {"port", int(server.serverPort())}});
    }

    void broadcast()
    {
        if (!started) return;
        const QByteArray data = QJsonDocument(QJsonObject{{"protocol", Protocol},
            {"id", id}, {"name", name}, {"port", int(server.serverPort())}})
            .toJson(QJsonDocument::Compact);
        QSet<quint32> destinations;
        for (const auto &entry : addresses()) {
            const quint32 target = entry.broadcast().toIPv4Address();
            if (!target || destinations.contains(target)) continue;
            destinations.insert(target);
            udp.writeDatagram(data, entry.broadcast(), DiscoveryPort);
        }
    }

    void readDiscovery()
    {
        while (udp.hasPendingDatagrams()) {
            QHostAddress sender;
            QByteArray data;
            data.resize(int(qMin<qint64>(udp.pendingDatagramSize(), 4096)));
            udp.readDatagram(data.data(), data.size(), &sender);
            if (!isLocalSubnet(sender)) continue;
            const QJsonObject object = QJsonDocument::fromJson(data).object();
            const QString peerId = object.value("id").toString();
            const int port = object.value("port").toInt();
            if (object.value("protocol").toString() != QLatin1String(Protocol)
                || !validId(peerId) || peerId == id || port < 1 || port > 65535
                || (!peers.contains(peerId) && peers.size() >= 128)) continue;
            Peer &peer = peers[peerId];
            const QString peerName = object.value("name").toString().left(80);
            const bool changed = peer.id.isEmpty() || peer.name != peerName || peer.address != sender;
            peer.id = peerId; peer.name = peerName; peer.address = sender;
            peer.port = quint16(port); peer.lastSeen = now();
            connectPeer(peerId);
            if (changed) publishPeers();
        }
    }

    void connectPeer(const QString &peerId)
    {
        if (!peers.contains(peerId) || !enabled(peerId) || id >= peerId) return;
        Peer &peer = peers[peerId];
        if (peer.socket || now() - peer.lastAttempt < 5000 || !isLocalSubnet(peer.address)) return;
        for (const auto &connection : connections)
            if (connection->expectedId == peerId) return;
        peer.lastAttempt = now();
        QTcpSocket *socket = new QTcpSocket(q);
        socket->setProxy(QNetworkProxy::NoProxy);
        attach(socket, true, peerId);
        QObject::connect(socket, &QTcpSocket::connected, q, [this, socket] { hello(socket); });
        socket->connectToHost(peer.address, peer.port);
    }

    void attach(QTcpSocket *socket, bool outgoing, const QString &expectedId)
    {
        QSharedPointer<Connection> connection(new Connection);
        connection->outgoing = outgoing; connection->expectedId = expectedId;
        connections.insert(socket, connection);
        socket->setReadBufferSize(MaxFrame + 4);
        socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        QObject::connect(socket, &QTcpSocket::readyRead, q, [this, socket] { read(socket); });
        QObject::connect(socket, &QTcpSocket::bytesWritten, q, [this, socket](qint64) { pump(socket); });
        QObject::connect(socket, &QTcpSocket::disconnected, q, [this, socket] { cleanup(socket); });
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        QObject::connect(socket, &QTcpSocket::errorOccurred, q, [this, socket](QAbstractSocket::SocketError) {
#else
        QObject::connect(socket, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::error), q,
                         [this, socket](QAbstractSocket::SocketError) {
#endif
            if (socket->state() == QAbstractSocket::UnconnectedState) cleanup(socket);
        });
    }

    void cleanup(QTcpSocket *socket)
    {
        const auto connection = connections.take(socket);
        if (!connection) return;
        if (peers.contains(connection->peerId) && peers[connection->peerId].socket == socket)
            peers[connection->peerId].socket = nullptr;
        for (const auto &file : connection->outgoingFiles)
            emit q->transferProgress(file->id, file->label, file->sent, file->size, QStringLiteral("连接中断"));
        for (const auto &file : connection->incomingFiles) {
            emit q->transferProgress(file->id, file->label, file->received, file->size, QStringLiteral("连接中断"));
        }
        QObject::disconnect(socket, nullptr, q, nullptr);
        socket->abort(); socket->deleteLater();
        publishPeers();
    }

    void read(QTcpSocket *socket)
    {
        const auto connection = connections.value(socket);
        if (!connection) return;
        while (socket->bytesAvailable() > 0) {
            const qint64 capacity = qint64(MaxFrame) + 4 - connection->buffer.size();
            if (capacity <= 0) { cleanup(socket); return; }
            connection->buffer.append(socket->read(qMin(capacity, socket->bytesAvailable())));
            while (connection->buffer.size() >= 4) {
                const quint32 length = qFromBigEndian<quint32>(
                    reinterpret_cast<const uchar *>(connection->buffer.constData()));
                if (!length || length > MaxFrame) { cleanup(socket); return; }
                if (connection->buffer.size() < qint64(length) + 4) break;
                const QByteArray data = connection->buffer.mid(4, int(length));
                connection->buffer.remove(0, int(length) + 4);
                QJsonParseError parseError;
                const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
                if (parseError.error != QJsonParseError::NoError || !doc.isObject()) { cleanup(socket); return; }
                connection->lastSeen = now();
                handle(socket, doc.object());
                if (!connections.contains(socket)) return;
            }
        }
    }

    bool remember(const QString &messageId)
    {
        if (!validId(messageId) || seenIds.contains(messageId)) return false;
        seenIds.insert(messageId); recentIds.enqueue(messageId);
        while (recentIds.size() > 4096) seenIds.remove(recentIds.dequeue());
        return true;
    }

    void handle(QTcpSocket *socket, const QJsonObject &object)
    {
        const auto connection = connections.value(socket);
        const QString type = object.value("type").toString();
        if (type == QLatin1String("hello")) {
            const QString peerId = object.value("id").toString();
            if (!connection->peerId.isEmpty() || object.value("protocol").toString() != QLatin1String(Protocol)
                || !validId(peerId) || peerId == id || !enabled(peerId)
                || (!connection->expectedId.isEmpty() && connection->expectedId != peerId)
                || connection->outgoing != (id < peerId) || !isLocalSubnet(socket->peerAddress())
                || (peers.contains(peerId) && peers[peerId].socket)) { cleanup(socket); return; }
            Peer &peer = peers[peerId];
            peer.id = peerId; peer.name = object.value("name").toString().left(80);
            peer.address = socket->peerAddress(); peer.socket = socket; peer.lastSeen = now();
            const int port = object.value("port").toInt();
            if (port > 0 && port <= 65535) peer.port = quint16(port);
            connection->peerId = peerId;
            publishPeers();
            return;
        }
        if (connection->peerId.isEmpty() || !enabled(connection->peerId)) { cleanup(socket); return; }
        if (type == QLatin1String("ping")) { send(socket, QJsonObject{{"type", "pong"}}); return; }
        if (type == QLatin1String("pong")) return;
        if (type == QLatin1String("clipboard")) {
            if (!syncEnabled || !object.value("payload").isObject()
                || !remember(object.value("messageId").toString())) return;
            emit q->clipboardReceived(object.value("payload").toObject(), peers.value(connection->peerId).name);
        } else if (type == QLatin1String("file_begin")) {
            receiveBegin(socket, object);
        } else if (type == QLatin1String("file_chunk")) {
            receiveChunk(socket, object);
        } else if (type == QLatin1String("file_end")) {
            receiveEnd(socket, object);
        } else if (type == QLatin1String("file_accept")) {
            if (!connection->outgoingFiles.isEmpty()) {
                const auto file = connection->outgoingFiles.head();
                if (file->id == object.value("id").toString() && file->phase == OutgoingFile::AwaitAccept) {
                    file->phase = OutgoingFile::Sending; file->lastActive = now(); pump(socket);
                }
            }
        } else if (type == QLatin1String("file_done") || type == QLatin1String("file_reject")) {
            const QString fileId = object.value("id").toString();
            if (!connection->outgoingFiles.isEmpty() && connection->outgoingFiles.head()->id == fileId) {
                const auto file = connection->outgoingFiles.head();
                if (type == QLatin1String("file_done") && file->phase != OutgoingFile::AwaitDone) return;
                connection->outgoingFiles.dequeue();
                emit q->transferProgress(file->id, file->label, file->sent, file->size,
                    type == QLatin1String("file_done") ? QStringLiteral("发送完成")
                    : QStringLiteral("失败：") + object.value("reason").toString().left(160));
                pump(socket);
            }
        } else if (type == QLatin1String("file_cancel")) {
            failReceive(socket, object.value("id").toString(), QStringLiteral("发送方取消传输"));
        }
    }

    QString safePath(QString fileName)
    {
        fileName.replace('\\', '/');
        fileName = fileName.section('/', -1).trimmed();
        fileName.replace(QRegularExpression(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]")), "_");
        if (fileName.size() > 180) fileName = fileName.left(180);
        while (fileName.endsWith('.') || fileName.endsWith(' ')) fileName.chop(1);
        if (fileName.isEmpty()) return {};
        if (QRegularExpression("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$",
                              QRegularExpression::CaseInsensitiveOption)
                .match(fileName.section('.', 0, 0).trimmed()).hasMatch()) fileName.prepend('_');
        QDir dir(receiveDirectory);
        if (!dir.mkpath(".")) return QString();
        return dir.absoluteFilePath(fileName);
    }

    void reject(QTcpSocket *socket, const QString &fileId, const QString &reason)
    {
        send(socket, QJsonObject{{"type", "file_reject"}, {"id", fileId}, {"reason", reason}});
    }

    void receiveBegin(QTcpSocket *socket, const QJsonObject &object)
    {
        const auto connection = connections.value(socket);
        const QString fileId = object.value("id").toString();
        bool sizeOk = false;
        const qint64 size = object.value("size").toString().toLongLong(&sizeOk);
        if (!validId(fileId)) return;
        if (connection->incomingFiles.contains(fileId)) {
            failReceive(socket, fileId, QStringLiteral("重复的传输编号")); return;
        }
        int active = 0;
        for (const auto &item : connections) active += item->incomingFiles.size();
        if (!acceptFiles || !sizeOk || size < 0 || size > MaxFile || active >= 8) {
            reject(socket, fileId, !acceptFiles ? QStringLiteral("对方已关闭文件接收") : QStringLiteral("文件大小或并发数量超出限制"));
            return;
        }
        const QString path = safePath(object.value("name").toString());
        if (path.isEmpty()) { reject(socket, fileId, QStringLiteral("文件名或保存目录无效")); return; }
        QSharedPointer<IncomingFile> file(new IncomingFile);
        file->id = fileId; file->path = path; file->size = size; file->lastActive = now();
        file->label = QStringLiteral("接收 ") + QFileInfo(path).fileName();
        file->appendHash = appendHash;
        file->file.reset(new QTemporaryFile(QFileInfo(path).dir().filePath(".clipboard-XXXXXX")));
        file->hash.reset(new QCryptographicHash(QCryptographicHash::Sha256));
        if (!file->file->open()) {
            reject(socket, fileId, QStringLiteral("无法创建接收文件：") + file->file->errorString()); return;
        }
        connection->incomingFiles.insert(fileId, file);
        emit q->transferProgress(fileId, file->label, 0, size, QStringLiteral("接收中"));
        send(socket, QJsonObject{{"type", "file_accept"}, {"id", fileId}});
    }

    void failReceive(QTcpSocket *socket, const QString &fileId, const QString &reason)
    {
        const auto connection = connections.value(socket);
        if (!connection) return;
        const auto file = connection->incomingFiles.take(fileId);
        if (file) {
            emit q->transferProgress(fileId, file->label, file->received, file->size, QStringLiteral("失败：") + reason);
        }
        reject(socket, fileId, reason);
    }

    void receiveChunk(QTcpSocket *socket, const QJsonObject &object)
    {
        const auto connection = connections.value(socket);
        const QString fileId = object.value("id").toString();
        const auto file = connection->incomingFiles.value(fileId);
        if (!file) return; // A rejected transfer may already have queued chunks.
        const QString encoded = object.value("data").toString();
        if (encoded.size() > ((ChunkSize + 2) / 3) * 4 || encoded.isEmpty()) {
            failReceive(socket, fileId, QStringLiteral("无效的文件分块")); return;
        }
        const QByteArray data = QByteArray::fromBase64(encoded.toLatin1());
        bool offsetOk = false;
        const qint64 offset = object.value("offset").toString().toLongLong(&offsetOk);
        if (!offsetOk || offset != file->received || data.isEmpty() || data.size() > ChunkSize
            || data.toBase64() != encoded.toLatin1() || data.size() > file->size - file->received) {
            failReceive(socket, fileId, QStringLiteral("文件分块或偏移无效")); return;
        }
        if (file->file->write(data) != data.size()) {
            failReceive(socket, fileId, QStringLiteral("磁盘写入失败：") + file->file->errorString()); return;
        }
        file->hash->addData(data); file->received += data.size(); file->lastActive = now();
        emit q->transferProgress(fileId, file->label, file->received, file->size, QStringLiteral("接收中"));
    }

    void receiveEnd(QTcpSocket *socket, const QJsonObject &object)
    {
        const auto connection = connections.value(socket);
        const QString fileId = object.value("id").toString();
        const auto file = connection->incomingFiles.value(fileId);
        if (!file) return;
        const QByteArray digest = file->hash->result().toHex();
        if (file->received != file->size || object.value("sha256").toString().toLatin1() != digest) {
            failReceive(socket, fileId, QStringLiteral("文件不完整或校验失败")); return;
        }
        const QFileInfo target(file->path);
        QString base = target.fileName();
        const int dot = base.lastIndexOf('.');
        const QString extension = dot > 0 ? base.mid(dot) : QString();
        base.chop(extension.size());
        if (file->appendHash) base += "_" + QString::fromLatin1(digest.left(8));
        const QDir dir = target.dir();
        QString path = dir.filePath(base + extension);
        for (int n = 1; QFileInfo::exists(path) || QFileInfo(path).isSymLink(); ++n)
            path = dir.filePath(base + " (" + QString::number(n) + ")" + extension);
        if (!file->file->flush() || !file->file->rename(path)) {
            failReceive(socket, fileId, QStringLiteral("无法保存文件：") + file->file->errorString()); return;
        }
        file->file->setAutoRemove(false);
        file->path = path;
        file->label = QStringLiteral("接收 ") + QFileInfo(path).fileName();
        connection->incomingFiles.remove(fileId);
        send(socket, QJsonObject{{"type", "file_done"}, {"id", fileId}});
        emit q->transferProgress(fileId, file->label, file->size, file->size, QStringLiteral("接收完成"));
        emit q->notification(QStringLiteral("文件已保存：") + file->path);
    }

    void failSend(QTcpSocket *socket, const QString &reason)
    {
        const auto connection = connections.value(socket);
        if (!connection || connection->outgoingFiles.isEmpty()) return;
        const auto file = connection->outgoingFiles.dequeue();
        send(socket, QJsonObject{{"type", "file_cancel"}, {"id", file->id}});
        emit q->transferProgress(file->id, file->label, file->sent, file->size, QStringLiteral("失败：") + reason);
        QTimer::singleShot(0, q, [this, socket] { if (connections.contains(socket)) pump(socket); });
    }

    void pump(QTcpSocket *socket)
    {
        const auto connection = connections.value(socket);
        if (!connection || connection->peerId.isEmpty() || !enabled(connection->peerId)
            || connection->outgoingFiles.isEmpty() || socket->bytesToWrite() >= WriteWatermark) return;
        const auto file = connection->outgoingFiles.head();
        if (file->phase == OutgoingFile::Queued) {
            file->file.reset(new QFile(file->path));
            if (!file->file->open(QIODevice::ReadOnly)) { failSend(socket, QStringLiteral("无法打开文件")); return; }
            file->size = file->file->size();
            if (file->size < 0 || file->size > MaxFile) { failSend(socket, QStringLiteral("单个文件不能超过 10 GiB")); return; }
            file->hash.reset(new QCryptographicHash(QCryptographicHash::Sha256));
            file->phase = OutgoingFile::AwaitAccept; file->lastActive = now();
            send(socket, QJsonObject{{"type", "file_begin"}, {"id", file->id},
                {"name", QFileInfo(file->path).fileName()}, {"size", QString::number(file->size)}});
            emit q->transferProgress(file->id, file->label, 0, file->size, QStringLiteral("等待接收"));
            return;
        }
        if (file->phase != OutgoingFile::Sending) return;
        while (socket->bytesToWrite() < WriteWatermark && file->sent < file->size) {
            const QByteArray data = file->file->read(qMin(ChunkSize, file->size - file->sent));
            if (data.isEmpty()) { failSend(socket, QStringLiteral("读取失败或源文件已变更")); return; }
            if (!send(socket, QJsonObject{{"type", "file_chunk"}, {"id", file->id},
                {"offset", QString::number(file->sent)}, {"data", QString::fromLatin1(data.toBase64())}})) {
                failSend(socket, QStringLiteral("网络发送失败")); return;
            }
            file->hash->addData(data); file->sent += data.size(); file->lastActive = now();
        }
        emit q->transferProgress(file->id, file->label, file->sent, file->size, QStringLiteral("发送中"));
        if (file->sent == file->size) {
            file->file->close(); file->phase = OutgoingFile::AwaitDone; file->lastActive = now();
            send(socket, QJsonObject{{"type", "file_end"}, {"id", file->id},
                {"sha256", QString::fromLatin1(file->hash->result().toHex())}});
            emit q->transferProgress(file->id, file->label, file->sent, file->size, QStringLiteral("等待校验"));
        }
    }

    void tick()
    {
        ++ticks;
        if (ticks % 3 == 0) broadcast();
        bool changed = false;
        for (const QString &peerId : peers.keys()) {
            if (!peers[peerId].socket && now() - peers[peerId].lastSeen > 45000) {
                peers.remove(peerId); changed = true;
            } else connectPeer(peerId);
        }
        for (QTcpSocket *socket : connections.keys()) {
            const auto connection = connections.value(socket);
            if (!connection) continue;
            if ((connection->peerId.isEmpty() && now() - connection->opened > 10000)
                || now() - connection->lastSeen > 45000
                || (socket->state() == QAbstractSocket::ConnectedState && !isLocalSubnet(socket->peerAddress()))) {
                cleanup(socket); continue;
            }
            if (ticks % 10 == 0 && !connection->peerId.isEmpty()) send(socket, QJsonObject{{"type", "ping"}});
            if (!connection->outgoingFiles.isEmpty()) {
                const auto file = connection->outgoingFiles.head();
                if (file->phase != OutgoingFile::Queued && now() - file->lastActive > 60000)
                    failSend(socket, QStringLiteral("传输超时"));
                else pump(socket);
            }
            for (const QString &fileId : connection->incomingFiles.keys())
                if (now() - connection->incomingFiles[fileId]->lastActive > 60000)
                    failReceive(socket, fileId, QStringLiteral("接收超时"));
        }
        if (changed) publishPeers();
    }
};

LanSync::LanSync(QObject *parent) : QObject(parent), d(new LanSyncPrivate(this)) {}
LanSync::~LanSync() = default;

void LanSync::start()
{
    if (d->started) return;
    if (!d->server.listen(QHostAddress::AnyIPv4, PreferredTcpPort)
        && !d->server.listen(QHostAddress::AnyIPv4, 0)) {
        emit error(QStringLiteral("无法启动局域网服务：") + d->server.errorString()); return;
    }
    if (!d->udp.bind(QHostAddress::AnyIPv4, DiscoveryPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        d->server.close();
        emit error(QStringLiteral("无法启动设备发现：") + d->udp.errorString()); return;
    }
    d->started = true; d->timer.start(1000); d->broadcast(); d->publishPeers();
    if (d->addresses().isEmpty()) emit notification(QStringLiteral("暂未检测到局域网接口，联网后将自动发现设备。"));
}

QString LanSync::deviceId() const { return d->id; }
QString LanSync::deviceName() const { return d->name; }
void LanSync::setDeviceName(const QString &name)
{
    const QString trimmed = name.trimmed().left(80);
    if (trimmed.isEmpty() || trimmed == d->name) return;
    d->name = trimmed; QSettings().setValue("network/deviceName", trimmed); d->broadcast();
}
void LanSync::setSyncEnabled(bool enabled)
{
    d->syncEnabled = enabled; QSettings().setValue("network/syncEnabled", enabled);
}
void LanSync::setPeerEnabled(const QString &id, bool enabled)
{
    if (enabled) d->disabled.remove(id); else d->disabled.insert(id);
    QSettings().setValue("network/disabledPeers", QStringList(d->disabled.values()));
    if (!enabled) {
        for (QTcpSocket *socket : d->connections.keys()) {
            const auto connection = d->connections.value(socket);
            if (connection->peerId == id || connection->expectedId == id) d->cleanup(socket);
        }
    } else d->connectPeer(id);
    d->publishPeers();
}
void LanSync::sendClipboard(const QJsonObject &payload)
{
    if (!d->syncEnabled) return;
    const QString messageId = uuid();
    const QJsonObject frame{{"type", "clipboard"}, {"messageId", messageId}, {"payload", payload}};
    if (QJsonDocument(frame).toJson(QJsonDocument::Compact).size() > int(MaxFrame)) {
        emit error(QStringLiteral("剪贴板内容过大，单次同步上限为 16 MiB。")); return;
    }
    d->remember(messageId);
    for (const Peer &peer : d->peers) {
        if (peer.socket && d->enabled(peer.id) && !d->send(peer.socket, frame))
            emit error(QStringLiteral("设备 ") + peer.name + QStringLiteral(" 发送队列繁忙，本次剪贴板未同步。"));
    }
}
void LanSync::sendFiles(const QStringList &paths, const QStringList &peerIds)
{
    QSet<QString> uniquePeers;
    int queued = 0;
    for (const QString &peerId : peerIds) {
        if (uniquePeers.contains(peerId)) continue;
        uniquePeers.insert(peerId);
        const Peer peer = d->peers.value(peerId);
        const auto connection = d->connections.value(peer.socket);
        if (!connection || !d->enabled(peerId)) continue;
        for (const QString &path : paths) {
            if (connection->outgoingFiles.size() >= 128) {
                emit error(QStringLiteral("每台设备最多排队 128 个文件，请等待当前传输完成。")); break;
            }
            const QFileInfo info(path);
            if (!info.isFile() || !info.isReadable() || info.size() > MaxFile) {
                emit error(QStringLiteral("无法发送文件（须可读取且不超过 10 GiB）：") + path); continue;
            }
            QSharedPointer<OutgoingFile> file(new OutgoingFile);
            file->id = uuid(); file->path = info.absoluteFilePath(); file->size = info.size();
            file->label = QStringLiteral("发送 ") + info.fileName() + QStringLiteral(" → ") + peer.name;
            connection->outgoingFiles.enqueue(file); ++queued;
            emit transferProgress(file->id, file->label, 0, file->size, QStringLiteral("排队中"));
        }
        d->pump(peer.socket);
    }
    if (!queued) emit error(QStringLiteral("没有可发送的文件或已连接的目标设备。"));
}
bool LanSync::appendFileHash() const { return d->appendHash; }
void LanSync::setAppendFileHash(bool enabled)
{
    d->appendHash = enabled;
    QSettings().setValue("files/appendHash", enabled);
}
void LanSync::setReceiveDirectory(const QString &directory)
{
    if (directory.trimmed().isEmpty()) return;
    d->receiveDirectory = QDir(directory).absolutePath();
    QSettings().setValue("files/receiveDirectory", d->receiveDirectory);
}
void LanSync::setAcceptFiles(bool enabled)
{
    d->acceptFiles = enabled; QSettings().setValue("files/accept", enabled);
    if (!enabled) {
        for (QTcpSocket *socket : d->connections.keys()) {
            const auto connection = d->connections.value(socket);
            for (const QString &fileId : connection->incomingFiles.keys())
                d->failReceive(socket, fileId, QStringLiteral("接收方已关闭文件接收"));
        }
    }
}
