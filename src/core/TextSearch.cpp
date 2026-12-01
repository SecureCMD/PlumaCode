// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/TextSearch.h"

namespace plumacode {

namespace {

std::string_view view(QByteArrayView text) {
    return {text.data(), size_t(text.size())};
}

size_t position(qsizetype at) {
    return at < 0 ? std::string_view::npos : size_t(at);
}

TextRange fromShared(shared::TextRange r) {
    return {qsizetype(r.start), qsizetype(r.end)};
}

shared::Deadline toShared(QDeadlineTimer deadline) {
    if (deadline.isForever()) return shared::kNoDeadline;
    return std::chrono::steady_clock::now() + std::chrono::nanoseconds(std::max<qint64>(0, deadline.remainingTimeNSecs()));
}

}  // namespace

bool TextSearch::setPattern(const QString& pattern, const SearchOptions& options, QString* error) {
    std::string message;
    if (matcher_.setPattern(pattern.toUtf8().toStdString(), options, &message)) return true;
    if (error) *error = QString::fromStdString(message);
    return false;
}

bool TextSearch::forEach(QByteArrayView text, qsizetype from, qsizetype to, const std::function<bool(TextRange)>& found,
                         QDeadlineTimer deadline) const {
    return matcher_.forEach(view(text), size_t(std::max<qsizetype>(0, from)), position(to),
                            [&](shared::TextRange r) { return found(fromShared(r)); }, toShared(deadline));
}

std::optional<TextRange> TextSearch::findForward(QByteArrayView text, qsizetype from, qsizetype to) const {
    const auto r = matcher_.findForward(view(text), size_t(std::max<qsizetype>(0, from)), position(to));
    return r ? std::optional(fromShared(*r)) : std::nullopt;
}

std::optional<TextRange> TextSearch::findBackward(QByteArrayView text, qsizetype before, qsizetype limit) const {
    const auto r = matcher_.findBackward(view(text), size_t(std::max<qsizetype>(0, before)),
                                         size_t(std::max<qsizetype>(0, limit)));
    return r ? std::optional(fromShared(*r)) : std::nullopt;
}

QByteArray TextSearch::replacement(QByteArrayView text, TextRange match, const QString& replace) const {
    const std::string out = matcher_.replacement(view(text), {size_t(match.start), size_t(match.end)},
                                                 replace.toUtf8().toStdString());
    return QByteArray(out.data(), qsizetype(out.size()));
}

QList<std::pair<TextRange, QByteArray>> TextSearch::replacements(QByteArrayView text, const QString& replace,
                                                                 qsizetype from, qsizetype to) const {
    QList<std::pair<TextRange, QByteArray>> list;
    for (auto& [range, bytes] : matcher_.replacements(view(text), replace.toUtf8().toStdString(),
                                                      size_t(std::max<qsizetype>(0, from)), position(to)))
        list.append({fromShared(range), QByteArray(bytes.data(), qsizetype(bytes.size()))});
    return list;
}

}  // namespace plumacode
