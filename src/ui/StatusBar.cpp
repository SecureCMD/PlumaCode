// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/StatusBar.h"

#include "app/ResourceUsage.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QToolButton>

#include "editor/EditorView.h"
#include "remote/Connection.h"
#include "remote/RemotePath.h"
#include "ui/DocumentTab.h"
#include "ui/HexEditor.h"
#include "ui/ImagePreview.h"
#include "pdf/PdfView.h"
#include "ui/HexView.h"

using plumacode::Encoding;
using plumacode::LineEnding;

namespace {

constexpr Encoding kEncodings[] = {Encoding::Utf8, Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE,
                                   Encoding::Latin1};
constexpr LineEnding kLineEndings[] = {LineEnding::LF, LineEnding::CRLF, LineEnding::CR};

QString lineEndingLabel(LineEnding ending) {
    switch (ending) {
    case LineEnding::LF: return QObject::tr("LF (Unix, macOS)");
    case LineEnding::CRLF: return QObject::tr("CRLF (Windows)");
    case LineEnding::CR: return QObject::tr("CR (classic Mac OS)");
    }
    return {};
}

}  // namespace

StatusBar::StatusBar(QWidget* parent) : QStatusBar(parent) {
    setSizeGripEnabled(false);
    // The fields look like plain text, as in other editors, with a hint of a button on hover.
    setStyleSheet(QStringLiteral(
        "QToolButton { border: none; border-radius: 3px; padding: 1px 8px; background: transparent; }"
        "QToolButton:hover, QToolButton:pressed { background: palette(midlight); }"
        "QToolButton::menu-indicator { image: none; width: 0px; }"
        "QLabel { padding: 0px 6px; }"));
    buildMenus();
    // The server goes first, at the left (as in VS Code).
    connectionMenu_ = new QMenu(this);
    connection_ = new QToolButton(this);
    connection_->setAutoRaise(true);
    connection_->setPopupMode(QToolButton::InstantPopup);
    connection_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connection_->setMenu(connectionMenu_);
    connection_->setFocusPolicy(Qt::NoFocus);
    connection_->setAccessibleDescription(tr("Server"));
    connection_->hide();
    addWidget(connection_);
    connect(connectionMenu_, &QMenu::aboutToShow, this, [this] {
        connectionMenu_->clear();
        if (!server_) return;
        using State = plumacode::remote::Connection::State;
        QAction* reconnect = connectionMenu_->addAction(tr("Reconnect"), server_.data(), &plumacode::remote::Connection::open);
        reconnect->setEnabled(server_->state() != State::Connected);
        QAction* disconnect = connectionMenu_->addAction(tr("Disconnect"), server_.data(), &plumacode::remote::Connection::close);
        disconnect->setEnabled(server_->state() != State::Disconnected);
    });
    // GT-05: the branch, after the server (as in VS Code).
    branch_ = new QToolButton(this);
    branch_->setAutoRaise(true);
    branch_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    branch_->setFocusPolicy(Qt::NoFocus);
    branch_->setAccessibleDescription(tr("Git branch"));
    branch_->hide();
    addWidget(branch_);
    connect(branch_, &QToolButton::clicked, this, &StatusBar::branchClicked);
    resources_ = new QToolButton(this);
    resources_->setObjectName(QStringLiteral("resourceUsage"));
    resources_->setAutoRaise(true);
    resources_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    resources_->setFocusPolicy(Qt::NoFocus);
    resources_->setAccessibleDescription(tr("CPU and memory PlumaCode uses"));
    resources_->setToolTip(tr("CPU and memory PlumaCode uses. Click for the Resource Monitor."));
    resources_->hide();
    addPermanentWidget(resources_);
    connect(resources_, &QToolButton::clicked, this, &StatusBar::resourceUsageClicked);
    connect(plumacode::ResourceSampler::instance(), &plumacode::ResourceSampler::sampled, this, &StatusBar::updateResourceUsage);
    position_ = new QLabel(this);
    addWidget(position_);
    position_->setAccessibleDescription(tr("Caret position"));
    // MA-01: the result of the selected expression, beside the position.
    math_ = new QToolButton(this);
    math_->setAutoRaise(true);
    math_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    math_->setFocusPolicy(Qt::NoFocus);
    math_->setAccessibleDescription(tr("Result of the selected expression"));
    math_->setContextMenuPolicy(Qt::CustomContextMenu);
    math_->hide();
    addWidget(math_);
    connect(math_, &QToolButton::clicked, this, [this] {
        if (mathResult_.isEmpty()) return;
        QApplication::clipboard()->setText(mathResult_);
        showMessage(tr("Copied %1").arg(mathResult_), 3000);
    });
    connect(math_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        using plumacode::math::Output;
        QMenu menu(this);
        menu.addAction(tr("Copy"), math_, &QToolButton::click);
        menu.addSeparator();
        auto* group = new QActionGroup(&menu);
        const std::pair<Output, QString> outputs[] = {
            {Output::Decimal, tr("Decimal")}, {Output::Hexadecimal, tr("Hexadecimal")}, {Output::Binary, tr("Binary")}};
        for (const auto& [output, name] : outputs) {
            QAction* a = menu.addAction(name, this, [this, output] { setMathOutput(output); });
            a->setCheckable(true);
            a->setChecked(mathOutput_ == output);
            group->addAction(a);
        }
        menu.exec(math_->mapToGlobal(at));
    });
    // GT-45: who changed the caret's line, first at the right, before the position (as VS Code).
    blame_ = new QToolButton(this);
    blame_->setAutoRaise(true);
    blame_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    blame_->setFocusPolicy(Qt::NoFocus);
    blame_->setAccessibleDescription(tr("Who changed this line"));
    blame_->hide();
    addPermanentWidget(blame_);
    connect(blame_, &QToolButton::clicked, this, &StatusBar::blameClicked);
    // MD-02: the Markdown document's mode; a click switches it, as Cmd/Ctrl+E does.
    markdownMode_ = new QToolButton(this);
    markdownMode_->setAutoRaise(true);
    markdownMode_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    markdownMode_->setFocusPolicy(Qt::NoFocus);
    markdownMode_->setToolTip(tr("Switch between the live preview and the source"));
    markdownMode_->setAccessibleDescription(tr("Markdown view"));
    markdownMode_->hide();
    addPermanentWidget(markdownMode_);
    connect(markdownMode_, &QToolButton::clicked, this, &StatusBar::markdownModeToggleRequested);
    // LV-01: which view a text document is in, two halves of one control; the other one a click
    // away. The checked half in the selection's colours, in every theme.
    viewSwitch_ = new QWidget(this);
    viewSwitch_->setObjectName(QStringLiteral("viewSwitch"));
    viewSwitch_->setAccessibleName(tr("View"));
    auto* switchLayout = new QHBoxLayout(viewSwitch_);
    switchLayout->setContentsMargins(0, 1, 0, 1);
    switchLayout->setSpacing(0);
    auto half = [this, switchLayout](const QString& name, const QString& text, const QString& tip, bool large) {
        auto* button = new QToolButton(viewSwitch_);
        button->setObjectName(name);
        button->setText(text);
        button->setToolTip(tip);
        button->setCheckable(true);
        button->setAutoRaise(true);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setFocusPolicy(Qt::NoFocus);
        switchLayout->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, button, large] {
            // The click only asks: the check follows the view the document ends up in.
            button->setChecked(!button->isChecked());
            emit viewSwitchRequested(large);
        });
        return button;
    };
    editorView_ = half(QStringLiteral("viewSwitchEditor"), tr("Editor"), tr("The code editor: everything works, but very long lines or huge files are slow"), false);
    largeView_ = half(QStringLiteral("viewSwitchLarge"), tr("Large File"),
                      tr("The large file view: any size and any line length stay fast; no folding, git marks or multiple carets"), true);
    viewSwitch_->setStyleSheet(QStringLiteral(
        "QWidget#viewSwitch { border: 1px solid palette(mid); border-radius: 3px; }"
        "QToolButton { border: none; border-radius: 0px; padding: 0px 7px; background: transparent; }"
        "QToolButton:checked { background: palette(highlight); color: palette(highlighted-text); }"));
    viewSwitch_->setAttribute(Qt::WA_StyledBackground);
    viewSwitch_->hide();
    addPermanentWidget(viewSwitch_);
    // NF-07: screen readers say what each field is, not only "UTF-8" or "LF".
    indentation_ = addField(indentationMenu_, tr("Indentation"));
    encoding_ = addField(encodingMenu_, tr("Encoding"));
    lineEnding_ = addField(lineEndingMenu_, tr("Line Endings"));
    language_ = addField(languageMenu_, tr("Syntax"));
}

void StatusBar::setBranch(const QString& text, const QString& toolTip) {
    branch_->setText(text);
    branch_->setToolTip(toolTip);
    branch_->setVisible(!text.isEmpty());
}

void StatusBar::setBlame(const QString& text, const QString& toolTip) {
    // Long names or templates are cut, not let push the other fields away.
    blame_->setText(blame_->fontMetrics().elidedText(text, Qt::ElideRight, blame_->fontMetrics().averageCharWidth() * 60));
    blame_->setProperty("fullText", text);
    blame_->setToolTip(toolTip);
    blame_->setVisible(!text.isEmpty());
}

QString StatusBar::blameText() const { return blame_->isVisible() ? blame_->property("fullText").toString() : QString(); }

QString StatusBar::branchText() const { return branch_->isVisible() ? branch_->text() : QString(); }

QToolButton* StatusBar::addField(QMenu* menu, const QString& description) {
    auto* button = new QToolButton(this);
    button->setAccessibleDescription(description);
    button->setAutoRaise(true);
    button->setPopupMode(QToolButton::InstantPopup);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setMenu(menu);
    button->setFocusPolicy(Qt::NoFocus);
    addPermanentWidget(button);
    return button;
}

void StatusBar::setDocument(DocumentTab* tab) {
    for (const QMetaObject::Connection& c : connections_) disconnect(c);
    connections_.clear();
    tab_ = tab;
    if (tab) {
        connections_ << connect(tab, &DocumentTab::caretMoved, this, &StatusBar::updatePosition)
                     << connect(tab, &DocumentTab::formatChanged, this, &StatusBar::updateFormat)
                     << connect(tab, &DocumentTab::documentReplaced, this, &StatusBar::updateFormat);
    }
    updatePosition();
    updateFormat();
}

void StatusBar::setConnection(plumacode::remote::Connection* connection) {
    if (connection == server_) return;
    disconnect(serverConnection_);
    server_ = connection;
    if (connection) serverConnection_ = connect(connection, &plumacode::remote::Connection::stateChanged, this, &StatusBar::updateConnection);
    updateConnection();
}

QString StatusBar::connectionText() const {
    if (!server_) return {};
    using State = plumacode::remote::Connection::State;
    const QString host = plumacode::remote::displayName(server_->destination());
    switch (server_->state()) {
    case State::Connected: return host;
    case State::Connecting: return server_->reconnecting() ? tr("%1: reconnecting…").arg(host) : tr("%1: connecting…").arg(host);
    case State::Disconnected: break;
    }
    return tr("%1: disconnected").arg(host);
}

void StatusBar::updateConnection() {
    connection_->setVisible(server_ != nullptr);
    connection_->setText(connectionText());
    connection_->setToolTip(server_ && !server_->error().isEmpty() ? server_->error() : QString());
}

void StatusBar::updatePosition() {
    position_->setText(positionText());
    updateMath();
}

void StatusBar::setMath(bool on, plumacode::math::Decimal decimal) {
    mathOn_ = on;
    mathDecimal_ = decimal;
    updateMath();
}

void StatusBar::setMathOutput(plumacode::math::Output output) {
    mathOutput_ = output;
    updateMath();
}

QString StatusBar::mathText() const {
    return math_->isHidden() ? QString() : math_->text();
}

void StatusBar::updateMath() {
    namespace math = plumacode::math;
    mathResult_.clear();
    // A few thousand characters at most: this runs on every move of the selection.
    const QStringList pieces = mathOn_ && tab_ ? tab_->selectedTextPieces(4096) : QStringList();
    const QString expression = math::selectionExpression(pieces);
    const math::Result result = expression.isEmpty() ? math::Result{0, 1} : math::evaluate(expression, mathDecimal_);
    if (result.ok()) {
        const QString shown = math::format(result, mathOutput_, mathDecimal_);
        // A number alone is its own result: nothing to say.
        if (shown != expression.trimmed()) mathResult_ = shown;
    }
    math_->setVisible(!mathResult_.isEmpty());
    math_->setText(mathResult_.isEmpty() ? QString() : QStringLiteral("= ") + mathResult_);
    math_->setToolTip(mathResult_.isEmpty() ? QString() : tr("%1 = %2 — click to copy it; right-click for hexadecimal or binary").arg(expression, mathResult_));
}

void StatusBar::updateFormat() {
    for (QWidget* w : {static_cast<QWidget*>(indentation_), static_cast<QWidget*>(encoding_),
                       static_cast<QWidget*>(lineEnding_), static_cast<QWidget*>(language_)})
        w->setVisible(tab_ != nullptr);
    if (!tab_) {
        markdownMode_->hide();
        viewSwitch_->hide();
        return;
    }
    const bool hex = tab_->isHexView();  // HX-09: bytes, without encoding or line endings
    const bool image = tab_->isImagePreview();  // IM-01: neither, nor indentation
    indentation_->setVisible(!tab_->isMarkdownView() && !hex && !image);  // the Markdown view indents lists itself
    encoding_->setVisible(!hex && !image);
    lineEnding_->setVisible(!hex && !image);
    indentation_->setText(indentationText());
    encoding_->setText(encodingText());
    lineEnding_->setText(lineEndingText());
    lineEnding_->setToolTip(tab_->format().mixedLineEndings
                                ? tr("The file mixes line endings; saving it will use %1.").arg(
                                      QLatin1StringView(plumacode::lineEndingName(tab_->format().lineEnding)))
                                : QString());
    language_->setText(languageText());
    // LV-01: text documents only (not a Markdown preview, the hex editor or an image).
    viewSwitch_->setVisible(!tab_->isMarkdownView() && !hex && !tab_->isImage());
    editorView_->setChecked(!tab_->isLargeView());
    largeView_->setChecked(tab_->isLargeView());
    markdownMode_->setVisible((tab_->isMarkdown() && !hex) || tab_->isImage());
    markdownMode_->setText(markdownModeText());
    markdownMode_->setToolTip(tab_->isPdf() ? tr("Switch between the PDF and its bytes")
                              : tab_->isImage() ? tr("Switch between the image and its code")
                                              : tr("Switch between the live preview and the source"));
}

QString StatusBar::markdownModeText() const {
    if (tab_ && tab_->isImage()) {
        if (tab_->isImagePreview()) return tr("Preview");
        return tab_->isHexView() ? tr("Hexadecimal") : tr("Source");
    }
    if (!tab_ || !tab_->isMarkdown()) return {};
    return tab_->isMarkdownView() && !tab_->markdownSourceMode() ? tr("Preview") : tr("Source");
}

QString StatusBar::positionText() const {
    if (!tab_) return {};
    if (const ImagePreview* image = tab_->imagePreview()) return image->summary();  // IM-01
    if (const plumacode::pdf::View* pdf = tab_->pdfView()) return pdf->summary();      // PDF-01
    if (HexEditor* hex = tab_->hexEditor()) {
        // HX-04: the offset, in hex and decimal, and the byte there.
        const HexView* view = hex->view();
        const qint64 at = view->caret();
        QString text = tr("Offset 0x%1 (%2)").arg(QString::number(at, 16).toUpper()).arg(at);
        // HX-26: the address first, with a base address.
        if (const quint64 base = view->baseAddress())
            text = tr("Address 0x%1 — ").arg(QString::number(base + quint64(at), 16).toUpper()) + text;
        if (at < view->buffer().size()) {
            const uchar byte = view->buffer().at(at);
            text += tr(" — Byte %1 (%2)").arg(QStringLiteral("%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper()).arg(byte);
        }
        if (const auto [start, end] = view->selection(); end > start)
            text += tr(" — %n bytes selected", nullptr, int(std::min<qint64>(end - start, std::numeric_limits<int>::max())));
        text += view->overwriteMode() ? tr(" — Overwrite") : tr(" — Insert");
        return text;
    }
    QString text = tr("Line %1, Column %2").arg(tab_->caretLine()).arg(tab_->caretColumn());
    if (const qsizetype selected = tab_->selectedCharacters(); selected > 0)
        text += tr(" — %n selected", nullptr, int(selected));
    return text;
}

QString StatusBar::indentationText() const {
    if (!tab_) return {};
    const EditorView* e = tab_->editor();
    return e->usesTabs() ? tr("Tab Size: %1").arg(e->indentWidth()) : tr("Spaces: %1").arg(e->indentWidth());
}

QString StatusBar::encodingText() const {
    return tab_ ? QString::fromLatin1(plumacode::encodingName(tab_->format().encoding)) : QString();
}

QString StatusBar::lineEndingText() const {
    if (!tab_) return {};
    QString text = QString::fromLatin1(plumacode::lineEndingName(tab_->format().lineEnding));
    if (tab_->format().mixedLineEndings) text += tr(" (mixed)");
    return text;
}

QString StatusBar::languageText() const {
    if (!tab_) return {};
    if (const ImagePreview* image = tab_->imagePreview())
        return image->formatName().isEmpty() ? tr("Image") : tr("%1 Image").arg(image->formatName());
    if (tab_->pdfView()) return tr("PDF Document");  // PDF-01: shown over its bytes, not as them
    if (tab_->isHexView()) return tr("Hexadecimal");
    if (tab_->isMarkdownView()) return tab_->markdownSourceMode() ? tr("Markdown — Source") : tr("Markdown — Preview");
    return tab_->language().name;
}

// The menus are filled when they open, so they always show the current document's state.
void StatusBar::buildMenus() {
    indentationMenu_ = new QMenu(tr("&Indentation"), this);
    connect(indentationMenu_, &QMenu::aboutToShow, this, [this] {
        QMenu* m = indentationMenu_;
        m->clear();
        if (!tab_) return;
        EditorView* e = tab_->editor();
        QAction* spaces = m->addAction(tr("Indent Using Spaces"), this, [this] {
            if (tab_) tab_->editor()->setIndentation(!tab_->editor()->usesTabs(), tab_->editor()->indentWidth());
            updateFormat();
        });
        spaces->setCheckable(true);
        spaces->setChecked(!e->usesTabs());
        m->addSeparator();
        auto* widths = new QActionGroup(m);
        for (int width : {2, 3, 4, 8}) {
            QAction* a = m->addAction(tr("Width: %1").arg(width), this, [this, width] {
                if (tab_) tab_->editor()->setIndentation(tab_->editor()->usesTabs(), width);
                updateFormat();
            });
            a->setCheckable(true);
            a->setChecked(e->indentWidth() == width);
            widths->addAction(a);
        }
    });

    encodingMenu_ = new QMenu(tr("&Encoding"), this);
    connect(encodingMenu_, &QMenu::aboutToShow, this, [this] {
        QMenu* m = encodingMenu_;
        m->clear();
        if (!tab_) return;
        QMenu* saveWith = m->addMenu(tr("Save with Encoding"));
        auto* group = new QActionGroup(saveWith);
        for (Encoding encoding : kEncodings) {
            QAction* a = saveWith->addAction(QString::fromLatin1(plumacode::encodingName(encoding)), this,
                                             [this, encoding] {
                                                 if (tab_) tab_->setEncoding(encoding);
                                             });
            a->setCheckable(true);
            a->setChecked(tab_->format().encoding == encoding);
            group->addAction(a);
        }
        QMenu* reopen = m->addMenu(tr("Reopen with Encoding"));
        reopen->setEnabled(!tab_->isUntitled());
        for (Encoding encoding : kEncodings) {
            if (encoding == Encoding::Utf8Bom) continue;  // same bytes as UTF-8
            reopen->addAction(QString::fromLatin1(plumacode::encodingName(encoding)), this,
                              [this, encoding] { emit reopenRequested(encoding); });
        }
    });

    lineEndingMenu_ = new QMenu(tr("&Line Endings"), this);
    connect(lineEndingMenu_, &QMenu::aboutToShow, this, [this] {
        QMenu* m = lineEndingMenu_;
        m->clear();
        if (!tab_) return;
        auto* group = new QActionGroup(m);
        for (LineEnding ending : kLineEndings) {
            QAction* a = m->addAction(lineEndingLabel(ending), this, [this, ending] {
                if (tab_) tab_->setLineEnding(ending);
            });
            a->setCheckable(true);
            a->setChecked(tab_->format().lineEnding == ending && !tab_->format().mixedLineEndings);
            group->addAction(a);
        }
    });

    languageMenu_ = new QMenu(tr("Lan&guage"), this);
    connect(languageMenu_, &QMenu::aboutToShow, this, [this] {
        QMenu* m = languageMenu_;
        m->clear();
        if (!tab_) return;
        auto* group = new QActionGroup(m);
        for (const Language& language : LanguageRegistry::all()) {
            QAction* a = m->addAction(language.name, this, [this, language] {
                if (tab_) tab_->setLanguage(language);
            });
            a->setCheckable(true);
            a->setChecked(tab_->language().name == language.name);
            group->addAction(a);
        }
    });
}

void StatusBar::setResourceUsageVisible(bool visible) {
    if (visible == sampling_) return;
    sampling_ = visible;
    if (visible) plumacode::ResourceSampler::instance()->acquire();
    else plumacode::ResourceSampler::instance()->release();
    resources_->setVisible(visible);
    updateResourceUsage();
}

QString StatusBar::resourceUsageText() const { return resources_->isVisibleTo(this) ? resources_->text() : QString(); }

void StatusBar::updateResourceUsage() {
    if (!sampling_) return;
    const auto* sampler = plumacode::ResourceSampler::instance();
    const double cpu = sampler->history().empty() ? 0 : sampler->history().back().cpu;
    const qint64 memory = std::max<qint64>(0, sampler->last().memory);
    resources_->setText(tr("CPU %1% \u00b7 %2 MB").arg(cpu, 0, 'f', 0).arg(memory / (1024 * 1024)));
}

StatusBar::~StatusBar() { setResourceUsageVisible(false); }
