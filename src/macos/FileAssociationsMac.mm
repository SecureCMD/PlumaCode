// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// SYS-01 on macOS: LaunchServices, through NSWorkspace (macOS 12), by each extension's type.

#include "app/FileAssociations.h"

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

namespace fileassoc {

namespace {

NSString* ns(const QString& s) {
    return s.toNSString();
}

QString bundleIdOf(NSURL* app) {
    if (!app) return {};
    NSBundle* bundle = [NSBundle bundleWithURL:app];
    return bundle.bundleIdentifier ? QString::fromNSString(bundle.bundleIdentifier) : QString();
}

class MacSystem : public System {
public:
    QString unavailable() const override {
        NSBundle* main = NSBundle.mainBundle;
        if (!main.bundleIdentifier || ![main.bundlePath hasSuffix:@".app"])
            return QCoreApplication::translate("FileAssociations", "Only PlumaCode.app can be the default application.");
        return {};
    }

    QHash<QString, bool> defaults(const QStringList& extensions) const override {
        QHash<QString, bool> out;
        const QString mine = QString::fromNSString((NSBundle.mainBundle.bundleIdentifier ? NSBundle.mainBundle.bundleIdentifier : @""));
        for (const QString& ext : extensions) {
            UTType* type = [UTType typeWithFilenameExtension:ns(ext)];
            NSURL* app = type ? [NSWorkspace.sharedWorkspace URLForApplicationToOpenContentType:type] : nil;
            out.insert(ext, !mine.isEmpty() && bundleIdOf(app) == mine);
        }
        return out;
    }

    bool setDefault(const QString& extension, bool on, QString* error) override {
        UTType* type = [UTType typeWithFilenameExtension:ns(extension)];
        if (!type) {
            if (error) *error = QCoreApplication::translate("FileAssociations", "macOS has no type for .%1").arg(extension);
            return false;
        }
        NSWorkspace* workspace = NSWorkspace.sharedWorkspace;
        const QString mine = QString::fromNSString((NSBundle.mainBundle.bundleIdentifier ? NSBundle.mainBundle.bundleIdentifier : @""));
        NSURL* app = nil;
        if (on) {
            const QString before = bundleIdOf([workspace URLForApplicationToOpenContentType:type]);
            if (before != mine) setPreviousHandler(extension, before);
            app = NSBundle.mainBundle.bundleURL;
        } else {
            const QString before = previousHandler(extension);
            if (!before.isEmpty() && before != mine) app = [workspace URLForApplicationWithBundleIdentifier:ns(before)];
            // Nothing known to give it back to: TextEdit, which opens any text.
            if (!app) app = [workspace URLForApplicationWithBundleIdentifier:@"com.apple.TextEdit"];
            setPreviousHandler(extension, {});
        }
        if (!app) {
            if (error) *error = QCoreApplication::translate("FileAssociations", "there is no application to give .%1 back to").arg(extension);
            return false;
        }
        // The answer comes on another queue (or the main one): waited for with the events
        // running, so that it can come.
        __block bool done = false;
        __block QString failure;
        [workspace setDefaultApplicationAtURL:app
                            toOpenContentType:type
                            completionHandler:^(NSError* e) {
                              if (e) failure = QString::fromNSString(e.localizedDescription);
                              done = true;
                            }];
        QElapsedTimer clock;
        clock.start();
        while (!done && clock.elapsed() < 15000) QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (!done) failure = QCoreApplication::translate("FileAssociations", "macOS did not answer");
        if (!failure.isEmpty()) {
            if (error) *error = failure;
            return false;
        }
        return true;
    }
};

}  // namespace

System& platformSystem() {
    static MacSystem system;
    return system;
}

}  // namespace fileassoc
