#pragma once
#include "lyrics.h"
struct Song {
    QString path, title, artist;
    int duration;
    QString id() const { return QString::number(sha(path.toUtf8()).left(12).toULongLong(nullptr, 16)); }
};
struct Catalog {
    QStringList dirs;
    bool recursive = false, automaticDirs = true;
    int interval = 2;
    QElapsedTimer age;
    QVector<Song> songs;
    QString error;
    void configure(Json options);
    void scan();
    QVector<Song> search(QString title, QString artist, int duration = 0, bool automatic = false);
    Json status();
};
