// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Helpers shared by the plumamd widget tests.

#pragma once

#include <QApplication>
#include <QFile>
#include <QPixmap>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextDocument>

#include "markdown/MarkdownView.h"

namespace testsupport {

inline QString dataPath(const QString& name) {
    return QStringLiteral(PLUMAMD_TEST_DATA "/") + name;
}

inline QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

inline bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

// Paints the viewport offscreen: runs the whole paint path even if the window is not exposed.
inline void paintNow(plumamd::MarkdownView& view) {
    QPixmap target(view.viewport()->size());
    view.viewport()->render(&target);
}

inline void placeCursor(plumamd::MarkdownView& view, int position) {
    QTextCursor c = view.textCursor();
    c.setPosition(position);
    view.setTextCursor(c);
    QApplication::processEvents();
}

// A shown view of a typical size.
inline void prepare(plumamd::MarkdownView& view) {
    view.resize(900, 1000);
    view.show();
    QApplication::processEvents();
}

}  // namespace testsupport
