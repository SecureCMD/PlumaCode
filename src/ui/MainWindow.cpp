// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/MainWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QSaveFile>

#include "editor/EditorView.h"

namespace {

constexpr qsizetype kBinaryProbeBytes = 8 * 1024;

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    // Menus first: building the native menu bar is slow on macOS and does not need fonts,
    // so it overlaps with the font database warm-up started in main().
    createMenus();
    editor_ = new EditorView(this);
    setCentralWidget(editor_);
    resize(1000, 700);
    connect(editor_, &ScintillaEditBase::savePointChanged, this, [this](bool) { updateTitle(); });
    updateTitle();
}

QWidget* MainWindow::editorViewport() const {
    return editor_->viewport();
}

void MainWindow::createMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&Open…"), QKeySequence::Open, this, [this] {
        if (!confirmDiscard()) return;
        const QString path = QFileDialog::getOpenFileName(this, tr("Open File"));
        if (!path.isEmpty()) openFile(path);
    });
    file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { save(); });
    file->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, [this] { saveAs(); });
    file->addSeparator();
    file->addAction(tr("&Quit"), QKeySequence::Quit, qApp, &QApplication::closeAllWindows);
}

bool MainWindow::openFile(const QString& path) {
    QFile file(path);
    if (!file.exists()) {
        // Non-existent path: start a new, unsaved document with that name (like `subl new.txt`).
        path_ = QFileInfo(path).absoluteFilePath();
        editor_->setLanguage(LanguageRegistry::forPath(path_));
        editor_->setContent({});
        updateTitle();
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Open File"),
                             tr("Cannot open %1:\n%2").arg(path, file.errorString()));
        return false;
    }

    const QByteArray data = file.readAll();
    // F-10: refuse binaries (NUL byte in the first 8 KiB). Encoding detection comes in phase 2.
    if (data.left(kBinaryProbeBytes).contains('\0')) {
        QMessageBox::warning(this, tr("Open File"),
                             tr("%1 looks like a binary file and was not opened.").arg(path));
        return false;
    }

    path_ = QFileInfo(path).absoluteFilePath();
    editor_->setLanguage(LanguageRegistry::forPath(path_));
    editor_->setContent(data);
    updateTitle();
    return true;
}

bool MainWindow::save() {
    return path_.isEmpty() ? saveAs() : writeTo(path_);
}

bool MainWindow::saveAs() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Save As"), path_);
    if (path.isEmpty()) return false;
    if (!writeTo(path)) return false;
    path_ = QFileInfo(path).absoluteFilePath();
    editor_->setLanguage(LanguageRegistry::forPath(path_));
    updateTitle();
    return true;
}

bool MainWindow::writeTo(const QString& path) {
    // NF-05: atomic save (write to a temporary file, then rename over the target).
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, tr("Save"), tr("Cannot save %1:\n%2").arg(path, out.errorString()));
        return false;
    }
    const QByteArray data = editor_->content();
    if (out.write(data) != data.size() || !out.commit()) {
        QMessageBox::warning(this, tr("Save"), tr("Cannot save %1:\n%2").arg(path, out.errorString()));
        return false;
    }
    editor_->markSaved();
    return true;
}

bool MainWindow::confirmDiscard() {
    if (!editor_->isModified()) return true;
    const auto answer = QMessageBox::question(
        this, tr("Unsaved Changes"), tr("Save changes before continuing?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) return save();
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (confirmDiscard()) {
        event->accept();
    } else {
        event->ignore();
    }
}

void MainWindow::updateTitle() {
    const QString name = path_.isEmpty() ? tr("untitled") : QFileInfo(path_).fileName();
    setWindowFilePath(path_);
    setWindowModified(editor_->isModified());
    setWindowTitle(name + QStringLiteral("[*] — PlumaCode"));
}
