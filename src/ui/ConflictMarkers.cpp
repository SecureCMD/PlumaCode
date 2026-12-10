// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/ConflictMarkers.h"

#include <QHBoxLayout>
#include <QTimer>
#include <QToolButton>

#include <Scintilla.h>

#include "editor/EditorView.h"

using namespace plumacode;

ConflictMarkers::ConflictMarkers(EditorView* editor) : QObject(editor), editor_(editor) {
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(300);
    connect(timer_, &QTimer::timeout, this, &ConflictMarkers::scanNow);
    connect(editor, &ScintillaEditBase::modified, this, [this](Scintilla::ModificationFlags type, auto...) {
        if (int(type) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) schedule();
    });
    connect(editor, &ScintillaEditBase::updateUi, this, [this] {
        if (!conflicts_.isEmpty()) place();
    });
    connect(editor, &ScintillaEditBase::resized, this, [this] {
        if (!conflicts_.isEmpty()) place();
    });
    schedule();
}

void ConflictMarkers::schedule() { timer_->start(); }

void ConflictMarkers::scanNow() {
    if (!editor_) return;
    EditorView* e = editor_;
    // Most files have none: a quick search first, the whole text only when one may be there.
    const sptr_t length = e->send(SCI_GETLENGTH);
    bool maybe = false;
    if (length > 0 && length < 32 * 1024 * 1024) {
        Sci_TextToFindFull find{{0, length}, "<<<<<<<", {0, 0}};
        maybe = e->send(SCI_FINDTEXTFULL, SCFIND_MATCHCASE, reinterpret_cast<sptr_t>(&find)) >= 0;
    }
    const QList<conflicts::Conflict> found = maybe ? conflicts::find(e->content()) : QList<conflicts::Conflict>();
    if (found.isEmpty() && conflicts_.isEmpty()) return;
    conflicts_ = found;
    for (int m : {EditorView::kConflictOurs, EditorView::kConflictTheirs, EditorView::kConflictMarker}) e->send(SCI_MARKERDELETEALL, m);
    for (const conflicts::Conflict& c : conflicts_) {
        const int oursEnd = c.base >= 0 ? c.base : c.middle;
        for (int l = c.start; l <= c.end; ++l) {
            const bool markerLine = l == c.start || l == c.middle || l == c.end || l == c.base;
            const int m = markerLine                          ? EditorView::kConflictMarker
                        : l < oursEnd                         ? EditorView::kConflictOurs
                        : (c.base >= 0 && l < c.middle)       ? EditorView::kConflictMarker
                                                              : EditorView::kConflictTheirs;
            e->send(SCI_MARKERADD, l, m);
        }
    }
    place();
}

bool ConflictMarkers::keep(int line, conflicts::Keep keep) {
    if (!editor_) return false;
    scanNow();
    for (const conflicts::Conflict& c : conflicts_) {
        if (line < c.start || line > c.end) continue;
        EditorView* e = editor_;
        const QByteArray text = conflicts::resolution(e->content(), c, keep);
        const sptr_t from = e->send(SCI_POSITIONFROMLINE, c.start);
        const sptr_t lines = e->send(SCI_GETLINECOUNT);
        const sptr_t to = c.end + 1 < lines ? e->send(SCI_POSITIONFROMLINE, c.end + 1) : e->send(SCI_GETLENGTH);
        e->send(SCI_SETTARGETRANGE, from, to);
        e->send(SCI_REPLACETARGET, text.size(), reinterpret_cast<sptr_t>(text.constData()));
        e->send(SCI_GOTOPOS, from);
        scanNow();
        return true;
    }
    return false;
}

QList<QWidget*> ConflictMarkers::bars() const {
    QList<QWidget*> shown;
    for (QWidget* b : bars_)
        if (b->isVisible()) shown << b;
    return shown;
}

void ConflictMarkers::place() {
    if (!editor_) return;
    EditorView* e = editor_;
    const auto first = int(e->send(SCI_GETFIRSTVISIBLELINE));
    const auto count = int(e->send(SCI_LINESONSCREEN)) + 1;
    int used = 0;
    for (const conflicts::Conflict& c : conflicts_) {
        const auto display = int(e->send(SCI_VISIBLEFROMDOCLINE, c.start));
        if (display < first || display > first + count) continue;
        if (used == bars_.size()) {
            auto* bar = new QWidget(e->viewport());
            bar->setObjectName(QStringLiteral("conflictButtons"));
            auto* layout = new QHBoxLayout(bar);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(4);
            const std::pair<QString, conflicts::Keep> choices[] = {{tr("Keep Mine"), conflicts::Keep::Ours},
                                                                   {tr("Keep Theirs"), conflicts::Keep::Theirs},
                                                                   {tr("Keep Both"), conflicts::Keep::Both}};
            for (const auto& [text, keep] : choices) {
                auto* b = new QToolButton(bar);
                b->setText(text);
                b->setCursor(Qt::ArrowCursor);
                b->setFocusPolicy(Qt::NoFocus);
                b->setProperty("keep", int(keep));
                layout->addWidget(b);
            }
            bars_.append(bar);
        }
        QWidget* bar = bars_[used++];
        const int line = c.start;
        for (QToolButton* b : bar->findChildren<QToolButton*>()) {
            b->disconnect();
            const auto keep = conflicts::Keep(b->property("keep").toInt());
            connect(b, &QToolButton::clicked, this, [this, line, keep] { this->keep(line, keep); });
        }
        bar->setToolTip(tr("Mine: %1 · Theirs: %2").arg(c.oursLabel, c.theirsLabel));
        bar->adjustSize();
        const auto y = int(e->send(SCI_POINTYFROMPOSITION, 0, e->send(SCI_POSITIONFROMLINE, c.start)));
        const auto height = int(e->send(SCI_TEXTHEIGHT, c.start));
        bar->move(e->viewport()->width() - bar->width() - 8, y + (height - bar->height()) / 2);
        bar->show();
        bar->raise();
    }
    for (int i = used; i < bars_.size(); ++i) bars_[i]->hide();
}
