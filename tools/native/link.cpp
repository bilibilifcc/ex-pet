#include "bulk_wire.h"
#include "link.h"
#include "cards.h"
#include <zlib.h>
#include <QNetworkProxy>
namespace {
quint32 crc(const QByteArray &b) { return crc32(0, (const Bytef *)b.constData(), b.size()); }
QByteArray le(quint32 n) { return QByteArray(reinterpret_cast<const char *>(&n), 4); }
} // namespace
QString normalizeUrl(QString s) {
    s = s.trimmed();
    if (s.isEmpty())
        return {};
    if (!s.contains("://"))
        s.prepend("ws://");
    auto u = QUrl(s, QUrl::StrictMode);
    if (!u.isValid() || (u.scheme() != "ws" && u.scheme() != "wss") || u.host().isEmpty() || u.port() == 0 ||
        !u.userInfo().isEmpty() || u.hasQuery() || u.hasFragment() ||
        !QStringList{"", "/", "/ws"}.contains(u.path()) ||
        u.host().contains(QRegularExpression("^com[0-9]+$", QRegularExpression::CaseInsensitiveOption)))
        throw QString("屏幕地址应为 ws://开发板IP/ws");
    u.setPath("/ws");
    return u.toString();
}
QByteArray frame(Json data) {
    auto b = json(data);
    if (b.size() > 262144)
        throw QString("消息超过 256 KiB");
    return "LYR1" + le(b.size()) + le(crc(b)) + b;
}
Json unframe(const QByteArray &bytes) {
    auto b = bytes.mid(12);
    if (bytes.left(12) != "LYR1" + le(b.size()) + le(crc(b)) || b.size() > 262144)
        throw QString("设备消息校验失败");
    auto obj = QJsonDocument::fromJson(b);
    if (!obj.isObject())
        throw QString("设备消息格式错误");
    return obj.object();
}
Link::Link(QString address, QString endpoint, Stop cancel) : stop(cancel) {
    if (address.isEmpty())
        throw QString("请输入屏幕的 IP 地址");
    QUrl url(address);
    url.setPath(endpoint);
    ws.setProxy(QNetworkProxy::NoProxy);
    ws.setMaxAllowedIncomingMessageSize(262156);
    QObject::connect(&ws, &QWebSocket::binaryMessageReceived, &ws, [this](QByteArray b) {
        if (inbox.size() < 8)
            inbox.enqueue(b);
        else
            ws.abort();
    });
    ws.open(url);
    wait(true);
}
void Link::wait(bool opening, int timeout) {
    QEventLoop loop;
    QTimer poll;
    QElapsedTimer elapsed;
    elapsed.start();
    auto ready = [&] { return opening ? ws.state() == QAbstractSocket::ConnectedState : !inbox.isEmpty(); };
    QObject::connect(&ws, &QWebSocket::connected, &loop, &QEventLoop::quit);
    QObject::connect(&ws, &QWebSocket::disconnected, &loop, &QEventLoop::quit);
    QObject::connect(&ws, &QWebSocket::binaryMessageReceived, &loop, &QEventLoop::quit);
    QObject::connect(&poll, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start(80);
    while (!ready()) {
        if (stop())
            throw QString("已取消");
        if (ws.state() == QAbstractSocket::UnconnectedState)
            throw QString("设备连接中断：") + ws.errorString();
        if (elapsed.elapsed() >= timeout)
            throw QString("设备响应超时");
        loop.exec();
    }
}
void Link::send(const QByteArray &data) {
    if (stop())
        throw QString("已取消");
    if (ws.sendBinaryMessage(data) != data.size())
        throw QString("发送失败");
}
Json Link::read() {
    wait(false);
    return unframe(inbox.dequeue());
}
// Up to four messages may be in flight. Consume every matching ACK before
// sending the next window or committing the file/cover.
void Link::sendBlocks(const QByteArray &data, int start, int total) {
    int sent = 0;
    while (sent < data.size()) {
        const int first = seq + 1, begin = sent;
        for (int j = 0; j < bulk_wire::window && sent < data.size(); ++j) {
            int bytes = qMin(bulk_wire::chunk, data.size() - sent);
            QByteArray packet(int(bulk_wire::header) + bytes, Qt::Uninitialized);
            memcpy(packet.data() + bulk_wire::header, data.constData() + sent, bytes);
            bulk_wire::seal(reinterpret_cast<uint8_t *>(packet.data()), packet.size(), ++seq, start + sent, total);
            send(packet);
            sent += bytes;
        }
        for (int i = first; i <= seq; ++i) {
            auto ack = read();
            if (ack["seq"] != i || ack["service"] != "LyricsP4")
                throw QString("二进制传输响应不匹配");
            if (!ack["ok"].toBool())
                throw ack["error"].toString("设备拒绝数据块");
            const int end = qMin(sent, begin + (i - first + 1) * bulk_wire::chunk);
            if (ws.requestUrl().path() != "/ws" && ack["offset"] != start + end)
                throw QString("文件偏移不匹配");
        }
    }
}
Json Link::request(QString type, Json obj, QByteArray *download) {
    obj["type"] = type;
    obj["v"] = 1;
    obj["seq"] = ++seq;
    send(frame(obj));
    wait(false, type == "pet_card_default" || type == "hello" ? 10000 : 3000);
    auto packet = inbox.dequeue();
    if (download && packet.startsWith("BLK1")) {
        bulk_wire::Block b{};
        if (!bulk_wire::parse(reinterpret_cast<const uint8_t *>(packet.constData()), packet.size(), b) ||
            b.seq != quint32(seq) || b.offset != obj["offset"].toDouble() || b.total > 512 * 1024 * 1024)
            throw QString("下载数据块校验失败");
        *download = packet.mid(int(bulk_wire::header));
        return {{"size", double(b.total)}};
    }
    auto reply = unframe(packet);
    if (reply["seq"] != seq || (ws.requestUrl().path() != "/pet" && reply["service"] != "LyricsP4"))
        throw QString("设备响应不匹配");
    if (!reply["ok"].toBool())
        throw reply["error"].toString("开发板拒绝消息");
    if (download) {
        auto decoded = QByteArray::fromBase64Encoding(reply["data"].toString().toLatin1(),
                                                       QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || !reply["data"].isString())
            throw QString("文件读取不完整");
        *download = decoded.decoded;
    }
    return reply;
}
namespace {
void syncCard(Link &port, const Json &hello, const QString &card) {
    if (card.isEmpty()) return;
    if (hello["card_protocol"] != "PET1_BLK1") {
        if (card == "builtin") return;
        throw QString("请升级屏幕固件以支持角色切换");
    }
    // Imported cards are immutable and each import receives a fresh UUID.
    const QString id = card == "builtin" ? card : cards::syncId(card);
    if (hello["card_id"] == id) return;
    if (card == "builtin") {
        if (port.request("pet_card_default")["card_id"] != id) throw QString("屏幕内置角色恢复失败");
        return;
    }
    const QString base = card + "/resources/assets/character_chibi/";
    QByteArray pixels;
    QString map;
    QMap<QString,int> unique;
    for (const auto &key : cards::emotions) {
        auto path = base + key + "/1.png";
        if (!QFileInfo(path).isFile()) path = base + "neutral/1.png";
        auto image = cards::fit(cards::readImage(path), {320,480});
        auto bytes = QByteArray::fromRawData(reinterpret_cast<const char *>(image.constBits()), 320*480*4);
        const auto digest = sha(bytes);
        if (!unique.contains(digest)) {
            unique.insert(digest, unique.size());
            pixels.append(bytes);
        }
        map += QString::number(unique.value(digest));
    }
    port.request("pet_card_begin", {{"id", id}, {"name", characterName(card)}, {"map", map},
                                   {"bytes", pixels.size()}, {"crc", double(crc(pixels))}});
    port.sendBlocks(pixels, 0, pixels.size());
    if (port.request("pet_card_commit")["card_id"] != id)
        throw QString("屏幕未确认角色");
}
}
void petOutput(QString address, QString action, Json data, QByteArray pcm, Stop stop, QString card) {
    Link port(address, "/pet", stop);
    auto ack = port.request("hello");
    if (ack["pet_capability"] != "pet_pcm24_stream_v2")
        throw QString("请更新屏幕固件");
    if (action != "pet_stop" && !card.isEmpty()) {
        syncCard(port, ack, card);
        if (action == "syncCard") return;
    }
    if (action != "audio") {
        port.request(action, data);
        if (action == "pet_text" && (card.isEmpty() || ack["card_protocol"] != "PET1_BLK1") && !ack["assets_ready"].toBool())
            throw QString("设备缺少 Q 版素材，请复制 SD 卡资源并重启。");
        return;
    }
    if (pcm.isEmpty() || pcm.size() > 1920000 || pcm.size() % 2)
        throw QString("设备语音时长超过限制或格式错误");
    quint32 id = QRandomGenerator::global()->generate() | 1;
    ack = port.request("pet_stream_begin",
                       {{"stream", double(id)}, {"bytes", pcm.size()}, {"crc", double(crc(pcm))}});
    if (ack["stream"] != double(id) || ack["chunk_bytes"] != 8192 || ack["window_chunks"] != 4)
        throw QString("语音协议不匹配");
    for (int pos = 0; pos < pcm.size();) {
        for (int i = 0; i < 4 && pos < pcm.size(); ++i) {
            auto chunk = pcm.mid(pos, 8192);
            port.send("PAV2" + le(id) + le(pos) + le(chunk.size()) + le(crc(chunk)) + chunk);
            pos += chunk.size();
        }
        ack = port.read();
        if (ack["type"] != "pet_audio_ack" || ack["stream"] != double(id) || !ack["ok"].toBool() ||
            ack["received"] != pos)
            throw QString("设备音频累计确认不匹配");
    }
    port.request("pet_stream_commit");
}
namespace {
void validName(QString name) {
    if (name.isEmpty() || name.toUtf8().size() > 200 || name.startsWith('.') || name.endsWith('.') ||
        name.endsWith(' ') || name.contains(QRegularExpression(R"([\x00-\x1f/\\:*?"<>|])")))
        throw QString("文件名不受支持：") + name;
}
QStringList collect(Array paths, bool music) {
    QStringList all;
    QSet<QString> names, seen;
    for (auto v : paths) {
        QFileInfo f(v.toString());
        QStringList pathsToAdd{f.absoluteFilePath()};
        bool audio = QStringList{"mp3", "wav"}.contains(f.suffix().toLower());
        if (music && audio) {
            QString base = f.absolutePath() + "/" + f.completeBaseName();
            for (QString ext : {".lrc", ".json", ".qrc"})
                if (QFile::exists(base + ext) && (ext != ".qrc" || !QFile::exists(base + ".json")))
                    pathsToAdd << base + ext;
        }
        for (auto path : pathsToAdd) {
            if (seen.contains(path.toCaseFolded()))
                continue;
            seen.insert(path.toCaseFolded());
            QFileInfo p(path);
            auto ext = p.suffix().toLower();
            auto name = p.fileName();
            if (music && (!QStringList{"mp3", "wav", "lrc", "json", "qrc"}.contains(ext) ||
                          ((ext == "lrc" || ext == "json") && ext != p.suffix())))
                throw QString("不支持的文件类型：") + name;
            if (!music || ext != "qrc")
                validName(name);
            int limit = !music || ext == "wav" || ext == "mp3" ? 512 * 1024 * 1024
                        : ext == "qrc"                         ? 2000000
                                                               : 512 * 1024;
            if (!p.isFile() || p.size() <= 0 || p.size() > limit)
                throw QString("文件不可用或超过大小限制：") + name;
            if (names.contains(name.toCaseFolded()))
                throw QString("文件重名：") + name;
            names.insert(name.toCaseFolded());
            all << path;
        }
    }
    if (all.isEmpty())
        throw QString("请选择要导入的文件");
    return all;
}
Json targets(QStringList paths) {
    Json out;
    QStringList audio;
    int count = 0;
    for (auto p : paths) {
        QFileInfo f(p);
        auto ext = f.suffix().toLower();
        if (ext == "wav" || ext == "mp3")
            audio << f.completeBaseName();
        if (ext == "qrc")
            ++count;
    }
    for (auto p : paths) {
        QFileInfo f(p);
        if (f.suffix().toLower() != "qrc")
            continue;
        auto stem = f.completeBaseName();
        auto match = cacheName.match(stem);
        if (!match.captured(5).isEmpty())
            throw QString("请选择原文 _qm.qrc，翻译将自动合并");
        auto name = match.hasMatch() ? match.captured(2) : stem;
        if (audio.size() == 1 && count == 1)
            name = audio.first();
        for (auto item : audio)
            if (!item.compare(stem, Qt::CaseInsensitive))
                name = item;
        out[p] = name;
    }
    return out;
}
} // namespace
Json manage(QString address, Json req, Stop stop, Notify notify) {
    auto folder = req["folder"].toString();
    QString cmd = req["cmd"].toString();
    bool music = folder == "musics";
    auto progress = [&](QString name, qint64 pos, qint64 total) {
        notify({{"event", "progress"},
                {"message", name + " · " + QString::number(pos * 100 / qMax<qint64>(1, total)) + "%"}});
    };
    if (cmd == "prepare" || cmd == "upload") {
        auto paths = collect(req["paths"].toArray(), music);
        auto names = music ? targets(paths) : Json();
        if (cmd == "prepare")
            return {{"event", "targets"}, {"paths", req["paths"]}, {"targets", names}};
        QTemporaryDir cache;
        QSet<QString> unique;
        qint64 total = 0, done = 0;
        for (auto &path : paths) {
            if (stop())
                throw QString("已取消");
            if (names.contains(path)) {
                QString name =
                    req["targets"].toObject().value(path).toString(names.value(path).toString()).trimmed();
                name.remove(QRegularExpression("\\.(wav|mp3)$", QRegularExpression::CaseInsensitiveOption));
                validName(name);
                validName(name + ".json");
                auto lines = songLyrics(path);
                auto b = json({{"lines", lines}});
                if (!cache.isValid() || lines.isEmpty() || b.size() > 524288)
                    throw QString("QRC 歌词无效或过大");
                path = cache.filePath(name + ".json");
                QFile out(path);
                if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly) || out.write(b) != b.size())
                    throw QString("歌词重名或转换失败");
            }
            auto key = QFileInfo(path).fileName().toCaseFolded();
            if (unique.contains(key))
                throw QString("转换后文件重名");
            unique.insert(key);
            total += QFileInfo(path).size();
        }
        // A cancellation must still let the device discard its temporary upload.
        bool aborting = false;
        Link link(address, "/music", [&] { return !aborting && stop(); });
        auto cap = link.request("hello").value("music_capability").toString();
        bool binary = false;
        if (cap == "sd_files_v2")
            binary = link.request("file_auth", {{"pin", req["pin"]}})["bulk"] == "BLK1";
        else if (cap != "sd_music_v1" || !music)
            throw QString("设备不支持文件管理");
        try {
            for (auto path : paths) {
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly))
                    throw f.errorString();
                QString name = QFileInfo(path).fileName();
                qint64 size = f.size();
                QCryptographicHash hash(QCryptographicHash::Sha256);
                while (!f.atEnd()) {
                    if (stop())
                        throw QString("已取消");
                    auto b = f.read(262144);
                    if (b.isEmpty())
                        throw f.errorString();
                    hash.addData(b);
                }
                if (!f.seek(0))
                    throw f.errorString();
                link.request("music_begin", {{"folder", folder},
                                             {"name", name},
                                             {"size", size},
                                             {"sha256", QString(hash.result().toHex())}});
                int pos = 0;
                while (!f.atEnd()) {
                    auto b = f.read(binary ? bulk_wire::chunk * bulk_wire::window : 24576);
                    if (b.isEmpty())
                        throw f.errorString();
                    if (binary) {
                        link.sendBlocks(b, pos, int(size));
                    } else {
                        auto ack = link.request("music_chunk", {{"offset", pos}, {"data", QString(b.toBase64())}});
                        if (ack["offset"] != pos + b.size())
                            throw QString("文件偏移不匹配");
                    }
                    pos += b.size();
                    progress(name, done + pos, total);
                }
                if (size != pos)
                    throw QString("文件已更改");
                link.request("music_commit");
                done += size;
            }
        } catch (...) {
            try {
                aborting = true;
                link.request("music_abort");
            } catch (...) {
            }
            throw;
        }
        return {{"event", "uploaded"}, {"message", QString("已导入 %1 个文件").arg(paths.size())}};
    }
    Link link(address, "/music", stop);
    const bool binary = link.request("file_auth", {{"pin", req["pin"]}})["bulk"] == "BLK1";
    auto action = req["action"].toString();
    Json base{{"folder", folder}, {"name", req["name"]}};
    if (action == "read") {
        QSaveFile out(req["dest"].toString());
        if (!out.open(QIODevice::WriteOnly))
            throw out.errorString();
        qint64 total = -1;
        do {
            base["offset"] = out.pos();
            if (binary)
                base["binary"] = true;
            QByteArray chunk;
            auto result = link.request("file_read", base, &chunk);
            auto size = result["size"].toVariant().toLongLong();
            if (total < 0)
                total = size;
            if (!result["size"].isDouble() || size < 0 || size != total || (chunk.isEmpty() && out.pos() != total) ||
                out.write(chunk) != chunk.size() || out.pos() > total)
                throw QString("文件读取不完整");
            progress("下载中", out.pos(), total);
        } while (out.pos() < total);
        if (stop() || !out.commit())
            throw QString("下载取消或保存失败");
    } else if (action == "rename" || action == "remove") {
        base["target"] = req["target"];
        link.request("file_" + action, base);
    }
    QStringList items;
    for (;;) {
        auto result = link.request("file_list", {{"folder", folder}, {"start", items.size()}});
        auto batch = result["files"].toArray();
        for (auto name : batch)
            items << name.toString();
        if (!result["more"].toBool())
            break;
        if (batch.isEmpty())
            throw QString("设备文件列表不完整");
    }
    items.sort();
    return {{"event", "files"}, {"items", Array::fromStringList(items)}, {"folder", folder}};
}
