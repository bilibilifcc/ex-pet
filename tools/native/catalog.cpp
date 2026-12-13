#include "catalog.h"
namespace {
QStringList discover() {
    auto paths = qEnvironmentVariable("QQMUSIC_LYRIC_DIR").split(';', Qt::SkipEmptyParts);
    QString base = qEnvironmentVariable("APPDATA") + "/Tencent/QQMusic/";
    QFile config(base + "WebkitCachePath.ini");
    if (config.open(QIODevice::ReadOnly)) {
        QTextStream in(&config);
        in.setCodec("UTF-8");
        in.setAutoDetectUnicode(true);
        while (!in.atEnd()) {
            auto line = in.readLine();
            if (!line.contains(QRegularExpression("(?i)^Path\\s*=")))
                continue;
            auto path = line.section('=', 1).trimmed().remove('"');
            for (auto k : QProcessEnvironment::systemEnvironment().keys())
                if (path.contains("%" + k + "%", Qt::CaseInsensitive))
                    path.replace("%" + k + "%", qEnvironmentVariable(k.toLocal8Bit()), Qt::CaseInsensitive);
            paths << QFileInfo(path).absolutePath() + "/QQMusicLyricNew";
            break;
        }
    }
    paths << base + "QQMusicLyricNew" << QDir::homePath() + "/Music/QQMusic/LyricNew";
    QStringList valid;
    for (auto path : paths)
        if (QDir(path).exists() && !valid.contains(path, Qt::CaseInsensitive))
            valid << path;
    return valid;
}
QString norm(QString s) {
    s = s.normalized(QString::NormalizationForm_KC).toCaseFolded();
    s.remove(QRegularExpression("[^\\p{L}\\p{N}]"));
    return s.left(256);
}
// Recursively match the longest common contiguous block, as in SequenceMatcher.
int matches(const QString &a, int l, int r, const QString &b, int m, int n) {
    int best = 0, x = 0, y = 0;
    int len[257] = {};
    for (int i = l; i < r; ++i) {
        for (int j = n - 1; j >= m; --j)
            len[j + 1] = a[i] == b[j] ? len[j] + 1 : 0;
        for (int j = m; j < n; ++j)
            if (len[j + 1] > best) {
                best = len[j + 1];
                x = i + 1 - best;
                y = j + 1 - best;
            }
    }
    return best ? best + matches(a, l, x, b, m, y) + matches(a, x + best, r, b, y + best, n) : 0;
}
QStringList forms(QString s) {
    static const QRegularExpression extra("[（(][^()（）]*[）)]");
    QStringList values{norm(s)};
    if (s.contains(extra))
        values << norm(s.remove(extra));
    return values;
}
double similarity(const QStringList &a, const QStringList &b) {
    double score = 0;
    for (auto &x : a)
        for (auto &y : b)
            if (!x.isEmpty() && !y.isEmpty()) {
                if (x == y)
                    return 1.;
                score = qMax(score, 2. * matches(x, 0, x.size(), y, 0, y.size()) / (x.size() + y.size()));
            }
    return score;
}
} // namespace
void Catalog::configure(Json options) {
    auto dir = options["dir"].toString();
    automaticDirs = dir.isEmpty();
    dirs = QStringList{dir};
    recursive = options["recursive"].toBool();
    interval = qBound(1, options["interval"].toInt(2), 300);
    age.invalidate();
}
void Catalog::scan() {
    if (age.isValid() && age.elapsed() < interval * 1000)
        return;
    if (automaticDirs)
        dirs = discover();
    songs.clear();
    error.clear();
    for (auto dir : dirs) {
        QDirIterator it(dir, {"*.qrc"}, QDir::Files,
                        recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (it.hasNext()) {
            auto path = it.next();
            auto match = cacheName.match(it.fileInfo().completeBaseName());
            if (match.hasMatch() && match.captured(5).isEmpty())
                songs.append(Song{path, match.captured(2), match.captured(1), match.captured(3).toInt()});
        }
    }
    age.start();
}
QVector<Song> Catalog::search(QString title, QString artist, int duration, bool automatic) {
    scan();
    QVector<QPair<double, Song>> list;
    auto query = forms(title), singer = forms(artist);
    for (auto &song : songs) {
        auto names = forms(song.title);
        double a = similarity(query, names);
        if (a < .55 && !names.first().contains(query.first()))
            continue;
        double b = similarity(singer, forms(song.artist));
        if (!artist.isEmpty() && b < .35)
            continue;
        double timing = duration ? qMax(0., 1. - qAbs(duration / 1000. - song.duration) / 10.) : .5;
        double score = automatic ? a * .55 + b * .30 + timing * .15 : a * .7 + b * .3;
        if (!automatic || score >= .8295)
            list.append(qMakePair(score, song));
    }
    std::stable_sort(list.begin(), list.end(), [](auto &a, auto &b) { return a.first > b.first; });
    QVector<Song> result;
    for (auto &s : list) {
        result << s.second;
        if (result.size() == 30)
            break;
    }
    return result;
}
Json Catalog::status() {
    scan();
    return {{"provider", "qqmusic_cache"},
            {"directories", Array::fromStringList(dirs)},
            {"song_count", songs.size()},
            {"last_error", error},
            {"network_lyrics_enabled", false}};
}
