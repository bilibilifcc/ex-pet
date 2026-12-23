#include "bulk_wire.h"
#include "wallpaper.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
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
    if (!ok) {
        fprintf(stderr, "loopback failure: %s\n", what);
        std::exit(1);
    }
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
    const bool binary = app.arguments().contains("--binary");
    QByteArray cover;
    QString coverId;
    int blocks = 0, downloads = 0, coverWire = 0;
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
            if (b.startsWith("BLK1")) {
                bulk_wire::Block part{};
                const bool isFile = ws->requestUrl().path() == "/music";
                check(binary && (!isFile || authorized) &&
                          bulk_wire::parse(reinterpret_cast<const uint8_t *>(b.constData()), b.size(), part),
                      "valid binary packet");
                if (!isFile) coverWire += b.size();
                auto &target = isFile ? uploaded : cover;
                check(part.offset == quint32(target.size()), "binary offset");
                target += b.mid(int(bulk_wire::header));
                ++blocks;
                ws->sendBinaryMessage(frame({{"service", "LyricsP4"}, {"ok", true},
                                             {"seq", int(part.seq)}, {"offset", target.size()}}));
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
            } else if (ws->requestUrl().path() == "/ws") {
                ack["service"] = "LyricsP4";
                if (type == "art_begin") {
                    if (binary) ack["bulk"] = "BLK1";
                    cover.clear();
                    coverWire = 0;
                    coverId = data["id"].toString();
                } else if (type == "art_chunk") {
                    check(!binary, "cover fallback only");
                    coverWire += b.size();
                    cover += QByteArray::fromBase64(data["data"].toString().toLatin1());
                } else if (type == "art_commit") {
                    ack["artwork_id"] = coverId;
                }
            } else {
                ack["service"] = "LyricsP4";
                ack["music_capability"] = "sd_files_v2";
                if (type == "file_auth") {
                    if (binary) ack["bulk"] = "BLK1";
                    authorized = data["pin"] == 123456;
                    ack["ok"] = authorized;
                    ack["error"] = "access_denied";
                } else if (type != "hello") {
                    check(authorized, "file operation before auth");
                    if (type == "music_abort")
                        aborted = true;
                    if (type == "music_begin") {
                        if (data["folder"] == "wallpapers")
                            check(data["name"] == "晨光.bmp" && data["size"].toInt() == wallpaper::bmp_size,
                                  "wallpaper target");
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
                        ++downloads;
                        if (binary) {
                            check(data["binary"].toBool(), "request binary download");
                            int offset = data["offset"].toInt();
                            auto reply = uploaded.mid(offset, bulk_wire::chunk);
                            reply.prepend(QByteArray(int(bulk_wire::header), char(0)));
                            bulk_wire::seal(reinterpret_cast<uint8_t *>(reply.data()), reply.size(),
                                            data["seq"].toInt(), offset, uploaded.size());
                            ws->sendBinaryMessage(reply);
                            return;
                        }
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
    QByteArray bytes(173002, 'M');
    for (int i = 0; i < bytes.size(); ++i) bytes[i] = char(i % 256);
    QString name = tmp.filePath("example.wav");
    QFile file(name);
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "fixture");
    file.close();
    try {
        Json req{{"cmd", "upload"}, {"paths", Array{name}}, {"folder", "musics"}, {"pin", 123456}};
        check(manage(address, req, stop, notify)["event"] == "uploaded" && uploaded == bytes, "upload");
        check(blocks == (binary ? 6 : 0), "upload windows");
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
        check(downloads == (binary ? 6 : 22), "download blocks");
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
        check(acks == 6 && commits == 2 && streamed == bytes, "PAV2 cumulative ACK");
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
        Link port(address, "/ws", stop);
        art.publish(port, "sample");
        check(cover == art.data && coverId == art.id, "cover transport");
        check(!binary || coverWire == cover.size() + 6 * int(bulk_wire::header), "binary overhead");
        if (binary) {
            const auto full = cover;
            art.load(buffer.data(), true);
            art.publish(port, "sample");
            check(cover.size() == 216 * 216 * 2 && full.startsWith(cover) && coverId == sha(cover),
                  "compact cover must preserve every visible pixel");
            check(coverWire == cover.size() + 3 * int(bulk_wire::header), "compact cover overhead");
        }
        const auto photo = tmp.filePath("晨光.png");
        QImage portrait(1280, 1500, QImage::Format_RGB32);
        portrait.fill(Qt::red);
        for (int y = 524; y < 976; ++y)
            std::fill_n(reinterpret_cast<QRgb *>(portrait.scanLine(y)), 1280, y < 750 ? qRgb(0,255,0) : qRgb(0,0,255));
        check(portrait.save(photo), "wallpaper fixture");
        Json wallpaperUpload{{"cmd", "upload"}, {"paths", Array{photo}}, {"folder", "wallpapers"}, {"pin", 123456}};
        check(manage(address, wallpaperUpload, stop, notify)["event"] == "uploaded", "wallpaper upload");
        auto converted = QImage::fromData(uploaded, "BMP");
        check(converted.size() == QSize(1280, 452) && converted.pixelColor(0, 0) == Qt::green &&
              converted.pixelColor(1279, 451) == Qt::blue && uploaded.mid(54, 3).toHex() == "ff0000",
              "center crop and bottom-up BGR24");
        // Decode the actual upload with the same reader as the board.
        auto loadFrame = [&](const QByteArray &bmp) {
            auto path = tmp.filePath("received.bmp");
            QFile out(path);
            check(out.open(QIODevice::WriteOnly) && out.write(bmp) == bmp.size(), "write wallpaper");
            out.close();
            FILE *file = nullptr;
            check(!_wfopen_s(&file, path.toStdWString().c_str(), L"rb"), "open wallpaper");
            auto pixels = std::make_unique<wallpaper::Frame>();
            bool ok = pixels->read_bmp(file);
            fclose(file);
            if (ok) {
                check((pixels->pixels[0][0] & 0x7E0) && (pixels->pixels[451][1279] & 31), "LCD orientation");
                pixels->blur();
            }
            return ok;
        };
        check(loadFrame(uploaded) && !loadFrame(uploaded.chopped(1)), "LCD reader and short upload");
        uploaded[28] = 32;
        check(!loadFrame(uploaded), "unsupported wallpaper encoding");
        fprintf(stdout, "Cover transfer: %d bytes, download: %d requests\n", coverWire, downloads);
    } catch (QString error) {
        fprintf(stderr, "unexpected failure: %s\n", qPrintable(error));
        return 1;
    }
}
