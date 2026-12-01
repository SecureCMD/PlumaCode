// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QString>
#include <QStringView>

#include <optional>

namespace plumacode {

// Fuzzy matching as in Sublime's command palette and Goto Anything (B-03, B-04): the query's
// characters must appear in the text in order, ignoring case; spaces in the query match
// anything. Matches at word starts and runs of consecutive characters score higher, so "dl"
// ranks "Duplicate Line" above "Fold All" and "Delete Line" above "Undo Last".
struct FuzzyMatch {
    int score = 0;
    QList<int> positions;  // indexes in the text of the matched characters, ascending
};

// nullopt if the text does not match. An empty query matches everything with score 0.
std::optional<FuzzyMatch> fuzzyMatch(QStringView query, QStringView text);

}  // namespace plumacode
