// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

#include "core/Jsonc.h"

namespace plumacode {

namespace {

// C-06: while set, every key the readers ask for, present or not (Settings::knownKeys()).
thread_local QStringList* recordedKeys = nullptr;

// Reads keys of one JSON object, reporting the ones that are wrong or unknown.
class Reader {
public:
    Reader(const QJsonObject& object, QString prefix, QStringList* problems)
        : object_(object), prefix_(std::move(prefix)), problems_(problems) {}

    void number(const char* key, double& out, double min, double max, bool zeroAllowed = false) {
        const QJsonValue v = take(key);
        if (v.isUndefined()) return;
        const double d = v.toDouble(-1);
        if (v.isDouble() && ((d >= min && d <= max) || (zeroAllowed && d == 0))) {
            out = d;
            return;
        }
        problem(key, zeroAllowed ? QCoreApplication::translate("Settings", "must be 0 or a number from %1 to %2").arg(min).arg(max)
                                 : QCoreApplication::translate("Settings", "must be a number from %1 to %2").arg(min).arg(max));
    }

    void integer(const char* key, int& out, int min, int max) {
        const QJsonValue v = take(key);
        if (v.isUndefined()) return;
        const double d = v.toDouble(-1);
        if (v.isDouble() && d == int(d) && d >= min && d <= max) {
            out = int(d);
            return;
        }
        problem(key, QCoreApplication::translate("Settings", "must be a whole number from %1 to %2").arg(min).arg(max));
    }

    void boolean(const char* key, bool& out) {
        const QJsonValue v = take(key);
        if (v.isUndefined()) return;
        if (v.isBool()) out = v.toBool();
        else problem(key, QCoreApplication::translate("Settings", "must be true or false"));
    }

    void string(const char* key, QString& out) {
        const QJsonValue v = take(key);
        if (v.isUndefined()) return;
        if (v.isString()) out = v.toString();
        else problem(key, QCoreApplication::translate("Settings", "must be a string"));
    }

    void strings(const char* key, QStringList& out) {
        const QJsonValue v = take(key);
        if (v.isUndefined()) return;
        QStringList list;
        bool ok = v.isArray();
        for (const QJsonValue& item : v.toArray()) {
            if (!item.isString() || item.toString().isEmpty()) ok = false;
            list << item.toString();
        }
        if (ok) out = list;
        else problem(key, QCoreApplication::translate("Settings", "must be a list of strings [\"…\", …]"));
    }

    // One of `choices`; returns its index, or -1 if the key is absent or wrong.
    int choice(const char* key, const QStringList& choices) {
        const QJsonValue v = take(key);
        if (v.isUndefined()) return -1;
        const qsizetype index = choices.indexOf(v.toString());
        if (v.isString() && index >= 0) return int(index);
        problem(key, QCoreApplication::translate("Settings", "must be %1").arg(quoted(choices)));
        return -1;
    }

    QJsonValue take(const char* key) {
        const QString k = QString::fromLatin1(key);
        if (recordedKeys) recordedKeys->append(prefix_ + k);
        const QJsonValue v = object_.value(k);
        object_.remove(k);
        return v;
    }

    void problem(const char* key, const QString& message) {
        if (problems_) problems_->append(QStringLiteral("\"%1%2\" %3").arg(prefix_, QString::fromLatin1(key), message));
    }

    // Whatever was not read is a key PlumaCode does not know (a typo, most likely).
    void reportUnknown() {
        if (!problems_) return;
        for (auto it = object_.begin(); it != object_.end(); ++it)
            problems_->append(QCoreApplication::translate("Settings", "\"%1%2\" is not a setting").arg(prefix_, it.key()));
    }

private:
    static QString quoted(const QStringList& choices) {
        QStringList q;
        for (const QString& c : choices) q << u'"' + c + u'"';
        if (q.size() < 2) return q.join(QString());
        return q.mid(0, q.size() - 1).join(QStringLiteral(", ")) + QCoreApplication::translate("Settings", " or ") + q.last();
    }

    QJsonObject object_;
    QString prefix_;
    QStringList* problems_;
};

}  // namespace

QStringList Settings::knownKeys() {
    QStringList keys;
    recordedKeys = &keys;
    // With the sections present, so that their keys are asked for too.
    fromJsonc(R"({"markdown": {}, "remote": {}})", Settings{}, nullptr);
    recordedKeys = nullptr;
    keys.removeDuplicates();
    return keys;
}

QByteArray Settings::defaultsJsonc() {
    QFile file(QStringLiteral(":/settings/default-settings.jsonc"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

const Settings& Settings::defaults() {
    static const Settings settings = [] {
        QStringList problems;
        const std::optional<Settings> parsed = fromJsonc(defaultsJsonc(), Settings{}, &problems);
        Q_ASSERT_X(parsed && problems.isEmpty(), "Settings::defaults", qPrintable(problems.join(u'\n')));
        return parsed ? *parsed : Settings{};
    }();
    return settings;
}

std::optional<Settings> Settings::fromJsonc(const QByteArray& jsonc, const Settings& base, QStringList* problems) {
    QString error;
    const QJsonDocument doc = parseJsonc(jsonc, &error);
    if (!doc.isObject()) {
        if (problems) problems->append(error.isEmpty() ? QCoreApplication::translate("Settings", "the settings must be a JSON object { … }") : error);
        return std::nullopt;
    }
    Settings s = base;
    Reader r(doc.object(), QString(), problems);

    const QJsonValue theme = r.take("theme");
    if (!theme.isUndefined()) {
        const QString name = theme.toString();
        if (!theme.isString() || name.isEmpty()) r.problem("theme", QCoreApplication::translate("Settings", "must be \"dos\", \"system\", \"light\", \"dark\", a theme that comes with PlumaCode (\"dracula\"…) or the path to a theme file"));
        else if (name == QLatin1String("system")) s.theme = ThemeChoice::System;
        else if (name == QLatin1String("light")) s.theme = ThemeChoice::Light;
        else if (name == QLatin1String("dark")) s.theme = ThemeChoice::Dark;
        else if (name == QLatin1String("dos")) s.theme = ThemeChoice::Dos;
        else if (const std::optional<Theme::Bundled> bundled = Theme::findBundled(name)) {
            s.theme = ThemeChoice::Bundled;
            s.themeFile = bundled->id;
        } else {
            s.theme = ThemeChoice::File;
            s.themeFile = name;
        }
    }
    if (const int language = r.choice("language", {QStringLiteral("system"), QStringLiteral("en"), QStringLiteral("es")});
        language >= 0)
        s.language = Settings::Language(language);
    r.string("fontFamily", s.fontFamily);
    r.number("fontSize", s.fontSize, 6, 72);
    r.boolean("fontSmoothing", s.fontSmoothing);
    r.integer("tabSize", s.tabSize, 1, 16);
    if (const int whitespace = r.choice("renderWhitespace", {QStringLiteral("none"), QStringLiteral("all"), QStringLiteral("leading")});
        whitespace >= 0)
        s.renderWhitespace = Settings::Whitespace(whitespace);
    r.boolean("bracketPairColorization", s.bracketPairColorization);
    // C-06: the editor's look.
    r.boolean("lineNumbers", s.display.lineNumbers);
    r.boolean("renderLineHighlight", s.display.renderLineHighlight);
    r.boolean("indentGuides", s.display.indentGuides);
    r.boolean("folding", s.display.folding);
    r.boolean("matchBrackets", s.display.matchBrackets);
    r.boolean("colorDecorators", s.display.colorDecorators);
    r.boolean("scrollBeyondLastLine", s.display.scrollBeyondLastLine);
    if (const QJsonValue rulers = r.take("rulers"); !rulers.isUndefined()) {
        QList<int> columns;
        bool ok = rulers.isArray();
        for (const QJsonValue& v : rulers.toArray()) {
            const double d = v.toDouble(-1);
            if (!v.isDouble() || d != int(d) || d < 1 || d > 1000) ok = false;
            else columns << int(d);
        }
        if (ok) s.display.rulers = columns;
        else r.problem("rulers", QCoreApplication::translate("Settings", "must be a list of columns [80, 120]"));
    }
    if (const int cursor = r.choice("cursorStyle", {QStringLiteral("line"), QStringLiteral("block")}); cursor >= 0)
        s.display.cursorStyle = Settings::Display::Cursor(cursor);
    r.integer("cursorWidth", s.display.cursorWidth, 1, 3);
    r.boolean("cursorBlinking", s.display.cursorBlinking);
    r.boolean("smoothScrolling", s.display.smoothScrolling);
    r.integer("hexBytesPerRow", s.hexBytesPerRow, 0, 64);
    r.boolean("hexInspector", s.hexInspector);
    r.boolean("hexMinimap", s.hexMinimap);
    r.boolean("imagePreview", s.imagePreview);
    r.boolean("resourceUsageInStatusBar", s.resourceUsageInStatusBar);
    if (const QJsonValue group = r.take("hexGroupSize"); !group.isUndefined()) {
        const int n = group.toInt(-1);
        if (n == 1 || n == 2 || n == 4 || n == 8) s.hexDisplay.group = n;
        else r.problem("hexGroupSize", QCoreApplication::translate("Settings", "must be 1, 2, 4 or 8"));
    }
    if (const int offsets = r.choice("hexOffsets", {QStringLiteral("hex"), QStringLiteral("decimal")}); offsets >= 0)
        s.hexDisplay.decimalOffsets = offsets == 1;
    if (const int encoding = r.choice("hexTextEncoding", {QStringLiteral("ascii"), QStringLiteral("latin1"), QStringLiteral("utf8"), QStringLiteral("ebcdic")});
        encoding >= 0)
        s.hexDisplay.encoding = hextools::allTextEncodings()[size_t(encoding)];
    r.boolean("hexBits", s.hexDisplay.binary);
    r.boolean("hexByteColours", s.hexDisplay.byteClasses);
    r.boolean("indentUsingSpaces", s.indentUsingSpaces);
    r.boolean("detectIndentation", s.detectIndentation);
    r.boolean("autoCloseBrackets", s.autoCloseBrackets);
    r.boolean("wordWrap", s.wordWrap);
    r.boolean("gutterDiff", s.gutterDiff);
    r.integer("gutterDiffMaxSize", s.gutterDiffMaxSize, 1, 2000);
    if (const QJsonValue git = r.take("git"); git.toString() == QLatin1String("builtin")) s.git = plumacode::Settings::Git::Builtin;
    else if (git.toString() == QLatin1String("system")) s.git = plumacode::Settings::Git::System;
    else if (!git.isUndefined()) r.problem("git", QCoreApplication::translate("Settings", "must be \"builtin\" or \"system\""));
    r.string("gitPath", s.gitPath);
    r.boolean("gitPullRebase", s.gitPullRebase);
    r.integer("gitAutoFetch", s.gitAutoFetch, 0, 1440);
    r.integer("gitRepositoryScanDepth", s.gitRepositoryScanDepth, 0, 10);
    r.boolean("gitBlameStatusBar", s.gitBlameStatusBar);
    r.string("gitBlameStatusBarTemplate", s.gitBlameStatusBarTemplate);
    r.boolean("gitPullRequestComments", s.gitPullRequestComments);
    r.boolean("mathEvaluate", s.mathEvaluate);
    if (const int decimal = r.choice("mathDecimalSeparator", {QStringLiteral("."), QStringLiteral(",")}); decimal >= 0)
        s.mathDecimalComma = decimal == 1;
    if (const QJsonValue dialog = r.take("fileDialog"); dialog.toString() == QLatin1String("dos")) s.dosFileDialog = true;
    else if (dialog.toString() == QLatin1String("system")) s.dosFileDialog = false;
    else if (!dialog.isUndefined()) r.problem("fileDialog", QCoreApplication::translate("Settings", "must be \"system\" or \"dos\""));
    if (const QJsonValue bar = r.take("functionKeyBar"); bar.isBool()) s.functionKeyBar = bar.toBool();
    else if (!bar.isUndefined() && bar.toString() != QLatin1String("auto"))
        r.problem("functionKeyBar", QCoreApplication::translate("Settings", "must be true, false or \"auto\""));
    r.boolean("hotExit", s.hotExit);
    {
        QStringList items = s.menuBarItems;
        r.strings("menuBarItems", items);
        static const QStringList known{QStringLiteral("clock")};
        QStringList kept;
        for (const QString& item : items) {
            if (!known.contains(item))
                r.problem("menuBarItems", QCoreApplication::translate("Settings", "\"%1\" is not something the menu bar can show").arg(item));
            else if (!kept.contains(item))
                kept.append(item);
        }
        s.menuBarItems = kept;
    }
    r.string("clockFormat", s.clockFormat);
    r.strings("folderExcludePatterns", s.folderExcludePatterns);
    r.strings("fileExcludePatterns", s.fileExcludePatterns);

    const QJsonValue markdown = r.take("markdown");
    if (markdown.isObject()) {
        Reader m(markdown.toObject(), QStringLiteral("markdown."), problems);
        if (const int mode = m.choice("defaultMode", {QStringLiteral("preview"), QStringLiteral("source")}); mode >= 0)
            s.markdown.sourceByDefault = mode == 1;
        m.number("maxWidth", s.markdown.maxWidth, 200, 10000, true);
        m.string("fontFamily", s.markdown.fontFamily);
        m.number("fontSize", s.markdown.fontSize, 6, 72, true);
        if (const int images = m.choice("remoteImages", {QStringLiteral("ask"), QStringLiteral("always")}); images >= 0)
            s.markdown.remoteImagesAlways = images == 1;
        QString attachments = s.markdown.attachmentsFolder;
        m.string("attachmentsFolder", attachments);
        if (attachments.trimmed().isEmpty())
            m.problem("attachmentsFolder", QCoreApplication::translate("Settings", "must name a folder"));
        else
            s.markdown.attachmentsFolder = attachments;
        m.boolean("wrapTables", s.markdown.wrapTables);
        m.reportUnknown();
    } else if (!markdown.isUndefined()) {
        r.problem("markdown", QCoreApplication::translate("Settings", "must be an object { … }"));
    }
    const QJsonValue remote = r.take("remote");
    if (remote.isObject()) {
        Reader m(remote.toObject(), QStringLiteral("remote."), problems);
        m.string("ssh", s.remote.ssh);
        m.string("agentDir", s.remote.agentDir);
        m.reportUnknown();
    } else if (!remote.isUndefined()) {
        r.problem("remote", QCoreApplication::translate("Settings", "must be an object { … }"));
    }
    r.reportUnknown();
    return s;
}

QList<Settings::Commented> Settings::commentedOut(const QByteArray& jsonc, const Settings& effective) {
    QList<Commented> out;
    const QJsonDocument doc = parseJsonc(jsonc);
    if (!doc.isObject()) return out;
    const QJsonObject active = doc.object();
    // `"key": {` opens an object, `}` closes it; `"key": value` is a member. The objects are
    // followed line by line, those of the file and those commented out apart.
    static const QRegularExpression opens(QStringLiteral(R"re(^"([^"]+)"\s*:\s*\{\s*(//.*)?$)re"));
    static const QRegularExpression closes(QStringLiteral(R"re(^\}\s*,?\s*(//.*)?$)re"));
    static const QRegularExpression member(QStringLiteral(R"re(^"([^"]+)"\s*:\s*(.+?)\s*,?\s*$)re"));
    QStringList objects;    // the file's, from the top-level one's members
    QStringList commented;  // those commented out, inside `objects`
    int depth = 0;          // of the file's braces: 1 inside the top-level object
    const QList<QByteArray> lines = jsonc.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString line = QString::fromUtf8(lines[i]).trimmed();
        if (!line.startsWith(QLatin1String("//"))) {
            commented.clear();  // a commented-out object ends with the comments
            if (line.startsWith(u'{') && depth == 0) depth = 1;
            else if (const auto m = opens.match(line); m.hasMatch() && depth >= 1) {
                objects << m.captured(1);
                ++depth;
            } else if (closes.match(line).hasMatch() && depth > 0) {
                if (!objects.isEmpty()) objects.removeLast();
                --depth;
            }
            continue;
        }
        const QString text = line.mid(2).trimmed();
        if (const auto m = opens.match(text); m.hasMatch()) {
            commented << m.captured(1);
            continue;
        }
        if (closes.match(text).hasMatch()) {
            if (!commented.isEmpty()) commented.removeLast();
            continue;
        }
        const auto m = member.match(text);
        if (!m.hasMatch() || depth < 1) continue;
        // The value must be JSON (a sentence in quotes is not).
        const QStringList path = objects + commented + QStringList{m.captured(1)};
        const QJsonDocument value = parseJsonc(QStringLiteral("[%1]").arg(m.captured(2)).toUtf8());
        if (!value.isArray() || value.array().size() != 1) continue;
        // Set without the // somewhere: that one applies, this is a note.
        QJsonObject at = active;
        bool set = true;
        for (qsizetype k = 0; k < path.size() && set; ++k) {
            const QJsonValue v = at.value(path[k]);
            if (k + 1 == path.size()) set = !v.isUndefined();
            else if (v.isObject()) at = v.toObject();
            else set = false;
        }
        if (set) continue;
        QJsonValue nested = value.array().first();
        for (qsizetype k = path.size() - 1; k >= 0; --k) nested = QJsonObject{{path[k], nested}};
        QStringList problems;
        const std::optional<Settings> applied =
            fromJsonc(QJsonDocument(nested.toObject()).toJson(QJsonDocument::Compact), effective, &problems);
        if (!applied || !problems.isEmpty() || *applied == effective) continue;  // not a setting, or no change
        out.append({int(i + 1), path.join(u'.'), m.captured(2), !commented.isEmpty()});
    }
    return out;
}

Theme Settings::resolveTheme(bool systemDark, const QString& settingsDir, QStringList* problems) const {
    Theme theme;
    switch (this->theme) {
    case ThemeChoice::Light: theme = Theme::builtin(false); break;
    case ThemeChoice::Dark: theme = Theme::builtin(true); break;
    case ThemeChoice::Dos: theme = Theme::dos(); break;
    case ThemeChoice::System: theme = Theme::builtin(systemDark); break;
    case ThemeChoice::Bundled: theme = Theme::bundled(themeFile).value_or(Theme::builtin(systemDark)); break;
    case ThemeChoice::File: {
        const QString path = QDir(settingsDir).absoluteFilePath(QDir::fromNativeSeparators(themeFile));
        QString error;
        const std::optional<Theme> loaded = Theme::load(path, &error, systemDark);
        if (loaded) {
            theme = *loaded;
        } else {
            if (problems) problems->append(QCoreApplication::translate("Settings", "\"theme\": cannot use %1: %2").arg(QDir::toNativeSeparators(path), error));
            theme = Theme::builtin(systemDark);
        }
        break;
    }
    }
    // Markdown settings take the place of the theme's values.
    if (markdown.maxWidth > 0) theme.markdown.maxWidth = markdown.maxWidth;
    if (!markdown.fontFamily.isEmpty()) theme.markdown.fontFamily = markdown.fontFamily;
    if (markdown.fontSize > 0) theme.markdown.fontSize = markdown.fontSize;
    return theme;
}

}  // namespace plumacode
