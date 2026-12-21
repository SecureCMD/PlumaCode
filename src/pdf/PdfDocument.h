// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QList>
#include <QtNumeric>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <memory>
#include <optional>

struct lp_context;
struct lp_document;
struct lp_page;
struct lp_text;
struct lp_links;

namespace plumacode::pdf {

// PDF-01: a PDF opened with LaminaPDF. The engine's context is one for the process (its font
// cache shared by every document), with the Liberation fonts as substitutes for those a file
// names but does not embed. A document may be used from any thread (the engine's rule).

// A page's geometry: its crop box in page units (1/72 inch, y up) and its rotation.
struct PageBox {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int rotate = 0;  // 0, 90, 180 or 270, clockwise
    // The size the page is shown at, in points: the box turned by its rotation.
    QSizeF shownSize() const;
    // A point of the page as shown (points from its top-left corner, y down) in PDF user space
    // (page units, y up), undoing the rotation and adding the crop box's origin; and back.
    QPointF toPageUnits(QPointF shown) const;
    QPointF toShown(QPointF pageUnits) const;
};

// Where a link or an outline item goes.
struct Target {
    int page = -1;          // 0-based, -1 when it goes elsewhere
    double top = qQNaN();   // page units, NaN: the page's top
    QString uri;            // a web address, or another file
};

class Document {
public:
    ~Document();
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    // Nullptr with `error` when the file is not a PDF the engine reads. A password-protected
    // file says so in `needsPassword`.
    static std::shared_ptr<Document> openFile(const QString& path, const QString& password, QString* error,
                                              bool* needsPassword = nullptr);
    static std::shared_ptr<Document> openBytes(const QByteArray& bytes, const QString& password, QString* error,
                                               bool* needsPassword = nullptr);

    lp_document* handle() const { return doc_; }
    int pageCount() const { return pages_.size(); }
    const PageBox& box(int page) const { return pages_[page]; }
    // "iv", "A-3"…: the label the file gives the page, else its number.
    QString pageLabel(int page) const;
    int pageFromLabel(const QString& label) const;
    // The file as it was opened changed or went away (a file opened by path).
    bool fileChanged() const;
    bool repaired() const;

    // A page loaded once (text and links included), kept for the next calls: the last few
    // are kept. Nullptr if it cannot be read.
    struct Page {
        lp_page* page = nullptr;
        lp_text* text = nullptr;
        lp_links* links = nullptr;
        ~Page();
    };
    std::shared_ptr<Page> page(int index) const;

    // The engine's version, "0.5.0".
    static QString engineVersion();
    // The folder of substitute fonts, written on first use (empty if it could not be).
    static QString fontFolder();

private:
    Document() = default;
    static std::shared_ptr<Document> finish(lp_document* doc);
    lp_document* doc_ = nullptr;
    QList<PageBox> pages_;
    mutable QList<std::pair<int, std::shared_ptr<Page>>> loaded_;  // most recent first
};

lp_context* context();

// Text of the engine's last error on this thread.
QString lastError();

}  // namespace plumacode::pdf
