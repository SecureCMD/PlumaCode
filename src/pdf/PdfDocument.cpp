// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "pdf/PdfDocument.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMutex>
#include <QStandardPaths>

#include <laminapdf/laminapdf.h>

namespace plumacode::pdf {

namespace {

constexpr int kKeptPages = 6;

QMutex& pagesMutex()
{
    static QMutex mutex;
    return mutex;
}

}  // namespace

QSizeF PageBox::shownSize() const
{
    const double w = x1 - x0, h = y1 - y0;
    return rotate % 180 ? QSizeF(h, w) : QSizeF(w, h);
}

QPointF PageBox::toPageUnits(QPointF shown) const
{
    const double w = x1 - x0, h = y1 - y0;
    const double u = shown.x(), v = shown.y();
    // (a, b): the unrotated page from its top-left corner, y down.
    double a = u, b = v;
    switch (rotate) {
    case 90: a = v; b = h - u; break;
    case 180: a = w - u; b = h - v; break;
    case 270: a = w - v; b = u; break;
    default: break;
    }
    return {x0 + a, y1 - b};
}

QPointF PageBox::toShown(QPointF pageUnits) const
{
    const double w = x1 - x0, h = y1 - y0;
    const double a = pageUnits.x() - x0, b = y1 - pageUnits.y();
    switch (rotate) {
    case 90: return {h - b, a};
    case 180: return {w - a, h - b};
    case 270: return {b, w - a};
    default: return {a, b};
    }
}

QString lastError()
{
    return QString::fromUtf8(lp_error_message());
}

QString Document::engineVersion()
{
    return QString::fromLatin1(lp_version_string());
}

QString Document::fontFolder()
{
    static const QString folder = [] {
        // Versioned: a newer set of fonts goes beside the old one.
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/pdf-fonts-2.1.5");
        if (!QDir().mkpath(dir)) return QString();
        QDirIterator it(QStringLiteral(":/pdf-fonts"));
        while (it.hasNext()) {
            const QString source = it.next();
            const QString target = dir + u'/' + it.fileName();
            if (QFileInfo(target).size() == QFileInfo(source).size()) continue;
            QFile::remove(target);
            if (!QFile::copy(source, target)) return QString();
            QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
        }
        return dir;
    }();
    return folder;
}

lp_context* context()
{
    static lp_context* ctx = [] {
        const QByteArray fonts = QDir::toNativeSeparators(Document::fontFolder()).toUtf8();
        lp_context_options options;
        lp_context_options_init(&options);
        options.font_dir = fonts.isEmpty() ? nullptr : fonts.constData();
        options.cache_budget = size_t(256) << 20;
        lp_context* c = nullptr;
        if (lp_context_create(&options, &c) != LP_OK) return static_cast<lp_context*>(nullptr);
        return c;  // for the whole process: its documents keep it alive
    }();
    return ctx;
}

Document::Page::~Page()
{
    lp_links_close(links);
    lp_text_close(text);
    lp_page_close(page);
}

Document::~Document()
{
    loaded_.clear();
    lp_document_close(doc_);
}

std::shared_ptr<Document> Document::finish(lp_document* doc)
{
    std::shared_ptr<Document> d(new Document);
    d->doc_ = doc;
    lp_document_complete_pages(doc);
    lp_document_info info;
    lp_document_info_init(&info);
    lp_document_get_info(doc, &info);
    for (int i = 0; i < info.page_count; ++i) {
        lp_page_box box;
        lp_page_box_init(&box);
        PageBox b;
        if (lp_document_page_box(doc, i, &box) == LP_OK) b = {box.x0, box.y0, box.x1, box.y1, box.rotate};
        if (b.x1 <= b.x0 || b.y1 <= b.y0) b = {0, 0, 612, 792, 0};  // a page without a usable box: Letter
        d->pages_.append(b);
    }
    return d;
}

std::shared_ptr<Document> Document::openFile(const QString& path, const QString& password, QString* error, bool* needsPassword)
{
    if (needsPassword) *needsPassword = false;
    lp_context* ctx = context();
    if (!ctx) {
        if (error) *error = QCoreApplication::translate("PdfView", "The PDF engine could not start.");
        return nullptr;
    }
    lp_document* doc = nullptr;
    const QByteArray pw = password.toUtf8();
    const QByteArray file = path.toUtf8();  // UTF-8 on every system, as the engine takes paths
    const lp_status status = lp_document_open_file(ctx, file.constData(), password.isEmpty() ? nullptr : pw.constData(), &doc);
    if (status != LP_OK) {
        if (needsPassword) *needsPassword = status == LP_ERR_PASSWORD;
        if (error) *error = lastError();
        return nullptr;
    }
    return finish(doc);
}

std::shared_ptr<Document> Document::openBytes(const QByteArray& bytes, const QString& password, QString* error, bool* needsPassword)
{
    if (needsPassword) *needsPassword = false;
    lp_context* ctx = context();
    if (!ctx) {
        if (error) *error = QCoreApplication::translate("PdfView", "The PDF engine could not start.");
        return nullptr;
    }
    // The engine reads the bytes in place until it releases them.
    auto* held = new QByteArray(bytes);
    lp_document* doc = nullptr;
    const QByteArray pw = password.toUtf8();
    const lp_status status = lp_document_open_memory(
        ctx, held->constData(), size_t(held->size()), password.isEmpty() ? nullptr : pw.constData(),
        [](void* user) { delete static_cast<QByteArray*>(user); }, held, &doc);
    if (status != LP_OK) {
        // The engine has already released the bytes (it does on failure too).
        if (needsPassword) *needsPassword = status == LP_ERR_PASSWORD;
        if (error) *error = lastError();
        return nullptr;
    }
    return finish(doc);
}

QString Document::pageLabel(int page) const
{
    char buf[128];
    const size_t n = lp_document_page_label(doc_, page, buf, sizeof buf);
    return n ? QString::fromUtf8(buf) : QString::number(page + 1);
}

int Document::pageFromLabel(const QString& label) const
{
    const int byLabel = lp_document_page_from_label(doc_, label.toUtf8().constData());
    if (byLabel >= 0) return byLabel;
    bool ok = false;
    const int n = label.toInt(&ok);
    return ok && n >= 1 && n <= pageCount() ? n - 1 : -1;
}

bool Document::fileChanged() const
{
    const lp_file_state state = lp_document_file_state(doc_);
    return state == LP_FILE_CHANGED || state == LP_FILE_MISSING;
}

bool Document::repaired() const
{
    lp_document_info info;
    lp_document_info_init(&info);
    lp_document_get_info(doc_, &info);
    return info.repaired;
}

std::shared_ptr<Document::Page> Document::page(int index) const
{
    if (index < 0 || index >= pageCount()) return nullptr;
    QMutexLocker lock(&pagesMutex());
    for (qsizetype i = 0; i < loaded_.size(); ++i) {
        if (loaded_[i].first != index) continue;
        auto hit = loaded_[i];
        loaded_.removeAt(i);
        loaded_.prepend(hit);
        return hit.second;
    }
    lock.unlock();
    auto p = std::make_shared<Page>();
    if (lp_page_load(doc_, index, nullptr, &p->page) != LP_OK) return nullptr;
    lp_page_text(p->page, &p->text);
    lp_page_links(p->page, &p->links);
    lock.relock();
    loaded_.prepend({index, p});
    while (loaded_.size() > kKeptPages) loaded_.removeLast();
    return p;
}

}  // namespace plumacode::pdf
