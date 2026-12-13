#include "media.h"
#include <QNetworkProxy>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    auto args = app.arguments();
    int preview = args.indexOf("--preview");
    QString program;
    QStringList extra;
    if (preview > 0) {
        if (preview + 1 >= args.size())
            return 1;
        program = args.at(preview + 1);
        extra = args.mid(preview + 2);
        args = args.mid(0, preview);
    }
    QCommandLineParser parser;
    parser.setApplicationDescription("P4 歌词同步与本机媒体服务");
    parser.addHelpOption();
    parser.addOption({"url", "设备 IP 或 WebSocket 地址", "address"});
    parser.addOption({"api", "复用已有歌词接口", "url"});
    parser.addOption({"port", "本地媒体服务端口", "number", preview > 0 ? "8766" : "8765"});
    parser.addOption({"once", "同步一次后退出"});
    parser.addOption({"demo", "原创演示歌词"});
    parser.process(args);
    auto port = parser.value("port").toUShort();
    bool once = parser.isSet("once");
    QString url;
    try {
        url = normalizeUrl(parser.value("url"));
    } catch (QString e) {
        qWarning().noquote() << e;
        return 1;
    }
    if (!port || (once && url.isEmpty()))
        return 1;
    QSettings prefs("LyricsScreen", "SyncAssistant");
    std::unique_ptr<Media> media;
    if (!extra.contains("--api-port") && !extra.contains("--state-file")) {
        media = std::make_unique<Media>(
            false,
            [&](Json m) {
                if (m["event"] != "connection")
                    return;
                auto code = m["code"].toString();
                qInfo().noquote() << m["message"].toString();
                if (once && (code == "connected" || code == "retry"))
                    QMetaObject::invokeMethod(
                        &app, [code] { QCoreApplication::exit(code == "connected" ? 0 : 1); },
                        Qt::QueuedConnection);
            },
            port, parser.value("api"), parser.isSet("demo"));
        media->sync(url, {{"once", once},
                          {"dir", prefs.value("lyrics_dir").toString()},
                          {"recursive", prefs.value("lyrics_recursive").toBool()},
                          {"interval", prefs.value("lyrics_scan_seconds", 2).toInt()}});
        if (preview > 0)
            extra = QStringList{"--api-port", QString::number(port)} + extra;
    }
    QProcess process;
    if (preview > 0) {
        QObject::connect(&process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), &app,
                         [](int code, QProcess::ExitStatus) { QCoreApplication::exit(code); });
        process.start(program, extra);
        if (!process.waitForStarted())
            return 1;
    }
    return app.exec();
}
