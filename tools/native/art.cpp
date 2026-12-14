#include "art.h"
#include <QImageReader>
#include <QPainter>
#include <zlib.h>
namespace {
QImage fit(QImage src, int w, int h) {
    auto scaled = src.scaled(w, h, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    return scaled.copy((scaled.width() - w) / 2, (scaled.height() - h) / 2, w, h);
}
struct Bucket {
    double count = 0, r = 0, g = 0, b = 0;
    void add(QColor c, double w) {
        count += w;
        r += w * c.red();
        g += w * c.green();
        b += w * c.blue();
    }
};
void colors(const QImage &image, int &dominant, int &accent) {
    Bucket neutral, bins[512];
    for (int i = 0; i < 216 * 216; i += 7) {
        auto c = image.pixelColor(i % 216, i / 216);
        if (c.alpha() < 128)
            continue;
        neutral.add(c, 1);
        int r = c.red(), g = c.green(), b = c.blue();
        int hi = qMax(r, qMax(g, b)), lo = qMin(r, qMin(g, b));
        if (hi >= 45 && hi - lo >= 20)
            bins[(r >> 5) * 64 + (g >> 5) * 8 + (b >> 5)].add(c, .3 + (hi - lo) / double(hi));
    }
    if (!neutral.count)
        return;
    auto best = *std::max_element(bins, bins + 512, [](auto a, auto b) { return a.count < b.count; });
    if (!best.count)
        best = neutral;
    int r = qRound(best.r / best.count), g = qRound(best.g / best.count), b = qRound(best.b / best.count);
    dominant = qRgb(r, g, b) & 0xffffff;
    for (int i = 0; i <= 12; ++i) {
        auto lighten = [&](int c) { return qRound(255 - (255 - c) * (.6 - i * .05)); };
        int x = lighten(r), y = lighten(g), z = lighten(b);
        accent = qRgb(x, y, z) & 0xffffff;
        if (.2126 * x + .7152 * y + .0722 * z >= 175)
            break;
    }
}
QByteArray rgb565(QImage image) {
    auto rgb = image.convertToFormat(QImage::Format_RGB16);
    return QByteArray((const char *)rgb.constBits(), int(rgb.sizeInBytes()));
}
} // namespace
void Artwork::load(QByteArray bytes, bool coverOnly) {
    *this = {};
    if (bytes.isEmpty() || bytes.size() > 4194304)
        return;
    QBuffer input(&bytes);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input);
    auto dim = reader.size();
    if (!dim.isValid() || dim.width() > 4096 || dim.height() > 4096 || dim.width() * dim.height() > 16000000)
        return;
    if (dim.width() > 768 || dim.height() > 768)
        reader.setScaledSize(dim.scaled(768, 768, Qt::KeepAspectRatio));
    reader.setAutoTransform(true);
    auto src = reader.read();
    if (src.isNull())
        return;
    auto square = fit(src, 216, 216);
    QImage cover(216, 216, QImage::Format_RGB32);
    cover.fill(QColor(16, 26, 33));
    QPainter(&cover).drawImage(0, 0, square);
    data = rgb565(cover);
    if (coverOnly) {
        id = sha(data);
        return;
    }
    // Older firmware still expects the blurred background and color hints.
    colors(square, dominant, accent);
    auto bg = fit(src, 320, 113).convertToFormat(QImage::Format_RGB32);
    // Three box passes approximate a Gaussian with sigma 9.
    for (int pass = 0; pass < 6; ++pass) {
        QImage dest(bg.size(), bg.format());
        for (int y = 0; y < bg.height(); ++y)
            for (int x = 0; x < bg.width(); ++x) {
                int r = 0, g = 0, b = 0;
                for (int d = -8; d <= 8; ++d) {
                    auto c = bg.pixel(qBound(0, x + (pass % 2 ? d : 0), 319),
                                      qBound(0, y + (pass % 2 ? 0 : d), 112));
                    r += qRed(c);
                    g += qGreen(c);
                    b += qBlue(c);
                }
                dest.setPixel(x, y, qRgb(r / 17, g / 17, b / 17));
            }
        bg = dest;
    }
    QPainter p(&bg);
    p.fillRect(bg.rect(), QColor(16, 26, 33, 186));
    p.end();
    data += rgb565(bg);
    id = sha(data + QByteArray((char *)&accent, 4) + QByteArray((char *)&dominant, 4));
}
void Artwork::publish(Link &port, QString track) {
    if (data.isEmpty()) {
        port.request("art_clear", {{"track_id", track}});
        return;
    }
    auto begin = port.request("art_begin", {{"track_id", track},
                               {"id", id},
                               {"bytes", data.size()},
                               {"crc", double(crc32(0, (const Bytef *)data.constData(), data.size()))},
                               {"accent", accent},
                               {"dominant", dominant}});
    if (begin["bulk"] == "BLK1") {
        port.sendBlocks(data, 0, data.size());
    } else {
        for (int i = 0; i < data.size(); i += 12288)
            port.request("art_chunk",
                         {{"track_id", track}, {"offset", i}, {"data", QString(data.mid(i, 12288).toBase64())}});
    }
    if (port.request("art_commit", {{"track_id", track}})["artwork_id"] != id)
        throw QString("封面未确认");
}
