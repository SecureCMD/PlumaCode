// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/TextFile.h"

#include <QStringDecoder>
#include <QStringEncoder>

#include <algorithm>
#include <cstring>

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

namespace {

// Strict UTF-8 validation, with the same rules as QStringDecoder: no overlong forms, no
// surrogates, nothing above U+10FFFF, no truncated or stray sequences.
bool isValidUtf8(QByteArrayView bytes) {
    const auto* p = reinterpret_cast<const uchar*>(bytes.data());
    const auto* end = p + bytes.size();
    while (p < end) {
        // ASCII runs, eight bytes at a time.
        while (end - p >= 8) {
            quint64 word;
            std::memcpy(&word, p, 8);
            if (word & 0x8080808080808080ull) break;
            p += 8;
        }
        if (p == end) break;
        const uchar c = *p;
        if (c < 0x80) {
            ++p;
            continue;
        }
        int extra;
        uint min;
        uint cp;
        if ((c & 0xE0) == 0xC0) {
            extra = 1, min = 0x80, cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2, min = 0x800, cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            extra = 3, min = 0x10000, cp = c & 0x07;
        } else {
            return false;
        }
        if (end - p <= extra) return false;
        for (int i = 1; i <= extra; ++i) {
            if ((p[i] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        p += extra + 1;
    }
    return true;
}

bool isValidUtf16(QByteArrayView body, QStringConverter::Encoding encoding, qsizetype chunkSize) {
    if (body.size() % 2 != 0) return false;
    QStringDecoder decoder(encoding, QStringConverter::Flag::ConvertInitialBom);
    for (qsizetype at = 0; at < body.size(); at += chunkSize) {
        (void)decoder.decode(body.sliced(at, std::min(chunkSize, body.size() - at)));
        if (decoder.hasError()) return false;
    }
    return true;
}

// Turns "\r\n" and "\r" into "\n" across pieces and counts each style, like detectLineEndings.
class LineEndingNormalizer {
public:
    explicit LineEndingNormalizer(bool active) : active_(active) {}

    // Returns `in` itself when it needs no change, otherwise the normalized copy in `buffer`.
    QByteArrayView process(QByteArrayView in, QByteArray& buffer) {
        if (!active_) return in;
        const char* data = in.data();
        const qsizetype size = in.size();
        if (!pendingCr_ && !std::memchr(data, '\r', size_t(size))) {
            lf_ += countLf(in);
            return in;
        }
        buffer.resize(size);
        char* out = buffer.data();
        qsizetype n = 0;
        for (qsizetype i = 0; i < size; ++i) {
            const char c = data[i];
            if (pendingCr_) {
                pendingCr_ = false;
                if (c == '\n') {
                    ++crlf_;  // its '\n' was already written for the '\r'
                    continue;
                }
                ++cr_;
            }
            if (c == '\r') {
                out[n++] = '\n';
                pendingCr_ = true;
            } else {
                if (c == '\n') ++lf_;
                out[n++] = c;
            }
        }
        buffer.resize(n);
        return buffer;
    }

    void finish(TextFormat& format) {
        if (pendingCr_) ++cr_;
        pendingCr_ = false;
        if (!active_) return;
        format.mixedLineEndings = (lf_ > 0) + (crlf_ > 0) + (cr_ > 0) > 1;
        if (crlf_ > lf_ && crlf_ >= cr_)
            format.lineEnding = LineEnding::CRLF;
        else if (cr_ > lf_ && cr_ > crlf_)
            format.lineEnding = LineEnding::CR;
        else
            format.lineEnding = LineEnding::LF;
    }

private:
    static qsizetype countLf(QByteArrayView in) {
        qsizetype count = 0;
        const char* p = in.data();
        const char* end = p + in.size();
        while ((p = static_cast<const char*>(std::memchr(p, '\n', size_t(end - p))))) {
            ++count;
            ++p;
        }
        return count;
    }

    bool active_;
    bool pendingCr_ = false;
    qsizetype lf_ = 0;
    qsizetype crlf_ = 0;
    qsizetype cr_ = 0;
};

}  // namespace

std::optional<TextFormat> decodeToUtf8(QByteArrayView bytes, const DecodeOptions& options, const Utf8Sink& sink) {
    const qsizetype chunk = std::max<qsizetype>(options.chunkSize, 16);
    TextFormat format;
    QByteArrayView body = bytes;

    // 1. Choose the encoding, with the same rules as decodeText()/decodeTextAs().
    if (options.verbatim) {
        format.encoding = Encoding::Latin1;
    } else if (options.encoding) {
        switch (*options.encoding) {
        case Encoding::Utf8:
        case Encoding::Utf8Bom:
            format.encoding = body.startsWith(kUtf8Bom) ? Encoding::Utf8Bom : Encoding::Utf8;
            if (format.encoding == Encoding::Utf8Bom) body = body.sliced(3);
            if (!isValidUtf8(body)) return std::nullopt;
            break;
        case Encoding::Utf16LE:
        case Encoding::Utf16BE: {
            const bool le = *options.encoding == Encoding::Utf16LE;
            format.encoding = *options.encoding;
            if (body.startsWith(le ? "\xFF\xFE" : "\xFE\xFF")) body = body.sliced(2);
            if (!isValidUtf16(body, le ? QStringConverter::Utf16LE : QStringConverter::Utf16BE, chunk))
                return std::nullopt;
            break;
        }
        case Encoding::Latin1: format.encoding = Encoding::Latin1; break;
        }
    } else if (bytes.startsWith(kUtf8Bom) && isValidUtf8(bytes.sliced(3))) {
        format.encoding = Encoding::Utf8Bom;
        body = bytes.sliced(3);
    } else if (bytes.startsWith("\xFF\xFE") && bytes.size() % 2 == 0 &&
               isValidUtf16(bytes.sliced(2), QStringConverter::Utf16LE, chunk)) {
        format.encoding = Encoding::Utf16LE;
        body = bytes.sliced(2);
    } else if (bytes.startsWith("\xFE\xFF") && bytes.size() % 2 == 0 &&
               isValidUtf16(bytes.sliced(2), QStringConverter::Utf16BE, chunk)) {
        format.encoding = Encoding::Utf16BE;
        body = bytes.sliced(2);
    } else if (isValidUtf8(bytes)) {
        format.encoding = Encoding::Utf8;
    } else {
        format.encoding = Encoding::Latin1;
    }

    // 2. Convert, piece by piece.
    LineEndingNormalizer normalizer(!options.verbatim);
    const qsizetype skipped = bytes.size() - body.size();  // BOM
    QByteArray converted;
    QByteArray normalized;
    auto emitPiece = [&](QByteArrayView utf8, qsizetype consumed) {
        return utf8.isEmpty() || sink(normalizer.process(utf8, normalized), skipped + consumed);
    };

    switch (format.encoding) {
    case Encoding::Utf8:
    case Encoding::Utf8Bom:
        for (qsizetype at = 0; at < body.size(); at += chunk) {
            const qsizetype size = std::min(chunk, body.size() - at);
            if (!emitPiece(body.sliced(at, size), at + size)) return std::nullopt;
        }
        break;
    case Encoding::Latin1:
        for (qsizetype at = 0; at < body.size(); at += chunk) {
            const qsizetype size = std::min(chunk, body.size() - at);
            converted.resize(size * 2);
            char* out = converted.data();
            qsizetype n = 0;
            for (const char ch : body.sliced(at, size)) {
                const auto c = static_cast<uchar>(ch);
                if (c < 0x80) {
                    out[n++] = char(c);
                } else {
                    out[n++] = char(0xC0 | (c >> 6));
                    out[n++] = char(0x80 | (c & 0x3F));
                }
            }
            converted.resize(n);
            if (!emitPiece(converted, at + size)) return std::nullopt;
        }
        break;
    case Encoding::Utf16LE:
    case Encoding::Utf16BE: {
        QStringDecoder decoder(format.encoding == Encoding::Utf16LE ? QStringConverter::Utf16LE : QStringConverter::Utf16BE,
                               QStringConverter::Flag::ConvertInitialBom);
        QString carry;  // a high surrogate whose pair is in the next piece
        for (qsizetype at = 0; at < body.size(); at += chunk) {
            const qsizetype size = std::min(chunk, body.size() - at);
            QString text = carry + decoder.decode(body.sliced(at, size));
            carry.clear();
            const bool last = at + size >= body.size();
            if (!last && !text.isEmpty() && text.back().isHighSurrogate()) {
                carry = text.back();
                text.chop(1);
            }
            if (!emitPiece(text.toUtf8(), at + size)) return std::nullopt;
        }
        break;
    }
    }
    normalizer.finish(format);
    if (options.verbatim) format = {Encoding::Latin1, LineEnding::LF, false};
    return format;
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
