// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QColor>
#include <QWidget>

#include <atomic>
#include <memory>

#include "pdf/PdfCanvas.h"
#include "pdf/PdfDocument.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QSplitter;
class QTimer;
class QToolButton;

namespace plumacode::pdf {

class Inspector;

// PDF-01: a PDF in a tab, drawn by LaminaPDF: its pages (Canvas), a toolbar (page, zoom and fit,
// find, night pages, the rendering overlay, the side panel) and the side panel for developers
// (Inspector). The status bar shows the page, the zoom and the point under the pointer in PDF
// units. A file changed on disk is shown again at the same place, once it has stopped changing
// and opens without repairs (a LaTeX build writes it in place); the old one stays meanwhile.
class View : public QWidget {
    Q_OBJECT

public:
    explicit View(QWidget* parent = nullptr);
    ~View() override;

    // The extensions shown here: pdf (and ai, Illustrator's PDF), lower case.
    static bool canShow(const QString& path);

    // A file on this computer (read from disk as needed), or its bytes (a file on a server, or
    // bytes changed in the hex editor). Shown again at the same place when it is the same name.
    void setFile(const QString& path);
    void setData(const QByteArray& bytes, const QString& name);
    void setWaiting();
    void clear();

    void setColors(const QColor& background, const QColor& foreground);
    bool isValid() const { return canvas_->document() != nullptr; }
    QString error() const { return error_; }
    // "Page 3 of 12 · 125% · page 3: 72.00, 540.25 pt"
    QString summary() const;
    QWidget* canvasViewport() const;
    Canvas* canvas() const { return canvas_; }
    Inspector* inspector() const { return inspector_; }

    // Find (Cmd/Ctrl+F in the tab): the field, and searching from code (tests).
    void focusFind();
    void find(const QString& text);
    void findNext(bool backwards = false);
    int hitCount() const { return hits_.size(); }

    void setInspectorVisible(bool visible);
    bool inspectorVisible() const;

signals:
    void viewChanged();  // page, zoom or pointer: the status bar
    void openText(const QString& text, const QString& suffix);

protected:
    // Opening a link to elsewhere asks first; tests answer for the user.
    virtual bool confirmOpen(const QString& uri);

private:
    void open(bool keepPlace);
    void show(std::shared_ptr<Document> doc, bool keepPlace);
    void showError(const QString& message);
    void checkFile();
    void updatePageField();
    void updateZoomField();
    void runSearch();

    Canvas* canvas_ = nullptr;
    Inspector* inspector_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QWidget* toolbar_ = nullptr;
    QWidget* passwordBar_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLabel* message_ = nullptr;
    QLineEdit* pageField_ = nullptr;
    QLabel* pageCount_ = nullptr;
    QComboBox* zoomField_ = nullptr;
    QLineEdit* findField_ = nullptr;
    QLabel* findCount_ = nullptr;
    QToolButton* sideButton_ = nullptr;
    QToolButton* nightButton_ = nullptr;
    QToolButton* overlayButton_ = nullptr;

    QString path_;      // the file, or the name of the bytes
    QByteArray bytes_;  // empty: read from path_
    bool fromFile_ = false;
    QString error_;
    QTimer* watch_ = nullptr;        // looks at the file now and then
    QTimer* settle_ = nullptr;       // waits for it to stop changing
    qint64 seenSize_ = -1;
    qint64 seenTime_ = 0;
    qint64 openedSize_ = -1;  // the file as last read whole (Windows)
    qint64 openedTime_ = 0;
    int retries_ = 0;
    QList<Canvas::Hit> hits_;
    int currentHit_ = -1;
    QString searched_;
    std::shared_ptr<std::atomic<bool>> searchCancel_;
};

}  // namespace plumacode::pdf
