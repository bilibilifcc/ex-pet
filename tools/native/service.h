#pragma once
#include "link.h"
#include <QtSql>
#include <QNetworkAccessManager>
#include <QNetworkReply>
class Media;
class Service : public QObject {
    QTemporaryDir temp;
    QString root, profile, address, card, audio, characterRoot, voiceRoot;
    bool voiceAvailable = false;
    bool testing, transferring = false, closing = false;
    Notify notify;
    Json cfg, prompts;
    QSqlDatabase db;
    QDateTime due;
    QNetworkAccessManager net;
    QPointer<QNetworkReply> pending;
    QPointer<QProcess> process;
    QThreadPool files, pet;
    std::atomic<int> generation{0};
    std::atomic<bool> cancelled{false};
    std::unique_ptr<Media> media;
    void report(QString type, Json data = {});
    void log(QString msg);
    void schedule();
    void chat(QString text, bool active, QString image = {});
    void post(Json payload, bool active, int attempt);
    void append(QString role, QString text, bool active = false);
    Array recent(int limit);
    QString key() const;
    void output(QString action, Json data = {}, QByteArray pcm = {});
    void play();
    void speak(QString text);
    void stop();
    void file(Json req);

  public:
    Service(QString path, bool test, Notify callback, QString selected = {});
    bool busy() const { return transferring || pending; }
    ~Service();
    void init();
    void dispatch(Json req);
};
