#include "link.h"
static void check(bool value, const char *test) {
    if (!value)
        qFatal("failed: %s", test);
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    auto path = tmp.filePath("example_qm.qrc");
    auto save = [](QString p, QByteArray bytes) {
        QFile f(p);
        check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "write fixture");
    };
    try {
        check(normalizeUrl("192.168.1.2:88") == "ws://192.168.1.2:88/ws", "address");
        auto bytes = frame({{"type", "hello"}, {"seq", 1}});
        check(unframe(bytes)["seq"] == 1, "LYR1");
        bytes[13] = 'X';
        bool rejected = false;
        try {
            unframe(bytes);
        } catch (QString) {
            rejected = true;
        }
        check(rejected, "CRC");
        // Fixed vector produced by the pre-migration QRC encoder.
        save(path, QByteArray::fromHex("4ecdae735f886d4e4c1687688f1eb407f32da1d1ab8d31a54e391e44d20988a45562b"
                                       "7ec00c05a9849bb92802b51a644"));
        save(tmp.filePath("example_qmts.qrc"), "[00:01.22]翻译\n[00:01.30]忽略");
        auto rows = songLyrics(path);
        auto line = rows.at(0).toObject();
        check(line["text"] == "月光" && line["translation"] == "翻译" && line["words"].toArray().size() == 2,
              "QRC+LRC");
        check(projectLyrics(rows, "both")["bilingual"].toBool(), "bilingual");
        check(projectLyrics(rows, "chinese")["lines"].toArray().at(0).toObject()["words"].toArray().isEmpty(),
              "translation");
        save(path, "[offset:-500]\n[00:01.1][00:02.234]test");
        check(decodeLyrics(path).at(1).toObject()["time_ms"].toInt() == 1734, "offset");
    } catch (QString e) {
        qFatal("%s", qPrintable(e));
    }
}
