#include "cards.h"
#include "conversation.h"
#include "link.h"
#include "audio_volume.h"
#include <QNetworkProxy>
#include <cstdio>

static void check(bool condition, const char *message) {
    if (!condition) throw QString::fromLatin1(message);
}
static void testContext() {
    auto db = QSqlDatabase::addDatabase("QSQLITE", "history-test");
    db.setDatabaseName(":memory:");
    check(db.open(), "open sqlite");
    db.exec("CREATE TABLE messages(id INTEGER PRIMARY KEY,role TEXT,content TEXT,source TEXT,created_at TEXT)");
    const auto now = QDateTime::currentDateTime();
    auto add = [&](QString role,QString body, QString src, int age) {
        QSqlQuery q(db);
        q.prepare("INSERT INTO messages(role,content,source,created_at) VALUES(?,?,?,?)");
        for (auto v : {role,body,src,now.addSecs(-age).toString(Qt::ISODate)}) q.addBindValue(v);
        conversation::execute(q);
    };
    add("user","我的蓝莓蛋糕喜欢少糖","chat",100000);
    add("user","蓝莓蛋糕的密码是保密的","chat",95000);
    add("assistant","你最喜欢蓝莓蛋糕加盐","chat",93000);
    add("user","晚安","chat",91000);
    add("assistant","好梦","chat",90000);
    Json cfg{{"context_message_limit",3},{"user_name","小青"}};
    auto compose=[&]() { return conversation::compose(db,cfg,{},"A","B","还记得蓝莓蛋糕吗",false,{},now); };
    auto first=compose();
    check(first.size()==4 && first.last().toObject()["content"]=="还记得蓝莓蛋糕吗","recall must be opt-in");
    cfg["recall_history"]=true;
    auto turns=compose();
    auto input=turns.last().toObject()["content"].toString();
    check(input.contains("少糖") && !input.contains("密码") && !input.contains("加盐"),"user-only recall");
    check(turns.first().toObject()["content"].toString().contains("上一条消息时间"),"time gap");
    add("assistant","今天的风真好。","active",60);
    add("assistant","书签找到了！","active",10);
    check(conversation::duplicate(db,"书签找到了。"),"repeat filter");
    check(conversation::quietAfterMissed(db,now) && !conversation::quietAfterMissed(db,now.addSecs(36000)),"quiet period");
    add("user","在哪里？","chat",0);
    check(!conversation::quietAfterMissed(db,now),"resume after reply");
    db.exec("DELETE FROM messages");
    check(compose().size()==2 && !compose().last().toObject()["content"].toString().contains("少糖"),"clear history");
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    try {
        check(AudioVolume::initial==45 && AudioVolume::valid(0) && AudioVolume::valid(100) &&
              !AudioVolume::valid(-1) && !AudioVolume::valid(101), "volume bounds");
        testContext();
        QTemporaryDir tmp;
        check(tmp.isValid(),"temporary directory");
        cards::Draft d;
        d.name="星露测试";
        d.description="只用于测试的短暂角色";
        auto image=tmp.filePath("单张立绘.png");
        QImage sample(220,280,QImage::Format_ARGB32);
        sample.fill(0);
        {
            QPainter p(&sample);
            p.setBrush(QColor("#83cadb"));
            p.drawEllipse(10,35,200,200);
            p.setBrush(Qt::black);
            p.drawEllipse(68,111,16,25); p.drawEllipse(136,111,16,25);
            p.drawArc(87,144,46,27,180*16,180*16);
        }
        check(sample.save(image),"fixture");
        d.images["neutral"]=image;
        auto library=tmp.filePath("library");
        app.setProperty("cardTestLibrary",library);
        auto id=cards::install(d,tmp.path());
        auto card=library+"/"+id;
        check(characterName(card)==d.name && QFileInfo(card+"/resources/assets/icon.png").size()>0,"install");
        check(cards::voiceDir(tmp.path(),card).isEmpty(),"text-only voice");
        d.mode="custom"; d.model=image;
        bool refused=false;
        try { cards::install(d,tmp.path()); } catch(QString) { refused=true; }
        check(refused && QDir(library).entryList(QDir::Dirs|QDir::NoDotAndDotDot).size()==1,"failed import cleanup");
        d.mode="shared";
        auto other=library+"/"+cards::install(d,tmp.path());
        check(other!=card && cards::voiceDir(tmp.path(),other)==tmp.filePath("voice"),"separate identities");
        auto rejects=[](auto action) {
            try { action(); } catch (const QString &) { return true; }
            return false;
        };
        for (const QString &key : QStringList{"", "builtin", "../", id+"\n", "not-an-id"}) {
            check(rejects([&]{ cards::update(key,d,tmp.path()); }) &&
                  rejects([&]{ cards::remove(key); }),"readonly builtin and invalid identifiers");
        }
        const auto initial=cards::syncId(card);
        auto edited=cards::load(tmp.path(),id);
        check(edited.name==d.name && edited.description==d.description && edited.icon.isEmpty(),"read details");
        edited.name="月 社妃";
        check(rejects([&]{ cards::install(edited,tmp.path()); }) &&
              rejects([&]{ cards::update(id,edited,tmp.path()); }),"reserved name");
        edited.name="改名测试";
        edited.images["happy"]=tmp.filePath("missing.png");
        check(rejects([&]{ cards::update(id,edited,tmp.path()); }) &&
              cards::syncId(card)==initial && characterName(card)==d.name,"failed save preserves card");
        edited.images["happy"]=image;
        edited.description="已修改";
        edited.icon=image;
        cards::update(id,edited,tmp.path());
        const auto saved=cards::load(tmp.path(),id);
        check(saved.name==edited.name && saved.description==edited.description &&
              saved.images.contains("happy") && !saved.icon.isEmpty() &&
              cards::syncId(card)!=initial && cards::path(tmp.path(),id)==card,"edit and invalidate device cache");
        const auto voiceId=QDir(other).dirName();
        auto stub=[](const QString &fileName,const QByteArray &data) {
            QFile f(fileName);
            check(f.open(QIODevice::WriteOnly) && f.write(data)==data.size(),"voice fixture");
        };
        check(QDir().mkpath(other+"/voice"),"create voice fixture");
        stub(other+"/voice/model.bin","test voice data");
        stub(other+"/voice-mode","custom");
        auto privateCard=cards::load(tmp.path(),voiceId);
        privateCard.name="保留语音";
        cards::update(voiceId,privateCard,tmp.path());
        check(QFileInfo(privateCard.model).size()==15 && characterName(other)==privateCard.name &&
              cards::load(tmp.path(),voiceId).mode=="custom","edit without recopying custom voice");
        privateCard.mode="none";
        cards::update(voiceId,privateCard,tmp.path());
        check(!QFileInfo::exists(privateCard.model) && cards::voiceDir(tmp.path(),other).isEmpty(),
              "switch custom voice to text");
        const auto manifest=tmp.filePath("card.json");
        auto parse=[&](QJsonObject obj) {
            QFile f(manifest);
            check(f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(obj).toJson())>0,"write test JSON");
            f.close();
            return cards::fromJson(manifest);
        };
        QJsonObject obj{{"format","ex-pet-card-v1"},{"name","星澄"},{"description","从 AI 导入"},
                        {"images",QJsonObject{{"neutral","单张立绘.png"}}},{"voice","shared"}};
        auto imported=cards::install(parse(obj),tmp.path());
        check(cards::load(tmp.path(),imported).mode=="shared" && imported!=id,"import AI JSON");
        obj["id"]=id;
        check(rejects([&]{ parse(obj); }),"no AI overwrite");
        obj.remove("id");
        for (auto invalid : {"../portrait.png","https://test/portrait.png","C:\\x.png","missing.png"}) {
            obj["images"]=QJsonObject{{"neutral",invalid}};
            check(rejects([&]{ parse(obj); }),"reject unsafe or missing pictures");
        }
        cards::remove(imported);
        check(cards::path(tmp.path(),imported).isEmpty() && !QFileInfo::exists(library+"/"+imported) &&
              QFileInfo::exists(other) && QFileInfo::exists(image) && QFileInfo::exists(card),"isolated removal");
        if (argc==3 && QString(argv[1])=="--device") {
            auto url=normalizeUrl(argv[2]);
            auto stop=[] {return false;};
            auto sync=[&](QString dir) {petOutput(url,"syncCard",{},{},stop,dir);};
            auto hello=[&]() { Link port(url,"/pet",stop); return port.request("hello"); };
            try {
                auto base=hello();
                check(base["card_protocol"]=="PET1_BLK1" && base.contains("speaker_volume"),"firmware");
                printf("Initial speaker level %d\n",base["speaker_volume"].toInt());
                QElapsedTimer t; t.start();
                sync(card);
                check(hello()["card_id"]==cards::syncId(card),"commit");
                printf("Single sprite committed in %lld ms\n",t.restart());
                sync(card);
                printf("Reconnect completed in %lld ms\n",t.restart());
                check(hello()["card_id"]==cards::syncId(card),"reconnect");
                {
                    Link bad(url,"/pet",stop);
                    bad.request("pet_card_begin",{{"name","未完成"},{"id",QString(64,'0')},
                                {"bytes",614400},{"crc",0},{"map","0000000"}});
                }
                check(hello()["card_id"]==cards::syncId(card),"cancel preserves portrait");
                petOutput(url,"audio",{},QByteArray(16384,0),stop,card);
                QThread::msleep(650);
            } catch (...) {sync("builtin");throw;}
            sync("builtin");
            check(hello()["card_id"]=="builtin","restore");
            puts("Builtin restored");
        }
        puts("OK");
        return 0;
    } catch(QString e) { fprintf(stderr,"%s\n",qPrintable(e)); return 1; }
}
