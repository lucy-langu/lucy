#pragma once
// Regular expressions that work on characters instead of bytes.
//
// Lucy strings are UTF-8. std::regex on a std::string treats every byte as one
// character, so "." matched half of a Persian letter and "\w" cut words in the
// middle. Valid UTF-8 text is converted to wide characters, matched with
// std::wregex (word and class tests use a UTF-8 locale), and the results are
// converted back. Text that is not valid UTF-8 keeps the old byte-wise behaviour.
#include <clocale>
#include <cstddef>
#include <locale>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

namespace lucy::unicode_regex {

inline bool decode_utf8(const std::string& text, std::wstring& out) {
    out.clear();
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        unsigned long cp;
        std::size_t extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else return false;
        if (i + extra >= text.size()) return false;
        for (std::size_t k = 1; k <= extra; ++k) {
            const unsigned char next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (next & 0x3F);
        }
        if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
            cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        if (sizeof(wchar_t) == 2 && cp > 0xFFFF) {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<wchar_t>(cp));
        }
        i += extra + 1;
    }
    return true;
}

inline std::string encode_utf8(const std::wstring& text, std::size_t begin = 0, std::size_t end = std::wstring::npos) {
    if (end > text.size()) end = text.size();
    std::string out;
    for (std::size_t i = begin; i < end; ++i) {
        unsigned long cp = static_cast<unsigned long>(text[i]);
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp <= 0xDBFF && i + 1 < end) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<unsigned long>(text[i + 1]) - 0xDC00);
            ++i;
        }
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) { out.push_back(static_cast<char>(0xE0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else { out.push_back(static_cast<char>(0xF0 | (cp >> 18))); out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
    }
    return out;
}

inline const std::locale& utf8_locale() {
    static const std::locale locale = [] {
        for (const char* name : {"C.UTF-8", "C.utf8", "en_US.UTF-8", "en_US.utf8"}) {
            try { return std::locale(name); } catch (...) {}
        }
        return std::locale::classic();
    }();
    return locale;
}

// std::regex backtracks, so a quantified group that itself contains a quantifier,
// like (a+)+ or (\w*)*, can take exponential time on a short non-matching input
// (a "ReDoS"). Such patterns are rejected with a clear message instead of hanging.
inline void reject_catastrophic(const std::string& pattern) {
    struct Group { bool has_quantifier = false; };
    std::vector<Group> groups;
    bool in_class = false;
    const auto is_quantifier = [&](std::size_t i) {
        if (i >= pattern.size()) return false;
        const char c = pattern[i];
        if (c == '*' || c == '+') return true;
        if (c == '{') {
            const std::size_t close = pattern.find('}', i);
            if (close == std::string::npos) return false;
            const std::string body = pattern.substr(i + 1, close - i - 1);
            if (body.empty() || body.find_first_not_of("0123456789,") != std::string::npos) return false;
            return body.find(',') != std::string::npos;  // {n,} or {n,m}: more than one repetition
        }
        return false;
    };
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if (c == '\\') { ++i; continue; }
        if (in_class) { if (c == ']') in_class = false; continue; }
        if (c == '[') { in_class = true; continue; }
        if (c == '(') { groups.emplace_back(); continue; }
        if (c == ')') {
            if (groups.empty()) continue;
            const bool inner = groups.back().has_quantifier;
            groups.pop_back();
            if (inner && is_quantifier(i + 1))
                throw std::runtime_error("RegexError: pattern repeats a group that already repeats (like (a+)+), which can take exponential time; rewrite it, for example (a+)+ as a+");
            if (inner && !groups.empty()) groups.back().has_quantifier = true;
            continue;
        }
        if (is_quantifier(i) && !groups.empty()) groups.back().has_quantifier = true;
    }
}

[[noreturn]] inline void fail(const std::regex_error& error) {
    throw std::runtime_error(std::string("RegexError: ") + error.what());
}

// "\1" .. "\9" refer to capture groups, "\\" is a backslash; "$1", "$&" and "$$"
// keep their ECMAScript meaning.
template <class Char>
std::basic_string<Char> translate_replacement(const std::basic_string<Char>& replacement) {
    std::basic_string<Char> out;
    for (std::size_t i = 0; i < replacement.size(); ++i) {
        const Char c = replacement[i];
        if (c == Char('\\') && i + 1 < replacement.size()) {
            const Char next = replacement[i + 1];
            if (next >= Char('0') && next <= Char('9')) { out.push_back(Char('$')); out.push_back(next); ++i; continue; }
            if (next == Char('\\')) { out.push_back(Char('\\')); ++i; continue; }
        }
        out.push_back(c);
    }
    return out;
}

struct Hit {
    bool found = false;
    std::size_t start = 0;   // byte offsets into the original text
    std::size_t length = 0;
};

inline bool full_match(const std::string& pattern, const std::string& text) {
    reject_catastrophic(pattern);
    try {
        std::wstring wide_pattern, wide_text;
        if (decode_utf8(pattern, wide_pattern) && decode_utf8(text, wide_text)) {
            std::wregex expression;
            expression.imbue(utf8_locale());
            expression.assign(wide_pattern);
            return std::regex_match(wide_text, expression);
        }
        return std::regex_match(text, std::regex(pattern));
    } catch (const std::regex_error& error) { fail(error); }
}

inline Hit search(const std::string& pattern, const std::string& text, bool at_start_only = false) {
    reject_catastrophic(pattern);
    const auto flags = at_start_only ? std::regex_constants::match_continuous : std::regex_constants::match_default;
    try {
        std::wstring wide_pattern, wide_text;
        Hit hit;
        if (decode_utf8(pattern, wide_pattern) && decode_utf8(text, wide_text)) {
            std::wregex expression;
            expression.imbue(utf8_locale());
            expression.assign(wide_pattern);
            std::wsmatch match;
            if (!std::regex_search(wide_text, match, expression, flags)) return hit;
            hit.found = true;
            hit.start = encode_utf8(wide_text, 0, static_cast<std::size_t>(match.position())).size();
            hit.length = encode_utf8(wide_text, static_cast<std::size_t>(match.position()),
                                     static_cast<std::size_t>(match.position() + match.length())).size();
            return hit;
        }
        std::smatch match;
        if (!std::regex_search(text, match, std::regex(pattern), flags)) return hit;
        hit.found = true;
        hit.start = static_cast<std::size_t>(match.position());
        hit.length = static_cast<std::size_t>(match.length());
        return hit;
    } catch (const std::regex_error& error) { fail(error); }
}

inline std::vector<std::string> find_all(const std::string& pattern, const std::string& text) {
    reject_catastrophic(pattern);
    std::vector<std::string> result;
    try {
        std::wstring wide_pattern, wide_text;
        if (decode_utf8(pattern, wide_pattern) && decode_utf8(text, wide_text)) {
            std::wregex expression;
            expression.imbue(utf8_locale());
            expression.assign(wide_pattern);
            for (std::wsregex_iterator it(wide_text.begin(), wide_text.end(), expression), end; it != end; ++it)
                result.push_back(encode_utf8(it->str()));
            return result;
        }
        const std::regex expression(pattern);
        for (std::sregex_iterator it(text.begin(), text.end(), expression), end; it != end; ++it) result.push_back(it->str());
        return result;
    } catch (const std::regex_error& error) { fail(error); }
}

inline std::vector<std::string> captures(const std::string& pattern, const std::string& text) {
    reject_catastrophic(pattern);
    std::vector<std::string> result;
    try {
        std::wstring wide_pattern, wide_text;
        if (decode_utf8(pattern, wide_pattern) && decode_utf8(text, wide_text)) {
            std::wregex expression;
            expression.imbue(utf8_locale());
            expression.assign(wide_pattern);
            std::wsmatch match;
            if (!std::regex_search(wide_text, match, expression)) return result;
            for (std::size_t i = 1; i < match.size(); ++i)
                result.push_back(match[i].matched ? encode_utf8(match[i].str()) : std::string());
            return result;
        }
        std::smatch match;
        if (!std::regex_search(text, match, std::regex(pattern))) return result;
        for (std::size_t i = 1; i < match.size(); ++i) result.push_back(match[i].matched ? match[i].str() : std::string());
        return result;
    } catch (const std::regex_error& error) { fail(error); }
}

inline std::vector<std::string> split(const std::string& pattern, const std::string& text) {
    reject_catastrophic(pattern);
    std::vector<std::string> result;
    try {
        std::wstring wide_pattern, wide_text;
        if (decode_utf8(pattern, wide_pattern) && decode_utf8(text, wide_text)) {
            std::wregex expression;
            expression.imbue(utf8_locale());
            expression.assign(wide_pattern);
            for (std::wsregex_token_iterator it(wide_text.begin(), wide_text.end(), expression, -1), end; it != end; ++it)
                result.push_back(encode_utf8(it->str()));
            return result;
        }
        const std::regex expression(pattern);
        for (std::sregex_token_iterator it(text.begin(), text.end(), expression, -1), end; it != end; ++it)
            result.push_back(it->str());
        return result;
    } catch (const std::regex_error& error) { fail(error); }
}

inline std::string escape(const std::string& text) {
    static const std::string metacharacters = R"(\.^$|()[]{}*+?)";
    std::string result;
    result.reserve(text.size() * 2);
    for (char c : text) {
        if (metacharacters.find(c) != std::string::npos) result.push_back('\\');
        result.push_back(c);
    }
    return result;
}

inline std::string replace(const std::string& pattern, const std::string& replacement, const std::string& text) {
    reject_catastrophic(pattern);
    try {
        std::wstring wide_pattern, wide_text, wide_replacement;
        if (decode_utf8(pattern, wide_pattern) && decode_utf8(text, wide_text) && decode_utf8(replacement, wide_replacement)) {
            std::wregex expression;
            expression.imbue(utf8_locale());
            expression.assign(wide_pattern);
            return encode_utf8(std::regex_replace(wide_text, expression, translate_replacement(wide_replacement)));
        }
        return std::regex_replace(text, std::regex(pattern), translate_replacement(replacement));
    } catch (const std::regex_error& error) { fail(error); }
}

} // namespace lucy::unicode_regex
