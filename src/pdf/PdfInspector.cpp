// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "pdf/PdfInspector.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QThreadPool>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <laminapdf/laminapdf.h>

namespace plumacode::pdf {

namespace {

QString str(const char* s)
{
    return s ? QString::fromUtf8(s) : QString();
}

QString yesNo(bool b)
{
    return b ? Inspector::tr("yes") : Inspector::tr("no");
}

QString bytes(qint64 n)
{
    if (n < 0) return Inspector::tr("unknown");
    if (n < 1024) return Inspector::tr("%1 bytes").arg(n);
    if (n < (qint64(1) << 20)) return Inspector::tr("%1 KB").arg(double(n) / 1024, 0, 'f', 1);
    return Inspector::tr("%1 MB").arg(double(n) / (1 << 20), 0, 'f', 1);
}

QTreeWidgetItem* row(QTreeWidgetItem* parent, const QString& key, const QString& value)
{
    auto* item = new QTreeWidgetItem(parent, {key, value});
    item->setToolTip(1, value);
    return item;
}

QTreeWidgetItem* row(QTreeWidget* tree, const QStringList& columns)
{
    auto* item = new QTreeWidgetItem(tree, columns);
    for (int i = 0; i < columns.size(); ++i) item->setToolTip(i, columns[i]);
    return item;
}

QString fontType(lp_font_type t)
{
    switch (t) {
    case LP_FONT_TYPE_TYPE1: return QStringLiteral("Type 1");
    case LP_FONT_TYPE_MMTYPE1: return QStringLiteral("Multiple Master");
    case LP_FONT_TYPE_TRUETYPE: return QStringLiteral("TrueType");
    case LP_FONT_TYPE_TYPE3: return QStringLiteral("Type 3");
    case LP_FONT_TYPE_TYPE0: return QStringLiteral("Type 0");
    case LP_FONT_TYPE_CID_TYPE0: return QStringLiteral("CID Type 0 (CFF)");
    case LP_FONT_TYPE_CID_TYPE2: return QStringLiteral("CID Type 2 (TrueType)");
    case LP_FONT_TYPE_OPENTYPE: return QStringLiteral("OpenType");
    default: return Inspector::tr("unknown");
    }
}

QString repairName(lp_repair_code c)
{
    switch (c) {
    case LP_REPAIR_XREF_REBUILT: return Inspector::tr("cross-reference rebuilt by scanning the file");
    case LP_REPAIR_XREF_DAMAGED: return Inspector::tr("cross-reference section or startxref unreadable");
    case LP_REPAIR_XREF_OFFSET: return Inspector::tr("cross-reference entry not pointing to its object");
    case LP_REPAIR_TRUNCATED: return Inspector::tr("end of the file missing");
    case LP_REPAIR_TRAILER_MISSING: return Inspector::tr("no trailer");
    case LP_REPAIR_OBJECT_MISSING: return Inspector::tr("reference to a missing object");
    case LP_REPAIR_OBJECT_DAMAGED: return Inspector::tr("object with broken syntax");
    case LP_REPAIR_STREAM_LENGTH: return Inspector::tr("stream /Length wrong or missing");
    case LP_REPAIR_OBJECT_STREAM: return Inspector::tr("object stream unreadable");
    case LP_REPAIR_PAGE_TREE: return Inspector::tr("page tree damaged");
    case LP_REPAIR_STREAM_DATA: return Inspector::tr("compressed stream data damaged");
    case LP_REPAIR_ENCRYPTION: return Inspector::tr("unusable encryption dictionary ignored");
    case LP_REPAIR_DUPLICATE_OBJECT: return Inspector::tr("object found more than once");
    }
    return QString::number(int(c));
}

QString problems(uint32_t bits)
{
    QStringList out;
    if (bits & LP_PROBLEM_CONTENT_SYNTAX) out << Inspector::tr("content syntax");
    if (bits & LP_PROBLEM_MISSING_RESOURCE) out << Inspector::tr("missing resource");
    if (bits & LP_PROBLEM_STREAM_DATA) out << Inspector::tr("damaged stream data");
    if (bits & LP_PROBLEM_MISSING_CONTENT) out << Inspector::tr("missing content stream");
    if (bits & LP_PROBLEM_IMAGE) out << Inspector::tr("image that cannot be decoded");
    if (bits & LP_PROBLEM_FONT) out << Inspector::tr("embedded font unreadable (substituted)");
    return out.isEmpty() ? Inspector::tr("none") : out.join(QStringLiteral(", "));
}

QString dropped(uint32_t bits)
{
    QStringList out;
    if (bits & LP_DROP_MESH_SIZE) out << Inspector::tr("mesh too large");
    if (bits & LP_DROP_SHADING_COUNT) out << Inspector::tr("too many shadings");
    if (bits & LP_DROP_DASH_COUNT) out << Inspector::tr("too many dashes");
    if (bits & LP_DROP_FORM_DEPTH) out << Inspector::tr("forms nested too deep");
    if (bits & LP_DROP_MASK_DEPTH) out << Inspector::tr("masks nested too deep");
    if (bits & LP_DROP_PATTERN_DEPTH) out << Inspector::tr("patterns nested too deep");
    if (bits & LP_DROP_GROUP_DEPTH) out << Inspector::tr("groups nested too deep");
    return out.isEmpty() ? Inspector::tr("none") : out.join(QStringLiteral(", "));
}

QString target(const lp_action& a, const Document& doc)
{
    switch (a.kind) {
    case LP_ACTION_GOTO: return a.page >= 0 ? Inspector::tr("page %1").arg(doc.pageLabel(a.page)) : QString();
    case LP_ACTION_URI: return str(a.uri);
    case LP_ACTION_REMOTE:
    case LP_ACTION_LAUNCH: return str(a.file);
    default: return str(a.name);
    }
}

}  // namespace

Inspector::Inspector(QWidget* parent) : QTabWidget(parent)
{
    setDocumentMode(true);
    setUsesScrollButtons(true);
    setElideMode(Qt::ElideRight);
    build();
}

Inspector::~Inspector()
{
    lp_layers_close(layers_);
}

QTreeWidget* Inspector::tree(const QStringList& headers)
{
    auto* t = new QTreeWidget(this);  // owned here also while not a tab
    t->hide();
    t->setHeaderLabels(headers);
    t->setHeaderHidden(headers.size() < 2);
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setAlternatingRowColors(true);
    t->header()->setSectionResizeMode(QHeaderView::Interactive);
    t->header()->setStretchLastSection(true);
    return t;
}

void Inspector::build()
{
    outline_ = tree({tr("Title")});
    outline_->setRootIsDecorated(true);
    connect(outline_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        Target t;
        t.page = item->data(0, Qt::UserRole).toInt();
        t.top = item->data(0, Qt::UserRole + 1).toDouble();
        t.uri = item->data(0, Qt::UserRole + 2).toString();
        emit navigate(t);
    });
    connect(outline_, &QTreeWidget::itemClicked, outline_, &QTreeWidget::itemActivated);
    info_ = tree({tr("Property"), tr("Value")});
    info_->setRootIsDecorated(true);
    fonts_ = tree({tr("Font"), tr("Type"), tr("Embedded"), tr("Subset"), tr("Encoding"), tr("Drawn With"), tr("First Page")});
    fonts_->setSortingEnabled(true);
    layerTree_ = tree({tr("Layer")});
    layerTree_->setRootIsDecorated(true);
    connect(layerTree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        const int layer = item->data(0, Qt::UserRole).toInt();
        if (!layers_ || layer < 0) return;
        lp_layers_set_visible(layers_, layer, item->checkState(0) == Qt::Checked);
        // A layer turned on can turn others off (radio-button groups): show their state.
        const QSignalBlocker block(layerTree_);
        for (QTreeWidgetItemIterator it(layerTree_); *it; ++it) {
            const int l = (*it)->data(0, Qt::UserRole).toInt();
            if (l < 0) continue;
            lp_layer info;
            lp_layer_init(&info);
            if (lp_layers_get(layers_, l, &info) == LP_OK) (*it)->setCheckState(0, info.visible ? Qt::Checked : Qt::Unchecked);
        }
        emit layersChanged();
    });
    annots_ = tree({tr("Type"), tr("Author"), tr("Contents"), tr("Modified"), tr("State")});
    connect(annots_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        emit navigate({item->data(0, Qt::UserRole).toInt(), qQNaN(), {}});
    });
    attachments_ = tree({tr("Name"), tr("Size"), tr("Type"), tr("Description"), tr("Modified")});
    connect(attachments_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (!doc_) return;
        lp_attachments* list = nullptr;
        if (lp_document_attachments(doc_->handle(), &list) != LP_OK) return;
        const int index = item->data(0, Qt::UserRole).toInt();
        const int64_t size = lp_attachments_data(list, index, nullptr, 0);
        if (size >= 0) {
            QByteArray data(qsizetype(size), '\0');
            lp_attachments_data(list, index, data.data(), size_t(data.size()));
            const QString where = QFileDialog::getSaveFileName(this, tr("Save Attachment"), item->text(0));
            if (!where.isEmpty()) {
                QSaveFile f(where);
                if (f.open(QIODevice::WriteOnly)) {
                    f.write(data);
                    f.commit();
                }
            }
        }
        lp_attachments_close(list);
    });
    signatures_ = tree({tr("Signature"), tr("Value")});
    signatures_->setRootIsDecorated(true);
    structure_ = tree({tr("Element"), tr("Role"), tr("Text"), tr("Page")});
    structure_->setRootIsDecorated(true);
    connect(structure_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const int page = item->data(0, Qt::UserRole).toInt();
        if (page >= 0) emit navigate({page, qQNaN(), {}});
    });
    fields_ = tree({tr("Field"), tr("Type"), tr("Value"), tr("Flags"), tr("Page")});
    connect(fields_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const int page = item->data(0, Qt::UserRole).toInt();
        if (page >= 0) emit navigate({page, item->data(0, Qt::UserRole + 1).toDouble(), {}});
    });

    // The page's text, as the engine extracts it.
    textTab_ = new QWidget(this);
    textTab_->hide();
    auto* textLayout = new QVBoxLayout(textTab_);
    textLayout->setContentsMargins(4, 4, 4, 4);
    auto* bar = new QHBoxLayout;
    textMode_ = new QComboBox;
    textMode_->addItems({tr("Markdown"), tr("JSON"), tr("Plain Text")});
    connect(textMode_, &QComboBox::currentIndexChanged, this, &Inspector::fillPageText);
    auto* openTextButton = new QPushButton(tr("Open in New Tab"));
    connect(openTextButton, &QPushButton::clicked, this, [this] {
        static const char* suffixes[] = {"md", "json", "txt"};
        emit openText(text_->toPlainText(), QString::fromLatin1(suffixes[std::clamp(textMode_->currentIndex(), 0, 2)]));
    });
    bar->addWidget(textMode_);
    bar->addStretch();
    bar->addWidget(openTextButton);
    textLayout->addLayout(bar);
    auto* note = new QLabel(tr("Extracted from the page as it is drawn: not the source it was made from. Tagged files give the best reading order."));
    note->setWordWrap(true);
    note->setForegroundRole(QPalette::PlaceholderText);
    textLayout->addWidget(note);
    text_ = new QPlainTextEdit;
    text_->setReadOnly(true);
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    textLayout->addWidget(text_);

    xmpTab_ = new QWidget(this);
    xmpTab_->hide();
    auto* xmpLayout = new QVBoxLayout(xmpTab_);
    xmpLayout->setContentsMargins(4, 4, 4, 4);
    auto* openXmp = new QPushButton(tr("Open in New Tab"));
    connect(openXmp, &QPushButton::clicked, this, [this] { emit openText(xmp_->toPlainText(), QStringLiteral("xml")); });
    auto* xmpBar = new QHBoxLayout;
    xmpBar->addStretch();
    xmpBar->addWidget(openXmp);
    xmpLayout->addLayout(xmpBar);
    xmp_ = new QPlainTextEdit;
    xmp_->setReadOnly(true);
    xmp_->setLineWrapMode(QPlainTextEdit::NoWrap);
    xmpLayout->addWidget(xmp_);

    all_ = {{outline_, tr("Outline")}, {info_, tr("Document")}, {fonts_, tr("Fonts")}, {layerTree_, tr("Layers")},
            {annots_, tr("Annotations")}, {attachments_, tr("Attachments")}, {signatures_, tr("Signatures")},
            {structure_, tr("Structure")}, {fields_, tr("Form")}, {textTab_, tr("Text")}, {xmpTab_, tr("XMP")}};
}

void Inspector::addTab(QWidget* w, const QString& title, bool show)
{
    if (show) QTabWidget::addTab(w, title);
    else w->hide();
}

QStringList Inspector::tabTitles() const
{
    QStringList out;
    for (int i = 0; i < count(); ++i) out << tabText(i);
    return out;
}

QStringList Inspector::rows(const QString& tab) const
{
    QStringList out;
    for (const auto& [w, title] : all_) {
        auto* t = qobject_cast<QTreeWidget*>(w);
        if (title != tab || !t) continue;
        for (QTreeWidgetItemIterator it(t); *it; ++it) {
            QStringList cells;
            for (int c = 0; c < t->columnCount(); ++c) cells << (*it)->text(c);
            out << cells.join(QStringLiteral(" | "));
        }
    }
    return out;
}

QString Inspector::pageText() const
{
    return text_->toPlainText();
}

void Inspector::setDocument(std::shared_ptr<Document> doc, const QString& path)
{
    ++generation_;
    const QString current = currentIndex() >= 0 ? tabText(currentIndex()) : QString();
    doc_ = std::move(doc);
    path_ = path;
    lp_layers_close(layers_);
    layers_ = nullptr;
    for (QTreeWidget* t : {outline_, info_, fonts_, layerTree_, annots_, attachments_, signatures_, structure_, fields_}) t->clear();
    text_->clear();
    xmp_->clear();
    pageGroup_ = nullptr;
    while (count()) {
        QWidget* w = widget(0);
        removeTab(0);
        w->setParent(this);  // still ours, out of the tabs
        w->hide();
    }
    if (!doc_) return;
    lp_document* d = doc_->handle();

    // Outline.
    lp_outline* outline = nullptr;
    int outlineCount = 0;
    if (lp_document_outline(d, &outline) == LP_OK) {
        outlineCount = lp_outline_count(outline);
        QList<QTreeWidgetItem*> items;
        for (int i = 0; i < outlineCount; ++i) {
            lp_outline_item o;
            lp_outline_item_init(&o);
            lp_outline_get(outline, i, &o);
            lp_action a;
            lp_action_init(&a);
            lp_outline_action(outline, i, &a);
            QTreeWidgetItem* parent = o.parent >= 0 && o.parent < items.size() ? items[o.parent] : nullptr;
            auto* item = parent ? new QTreeWidgetItem(parent, {str(o.title)}) : new QTreeWidgetItem(outline_, {str(o.title)});
            item->setToolTip(0, target(a, *doc_));
            item->setData(0, Qt::UserRole, a.kind == LP_ACTION_GOTO ? a.page : -1);
            item->setData(0, Qt::UserRole + 1, a.top);
            item->setData(0, Qt::UserRole + 2, a.kind == LP_ACTION_URI ? str(a.uri) : QString());
            QFont f = item->font(0);
            f.setBold(o.bold);
            f.setItalic(o.italic);
            item->setFont(0, f);
            item->setExpanded(o.open);
            items << item;
        }
        lp_outline_close(outline);
    }

    fillDocument();

    // Layers, as the document presents them.
    int layerCount = 0;
    if (lp_document_layers(d, &layers_) == LP_OK && (layerCount = lp_layers_count(layers_)) > 0) {
        const QSignalBlocker block(layerTree_);
        QList<QTreeWidgetItem*> stack;
        for (int r = 0; r < lp_layers_row_count(layers_); ++r) {
            lp_layer_row lr;
            lp_layer_row_init(&lr);
            lp_layers_get_row(layers_, r, &lr);
            while (stack.size() > lr.depth) stack.removeLast();
            QTreeWidgetItem* parent = stack.isEmpty() ? nullptr : stack.last();
            QString name = str(lr.label);
            lp_layer layer;
            lp_layer_init(&layer);
            if (lr.layer >= 0 && lp_layers_get(layers_, lr.layer, &layer) == LP_OK) name = str(layer.name);
            auto* item = parent ? new QTreeWidgetItem(parent, {name}) : new QTreeWidgetItem(layerTree_, {name});
            item->setData(0, Qt::UserRole, lr.layer);
            if (lr.layer >= 0) {
                item->setCheckState(0, layer.visible ? Qt::Checked : Qt::Unchecked);
                if (layer.locked) {
                    item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
                    item->setToolTip(0, tr("The document asks for this layer not to be changed"));
                }
            }
            item->setExpanded(true);
            stack << item;
        }
    }

    // Attachments.
    lp_attachments* attachments = nullptr;
    int attachmentCount = 0;
    if (lp_document_attachments(d, &attachments) == LP_OK) {
        attachmentCount = lp_attachments_count(attachments);
        for (int i = 0; i < attachmentCount; ++i) {
            lp_attachment a;
            lp_attachment_init(&a);
            lp_attachments_get(attachments, i, &a);
            QTreeWidgetItem* item = row(attachments_, {str(a.name), bytes(a.file_size), str(a.mime), str(a.description), str(a.modified)});
            item->setData(0, Qt::UserRole, i);
            item->setToolTip(0, tr("Double-click to save it"));
        }
        lp_attachments_close(attachments);
    }

    // Signatures and revisions: what the bytes say, not whether a certificate is to be trusted.
    lp_signatures* sigs = nullptr;
    int sigCount = 0;
    if (lp_document_signatures(d, &sigs) == LP_OK) {
        sigCount = lp_signatures_count(sigs);
        static const char* kinds[] = {QT_TR_NOOP("approval"), QT_TR_NOOP("certification"), QT_TR_NOOP("usage rights"), QT_TR_NOOP("time stamp")};
        for (int i = 0; i < sigCount; ++i) {
            lp_signature s;
            lp_signature_init(&s);
            lp_signatures_get(sigs, i, &s);
            const QString name = str(s.field_name).isEmpty() ? tr("Signature %1").arg(i + 1) : str(s.field_name);
            auto* item = new QTreeWidgetItem(signatures_, {name, str(s.signer)});
            row(item, tr("Kind"), tr(kinds[std::clamp(int(s.kind), 0, 3)]));
            row(item, tr("Signed"), yesNo(s.is_signed));
            row(item, tr("Time"), str(s.time));
            row(item, tr("Reason"), str(s.reason));
            row(item, tr("Location"), str(s.location));
            row(item, tr("Format"), str(s.sub_filter));
            row(item, tr("Revision signed"), s.revision >= 0 ? QString::number(s.revision + 1) : tr("none"));
            row(item, tr("Byte range covers that revision"), yesNo(s.covers_revision));
            const QString verdict = s.verdict == LP_SIGNATURE_UNCHANGED ? tr("nothing changed after it")
                                    : s.verdict == LP_SIGNATURE_CHANGED_ALLOWED ? tr("changed afterwards, as it allows")
                                                                               : tr("changed afterwards, beyond what it allows");
            row(item, tr("Later revisions"), verdict);
            row(item, tr("Note"), tr("The bytes are checked, not the certificate: this does not say the signature is valid."));
            item->setExpanded(true);
        }
        lp_signatures_close(sigs);
    }
    lp_revisions* revs = nullptr;
    int revCount = 0;
    if (lp_document_revisions(d, &revs) == LP_OK) {
        revCount = lp_revisions_count(revs);
        if (revCount > 1) {
            auto* group = new QTreeWidgetItem(signatures_, {tr("Revisions"), QString::number(revCount)});
            for (int i = 0; i < revCount; ++i) {
                lp_revision r;
                lp_revision_init(&r);
                lp_revisions_get(revs, i, &r);
                row(group, tr("Revision %1").arg(i + 1),
                    tr("bytes 0–%1 · %2 objects written, %3 freed").arg(qulonglong(r.length)).arg(r.objects).arg(r.freed));
            }
            group->setExpanded(true);
        }
        lp_revisions_close(revs);
    }

    // The structure tree of a tagged document.
    lp_structure* st = nullptr;
    int structCount = 0;
    if (lp_document_structure(d, &st) == LP_OK) {
        structCount = lp_structure_count(st);
        QList<QTreeWidgetItem*> items;
        for (int i = 0; i < structCount && i < 20000; ++i) {
            lp_struct_element e;
            lp_struct_element_init(&e);
            lp_structure_get(st, i, &e);
            QString text = str(e.actual_text);
            if (text.isEmpty()) text = str(e.alt);
            if (text.isEmpty()) text = str(e.title);
            const QStringList cols{str(e.type), str(e.role), text, e.page >= 0 ? doc_->pageLabel(e.page) : QString()};
            QTreeWidgetItem* parent = e.parent >= 0 && e.parent < items.size() ? items[e.parent] : nullptr;
            auto* item = parent ? new QTreeWidgetItem(parent, cols) : new QTreeWidgetItem(structure_, cols);
            item->setData(0, Qt::UserRole, e.page);
            if (!str(e.lang).isEmpty()) item->setToolTip(0, tr("Language: %1").arg(str(e.lang)));
            items << item;
        }
        lp_structure_close(st);
    }

    // Form fields.
    lp_form* form = nullptr;
    int fieldCount = 0;
    if (lp_document_form(d, &form) == LP_OK) {
        fieldCount = lp_form_count(form);
        static const char* types[] = {"?", QT_TR_NOOP("text"), QT_TR_NOOP("check box"), QT_TR_NOOP("radio"), QT_TR_NOOP("button"),
                                      QT_TR_NOOP("combo box"), QT_TR_NOOP("list"), QT_TR_NOOP("signature")};
        for (int i = 0; i < fieldCount; ++i) {
            lp_field f;
            lp_field_init(&f);
            lp_form_get(form, i, &f);
            QStringList flags;
            if (f.flags & LP_FIELD_READ_ONLY) flags << tr("read-only");
            if (f.flags & LP_FIELD_REQUIRED) flags << tr("required");
            if (f.has_calculation) flags << tr("calculated by a script");
            if (f.has_scripts) flags << tr("scripts");
            lp_field_widget w;
            lp_field_widget_init(&w);
            const bool placed = f.widget_count > 0 && lp_form_widget(form, i, 0, &w) == LP_OK && w.page >= 0;
            QTreeWidgetItem* item = row(fields_, {str(f.name), tr(types[std::clamp(int(f.type), 0, 7)]), str(f.value),
                                                  flags.join(QStringLiteral(", ")), placed ? doc_->pageLabel(w.page) : QString()});
            item->setData(0, Qt::UserRole, placed ? w.page : -1);
            item->setData(0, Qt::UserRole + 1, placed ? w.y1 : qQNaN());
        }
        lp_form_close(form);
    }

    // XMP.
    const size_t xmpLength = lp_document_xmp(d, nullptr, 0);
    if (xmpLength) {
        QByteArray buf(qsizetype(xmpLength) + 1, '\0');
        lp_document_xmp(d, buf.data(), size_t(buf.size()));
        xmp_->setPlainText(QString::fromUtf8(buf.constData(), qsizetype(xmpLength)));
    }

    addTab(outline_, tr("Outline"), outlineCount > 0);
    addTab(info_, tr("Document"), true);
    addTab(fonts_, tr("Fonts"), true);
    addTab(layerTree_, tr("Layers"), layerCount > 0);
    addTab(annots_, tr("Annotations"), true);
    addTab(attachments_, tr("Attachments"), attachmentCount > 0);
    addTab(signatures_, tr("Signatures"), sigCount > 0 || revCount > 1);
    addTab(structure_, tr("Structure"), structCount > 0);
    addTab(fields_, tr("Form"), fieldCount > 0);
    addTab(textTab_, tr("Text"), true);
    addTab(xmpTab_, tr("XMP"), xmpLength > 0);
    for (int i = 0; i < count(); ++i)
        if (tabText(i) == current) setCurrentIndex(i);

    for (QTreeWidget* t : {outline_, info_, attachments_, signatures_, structure_, fields_})
        for (int c = 0; c + 1 < t->columnCount(); ++c) t->resizeColumnToContents(c);
    loadFonts();
    setPage(std::clamp(page_, 0, std::max(0, doc_->pageCount() - 1)));
}

void Inspector::fillDocument()
{
    lp_document* d = doc_->handle();
    lp_document_info info;
    lp_document_info_init(&info);
    lp_document_get_info(d, &info);
    auto* file = new QTreeWidgetItem(info_, {tr("File")});
    const QFileInfo fi(path_);
    row(file, tr("Name"), fi.fileName());
    if (fi.exists()) row(file, tr("Size"), bytes(fi.size()));
    row(file, tr("PDF version"), info.pdf_version > 0 ? QString::number(info.pdf_version, 'f', 1) : tr("not stated"));
    row(file, tr("Pages"), QString::number(info.page_count));
    char fp[65] = {};
    if (lp_document_fingerprint(d, fp) == LP_OK) row(file, tr("Fingerprint"), QString::fromLatin1(fp));
    row(file, tr("Encrypted"), yesNo(info.encrypted));
    if (info.encrypted) row(file, tr("Permissions (/P)"), QStringLiteral("0x%1").arg(quint32(info.permissions), 8, 16, QLatin1Char('0')));
    file->setExpanded(true);

    // Damage worked around.
    auto* repairs = new QTreeWidgetItem(info_, {tr("Repairs"), info.repaired ? tr("cross-reference rebuilt") : QString()});
    std::vector<lp_repair> list(32);
    const int n = std::min(32, lp_document_repairs(d, list.data(), 32));
    for (int i = 0; i < n; ++i) row(repairs, repairName(list[size_t(i)].code), QString::number(list[size_t(i)].count));
    if (n == 0) repairs->setText(1, tr("none found"));
    repairs->setExpanded(n > 0);

    auto* meta = new QTreeWidgetItem(info_, {tr("Information")});
    for (const char* key : {"Title", "Author", "Subject", "Keywords", "Creator", "Producer", "CreationDate", "ModDate", "Trapped"}) {
        char buf[1024];
        if (lp_document_metadata(d, key, buf, sizeof buf)) row(meta, QString::fromLatin1(key), QString::fromUtf8(buf));
    }
    meta->setExpanded(true);

    lp_viewer_prefs prefs;
    lp_viewer_prefs_init(&prefs);
    lp_document_viewer_prefs(d, &prefs);
    auto* view = new QTreeWidgetItem(info_, {tr("Viewer preferences")});
    static const char* layouts[] = {QT_TR_NOOP("not stated"), QT_TR_NOOP("single page"), QT_TR_NOOP("one column"),
                                    QT_TR_NOOP("two columns, odd left"), QT_TR_NOOP("two columns, odd right"),
                                    QT_TR_NOOP("two pages, odd left"), QT_TR_NOOP("two pages, odd right")};
    row(view, tr("Page layout"), tr(layouts[std::clamp(prefs.page_layout, 0, 6)]));
    row(view, tr("Right to left"), yesNo(prefs.right_to_left));
    row(view, tr("Show title"), yesNo(prefs.display_title));

    lp_form_info form;
    lp_form_info_init(&form);
    if (lp_document_form_info(d, &form) == LP_OK) {
        auto* f = new QTreeWidgetItem(info_, {tr("Form and scripts")});
        static const char* xfa[] = {QT_TR_NOOP("none"), QT_TR_NOOP("hybrid (shown through its AcroForm)"), QT_TR_NOOP("XFA only (not shown)")};
        row(f, tr("Fields"), QString::number(form.field_count));
        row(f, tr("XFA"), tr(xfa[std::clamp(form.xfa, 0, 2)]));
        row(f, tr("Calculated fields"), yesNo(form.has_calculations));
        row(f, tr("Field scripts"), yesNo(form.has_scripts));
        row(f, tr("Other JavaScript"), yesNo(form.has_document_scripts));
        if (form.has_calculations || form.has_scripts || form.has_document_scripts)
            row(f, tr("Note"), tr("Scripts are not run: computed values may be stale."));
    }
    row(new QTreeWidgetItem(info_, {tr("Engine")}), QStringLiteral("LaminaPDF"), Document::engineVersion());
    pageGroup_ = new QTreeWidgetItem(info_, {tr("This page")});
    pageGroup_->setExpanded(true);
}

void Inspector::setPage(int page)
{
    if (!doc_) return;
    page_ = page;
    ++generation_;
    fillPage();
    fillPageText();
    loadAnnotations();
}

void Inspector::fillPage()
{
    if (!pageGroup_) return;
    qDeleteAll(pageGroup_->takeChildren());
    pageGroup_->setText(0, tr("Page %1").arg(doc_->pageLabel(page_)));
    const PageBox& b = doc_->box(page_);
    row(pageGroup_, tr("Number"), tr("%1 of %2").arg(page_ + 1).arg(doc_->pageCount()));
    row(pageGroup_, tr("Box (crop or media)"), QStringLiteral("%1 %2 %3 %4").arg(b.x0).arg(b.y0).arg(b.x1).arg(b.y1));
    row(pageGroup_, tr("Size"), tr("%1 × %2 pt (%3 × %4 mm)").arg(b.x1 - b.x0, 0, 'f', 1).arg(b.y1 - b.y0, 0, 'f', 1)
                                    .arg((b.x1 - b.x0) * 25.4 / 72, 0, 'f', 0).arg((b.y1 - b.y0) * 25.4 / 72, 0, 'f', 0));
    row(pageGroup_, tr("Rotation"), tr("%1°").arg(b.rotate));
    if (const auto p = doc_->page(page_)) {
        row(pageGroup_, tr("Problems"), problems(lp_page_problems(p->page)));
        row(pageGroup_, tr("Left out by limits"), dropped(lp_page_dropped(p->page)));
        const int images = lp_page_image_count(p->page);
        auto* imgs = row(pageGroup_, tr("Images"), QString::number(images));
        for (int i = 0; i < images && i < 200; ++i) {
            lp_page_image im;
            lp_page_image_init(&im);
            lp_page_get_image(p->page, i, &im);
            row(imgs, tr("Image %1").arg(i + 1),
                tr("%1 × %2 px%3, at %4, %5 – %6, %7 pt").arg(im.width).arg(im.height).arg(im.stencil ? tr(" (stencil mask)") : QString())
                    .arg(im.x0, 0, 'f', 1).arg(im.y0, 0, 'f', 1).arg(im.x1, 0, 'f', 1).arg(im.y1, 0, 'f', 1));
        }
    }
}

void Inspector::fillPageText()
{
    if (!doc_) return;
    const auto p = doc_->page(page_);
    if (!p || !p->text) {
        text_->setPlainText(tr("(no text on this page)"));
        return;
    }
    QByteArray buf;
    auto take = [&](auto fn) {
        const size_t n = fn(nullptr, 0);
        buf.resize(qsizetype(n) + 1);
        fn(buf.data(), size_t(buf.size()));
        buf.resize(qsizetype(n));
    };
    switch (textMode_->currentIndex()) {
    case 1: take([&](char* b, size_t c) { return lp_text_json(p->text, b, c); }); break;
    case 2: take([&](char* b, size_t c) { return lp_text_plain(p->text, 0, lp_text_count(p->text), b, c); }); break;
    default: take([&](char* b, size_t c) { return lp_text_markdown(p->text, 0, b, c); }); break;
    }
    text_->setPlainText(QString::fromUtf8(buf));
}

void Inspector::loadFonts()
{
    // Every page's resources are read: on a worker, the list filled when it is there.
    std::shared_ptr<Document> doc = doc_;
    QPointer<Inspector> self(this);
    const int generation = generation_;
    fonts_->setSortingEnabled(false);
    QThreadPool::globalInstance()->start([doc, self, generation] {
        lp_fonts* fonts = nullptr;
        if (lp_document_fonts(doc->handle(), nullptr, &fonts) != LP_OK) return;
        struct Row {
            QStringList cols;
            bool substituted, missing;
        };
        QList<Row> rows;
        for (int i = 0; i < lp_fonts_count(fonts); ++i) {
            lp_font f;
            lp_font_init(&f);
            lp_fonts_get(fonts, i, &f);
            QString name = str(f.name);
            if (name.isEmpty()) name = tr("(unnamed)");
            rows.append({{name, fontType(f.type), yesNo(f.embedded), yesNo(f.subset), str(f.encoding), str(f.substitute),
                          f.page >= 0 ? doc->pageLabel(f.page) : tr("form")},
                         !f.embedded, !f.embedded && !f.substitute_available});
        }
        lp_fonts_close(fonts);
        QMetaObject::invokeMethod(qApp, [self, generation, rows, doc] {
            if (!self || self->doc_ != doc) return;
            (void)generation;
            for (const Row& r : rows) {
                QTreeWidgetItem* item = row(self->fonts_, r.cols);
                if (r.substituted) {
                    // What developers look for: a font the file does not carry.
                    const QColor warn = r.missing ? QColor(220, 60, 60) : QColor(220, 150, 0);
                    for (int c = 0; c < item->columnCount(); ++c) item->setForeground(c, warn);
                    item->setToolTip(0, r.missing ? tr("Not embedded, and no substitute: its text is not drawn")
                                                  : tr("Not embedded: drawn with %1").arg(r.cols[5]));
                }
            }
            self->fonts_->setSortingEnabled(true);
            self->fonts_->sortByColumn(2, Qt::AscendingOrder);  // the substituted ones first
            for (int c = 0; c + 1 < self->fonts_->columnCount(); ++c) self->fonts_->resizeColumnToContents(c);
        }, Qt::QueuedConnection);
    });
}

void Inspector::loadAnnotations()
{
    annots_->clear();
    const auto p = doc_->page(page_);
    if (!p) return;
    lp_annots* annots = nullptr;
    if (lp_page_annots(p->page, &annots) != LP_OK) return;
    for (int i = 0; i < lp_annots_count(annots); ++i) {
        lp_annot a;
        lp_annot_init(&a);
        lp_annots_get(annots, i, &a);
        if (QByteArrayView(a.type) == "Popup") continue;
        QTreeWidgetItem* item = row(annots_, {str(a.type), str(a.author), str(a.contents), str(a.modified), str(a.state)});
        item->setData(0, Qt::UserRole, page_);
        if (a.has_file) item->setToolTip(0, tr("Attached file: %1 (%2)").arg(str(a.file_name), bytes(a.file_size)));
    }
    lp_annots_close(annots);
    for (int c = 0; c + 1 < annots_->columnCount(); ++c) annots_->resizeColumnToContents(c);
    annots_->setToolTip(tr("Annotations on page %1").arg(doc_->pageLabel(page_)));
}

}  // namespace plumacode::pdf
