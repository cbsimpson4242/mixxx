#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "pidj/pidjprotocol.h"

namespace mixxx::pidj {
namespace {

TEST(PiDjProtocolTest, AcceptsAllowlistedPlayCommand) {
    QString error;
    const auto request = decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":41,"cmd":"play","deck":"deck-a"})",
            &error);

    ASSERT_TRUE(request.has_value()) << error.toStdString();
    EXPECT_EQ(41, request->id);
    EXPECT_EQ(QStringLiteral("play"), request->command);
    EXPECT_EQ(QStringLiteral("deck-a"), request->deck);
}

TEST(PiDjProtocolTest, RejectsRawControlAndExtraFields) {
    QString error;
    EXPECT_FALSE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":1,"cmd":"raw_control","deck":"deck-a","key":"play"})",
            &error));
    EXPECT_EQ(QStringLiteral("unsupported command"), error);

    EXPECT_FALSE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":2,"cmd":"play","deck":"deck-a","key":"play"})",
            &error));
    EXPECT_EQ(QStringLiteral("invalid command fields"), error);
}

TEST(PiDjProtocolTest, RejectsUnsupportedDeckVersionAndInvalidId) {
    QString error;
    EXPECT_FALSE(decodeRequest(
            R"({"v":"wrong","id":1,"cmd":"state","deck":"deck-a"})", &error));
    EXPECT_EQ(QStringLiteral("unsupported protocol version"), error);

    EXPECT_FALSE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":1,"cmd":"state","deck":"deck-b"})",
            &error));
    EXPECT_EQ(QStringLiteral("unsupported deck"), error);

    EXPECT_FALSE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":1.5,"cmd":"state","deck":"deck-a"})",
            &error));
    EXPECT_EQ(QStringLiteral("invalid request id"), error);
}

TEST(PiDjProtocolTest, ValidatesNumericCommandBounds) {
    QString error;
    EXPECT_FALSE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":1,"cmd":"set_rate","deck":"deck-a","rate":3})",
            &error));
    EXPECT_EQ(QStringLiteral("invalid rate"), error);

    EXPECT_FALSE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":2,"cmd":"set_loop","deck":"deck-a","start":5,"end":4})",
            &error));
    EXPECT_EQ(QStringLiteral("invalid loop bounds"), error);

    EXPECT_TRUE(decodeRequest(
            R"({"v":"pi-dj.mixxx.v1","id":3,"cmd":"set_loop","deck":"deck-a","start":4,"end":5})",
            &error));
}

TEST(PiDjProtocolTest, EncodesBoundedVersionedResponses) {
    const QByteArray encoded = encodeSuccess(7,
            QJsonObject{{QStringLiteral("transport"), QStringLiteral("paused")}});
    ASSERT_TRUE(encoded.endsWith('\n'));
    const auto document = QJsonDocument::fromJson(encoded.trimmed());
    ASSERT_TRUE(document.isObject());
    const auto object = document.object();
    EXPECT_EQ(QStringLiteral("pi-dj.mixxx.v1"), object.value(QStringLiteral("v")).toString());
    EXPECT_EQ(7, object.value(QStringLiteral("id")).toInt());
    EXPECT_TRUE(object.value(QStringLiteral("ok")).toBool());
    EXPECT_TRUE(object.value(QStringLiteral("state")).isObject());
}

TEST(PiDjProtocolTest, AllowsOnlyRegularFilesInsideResolvedBufferRoot) {
    QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const QString root = temp.filePath(QStringLiteral("buffer"));
    ASSERT_TRUE(QDir().mkpath(root));
    const QString inside = QDir(root).filePath(QStringLiteral("track.mp3"));
    const QString outside = temp.filePath(QStringLiteral("outside.mp3"));
    for (const QString& path : {inside, outside}) {
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("audio");
    }

    QString error;
    EXPECT_EQ(QFileInfo(inside).canonicalFilePath(), validateTrackPath(inside, root, &error));
    EXPECT_TRUE(error.isEmpty());
    EXPECT_TRUE(validateTrackPath(outside, root, &error).isEmpty());
    EXPECT_EQ(QStringLiteral("track path is outside the RAM buffer"), error);

    const QString symlink = QDir(root).filePath(QStringLiteral("escape.mp3"));
    ASSERT_TRUE(QFile::link(outside, symlink));
    EXPECT_TRUE(validateTrackPath(symlink, root, &error).isEmpty());
}

} // namespace
} // namespace mixxx::pidj
