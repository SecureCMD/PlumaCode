// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/StatusBar.h"

#include <QActionGroup>
#include <QLabel>
#include <QMenu>
#include <QToolButton>

#include "editor/EditorView.h"
#include "ui/DocumentTab.h"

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
    position_ = new QLabel(this);
    addWidget(position_);
    indentation_ = addField(indentationMenu_);
    encoding_ = addField(encodingMenu_);
    lineEnding_ = addField(lineEndingMenu_);
    language_ = addField(languageMenu_);
}

QToolButton* StatusBar::addField(QMenu* menu) {
    auto* button = new QToolButton(this);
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
                     << connect(tab, &DocumentTab::formatChanged, this, &StatusBar::updateFormat);
    }
    updatePosition();
    updateFormat();
}

void StatusBar::updatePosition() {
    position_->setText(positionText());
}

void StatusBar::updateFormat() {
    for (QWidget* w : {static_cast<QWidget*>(indentation_), static_cast<QWidget*>(encoding_),
                       static_cast<QWidget*>(lineEnding_), static_cast<QWidget*>(language_)})
        w->setVisible(tab_ != nullptr);
    if (!tab_) return;
    indentation_->setVisible(!tab_->isMarkdownView());  // the Markdown view indents lists itself
    indentation_->setText(indentationText());
    encoding_->setText(encodingText());
    lineEnding_->setText(lineEndingText());
    lineEnding_->setToolTip(tab_->format().mixedLineEndings
                                ? tr("The file mixes line endings; saving it will use %1.").arg(
                                      QLatin1StringView(plumacode::lineEndingName(tab_->format().lineEnding)))
                                : QString());
    language_->setText(languageText());
}

QString StatusBar::positionText() const {
    if (!tab_) return {};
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
