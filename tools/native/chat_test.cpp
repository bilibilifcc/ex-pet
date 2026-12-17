// Isolated profile, no desktop credentials, paid API or real screenshot.
#include "service.h"
#include <QtNetwork>
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    QTcpServer mock;
    if (!mock.listen(QHostAddress::LocalHost, 0))
        return 1;
    QTemporaryDir root;
    if (!root.isValid() || !QDir(root.path()).mkdir("resources"))
        return 1;
    for (QString name : {"name.txt", "CHARACTER_CARD.md"}) {
        QFile file(root.filePath("resources/" + name));
        if (!file.open(QIODevice::WriteOnly) || file.write("TestPet") != 7)
            return 1;
    }
    int requests = 0, replies = 0;
    QObject::connect(&mock, &QTcpServer::newConnection, &app, [&] {
        auto s = mock.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
            auto raw = s->peek(100000);
            int header = raw.indexOf("\r\n\r\n");
            if (header < 0)
                return;
            int size = QRegularExpression("(?i)Content-Length: (\\d+)")
                           .match(QString::fromLatin1(raw.left(header)))
                           .captured(1)
                           .toInt();
            if (raw.size() < header + 4 + size)
                return;
            s->readAll();
            auto obj = QJsonDocument::fromJson(raw.mid(header + 4)).object();
            auto messages = obj["messages"].toArray();
            if (!raw.startsWith("POST /chat/completions ") || !raw.contains("Bearer offline-test") ||
                messages.at(0).toObject()["role"] != "system" || obj["tools"].toArray().isEmpty())
                qFatal("invalid chat request");
            auto prompt = messages.at(0).toObject()["content"].toString();
            if (!prompt.contains("虚构角色月社妃") || !prompt.contains("つきやしろ") || prompt.contains("TestPet"))
                qFatal("character settings ignored");
            ++requests;
            if (requests == 3 && (messages.size() != 4 || !messages.last().toObject()["content"].isString()))
                qFatal("history or screenshot preference");
            Json args{{"zh", requests == 3 ? "主动搭话" : "测试回复"}, {"ja", "テスト"}, {"emotion", "happy"}};
            Json call{{"function", Json{{"arguments", QString(json(args))}}}};
            Json message{{"tool_calls", Array{call}}};
            QByteArray body =
                requests == 1 ? QByteArray("{}") : json({{"choices", Array{Json{{"message", message}}}}});
            s->write(
                "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " +
                QByteArray::number(body.size()) + "\r\n\r\n" + body);
            s->disconnectFromHost();
        });
    });
    auto base = QString("http://127.0.0.1:%1").arg(mock.serverPort());
    Service service(root.path(), true, [&](Json m) {
        auto event = m["event"].toString();
        if (event == "error")
            qFatal("%s", qPrintable(m["message"].toString()));
        if (event == "init") {
            if (!m["history"].toArray().isEmpty())
                qFatal("profile not isolated");
            auto set = [&](QString k, QJsonValue v) {
                service.dispatch({{"cmd", "set"}, {"name", k}, {"value", v}});
            };
            set("api_base_url", base);
            set("tts_enabled", false);
            set("active_enabled", true);
            service.dispatch({{"cmd", "chat"}, {"text", "测试"}});
        }
        if (event == "reply") {
            if (m["text"] != (replies > 0 ? "主动搭话" : "测试回复") || m["active"].toBool() != (replies > 0))
                qFatal("reply");
            if (++replies == 1)
                service.dispatch({{"cmd", "active"}, {"image", "must-not-be-sent"}});
            else
                service.dispatch({{"cmd", "clear"}});
        }
        if (event == "cleared")
            app.exit(requests == 3 && replies == 2 ? 0 : 1);
    });
    service.init();
    QTimer::singleShot(7000, &app, [&] { app.exit(2); });
    return app.exec();
}
