#include "pidj/pidjprotocol.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSet>
#include <cmath>

namespace mixxx::pidj {
namespace {

const QHash<QString, QSet<QString>> kCommandFields{
        {QStringLiteral("hello"), {}},
        {QStringLiteral("state"), {}},
        {QStringLiteral("load"), {QStringLiteral("path"), QStringLiteral("duration")}},
        {QStringLiteral("play"), {}},
        {QStringLiteral("pause"), {}},
        {QStringLiteral("cue"), {}},
        {QStringLiteral("seek"), {QStringLiteral("seconds")}},
        {QStringLiteral("trigger"), {QStringLiteral("seconds")}},
        {QStringLiteral("set_rate"), {QStringLiteral("rate")}},
        {QStringLiteral("set_loop"), {QStringLiteral("start"), QStringLiteral("end")}},
        {QStringLiteral("clear_loop"), {}},
        {QStringLiteral("stop"), {}},
};

bool finiteNumber(const QJsonObject& object, const QString& key, double* value) {
    const auto field = object.value(key);
    if (!field.isDouble()) {
        return false;
    }
    *value = field.toDouble();
    return std::isfinite(*value);
}

std::optional<Request> fail(QString* error, const QString& message) {
    if (error) {
        *error = message;
    }
    return std::nullopt;
}

QByteArray encode(const QJsonObject& response) {
    return QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

std::optional<Request> decodeRequest(const QByteArray& frame, QString* error) {
    if (frame.isEmpty() || frame.size() > kMaximumFrameBytes) {
        return fail(error, QStringLiteral("invalid frame size"));
    }

    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(frame, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return fail(error, QStringLiteral("request must be a JSON object"));
    }
    const auto object = document.object();
    if (object.value(QStringLiteral("v")).toString() != QLatin1String(kProtocolVersion)) {
        return fail(error, QStringLiteral("unsupported protocol version"));
    }

    const auto idValue = object.value(QStringLiteral("id"));
    const double idDouble = idValue.toDouble(-1);
    if (!idValue.isDouble() || !std::isfinite(idDouble) || idDouble < 1 ||
            std::floor(idDouble) != idDouble || idDouble > 9007199254740991.0) {
        return fail(error, QStringLiteral("invalid request id"));
    }

    const QString command = object.value(QStringLiteral("cmd")).toString();
    const auto commandFields = kCommandFields.constFind(command);
    if (command.isEmpty() || commandFields == kCommandFields.cend()) {
        return fail(error, QStringLiteral("unsupported command"));
    }
    const QString deck = object.value(QStringLiteral("deck")).toString();
    if (deck != QStringLiteral("deck-a")) {
        return fail(error, QStringLiteral("unsupported deck"));
    }

    QSet<QString> actualFields;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (it.key() != QStringLiteral("v") && it.key() != QStringLiteral("id") &&
                it.key() != QStringLiteral("cmd") && it.key() != QStringLiteral("deck")) {
            actualFields.insert(it.key());
        }
    }
    if (actualFields != *commandFields) {
        return fail(error, QStringLiteral("invalid command fields"));
    }

    double first = 0;
    double second = 0;
    if (command == QStringLiteral("load")) {
        if (!object.value(QStringLiteral("path")).isString() ||
                object.value(QStringLiteral("path")).toString().isEmpty() ||
                !finiteNumber(object, QStringLiteral("duration"), &first) || first < 0) {
            return fail(error, QStringLiteral("invalid load payload"));
        }
    } else if (command == QStringLiteral("seek") || command == QStringLiteral("trigger")) {
        if (!finiteNumber(object, QStringLiteral("seconds"), &first) || first < 0) {
            return fail(error, QStringLiteral("invalid position"));
        }
    } else if (command == QStringLiteral("set_rate")) {
        if (!finiteNumber(object, QStringLiteral("rate"), &first) || first < 0.5 || first > 2.0) {
            return fail(error, QStringLiteral("invalid rate"));
        }
    } else if (command == QStringLiteral("set_loop")) {
        if (!finiteNumber(object, QStringLiteral("start"), &first) ||
                !finiteNumber(object, QStringLiteral("end"), &second) || first < 0 || second <= first) {
            return fail(error, QStringLiteral("invalid loop bounds"));
        }
    }

    if (error) {
        error->clear();
    }
    return Request{static_cast<qint64>(idDouble), command, deck, object};
}

QString validateTrackPath(
        const QString& requestedPath, const QString& bufferRoot, QString* error) {
    const QString canonicalRoot = QDir(bufferRoot).canonicalPath();
    const QFileInfo fileInfo(requestedPath);
    const QString canonicalPath = fileInfo.canonicalFilePath();
    const QString rootPrefix = canonicalRoot + QDir::separator();
    if (canonicalRoot.isEmpty() || fileInfo.isSymLink() || !fileInfo.isFile() ||
            canonicalPath.isEmpty() ||
            (canonicalPath != canonicalRoot && !canonicalPath.startsWith(rootPrefix))) {
        if (error) {
            *error = QStringLiteral("track path is outside the RAM buffer");
        }
        return {};
    }
    if (error) {
        error->clear();
    }
    return canonicalPath;
}

QByteArray encodeSuccess(qint64 id, const QJsonObject& state) {
    return encode(QJsonObject{{QStringLiteral("v"), QLatin1String(kProtocolVersion)},
            {QStringLiteral("id"), static_cast<double>(id)},
            {QStringLiteral("ok"), true},
            {QStringLiteral("state"), state}});
}

QByteArray encodeFailure(qint64 id, const QString& error) {
    return encode(QJsonObject{{QStringLiteral("v"), QLatin1String(kProtocolVersion)},
            {QStringLiteral("id"), static_cast<double>(id)},
            {QStringLiteral("ok"), false},
            {QStringLiteral("error"), error}});
}

} // namespace mixxx::pidj
