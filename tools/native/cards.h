#pragma once
#include "character.h"
#include <QtCore>
#include <QImage>
#include <QImageReader>
#include <QPainter>

namespace cards {
inline const QString builtinName = QStringLiteral("月社妃");
inline QString resources(const QString &app, const QString &dir) {
    return dir == app ? QStringLiteral(":/builtin/resources") : dir + "/resources";
}
inline const QStringList emotions{"neutral","happy","smug","shy","angry","sad","surprised"};
inline QString library() {
    if (QCoreApplication::instance() && qApp->property("cardTestLibrary").isValid())
        return qApp->property("cardTestLibrary").toString();
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/ex-pet/characters";
}
inline QString path(const QString &app, const QString &id) {
    if (id.isEmpty()) return app;
    static const QRegularExpression valid("\\A[a-f0-9]{32}\\z");
    const QString dir = library() + "/" + id;
    if (!valid.match(id).hasMatch() || QFileInfo(dir).isSymLink() || !QFileInfo(dir + "/resources/CHARACTER_CARD.md").isFile() ||
        !QFileInfo(dir + "/resources/assets/character_chibi/neutral/1.png").isFile() ||
        !QFileInfo(dir + "/resources/name.txt").isFile()) return {};
    return dir;
}
inline QImage readImage(const QString &file) {
    QImageReader reader(file);
    reader.setAutoTransform(true);
    auto size = reader.size();
    if (!size.isValid() || size.isEmpty() || qint64(size.width()) * size.height() > 32000000)
        throw QString("图片无效或超过 3200 万像素。");
    if (size.width() > 1800 || size.height() > 1800)
        reader.setScaledSize(size.scaled(1800,1800,Qt::KeepAspectRatio));
    auto image = reader.read();
    if (image.isNull()) throw QString("无法读取图片：") + QFileInfo(file).fileName();
    return image;
}
inline QImage fit(const QImage &image, QSize size) {
    auto scaled = image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImage out(size, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.drawImage((size.width()-scaled.width())/2, (size.height()-scaled.height())/2, scaled);
    painter.end();
    return out;
}
inline QString voiceDir(const QString &app, const QString &card) {
    if (card == app) return app + "/voice";
    QFile file(card + "/voice-mode");
    if (!file.open(QIODevice::ReadOnly)) return {};
    auto mode = file.readAll().trimmed();
    if (mode == "custom") return card + "/voice";
    if (mode == "shared") return app + "/voice";
    return {};
}
struct Draft {
    QString name, description, icon, model;
    QString mode = "none";
    QMap<QString,QString> images;
};
QString description(const QString &app, const QString &dir);
Draft load(const QString &app, const QString &id);
Draft fromJson(const QString &file);
QString install(const Draft &draft, const QString &app);
void update(const QString &id, const Draft &draft, const QString &app);
void remove(const QString &id);
QString syncId(const QString &dir);
} // namespace cards
