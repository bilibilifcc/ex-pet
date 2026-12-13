#pragma once
#include "link.h"
class Media : public QThread {
    QMutex mutex;
    QString address;
    Json config;
    std::atomic<int> revision{0};
    bool testing;
    Notify notify;
    void run() override;

  public:
    Media(bool test, Notify callback) : testing(test), notify(callback) { start(); }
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
    Json track;
    Array sessions;
    QByteArray cover;
    QString error;
};
Sample windowsSample(QString selected, QString known);
