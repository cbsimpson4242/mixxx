#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <memory>

class ControlProxy;
class PlayerManager;
class QLocalServer;
class QLocalSocket;

namespace mixxx::pidj {

class PiDjIpcServer final : public QObject {
  public:
    PiDjIpcServer(PlayerManager* pPlayerManager,
            QString socketPath,
            QString bufferRoot,
            QObject* pParent = nullptr);
    ~PiDjIpcServer() override;

    bool start(QString* error);
    void stop();

  private:
    void acceptConnections();
    void receive(QLocalSocket* pSocket);
    void closeClient(QLocalSocket* pSocket);
    bool peerAllowed(QLocalSocket* pSocket) const;
    QByteArray process(const QByteArray& frame);
    QJsonObject state() const;
    bool setPositionSeconds(double seconds, QString* error);

    PlayerManager* const m_pPlayerManager;
    const QString m_socketPath;
    const QString m_bufferRoot;
    std::unique_ptr<QLocalServer> m_pServer;
    QHash<QLocalSocket*, QByteArray> m_clientBuffers;
    bool m_ownsSocket;
    bool m_loading;
    bool m_ownedTrack;

    std::unique_ptr<ControlProxy> m_pPlay;
    std::unique_ptr<ControlProxy> m_pStop;
    std::unique_ptr<ControlProxy> m_pPlayPosition;
    std::unique_ptr<ControlProxy> m_pDuration;
    std::unique_ptr<ControlProxy> m_pRateRatio;
    std::unique_ptr<ControlProxy> m_pTrackSamples;
    std::unique_ptr<ControlProxy> m_pLoopStart;
    std::unique_ptr<ControlProxy> m_pLoopEnd;
    std::unique_ptr<ControlProxy> m_pLoopEnabled;
};

} // namespace mixxx::pidj
