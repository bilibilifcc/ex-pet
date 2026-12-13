#pragma once
#include "link.h"
class Media : public QThread {
    QMutex mutex;
    QString address;
    Json config;
    std::atomic<int> revision{0};
    bool testing;
    quint16 port;
    QString api;
    bool startDemo;
    Notify notify;
    void run() override;

  public:
    Media(bool test, Notify callback, quint16 listenPort = 8765, QString external = {}, bool demo = false)
        : testing(test), port(listenPort), api(external), startDemo(demo), notify(callback) {
        start();
    }
    ~Media() {
        requestInterruption();
        ++revision;
        wait();
    }
    void sync(QString url, Json settings) {
        QMutexLocker lock(&mutex);
        if (url != address) {
            ++revision;
            address = url;
        }
        config = settings;
    }
};
struct Sample {
    QElapsedTimer timestamp;
    Json track;
    Array sessions;
    QByteArray cover;
    QString error;
};
Sample windowsSample(QString selected, QString known);
