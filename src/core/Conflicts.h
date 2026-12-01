// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-40: the conflict markers git leaves in a file (<<<<<<< mine, ||||||| base with diff3,
// =======, >>>>>>> theirs), found and resolved one at a time: keeping one side, or both.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QString>

namespace plumacode::conflicts {

// One conflict, by its lines (0-based).
struct Conflict {
    int start = 0;    // <<<<<<<
    int base = -1;    // |||||||, or -1 without diff3
    int middle = 0;   // =======
    int end = 0;      // >>>>>>>
    QString oursLabel;    // what follows the markers ("HEAD", "feature/x")
    QString theirsLabel;
};

// The conflicts in `text`, in order; markers that do not make a whole conflict are left out.
QList<Conflict> find(QByteArrayView text);

enum class Keep { Ours, Theirs, Both };
// The lines that replace the conflict (from its <<<<<<< line to its >>>>>>> line, both
// included), each ending with the text's line ending.
QByteArray resolution(QByteArrayView text, const Conflict& conflict, Keep keep);

}  // namespace plumacode::conflicts
