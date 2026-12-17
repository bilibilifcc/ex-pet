#include "cards.h"
#include "service.h"
#include "conversation.h"
#include "media.h"
#include <windows.h>
#include <wincred.h>

namespace {
const QStringList emotions = {"neutral", "happy", "smug", "shy", "angry", "sad", "surprised"};
const QString service = "YuesheFeiDesktopPet.DeepSeek";
const QString compound = "default@" + service;
QString credential(QString name) {
    PCREDENTIALW ptr = nullptr;
    if (!CredReadW((LPCWSTR)name.utf16(), CRED_TYPE_GENERIC, 0, &ptr))
        return {};
    QString result;
    if (ptr->UserName && QString::fromWCharArray(ptr->UserName) == "default")
        result = QString::fromUtf16(reinterpret_cast<const ushort *>(ptr->CredentialBlob),
                                    ptr->CredentialBlobSize / 2);
    CredFree(ptr);
    return result.trimmed();
}
void setKey(QString value) {
    if (value.isEmpty()) {
        for (auto target : {service, compound})
            if (!credential(target).isEmpty() && !CredDeleteW((LPCWSTR)target.utf16(), CRED_TYPE_GENERIC, 0))
                throw QString("无法清除 Windows 凭据");
        return;
    }
    auto target = service;
    PCREDENTIALW existing = nullptr;
    if (CredReadW((LPCWSTR)service.utf16(), CRED_TYPE_GENERIC, 0, &existing)) {
        if (existing->UserName && QString::fromWCharArray(existing->UserName) != "default")
            target = compound;
        CredFree(existing);
    }
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = (LPWSTR)target.utf16();
    cred.UserName = const_cast<LPWSTR>(L"default");
    cred.CredentialBlob = (LPBYTE)value.utf16();
    cred.CredentialBlobSize = value.size() * 2;
    cred.Persist = CRED_PERSIST_ENTERPRISE;
    if (!CredWriteW(&cred, 0))
        throw QString("无法保存 Windows 凭据");
}
QByteArray bytes(QString path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
void migrate(QString dir) {
    QStringList names = {"/settings.json", "/conversation.sqlite3"};
    for (auto name : names)
        if (QFile::exists(dir + name))
            return;
    QDir packages(qEnvironmentVariable("LOCALAPPDATA") + "/Packages");
    QStringList candidates;
    for (auto folder : packages.entryList({"OpenAI.Codex_*"}, QDir::Dirs))
        candidates << packages.filePath(folder + "/LocalCache/Roaming/YuesheFeiDesktopPet");
    candidates << qEnvironmentVariable("APPDATA") + "/YuesheFeiDesktopPet";
    QString best;
    QDateTime time;
    for (auto path : candidates)
        for (auto name : names) {
            QFileInfo info(path + name);
            if (info.isFile() && info.lastModified() > time) {
                time = info.lastModified();
                best = path;
            }
        }
    if (!best.isEmpty())
        for (auto name : names)
            if (QFile::exists(best + name) && !QFile::copy(best + name, dir + name))
                throw QString("旧配置迁移失败");
}
void run(QSqlQuery &q) {
    if (!q.exec())
        throw q.lastError().text();
}
} // namespace
Service::Service(QString path, bool test, Notify callback, QString selected) : root(path), testing(test), notify(callback) {
    characterRoot = selected.isEmpty() ? root : selected;
    voiceRoot = cards::voiceDir(root, characterRoot);
    files.setMaxThreadCount(1);
    pet.setMaxThreadCount(1);
}
Service::~Service() {
    closing = true;
    cancelled = true;
    ++generation;
    media.reset();
    if (pending) {
        pending->disconnect(this);
        pending->abort();
    }
    if (process) {
        process->disconnect(this);
        process->kill();
        process->waitForFinished(1500);
    }
    files.waitForDone();
    pet.waitForDone();
    if (db.isValid()) {
        auto name = db.connectionName();
        db.close();
        db = {};
        QSqlDatabase::removeDatabase(name);
    }
}
void Service::report(QString type, Json data) {
    data["event"] = type;
    QMetaObject::invokeMethod(
        this,
        [this, data] {
            if (!closing)
                notify(data);
        },
        Qt::QueuedConnection);
}
void Service::log(QString msg) {
    if (cfg["debug_enabled"].toBool() || qEnvironmentVariableIntValue("YUESHEFEI_DEBUG"))
        report("log", {{"message", msg}});
}
QString Service::key() const {
#ifdef LYRICS_MOCK_CHAT
    if (testing && QUrl(cfg["api_base_url"].toString()).host() == "127.0.0.1")
        return "offline-test";
#endif
    if (testing)
        return {};
    auto result = qEnvironmentVariable("DEEPSEEK_API_KEY").trimmed();
    if (result.isEmpty())
        result = credential(service);
    if (result.isEmpty())
        result = credential(compound);
    return result;
}
void Service::init() {
    try {
        if (!temp.isValid())
            throw QString("无法创建临时目录");
        profile = testing ? temp.path() : QDir::homePath() + "/.yueshefei-desktop-pet";
        if (!QDir().mkpath(profile))
            throw QString("无法打开配置目录");
        if (!testing)
            migrate(profile);
        cfg = QJsonDocument::fromJson(bytes(":/defaults.json")).object();
        prompts = QJsonDocument::fromJson(bytes(":/prompts.json")).object();
        auto saved = QJsonDocument::fromJson(bytes(profile + "/settings.json")).object();
        for (auto it = saved.begin(); it != saved.end(); ++it)
            if (cfg.contains(it.key()))
                cfg[it.key()] = it.value();
        if (!saved.contains("window_level") && !cfg["always_on_top"].toBool())
            cfg["window_level"] = "normal";
        if (!saved.contains("character_height") && saved["pet_height"].toInt() > 0 &&
            saved["pet_height"] != 620)
            cfg["character_height"] = saved["pet_height"];
        if (cfg["character_height"].toInt() <= 0)
            cfg["character_height"] = 440;
        if (!QStringList{"normal", "top", "bottom"}.contains(cfg["window_level"].toString()))
            cfg["window_level"] = "top";
        if (!QStringList{"hide", "bottom", "none"}.contains(cfg["fullscreen_behavior"].toString()))
            cfg["fullscreen_behavior"] = "hide";
        db = QSqlDatabase::addDatabase("QSQLITE", "conversation");
        const QString dbName = root == characterRoot ? "conversation.sqlite3" :
            "conversation-" + QDir(characterRoot).dirName() + ".sqlite3";
        db.setDatabaseName(profile + "/" + dbName);
        if (!db.open())
            throw db.lastError().text();
        for (QString sql : {"CREATE TABLE IF NOT EXISTS messages(id INTEGER PRIMARY KEY AUTOINCREMENT, role "
                            "TEXT NOT NULL CHECK(role IN ('user','assistant')), content TEXT NOT NULL, "
                            "source TEXT NOT NULL DEFAULT 'chat', created_at TEXT NOT NULL)",
                            "CREATE INDEX IF NOT EXISTS idx_messages_created_at ON messages(created_at)"}) {
            auto q = db.exec(sql);
            if (q.lastError().isValid())
                throw q.lastError().text();
        }
        card = cards::description(root,characterRoot);
        if (card.isEmpty()) card = prompts["fallback"].toString();
        card += '\n';
        schedule();
        QProcess cpu;
        cpu.setCreateProcessArgumentsModifier(
            [](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
        voiceAvailable = !voiceRoot.isEmpty() && QFileInfo(root+"/bin/voice.exe").isFile() &&
                         QFileInfo(root+"/bin/frontend.exe").isFile();
        for (auto file : {"/model.bin", "/index.txt", "/vocab.txt", "/dict/sys.dic"})
            voiceAvailable &= QFileInfo(voiceRoot + file).isFile();
        QString voiceModel;
        if (voiceAvailable) {
            QFile index(voiceRoot + "/index.txt");
            voiceAvailable = index.open(QIODevice::ReadOnly);
            const bool lite = voiceAvailable && index.readLine(80).startsWith("EXPET_Q4V1 ");
            voiceModel = lite ? "JP-Lite" : "JP-Extra";
            if (lite && !QFileInfo(voiceRoot + "/voice.safetensors").isFile())
                voiceAvailable = false;
        }
        if (voiceAvailable)
            cpu.start(root + "/bin/voice.exe", QStringList{"--cpu"});
        QString isa = "未启用";
        if (voiceAvailable && cpu.waitForFinished(2500) && !cpu.exitCode())
            isa = QString(cpu.readAllStandardOutput()).trimmed() + "（自动）";
        media = std::make_unique<Media>(testing,
                                        [this](Json event) { report(event["event"].toString(), event); });
        report("init", {{"voiceAvailable", voiceAvailable}, {"voiceModel", voiceModel}, {"cpu", isa}, {"settings", cfg}, {"key", !key().isEmpty()}, {"history", recent(40)}});
    } catch (QString msg) {
        report("error", {{"message", msg}});
    }
}
void Service::append(QString role, QString text, bool active) {
    QSqlQuery q(db);
    q.prepare("INSERT INTO messages(role,content,source,created_at) VALUES(?,?,?,?)");
    q.addBindValue(role);
    q.addBindValue(text.trimmed());
    q.addBindValue(active ? "active" : "chat");
    q.addBindValue(QDateTime::currentDateTime()
                       .toOffsetFromUtc(QDateTime::currentDateTime().offsetFromUtc())
                       .toString(Qt::ISODate));
    run(q);
}
Array Service::recent(int limit) {
    QSqlQuery q(db);
    q.prepare("SELECT role,content FROM messages ORDER BY id DESC LIMIT ?");
    q.addBindValue(qMax(1, limit));
    run(q);
    Array result;
    while (q.next())
        result.prepend(Json{{"role", q.value(0).toString()}, {"content", q.value(1).toString()}});
    return result;
}
void Service::schedule() {
    int a = qBound(1, cfg["active_min_minutes"].toInt(), 525600),
        b = qBound(a, cfg["active_max_minutes"].toInt(), 525600);
    due = QDateTime::currentDateTime().addSecs(60 * QRandomGenerator::global()->bounded(a, b + 1));
}
void Service::chat(QString text, bool active, QString image) {
    if (pending)
        return;
    if (key().isEmpty())
        throw QString("请在对话设置中填写 API Key");
    schedule();
    auto now = QDateTime::currentDateTime();
    auto messages = conversation::compose(db, cfg, prompts, root == characterRoot ? cards::builtinName : characterName(characterRoot), card,
                                          text, active, image, now);
    if (!active)
        append("user", text);
    Json str{{"type", "string"}}, emotion = str;
    emotion["enum"] = Array::fromStringList(emotions);
    Json schema{{"type", "object"},
                {"properties", Json{{"zh", str}, {"ja", str}, {"emotion", emotion}}},
                {"required", Array{"zh", "ja", "emotion"}},
                {"additionalProperties", false}};
    Json choice{{"type", "function"}, {"function", Json{{"name", "deliver_bilingual_reply"}}}};
    auto function = choice["function"].toObject();
    function["description"] = "同时提交中文显示台词与语义、语气一致的日语语音台词。";
    function["parameters"] = schema;
    Json payload{{"model", cfg[image.isEmpty() ? "model" : "vision_model"]},
                 {"messages", messages},
                 {"stream", false},
                 {"thinking", Json{{"type", "disabled"}}},
                 {"reasoning_effort", "none"},
                 {"temperature", cfg["temperature"]},
                 {"max_tokens", qBound(512, cfg["max_tokens"].toInt(), 2048) * 2},
                 {"tools", Array{Json{{"type", "function"}, {"function", function}}}},
                 {"tool_choice", choice}};
    report("busy", {{"busy", true}});
    post(payload, active, 1);
}
void Service::post(Json payload, bool active, int attempt) {
    auto base = cfg["api_base_url"].toString();
    while (base.endsWith('/'))
        base.chop(1);
    QNetworkRequest request(QUrl(base + "/chat/completions"));
    request.setTransferTimeout(60000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Authorization", "Bearer " + key().toUtf8());
    auto reply = net.post(request, json(payload));
    pending = reply;
    log(QString("对话请求 · 第 %1 次").arg(attempt));
    connect(reply, &QNetworkReply::finished, this, [=] {
        reply->deleteLater();
        if (pending != reply)
            return;
        pending = nullptr;
        try {
            if (reply->error())
                throw reply->errorString();
            auto obj = QJsonDocument::fromJson(reply->readAll()).object();
            auto message = obj["choices"].toArray().at(0).toObject()["message"].toObject();
            auto args = message["tool_calls"]
                            .toArray()
                            .at(0)
                            .toObject()["function"]
                            .toObject()["arguments"]
                            .toString();
            // Some compatible providers return the same JSON directly as message content.
            if (args.isEmpty())
                args = message["content"].toString();
            auto result = QJsonDocument::fromJson(args.toUtf8()).object();
            auto zh = result["zh"].toString().trimmed(), ja = result["ja"].toString().trimmed(),
                 em = result["emotion"].toString().trimmed().toLower();
            if (zh.isEmpty() || ja.isEmpty() || !emotions.contains(em)) {
                if (attempt < 3) {
                    auto retry = payload;
                    auto history = payload["messages"].toArray();
                    auto instruction = history.first().toObject();
                    instruction["content"] = instruction["content"].toString() +
                        "\n请重新生成完整台词，检查 zh 和 ja 均非空，emotion 必须属于允许的七种值。";
                    history[0] = instruction;
                    retry["messages"] = history;
                    post(retry, active, attempt + 1);
                    return;
                }
                throw QString("没有收到完整的双语回复，请重试");
            }
            if (active && conversation::duplicate(db, zh)) {
                report("busy", {{"busy", false}});
                return;
            }
            append("assistant", zh, active);
            report("reply", {{"text", zh}, {"emotion", em}, {"active", active}});
            output("pet_text", {{"text", zh}, {"emotion", emotions.indexOf(em)}});
            if (cfg["tts_enabled"].toBool() && (!active || cfg["active_voice"].toBool()))
                speak(ja);
        } catch (QString msg) {
            report("error", {{"message", msg}});
        }
        report("busy", {{"busy", false}});
    });
}
void Service::output(QString action, Json data, QByteArray pcm) {
    if (address.isEmpty())
        return;
    auto url = address;
    int id = generation;
    if (pet.activeThreadCount() && action == "pet_stop")
        pet.clear();
    pet.start([=] {
        auto abort = [this, id] { return generation != id; };
        try {
            if (abort())
                return;
            petOutput(url, action, data, pcm, abort, characterRoot == root ? "builtin" : characterRoot);
            if (action == "syncCard" && !abort()) report("notice", {{"message", "屏幕角色已同步"}});
            if (action == "audio")
                report("notice", {{"message", "设备已接收语音"}});
        } catch (QString e) {
            if (!abort())
                report("error", {{"message", "设备输出失败：" + e}});
        }
    });
}
void Service::play() {
    if (audio.isEmpty())
        return;
    if (address.isEmpty()) {
        report("play", {{"path", audio}, {"volume", cfg["tts_volume"]}});
        return;
    }
    auto wav = bytes(audio);
    if (wav.size() < 44)
        return;
    auto hz = qFromLittleEndian<quint32>(wav.constData() + 24);
    auto pcm = wav.mid(44);
    if (hz == 44100) {
        QByteArray out;
        for (qint64 i = 0; i * 44100 / 24000 < pcm.size() / 2; ++i) {
            auto index = int(i * 44100 / 24000) * 2;
            out.append(pcm.constData() + index, 2);
        }
        pcm = out;
    }
    output("audio", {}, pcm);
}
void Service::speak(QString text) {
    if (!voiceAvailable)
        return;
    if (process) {
        process->disconnect(this);
        process->kill();
        process->deleteLater();
    }
    auto child = new QProcess(this);
    process = child;
    child->setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    child->setWorkingDirectory(voiceRoot);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("OMP_WAIT_POLICY", "PASSIVE");
    child->setProcessEnvironment(env);
    QElapsedTimer watch;
    watch.start();
    bool board = !address.isEmpty();
    auto speed = QString::number(qBound(.5, 1 + cfg["tts_rate"].toDouble() * .5, 2.));
    auto fail = [=](QString msg) {
        if (process != child)
            return;
        process = nullptr;
        child->kill();
        child->deleteLater();
        report("error", {{"message", msg}});
    };
    connect(child, &QProcess::errorOccurred, this,
            [=](QProcess::ProcessError) { fail(child->errorString()); });
    QTimer::singleShot(45000, child, [=] { fail("语音生成超时"); });
    connect(child, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [=](int code, QProcess::ExitStatus status) {
                if (process != child)
                    return;
                auto data = child->readAllStandardOutput(), err = child->readAllStandardError();
                if (code || status != QProcess::NormalExit || data.isEmpty()) {
                    fail("语音生成失败：" + QString::fromUtf8(err.right(220)));
                    return;
                }
                if (child->program().endsWith("frontend.exe")) {
                    QStringList args{"8", speed, "random"};
                    if (board)
                        args << "board";
                    child->start(root + "/bin/voice.exe", args);
                    child->write(data);
                    child->closeWriteChannel();
                    return;
                }
                if (data.size() % 2) {
                    fail("无效的音频数据");
                    return;
                }
                auto path = temp.filePath(QUuid::createUuid().toString() + ".wav");
                QFile f(path);
                if (!f.open(QIODevice::WriteOnly)) {
                    fail(f.errorString());
                    return;
                }
                quint32 rate = board ? 24000 : 44100;
                QDataStream stream(&f);
                stream.setByteOrder(QDataStream::LittleEndian);
                f.write("RIFF");
                stream << quint32(data.size() + 36);
                f.write("WAVEfmt ");
                stream << quint32(16) << quint16(1) << quint16(1) << rate << quint32(rate * 2) << quint16(2)
                       << quint16(16);
                f.write("data");
                stream << quint32(data.size());
                if (f.write(data) != data.size() || !f.flush()) {
                    fail(f.errorString());
                    return;
                }
                f.close();
                process = nullptr;
                child->deleteLater();
                if (!audio.isEmpty())
                    QFile::remove(audio);
                audio = path;
                log(QString("语音生成 · %1 ms").arg(watch.elapsed()));
                report("synthesized", {{"ms", watch.elapsed()}});
                play();
            });
    child->start(root + "/bin/frontend.exe", QStringList{});
    child->write(text.toUtf8());
    child->closeWriteChannel();
}
void Service::stop() {
    if (pending) {
        auto reply = pending.data();
        pending = nullptr;
        reply->abort();
        report("busy", {{"busy", false}});
    }
    if (process) {
        auto child = process.data();
        process = nullptr;
        child->kill();
        child->deleteLater();
    }
    ++generation;
    output("pet_stop");
    report("silence");
}
void Service::file(Json req) {
    if (transferring) {
        report("fileError", {{"message", "已有传输正在进行"}});
        return;
    }
    transferring = true;
    cancelled = false;
    auto url = address;
    files.start([=] {
        Json result;
        try {
            result = manage(
                url, req, [this] { return cancelled.load(); }, [this](Json msg) { report("progress", msg); });
        } catch (QString e) {
            result = {{"event", "fileError"}, {"message", e}};
        }
        QMetaObject::invokeMethod(
            this,
            [this, result] {
                transferring = false;
                notify(result);
            },
            Qt::QueuedConnection);
    });
}
void Service::dispatch(Json req) {
    try {
        QString cmd = req["cmd"].toString();
        if (cmd == "sync") {
            QString dest;
            try {
                dest = normalizeUrl(req["address"].toString());
            } catch (QString msg) {
                report("invalidAddress");
                report("error", {{"message", msg}});
            }
            if (dest != address) {
                ++generation;
                cancelled = true;
                address = dest;
            }
            if (media)
                media->sync(req["connected"].toBool() ? address : QString(), req);
            report("address", {{"address", address}});
        } else if (cmd == "set") {
            auto name = req["name"].toString();
            auto value = req.value("value");
            if (name == "api_key") {
                if (!testing)
                    setKey(value.toString().trimmed());
                report("key", {{"key", !key().isEmpty()}});
                return;
            }
            if (!cfg.contains(name))
                throw QString("设置项无效：") + name;
            auto next = cfg;
            next[name] = value;
            next["always_on_top"] = next["window_level"] == "top";
            auto data = QJsonDocument(next).toJson();
            QSaveFile f(profile + "/settings.json");
            if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
                throw f.errorString();
            cfg = next;
            if (name.startsWith("active_"))
                schedule();
        } else if (cmd == "syncCard") {
            output("syncCard");
        } else if (cmd == "tick") {
            auto now = QDateTime::currentDateTime();
            if (!cfg["active_enabled"].toBool() || pending || now < due || key().isEmpty())
                return;
            if (conversation::quietAfterMissed(db, now)) return;
            int h = now.time().hour(), a = cfg["quiet_start_hour"].toInt(), b = cfg["quiet_end_hour"].toInt();
            if (a <= b ? (h >= a && h < b) : (h >= a || h < b))
                return;
            QSqlQuery q(db);
            q.prepare("SELECT COUNT(*) FROM messages WHERE role='assistant' AND source='active' AND "
                      "created_at LIKE ?");
            q.addBindValue(now.date().toString(Qt::ISODate) + "%");
            run(q);
            if (!q.next() || q.value(0).toInt() >= cfg["active_daily_limit"].toInt())
                return;
            schedule();
            if (cfg["active_screen_enabled"].toBool())
                report("capture");
            else
                chat({}, true);
        } else if (cmd == "active" && cfg["active_enabled"].toBool())
            chat({}, true, cfg["active_screen_enabled"].toBool() ? req["image"].toString() : QString());
        else if (cmd == "chat")
            chat(req["text"].toString(), false);
        else if (cmd == "stop")
            stop();
        else if (cmd == "clear") {
            if (pending) stop();
            for (QString sql :
                 {"DELETE FROM messages", "DELETE FROM sqlite_sequence WHERE name='messages'", "VACUUM"}) {
                auto q = db.exec(sql);
                if (q.lastError().isValid())
                    throw q.lastError().text();
            }
            report("cleared");
        } else if (cmd == "replay")
            play();
        else if (cmd == "cancelUpload")
            cancelled = true;
        else if (cmd == "file" || cmd == "prepare" || cmd == "upload")
            file(req);
        else if (cmd == "testVoice" && testing)
            speak(req["text"].toString());
    } catch (QString e) {
        report("error", {{"message", e}});
    }
}
