// Native port of the MIT QRC reader (see licenses/qrc).
#include "lyrics.h"
#include "qrc_tables.h"
#include <zlib.h>
namespace {
using namespace tables;
using U = quint32;
int bit(const char *p, int i) { return (uchar(p[(i / 8) ^ 3]) >> (7 - i % 8)) & 1; }
struct Decoder {
    uchar key[48][8] = {};
    U boxes[8][64] = {};
    Decoder() {
        const char *k = "!@#)(*$%123ZXC!@!@#)(NHL";
        for (int t = 0; t < 3; ++t) {
            auto p = k + 8 * (2 - t);
            U c = 0, d = 0;
            for (int i = 0; i < 28; ++i) {
                c = c * 2 + bit(p, keyPermC[i]);
                d = d * 2 + bit(p, keyPermD[i]);
            }
            for (int i = 0; i < 16; ++i) {
                auto rotate = [i](U v) {
                    int n = keyRndShift[i];
                    return ((v << n) | (v >> (28 - n))) & 0xfffffff;
                };
                c = rotate(c);
                d = rotate(d);
                auto row = key[t * 16 + (t == 1 ? i : 15 - i)];
                for (int j = 0; j < 48; ++j)
                    row[j / 6] = row[j / 6] * 2 +
                                 (((j < 24 ? c : d) >> (27 - keyCompression[j] + (j < 24 ? 0 : 27))) & 1);
            }
        }
        for (int j = 0; j < 8; ++j)
            for (int a = 0; a < 64; ++a) {
                U v = U(sboxes[j][(a & 32) | ((a & 31) >> 1) | ((a & 1) << 4)]) << (28 - 4 * j);
                for (int b : reorder)
                    boxes[j][a] = boxes[j][a] * 2 + ((v >> (31 - b)) & 1);
            }
    }
    void block(const char *in, char *out) const {
        U l = 0, r = 0;
        for (int i = 0; i < 32; ++i) {
            l = l * 2 + bit(in, ip[i]);
            r = r * 2 + bit(in, ip[i + 32]);
        }
        for (int i = 0; i < 48; ++i) {
            U v = l;
            for (int j = 0; j < 8; ++j) {
                int n = (27 - 4 * j + 32) % 32;
                U x = ((r >> n) | (r << (32 - n))) & 63;
                v ^= boxes[j][x ^ key[i][j]];
            }
            l = r;
            r = v;
            if (i % 16 == 15)
                std::swap(l, r);
        }
        memset(out, 0, 8);
        for (int i = 0; i < 64; ++i)
            out[(ip[i] / 8) ^ 3] |= char((((i < 32 ? l : r) >> (31 - i % 32)) & 1) << (7 - ip[i] % 8));
    }
};
QString inflateText(const QByteArray &data, int bits) {
    z_stream z{};
    if (inflateInit2(&z, bits) != Z_OK)
        return {};
    z.next_in = (Bytef *)data.constData();
    z.avail_in = data.size();
    QByteArray out;
    char buf[16384];
    int status;
    do {
        z.next_out = (Bytef *)buf;
        z.avail_out = sizeof buf;
        status = inflate(&z, Z_NO_FLUSH);
        out.append(buf, sizeof buf - z.avail_out);
    } while (status == Z_OK && out.size() < 8000000);
    inflateEnd(&z);
    return status == Z_STREAM_END ? QString::fromUtf8(out) : QString();
}
QString decrypt(QByteArray data) {
    static const Decoder decoder;
    auto masked = data;
    int x = -1, y = 8, dx = 1;
    for (int i = 0, n = 0; i < data.size(); ++n) {
        int m;
        if (x < 0) {
            dx = 1;
            y = (8 - y) % 8;
            m = 0xc3;
        } else if (x > 6) {
            dx = -1;
            y = 7 - y;
            m = 0xd8;
        } else
            m = mask[y][x];
        x += dx;
        if (n == 32768 || (n > 32768 && (n + 1) % 32768 == 0))
            continue;
        masked[i] = data.at(i) ^ m;
        ++i;
    }
    int nl = masked.indexOf('\n');
    if (nl > 0 && masked.startsWith("[offset:"))
        data = masked.mid(nl + 1);
    // Each alignment can be decrypted once for every possible header of that alignment.
    for (int k = 0; k < 8 && k + 8 <= data.size(); ++k) {
        QByteArray bytes((data.size() - k) / 8 * 8, 0);
        for (int i = 0; i < bytes.size(); i += 8)
            decoder.block(data.constData() + i + k, bytes.data() + i);
        for (int off = 0; off + k <= 512 && off < bytes.size(); off += 8) {
            auto payload = QByteArray::fromRawData(bytes.constData() + off, bytes.size() - off);
            for (int bits : {15, -15}) {
                auto s = inflateText(payload, bits);
                if (s.contains("LyricContent") || s.contains(QRegularExpression(R"(\[\d+[:,])")))
                    return s;
            }
        }
    }
    throw QString("无法解码 QRC 缓存");
}
int stamp(const Json &r) { return r["time_ms"].toInt(); }
} // namespace
Array decodeLyrics(QString path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 2000000)
        throw QString("歌词不可读或超过 2 MB");
    auto bytes = f.readAll();
    auto text = QString::fromUtf8(bytes).trimmed();
    if (!text.contains(QRegularExpression(R"(^(?:<\?xml|<QrcInfos|\[(?:[0-9]+[:,]|[A-Za-z]+:)))")))
        text = decrypt(bytes);
    QVector<Json> rows;
    QRegularExpression xml("LyricContent\\s*=\\s*\"([^\"]*)\"");
    QStringList blocks;
    auto it = xml.globalMatch(text);
    while (it.hasNext())
        blocks << it.next()
                      .captured(1)
                      .replace("&lt;", "<")
                      .replace("&gt;", ">")
                      .replace("&amp;", "&")
                      .replace("&apos;", "'")
                      .replace("&quot;", "\"")
                      .replace("&#10;", "\n")
                      .replace("&#13;", "\r");
    if (blocks.isEmpty())
        blocks << text;
    QRegularExpression tag(R"(\[(\d+)\s*,\s*(\d+)\])"), word(R"((.*?)\((\d+)\s*,\s*(\d+)\))"),
        lrc(R"(\[(\d+):(\d{2})(?:[.:](\d{1,3}))?\])");
    int segments = 0;
    for (auto s : blocks) {
        auto tags = tag.globalMatch(s);
        if (!tags.hasNext()) {
            int shift =
                QRegularExpression(R"(\[offset:([+-]?\d+)\])", QRegularExpression::CaseInsensitiveOption)
                    .match(s)
                    .captured(1)
                    .toInt();
            for (auto line : s.split('\n')) {
                auto matches = lrc.globalMatch(line);
                QString content = QString(line).remove(lrc).trimmed();
                while (matches.hasNext()) {
                    auto t = matches.next();
                    int sec = t.captured(2).toInt();
                    if (sec >= 60)
                        continue;
                    auto at = (t.captured(1).toLongLong() * 60 + sec) * 1000 +
                              t.captured(3).leftJustified(3, '0').toInt() + shift;
                    rows.append(Json{{"time_ms", int(qBound<qint64>(0, at, 86400000))}, {"text", content}});
                    if (rows.size() > 2000)
                        throw QString("歌词超过 2000 行");
                }
            }
        }
        while (tags.hasNext()) {
            auto m = tags.next();
            auto body = s.mid(m.capturedEnd(), (tags.hasNext() ? tags.peekNext().capturedStart() : s.size()) -
                                                   m.capturedEnd());
            body.remove(QRegularExpression("^[\\r\\n]+|[\\r\\n]+$"));
            if (body.trimmed().isEmpty())
                continue;
            int at = m.captured(1).toInt();
            Array parts;
            QString content;
            auto words = word.globalMatch(body);
            while (words.hasNext()) {
                auto w = words.next();
                int start = w.captured(2).toInt(), len = w.captured(3).toInt();
                parts.append(Json{{"text", w.captured(1)},
                                  {"start", start},
                                  {"duration", len},
                                  {"end", double(start) + len}});
                content += w.captured(1);
                if (++segments > 20000)
                    throw QString("逐字歌词过长");
            }
            rows.append(Json{{"time_ms", at},
                             {"end_ms", double(at) + m.captured(2).toInt()},
                             {"text", parts.isEmpty() ? body : content},
                             {"words", parts}});
            if (rows.size() > 2000)
                throw QString("歌词超过 2000 行");
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](Json a, Json b) { return stamp(a) < stamp(b); });
    Array result;
    for (auto r : rows)
        result.append(r);
    return result;
}
Array songLyrics(QString path) {
    auto lines = decodeLyrics(path);
    if (!path.endsWith("_qm.qrc", Qt::CaseInsensitive))
        return lines;
    QString trans = path.left(path.size() - 7) + "_qmts.qrc";
    if (!QFile::exists(trans))
        return lines;
    QMap<int, QStringList> translations;
    for (auto v : decodeLyrics(trans)) {
        auto r = v.toObject();
        auto t = r["text"].toString().trimmed();
        if (!t.isEmpty() && t != "//" && !translations[stamp(r)].contains(t))
            translations[stamp(r)] << t;
    }
    for (int i = 0; i < lines.size(); ++i) {
        auto row = lines[i].toObject();
        int ms = stamp(row), dist = 21;
        QString best;
        for (auto j = translations.lowerBound(ms - 20); j != translations.end() && j.key() <= qint64(ms) + 20;
             ++j)
            if (qAbs(j.key() - ms) < dist) {
                best = j.value().join(" / ");
                dist = qAbs(j.key() - ms);
            }
        if (!best.isEmpty() && best != row["text"].toString()) {
            row["translation"] = best;
            lines[i] = row;
        }
    }
    return lines;
}
Json projectLyrics(Array lines, QString mode) {
    bool bilingual = false;
    Array out;
    for (auto v : lines) {
        auto row = v.toObject();
        auto t = row["translation"].toString();
        Array words;
        if (mode != "chinese" || t.isEmpty())
            for (auto w : row["words"].toArray()) {
                auto p = w.toObject();
                p.remove("duration");
                words.append(p);
            }
        row.remove("end_ms");
        row["words"] = words;
        if (mode == "chinese" && !t.isEmpty())
            row["text"] = t;
        if (mode != "both" || t.isEmpty())
            row.remove("translation");
        else
            bilingual = true;
        out.append(row);
    }
    return {{"lines", out}, {"bilingual", bilingual}, {"display_mode", mode}, {"plain", ""}};
}
