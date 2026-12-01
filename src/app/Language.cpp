// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/Language.h"

#include <QCoreApplication>
#include <QFile>
#include <QTranslator>

namespace language {

QString choose(plumacode::Settings::Language setting, const QStringList& systemLanguages) {
    using L = plumacode::Settings::Language;
    if (setting == L::English) return QStringLiteral("en");
    if (setting == L::Spanish) return QStringLiteral("es");
    for (const QString& name : systemLanguages) {
        // "es", "es-ES", "es_419"…; the first language PlumaCode has wins.
        const QString code = name.section(u'-', 0, 0).section(u'_', 0, 0).toLower();
        if (code == u"es" || code == u"en") return code;
    }
    return QStringLiteral("en");
}

void install(const QString& code) {
    if (code == u"en") return;
    // PlumaCode's own texts, and Qt's (standard buttons, the text field's context menu…).
    for (const QString& file : {QStringLiteral("plumacode_%1"), QStringLiteral("qtbase_%1")}) {
        auto* translator = new QTranslator(QCoreApplication::instance());
        if (translator->load(file.arg(code), QStringLiteral(":/i18n")))
            QCoreApplication::installTranslator(translator);
        else
            delete translator;
    }
}

plumacode::Settings::Language fromSettingsFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return plumacode::Settings::defaults().language;
    const auto settings = plumacode::Settings::fromJsonc(file.readAll(), plumacode::Settings::defaults(), nullptr);
    return settings ? settings->language : plumacode::Settings::defaults().language;
}

}  // namespace language
