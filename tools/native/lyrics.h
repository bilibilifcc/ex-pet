#pragma once
#include <QtCore>
using Json = QJsonObject;
using Array = QJsonArray;
inline QByteArray json(Json x) { return QJsonDocument(x).toJson(QJsonDocument::Compact); }
inline QString sha(const QByteArray &x) {
    return QCryptographicHash::hash(x, QCryptographicHash::Sha256).toHex();
}
inline const QRegularExpression cacheName(R"(^(.*?) - (.*?) - (\d+) - (.*?)_qm(Roma|ts)?$)",
                                          QRegularExpression::CaseInsensitiveOption);
Array decodeLyrics(QString path);
Array songLyrics(QString path);
Json projectLyrics(Array lines, QString mode);
