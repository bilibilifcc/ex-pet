// JP-Extra frontend. Run in voice/ so MeCab only needs an ASCII relative path.
#include <QtCore>
#include "mora.h"
#include <mecab.h>
#include <njd.h>
#include <jpcommon.h>
#include <mecab2njd.h>
#include <njd2jpcommon.h>
#include <njd_set_accent_phrase.h>
#include <njd_set_accent_type.h>
#include <njd_set_digit.h>
#include <njd_set_long_vowel.h>
#include <njd_set_pronunciation.h>
#include <njd_set_unvoiced_vowel.h>
#include <text2mecab.h>

namespace {
QString number(QString s) {
    const QString digit = "零一二三四五六七八九", unit = " 十百千", large = " 万億兆京垓秭穣溝澗正載極";
    auto parts = s.split('.');
    auto n = parts.front();
    if (n.size() > 48)
        throw QString("数值过长");
    QString result;
    bool group = false;
    for (int i = 0; i < n.size(); ++i) {
        int idx = n.size() - 1 - i, d = n[i].digitValue();
        if (d) {
            group = true;
            if (d != 1 || idx % 4 == 0)
                result += digit[d];
            if (idx % 4)
                result += unit[idx % 4];
        }
        if (idx % 4 == 0 && group) {
            if (idx)
                result += large[idx / 4];
            group = false;
        }
    }
    if (result.isEmpty())
        result = "零";
    if (parts.size() > 1) {
        result += "点";
        for (auto c : parts[1])
            result += digit[c.digitValue()];
    }
    return result;
}
QString clean(QString s) {
    s.replace("···", "...").replace("・・・", "...");
    QString r;
    for (auto c : s)
        r += punct.value(c, QString(c));
    return r
        .remove(QRegularExpression(
            R"([^ぁ-ゟ゠-ヿ一-鿿㐀-䶿々A-Za-zＡ-Ｚａ-ｚͰ-Ͽἀ-῿!?…,.'-]+)"))
        .remove(QChar(0x3099))
        .remove(QChar(0x309a));
}
QString normalize(QString s) {
    s = s.normalized(QString::NormalizationForm_KC);
    s.remove(QRegularExpression("(?<=[0-9]),(?=[0-9]{3}(?:[^0-9]|$))"));
    QHash<QString, QString> currencies = {{"$", "ドル"}, {"¥", "円"}, {"£", "ポンド"}, {"€", "ユーロ"}};
    QRegularExpression rx(R"(([$¥£€]?)([0-9]+(?:\.[0-9]+)?))");
    auto it = rx.globalMatch(s);
    int i = 0;
    QString out;
    while (it.hasNext()) {
        auto m = it.next();
        out += s.mid(i, m.capturedStart() - i) + number(m.captured(2)) + currencies.value(m.captured(1));
        i = m.capturedEnd();
    }
    out += s.mid(i);
    return clean(out.replace("~", "ー").replace("〜", "ー"));
}
struct Talk {
    Mecab mecab{};
    NJD njd{};
    JPCommon jp{};
    Talk() {
        Mecab_initialize(&mecab);
        NJD_initialize(&njd);
        JPCommon_initialize(&jp);
    }
    ~Talk() {
        JPCommon_clear(&jp);
        NJD_clear(&njd);
        Mecab_clear(&mecab);
    }
    void parse(QString s) {
        if (s.isEmpty() || s.size() > 512 || !Mecab_load(&mecab, "dict"))
            throw QString("无法加载词典或台词长度无效");
        char buf[16384] = {};
        text2mecab(buf, s.toUtf8().constData());
        Mecab_analysis(&mecab, buf);
        mecab2njd(&njd, Mecab_get_feature(&mecab), Mecab_get_size(&mecab));
        njd_set_pronunciation(&njd);
        njd_set_digit(&njd);
        njd_set_accent_phrase(&njd);
        njd_set_accent_type(&njd);
        njd_set_unvoiced_vowel(&njd);
        njd_set_long_vowel(&njd);
    }
    QVector<QPair<QString, int>> accents() {
        njd2jpcommon(&jp, &njd);
        JPCommon_make_label(&jp);
        auto labels = JPCommon_get_label_feature(&jp);
        int count = JPCommon_get_label_size(&jp);
        QVector<QPair<QString, int>> result;
        int start = 0, tone = 0;
        auto finish = [&] {
            int low = 0;
            for (int k = start; k < result.size(); ++k)
                low = qMin(low, result[k].second);
            for (int k = start; k < result.size(); ++k)
                result[k].second -= low;
            start = result.size();
            tone = 0;
        };
        QRegularExpression a1("/A:([-0-9]+)\\+"), a2("\\+([0-9]+)\\+"), a3("\\+([0-9]+)/"),
            f1("/F:([0-9]+)_");
        auto num = [](const QRegularExpression &rx, QString s) {
            auto m = rx.match(s);
            return m.hasMatch() ? m.captured(1).toInt() : -50;
        };
        for (int i = 1; i + 1 < count; ++i) {
            QString lab = labels[i], ph = lab.section('-', 1, 1).section('+', 0, 0);
            if (ph == "pau") {
                finish();
                continue;
            }
            if (QString("AEIOU").contains(ph))
                ph = ph.toLower();
            result.append(qMakePair(ph == "cl" ? QString("q") : ph, tone));
            int cur = num(a2, lab), next = num(a2, labels[i + 1]);
            if (num(a3, lab) == 1 && next == 1 && QString("aeiouNcl").contains(ph))
                finish();
            else if (num(a1, lab) == 0 && next == cur + 1 && cur != num(f1, lab))
                --tone;
            else if (cur == 1 && next == 2)
                ++tone;
        }
        finish();
        return result;
    }
};
void prepare(QString text) {
    Talk talk;
    talk.parse(normalize(text));
    QFile file("vocab.txt");
    if (!file.open(QIODevice::ReadOnly))
        throw QString("缺少词表");
    QHash<QString, int> vocab;
    int id = 0;
    while (!file.atEnd()) {
        auto line = file.readLine();
        while (line.endsWith('\r') || line.endsWith('\n'))
            line.chop(1);
        vocab.insert(QString::fromUtf8(line), id++);
    }
    QVector<int> tokens{1}, counts{1}, phones{0}, tones{6};
    QStringList sounds;
    const QString marks = "!?…,.'-";
    for (auto n = talk.njd.head; n; n = n->next) {
        QString word = clean(QString::fromUtf8(NJDNode_get_string(n)));
        QString y = QString::fromUtf8(NJDNode_get_pron(n)).remove("’");
        if (word.isEmpty())
            continue;
        if (y == "、")
            y = word.contains(QRegularExpression("[^!?…,.'-]")) ? QString(word.size(), '\'') : word;
        if (y == "？")
            y = "?";
        int before = sounds.size();
        for (int i = 0; i < y.size();) {
            QString part = y.mid(i, 1);
            if (part == "ー") {
                auto last = sounds.isEmpty() ? QString("-") : sounds.last();
                sounds << (QString("aeiouN").contains(last) ? last : QString("-"));
            } else if (marks.contains(part))
                sounds << part;
            else {
                if (mora.contains(y.mid(i, 2)))
                    part = y.mid(i, 2);
                if (!mora.contains(part))
                    throw QString("无法识别音素 ") + part;
                sounds += mora.value(part).split(' ');
            }
            i += part.size();
        }
        int len = sounds.size() - before;
        for (int i = 0; i < word.size(); ++i) {
            tokens << vocab.value(word.mid(i, 1), 3);
            counts << len / word.size() + (i < len % word.size());
        }
    }
    auto pitch = talk.accents();
    int pos = 0;
    for (auto ph : sounds) {
        int tone = 0;
        if (pos < pitch.size() && pitch[pos].first == ph)
            tone = pitch[pos++].second;
        else if (pos < pitch.size() && !marks.contains(ph))
            throw QString("声调对齐失败 ") + ph;
        int symbol = symbols.indexOf(ph);
        if (symbol < 0)
            throw QString("未知音素 ") + ph;
        phones << symbol;
        tones << (tone + 6);
    }
    tokens << 2;
    counts << 1;
    phones << 0;
    tones << 6;
    if (tokens.size() > 512 || phones.size() < 3)
        throw QString("无法解析日语台词");
    QTextStream out(stdout);
    out << tokens.size() << " " << phones.size() << "\n";
    for (auto row : {tokens, counts, phones, tones}) {
        for (auto i : row)
            out << i << " ";
        out << "\n";
    }
}
} // namespace
int main() {
    try {
        QTextStream in(stdin);
        in.setCodec("UTF-8");
        prepare(in.readAll().trimmed());
        return 0;
    } catch (const QString &e) {
        fprintf(stderr, "%s\n", e.toUtf8().constData());
        return 1;
    }
}
