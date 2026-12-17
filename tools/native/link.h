#pragma once
#include "lyrics.h"
#include <QWebSocket>
#include <atomic>
using Stop = std::function<bool()>;
using Notify = std::function<void(Json)>;
QString normalizeUrl(QString s);
QByteArray frame(Json msg);
Json unframe(const QByteArray &bytes);
class Link {
    QWebSocket ws;
    QQueue<QByteArray> inbox;
    Stop stop;
    int seq = 0;
    void wait(bool opening, int timeout = 3000);

  public:
    Link(QString address, QString endpoint, Stop cancel);
    void send(const QByteArray &bytes);
    Json read();
    Json request(QString kind, Json data = {}, QByteArray *download = nullptr);
    void sendBlocks(const QByteArray &data, int start, int total);
};
void petOutput(QString address, QString action, Json data, QByteArray pcm, Stop stop, QString card = {});
Json manage(QString address, Json request, Stop stop, Notify notify);
