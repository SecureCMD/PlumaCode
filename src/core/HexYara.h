// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-27: YARA rules, as malware analysts write them, run over the hex editor's bytes. The
// language as YARA has it, without modules (import "pe" and the like) and loops:
//
//   rule Name : tags { meta: … strings: … condition: … }
//
// Strings: text ("MZ", escapes \" \\ \n \r \t \xHH) with nocase, wide, ascii, fullword; hex
// ({ 4D 5A ?? 9? [2-4] ( 01 | 02 03 ) }); regular expressions (/abc[0-9]+/is). Conditions: and,
// or, not, parentheses; $a, #a (count), @a[i] (offset), !a[i] (length), $a at N, $a in (X..Y);
// any/all/none/N of them or of ($a, $b*); filesize, numbers (0x…, KB, MB), arithmetic, bitwise
// and comparisons; uint8/16/32 and int8/16/32 (and their "be" forms) at an offset; true,
// false, and the names of earlier rules. A string is matched once per offset, at most 10,000
// times; each becomes a PCRE2 expression over the bytes.

#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace plumacode::yara {

struct StringMatch {
    QString id;  // "$a"
    qint64 offset = 0;
    qint64 length = 0;
};

struct RuleResult {
    QString name;
    QStringList tags;
    QMap<QString, QString> meta;
    bool matched = false;
    std::vector<StringMatch> matches;  // of every string, by offset
};

struct Error {
    int line = 0;
    QString message;
};

class Rules {
public:
    Rules();
    ~Rules();
    Rules(Rules&&) noexcept;
    Rules& operator=(Rules&&) noexcept;

    // Nullopt (with `error`) when the text is not rules this understands.
    static std::optional<Rules> compile(const QString& source, Error* error = nullptr);
    int count() const;
    // Every rule's result, in order; nullopt when `progress` (0 to 1000) cancels.
    std::optional<std::vector<RuleResult>> scan(QByteArrayView data, const std::function<bool(int)>& progress = {}) const;

private:
    struct Data;
    std::unique_ptr<Data> d_;
};

}  // namespace plumacode::yara
