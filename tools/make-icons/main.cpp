// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// make-icons: renders resources/icons/plumacode.svg into the files each system needs.
//
//   make-icons SVG OUTDIR
//
// Writes OUTDIR/hicolor/<n>x<n>/apps/plumacode.png (Linux), OUTDIR/plumacode.ico (Windows:
// 16–256 px, PNG-compressed entries) and OUTDIR/plumacode.iconset (macOS; iconutil turns it
// into plumacode.icns). Run through scripts/make-icons.sh, which commits nothing by itself.

#include <QBuffer>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include <cstdio>

namespace {

QImage render(QSvgRenderer &svg, int size)
{
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    svg.render(&painter, QRectF(0, 0, size, size));
    return image;
}

QByteArray png(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

bool save(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
        std::fprintf(stderr, "Cannot write %s\n", qPrintable(path));
        return false;
    }
    return true;
}

// ICO with PNG entries (Windows Vista and later read them at every size).
QByteArray ico(QSvgRenderer &svg, const QList<int> &sizes)
{
    QList<QByteArray> images;
    for (int size : sizes)
        images.append(png(render(svg, size)));

    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint16(0) << quint16(1) << quint16(images.size());
    quint32 offset = 6 + 16 * images.size();
    for (int i = 0; i < images.size(); ++i) {
        const int size = sizes[i];
        stream << quint8(size >= 256 ? 0 : size) << quint8(size >= 256 ? 0 : size)
               << quint8(0) << quint8(0) << quint16(1) << quint16(32)
               << quint32(images[i].size()) << offset;
        offset += images[i].size();
    }
    for (const QByteArray &image : images)
        stream.writeRawData(image.constData(), image.size());
    return out;
}

} // namespace

int main(int argc, char *argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    if (argc != 3) {
        std::fprintf(stderr, "Usage: make-icons SVG OUTDIR\n");
        return 2;
    }
    QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));
    if (!svg.isValid()) {
        std::fprintf(stderr, "Cannot read %s\n", argv[1]);
        return 1;
    }
    const QString out = QString::fromLocal8Bit(argv[2]);

    bool ok = true;
    for (int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
        ok &= save(QStringLiteral("%1/hicolor/%2x%2/apps/plumacode.png").arg(out).arg(size),
                   png(render(svg, size)));
    }
    ok &= save(out + QStringLiteral("/plumacode.ico"), ico(svg, {16, 20, 24, 32, 40, 48, 64, 256}));
    for (int size : {16, 32, 128, 256, 512}) {
        ok &= save(QStringLiteral("%1/plumacode.iconset/icon_%2x%2.png").arg(out).arg(size),
                   png(render(svg, size)));
        ok &= save(QStringLiteral("%1/plumacode.iconset/icon_%2x%2@2x.png").arg(out).arg(size),
                   png(render(svg, size * 2)));
    }
    return ok ? 0 : 1;
}
