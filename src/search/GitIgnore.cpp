// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "search/GitIgnore.h"

namespace plumacode {

bool wildmatch(QStringView pattern, QStringView text, bool pathname) {
    return shared::wildmatch(pattern.toUtf8().toStdString(), text.toUtf8().toStdString(), pathname);
}

GitIgnore::GitIgnore(QStringView text, const QString& base)
    : base_(base), rules_(text.toUtf8().toStdString(), base.toUtf8().toStdString()) {}

GitIgnore::Match GitIgnore::match(QStringView path, bool isDir) const {
    switch (rules_.match(path.toUtf8().toStdString(), isDir)) {
    case shared::GitIgnore::Match::Ignored: return Match::Ignored;
    case shared::GitIgnore::Match::Included: return Match::Included;
    case shared::GitIgnore::Match::None: break;
    }
    return Match::None;
}

bool IgnoreRules::isIgnored(QStringView path, bool isDir) const {
    return stack_.isIgnored(path.toUtf8().toStdString(), isDir);
}

}  // namespace plumacode
