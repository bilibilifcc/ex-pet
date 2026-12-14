#include "media.h"
#include "catalog.h"
#include "art.h"
#include <QtNetwork>
#include <QtConcurrent/QtConcurrentRun>
namespace {
int indexAt(Array lines, int pos) {
    int l = 0, r = lines.size();
    while (l < r) {
        int mid = (l + r) / 2;
        if (lines[mid].toObject()["time_ms"].toInt() <= pos)
            l = mid + 1;
        else
            r = mid;
    }
    return l - 1;
}
Json emptyTrack() {
    return {{"title", ""},      {"artist", ""},     {"album", ""}, {"status", "stopped"},
            {"position_ms", 0}, {"duration_ms", 0}, {"rate", 1},   {"media_id", ""}};
}
Array imported(QString s) {
    QTemporaryFile f;
    if (!f.open() || f.write(s.toUtf8()) < 0 || !f.flush())
        throw QString("无法读取歌词");
    auto path = f.fileName();
    f.close();
    auto lines = decodeLyrics(path);
    if (lines.isEmpty())
        throw QString("LRC 中没有有效时间标签");
    return lines;
}
QString mime(QByteArray b) {
    return b.startsWith("\x89PNG") ? "image/png" : b.startsWith("\xff\xd8") ? "image/jpeg" : "";
}

// The simulator and existing local clients use the same loopback API as the old service.
struct Local {
    Catalog cache;
    QTcpServer server;
    Json track = emptyTrack(), search{{"status", "idle"}, {"results", Array{}}};
    QString selected, mode = "original", error, commandError, coverId, source, path;
    Array lines, sessions;
    QHash<QString, Song> results;
    QByteArray cover;
    QElapsedTimer sampled, demoClock, lookup;
    bool demo = false, manual = false;
    int offset = 0;
    void reset() {
        track = emptyTrack();
        lines = {};
        manual = false;
        lookup.invalidate();
        source.clear();
        path.clear();
        cover.clear();
        coverId.clear();
        offset = 0;
    }
    void setOptions(Json opts) {
        cache.configure(opts);
        results.clear();
        search = {{"status", "idle"}, {"results", Array{}}};
        if (!demo)
            reset();
    }
    // WinRT waits must run on an MTA thread, away from Qt network COM and the API loop.
    QThreadPool readers;
    QFuture<Sample> reading;
    QString requested;
    void sample() {
        if (demo)
            return;
        if (reading.isRunning())
            return;
        auto previous = requested;
        requested = selected;
        auto done = reading;
        reading = QtConcurrent::run(&readers, windowsSample, selected,
                                    coverId.isEmpty() ? QString() : track["media_id"].toString());
        if (done.resultCount() == 0 || previous != selected)
            return;
        auto s = done.result();
        sessions = s.sessions;
        error = s.error;
        if (s.track.isEmpty())
            s.track = emptyTrack();
        if (track["media_id"] != s.track["media_id"])
            reset();
        track = s.track;
        sampled = s.timestamp;
        if (!s.cover.isEmpty() && !mime(s.cover).isEmpty()) {
            cover = s.cover;
            coverId = sha(cover);
        }
        auto title = track["title"].toString(), artist = track["artist"].toString();
        if (title.isEmpty() || artist.isEmpty() || manual || !lines.isEmpty() ||
            (lookup.isValid() && lookup.elapsed() < 3000))
            return;
        lookup.start();
        for (auto song : cache.search(title, artist, track["duration_ms"].toInt(), true)) {
            try {
                auto decoded = songLyrics(song.path);
                if (!decoded.isEmpty()) {
                    lines = decoded;
                    source = "QQ 音乐本地缓存";
                    path = song.path;
                    break;
                }
            } catch (QString msg) {
                cache.error = msg;
            }
        }
    }
    void command(QString url, Json body) {
        if (url == "/api/session") {
            auto id = body["id"].toString();
            bool ok = id.isEmpty();
            for (auto v : sessions)
                if (v.toObject()["id"] == id)
                    ok = true;
            if (!ok)
                throw QString("媒体会话已失效");
            selected = id;
            demo = false;
            reset();
        } else if (url == "/api/lyrics/import") {
            lines = imported(body["lrc"].toString());
            manual = true;
            source = "本地 LRC";
            path.clear();
        } else if (url == "/api/search") {
            auto title = body["title"].toString().trimmed();
            if (title.isEmpty())
                throw QString("请输入歌名");
            results.clear();
            Array found;
            for (auto s : cache.search(title, body["artist"].toString())) {
                try {
                    auto decoded = songLyrics(s.path);
                    results[s.id()] = s;
                    found.append(Json{{"id", s.id().toLongLong()},
                                      {"title", s.title},
                                      {"artist", s.artist},
                                      {"duration", s.duration},
                                      {"synced", !decoded.isEmpty()}});
                } catch (QString e) {
                    cache.error = e;
                }
            }
            search = {{"query", title}, {"results", found}, {"status", "ready"}, {"error", ""}};
        } else if (url == "/api/lyrics/select") {
            auto id = body["id"].toVariant().toString();
            if (!results.contains(id))
                throw QString("请先搜索并选择有效结果");
            auto song = results[id];
            lines = songLyrics(song.path);
            manual = true;
            source = "QQ 音乐本地缓存";
            path = song.path;
        } else if (url == "/api/display") {
            auto m = body["mode"].toString();
            if (!QStringList{"original", "chinese", "both"}.contains(m))
                throw QString("无效的显示模式");
            mode = m;
            offset = qBound(-600000, body["offset_ms"].toInt(offset), 600000);
        } else if (url == "/api/offset")
            offset = qBound(-60000, body["offset_ms"].toInt(), 60000);
        else if (url == "/api/demo") {
            reset();
            demo = body["enabled"].toBool(true);
            if (demo) {
                demoClock.start();
                track = {{"title", "把此刻写成一行光"},
                         {"artist", "EX桌宠 · 原创演示"},
                         {"album", "LVGL / 1280 × 452"},
                         {"session_id", "demo"},
                         {"media_id", sha("demo")},
                         {"status", "playing"},
                         {"duration_ms", 60000},
                         {"position_ms", 0},
                         {"rate", 1}};
                lines = imported(
                    "[00:00.00]让旋律在桌面上轻轻流淌\n[00:05.00]把此刻写成一行光\n[00:10.00]"
                    "时间走过，字句随之点亮\n[00:15.00]小小屏幕也装得下远方\n[00:20.00]"
                    "每一个停顿，都有回响\n[00:30.00]等待下一段旋律到访\n[00:45.00]让音乐与文字相遇");
                source = "原创演示 / 非真实播放";
            }
        } else
            throw QString("接口不存在");
    }
    Json current() {
        auto result = track;
        if (demo)
            result["position_ms"] = demoClock.elapsed() % 60000;
        else if (sampled.isValid() && track["status"] == "playing") {
            int pos = track["position_ms"].toInt() + int(sampled.elapsed() * track["rate"].toDouble());
            int duration = track["duration_ms"].toInt();
            result["position_ms"] = qMin(pos, duration ? duration : 86400000);
        }
        return result;
    }
    Json snapshot() {
        auto now = current();
        auto lyrics = projectLyrics(lines, mode);
        int index = indexAt(lines, now["position_ms"].toInt() + offset);
        lyrics["current_index"] = index;
        lyrics["current"] = lyrics["lines"].toArray().at(index).toObject()["text"].toString();
        lyrics["status"] =
            lines.isEmpty() ? (track["title"].toString().isEmpty() ? "idle" : "not_found") : "synced";
        lyrics["source"] = source;
        lyrics["cache_path"] = path;
        lyrics["title"] = track["title"];
        lyrics["artist"] = track["artist"];
        lyrics["message"] = lines.isEmpty() ? "等待歌词" : "逐行同步歌词";
        lyrics["translation_available"] = projectLyrics(lines, "both")["bilingual"];
        Json art{{"available", !coverId.isEmpty()},
                 {"id", coverId},
                 {"url", coverId.isEmpty() ? QString() : "/api/cover?id=" + coverId},
                 {"bytes", cover.size()},
                 {"content_type", mime(cover)}};
        return {{"schema_version", 1},
                {"mode", demo ? "demo" : "live"},
                {"track", now},
                {"lyrics", lyrics},
                {"offset_ms", offset},
                {"sessions", sessions},
                {"selected_session", selected},
                {"artwork", art},
                {"search", search},
                {"cache", cache.status()},
                {"media_error", error},
                {"command_error", commandError}};
    }
    void handle(QTcpSocket *socket) {
        auto raw = socket->peek(265000);
        int split = raw.indexOf("\r\n\r\n");
        if (split < 0) {
            if (raw.size() > 8192)
                socket->abort();
            return;
        }
        auto headers = raw.left(split).split('\n');
        auto first = headers.takeFirst().trimmed().split(' ');
        if (first.size() != 3 || split > 8192) {
            socket->abort();
            return;
        }
        QUrl url = QUrl::fromEncoded(first[1]);
        auto route = url.path();
        int code = 200;
        QByteArray response, type = "application/json; charset=utf-8";
        try {
            if (first[0] == "POST") {
                int len = 0;
                for (auto h : headers) {
                    auto name = h.split(':').first().trimmed().toLower();
                    if (name == "origin" || name == "transfer-encoding")
                        throw QString("不支持的请求来源或编码");
                    if (name == "content-length")
                        len = h.mid(h.indexOf(':') + 1).trimmed().toInt();
                }
                if (len < 1 || len > 256000)
                    throw QString("请求过大或为空");
                if (raw.size() < split + 4 + len)
                    return;
                auto doc = QJsonDocument::fromJson(raw.mid(split + 4, len));
                if (!doc.isObject())
                    throw QString("无效的请求");
                command(route, doc.object());
                response = json({{"ok", true}});
                code = 202;
                commandError.clear();
            } else if (first[0] != "GET")
                code = 405;
            else if (route == "/health")
                response = json(
                    {{"service", "LyricsScreen"}, {"ok", true}, {"features", Array{"artwork", "bilingual"}}});
            else if (route == "/api/cover") {
                if (coverId.isEmpty() || QUrlQuery(url).queryItemValue("id") != coverId)
                    code = 404;
                else {
                    type = mime(cover).toLatin1();
                    response = cover;
                }
            } else if (route == "/api/state")
                response = json(snapshot());
            else if (route == "/api/search")
                response = json(search);
            else if (route == "/api/cache")
                response = json(cache.status());
            else if (route == "/api/lyrics")
                response = json(snapshot()["lyrics"].toObject());
            else if (route == "/api/sessions")
                response = QJsonDocument(sessions).toJson(QJsonDocument::Compact);
            else
                code = 404;
        } catch (QString e) {
            commandError = e;
            response = json({{"error", e}});
            code = 400;
        }
        socket->readAll();
        socket->disconnect(&server);
        socket->write("HTTP/1.1 " + QByteArray::number(code) + (code < 400 ? " OK" : " Error") +
                      "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: " + type +
                      "\r\nContent-Length: " + QByteArray::number(response.size()) + "\r\n\r\n" + response);
        socket->disconnectFromHost();
    }
    bool listen(quint16 port) {
        server.disconnect(&server);
        server.setProxy(QNetworkProxy::NoProxy);
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (auto s = server.nextPendingConnection()) {
                s->setReadBufferSize(265000);
                QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                QObject::connect(s, &QTcpSocket::readyRead, &server, [this, s] { handle(s); });
                QTimer::singleShot(5000, s, &QTcpSocket::abort);
            }
        });
        return server.listen(QHostAddress::LocalHost, port);
    }
};
QByteArray fetch(QNetworkAccessManager &network, QString path) {
    QNetworkRequest req{QUrl(path)};
    req.setTransferTimeout(1200);
    auto reply = network.get(req);
    QEventLoop wait;
    QObject::connect(reply, &QNetworkReply::finished, &wait, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > 4194304)
            reply->abort();
    });
    if (!reply->isFinished())
        wait.exec();
    reply->deleteLater();
    if (reply->error())
        throw reply->errorString();
    return reply->readAll();
}
struct Board {
    std::unique_ptr<Link> link;
    QString timeline, artKey, identity;
    Artwork artwork;
    void update(QString address, Json state, QByteArray cover, QString coverKey, Stop stop, Notify report) {
        if (!link) {
            report({{"event", "connection"}, {"code", "connecting"}, {"message", "正在连接 " + address}});
            link = std::make_unique<Link>(address, "/ws", stop);
            timeline.clear();
            artKey.clear();
        }
        if (timeline.isEmpty() && !link->request("hello")["fonts_ready"].toBool())
            throw QString("屏幕字体未就绪，请拷贝字体并重启开发板");
        auto track = state["track"].toObject();
        QString id = sha(json({{"id", track["media_id"]},
                               {"title", track["title"]},
                               {"artist", track["artist"]},
                               {"lyrics", state["lyrics"]}}));
        bool changed = timeline != id;
        if (!changed)
            state.remove("lyrics");
        auto ack = link->request(changed ? "timeline" : "sync", {{"id", id}, {"state", state}});
        if (changed) {
            timeline = id;
            artKey.clear();
            report({{"event", "log"},
                    {"message", QString("屏幕已确认歌词时间轴：%1 行")
                                    .arg(state["lyrics"].toObject()["lines"].toArray().size())}});
        }
        const bool coverOnly = ack["cover_only"].toBool();
        const QString cacheKey = (coverOnly ? "cover:" : "full:") + coverKey;
        if (ack["artwork_capability"] == "artwork_rgb565_v1" && artKey != timeline + cacheKey) {
            if (identity != cacheKey) {
                artwork.load(cover, coverOnly);
                identity = cacheKey;
            }
            if (!ack.contains("artwork_id") || ack["artwork_id"] != artwork.id)
                artwork.publish(*link, timeline);
            artKey = timeline + cacheKey;
        }
    }
};
} // namespace
void Media::run() {
    Local local;
    bool own = testing || (api.isEmpty() && local.listen(port));
    if (startDemo && own)
        local.command("/api/demo", {{"enabled", true}});
    QString endpoint = api.isEmpty() ? QString("http://127.0.0.1:%1").arg(port) : api;
    while (endpoint.endsWith('/'))
        endpoint.chop(1);
    QNetworkAccessManager http;
    http.setProxy(QNetworkProxy::NoProxy);
    Board board;
    int lastRevision = -1;
    Json options;
    QElapsedTimer clock;
    clock.start();
    qint64 nextSample = 0, nextPreview = 0, retry = 0;
    QString lastStatus;
    auto report = [&](Json event) {
        if (event["event"] == "connection") {
            auto msg = event["message"].toString();
            if (lastStatus == msg)
                return;
            lastStatus = msg;
        }
        notify(event);
    };
    while (!isInterruptionRequested()) {
        auto start = clock.elapsed();
        mutex.lock();
        auto req = config;
        auto url = address;
        int rev = revision;
        mutex.unlock();
        auto stop = [this, rev] { return isInterruptionRequested() || rev != revision; };
        if (rev != lastRevision) {
            board.link.reset();
            lastRevision = rev;
            retry = 0;
        }
        try {
            Json settings{
                {"dir", req["dir"]}, {"recursive", req["recursive"]}, {"interval", req["interval"]}};
            if (settings != options) {
                options = settings;
                local.setOptions(settings);
                nextSample = 0;
            }
            if (!testing && own && start >= nextSample) {
                local.sample();
                nextSample = start + 400;
            }
            if (!own) {
                try {
                    auto obj = QJsonDocument::fromJson(fetch(http, endpoint + "/api/state")).object();
                    if (!obj.contains("lyrics"))
                        throw QString("本地媒体接口不可用");
                    auto source = obj["track"].toObject();
                    local.track = emptyTrack();
                    for (auto it = source.begin(); it != source.end(); ++it)
                        local.track[it.key()] = it.value();
                    if (local.track["media_id"].toString().isEmpty())
                        local.track["media_id"] =
                            sha(QJsonDocument(Array{source["session_id"], source["title"], source["artist"],
                                                    source["album"]})
                                    .toJson(QJsonDocument::Compact));
                    auto remoteLyrics = obj["lyrics"].toObject();
                    local.mode = remoteLyrics["display_mode"].toString("original");
                    local.lines = remoteLyrics["lines"].toArray();
                    local.offset = obj["offset_ms"].toInt();
                    auto key = obj["artwork"].toObject()["id"].toString();
                    if (key != local.coverId) {
                        local.cover =
                            key.isEmpty() ? QByteArray() : fetch(http, endpoint + "/api/cover?id=" + key);
                        local.coverId = key;
                    }
                } catch (QString) {
                    own = api.isEmpty() && local.listen(port);
                    throw;
                }
            }
            auto track = local.current();
            auto mode = req["mode"].toString(local.mode);
            int offset = qBound(-600000, local.offset + req["offset"].toInt(), 600000);
            auto lyrics = projectLyrics(local.lines, mode);
            auto rows = lyrics["lines"].toArray();
            int index = indexAt(rows, track["position_ms"].toInt() + offset);
            Array preview;
            for (int i = index - 2; i <= index + 2; ++i) {
                auto row = rows.at(i).toObject();
                auto text = row["text"].toString();
                if (row.contains("translation"))
                    text = row["translation"].toString() + "\n" + text;
                preview.append(text);
            }
            report({{"event", "media"},
                    {"track", track},
                    {"count", rows.size()},
                    {"lines", preview},
                    {"bilingual", lyrics["bilingual"]}});
            if (!testing && port == 8765 && start >= nextPreview) {
                nextPreview = start + 2000;
                QNetworkRequest r(QUrl("http://127.0.0.1:8766/api/display"));
                r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
                r.setTransferTimeout(250);
                auto reply = http.post(r, json({{"mode", mode}, {"offset_ms", offset}}));
                QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
            }
            if (url.isEmpty())
                report({{"event", "connection"}, {"code", "idle"}, {"message", "等待连接屏幕"}});
            else if (start >= retry) {
                Json state{
                    {"schema_version", 1}, {"track", track}, {"lyrics", lyrics}, {"offset_ms", offset}};
                board.update(url, state, local.cover, local.coverId, stop, report);
                report({{"event", "connection"},
                        {"code", "connected"},
                        {"message", "已连接 " + url + " · 正在同步"}});
            }
        } catch (QString e) {
            if (e != "ui_busy" || req["once"].toBool()) {
                board.link.reset();
                retry = start + 1000;
                if (!stop())
                    report({{"event", "connection"},
                            {"code", "retry"},
                            {"message", "连接中断，将自动重试 · " + e}});
            }
        }
        QEventLoop loop;
        QTimer::singleShot(qMax(10, 200 - int(clock.elapsed() - start)), &loop, &QEventLoop::quit);
        loop.exec();
    }
}
