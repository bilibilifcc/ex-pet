#pragma once
#include <QFile>

inline QString characterName(const QString &root) {
    QFile file(root + "/resources/name.txt");
    if (file.open(QIODevice::ReadOnly)) {
        auto name = QString::fromUtf8(file.readLine()).trimmed();
        if (!name.isEmpty())
            return name;
    }
    return QStringLiteral("月社妃");
}
