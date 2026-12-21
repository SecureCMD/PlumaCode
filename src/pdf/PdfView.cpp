// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "pdf/PdfView.h"

#include <QApplication>
#include <QComboBox>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QShortcut>
#include <QSplitter>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <laminapdf/laminapdf.h>

#include "pdf/PdfInspector.h"

namespace plumacode::pdf {

namespace {

constexpr int kWatchMs = 1000;   // how often a file on disk is looked at
constexpr int kSettleMs = 300;   // unchanged this long before it is opened again (a build writes in place)
constexpr int kMaxRetries = 20;  // opening it again while it reads as damaged
#ifdef Q_OS_WIN
constexpr bool kReadWhole = true;
#else
constexpr bool kReadWhole = false;
#endif

QToolButton* button(const QString& text, const QString& tip, QWidget* parent, bool checkable = false)
{
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setAutoRaise(true);
    b->setCheckable(checkable);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

}  // namespace

bool View::canShow(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("pdf") || suffix == QLatin1String("ai");
}

View::View(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    toolbar_ = new QWidget(this);
    auto* bar = new QHBoxLayout(toolbar_);
    bar->setContentsMargins(6, 2, 6, 2);
    bar->setSpacing(4);
    sideButton_ = button(tr("Panel"), tr("Show or hide the side panel"), toolbar_, true);
    sideButton_->setChecked(true);
    pageField_ = new QLineEdit(toolbar_);
    pageField_->setFixedWidth(56);
    pageField_->setAlignment(Qt::AlignRight);
    pageField_->setToolTip(tr("Page (a number or the page's label); Enter goes there"));
    pageField_->setAccessibleName(tr("Page"));
    pageCount_ = new QLabel(toolbar_);
    auto* zoomOut = button(QStringLiteral("-"), tr("Zoom out (Cmd/Ctrl -)"), toolbar_);
    zoomField_ = new QComboBox(toolbar_);
    zoomField_->setEditable(true);
    zoomField_->setInsertPolicy(QComboBox::NoInsert);
    zoomField_->addItems({tr("Fit Width"), tr("Fit Page"), QStringLiteral("50%"), QStringLiteral("75%"), QStringLiteral("100%"),
                          QStringLiteral("125%"), QStringLiteral("150%"), QStringLiteral("200%"), QStringLiteral("400%"), QStringLiteral("800%")});
    zoomField_->setMinimumContentsLength(8);
    zoomField_->setAccessibleName(tr("Zoom"));
    auto* zoomIn = button(QStringLiteral("+"), tr("Zoom in (Cmd/Ctrl +)"), toolbar_);
    findField_ = new QLineEdit(toolbar_);
    findField_->setPlaceholderText(tr("Find in the document"));
    findField_->setClearButtonEnabled(true);
    findField_->setMinimumWidth(160);
    findField_->setAccessibleName(tr("Find"));
    auto* findPrev = button(QStringLiteral("<"), tr("Previous match (Shift+Enter)"), toolbar_);
    auto* findNextButton = button(QStringLiteral(">"), tr("Next match (Enter)"), toolbar_);
    findCount_ = new QLabel(toolbar_);
    nightButton_ = button(tr("Night"), tr("Night pages: dark page, light text"), toolbar_, true);
    overlayButton_ = button(tr("Tiles"), tr("Rendering overlay: the tiles by state, and the renderer's figures"), toolbar_, true);
    bar->addWidget(sideButton_);
    bar->addSpacing(6);
    bar->addWidget(pageField_);
    bar->addWidget(pageCount_);
    bar->addSpacing(10);
    bar->addWidget(zoomOut);
    bar->addWidget(zoomField_);
    bar->addWidget(zoomIn);
    bar->addStretch();
    bar->addWidget(findField_);
    bar->addWidget(findPrev);
    bar->addWidget(findNextButton);
    bar->addWidget(findCount_);
    bar->addSpacing(10);
    bar->addWidget(nightButton_);
    bar->addWidget(overlayButton_);
    layout->addWidget(toolbar_);

    // A password, asked in place.
    passwordBar_ = new QWidget(this);
    auto* pw = new QHBoxLayout(passwordBar_);
    pw->setContentsMargins(8, 6, 8, 6);
    pw->addWidget(new QLabel(tr("This PDF is protected with a password:"), passwordBar_));
    password_ = new QLineEdit(passwordBar_);
    password_->setEchoMode(QLineEdit::Password);
    password_->setAccessibleName(tr("Password"));
    auto* unlock = new QToolButton(passwordBar_);
    unlock->setText(tr("Open"));
    pw->addWidget(password_, 1);
    pw->addWidget(unlock);
    passwordBar_->hide();
    layout->addWidget(passwordBar_);
    message_ = new QLabel(this);
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->hide();
    layout->addWidget(message_);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    canvas_ = new Canvas(splitter_);
    inspector_ = new Inspector(splitter_);
    splitter_->addWidget(canvas_);
    splitter_->addWidget(inspector_);
    splitter_->setStretchFactor(0, 3);
    splitter_->setStretchFactor(1, 1);
    splitter_->setCollapsible(0, false);
    splitter_->setSizes({700, 320});
    layout->addWidget(splitter_, 1);
    setFocusProxy(canvas_);

    connect(sideButton_, &QToolButton::toggled, this, &View::setInspectorVisible);
    connect(pageField_, &QLineEdit::returnPressed, this, [this] {
        const auto& doc = canvas_->document();
        if (!doc) return;
        const int page = doc->pageFromLabel(pageField_->text().trimmed());
        if (page >= 0) canvas_->goToPage(page);
        updatePageField();
        canvas_->setFocus();
    });
    connect(zoomOut, &QToolButton::clicked, canvas_, [this] { canvas_->zoomBy(0.8); });
    connect(zoomIn, &QToolButton::clicked, canvas_, [this] { canvas_->zoomBy(1.25); });
    connect(zoomField_, &QComboBox::activated, this, [this](int index) {
        if (index == 0) canvas_->setFit(Canvas::Fit::Width);
        else if (index == 1) canvas_->setFit(Canvas::Fit::Page);
        else canvas_->setZoom(zoomField_->itemText(index).chopped(1).toDouble() / 100);
        canvas_->setFocus();
    });
    connect(zoomField_->lineEdit(), &QLineEdit::returnPressed, this, [this] {
        QString t = zoomField_->currentText().trimmed();
        if (t.endsWith(u'%')) t.chop(1);
        bool ok = false;
        const double z = t.toDouble(&ok);
        if (ok && z > 0) canvas_->setZoom(z / 100);
        updateZoomField();
        canvas_->setFocus();
    });
    connect(findField_, &QLineEdit::textChanged, this, [this](const QString& text) { find(text); });
    connect(findField_, &QLineEdit::returnPressed, this, [this] {
        findNext(QApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    connect(findPrev, &QToolButton::clicked, this, [this] { findNext(true); });
    connect(findNextButton, &QToolButton::clicked, this, [this] { findNext(false); });
    connect(nightButton_, &QToolButton::toggled, canvas_, &Canvas::setNight);
    connect(overlayButton_, &QToolButton::toggled, canvas_, &Canvas::setOverlay);
    connect(unlock, &QToolButton::clicked, this, [this] { open(false); });
    connect(password_, &QLineEdit::returnPressed, this, [this] { open(false); });

    connect(canvas_, &Canvas::pageChanged, this, [this](int page) {
        updatePageField();
        inspector_->setPage(page);
        emit viewChanged();
    });
    connect(canvas_, &Canvas::zoomChanged, this, [this] {
        updateZoomField();
        emit viewChanged();
    });
    connect(canvas_, &Canvas::pointerMoved, this, &View::viewChanged);
    connect(canvas_, &Canvas::externalLink, this, [this](const QString& uri) {
        if (!confirmOpen(uri)) return;
        const QUrl url = QUrl::fromUserInput(uri, QFileInfo(path_).absolutePath());
        QDesktopServices::openUrl(url);
    });
    connect(inspector_, &Inspector::navigate, this, [this](const Target& t) {
        if (t.page >= 0) canvas_->goTo(t);
        else if (!t.uri.isEmpty() && confirmOpen(t.uri)) QDesktopServices::openUrl(QUrl::fromUserInput(t.uri));
    });
    connect(inspector_, &Inspector::layersChanged, this, [this] { canvas_->setLayers(inspector_->layers()); });
    connect(inspector_, &Inspector::openText, this, &View::openText);

    // Escape in the find field: back to the pages.
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), findField_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, this, [this] {
        findField_->clear();
        canvas_->setFocus();
    });
    auto* findKey = new QShortcut(QKeySequence::Find, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(findKey, &QShortcut::activated, this, &View::focusFind);
    auto* nextKey = new QShortcut(QKeySequence::FindNext, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(nextKey, &QShortcut::activated, this, [this] { findNext(false); });
    auto* prevKey = new QShortcut(QKeySequence::FindPrevious, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(prevKey, &QShortcut::activated, this, [this] { findNext(true); });

    watch_ = new QTimer(this);
    watch_->setInterval(kWatchMs);
    connect(watch_, &QTimer::timeout, this, &View::checkFile);
    settle_ = new QTimer(this);
    settle_->setSingleShot(true);
    settle_->setInterval(kSettleMs);
    connect(settle_, &QTimer::timeout, this, &View::checkFile);
}

View::~View()
{
    if (searchCancel_) *searchCancel_ = true;
    // The renderer's threads stop before the inspector goes: they read its layers. Quietly: the
    // tab around this view is being destroyed, and must not hear of the page changing.
    blockSignals(true);
    canvas_->blockSignals(true);
    canvas_->clear();
}

bool View::confirmOpen(const QString& uri)
{
    return QMessageBox::question(this, tr("Open Link"), tr("Open %1?").arg(uri)) == QMessageBox::Yes;
}

void View::setColors(const QColor& background, const QColor&)
{
    canvas_->setBackground(background.lightness() > 128 ? background.darker(115) : background.lighter(130));
}

QWidget* View::canvasViewport() const
{
    return canvas_->viewport();
}

void View::setInspectorVisible(bool visible)
{
    inspector_->setVisible(visible);
    sideButton_->setChecked(visible);
}

bool View::inspectorVisible() const
{
    return !inspector_->isHidden();
}

void View::setFile(const QString& path)
{
    const bool same = fromFile_ && path == path_ && canvas_->document();
    path_ = path;
    bytes_.clear();
    fromFile_ = true;
    retries_ = 0;
    const QFileInfo fi(path);
    seenSize_ = fi.size();
    seenTime_ = fi.lastModified().toMSecsSinceEpoch();
    open(same);
    watch_->start();
}

void View::setData(const QByteArray& bytes, const QString& name)
{
    const bool same = !fromFile_ && name == path_ && canvas_->document();
    watch_->stop();
    path_ = name;
    bytes_ = bytes;
    fromFile_ = false;
    open(same);
}

void View::setWaiting()
{
    watch_->stop();
    canvas_->clear();
    showError(tr("Reading the file…"));
}

void View::clear()
{
    watch_->stop();
    settle_->stop();
    if (searchCancel_) *searchCancel_ = true;
    canvas_->clear();
    inspector_->setDocument(nullptr, {});
    path_.clear();
    bytes_.clear();
}

void View::showError(const QString& message)
{
    message_->setText(message);
    message_->setVisible(!message.isEmpty());
    splitter_->setVisible(message.isEmpty() || canvas_->document());
}

void View::open(bool keepPlace)
{
    QString error;
    bool needsPassword = false;
    const QString password = passwordBar_->isVisible() ? password_->text() : QString();
    std::shared_ptr<Document> doc;
    if (fromFile_ && kReadWhole) {
        // Windows: a file the engine keeps open cannot be written by others (a LaTeX build
        // rewriting it), so it is read whole and closed.
        QFile f(path_);
        const QFileInfo fi(path_);
        openedSize_ = fi.size();
        openedTime_ = fi.lastModified().toMSecsSinceEpoch();
        if (f.open(QIODevice::ReadOnly)) doc = Document::openBytes(f.readAll(), password, &error, &needsPassword);
        else error = f.errorString();
    } else {
        doc = fromFile_ ? Document::openFile(path_, password, &error, &needsPassword)
                        : Document::openBytes(bytes_, password, &error, &needsPassword);
    }
    if (!doc) {
        if (needsPassword) {
            passwordBar_->show();
            password_->setFocus();
            if (!password.isEmpty()) password_->selectAll();
            showError(password.isEmpty() ? QString() : tr("That password does not open it."));
            return;
        }
        // A file being written: try again when it settles, the old pages still shown.
        if (keepPlace && fromFile_ && retries_ < kMaxRetries) {
            ++retries_;
            settle_->start();
            return;
        }
        error_ = error;
        canvas_->clear();
        inspector_->setDocument(nullptr, {});
        showError(tr("This PDF cannot be shown: %1").arg(error));
        emit viewChanged();
        return;
    }
    // A reload that reads as damaged is likely a file half written: wait for the rest.
    if (keepPlace && fromFile_ && doc->repaired() && canvas_->document() && !canvas_->document()->repaired() && retries_ < kMaxRetries) {
        ++retries_;
        settle_->start();
        return;
    }
    retries_ = 0;
    passwordBar_->hide();
    show(std::move(doc), keepPlace);
}

void View::show(std::shared_ptr<Document> doc, bool keepPlace)
{
    error_.clear();
    showError({});
    canvas_->setDocument(doc, keepPlace);
    inspector_->setDocument(doc, path_);
    inspector_->setPage(canvas_->currentPage());
    canvas_->setLayers(inspector_->layers());
    pageCount_->setText(tr("of %1").arg(doc->pageCount()));
    updatePageField();
    updateZoomField();
    if (!searched_.isEmpty()) runSearch();
    emit viewChanged();
}

void View::checkFile()
{
    if (!fromFile_ || path_.isEmpty()) return;
    const QFileInfo fi(path_);
    if (!fi.exists()) return;  // deleted, or being replaced: wait
    const qint64 size = fi.size(), time = fi.lastModified().toMSecsSinceEpoch();
    if (size != seenSize_ || time != seenTime_) {
        // Still changing: look again once it has been still for a while.
        seenSize_ = size;
        seenTime_ = time;
        settle_->start();
        return;
    }
    const auto& doc = canvas_->document();
    if (settle_->isActive()) return;
    // A file read whole is not the engine's to watch: its size and time say it changed.
    const bool changed = kReadWhole ? (size != openedSize_ || time != openedTime_) : (doc && doc->fileChanged());
    if (!doc || changed || retries_ > 0) open(doc != nullptr);
}

void View::updatePageField()
{
    const auto& doc = canvas_->document();
    if (!doc || pageField_->hasFocus()) return;
    pageField_->setText(doc->pageLabel(canvas_->currentPage()));
}

void View::updateZoomField()
{
    if (zoomField_->lineEdit()->hasFocus()) return;
    switch (canvas_->fit()) {
    case Canvas::Fit::Width: zoomField_->setEditText(tr("Fit Width")); break;
    case Canvas::Fit::Page: zoomField_->setEditText(tr("Fit Page")); break;
    default: zoomField_->setEditText(QStringLiteral("%1%").arg(qRound(canvas_->zoom() * 100))); break;
    }
}

QString View::summary() const
{
    const auto& doc = canvas_->document();
    if (!doc) return error_.isEmpty() ? QString() : tr("Not shown");
    QString text = tr("Page %1 of %2").arg(canvas_->currentPage() + 1).arg(doc->pageCount());
    const QString label = doc->pageLabel(canvas_->currentPage());
    if (label != QString::number(canvas_->currentPage() + 1)) text += tr(" (%1)").arg(label);
    text += tr(" · %1%").arg(qRound(canvas_->zoom() * 100));
    if (canvas_->pointerPage() >= 0) text += QStringLiteral(" · ") + canvas_->pointerText();
    return text;
}

void View::focusFind()
{
    findField_->setFocus();
    findField_->selectAll();
}

void View::find(const QString& text)
{
    if (findField_->text() != text) {
        const QSignalBlocker block(findField_);
        findField_->setText(text);
    }
    searched_ = text;
    runSearch();
}

void View::runSearch()
{
    if (searchCancel_) *searchCancel_ = true;
    hits_.clear();
    currentHit_ = -1;
    canvas_->setHits({}, -1);
    findCount_->clear();
    const auto doc = canvas_->document();
    if (searched_.isEmpty() || !doc) return;
    // Every page, on a worker; the hits come in as they are found.
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    searchCancel_ = cancel;
    QPointer<View> self(this);
    const QByteArray query = searched_.toUtf8();
    const int from = canvas_->currentPage();
    QThreadPool::globalInstance()->start([doc, cancel, self, query, from] {
        struct Found {
            QList<Canvas::Hit> hits;
            std::shared_ptr<std::atomic<bool>> cancel;
        } found{{}, cancel};
        lp_cancel* token = nullptr;
        lp_cancel_create(&token);
        lp_document_search(doc->handle(), query.constData(), nullptr, 0, -1,
                           [](void* user, int page, int index, int count) {
                               auto* f = static_cast<Found*>(user);
                               f->hits.append({page, index, count});
                               return (*f->cancel || f->hits.size() >= 10000) ? 1 : 0;
                           },
                           &found, token);
        lp_cancel_destroy(token);
        if (*cancel) return;
        QMetaObject::invokeMethod(qApp, [self, hits = found.hits, cancel, from] {
            if (!self || *cancel) return;
            self->hits_ = hits;
            self->currentHit_ = -1;
            for (int i = 0; i < hits.size(); ++i)
                if (hits[i].page >= from) {
                    self->currentHit_ = i;
                    break;
                }
            if (self->currentHit_ < 0 && !hits.isEmpty()) self->currentHit_ = 0;
            self->canvas_->setHits(hits, self->currentHit_);
            if (self->currentHit_ >= 0) self->canvas_->showHit(hits[self->currentHit_]);
            self->findCount_->setText(hits.isEmpty() ? tr("No matches")
                                                     : tr("%1 of %2").arg(self->currentHit_ + 1).arg(hits.size()));
        }, Qt::QueuedConnection);
    });
}

void View::findNext(bool backwards)
{
    if (hits_.isEmpty()) return;
    currentHit_ = (currentHit_ + (backwards ? hits_.size() - 1 : 1)) % hits_.size();
    canvas_->setHits(hits_, currentHit_);
    canvas_->showHit(hits_[currentHit_]);
    findCount_->setText(tr("%1 of %2").arg(currentHit_ + 1).arg(hits_.size()));
}

}  // namespace plumacode::pdf
