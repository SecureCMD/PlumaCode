// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/SessionStore.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>

#include <algorithm>

namespace {

constexpr int kVersion = 1;

bool writeAtomically(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}


// HX-17.
QJsonArray bookmarksJson(const QList<plumacode::hextools::Bookmark>& bookmarks) {
    QJsonArray out;
    for (const auto& b : bookmarks)
        out.append(QJsonObject{{QStringLiteral("start"), b.start},
                               {QStringLiteral("length"), b.length},
                               {QStringLiteral("colour"), b.colour},
                               {QStringLiteral("note"), b.note}});
    return out;
}

QJsonObject describe(const MainWindow::SessionTab& tab) {
    const plumacode::TextFormat& f = tab.doc.format;
    const auto& stamp = tab.doc.stamp;
    return QJsonObject{
        {QStringLiteral("path"), tab.doc.path},
        {QStringLiteral("encoding"), int(f.encoding)},
        {QStringLiteral("lineEnding"), int(f.lineEnding)},
        {QStringLiteral("mixedLineEndings"), f.mixedLineEndings},
        {QStringLiteral("language"), tab.doc.language},
        {QStringLiteral("diskExists"), stamp.exists},
        {QStringLiteral("diskSize"), stamp.size},
        // Milliseconds for versions before 0.4; nanoseconds, as servers give them, since.
        {QStringLiteral("diskModified"), stamp.exists ? stamp.modified / 1000000 : qint64(-1)},
        {QStringLiteral("diskModifiedNs"), stamp.exists ? stamp.modified : qint64(-1)},
        {QStringLiteral("modified"), tab.modified},
        {QStringLiteral("markdownSource"), tab.markdownSource},
        {QStringLiteral("hex"), tab.doc.hex},
        {QStringLiteral("large"), tab.doc.large},
        {QStringLiteral("anchor"), qint64(tab.view.anchor)},
        {QStringLiteral("caret"), qint64(tab.view.caret)},
        {QStringLiteral("scroll"), qint64(tab.view.scroll)},
        {QStringLiteral("group"), tab.group},
        {QStringLiteral("selected"), tab.selected},
        {QStringLiteral("view"), tab.isView},
        {QStringLiteral("bookmarks"), bookmarksJson(tab.bookmarks)},
        {QStringLiteral("baseAddress"), QString::number(tab.baseAddress)},
        {QStringLiteral("charTable"), tab.charTable},
        {QStringLiteral("used"), tab.used},
    };
}

MainWindow::SessionTab read(const QJsonObject& o) {
    MainWindow::SessionTab tab;
    tab.doc.path = o.value(QStringLiteral("path")).toString();
    tab.doc.format.encoding = plumacode::Encoding(std::clamp(o.value(QStringLiteral("encoding")).toInt(), 0, 4));
    tab.doc.format.lineEnding = plumacode::LineEnding(std::clamp(o.value(QStringLiteral("lineEnding")).toInt(), 0, 2));
    tab.doc.format.mixedLineEndings = o.value(QStringLiteral("mixedLineEndings")).toBool();
    tab.doc.language = o.value(QStringLiteral("language")).toString();
    tab.doc.stamp.exists = o.value(QStringLiteral("diskExists")).toBool();
    tab.doc.stamp.size = o.value(QStringLiteral("diskSize")).toInteger(-1);
    const qint64 ns = o.value(QStringLiteral("diskModifiedNs")).toInteger(-1);
    const qint64 ms = o.value(QStringLiteral("diskModified")).toInteger(-1);
    tab.doc.stamp.modified = ns >= 0 ? ns : ms >= 0 ? ms * 1000000 : 0;
    tab.modified = o.value(QStringLiteral("modified")).toBool();
    tab.markdownSource = o.value(QStringLiteral("markdownSource")).toInt(-1);
    tab.doc.hex = o.value(QStringLiteral("hex")).toBool();
    tab.doc.large = o.value(QStringLiteral("large")).toBool();
    tab.view.anchor = o.value(QStringLiteral("anchor")).toInteger();
    tab.view.caret = o.value(QStringLiteral("caret")).toInteger();
    tab.view.scroll = o.value(QStringLiteral("scroll")).toInteger();
    tab.group = std::clamp(o.value(QStringLiteral("group")).toInt(), 0, 31);
    tab.selected = o.value(QStringLiteral("selected")).toBool();
    tab.isView = o.value(QStringLiteral("view")).toBool();
    tab.baseAddress = o.value(QStringLiteral("baseAddress")).toString().toULongLong();
    tab.charTable = o.value(QStringLiteral("charTable")).toString();
    tab.used = std::max(-1, o.value(QStringLiteral("used")).toInt(-1));
    for (const QJsonValue v : o.value(QStringLiteral("bookmarks")).toArray()) {
        const QJsonObject b = v.toObject();
        const qint64 start = b.value(QStringLiteral("start")).toInteger(-1);
        const qint64 length = b.value(QStringLiteral("length")).toInteger(0);
        if (start < 0 || length <= 0) continue;
        tab.bookmarks.append({start, length, std::clamp(b.value(QStringLiteral("colour")).toInt(), 0, plumacode::hextools::kBookmarkColours - 1),
                              b.value(QStringLiteral("note")).toString()});
    }
    return tab;
}

// UH-01: a tab's undo history, in a file of its own next to its text.
constexpr quint32 kHistoryMagic = 0x50434849;  // "PCHI"

QByteArray historyBytes(const DocumentTab::History& h) {
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << kHistoryMagic << quint32(1) << h.undo << qint32(h.behind) << h.behindText << h.behindUndo << h.editorSaved;
    return out;
}

DocumentTab::History historyFrom(const QByteArray& bytes) {
    QDataStream stream(bytes);
    stream.setVersion(QDataStream::Qt_6_0);
    quint32 magic = 0, version = 0;
    qint32 behind = 0;
    DocumentTab::History h;
    stream >> magic >> version >> h.undo >> behind >> h.behindText >> h.behindUndo >> h.editorSaved;
    if (stream.status() != QDataStream::Ok || magic != kHistoryMagic || version != 1 || behind < 0 || behind > 3) return {};
    h.behind = DocumentTab::History::Behind(behind);
    return h;
}

QStringList strings(const QJsonValue& value) {
    QStringList list;
    for (const QJsonValue& v : value.toArray())
        if (v.isString()) list << v.toString();
    return list;
}

}  // namespace

SessionStore::SessionStore(const QString& root, QObject* parent) : QObject(parent), root_(root) {}

QString SessionStore::folderRoot(const QString& folder) const {
    const QByteArray hash = QCryptographicHash::hash(folder.toUtf8(), QCryptographicHash::Sha1).toHex().left(20);
    return root_ + QStringLiteral("/Folders/") + QString::fromLatin1(hash);
}

QString SessionStore::defaultRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/PlumaCode/Session");
}

namespace {

SessionStore::Session readWindow(const QJsonObject& o, const QDir& dir) {
    SessionStore::Session session;
    session.geometry = QByteArray::fromBase64(o.value(QStringLiteral("geometry")).toString().toLatin1());
    session.current = o.value(QStringLiteral("current")).toInt(-1);
    const QJsonObject workspace = o.value(QStringLiteral("workspace")).toObject();
    session.workspace.folder = workspace.value(QStringLiteral("folder")).toString();
    session.workspace.sideBar = workspace.value(QStringLiteral("sideBar")).toBool(true);
    session.workspace.sideBarWidth = workspace.value(QStringLiteral("sideBarWidth")).toInt();
    session.workspace.terminalSide = workspace.value(QStringLiteral("terminalSide")).toString();
    // G-09: the grid of groups. Version 1.0 kept a "layout" instead: 1 two columns, 2 two rows.
    if (const QJsonObject grid = workspace.value(QStringLiteral("grid")).toObject(); GroupGrid::isValid(grid))
        session.workspace.grid = grid;
    else if (const int layout = workspace.value(QStringLiteral("layout")).toInt(); layout == 1 || layout == 2)
        session.workspace.grid = layout == 1 ? GroupGrid::columns(2) : GroupGrid::rows(2);
    if (const QJsonValue wrap = workspace.value(QStringLiteral("wordWrap")); wrap.isBool()) session.workspace.wordWrap = wrap.toBool();
    if (const QJsonValue dark = workspace.value(QStringLiteral("markdownDark")); dark.isBool()) session.workspace.markdownDark = dark.toBool();
    if (const QJsonValue inspector = workspace.value(QStringLiteral("hexInspector")); inspector.isBool())
        session.workspace.hexInspector = inspector.toBool();
    if (const QJsonValue display = workspace.value(QStringLiteral("hexDisplay")); display.isObject()) {
        const QJsonObject o = display.toObject();
        plumacode::hextools::Display d;
        d.group = o.value(QStringLiteral("group")).toInt(1);
        d.decimalOffsets = o.value(QStringLiteral("decimalOffsets")).toBool();
        d.binary = o.value(QStringLiteral("binary")).toBool();
        d.byteClasses = o.value(QStringLiteral("byteClasses")).toBool();
        d.encoding = plumacode::hextools::textEncodingFromId(o.value(QStringLiteral("encoding")).toString())
                         .value_or(plumacode::hextools::TextEncoding::Ascii);
        session.workspace.hexDisplay = d;
    }
    session.workspace.expanded = strings(workspace.value(QStringLiteral("expanded")));
    const QJsonArray tabs = o.value(QStringLiteral("tabs")).toArray();
    for (const QJsonValue& value : tabs) {
        const QJsonObject t = value.toObject();
        MainWindow::SessionTab tab = read(t);
        if (tab.modified) {
            // A tab whose text cannot be read is left out, rather than shown empty.
            QFile text(dir.filePath(t.value(QStringLiteral("text")).toString()));
            if (t.value(QStringLiteral("text")).toString().isEmpty() || !text.open(QIODevice::ReadOnly)) {
                if (session.current > session.tabs.size()) --session.current;
                continue;
            }
            tab.doc.text = text.readAll();
        }
        if (const QString name = t.value(QStringLiteral("history")).toString(); !name.isEmpty()) {
            QFile history(dir.filePath(name));
            if (history.open(QIODevice::ReadOnly)) tab.history = historyFrom(history.readAll());
        }
        session.tabs.append(tab);
    }
    if (session.current >= session.tabs.size()) session.current = int(session.tabs.size()) - 1;
    return session;
}

}  // namespace

QList<SessionStore::Session> SessionStore::loadAll() const {
    const QDir dir(root_);
    QFile file(dir.filePath(QStringLiteral("session.json")));
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    if (o.value(QStringLiteral("version")).toInt() != kVersion) return {};
    QList<Session> sessions;
    if (!o.contains(QStringLiteral("windows"))) {  // written before there were several windows
        sessions.append(readWindow(o, dir));
        return sessions;
    }
    for (const QJsonValue& window : o.value(QStringLiteral("windows")).toArray())
        sessions.append(readWindow(window.toObject(), dir));
    return sessions;
}

std::optional<SessionStore::Session> SessionStore::load() const {
    const QList<Session> sessions = loadAll();
    if (sessions.isEmpty()) return std::nullopt;
    return sessions.first();
}

bool SessionStore::save(const MainWindow* window, bool withUnsaved) {
    return save(QList<MainWindow*>{const_cast<MainWindow*>(window)}, withUnsaved);
}

bool SessionStore::save(const QList<MainWindow*>& windows, bool withUnsaved) {
    QDir dir(root_);
    const QString unsaved = QStringLiteral("unsaved");
    if (!dir.mkpath(unsaved)) return false;

    // The texts first, under new names, so that the old session stays whole until the new
    // session.json replaces it; then the texts it no longer uses go.
    const QString stamp = QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
    QStringList written;
    QJsonArray windowList;
    for (qsizetype n = 0; n < windows.size(); ++n) {
        const MainWindow* window = windows[n];
        int current = -1;
        const QList<MainWindow::SessionTab> tabs = window->sessionTabs(withUnsaved, &current);
        QJsonArray list;
        for (qsizetype i = 0; i < tabs.size(); ++i) {
            QJsonObject o = describe(tabs[i]);
            if (tabs[i].modified) {
                const QString name = QStringLiteral("%1/%2-%3-%4.txt").arg(unsaved, stamp).arg(n).arg(i);
                if (!writeAtomically(dir.filePath(name), tabs[i].doc.text)) return false;
                o.insert(QStringLiteral("text"), name);
                written << QFileInfo(name).fileName();
            }
            if (!tabs[i].history.isEmpty()) {
                // UH-01: not worth failing the session for: without it, undo starts empty.
                const QString name = QStringLiteral("%1/%2-%3-%4.history").arg(unsaved, stamp).arg(n).arg(i);
                if (writeAtomically(dir.filePath(name), historyBytes(tabs[i].history))) {
                    o.insert(QStringLiteral("history"), name);
                    written << QFileInfo(name).fileName();
                }
            }
            list.append(o);
        }
        const MainWindow::Workspace w = window->workspace();
        QJsonObject workspace{
            {QStringLiteral("folder"), w.folder},
            {QStringLiteral("sideBar"), w.sideBar},
            {QStringLiteral("sideBarWidth"), w.sideBarWidth},
        };
        if (!w.grid.isEmpty()) workspace.insert(QStringLiteral("grid"), w.grid);
        if (!w.terminalSide.isEmpty()) workspace.insert(QStringLiteral("terminalSide"), w.terminalSide);
        if (!w.expanded.isEmpty()) workspace.insert(QStringLiteral("expanded"), QJsonArray::fromStringList(w.expanded));
        if (w.wordWrap) workspace.insert(QStringLiteral("wordWrap"), *w.wordWrap);
        if (w.markdownDark) workspace.insert(QStringLiteral("markdownDark"), *w.markdownDark);
        if (w.hexInspector) workspace.insert(QStringLiteral("hexInspector"), *w.hexInspector);
        if (w.hexDisplay)
            workspace.insert(QStringLiteral("hexDisplay"),
                             QJsonObject{{QStringLiteral("group"), w.hexDisplay->group},
                                         {QStringLiteral("decimalOffsets"), w.hexDisplay->decimalOffsets},
                                         {QStringLiteral("binary"), w.hexDisplay->binary},
                                         {QStringLiteral("byteClasses"), w.hexDisplay->byteClasses},
                                         {QStringLiteral("encoding"), plumacode::hextools::textEncodingId(w.hexDisplay->encoding)}});
        windowList.append(QJsonObject{
            {QStringLiteral("geometry"), QString::fromLatin1(window->saveGeometry().toBase64())},
            {QStringLiteral("current"), current},
            {QStringLiteral("tabs"), list},
            {QStringLiteral("workspace"), workspace},
        });
    }
    const QJsonObject session{
        {QStringLiteral("version"), kVersion},
        {QStringLiteral("windows"), windowList},
    };
    if (!writeAtomically(dir.filePath(QStringLiteral("session.json")), QJsonDocument(session).toJson())) return false;
    QDir texts(dir.filePath(unsaved));
    for (const QString& name : texts.entryList(QDir::Files))
        if (!written.contains(name)) texts.remove(name);
    return true;
}

void SessionStore::watch(MainWindow* window) {
    QFile file(QDir(root_).filePath(QStringLiteral("recent.json")));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        window->setRecentCommands(strings(o.value(QStringLiteral("commands"))));
        window->setRecentFiles(strings(o.value(QStringLiteral("files"))));
    }
    watched_.append(window);
    // By null-ness: comparing pointers would look at windows being destroyed.
    connect(window, &QObject::destroyed, this, [this] {
        watched_.removeIf([](const QPointer<MainWindow>& w) { return w.isNull(); });
    });
    connect(window, &MainWindow::recentChanged, this, [this, window] {
        // Every window has the same recent files and commands.
        for (const QPointer<MainWindow>& other : std::as_const(watched_)) {
            if (!other || other == window) continue;
            other->setRecentCommands(window->recentCommands());
            other->setRecentFiles(window->recentFiles());
        }
        saveRecent(window);
    });
}

void SessionStore::saveRecent(const MainWindow* window) {
    if (!QDir().mkpath(root_)) return;
    const QJsonObject o{
        {QStringLiteral("files"), QJsonArray::fromStringList(window->recentFiles())},
        {QStringLiteral("commands"), QJsonArray::fromStringList(window->recentCommands())},
    };
    writeAtomically(QDir(root_).filePath(QStringLiteral("recent.json")), QJsonDocument(o).toJson());
}
