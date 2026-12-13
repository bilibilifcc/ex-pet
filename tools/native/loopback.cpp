#include <QImage>
// Real loopback sockets and synthetic files. No device or personal data required.
#include "link.h"
#include "art.h"
#include "catalog.h"
#include <QWebSocketServer>
#include <QtNetwork>
#include <zlib.h>

namespace {
void check(bool ok, const char *what) {
    if (!ok)
        qFatal("loopback failure: %s", what);
}
quint32 crc(const QByteArray &b) { return crc32(0, (const Bytef *)b.constData(), b.size()); }
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    check(QSslSocket::supportsSsl(), "Qt TLS backend");
    QWebSocketServer server("P4", QWebSocketServer::NonSecureMode);
    server.setProxy(QNetworkProxy::NoProxy);
    check(server.listen(QHostAddress::LocalHost, 0), "listen");
    auto address = QString("ws://127.0.0.1:%1/ws").arg(server.serverPort());
    QByteArray uploaded, streamed;
    QString digest;
    int expected = 0, acks = 0, commits = 0;
    bool authorized = false, aborted = false;
    QObject::connect(&server, &QWebSocketServer::newConnection, &app, [&] {
        auto ws = server.nextPendingConnection();
        authorized = false;
        QObject::connect(ws, &QWebSocket::disconnected, ws, &QObject::deleteLater);
        QObject::connect(ws, &QWebSocket::binaryMessageReceived, ws, [&, ws](QByteArray b) {
            if (b.startsWith("PAV2")) {
                auto u = [&](int n) { return qFromLittleEndian<quint32>(b.constData() + n); };
                check(b.size() >= 20 && u(8) == streamed.size() && u(12) == b.size() - 20 &&
                          u(16) == crc(b.mid(20)),
                      "PCM header");
                streamed += b.mid(20);
                if (streamed.size() % 32768 == 0 || streamed.size() == expected) {
                    ++acks;
                    ws->sendBinaryMessage(frame({{"type", "pet_audio_ack"},
                                                 {"stream", double(u(4))},
                                                 {"ok", true},
                                                 {"received", streamed.size()}}));
                }
                return;
            }
            auto data = unframe(b);
            auto type = data["type"].toString();
            Json ack{{"seq", data["seq"]}, {"ok", true}};
            if (ws->requestUrl().path() == "/pet") {
                ack["pet_capability"] = "pet_pcm24_stream_v2";
                ack["assets_ready"] = true;
                if (type == "pet_stream_begin") {
                    expected = data["bytes"].toInt();
                    ack["stream"] = data["stream"];
                    ack["chunk_bytes"] = 8192;
                    ack["window_chunks"] = 4;
                }
                if (type == "pet_stream_commit")
                    ++commits;
            } else {
                ack["service"] = "LyricsP4";
                ack["music_capability"] = "sd_files_v2";
                if (type == "file_auth") {
                    authorized = data["pin"] == 123456;
                    ack["ok"] = authorized;
                    ack["error"] = "access_denied";
                } else if (type != "hello") {
                    check(authorized, "file operation before auth");
                    if (type == "music_abort")
                        aborted = true;
                    if (type == "music_begin") {
                        digest = data["sha256"].toString();
                        uploaded.clear();
                    }
                    if (type == "music_chunk") {
                        check(uploaded.size() == data["offset"].toInt(), "offset");
                        uploaded += QByteArray::fromBase64(data["data"].toString().toLatin1());
                        ack["offset"] = uploaded.size();
                    }
                    if (type == "music_commit") {
                        check(digest == sha(uploaded), "digest");
                        ++commits;
                    }
                    if (type == "file_read") {
                        ack["size"] = uploaded.size();
                        ack["data"] = QString(uploaded.mid(data["offset"].toInt(), 8192).toBase64());
                    }
                    if (type == "file_list") {
                        ack["files"] = Array{"example.wav"};
                        ack["more"] = false;
                    }
                }
            }
            ws->sendBinaryMessage(frame(ack));
        });
    });
    auto stop = []() { return false; };
    auto notify = [](Json) {};
    QTemporaryDir tmp;
    QByteArray bytes(70000, 'M');
    QString name = tmp.filePath("example.wav");
    QFile file(name);
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "fixture");
    file.close();
    try {
        Json req{{"cmd", "upload"}, {"paths", Array{name}}, {"folder", "musics"}, {"pin", 123456}};
        check(manage(address, req, stop, notify)["event"] == "uploaded" && uploaded == bytes, "upload");
        bool cancel = false;
        try {
            manage(
                address, req, [&] { return cancel; }, [&](Json) { cancel = true; });
        } catch (QString) {
        }
        check(aborted && commits == 1, "cancel upload");
        uploaded = bytes;
        req["cmd"] = "file";
        req["name"] = "example.wav";
        req["action"] = "read";
        req["dest"] = tmp.filePath("result.wav");
        auto result = manage(address, req, stop, notify);
        QFile output(req["dest"].toString());
        check(output.open(QIODevice::ReadOnly) && output.readAll() == bytes &&
                  result["items"].toArray().size() == 1,
              "download");
        req["pin"] = 0;
        bool denied = false;
        try {
            manage(address, req, stop, notify);
        } catch (QString e) {
            denied = e == "access_denied";
        }
        check(denied, "PIN");
        petOutput(address, "pet_text", {{"text", "两行\n台词"}, {"emotion", 0}}, {}, stop);
        petOutput(address, "audio", {}, bytes, stop);
        check(acks == 3 && commits == 2 && streamed == bytes, "PAV2 cumulative ACK");
        auto path = tmp.filePath("月社妃 - 星光 - 180 - 专辑_qm.qrc");
        QFile qrc(path);
        check(qrc.open(QIODevice::WriteOnly), "qrc file");
        qrc.write("[0,2000]星光");
        qrc.close();
        Catalog cache;
        cache.configure({{"dir", tmp.path()}});
        check(cache.search("星光", "月社妃", 180000, true).size() == 1, "lookup");
        QImage im(300, 300, QImage::Format_RGB32);
        im.fill(0x108765);
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        check(im.save(&buffer, "PNG"), "png");
        Artwork art;
        art.load(buffer.data());
        check(art.data.size() == 216 * 216 * 2 + 320 * 113 * 2 && art.id.size() == 64, "art");
    } catch (QString error) {
        qFatal("unexpected failure: %s", qPrintable(error));
    }
}
