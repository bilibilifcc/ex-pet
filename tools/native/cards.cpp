#include "cards.h"
namespace cards {
namespace {
void put(const QString &path, const QByteArray &data) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.flush())
        throw QString("无法写入角色文件：") + f.errorString();
}
void copyVoice(const QString &model, const QString &app, const QString &dest) {
    const QString source = QFileInfo(model).absolutePath();
    QFile index(source + "/index.txt");
    const qint64 size = QFileInfo(model).size();
    if (!size || index.size() > 4*1024*1024 || !index.open(QIODevice::ReadOnly))
        throw QString("需要 JP-Extra 的 model.bin 和配套 index.txt。");
    QMap<QByteArray,QByteArray> shapes;
    while (!index.atEnd()) {
        const auto parts = index.readLine().simplified().split(' ');
        if (parts.size()!=5 || shapes.contains(parts[0])) throw QString("模型索引格式错误或重复。");
        bool ok;
        auto offset = parts[1].toLongLong(&ok);
        if (!ok || offset<0 || offset>=size) throw QString("权重偏移越界。");
        qint64 bytes = parts[4]=="0" ? 4 : 2;
        for (int i=2; i<=4; ++i) {
            if (i==4 && parts[i]=="0") continue;
            auto n = parts[i].toLongLong(&ok);
            if (!ok || n<=0 || n>(size-offset)/bytes) throw QString("模型数据不完整或索引不匹配。");
            bytes *= n;
        }
        shapes[parts[0]]=parts[2]+" "+parts[3]+" "+parts[4];
    }
    if (!shapes["emb_g.weight"].endsWith(" 512 0") || !shapes["style"].endsWith(" 256 0") ||
        shapes["enc_p.style_proj.weight"]!="192 256 1" ||
        !shapes["embeddings.word_embeddings.weight"].endsWith(" 1024 0"))
        throw QString("此模型与当前 JP-Extra 推理引擎不兼容。");
    if (!QDir().mkpath(dest+"/dict")) throw QString("无法创建语音目录。");
    auto copy = [&](QString from, QString to) {
        if (!QFileInfo(from).isFile() || !QFileInfo(from).size() || !QFile::copy(from,dest+"/"+to))
            throw QString("复制失败，请检查文件和可用空间：")+from;
    };
    copy(model,"model.bin");
    copy(source+"/index.txt","index.txt");
    copy(source+"/vocab.txt","vocab.txt");
    auto dict = QFileInfo(source+"/dict/sys.dic").isFile() ? source : app+"/voice";
    for (QString name : {"char.bin","matrix.bin","sys.dic","unk.dic","COPYING","left-id.def","right-id.def","pos-id.def","rewrite.def"}) {
        if (name.endsWith(".def") && !QFileInfo(dict+"/dict/"+name).exists()) continue;
        copy(dict+"/dict/"+name,"dict/"+name);
    }
    if (QFileInfo(source+"/LICENSE").isFile()) copy(source+"/LICENSE","LICENSE");
}
QString editable(const QString &id) {
    if (id.isEmpty() || id == "builtin") throw QString("内置月社妃为只读角色。");
    auto dir = path({}, id);
    if (dir.isEmpty()) throw QString("角色不存在或资源不完整，请刷新角色库。");
    return dir;
}

QString store(const Draft &d, const QString &app, const QString &id) {
    const QString destination = library();
    const QString target = id.isEmpty() ? QString() : editable(id);
    const QString name = d.name.trimmed();
    if (name.isEmpty() || name.toUtf8().size()>60 || name.contains(QRegularExpression("[\\x00-\\x1f]")))
        throw QString("请填写角色名，最多 60 个 UTF-8 字节。");
    auto normalized = name.normalized(QString::NormalizationForm_KC);
    if (normalized.remove(QRegularExpression("[\\s\\p{Z}\\p{Cf}]")) == builtinName)
        throw QString("月社妃是内置角色的保留名称，请换一个名字。");
    if (d.description.trimmed().isEmpty() || d.description.toUtf8().size()>65536)
        throw QString("请填写角色设定，最多 64 KiB。");
    if (d.images.value("neutral").isEmpty()) throw QString("请选择主立绘。");
    if (!QDir().mkpath(destination)) throw QString("无法创建角色库。");
    QTemporaryDir staging(destination+"/.draft-XXXXXX");
    if (!staging.isValid()) throw QString("无法创建临时目录。");
    auto resources=staging.filePath("resources"), assets=resources+"/assets";
    for (const auto &key : emotions) {
        const auto file=d.images.value(key);
        if (file.isEmpty()) continue;
        auto dir=assets+"/character_chibi/"+key;
        auto image=readImage(file);
        if (!QDir().mkpath(dir) || !image.save(dir+"/1.png"))
            throw QString("无法保存立绘。");
        if (key=="neutral" && !fit(d.icon.isEmpty()?image:readImage(d.icon),{192,192}).save(assets+"/icon.png"))
            throw QString("无法保存图标。");
    }
    put(resources+"/name.txt",name.toUtf8());
    put(resources+"/CHARACTER_CARD.md",d.description.trimmed().toUtf8());
    put(resources+"/revision", QUuid::createUuid().toRfc4122());
    if (!d.icon.isEmpty()) put(resources+"/has-icon","1");
    // Keep an unchanged private voice directory in place, even for large models.
    const bool keepVoice = !id.isEmpty() && d.mode=="custom" &&
        d.model==target+"/voice/model.bin" && voiceDir(app,target)==target+"/voice";
    if (d.mode=="custom") {
        if (!keepVoice) copyVoice(d.model,app,staging.filePath("voice"));
    } else if (d.mode!="shared" && d.mode!="none") throw QString("无效的语音设置。");
    put(staging.filePath("voice-mode"),d.mode.toLatin1());
    if (id.isEmpty()) {
        const auto created=QUuid::createUuid().toString(QUuid::Id128);
        if (!QDir().rename(staging.path(),destination+"/"+created)) throw QString("添加角色失败。");
        staging.setAutoRemove(false);
        return created;
    }
    // Stage before touching the installed card. Keep its ID and conversation database.
    const QString old = keepVoice ? target+"/resources" : target;
    const QString replacement = keepVoice ? resources : staging.path();
    QTemporaryDir backup(destination+"/.backup-XXXXXX");
    if (!backup.isValid() || !QDir().rename(old,backup.filePath("previous")))
        throw QString("角色文件被占用，无法保存。");
    if (!QDir().rename(replacement,old)) {
        if (!QDir().rename(backup.filePath("previous"),old)) {
            backup.setAutoRemove(false);
            throw QString("恢复失败，原角色备份位于 ")+backup.filePath("previous");
        }
        throw QString("保存失败，原角色已恢复。");
    }
    if (!keepVoice) staging.setAutoRemove(false);
    return id;
}
}

QString install(const Draft &d, const QString &app) { return store(d,app,{}); }
void update(const QString &id, const Draft &d, const QString &app) {
    if (id.isEmpty()) throw QString("内置月社妃为只读角色。");
    store(d,app,id);
}
void remove(const QString &id) {
    const auto dir=editable(id);
    QTemporaryDir trash(library()+"/.removed-XXXXXX");
    if (!trash.isValid() || !QDir().rename(dir,trash.filePath("card")))
        throw QString("无法删除，请检查角色文件是否被占用。");
    if (!trash.remove()) throw QString("角色已移出角色库，但部分文件仍被占用："+trash.path());
}

QString syncId(const QString &dir) {
    QFile revision(dir+"/resources/revision");
    QByteArray key=QDir(dir).dirName().toUtf8();
    if (revision.open(QIODevice::ReadOnly)) key+=revision.read(16);
    return QCryptographicHash::hash(key,QCryptographicHash::Sha256).toHex();
}

QString description(const QString &app, const QString &dir) {
    QFile story(resources(app,dir)+"/CHARACTER_CARD.md");
    if (story.size()>65536 || !story.open(QIODevice::ReadOnly)) return {};
    const auto raw=QString::fromUtf8(story.readAll()).trimmed();
    if (app!=dir) return raw;
    // Keep author notes and unfinished fields out of both the preview and the chat prompt.
    QStringList lines;
    for (auto line : raw.split('\n'))
        if (!line.trimmed().startsWith('>') && !line.contains("待补充")) lines << line.remove('\r');
    return lines.join('\n');
}

Draft load(const QString &app, const QString &id) {
    const auto dir=id.isEmpty()?app:editable(id);
    const auto res=resources(app,dir);
    Draft d;
    d.name=id.isEmpty()?builtinName:characterName(dir);
    d.description=description(app,dir);
    if (d.description.isEmpty()) throw QString("无法读取角色设定。");
    if (id.isEmpty() || !QFileInfo::exists(res+"/revision") || QFileInfo::exists(res+"/has-icon"))
        d.icon=res+"/assets/icon.png";
    for (const auto &key : emotions) {
        auto file=res+"/assets/character_chibi/"+key+"/1.png";
        if (QFileInfo::exists(file)) d.images[key]=file;
    }
    auto voice=voiceDir(app,dir);
    if (!voice.isEmpty()) {
        d.mode=voice==app+"/voice"?"shared":"custom";
        if (d.mode=="custom") d.model=voice+"/model.bin";
    }
    return d;
}

Draft fromJson(const QString &file) {
    QFile f(file);
    if (f.size()>512*1024 || !f.open(QIODevice::ReadOnly)) throw QString("请选择不超过 512 KiB 的 JSON 文件。");
    QJsonParseError error;
    const auto obj=QJsonDocument::fromJson(f.readAll(),&error).object();
    if (error.error!=QJsonParseError::NoError)
        throw QString("JSON 格式错误，字节位置 %1。").arg(error.offset);
    if (obj["format"]!="ex-pet-card-v1" || !obj["images"].isObject())
        throw QString("请使用 ex-pet-card-v1 格式并指定 images.neutral。");
    for (const auto &key : obj.keys())
        if (!QStringList{"format","name","description","images","icon","voice"}.contains(key))
            throw QString("未知字段：")+key;
    Draft d;
    d.name=obj["name"].toString();
    d.description=obj["description"].toString();
    if (obj.contains("voice")) d.mode=obj["voice"].toString();
    if (d.mode!="none" && d.mode!="shared") throw QString("JSON 仅支持 none 或 shared，独立模型请在编辑时选择。");
    // AI output can only name local images next to the manifest.
    const QDir folder=QFileInfo(file).absoluteDir();
    auto image=[&](QJsonValue value) {
        const auto name=value.toString();
        static const QRegularExpression valid(R"(\A[^/\\:*?"<>|\x00-\x1f]+\.(png|jpe?g|bmp)\z)",
                                               QRegularExpression::CaseInsensitiveOption);
        if (!valid.match(name).hasMatch()) throw QString("请使用同目录的图片文件名，不要填写路径或网址。");
        QFileInfo info(folder.filePath(name));
        if (info.isSymLink() || !info.isFile() || info.canonicalPath()!=folder.canonicalPath())
            throw QString("找不到同目录图片：")+name;
        return info.absoluteFilePath();
    };
    const auto images=obj["images"].toObject();
    for (auto it=images.begin();it!=images.end();++it) {
        if (!emotions.contains(it.key())) throw QString("未知表情：")+it.key();
        d.images[it.key()]=image(it.value());
    }
    if (!d.images.contains("neutral")) throw QString("缺少主立绘 images.neutral。");
    if (obj.contains("icon")) d.icon=image(obj["icon"]);
    return d;
}
}
