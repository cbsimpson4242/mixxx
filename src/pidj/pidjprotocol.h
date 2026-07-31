#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <optional>

namespace mixxx::pidj {

inline constexpr auto kProtocolVersion = "pi-dj.mixxx.v1";
inline constexpr qsizetype kMaximumFrameBytes = 16 * 1024;

struct Request {
    qint64 id;
    QString command;
    QString deck;
    QJsonObject object;
};

std::optional<Request> decodeRequest(const QByteArray& frame, QString* error);
QString validateTrackPath(
        const QString& requestedPath, const QString& bufferRoot, QString* error);
QByteArray encodeSuccess(qint64 id, const QJsonObject& state);
QByteArray encodeFailure(qint64 id, const QString& error);

} // namespace mixxx::pidj
