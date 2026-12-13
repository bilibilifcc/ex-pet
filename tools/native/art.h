#pragma once
#include "link.h"
struct Artwork {
    QByteArray data;
    QString id;
    int dominant = 0x25473f, accent = 0xacf1ca;
    void load(QByteArray bytes);
    void publish(Link &port, QString track);
};
