// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QTabWidget>

#include <memory>

#include "pdf/PdfDocument.h"

class QComboBox;
class QPlainTextEdit;
class QTreeWidget;
class QTreeWidgetItem;
struct lp_layers;

namespace plumacode::pdf {

// PDF-01: what a developer wants to know about a PDF, beside its pages: the outline; the document
// (version, pages, encryption, damage repaired, metadata, form scripts, and the page's box,
// problems and images); the fonts (embedded, subset, and the substituted ones marked); layers to
// show and hide; the page's annotations; attachments; signatures and revisions; the structure
// tree; form fields; the page's text as Markdown, JSON or plain text; and the XMP packet. Tabs
// a document has nothing for are left out (layers only when it has layers, and so on).
class Inspector : public QTabWidget {
    Q_OBJECT

public:
    explicit Inspector(QWidget* parent = nullptr);
    ~Inspector() override;

    void setDocument(std::shared_ptr<Document> doc, const QString& path);
    void setPage(int page);
    lp_layers* layers() const { return layers_; }

    // Tests: the tab titles shown, and a tab's rows as text.
    QStringList tabTitles() const;
    QStringList rows(const QString& tab) const;
    QString pageText() const;

signals:
    void navigate(const plumacode::pdf::Target& target);
    void layersChanged();
    // "Open in New Tab": text the editor shows in a new document of type `suffix`.
    void openText(const QString& text, const QString& suffix);

private:
    void build();
    void fillDocument();
    void fillPage();
    void fillPageText();
    void loadFonts();
    void loadAnnotations();
    QTreeWidget* tree(const QStringList& headers);
    void addTab(QWidget* w, const QString& title, bool show);

    std::shared_ptr<Document> doc_;
    QString path_;
    int page_ = 0;
    lp_layers* layers_ = nullptr;
    int generation_ = 0;  // results of an older document or page are dropped
    QTreeWidget* outline_ = nullptr;
    QTreeWidget* info_ = nullptr;
    QTreeWidgetItem* pageGroup_ = nullptr;
    QTreeWidget* fonts_ = nullptr;
    QTreeWidget* layerTree_ = nullptr;
    QTreeWidget* annots_ = nullptr;
    QTreeWidget* attachments_ = nullptr;
    QTreeWidget* signatures_ = nullptr;
    QTreeWidget* structure_ = nullptr;
    QTreeWidget* fields_ = nullptr;
    QWidget* textTab_ = nullptr;
    QComboBox* textMode_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    QWidget* xmpTab_ = nullptr;
    QPlainTextEdit* xmp_ = nullptr;
    QList<std::pair<QWidget*, QString>> all_;  // every tab, in order
};

}  // namespace plumacode::pdf
