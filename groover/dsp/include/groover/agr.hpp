#ifndef GROOVER_AGR_HPP
#define GROOVER_AGR_HPP

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace groover {

struct GrooveNote {
    double time = 0;
    int velocity = 127;
};

struct Groove {
    std::string name;
    int grid = -1;
    double loopStart = 0, loopEnd = 0;
    std::vector<GrooveNote> notes;
    double quantize = 0, timing = 0, random = 0, velocity = 0;
};

enum class AgrError { None, Empty, Gzip, Binary, NotXml, NoGroove, NoNotes };

inline const char* agrErrorName(AgrError e) {
    switch (e) {
        case AgrError::None: return "none";
        case AgrError::Empty: return "empty";
        case AgrError::Gzip: return "gzip";
        case AgrError::Binary: return "binary";
        case AgrError::NotXml: return "not xml";
        case AgrError::NoGroove: return "no groove";
        case AgrError::NoNotes: return "no notes";
    }
    return "none";
}

inline double gridBeats(int grid) {
    switch (grid) {
        case 0: return 1.0;
        case 1: return 0.5;
        case 2: return 1.0 / 3.0;
        case 3: return 0.25;
        case 4: return 1.0 / 6.0;
        case 5: return 0.125;
        default: return 0.0;
    }
}

namespace detail {

inline bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

// Decode the five predefined XML entities in an attribute value, in a single
// left-to-right pass (so "&amp;lt;" decodes to "&lt;", not "<"). Unknown
// entities are left as written.
inline std::string decodeEntities(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size();) {
        if (in[i] == '&') {
            if (in.compare(i, 5, "&amp;") == 0) {
                out.push_back('&');
                i += 5;
            } else if (in.compare(i, 4, "&lt;") == 0) {
                out.push_back('<');
                i += 4;
            } else if (in.compare(i, 4, "&gt;") == 0) {
                out.push_back('>');
                i += 4;
            } else if (in.compare(i, 6, "&quot;") == 0) {
                out.push_back('"');
                i += 6;
            } else if (in.compare(i, 6, "&apos;") == 0) {
                out.push_back('\'');
                i += 6;
            } else {
                out.push_back('&');
                ++i;
            }
        } else {
            out.push_back(in[i]);
            ++i;
        }
    }
    return out;
}

// Numbers in .agr files always use '.' and no grouping. std::stod / std::stoi
// follow the C locale (a German locale would read "0.27" as 0), so parse by hand.
// Accepts [+-]digits[.digits][(e|E)[+-]digits]; leading whitespace is skipped.
inline bool parseDouble(const std::string& text, double& value) {
    std::size_t i = 0;
    while (i < text.size() && isSpace(text[i])) ++i;
    bool neg = false;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) neg = text[i++] == '-';
    double mant = 0.0;
    int digits = 0, frac = 0;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') { mant = mant * 10.0 + (text[i++] - '0'); ++digits; }
    if (i < text.size() && text[i] == '.') {
        ++i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') { mant = mant * 10.0 + (text[i++] - '0'); ++digits; ++frac; }
    }
    if (digits == 0) return false;
    int exp = 0;
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        std::size_t j = i + 1;
        bool eneg = false;
        if (j < text.size() && (text[j] == '+' || text[j] == '-')) eneg = text[j++] == '-';
        int e = 0, ed = 0;
        while (j < text.size() && text[j] >= '0' && text[j] <= '9' && e < 10000) { e = e * 10 + (text[j++] - '0'); ++ed; }
        if (ed > 0) exp = eneg ? -e : e;
    }
    double v = mant * std::pow(10.0, double(exp - frac));
    if (!std::isfinite(v)) return false;
    value = neg ? -v : v;
    return true;
}

inline bool parseInt(const std::string& text, int& value) {
    double v = 0.0;
    if (!parseDouble(text, v) || v < -2147483648.0 || v > 2147483647.0) return false;
    value = int(std::lround(v));
    return true;
}

// Find the next "<name" element start at or after `from`, with the '<'
// position required to be strictly before `limit` (std::string::npos means
// the end of the string). The character after the element name must be '>',
// whitespace or '/', so e.g. "<Groove" does not match "<GrooveX".
inline std::size_t findElement(const std::string& s, std::size_t from,
                               std::size_t limit, const std::string& name) {
    if (limit == std::string::npos || limit > s.size()) {
        limit = s.size();
    }
    const std::string needle = "<" + name;
    std::size_t pos = from;
    while (pos < limit) {
        std::size_t found = s.find(needle, pos);
        if (found == std::string::npos || found >= limit) {
            return std::string::npos;
        }
        std::size_t after = found + needle.size();
        if (after < s.size() &&
            (s[after] == '>' || s[after] == '/' || isSpace(s[after]))) {
            return found;
        }
        pos = found + 1;
    }
    return std::string::npos;
}

// Return the tag text starting at `start` (which points at '<'), up to and
// including the next '>'. Returns an empty string if there is no '>'.
inline std::string tagAt(const std::string& s, std::size_t start) {
    std::size_t end = s.find('>', start);
    if (end == std::string::npos) {
        return std::string();
    }
    return s.substr(start, end - start + 1);
}

// Extract attribute `name` from a tag text. The name must be preceded by
// whitespace and followed (after optional whitespace) by '=', so "Velocity"
// never matches inside "VelocityDeviation=" or "OffVelocity=". The value is
// taken from a double- or single-quoted string and entity-decoded. Returns
// false when the attribute is absent or malformed.
inline bool getAttribute(const std::string& tag, const std::string& name,
                         std::string& value) {
    std::size_t from = 0;
    while (true) {
        std::size_t pos = tag.find(name, from);
        if (pos == std::string::npos) {
            return false;
        }
        bool prevOk = pos > 0 && isSpace(tag[pos - 1]);
        std::size_t i = pos + name.size();
        while (i < tag.size() && isSpace(tag[i])) {
            ++i;
        }
        bool eqOk = i < tag.size() && tag[i] == '=';
        if (prevOk && eqOk) {
            ++i; // past '='
            while (i < tag.size() && isSpace(tag[i])) {
                ++i;
            }
            if (i < tag.size() && (tag[i] == '"' || tag[i] == '\'')) {
                char quote = tag[i];
                std::size_t start = i + 1;
                std::size_t end = tag.find(quote, start);
                if (end != std::string::npos) {
                    value = decodeEntities(tag.substr(start, end - start));
                    return true;
                }
            }
        }
        from = pos + name.size();
    }
}

// Read a "<name Value=\"...\"/>" double setting from the region
// [from, limit) of `s`. Returns false when absent or unparsable.
inline bool readDoubleSetting(const std::string& s, std::size_t from,
                              std::size_t limit, const std::string& name,
                              double& value) {
    std::size_t pos = findElement(s, from, limit, name);
    if (pos == std::string::npos) {
        return false;
    }
    std::string raw;
    if (!getAttribute(tagAt(s, pos), "Value", raw)) {
        return false;
    }
    return parseDouble(raw, value);
}

// Read a "<name Value=\"...\"/>" integer setting from the region
// [from, limit) of `s`. Returns false when absent or unparsable.
inline bool readIntSetting(const std::string& s, std::size_t from,
                           std::size_t limit, const std::string& name,
                           int& value) {
    std::size_t pos = findElement(s, from, limit, name);
    if (pos == std::string::npos) {
        return false;
    }
    std::string raw;
    if (!getAttribute(tagAt(s, pos), "Value", raw)) {
        return false;
    }
    return parseInt(raw, value);
}

} // namespace detail

inline AgrError parseAgr(const std::string& bytes, Groove& out) {
    out = Groove{};

    if (bytes.empty()) {
        return AgrError::Empty;
    }
    if (bytes.size() >= 2 &&
        static_cast<unsigned char>(bytes[0]) == 0x1f &&
        static_cast<unsigned char>(bytes[1]) == 0x8b) {
        return AgrError::Gzip;
    }
    if (bytes.size() >= 4 &&
        static_cast<unsigned char>(bytes[0]) == 0xab &&
        static_cast<unsigned char>(bytes[1]) == 0x1e &&
        static_cast<unsigned char>(bytes[2]) == 0x56 &&
        static_cast<unsigned char>(bytes[3]) == 0x78) {
        return AgrError::Binary;
    }

    // Skip an optional UTF-8 BOM, then whitespace.
    std::size_t i = 0;
    if (bytes.size() >= 3 &&
        static_cast<unsigned char>(bytes[0]) == 0xef &&
        static_cast<unsigned char>(bytes[1]) == 0xbb &&
        static_cast<unsigned char>(bytes[2]) == 0xbf) {
        i = 3;
    }
    while (i < bytes.size() && detail::isSpace(bytes[i])) {
        ++i;
    }
    if (bytes.compare(i, 5, "<?xml") != 0 &&
        bytes.compare(i, 8, "<Ableton") != 0) {
        return AgrError::NotXml;
    }

    std::size_t groovePos = detail::findElement(bytes, 0, std::string::npos, "Groove");
    if (groovePos == std::string::npos) {
        return AgrError::NoGroove;
    }

    std::size_t clipPos = detail::findElement(bytes, groovePos, std::string::npos, "Clip");

    // Groove name: the first <Name> inside <Groove>, before the <Clip>.
    std::size_t nameLimit = clipPos == std::string::npos ? std::string::npos : clipPos;
    std::size_t namePos = detail::findElement(bytes, groovePos, nameLimit, "Name");
    if (namePos != std::string::npos) {
        std::string raw;
        if (detail::getAttribute(detail::tagAt(bytes, namePos), "Value", raw)) {
            out.name = raw;
        }
    }

    // Loop: LoopStart/LoopEnd inside the first <Loop> of the clip.
    std::size_t loopFrom = clipPos == std::string::npos ? groovePos : clipPos;
    std::size_t loopPos = detail::findElement(bytes, loopFrom, std::string::npos, "Loop");
    if (loopPos != std::string::npos) {
        std::size_t loopClose = bytes.find("</Loop>", loopPos);
        std::size_t loopLimit =
            loopClose == std::string::npos ? std::string::npos : loopClose;
        double value = 0;
        if (detail::readDoubleSetting(bytes, loopPos, loopLimit, "LoopStart", value)) {
            out.loopStart = value;
        }
        if (detail::readDoubleSetting(bytes, loopPos, loopLimit, "LoopEnd", value)) {
            out.loopEnd = value;
        }
    }

    // Notes from all KeyTrack elements.
    std::size_t keyTrackPos =
        detail::findElement(bytes, groovePos, std::string::npos, "KeyTrack");
    while (keyTrackPos != std::string::npos) {
        std::size_t keyTrackClose = bytes.find("</KeyTrack>", keyTrackPos);
        std::size_t keyTrackLimit =
            keyTrackClose == std::string::npos ? std::string::npos : keyTrackClose;
        std::size_t notePos = detail::findElement(bytes, keyTrackPos, keyTrackLimit,
                                                  "MidiNoteEvent");
        while (notePos != std::string::npos) {
            std::string tag = detail::tagAt(bytes, notePos);
            std::string timeRaw, enabledRaw;
            bool hasTime = detail::getAttribute(tag, "Time", timeRaw);
            bool hasEnabled = detail::getAttribute(tag, "IsEnabled", enabledRaw);
            bool disabled = hasEnabled && enabledRaw == "false";
            if (hasTime && !disabled) {
                double time = 0;
                if (detail::parseDouble(timeRaw, time)) {
                    GrooveNote note;
                    note.time = time;
                    std::string velocityRaw;
                    if (detail::getAttribute(tag, "Velocity", velocityRaw)) {
                        int velocity = 0;
                        if (detail::parseInt(velocityRaw, velocity)) {
                            note.velocity = velocity;
                        }
                    }
                    out.notes.push_back(note);
                }
            }
            notePos = detail::findElement(bytes, notePos + 1, keyTrackLimit,
                                          "MidiNoteEvent");
        }
        if (keyTrackClose == std::string::npos) {
            break;
        }
        keyTrackPos = detail::findElement(bytes, keyTrackClose + 1,
                                          std::string::npos, "KeyTrack");
    }

    // Groove settings live only in the region after the first </Clip>; the
    // clip's own <VelocityAmount> and <Grid> block must be ignored.
    std::size_t clipClose = bytes.find("</Clip>");
    if (clipClose != std::string::npos) {
        std::size_t settingsFrom = clipClose + std::string("</Clip>").size();
        int grid = 0;
        double value = 0;
        if (detail::readIntSetting(bytes, settingsFrom, std::string::npos, "Grid", grid)) {
            out.grid = grid;
        }
        if (detail::readDoubleSetting(bytes, settingsFrom, std::string::npos,
                                      "QuantizationAmount", value)) {
            out.quantize = value;
        }
        if (detail::readDoubleSetting(bytes, settingsFrom, std::string::npos,
                                      "TimingAmount", value)) {
            out.timing = value;
        }
        if (detail::readDoubleSetting(bytes, settingsFrom, std::string::npos,
                                      "RandomAmount", value)) {
            out.random = value;
        }
        if (detail::readDoubleSetting(bytes, settingsFrom, std::string::npos,
                                      "VelocityAmount", value)) {
            out.velocity = value;
        }
    }

    std::stable_sort(out.notes.begin(), out.notes.end(),
                     [](const GrooveNote& a, const GrooveNote& b) {
                         return a.time < b.time;
                     });

    if (out.notes.empty()) {
        return AgrError::NoNotes;
    }
    return AgrError::None;
}

} // namespace groover

#endif // GROOVER_AGR_HPP
