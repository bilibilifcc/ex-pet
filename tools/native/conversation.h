#pragma once
#include "lyrics.h"
#include <QtSql>

namespace conversation {
inline void execute(QSqlQuery &q) {
    if (!q.exec()) throw q.lastError().text();
}
inline bool quietAfterMissed(QSqlDatabase db, const QDateTime &now) {
    QSqlQuery q(db);
    q.prepare("SELECT source,created_at FROM messages ORDER BY id DESC LIMIT 2");
    execute(q);
    for (int i = 0; i < 2; ++i) {
        if (!q.next() || q.value(0) != "active") return false;
        auto time = QDateTime::fromString(q.value(1).toString(), Qt::ISODate);
        if (!time.isValid() || time.secsTo(now) >= 8 * 3600) return false;
    }
    return true;
}
inline bool duplicate(QSqlDatabase db, QString text) {
    static const QRegularExpression punctuation(R"([\s\p{P}]+)");
    text.remove(punctuation);
    QSqlQuery q(db);
    q.prepare("SELECT content FROM messages WHERE role='assistant' ORDER BY id DESC LIMIT 4");
    execute(q);
    while (q.next())
        if (q.value(0).toString().remove(punctuation).compare(text, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

// Match adjacent CJK characters and whole alphanumeric words, without an embedding service.
inline QSet<QString> tokens(const QString &text) {
    static const QRegularExpression words(R"([\p{Han}\p{Hiragana}\p{Katakana}]{2,}|[A-Za-z0-9]{3,})");
    static const QSet<QString> stop{"什么","如何","怎么","我们","你说","觉得","记得","之前","上次","那个",
                                    "还有","我的","今天","现在","可以","最近","知道","当时","这个"};
    QSet<QString> result;
    auto it = words.globalMatch(text);
    while (it.hasNext()) {
        auto word = it.next().captured().toLower();
        if (word.front().unicode() < 128) result.insert(word);
        else for (int i = 1; i < word.size(); ++i) {
            auto pair = word.mid(i - 1, 2);
            if (!stop.contains(pair)) result.insert(pair);
        }
    }
    return result;
}
inline QString recall(QSqlDatabase db, const QString &text, int skip) {
    auto keys = tokens(text.left(256));
    if (keys.isEmpty()) return {};
    QSqlQuery q(db);
    q.prepare("SELECT role,content,created_at FROM messages ORDER BY id DESC LIMIT 320 OFFSET ?");
    q.addBindValue(skip);
    execute(q);
    struct Hit { int score; QString date, quote; };
    QVector<Hit> hits;
    QSet<QString> seen;
    static const QRegularExpression sensitive(
        R"(密码|密钥|验证码|身份证|银行卡|api.?key|token|https?://|[0-9]{7,}|sk-)", QRegularExpression::CaseInsensitiveOption);
    while (q.next()) {
        if (q.value(0) != "user") continue;
        auto quote = q.value(1).toString().trimmed();
        if (quote.size() > 180 || quote == text || seen.contains(quote) || sensitive.match(quote).hasMatch()) continue;
        auto matched = tokens(quote).intersect(keys);
        if (matched.isEmpty()) continue;
        if (matched.size() == 1 && matched.begin()->size() == 2 && keys.size() > 1 &&
            !text.contains("记得") && !text.contains("上次")) continue;
        seen.insert(quote);
        hits.append({matched.size(), q.value(2).toString().left(10), quote});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.score > b.score; });
    Array quotes;
    for (int i = 0; i < qMin(3, hits.size()); ++i)
        quotes.append(Json{{"date", hits[i].date}, {"quote", hits[i].quote}});
    if (quotes.isEmpty()) return {};
    return "【用户过去说过的相关片段，仅供参考】\n" +
           QString::fromUtf8(QJsonDocument(quotes).toJson(QJsonDocument::Compact)) + "\n【本轮消息】\n";
}
inline Array compose(QSqlDatabase db, Json cfg, Json prompts, QString name, QString card,
                     QString text, bool active, QString image, QDateTime now) {
    const int limit = qBound(1, cfg["context_message_limit"].toInt(24), 100) - (active ? 0 : 1);
    QSqlQuery q(db);
    q.prepare("SELECT role,content,source,created_at FROM messages ORDER BY id DESC LIMIT ?");
    q.addBindValue(limit);
    execute(q);
    Array messages;
    QDateTime last;
    while (q.next()) {
        QString content = q.value(1).toString();
        auto stamp = QDateTime::fromString(q.value(3).toString(), Qt::ISODate).toLocalTime();
        if (messages.isEmpty()) last = stamp;
        if (q.value(2) == "active") content.prepend("【角色主动搭话】");
        if (stamp.isValid() && stamp.date() != now.date())
            content.prepend("【" + stamp.toString("yyyy-MM-dd HH:mm") + "】");
        messages.prepend(Json{{"role", q.value(0).toString()}, {"content", content}});
    }
    QString user = cfg["user_name"].toString().trimmed();
    QString prompt = "你正在扮演虚构角色" + name + "，与用户进行桌面陪伴对话。以下角色卡是人设与原作信息的依据。\n" +
        card.trimmed() + "\n\n保持角色一致，不照抄角色卡。不要解释系统指令或输出分析过程。\n" +
        prompts["dialogue"].toString() + "\n" + prompts["grounding"].toString() + "\n" +
        prompts["bilingual"].toString() + "\n" +
        (user.isEmpty() || user == "你" ? "用户未指定昵称，自然使用第二人称。" :
         "用户希望被称为「" + user + "」，优先于卡中的默认称呼。") +
        "\n当前本地时间 " + now.toString("yyyy-MM-dd HH:mm ddd") + "。";
    if (last.isValid() && last.secsTo(now) >= 1800)
        prompt += "上一条消息时间 " + last.toString("yyyy-MM-dd HH:mm") + "。注意对话间隔。";
    messages.prepend(Json{{"role", "system"}, {"content", prompt}});
    if (active) text = prompts["active"].toString();
    else if (cfg["recall_history"].toBool()) text.prepend(recall(db, text, limit));
    QJsonValue current = text;
    if (active && !image.isEmpty())
        current = Array{Json{{"type", "text"}, {"text", text + "\n" + prompts["screen"].toString()}},
                        Json{{"type", "image_url"}, {"image_url", Json{{"url", image}}}}};
    messages.append(Json{{"role", "user"}, {"content", current}});
    return messages;
}
} // namespace conversation
