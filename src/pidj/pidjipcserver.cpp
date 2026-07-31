#include "pidj/pidjipcserver.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <algorithm>
#include <cmath>

#ifdef Q_OS_LINUX
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "control/controlproxy.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playermanager.h"
#include "pidj/pidjprotocol.h"

namespace mixxx::pidj {
namespace {

const QString kDeckGroup = QStringLiteral("[Channel1]");

} // namespace

PiDjIpcServer::PiDjIpcServer(PlayerManager* pPlayerManager,
        QString socketPath,
        QString bufferRoot,
        QObject* pParent)
        : QObject(pParent),
          m_pPlayerManager(pPlayerManager),
          m_socketPath(std::move(socketPath)),
          m_bufferRoot(QDir(std::move(bufferRoot)).canonicalPath()),
          m_pServer(std::make_unique<QLocalServer>()),
          m_ownsSocket(false),
          m_loading(false),
          m_ownedTrack(false),
          m_pPlay(std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("play"))),
          m_pStop(std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("stop"))),
          m_pPlayPosition(
                  std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("playposition"))),
          m_pDuration(std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("duration"))),
          m_pRateRatio(
                  std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("rate_ratio"))),
          m_pTrackSamples(
                  std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("track_samples"))),
          m_pLoopStart(std::make_unique<ControlProxy>(
                  kDeckGroup, QStringLiteral("loop_start_position"))),
          m_pLoopEnd(std::make_unique<ControlProxy>(
                  kDeckGroup, QStringLiteral("loop_end_position"))),
          m_pLoopEnabled(
                  std::make_unique<ControlProxy>(kDeckGroup, QStringLiteral("loop_enabled"))) {
    if (m_pPlayerManager) {
        if (auto* pDeck = m_pPlayerManager->getDeckBase(0)) {
            connect(pDeck, &BaseTrackPlayer::loadingTrack, this, [this](TrackPointer, TrackPointer) {
                m_loading = true;
            });
            connect(pDeck, &BaseTrackPlayer::newTrackLoaded, this, [this](TrackPointer) {
                m_pPlay->set(0);
                m_pPlayPosition->set(0);
                m_pRateRatio->set(1);
                m_pLoopEnabled->set(0);
                m_loading = false;
            });
            connect(pDeck, &BaseTrackPlayer::playerEmpty, this, [this]() {
                m_loading = false;
                m_ownedTrack = false;
            });
        }
    }
    connect(m_pServer.get(), &QLocalServer::newConnection, this, [this]() {
        acceptConnections();
    });
}

PiDjIpcServer::~PiDjIpcServer() {
    stop();
}

bool PiDjIpcServer::start(QString* error) {
    if (!m_pPlayerManager || m_socketPath.isEmpty() || m_bufferRoot.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Pi DJ IPC requires a player manager, socket path, and existing buffer root");
        }
        return false;
    }
    const QFileInfo socketInfo(m_socketPath);
    if (!socketInfo.dir().exists()) {
        if (error) {
            *error = QStringLiteral("Pi DJ IPC socket directory does not exist");
        }
        return false;
    }

    if (QFileInfo::exists(m_socketPath)) {
        QLocalSocket probe;
        probe.connectToServer(m_socketPath);
        if (probe.waitForConnected(50)) {
            if (error) {
                *error = QStringLiteral("Pi DJ IPC socket is already owned by another process");
            }
            return false;
        }
        if (probe.error() != QLocalSocket::ServerNotFoundError &&
                probe.error() != QLocalSocket::ConnectionRefusedError) {
            if (error) {
                *error = QStringLiteral("Could not verify that the existing Pi DJ IPC socket is stale");
            }
            return false;
        }
        if (!QLocalServer::removeServer(m_socketPath)) {
            if (error) {
                *error = QStringLiteral("Could not remove stale Pi DJ IPC socket");
            }
            return false;
        }
    }

    if (!m_pServer->listen(m_socketPath)) {
        if (error) {
            *error = m_pServer->errorString();
        }
        return false;
    }
    m_ownsSocket = true;
    if (!QFile::setPermissions(m_socketPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        stop();
        if (error) {
            *error = QStringLiteral("Could not restrict Pi DJ IPC socket permissions");
        }
        return false;
    }
    if (error) {
        error->clear();
    }
    return true;
}

void PiDjIpcServer::stop() {
    const auto clients = m_clientBuffers.keys();
    for (auto* pSocket : clients) {
        closeClient(pSocket);
    }
    if (m_pServer && m_pServer->isListening()) {
        m_pServer->close();
    }
    if (m_ownsSocket && !m_socketPath.isEmpty()) {
        QLocalServer::removeServer(m_socketPath);
    }
    m_ownsSocket = false;
}

void PiDjIpcServer::acceptConnections() {
    while (auto* pSocket = m_pServer->nextPendingConnection()) {
        if (!peerAllowed(pSocket)) {
            pSocket->write(encodeFailure(0, QStringLiteral("peer identity rejected")));
            pSocket->flush();
            pSocket->disconnectFromServer();
            pSocket->deleteLater();
            continue;
        }
        m_clientBuffers.insert(pSocket, QByteArray{});
        connect(pSocket, &QLocalSocket::readyRead, this, [this, pSocket]() {
            receive(pSocket);
        });
        connect(pSocket, &QLocalSocket::disconnected, this, [this, pSocket]() {
            closeClient(pSocket);
        });
    }
}

void PiDjIpcServer::receive(QLocalSocket* pSocket) {
    auto buffer = m_clientBuffers.find(pSocket);
    if (buffer == m_clientBuffers.end()) {
        return;
    }
    buffer->append(pSocket->readAll());
    if (buffer->size() > kMaximumFrameBytes) {
        pSocket->write(encodeFailure(0, QStringLiteral("request exceeds maximum frame size")));
        pSocket->flush();
        pSocket->disconnectFromServer();
        return;
    }
    const qsizetype newline = buffer->indexOf('\n');
    if (newline < 0) {
        return;
    }
    if (newline != buffer->size() - 1) {
        pSocket->write(encodeFailure(0, QStringLiteral("trailing request data")));
    } else {
        pSocket->write(process(buffer->left(newline)));
    }
    pSocket->flush();
    pSocket->disconnectFromServer();
}

void PiDjIpcServer::closeClient(QLocalSocket* pSocket) {
    if (!pSocket) {
        return;
    }
    m_clientBuffers.remove(pSocket);
    pSocket->disconnect(this);
    pSocket->abort();
    pSocket->deleteLater();
}

bool PiDjIpcServer::peerAllowed(QLocalSocket* pSocket) const {
#ifdef Q_OS_LINUX
    struct ucred credentials{};
    socklen_t length = sizeof(credentials);
    const int descriptor = static_cast<int>(pSocket->socketDescriptor());
    return descriptor >= 0 &&
            getsockopt(descriptor, SOL_SOCKET, SO_PEERCRED, &credentials, &length) == 0 &&
            credentials.uid == geteuid();
#else
    Q_UNUSED(pSocket);
    return false;
#endif
}

QByteArray PiDjIpcServer::process(const QByteArray& frame) {
    QString validationError;
    const auto request = decodeRequest(frame, &validationError);
    if (!request) {
        return encodeFailure(0, validationError);
    }
    const auto fail = [&request](const QString& message) {
        return encodeFailure(request->id, message);
    };
    const QString& command = request->command;
    const QJsonObject& object = request->object;

    if (command == QStringLiteral("load")) {
        if (m_loading) {
            return fail(QStringLiteral("track load already in progress"));
        }
        const QString path = validateTrackPath(object.value(QStringLiteral("path")).toString(),
                m_bufferRoot,
                &validationError);
        if (path.isEmpty()) {
            return fail(validationError);
        }
        m_loading = true;
        m_ownedTrack = true;
        m_pPlay->set(0);
        m_pLoopEnabled->set(0);
        m_pPlayerManager->slotLoadToDeck(path, 1);
    } else if (command != QStringLiteral("hello") && command != QStringLiteral("state") &&
            command != QStringLiteral("stop") && !m_ownedTrack) {
        return fail(QStringLiteral("no loaded track"));
    } else if (command == QStringLiteral("play")) {
        m_pPlay->set(1);
    } else if (command == QStringLiteral("pause")) {
        m_pPlay->set(0);
    } else if (command == QStringLiteral("cue")) {
        m_pPlay->set(0);
        m_pPlayPosition->set(0);
    } else if (command == QStringLiteral("seek") || command == QStringLiteral("trigger")) {
        if (!setPositionSeconds(object.value(QStringLiteral("seconds")).toDouble(), &validationError)) {
            return fail(validationError);
        }
        if (command == QStringLiteral("trigger")) {
            m_pPlay->set(1);
        }
    } else if (command == QStringLiteral("set_rate")) {
        m_pRateRatio->set(object.value(QStringLiteral("rate")).toDouble());
    } else if (command == QStringLiteral("set_loop")) {
        const double duration = m_pDuration->get();
        const double samples = m_pTrackSamples->get();
        if (duration <= 0 || samples <= 0) {
            return fail(QStringLiteral("no loaded track"));
        }
        const double start = object.value(QStringLiteral("start")).toDouble();
        const double end = object.value(QStringLiteral("end")).toDouble();
        if (end > duration) {
            return fail(QStringLiteral("loop exceeds track duration"));
        }
        m_pLoopEnabled->set(0);
        m_pLoopStart->set(start / duration * samples);
        m_pLoopEnd->set(end / duration * samples);
        m_pLoopEnabled->set(1);
    } else if (command == QStringLiteral("clear_loop")) {
        m_pLoopEnabled->set(0);
    } else if (command == QStringLiteral("stop")) {
        m_pStop->set(1);
        m_pPlayPosition->set(0);
        m_pLoopEnabled->set(0);
        m_loading = false;
        m_ownedTrack = false;
    }

    return encodeSuccess(request->id, state());
}

QJsonObject PiDjIpcServer::state() const {
    if (!m_ownedTrack) {
        return QJsonObject{{QStringLiteral("transport"), QStringLiteral("empty")},
                {QStringLiteral("position"), 0},
                {QStringLiteral("duration"), 0},
                {QStringLiteral("rate"), 1},
                {QStringLiteral("loop"), QJsonValue(QJsonValue::Null)},
                {QStringLiteral("error"), QString{}}};
    }

    const double duration = std::max(0.0, m_pDuration->get());
    const double samples = std::max(0.0, m_pTrackSamples->get());
    const double normalizedPosition = std::clamp(m_pPlayPosition->get(), 0.0, 1.0);
    QString transport;
    if (m_loading) {
        transport = QStringLiteral("loading");
    } else if (samples <= 0 || duration <= 0) {
        transport = QStringLiteral("empty");
    } else if (m_pPlay->toBool()) {
        transport = QStringLiteral("playing");
    } else if (normalizedPosition <= 0) {
        transport = QStringLiteral("ready");
    } else {
        transport = QStringLiteral("paused");
    }

    QJsonValue loopValue = QJsonValue::Null;
    if (m_pLoopEnabled->toBool() && duration > 0 && samples > 0) {
        const double start = m_pLoopStart->get();
        const double end = m_pLoopEnd->get();
        if (start >= 0 && end > start) {
            loopValue = QJsonArray{start / samples * duration, end / samples * duration};
        }
    }

    return QJsonObject{{QStringLiteral("transport"), transport},
            {QStringLiteral("position"), normalizedPosition * duration},
            {QStringLiteral("duration"), duration},
            {QStringLiteral("rate"), m_pRateRatio->get()},
            {QStringLiteral("loop"), loopValue},
            {QStringLiteral("error"), QString{}}};
}

bool PiDjIpcServer::setPositionSeconds(double seconds, QString* error) {
    const double duration = m_pDuration->get();
    if (duration <= 0) {
        if (error) {
            *error = QStringLiteral("no loaded track");
        }
        return false;
    }
    m_pPlayPosition->set(std::clamp(seconds / duration, 0.0, 1.0));
    if (error) {
        error->clear();
    }
    return true;
}

} // namespace mixxx::pidj
