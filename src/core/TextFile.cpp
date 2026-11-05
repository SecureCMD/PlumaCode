// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/TextFile.h"

#include <QStringDecoder>
#include <QStringEncoder>

namespace plumacode {

namespace {

constexpr char kUtf8Bom[] = "\xEF\xBB\xBF";

// Decodes without dropping a U+FEFF that is part of the content. Returns false on invalid input.
bool decodeStrict(QStringConverter::Encoding encoding, QByteArrayView bytes, QString& out) {
    QStringDecoder decoder(encoding, QStringConverter::Flag::ConvertInitialBom | QStringConverter::Flag::Stateless);
    out = decoder.decode(bytes);
    return !decoder.hasError();
}

LineEnding detectLineEndings(QStringView text, bool& mixed) {
    qsizetype lf = 0;
    qsizetype crlf = 0;
    qsizetype cr = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == u'\r') {
            if (i + 1 < text.size() && text[i + 1] == u'\n') {
                ++crlf;
                ++i;
            } else {
                ++cr;
            }
        } else if (text[i] == u'\n') {
            ++lf;
        }
    }
    mixed = (lf > 0) + (crlf > 0) + (cr > 0) > 1;
    if (crlf > lf && crlf >= cr) return LineEnding::CRLF;
    if (cr > lf && cr > crlf) return LineEnding::CR;
    return LineEnding::LF;
}

QString normalizeLineEndings(const QString& text) {
    if (!text.contains(u'\r')) return text;
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == u'\r') {
            out.append(u'\n');
            if (i + 1 < text.size() && text[i + 1] == u'\n') ++i;
        } else {
            out.append(text[i]);
        }
    }
    return out;
}

}  // namespace

DecodedText decodeText(const QByteArray& bytes) {
    DecodedText result;
    QString text;
    if (bytes.startsWith(kUtf8Bom) && decodeStrict(QStringConverter::Utf8, QByteArrayView(bytes).sliced(3), text)) {
        result.format.encoding = Encoding::Utf8Bom;
    } else if (bytes.startsWith("\xFF\xFE") && bytes.size() % 2 == 0 &&
               decodeStrict(QStringConverter::Utf16LE, QByteArrayView(bytes).sliced(2), text)) {
        result.format.encoding = Encoding::Utf16LE;
    } else if (bytes.startsWith("\xFE\xFF") && bytes.size() % 2 == 0 &&
               decodeStrict(QStringConverter::Utf16BE, QByteArrayView(bytes).sliced(2), text)) {
        result.format.encoding = Encoding::Utf16BE;
    } else if (decodeStrict(QStringConverter::Utf8, bytes, text)) {
        result.format.encoding = Encoding::Utf8;
    } else {
        text = QString::fromLatin1(bytes);  // every byte maps to one character and back
        result.format.encoding = Encoding::Latin1;
    }
    result.format.lineEnding = detectLineEndings(text, result.format.mixedLineEndings);
    result.text = normalizeLineEndings(text);
    return result;
}

std::optional<DecodedText> decodeTextAs(const QByteArray& bytes, Encoding encoding) {
    DecodedText result;
    result.format.encoding = encoding;
    QString text;
    QByteArrayView body(bytes);
    switch (encoding) {
    case Encoding::Utf8:
    case Encoding::Utf8Bom:
        if (body.startsWith(kUtf8Bom)) {
            body = body.sliced(3);
            result.format.encoding = Encoding::Utf8Bom;  // saving keeps the BOM it had
        } else {
            result.format.encoding = Encoding::Utf8;
        }
        if (!decodeStrict(QStringConverter::Utf8, body, text)) return std::nullopt;
        break;
    case Encoding::Utf16LE:
    case Encoding::Utf16BE: {
        const bool le = encoding == Encoding::Utf16LE;
        if (body.startsWith(le ? "\xFF\xFE" : "\xFE\xFF")) body = body.sliced(2);
        if (body.size() % 2 != 0) return std::nullopt;
        if (!decodeStrict(le ? QStringConverter::Utf16LE : QStringConverter::Utf16BE, body, text)) return std::nullopt;
        break;
    }
    case Encoding::Latin1:
        text = QString::fromLatin1(body);
        break;
    }
    result.format.lineEnding = detectLineEndings(text, result.format.mixedLineEndings);
    result.text = normalizeLineEndings(text);
    return result;
}

bool looksBinary(QByteArrayView bytes) {
    if (bytes.startsWith("\xFF\xFE") || bytes.startsWith("\xFE\xFF")) return false;
    return bytes.first(std::min<qsizetype>(bytes.size(), 8 * 1024)).contains('\0');
}

std::optional<QByteArray> encodeText(QStringView text, const TextFormat& format) {
    QString withEndings;
    if (format.lineEnding == LineEnding::LF) {
        withEndings = text.toString();
    } else {
        const QString ending = format.lineEnding == LineEnding::CRLF ? QStringLiteral("\r\n") : QStringLiteral("\r");
        withEndings.reserve(text.size() + text.count(u'\n'));
        for (QChar c : text) {
            if (c == u'\n')
                withEndings += ending;
            else
                withEndings += c;
        }
    }

    QByteArray out;
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    switch (format.encoding) {
    case Encoding::Utf8: break;
    case Encoding::Utf8Bom: out = kUtf8Bom; break;
    case Encoding::Utf16LE:
        out = QByteArray("\xFF\xFE", 2);
        encoding = QStringConverter::Utf16LE;
        break;
    case Encoding::Utf16BE:
        out = QByteArray("\xFE\xFF", 2);
        encoding = QStringConverter::Utf16BE;
        break;
    case Encoding::Latin1:
        for (QChar c : withEndings)
            if (c.unicode() > 0xFF) return std::nullopt;
        return withEndings.toLatin1();
    }
    QStringEncoder encoder(encoding, QStringConverter::Flag::ConvertInitialBom | QStringConverter::Flag::Stateless);
    out += encoder.encode(withEndings);
    if (encoder.hasError()) return std::nullopt;
    return out;
}

const char* encodingName(Encoding encoding) {
    switch (encoding) {
    case Encoding::Utf8: return "UTF-8";
    case Encoding::Utf8Bom: return "UTF-8 with BOM";
    case Encoding::Utf16LE: return "UTF-16 LE";
    case Encoding::Utf16BE: return "UTF-16 BE";
    case Encoding::Latin1: return "Latin-1";
    }
    return "";
}

const char* lineEndingName(LineEnding ending) {
    switch (ending) {
    case LineEnding::LF: return "LF";
    case LineEnding::CRLF: return "CRLF";
    case LineEnding::CR: return "CR";
    }
    return "";
}

}  // namespace plumacode
