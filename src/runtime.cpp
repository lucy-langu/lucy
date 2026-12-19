#include "lucy/runtime.hpp"
#include "lucy/lexer.hpp"
#include "lucy/parser.hpp"
#include "lucy/phase2.hpp"
#include "lucy/repl.hpp"
#include "lucy/stdlib_native.hpp"
#include "lucy/extension.hpp"
#include "lucy/config.hpp"
#include "lucy/stack_guard.hpp"
#include "type_system.hpp"
#include "unicode_regex.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <random>
#include <regex>
#include <sstream>
#include <thread>
#include <memory>
#include <limits>
#include <set>
#include <unordered_set>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#ifdef _WIN32
#else
#include <unistd.h>
#endif
#ifdef _WIN32
#include <cstdio>
#define LUCY_POPEN _popen
#define LUCY_PCLOSE _pclose
#else
#include <cstdio>
#define LUCY_POPEN popen
#define LUCY_PCLOSE pclose
#endif
using namespace lucy;
namespace fs = std::filesystem;

// UTF-8 code-point boundaries. Lucy's String API uses Unicode code points
// (not bytes); grapheme-cluster segmentation is intentionally not implied.
static std::size_t utf8_width(const std::string& s, std::size_t i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t n = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF ? 2 :
                      c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 1);
    if (i + n > s.size()) return 1;
    for (std::size_t j = 1; j < n; ++j)
        if ((static_cast<unsigned char>(s[i+j]) & 0xC0) != 0x80) return 1;
    if (n == 3) {
        const unsigned char b = static_cast<unsigned char>(s[i+1]);
        if ((c == 0xE0 && b < 0xA0) || (c == 0xED && b >= 0xA0)) return 1;
    }
    if (n == 4) {
        const unsigned char b = static_cast<unsigned char>(s[i+1]);
        if ((c == 0xF0 && b < 0x90) || (c == 0xF4 && b >= 0x90)) return 1;
    }
    return n;
}
static std::vector<std::size_t> utf8_offsets(const std::string& s) {
    std::vector<std::size_t> offsets; offsets.push_back(0);
    for (std::size_t i=0; i<s.size();) { i += utf8_width(s, i); offsets.push_back(i); }
    return offsets;
}
static std::string utf8_reverse(const std::string& s) {
    auto o = utf8_offsets(s); std::string out; out.reserve(s.size());
    for (std::size_t i=o.size()-1; i>0; --i) out.append(s, o[i-1], o[i]-o[i-1]);
    return out;
}
static fs::path executable_path();

namespace {
// A function stored in the scope it closes over forms a shared_ptr cycle.
// When nothing outside the scope refers to either one, empty the scope.
struct ScopeRelease {
    std::shared_ptr<Environment> scope;
    ~ScopeRelease() {
        long internal = 0;
        for (const auto &entry : scope->values()) {
            const auto *function = std::get_if<Value::FunctionPtr>(&entry.second.value.data);
            if (function && function->use_count() == 1 && (*function)->closure == scope) ++internal;
        }
        if (internal > 0 && scope.use_count() == internal + 1) scope->clear();
    }
};
} // namespace
std::shared_ptr<Environment> Interpreter::make_environment(std::shared_ptr<Environment> parent)
{
    auto e = std::make_shared<Environment>(std::move(parent));
    environments_.push_back(e);
    // Keep weak references only for interpreter-shutdown cycle breaking, and prune
    // expired block/call environments periodically so the registry itself stays bounded.
    if (++environment_cleanup_counter_ >= 256) {
        environments_.erase(std::remove_if(environments_.begin(), environments_.end(),
            [](const std::weak_ptr<Environment> &entry) { return entry.expired(); }), environments_.end());
        environment_cleanup_counter_ = 0;
    }
    return e;
}
static void need(size_t got, size_t n, const std::string &name)
{
    if (got != n)
        throw std::runtime_error("ArgumentError: " + name + " expects " + std::to_string(n) + " argument(s), got " + std::to_string(got));
}
namespace {
// Upper/lower-case a UTF-8 string by character (é <-> É). Text that is not valid UTF-8
// falls back to ASCII-only conversion.
std::string change_case(const std::string& text, bool upper) {
    std::wstring wide;
    if (!unicode_regex::decode_utf8(text, wide)) return text;
    for (auto& unit : wide) {
        unsigned long cp = static_cast<unsigned long>(unit);
        // On Windows wchar_t is UTF-16. Case mappings used here are all BMP;
        // leave surrogate pairs untouched rather than corrupting supplementary text.
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        if (upper) {
            if (cp >= 'a' && cp <= 'z') cp -= 0x20;
            else if ((cp >= 0x00E0 && cp <= 0x00F6) || (cp >= 0x00F8 && cp <= 0x00FE)) cp -= 0x20;
            else if (cp == 0x00FF) cp = 0x0178;
            else if (cp >= 0x03B1 && cp <= 0x03C1) cp -= 0x20;
            else if (cp >= 0x03C3 && cp <= 0x03CB) cp -= 0x20;
            else if (cp >= 0x0430 && cp <= 0x044F) cp -= 0x20;
            else if (cp >= 0x0450 && cp <= 0x045F) cp -= 0x50;
        } else {
            if (cp >= 'A' && cp <= 'Z') cp += 0x20;
            else if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) cp += 0x20;
            else if (cp == 0x0178) cp = 0x00FF;
            else if (cp >= 0x0391 && cp <= 0x03A1) cp += 0x20;
            else if (cp >= 0x03A3 && cp <= 0x03AB) cp += 0x20;
            else if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;
            else if (cp >= 0x0400 && cp <= 0x040F) cp += 0x50;
        }
        unit = static_cast<wchar_t>(cp);
    }
    return unicode_regex::encode_utf8(wide);
}
// Adding a location or traceback must not turn a thrown instance back into plain text.
[[noreturn]] void rethrow_as(const std::exception& original, const std::string& message) {
    if (const auto thrown = dynamic_cast<const ThrownValue*>(&original)) throw ThrownValue(message, thrown->value);
    throw std::runtime_error(message);
}
constexpr unsigned long long kMaxMaterializedRange = 20000000ULL;
[[noreturn]] void range_too_large(unsigned long long items) {
    throw std::runtime_error("RangeError: a range of " + std::to_string(items) +
        " items is too large to build as an array (limit " + std::to_string(kMaxMaterializedRange) +
        "); use it directly in a for loop instead");
}
struct Arity { int min; int max; };  // max < 0 means "any number"
const std::unordered_map<std::string, Arity>& arity_table(std::string_view kind) {
    static const std::unordered_map<std::string, std::unordered_map<std::string, Arity>> tables = {
        {"array", {{"to_s",{0,0}},{"to_string",{0,0}},{"empty?",{0,0}},{"sum",{0,0}},{"min",{0,0}},{"max",{0,0}},{"take",{1,1}},{"drop",{1,1}},{"sort",{0,1}},{"include?",{1,1}},{"includes?",{1,1}},{"append",{0,-1}},{"prepend",{0,-1}},{"concat",{1,1}},{"compact",{0,0}},{"uniq",{0,0}},{"find",{1,1}},{"each_with_index",{1,1}},{"reduce",{1,2}},{"push",{0,-1}},{"pop",{0,0}},{"shift",{0,0}},{"unshift",{0,-1}},{"insert",{2,2}},{"remove_at",{1,1}},{"clear",{0,0}},{"first",{0,1}},{"last",{0,1}},{"contains",{1,1}},{"count",{0,1}},{"index",{1,1}},{"join",{1,1}},{"reverse",{0,0}},{"length",{0,0}},{"size",{0,0}},{"slice",{1,2}},{"each",{1,1}},{"map",{1,1}},{"filter",{1,1}},{"any",{1,1}},{"all",{1,1}},{"unique",{0,0}},{"flatten",{0,1}},{"chunk",{1,1}},{"group_by",{1,1}},{"find_index",{1,1}},{"sort_by",{1,1}},{"zip",{1,1}},{"shuffle",{0,0}},{"sample",{0,1}},{"partition",{1,1}},{"tally",{0,0}},{"flat_map",{1,1}}}},
        {"string", {{"to_s",{0,0}},{"to_string",{0,0}},{"empty?",{0,0}},{"capitalize",{0,0}},{"chars",{0,0}},{"to_chars",{0,0}},{"bytes",{0,0}},{"byte_length",{0,0}},{"is_blank?",{0,0}},{"is_ascii?",{0,0}},{"count",{1,1}},{"last_index_of",{1,1}},{"lines",{0,0}},{"words",{0,0}},{"remove_prefix",{1,1}},{"remove_suffix",{1,1}},{"pad_left",{1,2}},{"pad_right",{1,2}},{"index_of",{1,1}},{"upper",{0,0}},{"upcase",{0,0}},{"lower",{0,0}},{"downcase",{0,0}},{"strip",{0,0}},{"trim",{0,0}},{"contains",{1,1}},{"starts_with",{1,1}},{"ends_with",{1,1}},{"length",{0,0}},{"size",{0,0}},{"reverse",{0,0}},{"repeat",{1,1}},{"to_int",{0,0}},{"to_i",{0,0}},{"to_float",{0,0}},{"to_f",{0,0}},{"slice",{1,2}},{"char_at",{1,1}},{"split",{0,1}},{"replace",{2,2}},{"partition",{1,1}},{"center",{1,2}},{"is_digit?",{0,0}},{"is_alpha?",{0,0}}}},
        {"number", {{"abs",{0,0}},{"floor",{0,0}},{"ceil",{0,0}},{"round",{0,1}},{"sqrt",{0,0}},{"sin",{0,0}},{"cos",{0,0}},{"tan",{0,0}},{"log",{0,0}},{"to_int",{0,0}},{"to_i",{0,0}},{"to_float",{0,0}},{"to_f",{0,0}},{"to_string",{0,0}},{"to_s",{0,0}},{"is_integer?",{0,0}},{"positive?",{0,0}},{"negative?",{0,0}},{"zero?",{0,0}},{"even?",{0,0}},{"odd?",{0,0}},{"clamp",{2,2}},{"to_binary",{0,1}},{"to_hex",{0,1}},{"to_octal",{0,1}},{"pow",{1,1}},{"gcd",{1,1}},{"lcm",{1,1}},{"sign",{0,0}},{"digits",{0,0}},{"times",{1,1}},{"divmod",{1,1}}}},
        {"map", {{"get",{1,1}},{"set",{2,2}},{"has",{1,1}},{"has_key?",{1,1}},{"delete",{1,1}},{"keys",{0,0}},{"values",{0,0}},{"clear",{0,0}},{"length",{0,0}},{"size",{0,0}},{"empty?",{0,0}},{"fetch",{1,2}},{"merge",{1,1}},{"each",{1,1}},{"to_a",{0,0}},{"to_s",{0,0}},{"to_string",{0,0}},{"pick",{0,-1}},{"omit",{0,-1}},{"invert",{0,0}},{"transform_values",{1,1}},{"select",{1,1}},{"filter",{1,1}},{"reject",{1,1}}}}};
    return tables.at(std::string(kind));
}
// Shell-style glob: * ? [abc] [a-z] [!x] inside one path segment, and ** for any
// number of directories. Hidden files only match when the pattern says so.
bool glob_match_segment(const std::string &pattern, std::size_t p, const std::string &name, std::size_t n)
{
    lucy::check_stack();
    while (p < pattern.size())
    {
        const char c = pattern[p];
        if (c == '*')
        {
            while (p < pattern.size() && pattern[p] == '*') ++p;
            if (p == pattern.size()) return true;
            for (std::size_t k = n; k <= name.size(); ++k)
                if (glob_match_segment(pattern, p, name, k)) return true;
            return false;
        }
        if (n >= name.size()) return false;
        if (c == '?') { ++p; ++n; continue; }
        if (c == '[')
        {
            std::size_t q = p + 1;
            const bool negate = q < pattern.size() && (pattern[q] == '!' || pattern[q] == '^');
            if (negate) ++q;
            bool matched = false, closed = false;
            for (bool first = true; q < pattern.size(); first = false)
            {
                if (pattern[q] == ']' && !first) { closed = true; break; }
                const unsigned char low = static_cast<unsigned char>(pattern[q]);
                if (q + 2 < pattern.size() && pattern[q + 1] == '-' && pattern[q + 2] != ']')
                {
                    const unsigned char high = static_cast<unsigned char>(pattern[q + 2]);
                    if (static_cast<unsigned char>(name[n]) >= low && static_cast<unsigned char>(name[n]) <= high) matched = true;
                    q += 3;
                }
                else
                {
                    if (static_cast<unsigned char>(name[n]) == low) matched = true;
                    ++q;
                }
            }
            if (!closed) { if (name[n] != '[') return false; ++p; ++n; continue; }
            if (matched == negate) return false;
            p = q + 1; ++n;
            continue;
        }
        if (c != name[n]) return false;
        ++p; ++n;
    }
    return n == name.size();
}

void glob_walk(const fs::path &directory, const std::vector<std::string> &segments, std::size_t index,
               const std::string &prefix, std::vector<std::string> &out)
{
    lucy::check_stack();
    if (out.size() > 1000000) throw std::runtime_error("GlobError: more than 1000000 matches");
    if (index == segments.size()) { out.push_back(prefix); return; }
    const std::string &segment = segments[index];
    const bool last = index + 1 == segments.size();
    const auto join = [&](const std::string &name) { return prefix.empty() ? name : (prefix.back() == '/' ? prefix + name : prefix + "/" + name); };
    std::error_code ec;
    if (segment == "**")
    {
        glob_walk(directory, segments, index + 1, prefix, out);  // zero directories
        for (fs::directory_iterator it(directory.empty() ? fs::path(".") : directory, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
        {
            const std::string name = it->path().filename().string();
            if (!name.empty() && name[0] == '.') continue;
            std::error_code type_ec;
            if (it->is_directory(type_ec) && !it->is_symlink(type_ec))
                glob_walk(it->path(), segments, index, join(name), out);
        }
        return;
    }
    const bool literal = segment.find_first_of("*?[") == std::string::npos;
    if (literal)
    {
        const fs::path next = directory.empty() ? fs::path(segment) : directory / segment;
        if (fs::exists(next, ec)) {
            if (last) out.push_back(join(segment));
            else if (fs::is_directory(next, ec)) glob_walk(next, segments, index + 1, join(segment), out);
        }
        return;
    }
    for (fs::directory_iterator it(directory.empty() ? fs::path(".") : directory, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
    {
        const std::string name = it->path().filename().string();
        if (!name.empty() && name[0] == '.' && segment[0] != '.') continue;
        if (!glob_match_segment(segment, 0, name, 0)) continue;
        if (last) out.push_back(join(name));
        else
        {
            std::error_code type_ec;
            if (it->is_directory(type_ec)) glob_walk(it->path(), segments, index + 1, join(name), out);
        }
    }
}

std::vector<std::string> glob_paths(const std::string &pattern)
{
    // fs.join() uses the native Windows separator. The glob walker operates
    // on '/'-separated segments, so normalize Windows paths before parsing;
    // otherwise patterns such as tests\\**\\*.lucy are treated as one
    // literal filename and Paw silently discovers zero tests on Windows.
    std::string normalized = pattern;
#ifdef _WIN32
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
#endif
    std::vector<std::string> segments;
    std::string current;
    std::string prefix;
    fs::path start;
    std::size_t i = 0;
    if (!normalized.empty() && normalized[0] == '/') { start = "/"; prefix = "/"; i = 1; }
    for (; i < normalized.size(); ++i)
    {
        if (normalized[i] == '/') { if (!current.empty()) segments.push_back(current); current.clear(); }
        else current.push_back(normalized[i]);
    }
    if (!current.empty()) segments.push_back(current);
    std::vector<std::string> out;
    if (segments.empty()) return out;
    glob_walk(start, segments, 0, prefix, out);
    return out;
}

// Names of the built-in methods of one kind, from the same table that checks arguments.
std::vector<std::string> method_names(const char* kind) {
    std::vector<std::string> names;
    for (const auto& entry : arity_table(kind)) names.push_back(entry.first);
    std::sort(names.begin(), names.end());
    return names;
}
// Built-in methods must reject the wrong number of arguments instead of ignoring them.
void check_method_arity(const char* kind, const std::string& name, std::size_t argc) {
    const auto& table = arity_table(kind);
    const auto it = table.find(name);
    if (it == table.end()) return;
    const Arity a = it->second;
    const bool low = argc < static_cast<std::size_t>(a.min);
    const bool high = a.max >= 0 && argc > static_cast<std::size_t>(a.max);
    if (!low && !high) return;
    std::string expected = a.max < 0 ? std::to_string(a.min) + " or more"
                         : a.min == a.max ? std::to_string(a.min)
                         : std::to_string(a.min) + " to " + std::to_string(a.max);
    throw std::runtime_error("ArgumentError: " + name + " expects " + expected + " argument(s), got " + std::to_string(argc));
}
} // namespace

static const std::string &string_arg(const Value &value, std::size_t position)
{
    if (auto text = std::get_if<std::string>(&value.data)) return *text;
    throw std::runtime_error("TypeError: expected string for argument " + std::to_string(position) + ", got " + value.type_name());
}
static double num(const Value &v, const std::string &op)
{
    if (auto p = std::get_if<long long>(&v.data))
        return (double)*p;
    if (auto p = std::get_if<double>(&v.data))
        return *p;
    throw std::runtime_error("TypeError: operator '" + op + "' requires a number, got " + v.type_name());
}
static bool checked_add_i64(long long a, long long b, long long &out) {
    if ((b > 0 && a > std::numeric_limits<long long>::max() - b) ||
        (b < 0 && a < std::numeric_limits<long long>::min() - b)) return true;
    out = a + b; return false;
}
static bool checked_sub_i64(long long a, long long b, long long &out) {
    if ((b < 0 && a > std::numeric_limits<long long>::max() + b) ||
        (b > 0 && a < std::numeric_limits<long long>::min() + b)) return true;
    out = a - b; return false;
}
static bool checked_mul_i64(long long a, long long b, long long &out) {
    if (a == 0 || b == 0) { out = 0; return false; }
    if ((a == -1 && b == std::numeric_limits<long long>::min()) ||
        (b == -1 && a == std::numeric_limits<long long>::min())) return true;
    if (a > 0) {
        if (b > 0) { if (a > std::numeric_limits<long long>::max() / b) return true; }
        else { if (b < std::numeric_limits<long long>::min() / a) return true; }
    } else {
        if (b > 0) { if (a < std::numeric_limits<long long>::min() / b) return true; }
        else { if (a < std::numeric_limits<long long>::max() / b) return true; }
    }
    out = a * b; return false;
}
static long long integer(const Value &v, const std::string &op)
{
    if (auto p = std::get_if<long long>(&v.data))
        return *p;
    if (auto p = std::get_if<double>(&v.data)) {
        if (!std::isfinite(*p) || *p < -9223372036854775808.0 || *p >= 9223372036854775808.0)
            throw std::runtime_error("OverflowError: cannot convert non-finite or out-of-range number to integer for '" + op + "'");
        return static_cast<long long>(*p);
    }
    throw std::runtime_error("TypeError: operator '" + op + "' requires an integer, got " + v.type_name());
}

void Interpreter::register_native_function(const std::string &module, const std::string &name, NativeFunction fn)
{
    if (module.empty() || name.empty())
        throw std::runtime_error("ExtensionError: module and function names cannot be empty");
    auto f = std::make_shared<Function>();
    f->name = module + "." + name;
    f->native = [this, fn = std::move(fn)](const std::vector<Value> &args) -> Value {
        return fn(*this, args);
    };
    native_modules_[module][name] = Value(f);
}

void Interpreter::register_native_constant(const std::string &module, const std::string &name, Value value)
{
    if (module.empty() || name.empty())
        throw std::runtime_error("ExtensionError: module and constant names cannot be empty");
    native_modules_[module][name] = std::move(value);
}

Value Interpreter::make_native_function(const std::string &name, NativeFunction fn)
{
    auto f = std::make_shared<Function>();
    f->name = name;
    f->native = [this, fn = std::move(fn)](const std::vector<Value> &args) -> Value {
        return fn(*this, args);
    };
    return Value(f);
}

Interpreter::~Interpreter()
{
    Value::clear_instance_formatter(this);
    for (auto &weak_environment : environments_)
        if (auto environment = weak_environment.lock()) environment->clear();
    environments_.clear();
    native_modules_.clear();
    loaded_extensions_.clear();
    extension_handles_.clear();
    globals_.reset();
    env_.reset();
}
Interpreter::Interpreter(std::vector<std::string> argv)
    : globals_(nullptr), env_(nullptr)
{
    if (const char *depth = std::getenv("LUCY_MAX_CALL_DEPTH")) {
        try { auto parsed = std::stoull(depth); if (parsed > 0 && parsed <= 100000) max_call_depth_ = static_cast<std::size_t>(parsed); } catch (...) {}
    }
    globals_ = make_environment(nullptr);
    env_ = globals_;

    install_builtins();
    install_builtin_type_classes();

    globals_->define("PI", 3.141592653589793, true);
    globals_->define("E", 2.718281828459045, true);
    globals_->define("VERSION", "2.1.0", true);
    const auto runtime_config = config::load(fs::current_path(), executable_path());
    globals_->define("REPL_PROMPT", runtime_config.get("repl.prompt", "lucy> "), true);
    globals_->define("REPL_CONTINUATION_PROMPT", runtime_config.get("repl.continuation_prompt", "... "), true);

#ifdef _WIN32
    globals_->define("PLATFORM", std::string("windows"), true);
#elif __APPLE__
    globals_->define("PLATFORM", std::string("macos"), true);
#elif __linux__
    globals_->define("PLATFORM", std::string("linux"), true);
#else
    globals_->define("PLATFORM", std::string("unix"), true);
#endif

    // ARGV follows Ruby's convention: it contains arguments after the source file.
    auto arguments = std::make_shared<Array>();
    for (const auto &argument : argv)
    {
        arguments->emplace_back(argument);
    }

    // Keep both spellings backed by the same mutable array.
    globals_->define("ARGV", Value(arguments), true);
    globals_->define("argv", Value(arguments), true);

    load_standard_modules();
    define_prelude();
    // println, str(), interpolation and array printing use a class's to_s().
    Value::set_instance_formatter(
        [](void *owner, const Value &value, std::string &out) -> bool {
            auto *self = static_cast<Interpreter *>(owner);
            const auto *instance = std::get_if<Value::InstancePtr>(&value.data);
            if (!instance || !*instance) return false;
            for (auto klass = (*instance)->klass; klass; klass = klass->parent)
                if (klass->methods.count("to_s")) {
                    const Value text = self->call(self->member_get(value, "to_s"), {});
                    out = std::holds_alternative<std::string>(text.data) ? std::get<std::string>(text.data) : text.to_string();
                    return true;
                }
            return false;
        },
        this);
}

// Exception classes that user code can extend: `class MyError < Exception {}`,
// then `throw MyError.new("text")` and `catch MyError as error`.
void Interpreter::define_prelude()
{
    static const char *source = R"LUCY(
class Exception {
    func initialize(message = "") { self.message = message }
    func to_s() { return str(self.message) }
}
class RuntimeError < Exception {}
class ValueError < Exception {}
class TypeError < Exception {}
class ArgumentError < Exception {}
class IOError < Exception {}
class NotImplementedError < Exception {}
)LUCY";
    Lexer lexer(source);
    Parser parser(lexer.scan());
    run(parser.parse());
}

void Interpreter::install_builtin_type_classes()
{
    static const char* names[] = {
        "Object", "Nil", "Bool", "Int", "Double", "Number",
        "String", "Array", "Map", "Function", "Class", "Instance", "Native",
        "File", "Dir", "Path"
    };

    for (const char* name : names)
    {
        auto klass = std::make_shared<Class>();
        klass->name = name;
        builtin_type_classes_[name] = klass;
        globals_->define(name, Value(klass), true);
    }
}

void Interpreter::load_standard_modules()
{
    // Standard modules are part of the Lucy runtime environment.
    // Users may use `fs.read(...)`, `text.upper(...)`, etc. without importing them.
    static const char* modules[] = {
        "app", "crypto", "data", "flow", "fs", "http", "math",
        "random", "repl", "result", "runtime", "set", "sqlite",
        "system", "text", "time"
    };

    for (const char* module : modules)
    {
        try
        {
            ImportStmt statement(module);
            import_module(statement);
        }
        catch (const std::exception& error)
        {
            // Optional facilities such as SQLite may be unavailable in a build.
            // Keep the interpreter usable and let explicit use report the real error.
            if (std::string(module) == "sqlite")
                continue;
            throw std::runtime_error(std::string("StandardLibraryError: failed to load module '") + module + "': " + error.what());
        }
    }

    // File, Dir, and Path are core singleton-like classes. Their class methods are
    // backed by the same public stdlib functions as fs/system; users can extend or
    // replace those methods with `class File { func ... }` without a second facade.
    auto install_core_api = [this](const char* class_name, const char* module_name,
                                   const std::vector<std::pair<std::string, std::string>>& mapping) {
        auto class_it = builtin_type_classes_.find(class_name);
        if (class_it == builtin_type_classes_.end())
            throw std::runtime_error(std::string("InternalError: missing core class '") + class_name + "'");
        Value module_value = globals_->get(module_name);
        auto instance = std::get_if<Value::InstancePtr>(&module_value.data);
        if (!instance)
            throw std::runtime_error(std::string("StandardLibraryError: '") + module_name + "' is not a module object");
        for (const auto& entry : mapping) {
            auto found = (*instance)->fields.find(entry.second);
            if (found == (*instance)->fields.end())
                throw std::runtime_error(std::string("StandardLibraryError: missing standard API '") + module_name + "." + entry.second + "'");
            class_it->second->methods.insert_or_assign(entry.first, found->second);
        }
    };

    install_core_api("Dir", "system", {{"cwd", "cwd"}, {"pwd", "cwd"}});
    install_core_api("Dir", "fs", {{"chdir", "chdir"}});
    install_core_api("Dir", "fs", {{"entries", "entries"}, {"files", "files"},
        {"dirs", "dirs"}, {"exist", "exists"}, {"exists", "exists"},
        {"mkdir", "mkdir"}, {"rmdir", "rmdir"}, {"empty", "empty"},
        {"glob", "glob"}, {"walk", "walk"}});
    install_core_api("File", "fs", {{"read", "read"}, {"write", "write"},
        {"append", "append"}, {"read_lines", "read_lines"}, {"write_lines", "write_lines"},
        {"exist", "exists"}, {"exists", "exists"}, {"size", "size"},
        {"delete", "remove"}, {"remove", "remove"}, {"copy", "copy"},
        {"move", "move"}, {"touch", "touch"}, {"open", "open"}});
    install_core_api("Path", "fs", {{"join", "join"}, {"absolute", "absolute"},
        {"expand", "expand"}, {"basename", "basename"}, {"dirname", "dirname"},
        {"extension", "extension"}, {"stem", "stem"}});

}

void Interpreter::install_builtins()
{
    builtins_["print"] = [&](const std::vector<Value> &a)
    {for(size_t i=0;i<a.size();++i){if(i)std::cout<<' ';std::cout<<a[i].to_string();}return Value{}; };
    builtins_["println"] = [&](const std::vector<Value> &a)
    {for(size_t i=0;i<a.size();++i){if(i)std::cout<<' ';std::cout<<a[i].to_string();}std::cout<<'\n';return Value{}; };
    builtins_["input"] = [](const std::vector<Value> &a)
    {if(a.size()>1)throw std::runtime_error("ArgumentError: input expects 0 or 1 argument(s)");if(!a.empty())std::cout<<a[0].to_string();std::string s;std::getline(std::cin,s);return Value(s); };
    // The terminal editor is a narrow host adapter. REPL policy, commands,
    // multiline handling, help and evaluation live in stdlib/repl_cli.lucy.
    builtins_["__repl_read_line"] = [this](const std::vector<Value>& a) -> Value {
        if (a.size() != 1) throw std::runtime_error("ArgumentError: __repl_read_line expects 1 argument(s)");
        if (!repl_editor_) repl_editor_ = std::make_unique<ReplLineEditor>();
        std::string line;
        if (!repl_editor_->read_line(a[0].to_string(), line,
                [this](const std::string& input) { return completion_candidates(input); })) return Value{};
        return Value(std::move(line));
    };
    builtins_["__repl_eval"] = [this](const std::vector<Value>& a) -> Value {
        if (a.size() != 1) throw std::runtime_error("ArgumentError: __repl_eval expects 1 argument(s)");
        Lexer lexer(string_arg(a[0], 1));
        Parser parser(lexer.scan());
        const auto previous_environment = env_;
        const std::string previous_file = current_file_;
        env_ = globals_;
        current_file_.clear();
        try {
            Value result = run(parser.parse(), true);
            env_ = previous_environment;
            current_file_ = previous_file;
            return result;
        } catch (...) {
            env_ = previous_environment;
            current_file_ = previous_file;
            throw;
        }
    };
    builtins_["__repl_history"] = [this](const std::vector<Value>& a) -> Value {
        if (!a.empty()) throw std::runtime_error("ArgumentError: __repl_history expects no arguments");
        if (repl_editor_) repl_editor_->print_history();
        return Value{};
    };
    builtins_["exit"] = [](const std::vector<Value> &a) -> Value
    { if (a.size() > 1) throw std::runtime_error("ArgumentError: exit expects 0 or 1 argument(s)"); int code = 0; if (!a.empty()) code = static_cast<int>(integer(a[0], "exit")); std::exit(code); };
    builtins_["len"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"len");if(auto p=std::get_if<std::string>(&a[0].data))return Value((long long)(utf8_offsets(*p).size()-1));if(auto p=std::get_if<Value::ArrayPtr>(&a[0].data))return Value((long long)(*p)->size());if(auto p=std::get_if<Value::MapPtr>(&a[0].data))return Value((long long)(*p)->size());throw std::runtime_error("TypeError: len expects string, array, or map"); };
    builtins_["str"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"str");return Value(a[0].to_string()); };
    builtins_["int"] = [](const std::vector<Value> &a)
    {
        if(a.empty() || a.size() > 2) throw std::runtime_error("ArgumentError: int expects 1 or 2 argument(s)");
        if(auto p=std::get_if<long long>(&a[0].data)) return Value(*p);
        if(auto p=std::get_if<double>(&a[0].data)) {
            if (!std::isfinite(*p) || static_cast<long double>(*p) < static_cast<long double>(std::numeric_limits<long long>::min()) || static_cast<long double>(*p) > static_cast<long double>(std::numeric_limits<long long>::max()))
                throw std::runtime_error("OverflowError: int() value is outside the integer range");
            return Value(static_cast<long long>(*p));
        }
        if(auto p=std::get_if<std::string>(&a[0].data)) {
            int base = 10;
            if(a.size()==2) {
                long long b = integer(a[1], "int");
                if(b < 2 || b > 36) throw std::runtime_error("ValueError: int base must be between 2 and 36");
                base = static_cast<int>(b);
            }
            try {
                std::size_t pos = 0;
                long long value = std::stoll(*p, &pos, base);
                if(pos != p->size()) throw std::invalid_argument("trailing characters");
                return Value(value);
            } catch(...) {
                throw std::runtime_error("ValueError: cannot convert '"+*p+"' to int with base "+std::to_string(base));
            }
        }
        throw std::runtime_error("TypeError: int expects a number or numeric string");
    };
    auto format_integer_base = [](long long value, int base, long long width, const char* name) -> Value {
        if(width < 0) throw std::runtime_error(std::string("ValueError: ")+name+" width cannot be negative");
        bool negative = value < 0;
        unsigned long long magnitude = negative
            ? static_cast<unsigned long long>(-(value + 1)) + 1ULL
            : static_cast<unsigned long long>(value);
        const char* digits = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        std::string out;
        do {
            out.push_back(digits[magnitude % static_cast<unsigned long long>(base)]);
            magnitude /= static_cast<unsigned long long>(base);
        } while(magnitude != 0);
        std::reverse(out.begin(), out.end());
        if(width > static_cast<long long>(out.size())) out.insert(0, static_cast<std::size_t>(width - out.size()), '0');
        if(negative) out.insert(out.begin(), '-');
        return Value(std::move(out));
    };
    builtins_["bin"] = [format_integer_base](const std::vector<Value> &a) -> Value
    {if(a.empty() || a.size()>2) throw std::runtime_error("ArgumentError: bin expects 1 or 2 argument(s)"); long long width=a.size()==2?integer(a[1],"bin"):0; return format_integer_base(integer(a[0],"bin"),2,width,"bin");};
    builtins_["hex"] = [format_integer_base](const std::vector<Value> &a) -> Value
    {if(a.empty() || a.size()>2) throw std::runtime_error("ArgumentError: hex expects 1 or 2 argument(s)"); long long width=a.size()==2?integer(a[1],"hex"):0; return format_integer_base(integer(a[0],"hex"),16,width,"hex");};
    builtins_["oct"] = [format_integer_base](const std::vector<Value> &a) -> Value
    {if(a.empty() || a.size()>2) throw std::runtime_error("ArgumentError: oct expects 1 or 2 argument(s)"); long long width=a.size()==2?integer(a[1],"oct"):0; return format_integer_base(integer(a[0],"oct"),8,width,"oct");};
    builtins_["float"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"float");if(auto p=std::get_if<double>(&a[0].data))return Value(*p);if(auto p=std::get_if<long long>(&a[0].data))return Value((double)*p);if(auto p=std::get_if<std::string>(&a[0].data))try{std::size_t used=0;double value=std::stod(*p,&used);while(used<p->size()&&std::isspace(static_cast<unsigned char>((*p)[used])))++used;if(used!=p->size()||!std::isfinite(value))throw std::invalid_argument("trailing or non-finite value");return Value(value);}catch(...){throw std::runtime_error("ValueError: cannot convert '"+*p+"' to float");}throw std::runtime_error("TypeError: float expects a number or numeric string"); };
    builtins_["type"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"type");return Value(a[0].type_name()); };
    builtins_["typeof"] = builtins_["type"];
    builtins_["range"] = [](const std::vector<Value> &a)
    {if(a.empty()||a.size()>3)throw std::runtime_error("ArgumentError: range expects 1 to 3 arguments");long long start=0,stop=0,step=1;if(a.size()==1)stop=integer(a[0],"range");else{start=integer(a[0],"range");stop=integer(a[1],"range");if(a.size()==3)step=integer(a[2],"range");}if(step==0)throw std::runtime_error("ValueError: range step cannot be zero");Array r;
    {const unsigned long long span=step>0?(stop>start?static_cast<unsigned long long>(stop)-static_cast<unsigned long long>(start):0ULL):(start>stop?static_cast<unsigned long long>(start)-static_cast<unsigned long long>(stop):0ULL);
    const unsigned long long magnitude=step>0?static_cast<unsigned long long>(step):0ULL-static_cast<unsigned long long>(step);
    const unsigned long long items=span==0?0ULL:(span-1)/magnitude+1;
    if(items>kMaxMaterializedRange) range_too_large(items);
    r.reserve(static_cast<size_t>(items));}
    if(step>0)for(long long i=start;i<stop;i+=step)r.emplace_back(i);else for(long long i=start;i>stop;i+=step)r.emplace_back(i);return Value(std::move(r)); };
    builtins_["sum"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"sum");auto p=std::get_if<Value::ArrayPtr>(&a[0].data);if(!p)throw std::runtime_error("TypeError: sum expects an array");bool all_int=true;long long total=0;for(const auto&v:**p){auto iv=std::get_if<long long>(&v.data);if(!iv){all_int=false;break;}long long next=0;if(checked_add_i64(total,*iv,next))throw std::runtime_error("OverflowError: integer sum overflow");total=next;}if(all_int)return Value(total);double r=0;for(const auto&v:**p)r+=num(v,"sum");return Value(r); };
    builtins_["min"] = [](const std::vector<Value> &a)
    {if(a.empty())throw std::runtime_error("ArgumentError: min expects at least one argument");double r=num(a[0],"min");for(size_t i=1;i<a.size();++i)r=std::min(r,num(a[i],"min"));return Value(r); };
    builtins_["max"] = [](const std::vector<Value> &a)
    {if(a.empty())throw std::runtime_error("ArgumentError: max expects at least one argument");double r=num(a[0],"max");for(size_t i=1;i<a.size();++i)r=std::max(r,num(a[i],"max"));return Value(r); };
    builtins_["abs"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"abs");if(auto iv=std::get_if<long long>(&a[0].data)){if(*iv==std::numeric_limits<long long>::min())throw std::runtime_error("OverflowError: abs integer overflow");return Value(*iv<0?-*iv:*iv);}return Value(std::fabs(num(a[0],"abs"))); };
    builtins_["sqrt"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"sqrt");double x=num(a[0],"sqrt");if(x<0)throw std::runtime_error("ValueError: sqrt domain error");return Value(std::sqrt(x)); };
    const std::vector<std::pair<std::string, double (*)(double)>> unary_math_functions{
        {"sin", std::sin}, {"cos", std::cos}, {"tan", std::tan},
        {"exp", std::exp}, {"floor", std::floor}, {"ceil", std::ceil}};
    for (const auto &entry : unary_math_functions) {
        const std::string name = entry.first;
        const auto fn = entry.second;
        builtins_[name] = [fn, name](const std::vector<Value> &a)
        {need(a.size(),1,name);return Value(fn(num(a[0],name))); };
    }
    builtins_["log"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"log");double x=num(a[0],"log");if(x<=0)throw std::runtime_error("ValueError: log domain error");return Value(std::log(x)); };
    builtins_["log10"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"log10");double x=num(a[0],"log10");if(x<=0)throw std::runtime_error("ValueError: log10 domain error");return Value(std::log10(x)); };
    builtins_["exp"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"exp");return Value(std::exp(num(a[0],"exp"))); };
    builtins_["pow"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"pow");return Value(std::pow(num(a[0],"pow"),num(a[1],"pow"))); };
    builtins_["assert"] = [](const std::vector<Value> &a)
    {if(a.empty()||a.size()>2)throw std::runtime_error("ArgumentError: assert expects 1 or 2 arguments");if(!a[0].is_truthy())throw std::runtime_error("AssertionError: "+(a.size()==2?a[1].to_string():"assertion failed"));return Value{}; };
    builtins_["read_file"] = [this](const std::vector<Value> &a)
    {need(a.size(),1,"read_file");return Value(read_file(string_arg(a[0], 1))); };
    builtins_["write_file"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"write_file");std::ofstream f(string_arg(a[0], 1));if(!f)throw std::runtime_error("IOError: cannot write file");f<<string_arg(a[1], 2);return Value{}; };
    builtins_["exists"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"exists");return Value(fs::exists(string_arg(a[0], 1))); };
    builtins_["cwd"] = [](const std::vector<Value> &a)
    {need(a.size(),0,"cwd");return Value(fs::current_path().string()); };
    builtins_["getenv"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"getenv");const char*p=std::getenv(string_arg(a[0], 1).c_str());return p?Value(std::string(p)):Value{}; };
    builtins_["sleep"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"sleep");std::this_thread::sleep_for(std::chrono::milliseconds(integer(a[0],"sleep")));return Value{}; };
    builtins_["millis"] = [](const std::vector<Value> &a)
    {need(a.size(),0,"millis");static auto start=std::chrono::steady_clock::now();return Value((long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count()); };
    builtins_["__io_write"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"IO.write");std::cout<<a[0].to_string();return a[0]; };
    builtins_["__io_read"] = [](const std::vector<Value> &a)
    {if(a.size()>1)throw std::runtime_error("ArgumentError: IO.read expects 0 or 1 argument");if(!a.empty()){std::cout<<a[0].to_string();std::cout.flush();}std::string s;std::getline(std::cin,s);return Value(s); };
    builtins_["__file_read"] = [this](const std::vector<Value> &a)
    {need(a.size(),1,"File.read");return Value(read_file(string_arg(a[0], 1))); };
    builtins_["__file_write"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"File.write");std::ofstream f(string_arg(a[0], 1),std::ios::binary|std::ios::trunc);if(!f)throw std::runtime_error("IOError: cannot write file '"+string_arg(a[0], 1)+"'");f<<string_arg(a[1], 2);return Value(true); };
    builtins_["__file_append"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"File.append");std::ofstream f(string_arg(a[0], 1),std::ios::binary|std::ios::app);if(!f)throw std::runtime_error("IOError: cannot append file '"+string_arg(a[0], 1)+"'");f<<string_arg(a[1], 2);return Value(true); };
    builtins_["__file_exists"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"File.exists");return Value(fs::exists(string_arg(a[0], 1))&&fs::is_regular_file(string_arg(a[0], 1))); };
    builtins_["__file_size"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"File.size");auto p=string_arg(a[0], 1);if(!fs::is_regular_file(p))throw std::runtime_error("IOError: not a regular file: '"+p+"'");return Value((long long)fs::file_size(p)); };
    builtins_["__file_delete"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"File.delete");auto p=string_arg(a[0], 1);if(!fs::exists(p))return Value(false);if(!fs::remove(p))throw std::runtime_error("IOError: cannot delete file '"+p+"'");return Value(true); };
    builtins_["__file_lines"] = [this](const std::vector<Value> &a)
    {need(a.size(),1,"File.lines");std::istringstream in(read_file(string_arg(a[0], 1)));Array r;std::string line;while(std::getline(in,line))r.emplace_back(line);return Value(std::move(r)); };
    builtins_["__file_copy"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"File.copy");auto s=string_arg(a[0], 1),d=string_arg(a[1], 2);std::error_code ec;fs::copy_file(s,d,fs::copy_options::overwrite_existing,ec);if(ec)throw std::runtime_error("IOError: cannot copy file: "+ec.message());return Value(d); };
    builtins_["__file_move"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"File.move");auto s=string_arg(a[0], 1),d=string_arg(a[1], 2);std::error_code ec;fs::rename(s,d,ec);if(ec)throw std::runtime_error("IOError: cannot move file: "+ec.message());return Value(d); };
    builtins_["__file_replace"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 2, "File.replace");
        const fs::path source(string_arg(a[0], 1));
        const fs::path destination(string_arg(a[1], 2));
#ifdef _WIN32
        if (!MoveFileExW(source.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("IOError: cannot atomically replace file (Windows error " + std::to_string(GetLastError()) + ")");
#else
        std::error_code ec;
        fs::rename(source, destination, ec);
        if (ec) throw std::runtime_error("IOError: cannot atomically replace file: " + ec.message());
#endif
        return Value(destination.string());
    };
    builtins_["__file_touch"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"File.touch");auto p=string_arg(a[0], 1);if(!fs::exists(p)){std::ofstream f(p,std::ios::binary);if(!f)throw std::runtime_error("IOError: cannot create file '"+p+"'");}else{auto now=fs::file_time_type::clock::now();std::error_code ec;fs::last_write_time(p,now,ec);if(ec)throw std::runtime_error("IOError: cannot touch file: "+ec.message());}return Value(true); };
    builtins_["__file_write_lines"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"File.write_lines");auto p=string_arg(a[0], 1);auto ap=std::get_if<Value::ArrayPtr>(&a[1].data);if(!ap)throw std::runtime_error("TypeError: File.write_lines expects an array");std::ofstream f(p,std::ios::binary|std::ios::trunc);if(!f)throw std::runtime_error("IOError: cannot write file '"+p+"'");for(size_t i=0;i<(*ap)->size();++i){if(i)f<<'\n';f<<(*ap)->at(i).to_string();}return Value(true); };

    builtins_["modules_info"] = [this](const std::vector<Value> &a)
    {
        need(a.size(), 0, "modules_info");

        auto modules = list_modules();
        Map detailed;
        for (const auto &[name, path] : modules)
        {
            detailed[name] = Value(path);
        }
        return Value(std::move(detailed));
    };
    builtins_["__path_join"] = [](const std::vector<Value> &a)
    {
        if (a.size() != 1)
            throw std::runtime_error("ArgumentError: Path.join expects one array of path parts");
        auto ap = std::get_if<Value::ArrayPtr>(&a[0].data);
        if (!ap)
            throw std::runtime_error("TypeError: Path.join expects an array");
        fs::path p;
        std::size_t position = 1;
        for (auto &v : **ap)
            p /= string_arg(v, position++);
        return Value(p.lexically_normal().string());
    };
    builtins_["__path_absolute"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Path.absolute");return Value(fs::absolute(string_arg(a[0], 1)).lexically_normal().string()); };
    builtins_["__path_is_absolute"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "Path.is_absolute");
        const fs::path path(string_arg(a[0], 1));
        return Value(path.is_absolute());
    };
    builtins_["__path_same"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 2, "Path.same?");
        std::error_code left_error, right_error;
        fs::path left = fs::weakly_canonical(fs::absolute(string_arg(a[0], 1)), left_error);
        fs::path right = fs::weakly_canonical(fs::absolute(string_arg(a[1], 2)), right_error);
        if (left_error) left = fs::absolute(string_arg(a[0], 1)).lexically_normal();
        if (right_error) right = fs::absolute(string_arg(a[1], 2)).lexically_normal();
        std::string lhs = left.generic_string();
        std::string rhs = right.generic_string();
#ifdef _WIN32
        std::transform(lhs.begin(), lhs.end(), lhs.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(rhs.begin(), rhs.end(), rhs.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
        return Value(lhs == rhs);
    };
    builtins_["__path_expand"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "Path.expand");
        std::string p = string_arg(a[0], 1);
        if (!p.empty() && p[0] == '~')
        {
            const char *h = std::getenv("HOME");
#ifdef _WIN32
            if (!h)
                h = std::getenv("USERPROFILE");
#endif
            if (h)
                p = std::string(h) + p.substr(1);
        }
        return Value(fs::path(p).lexically_normal().string());
    };
    builtins_["__path_basename"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Path.basename");return Value(fs::path(string_arg(a[0], 1)).filename().string()); };
    builtins_["__path_dirname"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Path.dirname");return Value(fs::path(string_arg(a[0], 1)).parent_path().string()); };
    builtins_["__path_extname"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Path.extname");return Value(fs::path(string_arg(a[0], 1)).extension().string()); };
    builtins_["__path_stem"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Path.stem");return Value(fs::path(string_arg(a[0], 1)).stem().string()); };
    builtins_["__dir_pwd"] = [](const std::vector<Value> &a)
    {need(a.size(),0,"Dir.pwd");return Value(fs::current_path().string()); };
    builtins_["__dir_chdir"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.chdir");std::error_code ec;fs::current_path(string_arg(a[0], 1),ec);if(ec)throw std::runtime_error("IOError: cannot change directory: "+ec.message());return Value(fs::current_path().string()); };
    builtins_["__dir_exists"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.exists");auto p=string_arg(a[0], 1);return Value(fs::exists(p)&&fs::is_directory(p)); };
    builtins_["__dir_entries"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.entries");std::string p=string_arg(a[0], 1);if(!fs::is_directory(p))throw std::runtime_error("IOError: not a directory: '"+p+"'");Array r;for(auto&e:fs::directory_iterator(p))r.emplace_back(e.path().filename().string());return Value(std::move(r)); };
    builtins_["__dir_files"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.files");std::string p=string_arg(a[0], 1);if(!fs::is_directory(p))throw std::runtime_error("IOError: not a directory: '"+p+"'");Array r;for(auto&e:fs::directory_iterator(p))if(e.is_regular_file())r.emplace_back(e.path().filename().string());return Value(std::move(r)); };
    builtins_["__dir_dirs"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.dirs");std::string p=string_arg(a[0], 1);if(!fs::is_directory(p))throw std::runtime_error("IOError: not a directory: '"+p+"'");Array r;for(auto&e:fs::directory_iterator(p))if(e.is_directory())r.emplace_back(e.path().filename().string());return Value(std::move(r)); };
    builtins_["__dir_mkdir"] = [](const std::vector<Value> &a)
    {if(a.empty()||a.size()>2)throw std::runtime_error("ArgumentError: Dir.mkdir expects 1 or 2 arguments");auto p=string_arg(a[0], 1);bool parents=a.size()==2&&a[1].is_truthy();std::error_code ec;bool ok=parents?fs::create_directories(p,ec):fs::create_directory(p,ec);if(ec)throw std::runtime_error("IOError: cannot create directory: "+ec.message());return Value(ok||fs::is_directory(p)); };
    builtins_["__dir_rmdir"] = [](const std::vector<Value> &a)
    {
        if (a.empty() || a.size() > 2) throw std::runtime_error("ArgumentError: Dir.rmdir expects path and optional recursive boolean");
        auto path_value = std::get_if<std::string>(&a[0].data);
        if (!path_value) throw std::runtime_error("TypeError: Dir.rmdir expects string for argument 1, got " + a[0].type_name());
        const bool recursive = a.size() == 2 && a[1].is_truthy();
        std::error_code ec;
        if (recursive) {
            auto count = fs::remove_all(*path_value, ec);
            if (ec) throw std::runtime_error("IOError: cannot remove directory '" + *path_value + "': " + ec.message());
            return Value(static_cast<long long>(count));
        }
        const bool removed = fs::remove(*path_value, ec);
        if (ec) throw std::runtime_error("IOError: cannot remove directory '" + *path_value + "': " + ec.message());
        return Value(removed);
    };
    builtins_["__dir_empty"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.empty?");auto p=string_arg(a[0], 1);if(!fs::is_directory(p))throw std::runtime_error("IOError: not a directory: '"+p+"'");return Value(fs::directory_iterator(p)==fs::directory_iterator{}); };
    builtins_["__dir_glob"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "Dir.glob");
        const std::string pattern = string_arg(a[0], 1);
        std::vector<std::string> found = glob_paths(pattern);
        std::sort(found.begin(), found.end());
        Array result;
        for (auto &path : found) result.emplace_back(std::move(path));
        return Value(std::move(result));
    };
    builtins_["__fs_stat"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "fs.stat");
        const fs::path path(string_arg(a[0], 1));
        std::error_code ec;
        const auto status = fs::symlink_status(path, ec);
        if (ec || status.type() == fs::file_type::not_found)
            throw std::runtime_error("IOError: no such file or directory: '" + path.string() + "'");
        Map info;
        const auto followed = fs::status(path, ec);
        info["is_dir"] = fs::is_directory(followed);
        info["is_file"] = fs::is_regular_file(followed);
        info["is_symlink"] = fs::is_symlink(status);
        info["size"] = fs::is_regular_file(followed) ? static_cast<long long>(fs::file_size(path, ec)) : 0LL;
        const auto written = fs::last_write_time(path, ec);
        long long modified = 0;
        if (!ec) {
            const auto system_time = std::chrono::time_point_cast<std::chrono::milliseconds>(
                written - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
            modified = static_cast<long long>(system_time.time_since_epoch().count());
        }
        info["mtime"] = modified;
        info["mode"] = static_cast<long long>(static_cast<unsigned>(followed.permissions()) & 07777u);
        return Value(std::move(info));
    };
    builtins_["__dir_walk"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Dir.walk");auto p=string_arg(a[0], 1);if(!fs::is_directory(p))throw std::runtime_error("IOError: not a directory: '"+p+"'");Array r;for(auto&e:fs::recursive_directory_iterator(p))r.emplace_back(e.path().lexically_normal().string());return Value(std::move(r)); };
    builtins_["__dir_copy"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"Dir.copy");auto s=string_arg(a[0], 1),d=string_arg(a[1], 2);std::error_code ec;fs::copy(s,d,fs::copy_options::recursive|fs::copy_options::overwrite_existing,ec);if(ec)throw std::runtime_error("IOError: cannot copy directory: "+ec.message());return Value(d); };

    builtins_["__os_env"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"OS.env");const char*p=std::getenv(string_arg(a[0], 1).c_str());return p?Value(std::string(p)):Value{}; };
    builtins_["__os_setenv"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 2, "OS.setenv");
        auto k = string_arg(a[0], 1), v = string_arg(a[1], 2);
#ifdef _WIN32
        if (_putenv_s(k.c_str(), v.c_str()) != 0)
            throw std::runtime_error("IOError: cannot set environment variable");
#else
        if (setenv(k.c_str(), v.c_str(), 1) != 0)
            throw std::runtime_error("IOError: cannot set environment variable");
#endif
        return Value(true);
    };
    builtins_["__os_unsetenv"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "OS.unsetenv");
        auto k = string_arg(a[0], 1);
#ifdef _WIN32
        if (_putenv_s(k.c_str(), "") != 0)
            throw std::runtime_error("IOError: cannot unset environment variable");
#else
        if (unsetenv(k.c_str()) != 0)
            throw std::runtime_error("IOError: cannot unset environment variable");
#endif
        return Value(true);
    };
    builtins_["__os_system"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"OS.system");return Value((long long)std::system(string_arg(a[0], 1).c_str())); };
    builtins_["__os_pid"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 0, "OS.pid");
#ifdef _WIN32
        return Value((long long)GetCurrentProcessId());
#else
        return Value((long long)getpid());
#endif
    };
    builtins_["__os_home"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 0, "OS.home");
        const char *h = std::getenv("HOME");
#ifdef _WIN32
        if (!h)
            h = std::getenv("USERPROFILE");
#endif
        return h ? Value(std::string(h)) : Value{};
    };
    builtins_["__os_temp_dir"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 0, "OS.temp_dir");
        const char *t = std::getenv("TMPDIR");
#ifdef _WIN32
        if (!t)
            t = std::getenv("TEMP");
#endif
        return t ? Value(std::string(t)) : Value(fs::temp_directory_path().string());
    };
    builtins_["__os_command_exists"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "OS.command_exists");
        std::string cmd = string_arg(a[0], 1);
        const char *path = std::getenv("PATH");
        if (!path)
            return Value(false);
        char sep = ':';
#ifdef _WIN32
        sep = ';';
#endif
        std::stringstream ss(path);
        std::string d;
        while (std::getline(ss, d, sep))
        {
            if (d.empty())
                d = ".";
            fs::path q = fs::path(d) / cmd;
            if (fs::exists(q) && fs::is_regular_file(q))
                return Value(true);
#ifdef _WIN32
            if (fs::exists(q.string() + ".exe"))
                return Value(true);
#endif
        }
        return Value(false);
    };
    builtins_["__os_command_path"] = [](const std::vector<Value> &a)
    {
        need(a.size(), 1, "OS.which");
        const std::string command = string_arg(a[0], 1);
        const char* raw_path = std::getenv("PATH");
        if (!raw_path || command.empty()) return Value{};
        const char separator =
#ifdef _WIN32
            ';';
#else
            ':';
#endif
        std::vector<std::string> candidates{command};
#ifdef _WIN32
        if (fs::path(command).extension().empty()) {
            const char* raw_ext = std::getenv("PATHEXT");
            std::stringstream extensions(raw_ext && *raw_ext ? raw_ext : ".COM;.EXE;.BAT;.CMD");
            std::string extension;
            while (std::getline(extensions, extension, ';')) if (!extension.empty()) candidates.push_back(command + extension);
        }
#endif
        std::stringstream paths(raw_path);
        std::string directory;
        while (std::getline(paths, directory, separator)) {
            if (directory.empty()) directory = ".";
            for (const auto& candidate : candidates) {
                const fs::path full = fs::path(directory) / candidate;
                std::error_code ec;
                if (fs::is_regular_file(full, ec) && !ec) return Value(fs::absolute(full, ec).string());
            }
        }
        return Value{};
    };
    builtins_["__os_cpu_count"] = [](const std::vector<Value> &a)
    {need(a.size(),0,"OS.cpu_count");auto n=std::thread::hardware_concurrency();return Value((long long)n); };
    builtins_["random_int"] = [](const std::vector<Value> &a)
    {need(a.size(),2,"random_int");auto low=integer(a[0],"random_int"),high=integer(a[1],"random_int");if(low>high)throw std::runtime_error("ValueError: random_int lower bound must be <= upper bound");static std::mt19937_64 g(std::random_device{}());return Value((long long)std::uniform_int_distribution<long long>(low,high)(g)); };
    builtins_["random_float"] = [](const std::vector<Value> &a)
    {need(a.size(),0,"random_float");static std::mt19937_64 g(std::random_device{}());return Value(std::uniform_real_distribution<double>(0.0,1.0)(g));};
    builtins_["__kernel_send"] = [this](const std::vector<Value> &a)
    {if(a.size()<2||a.size()>3)throw std::runtime_error("ArgumentError: Kernel.send expects 2 or 3 arguments");std::string name=string_arg(a[1], 2);Value member=member_get(a[0],name);std::vector<Value>args;if(a.size()==3&&std::holds_alternative<Value::ArrayPtr>(a[2].data)){args=*std::get<Value::ArrayPtr>(a[2].data);}else args=std::vector<Value>(a.begin()+2,a.end());return call(member,args); };
    builtins_["__kernel_respond_to"] = [this](const std::vector<Value> &a)
    {need(a.size(),2,"Kernel.respond_to");std::string name=string_arg(a[1], 2);try{member_get(a[0],name);return Value(true);}catch(...){return Value(false);} };
    builtins_["__kernel_methods"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Kernel.methods");Array result;if(auto i=std::get_if<Value::InstancePtr>(&a[0].data)){for(const auto&[name,value]:(*i)->fields)result.emplace_back(name);for(auto k=(*i)->klass;k;k=k->parent)for(const auto&[name,value]:k->methods)result.emplace_back(name);}else if(auto m=std::get_if<Value::MapPtr>(&a[0].data)){for(const auto&[name,value]:**m)result.emplace_back(name);}return Value(std::move(result)); };
    builtins_["__kernel_ancestors"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Kernel.ancestors");Array result;if(auto i=std::get_if<Value::InstancePtr>(&a[0].data)){for(auto k=(*i)->klass;k;k=k->parent)result.emplace_back(k->name);}else if(auto c=std::get_if<Value::ClassPtr>(&a[0].data)){for(auto k=*c;k;k=k->parent)result.emplace_back(k->name);}return Value(std::move(result)); };
    builtins_["__kernel_superclass"] = [](const std::vector<Value> &a)
    {need(a.size(),1,"Kernel.superclass");if(auto i=std::get_if<Value::InstancePtr>(&a[0].data)){auto p=(*i)->klass->parent;return p?Value(p->name):Value{};}if(auto c=std::get_if<Value::ClassPtr>(&a[0].data)){return (*c)->parent?Value((*c)->parent->name):Value{};}return Value{}; };
    builtins_["__kernel_global_variables"] = [this](const std::vector<Value> &)
    {Array result;for(const auto&[name,entry]:globals_->values())result.emplace_back(name);return Value(std::move(result)); };
    builtins_["__kernel_local_variables"] = [this](const std::vector<Value> &)
    {Array result;for(const auto&[name,entry]:env_->values())result.emplace_back(name);return Value(std::move(result)); };
    install_phase2_builtins(builtins_);
    install_extended_stdlib_builtins(builtins_);
}
bool Interpreter::equal(const Value &a, const Value &b) const
{
    lucy::check_stack();

    using Pair = std::pair<const void *, const void *>;
    struct PairHash { std::size_t operator()(const Pair &p) const noexcept {
        return std::hash<const void *>{}(p.first) ^ (std::hash<const void *>{}(p.second) << 1);
    }};
    std::unordered_set<Pair, PairHash> visited;
    std::size_t comparison_depth = 0;
    std::function<bool(const Value &, const Value &)> compare = [&](const Value &left, const Value &right) -> bool {
        if (comparison_depth >= 512) throw std::runtime_error("ValueError: maximum comparison depth of 512 exceeded");
        struct DepthGuard { std::size_t &depth; explicit DepthGuard(std::size_t &d): depth(d) { ++depth; } ~DepthGuard() { --depth; } } depth_guard(comparison_depth);
        if (left.is_number() && right.is_number()) {
            if (auto li = std::get_if<long long>(&left.data)) {
                if (auto ri = std::get_if<long long>(&right.data)) return *li == *ri;
                return static_cast<long double>(*li) == static_cast<long double>(std::get<double>(right.data));
            }
            if (auto ri = std::get_if<long long>(&right.data))
                return static_cast<long double>(std::get<double>(left.data)) == static_cast<long double>(*ri);
            return std::get<double>(left.data) == std::get<double>(right.data);
        }
        if (left.data.index() != right.data.index()) return false;
        if (std::holds_alternative<Nil>(left.data)) return true;
        if (auto x = std::get_if<bool>(&left.data)) return *x == std::get<bool>(right.data);
        if (auto x = std::get_if<long long>(&left.data)) return *x == std::get<long long>(right.data);
        if (auto x = std::get_if<double>(&left.data)) return *x == std::get<double>(right.data);
        if (auto x = std::get_if<std::string>(&left.data)) return *x == std::get<std::string>(right.data);
        if (auto x = std::get_if<Value::ArrayPtr>(&left.data)) {
            auto y = std::get<Value::ArrayPtr>(right.data);
            if (!*x || !y) return !*x && !y;
            if ((*x)->size() != y->size()) return false;
            Pair pair{x->get(), y.get()};
            if (visited.count(pair)) return true;
            visited.insert(pair);
            for (std::size_t i = 0; i < (*x)->size(); ++i)
                if (!compare((*x)->at(i), y->at(i))) return false;
            return true;
        }
        if (auto x = std::get_if<Value::MapPtr>(&left.data)) {
            auto y = std::get<Value::MapPtr>(right.data);
            if (!*x || !y) return !*x && !y;
            if ((*x)->size() != y->size()) return false;
            Pair pair{x->get(), y.get()};
            if (visited.count(pair)) return true;
            visited.insert(pair);
            for (const auto &[key, value] : **x) {
                auto it = y->find(key);
                if (it == y->end() || !compare(value, it->second)) return false;
            }
            return true;
        }
        if (auto x = std::get_if<Value::InstancePtr>(&left.data)) return x->get() == std::get<Value::InstancePtr>(right.data).get();
        if (auto x = std::get_if<Value::FunctionPtr>(&left.data)) return x->get() == std::get<Value::FunctionPtr>(right.data).get();
        if (auto x = std::get_if<Value::ClassPtr>(&left.data)) return x->get() == std::get<Value::ClassPtr>(right.data).get();
        if (auto x = std::get_if<Value::NativePtr>(&left.data)) return x->get() == std::get<Value::NativePtr>(right.data).get();
        return false;
    };
    return compare(a, b);
}
Value Interpreter::compound(const Value &a, const Token &o, const Value &b)
{
    Token q = o;
    if (q.type == TokenType::PlusEqual)
        q.type = TokenType::Plus;
    if (q.type == TokenType::MinusEqual)
        q.type = TokenType::Minus;
    if (q.type == TokenType::StarEqual)
        q.type = TokenType::Star;
    if (q.type == TokenType::SlashEqual)
        q.type = TokenType::Slash;
    if (q.type == TokenType::PercentEqual)
        q.type = TokenType::Percent;
    if (q.type == TokenType::PowerEqual)
        q.type = TokenType::Power;
    if (q.type == TokenType::BitAndEqual)
        q.type = TokenType::BitAnd;
    if (q.type == TokenType::BitOrEqual)
        q.type = TokenType::BitOr;
    if (q.type == TokenType::BitXorEqual)
        q.type = TokenType::BitXor;
    if (q.type == TokenType::ShiftLeftEqual)
        q.type = TokenType::ShiftLeft;
    if (q.type == TokenType::ShiftRightEqual)
        q.type = TokenType::ShiftRight;
    return binary(a, q, b);
}
Value Interpreter::binary(const Value &a, const Token &o, const Value &b)
{
    if (auto ai = std::get_if<Value::InstancePtr>(&a.data))
    {
        const std::string cls = (*ai)->klass ? (*ai)->klass->name : "";
        if (cls == "Time" || cls == "Date")
        {
            auto ts = (*ai)->fields.find("timestamp");
            if (ts != (*ai)->fields.end())
            {
                long long left = integer(ts->second, o.lexeme);
                if (o.type == TokenType::Plus || o.type == TokenType::Minus)
                {
                    if (b.is_number())
                    {
                        long long delta = integer(b, o.lexeme) * (cls == "Date" ? 86400000LL : 1LL);
                        return call(member_get(a, o.type == TokenType::Plus ? "add" : "subtract"), {Value(delta)});
                    }
                    if (o.type == TokenType::Minus)
                    {
                        if (auto bi = std::get_if<Value::InstancePtr>(&b.data))
                        {
                            auto bt = (*bi)->fields.find("timestamp");
                            if (bt != (*bi)->fields.end() && (*bi)->klass->name == cls)
                                return Value(left - integer(bt->second, "-"));
                        }
                    }
                }
                if (o.type == TokenType::Spaceship)
                {
                    if (auto bi = std::get_if<Value::InstancePtr>(&b.data))
                    {
                        auto bt = (*bi)->fields.find("timestamp");
                        if (bt != (*bi)->fields.end() && (*bi)->klass->name == cls)
                        {
                            long long right = integer(bt->second, "<=>");
                            return Value(left < right ? -1 : left > right ? 1
                                                                          : 0);
                        }
                    }
                }
            }
        }
        if (cls == "Set")
        {
            if (o.type == TokenType::BitOr)
                return call(member_get(a, "union"), {b});
            if (o.type == TokenType::BitAnd)
                return call(member_get(a, "intersection"), {b});
            if (o.type == TokenType::BitXor)
                return call(member_get(a, "symmetric_difference"), {b});
            if (o.type == TokenType::Minus)
                return call(member_get(a, "difference"), {b});
        }
    }
    if (o.type == TokenType::Star && b.is_number() && std::holds_alternative<long long>(b.data) &&
        (std::holds_alternative<std::string>(a.data) || std::holds_alternative<Value::ArrayPtr>(a.data)))
    {
        // "ab" * 3 and [0] * 3 repeat the value.
        const long long times = std::get<long long>(b.data);
        if (times < 0) throw std::runtime_error("ValueError: cannot repeat a value a negative number of times");
        if (auto text = std::get_if<std::string>(&a.data))
        {
            if (!text->empty() && static_cast<unsigned long long>(times) > 400000000ULL / text->size())
                throw std::runtime_error("ValueError: repeated string would be too large");
            std::string out;
            out.reserve(text->size() * static_cast<std::size_t>(times));
            for (long long i = 0; i < times; ++i) out += *text;
            return Value(std::move(out));
        }
        const auto &items = **std::get_if<Value::ArrayPtr>(&a.data);
        if (!items.empty() && static_cast<unsigned long long>(times) > 20000000ULL / items.size())
            throw std::runtime_error("ValueError: repeated array would be too large");
        Array out;
        out.reserve(items.size() * static_cast<std::size_t>(times));
        for (long long i = 0; i < times; ++i) out.insert(out.end(), items.begin(), items.end());
        return Value(std::move(out));
    }
    if (o.type == TokenType::Plus)
    {
        if (auto x = std::get_if<std::string>(&a.data))
            return Value(*x + b.to_string());
        if (auto x = std::get_if<Value::ArrayPtr>(&a.data))
        {
            auto r = **x;
            if (auto y = std::get_if<Value::ArrayPtr>(&b.data))
                r.insert(r.end(), (*y)->begin(), (*y)->end());
            else
                r.push_back(b);
            return Value(std::move(r));
        }
        if (a.is_number() && b.is_number())
        {
            if (auto ai = std::get_if<long long>(&a.data)) if (auto bi = std::get_if<long long>(&b.data)) {
                long long result;
                if (checked_add_i64(*ai, *bi, result)) throw std::runtime_error("OverflowError: integer addition overflow");
                return Value(result);
            }
            return Value(num(a, "+") + num(b, "+"));
        }
    }
    if (o.type == TokenType::Minus || o.type == TokenType::Star || o.type == TokenType::Slash || o.type == TokenType::Power)
    {
        if (o.type != TokenType::Slash && o.type != TokenType::Power) {
            if (auto ai = std::get_if<long long>(&a.data)) if (auto bi = std::get_if<long long>(&b.data)) {
                long long result = 0; bool overflow = false;
                if (o.type == TokenType::Minus) overflow = checked_sub_i64(*ai, *bi, result);
                else overflow = checked_mul_i64(*ai, *bi, result);
                if (overflow) throw std::runtime_error("OverflowError: integer arithmetic overflow for operator '" + o.lexeme + "'");
                return Value(result);
            }
        }
        double x = num(a, o.lexeme), y = num(b, o.lexeme);
        if (o.type == TokenType::Slash && y == 0)
            throw std::runtime_error("ZeroDivisionError: division by zero");
        double r = o.type == TokenType::Minus ? x - y : o.type == TokenType::Star ? x * y
                                                    : o.type == TokenType::Slash  ? x / y
                                                                                  : std::pow(x, y);
        if (o.type == TokenType::Power && std::holds_alternative<long long>(a.data) && std::holds_alternative<long long>(b.data) && y >= 0) {
            long long base = std::get<long long>(a.data), exponent = std::get<long long>(b.data), result = 1;
            if (base == 0 || base == 1) return Value(exponent == 0 ? 1LL : base);
            if (base == -1) return Value(exponent % 2 == 0 ? 1LL : -1LL);
            while (exponent > 0) {
                long long next = 0;
                if (exponent & 1) {
                    if (checked_mul_i64(result, base, next)) throw std::runtime_error("OverflowError: integer exponentiation overflow");
                    result = next;
                }
                exponent >>= 1;
                if (exponent > 0) {
                    if (checked_mul_i64(base, base, next)) throw std::runtime_error("OverflowError: integer exponentiation overflow");
                    base = next;
                }
            }
            return Value(result);
        }
        return Value(r);
    }
    if (o.type == TokenType::Percent)
    {
        long long y = integer(b, "%");
        if (y == 0)
            throw std::runtime_error("ZeroDivisionError: modulo by zero");
        const long long x = integer(a, "%");
        // x % -1 is always 0; the CPU traps on INT64_MIN % -1.
        if (y == -1) return Value(0LL);
        long long remainder = x % y;
        if (remainder != 0 && ((remainder < 0) != (y < 0))) remainder += y;
        return Value(remainder);
    }
    if (o.type == TokenType::EqualEqual)
        return Value(equal(a, b));
    if (o.type == TokenType::BangEqual)
        return Value(!equal(a, b));
    if (o.type == TokenType::StrictEqual)
        return Value(a.type_name() == b.type_name() && equal(a, b));
    if (o.type == TokenType::StrictNotEqual)
        return Value(!(a.type_name() == b.type_name() && equal(a, b)));
    if (o.type == TokenType::Spaceship)
        throw std::runtime_error("TypeError: <=> requires comparable values");
    if (o.type == TokenType::Greater || o.type == TokenType::GreaterEqual || o.type == TokenType::Less || o.type == TokenType::LessEqual)
    {
        if (auto x = std::get_if<std::string>(&a.data))
        {
            auto y = std::get_if<std::string>(&b.data);
            if (!y)
                throw std::runtime_error("TypeError: incompatible comparison types");
            if (o.type == TokenType::Greater)
                return Value(*x > *y);
            if (o.type == TokenType::GreaterEqual)
                return Value(*x >= *y);
            if (o.type == TokenType::Less)
                return Value(*x < *y);
            return Value(*x <= *y);
        }
        // Instances compare through their own compare(other): negative, zero or positive.
        if (const auto *left = std::get_if<Value::InstancePtr>(&a.data); left && *left)
            for (auto klass = (*left)->klass; klass; klass = klass->parent)
                if (klass->methods.count("compare")) {
                    const double order = num(call(member_get(a, "compare"), {b}), "compare");
                    if (o.type == TokenType::Greater) return Value(order > 0);
                    if (o.type == TokenType::GreaterEqual) return Value(order >= 0);
                    if (o.type == TokenType::Less) return Value(order < 0);
                    return Value(order <= 0);
                }
        double x = num(a, o.lexeme), y = num(b, o.lexeme);
        if (o.type == TokenType::Greater)
            return Value(x > y);
        if (o.type == TokenType::GreaterEqual)
            return Value(x >= y);
        if (o.type == TokenType::Less)
            return Value(x < y);
        return Value(x <= y);
    }
    if (o.type == TokenType::BitAnd)
        return Value(integer(a, "&") & integer(b, "&"));
    if (o.type == TokenType::BitOr)
        return Value(integer(a, "|") | integer(b, "|"));
    if (o.type == TokenType::BitXor)
        return Value(integer(a, "^") ^ integer(b, "^"));
    if (o.type == TokenType::ShiftLeft || o.type == TokenType::ShiftRight) {
        const long long lhs = integer(a, o.lexeme), rhs = integer(b, o.lexeme);
        if (rhs < 0 || rhs >= 64) throw std::runtime_error("ValueError: shift count must be between 0 and 63, got " + std::to_string(rhs));
        if (o.type == TokenType::ShiftLeft) {
            if (lhs < 0) throw std::runtime_error("ValueError: left shift of a negative integer is not supported");
            if (lhs > (std::numeric_limits<long long>::max() >> rhs)) throw std::runtime_error("OverflowError: left shift overflow");
            return Value(lhs << rhs);
        }
        return Value(lhs >> rhs);
    }
    if (o.type == TokenType::In)
    {
        if (auto p = std::get_if<Value::ArrayPtr>(&b.data))
        {
            for (auto &v : **p)
                if (equal(a, v))
                    return Value(true);
            return Value(false);
        }
        if (auto p = std::get_if<Value::MapPtr>(&b.data))
            return Value(p->get()->count(a.to_string()) != 0);
        if (auto p = std::get_if<std::string>(&b.data))
            return Value(p->find(a.to_string()) != std::string::npos);
        throw std::runtime_error("TypeError: right operand of 'in' must be array, map, or string");
    }
    throw std::runtime_error("OperatorError: unsupported operator '" + o.lexeme + "'");
}
std::string Interpreter::interpolate(const std::string &s)
{
    std::string out;
    for (size_t i = 0; i < s.size();)
    {
        // ${...} evaluates a full Lucy expression, including calls such as
        // ${system.platform()}. Track nested braces and quoted strings so map
        // literals and braces inside strings do not terminate interpolation.
        if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{')
        {
            size_t begin = i + 2;
            size_t j = begin;
            size_t depth = 1;
            char quote = '\0';
            bool escaped = false;
            for (; j < s.size(); ++j)
            {
                const char c = s[j];
                if (quote != '\0') {
                    if (escaped) escaped = false;
                    else if (c == '\\') escaped = true;
                    else if (c == quote) quote = '\0';
                    continue;
                }
                if (c == '\'' || c == '"') { quote = c; continue; }
                if (c == '{') ++depth;
                else if (c == '}' && --depth == 0) break;
            }
            if (j >= s.size())
                throw std::runtime_error("SyntaxError: unterminated ${...} string interpolation");
            const std::string expression_source = s.substr(begin, j - begin);
            try {
                Lexer lexer(expression_source);
                Parser parser(lexer.scan());
                out += evaluate(parser.parse_expression_only()).to_string();
            } catch (const ReturnSignal&) { throw; }
              catch (const BreakSignal&) { throw; }
              catch (const ContinueSignal&) { throw; }
              catch (const std::exception& ex) {
                throw std::runtime_error(std::string("InterpolationError: ") + ex.what());
            }
            i = j + 1;
            continue;
        }
        if (s[i] == '$')
        {
            // A bare interpolation starts with an identifier and may contain
            // dotted member segments (for example $user.name). A dot belongs
            // to the interpolation only when it is followed by another
            // identifier segment; otherwise it is ordinary string text, as in
            // "$index.". This keeps sentence punctuation out of the lookup.
            size_t j = i + 1;
            while (j < s.size() &&
                   (std::isalnum((unsigned char)s[j]) || s[j] == '_'))
                ++j;

            while (j + 1 < s.size() && s[j] == '.' &&
                   (std::isalnum((unsigned char)s[j + 1]) || s[j + 1] == '_'))
            {
                ++j; // consume the member separator
                while (j < s.size() &&
                       (std::isalnum((unsigned char)s[j]) || s[j] == '_'))
                    ++j;
            }

            if (j > i + 1)
            {
                const std::string key = s.substr(i + 1, j - i - 1);
                try
                {
                    size_t segment_start = 0;
                    size_t dot = key.find('.');
                    Value value = env_->get(key.substr(0, dot));
                    while (dot != std::string::npos)
                    {
                        segment_start = dot + 1;
                        dot = key.find('.', segment_start);
                        value = member_get(value, key.substr(
                            segment_start,
                            dot == std::string::npos ? std::string::npos : dot - segment_start));
                    }
                    out += value.to_string();
                    i = j;
                    continue;
                }
                catch (...)
                {
                    throw std::runtime_error("NameError: cannot interpolate '$" + key + "'");
                }
            }
        }
        out += s[i++];
    }
    return out;
}

Value Interpreter::member_get(const Value &v, const std::string &n)
{
    auto bind = [&v](const Value& method) -> Value {
        if (!std::holds_alternative<Value::FunctionPtr>(method.data))
            return method;
        auto raw = std::get<Value::FunctionPtr>(method.data);
        auto bound = std::make_shared<Function>();
        *bound = *raw;
        bound->bound_self.reset();
        bound->bound_value = std::make_shared<Value>(v);
        return Value(bound);
    };

    auto make_native_method = [this, &n](std::function<Value(const std::vector<Value>&)> native) -> Value {
        auto function = std::make_shared<Function>();
        function->name = n;
        function->closure = env_;
        function->native = std::move(native);
        return Value(function);
    };

    auto type_class_name = [&]() -> std::string {
        const std::string actual = v.type_name();
        if (actual == "string") return "String";
        if (actual == "int") return "Int";
        if (actual == "double") return "Double";
        if (actual == "bool") return "Bool";
        if (actual == "nil") return "Nil";
        if (actual == "array") return "Array";
        if (actual == "map") return "Map";
        if (actual == "function") return "Function";
        if (actual == "class") return "Class";
        if (actual == "instance") return "Instance";
        if (actual == "native") return "Native";
        return {};
    };

    // User-defined methods on built-in types take precedence over native methods.
    const std::string concrete_type = type_class_name();
    if (!concrete_type.empty())
    {
        auto it = builtin_type_classes_.find(concrete_type);
        if (it != builtin_type_classes_.end())
        {
            auto m = it->second->methods.find(n);
            if (m != it->second->methods.end())
                return bind(m->second);
        }
    }
    auto object_it = builtin_type_classes_.find("Object");
    if (object_it != builtin_type_classes_.end())
    {
        auto m = object_it->second->methods.find(n);
        if (m != object_it->second->methods.end())
            return bind(m->second);
    }

    if (auto i = std::get_if<Value::InstancePtr>(&v.data))
    {
        auto f = (*i)->fields.find(n);
        if (f != (*i)->fields.end())
            return f->second;
        for (auto k = (*i)->klass; k; k = k->parent)
        {
            auto m = k->methods.find(n);
            if (m != k->methods.end())
            {
                auto raw = std::get_if<Value::FunctionPtr>(&m->second.data);
                if (!raw) return m->second;
                if ((*raw)->visibility != "public") {
                    std::shared_ptr<Class> caller;
                    try { Value cv = env_->get("__lucy_method_owner"); if (auto cp = std::get_if<Value::ClassPtr>(&cv.data)) caller = *cp; } catch (...) {}
                    bool allowed = false;
                    if (caller) {
                        if ((*raw)->visibility == "private") allowed = caller == (*raw)->owner_class.lock();
                        else for (auto q = caller; q; q = q->parent) if (q == (*raw)->owner_class.lock()) { allowed = true; break; }
                    }
                    if (!allowed) throw std::runtime_error("AccessError: " + (*raw)->visibility + " method '" + n + "' of class '" + k->name + "' is not accessible here");
                }
                auto bound = std::make_shared<Function>();
                *bound = **raw;
                if (!(*raw)->is_static) bound->bound_self = *i;
                return Value(bound);
            }
        }
        if (n == "class_of" || n == "fields" || n == "to_h" || n == "has_field?" || n == "methods") {
            auto instance = *i;
            auto f = [instance, n](const std::vector<Value>& args) -> Value {
                if (n == "class_of") { need(args.size(), 0, n); return Value(instance->klass); }
                if (n == "fields" || n == "to_h") { need(args.size(), 0, n); return Value(instance->fields); }
                if (n == "has_field?") { need(args.size(), 1, n); return Value(instance->fields.count(string_arg(args[0], 1)) != 0); }
                need(args.size(), 0, n);
                std::set<std::string> names;
                for (auto klass = instance->klass; klass; klass = klass->parent)
                    for (const auto& entry : klass->methods) names.insert(entry.first);
                Array result; for (const auto& name : names) result.emplace_back(name);
                return Value(std::move(result));
            };
            return make_native_method(std::move(f));
        }
    }
    if (auto c = std::get_if<Value::ClassPtr>(&v.data))
    {
        if (n == "new" && (*c)->is_struct)
        {
            auto it = (*c)->methods.find("new");
            if (it != (*c)->methods.end()) return it->second;
        }
        if (n == "new")
        {
            bool builtin_type = false;
            for (const auto& [name, builtin_class] : builtin_type_classes_)
                if (builtin_class == *c) { builtin_type = true; break; }
            if (builtin_type)
                throw std::runtime_error("TypeError: built-in type '" + (*c)->name + "' is not directly constructible");

            auto klass = *c;
            auto f = std::make_shared<Function>();
            f->name = klass->name + ".new";
            f->native = [klass, this](const std::vector<Value> &a)
            {auto ins=std::make_shared<Instance>();ins->klass=klass;Value init;for(auto k=klass;k;k=k->parent){auto it=k->methods.find("initialize");if(it!=k->methods.end()){init=it->second;break;}}if(!std::holds_alternative<Nil>(init.data)){auto raw=std::get<Value::FunctionPtr>(init.data);auto bound=std::make_shared<Function>();*bound=*raw;bound->bound_self=ins;call(Value(bound),a);}return Value(ins); };
            return Value(f);
        }
        for (auto k = *c; k; k = k->parent)
        {
            auto it = k->methods.find(n);
            if (it != k->methods.end()) {
                if (auto fn = std::get_if<Value::FunctionPtr>(&it->second.data)) {
                    if ((*fn)->visibility != "public") {
                        std::shared_ptr<Class> caller;
                        try { Value cv = env_->get("__lucy_method_owner"); if (auto cp = std::get_if<Value::ClassPtr>(&cv.data)) caller = *cp; } catch (...) {}
                        bool allowed = caller && ((*fn)->visibility == "private" ? caller == (*fn)->owner_class.lock() : false);
                        if (caller && (*fn)->visibility == "protected")
                            for (auto q = caller; q; q = q->parent) if (q == (*fn)->owner_class.lock()) { allowed = true; break; }
                        if (!allowed) throw std::runtime_error("AccessError: " + (*fn)->visibility + " method '" + n + "' is not accessible through a class reference");
                    }
                }
                return it->second;
            }
        }
        if (n == "name" || n == "superclass" || n == "methods" || n == "is_struct?") {
            auto klass = *c;
            auto f = [klass, n](const std::vector<Value>& args) -> Value {
                if (n == "name") { need(args.size(), 0, n); return Value(klass->name); }
                if (n == "superclass") { need(args.size(), 0, n); return klass->parent ? Value(klass->parent) : Value{}; }
                if (n == "is_struct?") { need(args.size(), 0, n); return Value(klass->is_struct); }
                need(args.size(), 0, n);
                std::set<std::string> names;
                for (auto current = klass; current; current = current->parent)
                    for (const auto& entry : current->methods) names.insert(entry.first);
                Array result; for (const auto& name : names) result.emplace_back(name);
                return Value(std::move(result));
            };
            return make_native_method(std::move(f));
        }
    }
    // Core Object protocol: every value supports a predictable string form,
    // runtime type introspection, and basic capability queries. Type-specific
    // user methods above still take precedence over these defaults.
    if (n == "to_s" || n == "to_string" || n == "inspect" || n == "type" ||
        n == "type_name" || n == "class_name" || n == "nil?" ||
        n == "is_a?" || n == "respond_to?" || n == "empty?" || n == "equals?")
    {
        auto f = [this, n, v, concrete_type](const std::vector<Value>& args) -> Value {
            if (n == "to_s" || n == "to_string") {
                need(args.size(), 0, n);
                return Value(v.to_string());
            }
            if (n == "inspect") {
                need(args.size(), 0, n);
                if (auto text = std::get_if<std::string>(&v.data)) {
                    std::string out = "\"";
                    for (unsigned char ch : *text) {
                        if (ch == '\\') out += "\\\\";
                        else if (ch == '\"') out += "\\\"";
                        else if (ch == '\n') out += "\\n";
                        else if (ch == '\r') out += "\\r";
                        else if (ch == '\t') out += "\\t";
                        else if (ch < 0x20) { std::ostringstream hex; hex << "\\x" << std::hex << std::uppercase << (int)ch; out += hex.str(); }
                        else out += static_cast<char>(ch);
                    }
                    out += "\"";
                    return Value(out);
                }
                return Value(v.to_string());
            }
            if (n == "type" || n == "type_name") {
                need(args.size(), 0, n);
                return Value(v.type_name());
            }
            if (n == "class_name") {
                need(args.size(), 0, n);
                if (auto instance = std::get_if<Value::InstancePtr>(&v.data))
                    return Value((*instance)->klass ? (*instance)->klass->name : "Object");
                std::string name = v.type_name();
                if (name == "int") return Value("Int");
                if (name == "double") return Value("Double");
                if (name == "bool") return Value("Bool");
                if (name == "nil") return Value("Nil");
                if (name == "string") return Value("String");
                if (name == "array") return Value("Array");
                if (name == "map") return Value("Map");
                if (name == "function") return Value("Function");
                if (name == "class") return Value("Class");
                if (name == "native") return Value("Native");
                return Value("Object");
            }
            if (n == "nil?") {
                need(args.size(), 0, n);
                return Value(std::holds_alternative<Nil>(v.data));
            }
            if (n == "empty?") {
                need(args.size(), 0, n);
                if (auto text = std::get_if<std::string>(&v.data)) return Value(text->empty());
                if (auto array = std::get_if<Value::ArrayPtr>(&v.data)) return Value(!*array || (*array)->empty());
                if (auto map = std::get_if<Value::MapPtr>(&v.data)) return Value(!*map || (*map)->empty());
                throw std::runtime_error("TypeError: empty? is only supported by String, Array, and Map");
            }
            if (n == "equals?") {
                need(args.size(), 1, n);
                return Value(equal(v, args[0]));
            }
            if (n == "is_a?") {
                need(args.size(), 1, n);
                std::string requested;
                Value::ClassPtr requested_class;
                if (auto name = std::get_if<std::string>(&args[0].data)) requested = *name;
                else if (auto klass = std::get_if<Value::ClassPtr>(&args[0].data)) { requested_class = *klass; if (requested_class) requested = requested_class->name; }
                else throw std::runtime_error("TypeError: is_a? expects a class or class name string");
                if (auto instance = std::get_if<Value::InstancePtr>(&v.data)) {
                    for (auto klass = (*instance)->klass; klass; klass = klass->parent)
                        if ((requested_class && klass == requested_class) || (!requested_class && !requested.empty() && klass->name == requested)) return Value(true);
                }
                const std::string actual = v.type_name();
                if ((requested == "Number" && v.is_number()) ||
                    (requested == "Int" && std::holds_alternative<long long>(v.data)) ||
                    (requested == "Double" && std::holds_alternative<double>(v.data)) ||
                    (requested == "String" && actual == "string") ||
                    (requested == "Bool" && actual == "bool") ||
                    (requested == "Nil" && actual == "nil") ||
                    (requested == "Array" && actual == "array") ||
                    (requested == "Map" && actual == "map") ||
                    (requested == "Function" && actual == "function") ||
                    (requested == "Class" && actual == "class") ||
                    (requested == "Native" && actual == "native") ||
                    (requested == "Instance" && actual == "instance") ||
                    (requested == "Object")) return Value(true);
                if (requested_class) {
                    for (const auto& entry : builtin_type_classes_)
                        if (entry.second == requested_class && entry.first == "Number" && v.is_number()) return Value(true);
                }
                return Value(false);
            }
            need(args.size(), 1, n);
            if (!std::holds_alternative<std::string>(args[0].data))
                throw std::runtime_error("TypeError: respond_to? expects a string method name");
            const std::string method_name = std::get<std::string>(args[0].data);
            static const std::vector<std::string> object_methods = {
                "to_s", "to_string", "inspect", "type", "type_name", "class_name",
                "nil?", "is_a?", "respond_to?", "equals?"
            };
            if (std::find(object_methods.begin(), object_methods.end(), method_name) != object_methods.end())
                return Value(true);
            if (method_name == "empty?")
                return Value(std::holds_alternative<std::string>(v.data) ||
                    std::holds_alternative<Value::ArrayPtr>(v.data) ||
                    std::holds_alternative<Value::MapPtr>(v.data));
            // User-defined methods on built-in types and ordinary instances.
            if (auto instance = std::get_if<Value::InstancePtr>(&v.data)) {
                static const std::vector<std::string> instance_methods = {"class_of", "fields", "to_h", "has_field?", "methods"};
                if (std::find(instance_methods.begin(), instance_methods.end(), method_name) != instance_methods.end()) return Value(true);
                auto field = (*instance)->fields.find(method_name);
                if (field != (*instance)->fields.end() && std::holds_alternative<Value::FunctionPtr>(field->second.data)) return Value(true);
                for (auto klass = (*instance)->klass; klass; klass = klass->parent)
                    if (klass->methods.count(method_name)) return Value(true);
            }
            if (std::holds_alternative<Value::FunctionPtr>(v.data)) {
                static const std::vector<std::string> function_methods = {"name", "arity", "required_arity", "parameters", "call"};
                if (std::find(function_methods.begin(), function_methods.end(), method_name) != function_methods.end()) return Value(true);
            }
            if (auto klass = std::get_if<Value::ClassPtr>(&v.data)) {
                static const std::vector<std::string> class_methods = {"name", "superclass", "methods", "is_struct?"};
                if (std::find(class_methods.begin(), class_methods.end(), method_name) != class_methods.end()) return Value(true);
                if (method_name == "new") {
                    for (const auto& builtin : builtin_type_classes_)
                        if (builtin.second == *klass) return Value(false);
                    return Value(true);
                }
                for (auto current = *klass; current; current = current->parent)
                    if (current->methods.count(method_name)) return Value(true);
            }
            if (!concrete_type.empty()) {
                auto type = builtin_type_classes_.find(concrete_type);
                if (type != builtin_type_classes_.end() && type->second->methods.count(method_name)) return Value(true);
            }
            auto object_class = builtin_type_classes_.find("Object");
            if (object_class != builtin_type_classes_.end() && object_class->second->methods.count(method_name)) return Value(true);
            static const std::vector<std::string> string_methods = method_names("string");
            static const std::vector<std::string> array_methods = method_names("array");
            static const std::vector<std::string> map_methods = method_names("map");
            static const std::vector<std::string> number_methods = method_names("number");
            const auto contains = [&method_name](const std::vector<std::string>& methods) { return std::find(methods.begin(), methods.end(), method_name) != methods.end(); };
            if ((std::holds_alternative<std::string>(v.data) && contains(string_methods)) ||
                (std::holds_alternative<Value::ArrayPtr>(v.data) && contains(array_methods)) ||
                (std::holds_alternative<Value::MapPtr>(v.data) && contains(map_methods)) ||
                (v.is_number() && contains(number_methods))) return Value(true);
            if (auto native = std::get_if<Value::NativePtr>(&v.data)) {
                try { (void)(*native)->get_member(*this, method_name); return Value(true); }
                catch (...) { return Value(false); }
            }
            return Value(false);
        };
        return make_native_method(std::move(f));
    }

    if (auto native = std::get_if<Value::NativePtr>(&v.data))
        return (*native)->get_member(*this, n);

    if (auto function = std::get_if<Value::FunctionPtr>(&v.data)) {
        if (n == "name" || n == "arity" || n == "required_arity" || n == "parameters" || n == "call") {
            auto target = *function;
            auto f = [this, target, n](const std::vector<Value>& args) -> Value {
                if (n == "name") { need(args.size(), 0, n); return Value(target->name); }
                if (n == "arity") { need(args.size(), 0, n); return Value(target->native ? -1LL : static_cast<long long>(target->params.size())); }
                if (n == "required_arity") {
                    need(args.size(), 0, n);
                    if (target->native) return Value(-1);
                    long long count = 0;
                    for (const auto& parameter : target->params)
                        if (!parameter.default_value && !parameter.variadic) ++count;
                    return Value(count);
                }
                if (n == "parameters") {
                    need(args.size(), 0, n);
                    Array names; for (const auto& parameter : target->params) names.emplace_back(parameter.name);
                    return Value(std::move(names));
                }
                return call(Value(target), args);
            };
            return make_native_method(std::move(f));
        }
    }

    if (std::holds_alternative<Value::ArrayPtr>(v.data))
    {
        auto f = [this, n, v](const std::vector<Value> &args)
            {check_method_arity("array",n,args.size());auto p=std::get<Value::ArrayPtr>(v.data);
            if(n=="to_s"||n=="to_string")return Value(v.to_string());
            if(n=="empty?")return Value(p->empty());
            if(n=="sum"){double total=0.0;
            for(const auto&x:*p){if(!x.is_number())throw std::runtime_error("TypeError: Array.sum requires numeric elements");
            double value=num(x,n);
            if(!std::isfinite(value))throw std::runtime_error("ValueError: Array.sum requires finite numbers");
            total+=value;
            if(!std::isfinite(total))throw std::runtime_error("OverflowError: Array.sum result is not finite");
            }return Value(total);
            }if(n=="min"||n=="max"){if(p->empty())return Value{};
            for(const auto&x:*p){if(!x.is_number())throw std::runtime_error("TypeError: Array."+n+" requires numeric elements");
            if(!std::isfinite(num(x,n)))throw std::runtime_error("ValueError: Array."+n+" requires finite numbers");
            }Value best=p->front();
            for(size_t i=1;i<p->size();++i){double current=num(p->at(i),n),chosen=num(best,n);
            if((n=="min"&&current<chosen)||(n=="max"&&current>chosen))best=p->at(i);
            }return best;
            }if(n=="take"||n=="drop"){need(args.size(),1,n);
            long long count=integer(args[0],n);
            if(count<0)throw std::runtime_error("ValueError: "+n+" count cannot be negative");
            size_t pivot=std::min(static_cast<size_t>(count),p->size());
            Array result;
            if(n=="take")result.insert(result.end(),p->begin(),p->begin()+pivot);
            else result.insert(result.end(),p->begin()+pivot,p->end());
            return Value(std::move(result));
            }if(n=="unique"){Array seen;
            for(const auto&item:*p){bool duplicate=false;for(const auto&other:seen)if(equal(item,other)){duplicate=true;break;}if(!duplicate)seen.push_back(item);}
            return Value(std::move(seen));
            }if(n=="flatten"){
            const long long depth=args.empty()?-1:integer(args[0],n);
            std::function<void(const Array&,long long,Array&)> walk=[&](const Array&items,long long left,Array&out){
            lucy::check_stack();
            for(const auto&item:items){auto inner=std::get_if<Value::ArrayPtr>(&item.data);
            if(inner&&*inner&&left!=0)walk(**inner,left-1,out);else out.push_back(item);}};
            Array out;Array snapshot=*p;walk(snapshot,depth,out);return Value(std::move(out));
            }if(n=="chunk"){
            const long long size=integer(args[0],n);
            if(size<=0)throw std::runtime_error("ValueError: chunk size must be positive");
            Array out;
            for(size_t i=0;i<p->size();i+=static_cast<size_t>(size))out.emplace_back(Array(p->begin()+i,p->begin()+std::min(p->size(),i+static_cast<size_t>(size))));
            return Value(std::move(out));
            }if(n=="group_by"||n=="tally"||n=="partition"){
            Array snapshot=*p;
            if(n=="partition"){Array yes,no;for(const auto&item:snapshot)(call(args[0],{item}).is_truthy()?yes:no).push_back(item);return Value(Array{Value(std::move(yes)),Value(std::move(no))});}
            Map groups;
            for(const auto&item:snapshot){
            const std::string key=(n=="tally"?item:call(args[0],{item})).to_string();
            if(n=="tally"){auto found=groups.find(key);if(found==groups.end())groups.insert_or_assign(key,Value(1LL));else found->second=Value(std::get<long long>(found->second.data)+1);}
            else{auto found=groups.find(key);if(found==groups.end())groups.insert_or_assign(key,Value(Array{item}));else std::get<Value::ArrayPtr>(found->second.data)->push_back(item);}}
            return Value(std::move(groups));
            }if(n=="find_index"){
            Array snapshot=*p;const bool by_function=std::holds_alternative<Value::FunctionPtr>(args[0].data);
            for(size_t i=0;i<snapshot.size();++i)if(by_function?call(args[0],{snapshot[i]}).is_truthy():equal(snapshot[i],args[0]))return Value(static_cast<long long>(i));
            return Value{};
            }if(n=="flat_map"){
            Array snapshot=*p,out;
            for(const auto&item:snapshot){Value mapped=call(args[0],{item});
            if(auto inner=std::get_if<Value::ArrayPtr>(&mapped.data);inner&&*inner)out.insert(out.end(),(*inner)->begin(),(*inner)->end());else out.push_back(mapped);}
            return Value(std::move(out));
            }if(n=="zip"){
            auto other=std::get_if<Value::ArrayPtr>(&args[0].data);
            if(!other||!*other)throw std::runtime_error("TypeError: zip expects an array");
            Array out;
            for(size_t i=0;i<std::min(p->size(),(*other)->size());++i)out.emplace_back(Array{(*p)[i],(**other)[i]});
            return Value(std::move(out));
            }if(n=="shuffle"||n=="sample"){
            static thread_local std::mt19937_64 engine(std::random_device{}());
            Array items=*p;std::shuffle(items.begin(),items.end(),engine);
            if(n=="shuffle")return Value(std::move(items));
            if(args.empty())return items.empty()?Value{}:items.front();
            const long long wanted=integer(args[0],n);
            if(wanted<0)throw std::runtime_error("ValueError: sample size cannot be negative");
            items.resize(std::min(items.size(),static_cast<size_t>(wanted)));
            return Value(std::move(items));
            }if(n=="sort_by"){
            Array items=*p,keys;
            for(const auto&item:items)keys.push_back(call(args[0],{item}));
            std::vector<size_t> order(items.size());
            for(size_t i=0;i<order.size();++i)order[i]=i;
            const auto before=[&](size_t left,size_t right){
            const Value&a=keys[left];const Value&b=keys[right];
            if(a.is_number()&&b.is_number())return num(a,n)<num(b,n);
            auto x=std::get_if<std::string>(&a.data);auto y=std::get_if<std::string>(&b.data);
            if(x&&y)return *x<*y;
            throw std::runtime_error("TypeError: sort_by keys must all be numbers or all be strings");};
            std::stable_sort(order.begin(),order.end(),before);
            Array sorted;for(size_t index:order)sorted.push_back(items[index]);
            return Value(std::move(sorted));
            }if(n=="sort"&&args.size()==1){
            // sort(compare): compare(a, b) returns <0, 0 or >0 (or true when a goes first). Stable merge sort.
            Array items=*p,buffer(items.size());
            const auto order=[&](const Value&left,const Value&right)->int{Value r=call(args[0],{left,right});
            if(auto b=std::get_if<bool>(&r.data))return *b?-1:1;
            if(!r.is_number())throw std::runtime_error("TypeError: sort comparison function must return a number");
            const double d=num(r,"sort");return d<0?-1:(d>0?1:0);};
            const size_t count=items.size();
            for(size_t width=1;width<count;width*=2){
            for(size_t lo=0;lo<count;lo+=2*width){const size_t mid=std::min(lo+width,count),hi=std::min(lo+2*width,count);
            size_t a=lo,b=mid,k=lo;
            while(a<mid&&b<hi)buffer[k++]=order(items[a],items[b])<=0?items[a++]:items[b++];
            while(a<mid)buffer[k++]=items[a++];
            while(b<hi)buffer[k++]=items[b++];
            }items.swap(buffer);}
            return Value(std::move(items));
            }if(n=="sort"){Array result=*p;
            if(result.empty())return Value(std::move(result));
            const bool numeric=result.front().is_number();
            for(const auto&x:result){if(x.is_number()!=numeric||(!numeric&&!std::holds_alternative<std::string>(x.data)))throw std::runtime_error("TypeError: Array.sort requires all elements to be numbers or all elements to be strings");
            if(numeric&&!std::isfinite(num(x,n)))throw std::runtime_error("ValueError: Array.sort requires finite numbers");
            }std::stable_sort(result.begin(),result.end(),[&](const Value&left,const Value&right){if (!numeric) return std::get<std::string>(left.data)<std::get<std::string>(right.data);long double l=std::holds_alternative<long long>(left.data)?static_cast<long double>(std::get<long long>(left.data)):static_cast<long double>(std::get<double>(left.data));long double r=std::holds_alternative<long long>(right.data)?static_cast<long double>(std::get<long long>(right.data)):static_cast<long double>(std::get<double>(right.data));return l<r;});
            return Value(std::move(result));
            }if(n=="include?"||n=="includes?"){need(args.size(),1,n);
            for(const auto&x:*p)if(equal(x,args[0]))return Value(true);
            return Value(false);
            }if(n=="append"){for(const auto&x:args)p->push_back(x);
            return Value(v);
            }if(n=="prepend"){p->insert(p->begin(),args.begin(),args.end());
            return Value(v);
            }if(n=="concat"){need(args.size(),1,n);
            auto other=std::get_if<Value::ArrayPtr>(&args[0].data);
            if(!other)throw std::runtime_error("TypeError: concat expects an Array");
            p->insert(p->end(),(*other)->begin(),(*other)->end());
            return Value(v);
            }if(n=="compact"){Array r;
            for(const auto&x:*p)if(!std::holds_alternative<Nil>(x.data))r.push_back(x);
            return Value(std::move(r));
            }if(n=="uniq"){Array r;
            for (const auto& x : *p) {
                bool found = false;
                for (const auto& y : r) {
                    if (equal(x, y)) { found = true; break; }
                }
                if (!found) r.push_back(x);
            }
            return Value(std::move(r));
            }if(n=="find"){need(args.size(),1,n);
            Array snapshot=*p;
            for(const auto&x:snapshot)if(call(args[0],{x}).is_truthy())return x;
            return Value{};
            }if(n=="each_with_index"){need(args.size(),1,n);
            Array snapshot=*p;
            for(size_t i=0;i<snapshot.size();++i)call(args[0],{snapshot[i],Value((long long)i)});
            return Value(v);
            }if(n=="reduce"){if(args.size()!=1&&args.size()!=2)throw std::runtime_error("ArgumentError: reduce expects a function and optional initial value");
            Array snapshot=*p;
            if(snapshot.empty()&&args.size()==1)return Value{};
            size_t i=0;
            Value acc;
            if(args.size()==2)acc=args[1];
            else acc=snapshot[i++];
            for(;i<snapshot.size();++i)acc=call(args[0],{acc,snapshot[i]});
            return acc;
            }if(n=="push"){for(auto&x:args)p->push_back(x);
            return Value((long long)p->size());
            }if(n=="pop"){if(p->empty())return Value{};
            Value x=p->back();
            p->pop_back();
            return x;
            }if(n=="shift"){if(p->empty())return Value{};
            Value x=p->front();
            p->erase(p->begin());
            return x;
            }if(n=="unshift"){p->insert(p->begin(),args.begin(),args.end());
            return Value((long long)p->size());
            }if(n=="insert"){need(args.size(),2,n);
            long long index=integer(args[0],n);
            if(index<0)index+=(long long)p->size();
            if(index<0)index=0;
            if(index>(long long)p->size())index=p->size();
            p->insert(p->begin()+index,args[1]);
            return Value(v);
            }if(n=="remove_at"){need(args.size(),1,n);
            long long index=integer(args[0],n);
            if(index<0)index+=(long long)p->size();
            if(index<0||index>=(long long)p->size())return Value{};
            Value removed=p->at(index);
            p->erase(p->begin()+index);
            return removed;
            }if(n=="clear"){p->clear();
            return Value{};
            }if(n=="first"||n=="last"){
            if(args.empty()){if(p->empty())return Value{};return n=="first"?p->front():p->back();}
            const long long wanted=integer(args[0],n);
            if(wanted<0)throw std::runtime_error("ValueError: "+n+" count cannot be negative");
            const size_t take=std::min(static_cast<size_t>(wanted),p->size());
            return Value(n=="first"?Array(p->begin(),p->begin()+take):Array(p->end()-take,p->end()));
            }
            if(n=="contains"){need(args.size(),1,n);
            for(auto&x:*p)if(equal(x,args[0]))return Value(true);
            return Value(false);
            }if(n=="count"){
            if(args.empty())return Value((long long)p->size());
            long long c=0;
            Array snapshot=*p;
            if(std::holds_alternative<Value::FunctionPtr>(args[0].data)){for(auto&x:snapshot)if(call(args[0],{x}).is_truthy())++c;}
            else{for(auto&x:snapshot)if(equal(x,args[0]))++c;}
            return Value(c);
            }if(n=="index"){need(args.size(),1,n);
            for(size_t i=0;i<p->size();++i)if(equal(p->at(i),args[0]))return Value((long long)i);
            return Value{};
            }if(n=="join"){need(args.size(),1,n);
            std::string r,sep=string_arg(args[0], 1);
            for(size_t i=0;i<p->size();++i){if(i)r+=sep;
            r+=p->at(i).to_string();
            }return Value(r);
            }if(n=="reverse"){std::reverse(p->begin(),p->end());
            return Value(v);
            }if(n=="length"||n=="size")return Value((long long)p->size());
            if(n=="slice"){if(args.size()<1||args.size()>2)throw std::runtime_error("ArgumentError: array.slice expects 1 or 2 arguments");
            long long start=integer(args[0],n), end=(long long)p->size();
            if(start<0)start+=(long long)p->size();
            if(start<0)start=0;
            if(start>(long long)p->size())start=p->size();
            if(args.size()==2){end=integer(args[1],n);
            if(end<0)end+=(long long)p->size();
            if(end<start)end=start;
            if(end>(long long)p->size())end=p->size();
            }Array r;
            for(long long i=start;i<end;++i)r.push_back(p->at((size_t)i));
            return Value(std::move(r));
            }if(n=="each"){need(args.size(),1,n);
            Array snapshot=*p;
            for(const auto&x:snapshot)call(args[0],{x});
            return Value(v);
            }if(n=="map"){need(args.size(),1,n);
            Array snapshot=*p;
            Array r;
            r.reserve(snapshot.size());
            for(const auto&x:snapshot)r.push_back(call(args[0],{x}));
            return Value(std::move(r));
            }if(n=="filter"){need(args.size(),1,n);
            Array snapshot=*p;
            Array r;
            for(const auto&x:snapshot)if(call(args[0],{x}).is_truthy())r.push_back(x);
            return Value(std::move(r));
            }if(n=="any"){need(args.size(),1,n);
            Array snapshot=*p;
            for(const auto&x:snapshot)if(call(args[0],{x}).is_truthy())return Value(true);
            return Value(false);
            }if(n=="all"){need(args.size(),1,n);
            Array snapshot=*p;
            for(const auto&x:snapshot)if(!call(args[0],{x}).is_truthy())return Value(false);
            return Value(true);
            }throw std::runtime_error("NoMethodError: array has no method '"+n+"'");
            };
        return make_native_method(std::move(f));
    }
    if (std::holds_alternative<std::string>(v.data))
    {
        auto f = [n, v](const std::vector<Value> &a) -> Value
            {check_method_arity("string",n,a.size());auto s=std::get<std::string>(v.data);
            if(n=="to_s"||n=="to_string")return Value(s);
            if(n=="empty?")return Value(s.empty());
            if(n=="partition"){const std::string sep=string_arg(a[0],1);
            if(sep.empty())throw std::runtime_error("ValueError: partition separator cannot be empty");
            const auto at=s.find(sep);
            if(at==std::string::npos)return Value(Array{Value(s),Value(std::string()),Value(std::string())});
            return Value(Array{Value(s.substr(0,at)),Value(sep),Value(s.substr(at+sep.size()))});}
            if(n=="center"){const long long width=integer(a[0],n);const std::string pad=a.size()==2?string_arg(a[1],1):std::string(" ");
            if(pad.empty())throw std::runtime_error("ValueError: center padding cannot be empty");
            const long long have=static_cast<long long>(utf8_offsets(s).size())-1;
            if(width<=have)return Value(s);
            if(width>100000000)throw std::runtime_error("ValueError: center width is too large");
            const long long total=width-have,left=total/2,right=total-left;
            const auto fill=[&](long long count){std::string out;for(long long i=0;i<count;++i)out+=pad;return out;};
            return Value(fill(left)+s+fill(right));}
            if(n=="is_digit?"||n=="is_alpha?"){if(s.empty())return Value(false);
            std::wstring wide;if(!unicode_regex::decode_utf8(s,wide))return Value(false);
            const auto&facet=std::use_facet<std::ctype<wchar_t>>(unicode_regex::utf8_locale());
            for(wchar_t c:wide)if(!(n=="is_digit?"?(c>=L'0'&&c<=L'9'):facet.is(std::ctype_base::alpha,c)))return Value(false);
            return Value(true);}
            if(n=="capitalize"){if(!s.empty())s[0]=(char)std::toupper((unsigned char)s[0]);
            return Value(s);
            }if(n=="chars"){Array r;
            auto offsets=utf8_offsets(s);
            r.reserve(offsets.size() ? offsets.size()-1 : 0);
            for(size_t i=0;i+1<offsets.size();++i)r.emplace_back(s.substr(offsets[i],offsets[i+1]-offsets[i]));
            return Value(std::move(r));
            }if(n=="to_chars") { Array r; auto offsets=utf8_offsets(s); r.reserve(offsets.size() ? offsets.size()-1 : 0); for(size_t i=0;i+1<offsets.size();++i) r.emplace_back(s.substr(offsets[i],offsets[i+1]-offsets[i])); return Value(std::move(r));
            }if(n=="bytes") { Array r; r.reserve(s.size()); for(unsigned char byte : s) r.emplace_back((long long)byte); return Value(std::move(r));
            }if(n=="byte_length") return Value((long long)s.size());
            if(n=="is_blank?") return Value(s.find_first_not_of(" \t\r\n\f\v")==std::string::npos);
            if(n=="is_ascii?") return Value(std::all_of(s.begin(),s.end(),[](unsigned char c){return c<0x80;}));
            if(n=="count") { need(a.size(),1,n); const auto needle=string_arg(a[0],1); if(needle.empty()) throw std::runtime_error("ValueError: count argument cannot be empty"); long long count=0; size_t pos=0; while((pos=s.find(needle,pos))!=std::string::npos){++count;pos+=needle.size();} return Value(count); }
            if(n=="last_index_of") { need(a.size(),1,n); const auto pos=s.rfind(string_arg(a[0],1)); return pos==std::string::npos?Value{}:Value((long long)utf8_offsets(s.substr(0,pos)).size()-1); }
            if(n=="lines") { Array r; size_t pos=0; while(pos<s.size()){size_t end=s.find('\n',pos); if(end==std::string::npos){r.emplace_back(s.substr(pos));pos=s.size();}else{size_t length=end-pos; if(length && s[pos+length-1]=='\r')--length; r.emplace_back(s.substr(pos,length));pos=end+1;}} if(s.empty()) return Value(std::move(r)); if(s.back()=='\n') return Value(std::move(r)); return Value(std::move(r)); }
            if(n=="words") { Array r; size_t pos=0; while(pos<s.size()){while(pos<s.size()&&std::isspace((unsigned char)s[pos]))++pos; if(pos>=s.size())break; size_t end=pos; while(end<s.size()&&!std::isspace((unsigned char)s[end]))++end; r.emplace_back(s.substr(pos,end-pos)); pos=end;} return Value(std::move(r)); }
            if(n=="remove_prefix") { need(a.size(),1,n); const auto prefix=string_arg(a[0],1); return Value(s.rfind(prefix,0)==0?s.substr(prefix.size()):s); }
            if(n=="remove_suffix") { need(a.size(),1,n); const auto suffix=string_arg(a[0],1); return Value(s.size()>=suffix.size()&&s.compare(s.size()-suffix.size(),suffix.size(),suffix)==0?s.substr(0,s.size()-suffix.size()):s); }
            if(n=="pad_left"||n=="pad_right") { if(a.empty()||a.size()>2) throw std::runtime_error("ArgumentError: "+n+" expects 1 or 2 arguments"); long long width=integer(a[0],n); if(width<0) throw std::runtime_error("ValueError: padding width cannot be negative"); std::string fill=a.size()==2?string_arg(a[1],2):" "; if(fill.empty()) throw std::runtime_error("ValueError: padding string cannot be empty"); auto count=(long long)utf8_offsets(s).size()-1; if(width<=count)return Value(s); std::string padding; while((long long)utf8_offsets(padding).size()-1<width-count) padding+=fill; padding=s.substr(0,0)+padding; auto po=utf8_offsets(padding); padding.resize(po[(size_t)(width-count)]); return Value(n=="pad_left"?padding+s:s+padding); }
            if(n=="index_of"){need(a.size(),1,n);
            auto pos=s.find(string_arg(a[0],1));
            return pos==std::string::npos?Value{}:Value((long long)utf8_offsets(s.substr(0,pos)).size()-1);
            }if(n=="upper"||n=="upcase"){s=change_case(s,true);
            return Value(s);
            }if(n=="lower"||n=="downcase"){s=change_case(s,false);
            return Value(s);
            }if(n=="strip"||n=="trim"){auto b=s.find_first_not_of(" \t\r\n"),e=s.find_last_not_of(" \t\r\n");
            return Value(b==std::string::npos?"":s.substr(b,e-b+1));
            }if(n=="contains"||n=="starts_with"||n=="ends_with"){need(a.size(),1,n);
            auto q=string_arg(a[0], 1);
            if(n=="contains")return Value(s.find(q)!=std::string::npos);
            if(n=="starts_with")return Value(s.rfind(q,0)==0);
            return Value(q.size()<=s.size()&&s.compare(s.size()-q.size(),q.size(),q)==0);
            }if(n=="length"||n=="size")return Value((long long)(utf8_offsets(s).size()-1));
            if(n=="reverse")return Value(utf8_reverse(s));
            if(n=="repeat"){need(a.size(),1,n);
            long long k=integer(a[0],n);
            if(k<0)throw std::runtime_error("ValueError: repeat count cannot be negative");
            std::string r;
            if (!s.empty() && k > 0) {
                if (static_cast<unsigned long long>(k) > r.max_size() / s.size())
                    throw std::runtime_error("ValueError: repeated string is too large");
                r.reserve(s.size() * static_cast<std::size_t>(k));
                for(long long i=0;i<k;++i) r.append(s);
            }
            return Value(r);
            }if(n=="to_int"||n=="to_i"){try{std::size_t used=0;
            long long value=std::stoll(s,&used,10);
            while(used<s.size()&&std::isspace((unsigned char)s[used]))++used;
            if(used!=s.size())throw std::invalid_argument("trailing characters");
            return Value(value);
            }catch(...){throw std::runtime_error("ValueError: invalid integer string");
            }}if(n=="to_float"||n=="to_f"){try{std::size_t used=0;
            double value=std::stod(s,&used);
            while(used<s.size()&&std::isspace((unsigned char)s[used]))++used;
            if(used!=s.size()||!std::isfinite(value))throw std::invalid_argument("invalid float");
            return Value(value);
            }catch(...){throw std::runtime_error("ValueError: invalid float string");
            }}if(n=="slice"){if(a.size()<1||a.size()>2)throw std::runtime_error("ArgumentError: slice expects 1 or 2 arguments");
            auto offsets=utf8_offsets(s);
            long long count=(long long)offsets.size()-1;
            long long start=integer(a[0],n);
            if(start<0)start+=count;
            if(start<0)start=0;
            if(start>count)start=count;
            long long end=count;
            if(a.size()==2){end=integer(a[1],n);
            if(end<0)end+=count;
            if(end<start)end=start;
            if(end>count)end=count;
            }return Value(s.substr(offsets[(size_t)start],offsets[(size_t)end]-offsets[(size_t)start]));
            }if(n=="char_at"){need(a.size(),1,n);
            auto offsets=utf8_offsets(s);
            long long count=(long long)offsets.size()-1;
            long long index=integer(a[0],n);
            if(index<0)index+=count;
            if(index<0||index>=count)return Value{};
            return Value(s.substr(offsets[(size_t)index],offsets[(size_t)index+1]-offsets[(size_t)index]));
            }if(n=="split"&&a.empty()){
            // No separator: split on runs of whitespace and drop empty pieces.
            Array words;std::string current;
            for(unsigned char c:s){if(std::isspace(c)){if(!current.empty()){words.emplace_back(current);current.clear();}}else current.push_back(static_cast<char>(c));}
            if(!current.empty())words.emplace_back(current);
            return Value(std::move(words));
            }if(n=="split"){need(a.size(),1,n);
            auto sep=string_arg(a[0], 1);
            if(sep.empty())throw std::runtime_error("ValueError: split separator cannot be empty");
            Array r;
            size_t pos=0;
            while(true){auto q=s.find(sep,pos);
            if(q==std::string::npos){r.emplace_back(s.substr(pos));
            break;
            }r.emplace_back(s.substr(pos,q-pos));
            pos=q+sep.size();
            }return Value(std::move(r));
            }if(n=="replace"){need(a.size(),2,n);
            auto from=string_arg(a[0], 1),to=string_arg(a[1], 2);
            if(from.empty())throw std::runtime_error("ValueError: replace search string cannot be empty");
            size_t pos=0;
            while((pos=s.find(from,pos))!=std::string::npos){s.replace(pos,from.size(),to);
            pos+=to.size();
            }return Value(s);
            }throw std::runtime_error("NoMethodError: string has no method '"+n+"'");
            };
        return make_native_method(std::move(f));
    }
    if (v.is_number())
    {
        auto f = [this, n, v](const std::vector<Value> &a) -> Value
            {check_method_arity("number",n,a.size());double x=num(v,n);
            if(n=="sign")return Value(x>0?1LL:(x<0?-1LL:0LL));
            if(n=="gcd"||n=="lcm"){long long left=integer(v,n),right=integer(a[0],n);
            if(left==std::numeric_limits<long long>::min()||right==std::numeric_limits<long long>::min())throw std::runtime_error("OverflowError: "+n+" overflow");
            left=left<0?-left:left;right=right<0?-right:right;
            long long x1=left,y1=right;while(y1){long long t=x1%y1;x1=y1;y1=t;}
            if(n=="gcd")return Value(x1);
            if(x1==0)return Value(0LL);
            long long product=0;if(checked_mul_i64(left/x1,right,product))throw std::runtime_error("OverflowError: lcm overflow");
            return Value(product);}
            if(n=="digits"){long long whole=integer(v,n);if(whole<0)whole=-whole;
            Array out;std::string text=std::to_string(whole);for(char c:text)out.emplace_back(static_cast<long long>(c-'0'));return Value(std::move(out));}
            if(n=="divmod"){const long long left=integer(v,n),right=integer(a[0],n);
            if(right==0)throw std::runtime_error("ZeroDivisionError: divmod by zero");
            if(right==-1)return Value(Array{Value(left==std::numeric_limits<long long>::min()?throw std::runtime_error("OverflowError: divmod overflow"):-left),Value(0LL)});
            long long quotient=left/right,remainder=left%right;
            if(remainder!=0&&((remainder<0)!=(right<0))){--quotient;remainder+=right;}
            return Value(Array{Value(quotient),Value(remainder)});}
            if(n=="times"){const long long count=integer(v,n);for(long long i=0;i<count;++i)call(a[0],{Value(i)});return v;}
            if(n=="abs")return Value(std::fabs(x));
            if(n=="floor")return Value(std::floor(x));
            if(n=="ceil")return Value(std::ceil(x));
            if(n=="round"){if(a.empty())return Value(std::round(x));
            const long long digits=integer(a[0],n);
            if(digits<-15||digits>15)throw std::runtime_error("ValueError: round digits must be between -15 and 15");
            if(std::holds_alternative<long long>(v.data)&&digits>=0)return v;
            const double factor=std::pow(10.0,static_cast<double>(std::abs(digits)));
            if(!std::isfinite(factor) || factor == 0.0) return Value(x);
            const double scaled = digits >= 0 ? x * factor : x / factor;
            if(!std::isfinite(scaled)) return Value(x);
            const double rounded = std::round(scaled);
            return Value(digits >= 0 ? rounded / factor : rounded * factor);}
            if(n=="sqrt"){if(x<0)throw std::runtime_error("ValueError: sqrt domain error");
            return Value(std::sqrt(x));
            }if(n=="sin")return Value(std::sin(x));
            if(n=="cos")return Value(std::cos(x));
            if(n=="tan")return Value(std::tan(x));
            if(n=="log"){if(x<=0)throw std::runtime_error("ValueError: log domain error");
            return Value(std::log(x));
            }if(n=="to_int"||n=="to_i")return Value((long long)x);
            if(n=="to_float"||n=="to_f")return Value(x);
            if(n=="to_string"||n=="to_s")return Value(v.to_string());
            if(n=="is_integer?")return Value(std::isfinite(x)&&std::floor(x)==x);
            if(n=="positive?")return Value(x>0);
            if(n=="negative?")return Value(x<0);
            if(n=="zero?")return Value(x==0);
            if(n=="even?"||n=="odd?"){if(!std::holds_alternative<long long>(v.data))throw std::runtime_error("TypeError: "+n+" requires an integer");
            bool even=(std::get<long long>(v.data)%2)==0;
            return Value(n=="even?"?even:!even);
            }if(n=="clamp"){need(a.size(),2,n);
            double low=num(a[0],n),high=num(a[1],n);
            if(low>high)throw std::runtime_error("ValueError: clamp minimum cannot exceed maximum");
            return Value(std::max(low,std::min(x,high)));
            }if(n=="to_binary"||n=="to_hex"||n=="to_octal"){if(a.size()>1)throw std::runtime_error("ArgumentError: "+n+" expects 0 or 1 argument(s)");
            long long width=a.empty()?0:integer(a[0],n);
            int base=n=="to_binary"?2:(n=="to_hex"?16:8);
            const char* digits="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
            long long iv=static_cast<long long>(x);
            bool negative=iv<0;
            unsigned long long magnitude=negative?static_cast<unsigned long long>(-(iv+1))+1ULL:static_cast<unsigned long long>(iv);
            std::string out;
            do{out.push_back(digits[magnitude%static_cast<unsigned long long>(base)]);
            magnitude/=static_cast<unsigned long long>(base);
            }while(magnitude!=0);
            std::reverse(out.begin(),out.end());
            if(width<0)throw std::runtime_error("ValueError: "+n+" width cannot be negative");
            if(width>(long long)out.size())out.insert(0,(size_t)(width-out.size()),'0');
            if(negative)out.insert(out.begin(),'-');
            return Value(out);
            }if(n=="pow"){need(a.size(),1,n);
            return Value(std::pow(x,num(a[0],n)));
            }throw std::runtime_error("NoMethodError: number has no method '"+n+"'");
            };
        return make_native_method(std::move(f));
    }
    if (auto m = std::get_if<Value::MapPtr>(&v.data))
    {
        auto mp = *m;
        if (arity_table("map").count(n))
        {
            auto f = [this, mp, n](const std::vector<Value> &a) -> Value
            {check_method_arity("map",n,a.size());if(n=="to_s"||n=="to_string")return Value(Value(mp).to_string());
            if(n=="empty?")return Value(mp->empty());
            if(n=="length"||n=="size")return Value(static_cast<long long>(mp->size()));
            if(n=="fetch"){if(a.size()<1||a.size()>2)throw std::runtime_error("ArgumentError: fetch expects 1 or 2 arguments");
            auto i=mp->find(string_arg(a[0],1));
            if(i!=mp->end())return i->second;
            if(a.size()==2)return a[1];
            throw std::runtime_error("KeyError: key not found: "+string_arg(a[0],1));
            }if(n=="merge"){need(a.size(),1,n);
            auto other=std::get_if<Value::MapPtr>(&a[0].data);
            if(!other)throw std::runtime_error("TypeError: merge expects a Map");
            Map merged=*mp;
            for(const auto&entry:**other)merged.insert_or_assign(entry.first,entry.second);
            return Value(std::move(merged));
            }if(n=="pick"||n=="omit"){
            Map picked;
            std::set<std::string> wanted;
            for(const auto&key:a)wanted.insert(string_arg(key,1));
            for(const auto&entry:*mp)if((wanted.count(entry.first)!=0)==(n=="pick"))picked.insert_or_assign(entry.first,entry.second);
            return Value(std::move(picked));
            }if(n=="invert"){
            Map inverted;
            for(const auto&entry:*mp)inverted.insert_or_assign(entry.second.to_string(),Value(entry.first));
            return Value(std::move(inverted));
            }if(n=="transform_values"){
            Map snapshot=*mp,changed;
            for(const auto&entry:snapshot)changed.insert_or_assign(entry.first,call(a[0],{entry.second}));
            return Value(std::move(changed));
            }if(n=="select"||n=="filter"||n=="reject"){
            Map snapshot=*mp,kept;
            for(const auto&entry:snapshot)if(call(a[0],{Value(entry.first),entry.second}).is_truthy()==(n!="reject"))kept.insert_or_assign(entry.first,entry.second);
            return Value(std::move(kept));
            }if(n=="each"){need(a.size(),1,n);
            Map snapshot=*mp;
            for(const auto&entry:snapshot)call(a[0],{Value(entry.first),entry.second});
            return Value(mp);
            }if(n=="to_a"){need(a.size(),0,n);
            Array rows;
            for(const auto&entry:*mp)rows.emplace_back(Array{Value(entry.first),entry.second});
            return Value(std::move(rows));
            }if(n=="get"){need(a.size(),1,n);
            auto k=string_arg(a[0], 1);
            auto i=mp->find(k);
            return i==mp->end()?Value{}:i->second;
            }if(n=="set"){need(a.size(),2,n);
            mp->insert_or_assign(string_arg(a[0], 1),a[1]);
            return a[1];
            }if(n=="has"||n=="has_key?"){need(a.size(),1,n);
            return Value(mp->count(string_arg(a[0], 1))!=0);
            }if(n=="delete"){need(a.size(),1,n);
            return Value(mp->erase(string_arg(a[0], 1))!=0);
            }if(n=="keys"){Array r;
            for(auto&[k,x]:*mp)r.emplace_back(k);
            return Value(std::move(r));
            }if(n=="values"){Array r;
            for(auto&[k,x]:*mp)r.push_back(x);
            return Value(std::move(r));
            }mp->clear();
            return Value{};
            };
            return make_native_method(std::move(f));
        }
        auto i = mp->find(n);
        if (i != mp->end())
            return i->second;
        throw std::runtime_error("NoMethodError: map has no key or method '" + n + "'");
    }
    throw std::runtime_error("NoMethodError: member '" + n + "' not found on " + v.type_name());
}
void Interpreter::member_set(const Value &v, const std::string &n, Value x)
{
    if (auto i = std::get_if<Value::InstancePtr>(&v.data))
    {
        auto type_it = (*i)->field_types.find(n);
        if (type_it != (*i)->field_types.end() && !type_it->second.empty())
            require_type(type_it->second, x, "field '" + n + "'");
        (*i)->fields[n] = std::move(x);
        return;
    }
    if (auto m = std::get_if<Value::MapPtr>(&v.data))
    {
        (*m)->insert_or_assign(n, std::move(x));
        return;
    }
    throw std::runtime_error("TypeError: only instances and maps have assignable members");
}
Value Interpreter::assign_target(const ExprPtr &t, const Token &o, const Value &v)
{
    if (auto x = std::dynamic_pointer_cast<Variable>(t))
    {
        Value nv = o.type == TokenType::Equal ? v : compound(env_->get(x->name), o, v);
        if (!env_->assign(x->name, nv))
            env_->define(x->name, nv);
        return nv;
    }
    if (auto x = std::dynamic_pointer_cast<Index>(t))
    {
        Value obj = evaluate(x->object);
        Value key = evaluate(x->index);
        if (auto p = std::get_if<Value::ArrayPtr>(&obj.data))
        {
            auto idx = (int)integer(key, "index");
            if (idx < 0)
                idx += (int)(*p)->size();
            if (idx < 0 || idx >= (int)(*p)->size())
                throw std::runtime_error("IndexError: array index out of range");
            (*p)->at(idx) = o.type == TokenType::Equal ? v : compound((*p)->at(idx), o, v);
            return (*p)->at(idx);
        }
        if (auto m = std::get_if<Value::MapPtr>(&obj.data))
        {
            if (!std::holds_alternative<std::string>(key.data))
                throw std::runtime_error("TypeError: map index must be a string");
            const std::string& name = std::get<std::string>(key.data);
            auto it = (*m)->find(name);
            Value current = it == (*m)->end() ? Value{} : it->second;
            Value nv = o.type == TokenType::Equal ? v : compound(current, o, v);
            (*m)->insert_or_assign(name, nv);
            return nv;
        }
        throw std::runtime_error("TypeError: indexed assignment requires an array or map");
    }
    if (auto x = std::dynamic_pointer_cast<Member>(t))
    {
        Value obj = evaluate(x->object);
        Value nv = o.type == TokenType::Equal ? v : compound(member_get(obj, x->name), o, v);
        member_set(obj, x->name, nv);
        return nv;
    }
    throw std::runtime_error("SyntaxError: left side of assignment is not assignable");
}
Value Interpreter::evaluate(const ExprPtr &e)
{
    lucy::check_stack();

    try { return evaluate_impl(e); }
    catch (const ReturnSignal&) { throw; }
    catch (const BreakSignal&) { throw; }
    catch (const ContinueSignal&) { throw; }
    catch (const std::exception& ex) {
        const std::string message = ex.what();
        if (!e || e->location.line == 0 || message.find("[Lucy source:") != std::string::npos) throw;
        rethrow_as(ex, message + " [Lucy source: " + current_file_ + ":" +
            std::to_string(e->location.line) + ":" + std::to_string(e->location.column) + "]");
    }
}
Value Interpreter::evaluate_impl(const ExprPtr &e)
{
    if (auto x = std::dynamic_pointer_cast<Literal>(e))
    {
        if (std::holds_alternative<std::string>(x->value.data))
            return Value(interpolate(std::get<std::string>(x->value.data)));
        return x->value;
    }
    if (auto x = std::dynamic_pointer_cast<SuperExpr>(e))
    {
        Value self_value = env_->get("self");
        auto instance = std::get_if<Value::InstancePtr>(&self_value.data);
        if (!instance) throw std::runtime_error("TypeError: super is only valid inside an instance method");
        Value owner_value = env_->get("__lucy_method_owner");
        auto owner = std::get_if<Value::ClassPtr>(&owner_value.data);
        if (!owner || !*owner || !(*owner)->parent)
            throw std::runtime_error("NoMethodError: super has no parent class to search");
        for (auto parent = (*owner)->parent; parent; parent = parent->parent) {
            auto found = parent->methods.find(x->method);
            if (found != parent->methods.end()) {
                auto raw = std::get_if<Value::FunctionPtr>(&found->second.data);
                if (!raw) return found->second;
                auto bound = std::make_shared<Function>();
                *bound = **raw;
                bound->bound_self = *instance;
                return Value(bound);
            }
        }
        throw std::runtime_error("NoMethodError: parent hierarchy has no method '" + x->method + "'");
    }
    if (auto x = std::dynamic_pointer_cast<Variable>(e))
    {
        try
        {
            return env_->get(x->name);
        }
        catch (...)
        {
            auto it = builtins_.find(x->name);
            if (it != builtins_.end())
            {
                auto f = std::make_shared<Function>();
                f->name = x->name;
                f->native = it->second;
                return Value(f);
            }
            throw;
        }
    }
    if (auto x = std::dynamic_pointer_cast<ArrayExpr>(e))
    {
        Array a;
        for (auto &i : x->items)
            a.push_back(evaluate(i));
        return Value(std::move(a));
    }
    if (auto x = std::dynamic_pointer_cast<MapExpr>(e))
    {
        Map m;
        for (auto &[k, v] : x->items)
            m[k] = evaluate(v);
        return Value(std::move(m));
    }
    if (auto x = std::dynamic_pointer_cast<Index>(e))
    {
        Value o = evaluate(x->object);
        Value key = evaluate(x->index);
        long long i = key.is_number() ? integer(key, "index") : 0;
        if (auto a = std::get_if<Value::ArrayPtr>(&o.data))
        {
            if (auto r = std::dynamic_pointer_cast<RangeExpr>(x->index))
            {
                long long start = integer(evaluate(r->a), "slice");
                long long end = integer(evaluate(r->b), "slice");
                long long n = static_cast<long long>((*a)->size());
                if (start < 0) start += n;
                if (end < 0) end += n;
                if (start < 0) start = 0;
                if (start > n) start = n;
                if (r->inclusive) { if (end < -1) end = -1; if (end >= n) end = n - 1; }
                else { if (end < 0) end = 0; if (end > n) end = n; }
                Array result;
                if (r->inclusive)
                {
                    for (long long j = start; j <= end; ++j) result.push_back((*a)->at(static_cast<size_t>(j)));
                }
                else
                {
                    for (long long j = start; j < end; ++j) result.push_back((*a)->at(static_cast<size_t>(j)));
                }
                return Value(std::move(result));
            }
            if (i < 0)
                i += (long long)(*a)->size();
            if (i < 0 || i >= (long long)(*a)->size())
                throw std::runtime_error("IndexError: array index out of range");
            return (*a)->at((size_t)i);
        }
        if (auto m = std::get_if<Value::MapPtr>(&o.data))
        {
            if (!std::holds_alternative<std::string>(key.data))
                throw std::runtime_error("TypeError: map index must be a string");
            std::string k = std::get<std::string>(key.data);
            auto it = (*m)->find(k);
            return it == (*m)->end() ? Value{} : it->second;
        }
        if (auto s = std::get_if<std::string>(&o.data))
        {
            const auto offsets = utf8_offsets(*s);
            const long long n = static_cast<long long>(offsets.size()) - 1;
            if (auto r = std::dynamic_pointer_cast<RangeExpr>(x->index))
            {
                long long start = integer(evaluate(r->a), "slice");
                long long end = integer(evaluate(r->b), "slice");
                if (start < 0) start += n;
                if (end < 0) end += n;
                start = std::max(0LL, std::min(start, n));
                if (r->inclusive)
                    end = std::max(-1LL, std::min(end, n - 1));
                else
                    end = std::max(0LL, std::min(end, n));

                const long long stop = r->inclusive ? end + 1 : end;
                if (stop <= start)
                    return Value(std::string{});
                const auto byte_start = offsets[static_cast<std::size_t>(start)];
                const auto byte_end = offsets[static_cast<std::size_t>(stop)];
                return Value(s->substr(byte_start, byte_end - byte_start));
            }
            if (i < 0)
                i += n;
            if (i < 0 || i >= n)
                throw std::runtime_error("IndexError: string index out of range");
            const auto begin = offsets[static_cast<std::size_t>(i)];
            const auto end = offsets[static_cast<std::size_t>(i + 1)];
            return Value(s->substr(begin, end - begin));
        }
        throw std::runtime_error("TypeError: indexing requires array, map, or string");
    }
    if (auto x = std::dynamic_pointer_cast<Member>(e))
        return member_get(evaluate(x->object), x->name);
    if (auto x = std::dynamic_pointer_cast<ShellExpr>(e))
    {
        FILE *p = LUCY_POPEN(x->command.c_str(), "r");
        if (!p)
            throw std::runtime_error("ShellError: cannot start command");
        std::string o;
        char b[256];
        while (fgets(b, sizeof b, p))
            o += b;
        int rc = LUCY_PCLOSE(p);
        while (!o.empty() && (o.back() == '\n' || o.back() == '\r'))
            o.pop_back();
        if (rc != 0)
            throw std::runtime_error("ShellError: command failed with status " + std::to_string(rc));
        return Value(o);
    }
    if (auto x = std::dynamic_pointer_cast<RangeExpr>(e))
    {
        long long a = integer(evaluate(x->a), "range"), b = integer(evaluate(x->b), "range");
        Array r;
        {
            const unsigned long long distance = a <= b ? static_cast<unsigned long long>(b) - static_cast<unsigned long long>(a)
                                                       : static_cast<unsigned long long>(a) - static_cast<unsigned long long>(b);
            const unsigned long long items = distance + (x->inclusive ? 1ULL : 0ULL);
            if (items > kMaxMaterializedRange) range_too_large(items);
            r.reserve(static_cast<size_t>(items));
        }
        if (a <= b)
            for (long long i = a; i <= (x->inclusive ? b : b - 1); ++i)
                r.emplace_back(i);
        else
            for (long long i = a; i >= (x->inclusive ? b : b + 1); --i)
                r.emplace_back(i);
        return Value(std::move(r));
    }
    if (auto x = std::dynamic_pointer_cast<Unary>(e))
    {
        if (x->op.type == TokenType::Increment || x->op.type == TokenType::Decrement)
        {
            Value old = evaluate(x->right);
            Token q = x->op;
            q.type = x->op.type == TokenType::Increment ? TokenType::PlusEqual : TokenType::MinusEqual;
            Value nv = assign_target(x->right, q, Value(1));
            return x->postfix ? old : nv;
        }
        Value v = evaluate(x->right);
        if (x->op.type == TokenType::Not)
            return Value(!v.is_truthy());
        if (x->op.type == TokenType::Minus) {
            if (auto i = std::get_if<long long>(&v.data)) {
                if (*i == std::numeric_limits<long long>::min()) throw std::runtime_error("OverflowError: unary negation overflow");
                return Value(-*i);
            }
            return Value(-num(v, "-"));
        }
        if (x->op.type == TokenType::Plus) {
            if (std::holds_alternative<long long>(v.data)) return v;
            return Value(num(v, "+"));
        }
        if (x->op.type == TokenType::BitNot)
            return Value(~integer(v, "~"));
        throw std::runtime_error("TypeError: invalid unary operator '" + x->op.lexeme + "'");
    }
    if (auto x = std::dynamic_pointer_cast<Binary>(e))
    {
        if (x->op.type == TokenType::Coalesce)
        {
            try
            {
                auto a = evaluate(x->left);
                return std::holds_alternative<Nil>(a.data) ? evaluate(x->right) : a;
            }
            catch (const std::runtime_error &error)
            {
                const std::string message = error.what();
                if (message.rfind("NameError: undefined variable '", 0) == 0)
                    return evaluate(x->right);
                throw;
            }
        }
        if (x->op.type == TokenType::And)
        {
            auto a = evaluate(x->left);
            return Value(a.is_truthy() && evaluate(x->right).is_truthy());
        }
        if (x->op.type == TokenType::Or)
        {
            auto a = evaluate(x->left);
            return Value(a.is_truthy() || evaluate(x->right).is_truthy());
        }
        return binary(evaluate(x->left), x->op, evaluate(x->right));
    }
    if (auto x = std::dynamic_pointer_cast<Ternary>(e))
        return evaluate(x->c).is_truthy() ? evaluate(x->t) : evaluate(x->f);
    if (auto x = std::dynamic_pointer_cast<LambdaExpr>(e))
    {
        auto f = std::make_shared<Function>();
        f->name = "<lambda>";
        f->params = x->params;
        f->closure = env_;
        f->body = std::make_shared<Block>(std::vector<StmtPtr>{std::make_shared<ReturnStmt>(x->body)});
        return Value(f);
    }
    if (auto x = std::dynamic_pointer_cast<Call>(e))
    {
        Value f = evaluate(x->callee);
        std::vector<Value> a;
        std::vector<std::string> names;
        for (auto &i : x->args)
        {
            a.push_back(evaluate(i.value));
            names.push_back(i.name);
        }
        return call(f, a, names, x->location);
    }
    throw std::runtime_error("RuntimeError: invalid expression");
}
Value Interpreter::call(const Value &v, const std::vector<Value> &a, const std::vector<std::string> &names,
                         SourceLocation call_location)
{
    auto p = std::get_if<Value::FunctionPtr>(&v.data);
    if (!p)
        throw std::runtime_error("TypeError: " + v.type_name() + " is not callable");
    auto f = *p;
    if (f->native)
        return f->native(a);
    if (call_depth_ >= max_call_depth_)
        throw std::runtime_error("RecursionError: maximum call depth of " + std::to_string(max_call_depth_) + " exceeded");
    struct CallDepthGuard {
        std::size_t &depth;
        explicit CallDepthGuard(std::size_t &d) : depth(d) { ++depth; }
        ~CallDepthGuard() { --depth; }
    } call_depth_guard(call_depth_);
    std::vector<std::string> arg_names = names;
    if (arg_names.empty() && !a.empty())
        arg_names.assign(a.size(), "");
    if (arg_names.size() != a.size())
        throw std::runtime_error("RuntimeError: invalid call argument metadata");
    std::vector<Value> bound(f->params.size());
    std::vector<bool> supplied(f->params.size(), false);
    std::vector<Value> positional_values;
    size_t next_param = 0;
    bool named_seen = false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (arg_names[i].empty())
        {
            if (named_seen)
                throw std::runtime_error("ArgumentError: positional argument cannot follow named argument");
            positional_values.push_back(a[i]);
            while (next_param < f->params.size() && supplied[next_param])
                ++next_param;
            if (next_param >= f->params.size())
                throw std::runtime_error("ArgumentError: function '" + f->name + "' received too many arguments");
            if (f->params[next_param].variadic)
                continue;
            bound[next_param] = a[i];
            supplied[next_param] = true;
            ++next_param;
        }
        else
        {
            named_seen = true;
            bool found = false;
            for (size_t j = 0; j < f->params.size(); ++j)
                if (f->params[j].name == arg_names[i])
                {
                    if (f->params[j].variadic)
                        throw std::runtime_error("ArgumentError: variadic parameter '" + arg_names[i] + "' must be passed positionally");
                    if (supplied[j])
                        throw std::runtime_error("ArgumentError: multiple values for argument '" + names[i] + "'");
                    bound[j] = a[i];
                    supplied[j] = true;
                    found = true;
                    break;
                }
            if (!found)
                throw std::runtime_error("ArgumentError: function '" + f->name + "' has no parameter named '" + arg_names[i] + "'");
        }
    }
    auto old = env_;
    const std::string old_file = current_file_;
    const std::string caller_file = current_file_;
    if (!f->source_file.empty()) current_file_ = f->source_file;
    env_ = make_environment(f->closure ? f->closure : globals_);
    ScopeRelease release{env_};
    if (f->bound_self)
        env_->define("self", Value(f->bound_self));
    else if (f->bound_value)
        env_->define("self", *f->bound_value);
    if (auto owner = f->owner_class.lock()) env_->define("__lucy_method_owner", Value(owner));
    try
    {
        size_t positional_index = 0;
        for (size_t i = 0; i < f->params.size(); ++i)
        {
            auto &param = f->params[i];
            if (param.variadic)
            {
                Array rest;
                while (positional_index < positional_values.size())
                    rest.push_back(positional_values[positional_index++]);
                env_->define(param.name, Value(std::move(rest)));
            }
            else if (supplied[i])
            {
                ++positional_index;
                if (!param.type_name.empty()) require_type(param.type_name, bound[i], "parameter '" + param.name + "'");
                env_->define(param.name, bound[i], false, param.type_name);
            }
            else if (param.default_value)
            {
                Value dv = evaluate(param.default_value);
                if (!param.type_name.empty()) require_type(param.type_name, dv, "parameter '" + param.name + "'");
                env_->define(param.name, std::move(dv), false, param.type_name);
            }
            else
            {
                throw std::runtime_error("ArgumentError: missing required argument '" + param.name + "' in function '" + f->name + "'");
            }
        }
        execute(f->body);
    }
    catch (const ReturnSignal &r)
    {
        env_ = old;
        current_file_ = old_file;
        if (!f->return_type.empty()) require_type(f->return_type, r.value, "return value of function '" + f->name + "'");
        return r.value;
    }
    catch (const std::exception &error)
    {
        env_ = old;
        current_file_ = old_file;
        std::string detail = error.what();
        detail += "\n  at " + f->name;
        if (!f->source_file.empty()) {
            detail += " (defined at " + f->source_file;
            if (f->location.line) detail += ":" + std::to_string(f->location.line) + ":" + std::to_string(f->location.column);
            detail += ")";
        }
        if (call_location.line > 0 && !caller_file.empty()) {
            detail += "\n  called from " + caller_file + ":" +
                std::to_string(call_location.line) + ":" + std::to_string(call_location.column);
        }
        rethrow_as(error, detail);
    }
    catch (...)
    {
        env_ = old;
        current_file_ = old_file;
        throw;
    }
    env_ = old;
    current_file_ = old_file;
    Value implicit{};
    if (!f->return_type.empty()) require_type(f->return_type, implicit, "return value of function '" + f->name + "'");
    return implicit;
}
Value Interpreter::execute(const StmtPtr &s)
{
    lucy::check_stack();

    try { return execute_impl(s); }
    catch (const ReturnSignal&) { throw; }
    catch (const BreakSignal&) { throw; }
    catch (const ContinueSignal&) { throw; }
    catch (const std::exception& ex) {
        const std::string message = ex.what();
        if (!s || s->location.line == 0 || message.find("[Lucy source:") != std::string::npos) throw;
        rethrow_as(ex, message + " [Lucy source: " + current_file_ + ":" +
            std::to_string(s->location.line) + ":" + std::to_string(s->location.column) + "]");
    }
}
Value Interpreter::execute_impl(const StmtPtr &s)
{
    if (auto x = std::dynamic_pointer_cast<ExprStmt>(s))
    {
        Value v = evaluate(x->expr);
        if (std::holds_alternative<Value::FunctionPtr>(v.data))
            return call(v, {});
        return v;
    }
    if (auto x = std::dynamic_pointer_cast<VarDecl>(s))
    {
        auto target = x->global ? globals_ : env_;
        Value value = x->value ? evaluate(x->value) : Value{};
        if (!x->type_name.empty()) require_type(x->type_name, value, "variable '" + x->name + "'");
        target->define(x->name, std::move(value), x->constant, x->type_name);
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<Assign>(s))
        return assign_target(x->target, x->op, evaluate(x->value));
    if (auto x = std::dynamic_pointer_cast<Block>(s))
    {
        auto old = env_;
        env_ = make_environment(old);
        ScopeRelease release{env_};
        try
        {
            Value last;
            for (auto &i : x->statements)
                last = execute(i);
            env_ = old;
            return last;
        }
        catch (...)
        {
            env_ = old;
            throw;
        }
    }
    if (auto x = std::dynamic_pointer_cast<IfStmt>(s))
    {
        if (evaluate(x->condition).is_truthy())
            return execute(x->then_branch);
        for (auto &e : x->else_ifs)
            if (evaluate(e.first).is_truthy())
                return execute(e.second);
        return x->else_branch ? execute(x->else_branch) : Value{};
    }
    if (auto x = std::dynamic_pointer_cast<WhileStmt>(s))
    {
        size_t g = 0;
        while (evaluate(x->condition).is_truthy())
        {
            try
            {
                execute(x->body);
            }
            catch (BreakSignal &)
            {
                break;
            }
            catch (ContinueSignal &)
            {
            }
            if (++g > 10000000)
                throw std::runtime_error("LoopError: iteration limit exceeded");
        }
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<DoWhileStmt>(s))
    {
        size_t g = 0;
        do
        {
            try
            {
                execute(x->body);
            }
            catch (BreakSignal &)
            {
                break;
            }
            catch (ContinueSignal &)
            {
            }
            if (++g > 10000000)
                throw std::runtime_error("LoopError: iteration limit exceeded");
        } while (evaluate(x->condition).is_truthy());
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<SwitchStmt>(s))
    {
        Value target = evaluate(x->value);
        for (auto &c : x->cases)
        {
            if (equal(target, evaluate(c.first)))
            {
                try
                {
                    execute(c.second);
                }
                catch (BreakSignal &)
                {
                }
                return Value{};
            }
        }
        if (x->default_branch)
        {
            try
            {
                execute(x->default_branch);
            }
            catch (BreakSignal &)
            {
            }
        }
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<ForStmt>(s))
    {
        // The loop reads items through item_at(), so a range never has to be built
        // as an array: "for i in 0..1000000000" uses no extra memory.
        // Arrays are snapshotted (the body may change them), strings are walked by
        // code point, and maps give their keys (plus the value as second variable).
        Array snapshot;
        Array map_values;
        unsigned long long count = 0;
        long long range_start = 0, range_step = 1;
        enum class Source { Snapshot, Range } source = Source::Snapshot;
        if (auto range = std::dynamic_pointer_cast<RangeExpr>(x->iterable))
        {
            const long long first = integer(evaluate(range->a), "range"), last = integer(evaluate(range->b), "range");
            range_start = first;
            range_step = first <= last ? 1 : -1;
            const unsigned long long distance = first <= last ? static_cast<unsigned long long>(last) - static_cast<unsigned long long>(first)
                                                              : static_cast<unsigned long long>(first) - static_cast<unsigned long long>(last);
            if (range->inclusive) count = distance + 1;
            else count = distance;
            source = Source::Range;
        }
        else
        {
            auto v = evaluate(x->iterable);
            if (auto a = std::get_if<Value::ArrayPtr>(&v.data)) {
                if (*a) snapshot = **a;
            } else if (auto str = std::get_if<std::string>(&v.data)) {
                const auto offsets = utf8_offsets(*str);
                snapshot.reserve(offsets.size() > 0 ? offsets.size() - 1 : 0);
                for (std::size_t i = 1; i < offsets.size(); ++i)
                    snapshot.emplace_back(str->substr(offsets[i - 1], offsets[i] - offsets[i - 1]));
            } else if (auto map = std::get_if<Value::MapPtr>(&v.data)) {
                if (*map)
                    for (const auto &entry : **map) {
                        snapshot.emplace_back(entry.first);
                        map_values.push_back(entry.second);
                    }
            } else {
                throw std::runtime_error("TypeError: for/foreach expects an array, range, map, or string");
            }
            count = snapshot.size();
        }
        const bool iterating_map = !map_values.empty();
        auto old = env_;
        env_ = make_environment(old);
        ScopeRelease release{env_};
        try
        {
            for (unsigned long long item_index = 0; item_index < count; ++item_index)
            {
                const Value item = source == Source::Range
                    ? Value(static_cast<long long>(static_cast<unsigned long long>(range_start) + (range_step > 0 ? item_index : 0ULL) - (range_step < 0 ? item_index : 0ULL)))
                    : snapshot[static_cast<std::size_t>(item_index)];
                if (env_->local(x->name))
                    env_->assign(x->name, item);
                else
                    env_->define(x->name, item);
                if (!x->index_name.empty())
                {
                    Value second = iterating_map ? map_values[static_cast<std::size_t>(item_index)]
                                                 : Value(static_cast<long long>(item_index));
                    if (env_->local(x->index_name))
                        env_->assign(x->index_name, second);
                    else
                        env_->define(x->index_name, second);
                }
                try
                {
                    execute(x->body);
                }
                catch (BreakSignal &)
                {
                    break;
                }
                catch (ContinueSignal &)
                {
                }
            }
            env_ = old;
        }
        catch (...)
        {
            env_ = old;
            throw;
        }
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<LoopStmt>(s))
    {
        size_t g = 0;
        while (true)
        {
            try
            {
                execute(x->body);
            }
            catch (BreakSignal &)
            {
                break;
            }
            catch (ContinueSignal &)
            {
            }
            if (++g > 10000000)
                throw std::runtime_error("LoopError: loop iteration limit exceeded");
        }
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<FunctionStmt>(s))
    {
        auto f = std::make_shared<Function>();
        f->name = x->name;
        f->return_type = x->return_type;
        f->params = x->params;
        f->body = x->body;
        f->closure = env_;
        f->source_file = current_file_;
        f->location = x->location;
        env_->define(x->name, Value(f));
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<StructStmt>(s))
    {
        auto c = std::make_shared<Class>();
        c->name = x->name;
        c->is_struct = true;
        c->source_file = current_file_;
        for (auto &m : x->methods)
        {
            auto f = std::make_shared<Function>();
            f->name = m->name;
            f->return_type = m->return_type;
            f->params = m->params;
            f->body = m->body;
            f->closure = env_;
            f->source_file = current_file_;
            f->location = m->location;
            f->owner_class = c;
            f->is_static = m->is_static || x->name == "File" || x->name == "Dir" || x->name == "Path";
            f->visibility = m->visibility;
            c->methods[f->name] = Value(f);
        }
        auto fields = x->fields;
        auto constructor = std::make_shared<Function>();
        constructor->name = x->name + ".new";
        constructor->closure = env_;
        constructor->native = [this, c, fields](const std::vector<Value> &args) -> Value {
                if (args.size() > fields.size())
                    throw std::runtime_error("ArgumentError: struct '" + c->name + "' received too many constructor arguments");
                auto ins = std::make_shared<Instance>();
                ins->klass = c;
                auto old = env_;
                env_ = make_environment(old);
                env_->define("self", Value(ins));
                try {
                    for (size_t i = 0; i < fields.size(); ++i) {
                        Value value = fields[i].default_value ? evaluate(fields[i].default_value) : Value{};
                        if (i < args.size()) value = args[i];
                        if (!fields[i].type_name.empty()) require_type(fields[i].type_name, value, "field '" + fields[i].name + "'");
                        ins->fields[fields[i].name] = value;
                        if (!fields[i].type_name.empty()) ins->field_types[fields[i].name] = fields[i].type_name;
                    }
                    env_ = old;
                } catch (...) { env_ = old; throw; }
                return Value(ins);
        };
        c->methods["new"] = Value(constructor);
        env_->define(x->name, Value(c));
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<ClassStmt>(s))
    {
        std::shared_ptr<Class> c;
        auto builtin = builtin_type_classes_.find(x->name);
        if (builtin != builtin_type_classes_.end())
        {
            c = builtin->second;
            if (!x->base.empty())
                throw std::runtime_error("SyntaxError: built-in type extensions cannot declare a base class");
        }
        else
        {
            c = std::make_shared<Class>();
            c->name = x->name;
            c->base = x->base;
            c->source_file = current_file_;
            if (!x->base.empty())
            {
                Value b = env_->get(x->base);
                c->parent = std::get<Value::ClassPtr>(b.data);
            }
        }

        for (auto &m : x->methods)
        {
            auto f = std::make_shared<Function>();
            f->name = m->name;
            f->return_type = m->return_type;
            f->params = m->params;
            f->body = m->body;
            f->closure = env_;
            f->source_file = current_file_;
            f->location = m->location;
            f->owner_class = c;
            f->is_static = m->is_static;
            f->visibility = m->visibility;
            c->methods[f->name] = Value(f);
        }

        if (builtin == builtin_type_classes_.end())
            env_->define(x->name, Value(c));
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<ReturnStmt>(s))
        throw ReturnSignal(x->value ? evaluate(x->value) : Value{});
    if (std::dynamic_pointer_cast<BreakStmt>(s))
        throw BreakSignal{};
    if (std::dynamic_pointer_cast<ContinueStmt>(s))
        throw ContinueSignal{};
    if (auto x = std::dynamic_pointer_cast<ImportStmt>(s))
    {
        import_module(*x);
        return Value{};
    }
    if (auto x = std::dynamic_pointer_cast<ThrowStmt>(s))
    {
        Value thrown = evaluate(x->value);
        if (auto instance = std::get_if<Value::InstancePtr>(&thrown.data); instance && *instance && (*instance)->klass)
        {
            std::string detail;
            const auto field = (*instance)->fields.find("message");
            if (field != (*instance)->fields.end()) detail = field->second.to_string();
            throw ThrownValue((*instance)->klass->name + ": " + detail, thrown);
        }
        throw std::runtime_error("Exception: " + thrown.to_string());
    }
    if (auto x = std::dynamic_pointer_cast<TryStmt>(s))
    {
        // finally runs on every way out: normal end, return/break/continue, and an
        // exception raised in the body or in the catch block itself.
        const auto matches = [&](const std::exception &e) {
            if (!x->catch_body) return false;
            if (x->catch_type.empty() || x->catch_type == "Exception") return true;
            if (auto thrown = dynamic_cast<const ThrownValue *>(&e))
            {
                if (auto instance = std::get_if<Value::InstancePtr>(&thrown->value.data); instance && *instance)
                    for (auto klass = (*instance)->klass; klass; klass = klass->parent)
                        if (klass->name == x->catch_type) return true;
                return false;
            }
            std::string message = e.what();
            if (message.rfind("Exception: ", 0) == 0) message.erase(0, 11);
            return message.rfind(x->catch_type + ":", 0) == 0;
        };
        try
        {
            try
            {
                execute(x->body);
            }
            catch (const ReturnSignal &) { throw; }
            catch (const BreakSignal &) { throw; }
            catch (const ContinueSignal &) { throw; }
            catch (const std::exception &e)
            {
                if (!matches(e)) throw;
                if (!x->catch_name.empty())
                {
                    if (auto thrown = dynamic_cast<const ThrownValue *>(&e))
                        env_->define(x->catch_name, thrown->value);
                    else
                    {
                        // Hand the program the message, without the location and
                        // traceback that only belong in the uncaught-error report.
                        std::string message = e.what();
                        const auto tag = message.find(" [Lucy source:");
                        if (tag != std::string::npos) message.erase(tag);
                        const auto trace = message.find("\n  at ");
                        if (trace != std::string::npos) message.erase(trace);
                        if (message.rfind("Exception: ", 0) == 0) message.erase(0, 11);
                        env_->define(x->catch_name, Value(message));
                    }
                }
                execute(x->catch_body);
            }
        }
        catch (...)
        {
            if (x->finally_body) execute(x->finally_body);
            throw;
        }
        if (x->finally_body)
            execute(x->finally_body);
        return Value{};
    }
    throw std::runtime_error("RuntimeError: unknown statement");
}
void Interpreter::import_module(const ImportStmt &x)
{
    if (import_native_module(x))
        return;

    auto path = resolve_module(x.module);
    if (std::find(import_stack_.begin(), import_stack_.end(), path) != import_stack_.end())
        throw std::runtime_error("ImportError: circular import detected");
    import_stack_.push_back(path);
    auto old = env_;
    auto file = current_file_;
    try
    {
        Lexer l(read_file(path));
        Parser p(l.scan());
        auto prog = p.parse();
        auto mod = make_environment(globals_);
        env_ = mod;
        current_file_ = path;
        run(prog);
        if (x.selective)
        {
            for (const auto &name : x.names)
                old->define(name, mod->get(name));
        }
        else
        {
            const fs::path resolved_path(path);
            const std::string default_alias = resolved_path.filename() == "init.lucy"
                ? x.module : resolved_path.stem().string();
            const std::string alias = x.alias.empty() ? default_alias : x.alias;
            auto object = std::make_shared<Instance>();
            auto klass = std::make_shared<Class>();
            klass->name = alias;
            object->klass = klass;
            for (auto &[name, entry] : mod->values())
            {
                // Export every public module binding. Older builds exposed only
                // functions here, which made public classes/constants invisible
                // through `module.member` and therefore invisible to completion.
                // Underscore-prefixed names remain implementation details.
                if (name.empty() || name[0] == '_')
                    continue;
                object->fields[name] = entry.value;
            }
            old->define(alias, Value(object));
        }
        env_ = old;
        current_file_ = file;
        import_stack_.pop_back();
    }
    catch (const std::exception &error)
    {
        import_stack_.pop_back();
        env_ = old;
        current_file_ = file;
        throw std::runtime_error("ImportError: module '" + x.module + "': " + error.what());
    }
}

static fs::path lucy_project_root(fs::path start)
{
    if (start.empty())
        start = fs::current_path();
    std::error_code ec;
    start = fs::absolute(start, ec);
    if (ec)
        return {};
    if (!fs::is_directory(start, ec))
        start = start.parent_path();
    while (!start.empty())
    {
        if (fs::is_regular_file(start / "lucy.toml", ec))
            return start;
        const fs::path parent = start.parent_path();
        if (parent == start)
            break;
        start = parent;
    }
    return {};
}

std::vector<std::string> Interpreter::extension_search_paths() const
{
    std::vector<std::string> paths;
    auto add_root = [&](const fs::path &root) {
        if (root.empty()) return;
        paths.push_back((root / "extensions").string());
        paths.push_back((root / "share" / "lucy" / "extensions").string());
        paths.push_back((root / "lib" / "lucy" / "extensions").string());
    };


    const auto exe = executable_path();
    const fs::path context = current_file_.empty() ? fs::current_path() : fs::path(current_file_);
    const auto cfg = config::load(context, exe);
    const fs::path configured_root = cfg.path("paths.root");
    if (!configured_root.empty()) add_root(configured_root);
    const fs::path configured_extensions = cfg.path("paths.extensions");
    if (!configured_extensions.empty()) paths.push_back(configured_extensions.string());

    const fs::path project_root = lucy_project_root(context);
    if (!project_root.empty()) paths.push_back((project_root / "extensions").string());

    if (!exe.empty()) {
        const fs::path exe_dir = exe.parent_path();
        add_root(exe_dir);
        add_root(exe_dir.parent_path());
    }
    return paths;
}

bool Interpreter::load_extension(const std::string &module)
{
    // The module name becomes part of a file name: letters, digits and underscores
    // only, so "import ../../x" cannot reach outside the extension folders.
    if (module.empty() || !std::all_of(module.begin(), module.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }))
        return false;
    if (native_modules_.count(module))
        return true;
    if (loaded_extensions_.count(module))
        return native_modules_.count(module) != 0;

    std::vector<fs::path> candidates;
    for (const auto &base : extension_search_paths())
    {
        fs::path root(base);
#ifdef _WIN32
        candidates.push_back(root / ("lucy_" + module + ".dll"));
#elif __APPLE__
        candidates.push_back(root / ("liblucy_" + module + ".dylib"));
        candidates.push_back(root / ("lucy_" + module + ".dylib"));
#else
        candidates.push_back(root / ("liblucy_" + module + ".so"));
        candidates.push_back(root / ("lucy_" + module + ".so"));
#endif
    }

    fs::path selected;
    for (const auto &candidate : candidates)
        if (fs::exists(candidate)) { selected = fs::weakly_canonical(candidate); break; }
    if (selected.empty())
        return false;

#ifdef _WIN32
    HMODULE handle = LoadLibraryW(selected.c_str());
    if (!handle)
        throw std::runtime_error("ExtensionError: failed to load '" + selected.string() + "'");
    const FARPROC symbol = GetProcAddress(handle, "lucy_extension_init");
    ExtensionInit init = nullptr;
    static_assert(sizeof(init) == sizeof(symbol),
                  "Windows function and data pointer representations must match");
    std::memcpy(&init, &symbol, sizeof(init));
    if (!init)
    {
        FreeLibrary(handle);
        throw std::runtime_error("ExtensionError: '" + selected.string() + "' does not export lucy_extension_init");
    }
    extension_handles_.push_back(std::shared_ptr<void>(handle, [](void *p) { FreeLibrary(static_cast<HMODULE>(p)); }));
#else
    void *handle = dlopen(selected.string().c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle)
        throw std::runtime_error(std::string("ExtensionError: failed to load '") + selected.string() + "': " + dlerror());
    dlerror();
    auto init = reinterpret_cast<ExtensionInit>(dlsym(handle, "lucy_extension_init"));
    const char *error = dlerror();
    if (error || !init)
    {
        dlclose(handle);
        throw std::runtime_error("ExtensionError: '" + selected.string() + "' does not export lucy_extension_init");
    }
    extension_handles_.push_back(std::shared_ptr<void>(handle, [](void *p) { dlclose(p); }));
#endif

    loaded_extensions_[module] = selected.string();
    ExtensionAPI api(*this, module);
    if (!init(api))
        throw std::runtime_error("ExtensionError: extension '" + module + "' initialization failed");
    if (!native_modules_.count(module))
        throw std::runtime_error("ExtensionError: extension '" + module + "' registered no module");
    return true;
}

bool Interpreter::import_native_module(const ImportStmt &x)
{
    if (!native_modules_.count(x.module))
        load_extension(x.module);
    auto it = native_modules_.find(x.module);
    if (it == native_modules_.end())
        return false;

    auto old = env_;
    if (x.selective)
    {
        for (const auto &name : x.names)
        {
            auto member = it->second.find(name);
            if (member == it->second.end())
                throw std::runtime_error("ImportError: native module '" + x.module + "' has no member '" + name + "'");
            old->define(name, member->second);
        }
    }
    else
    {
        const std::string alias = x.alias.empty() ? x.module : x.alias;
        auto object = std::make_shared<Instance>();
        auto klass = std::make_shared<Class>();
        klass->name = alias;
        object->klass = klass;
        for (const auto &[name, value] : it->second)
            object->fields[name] = value;
        old->define(alias, Value(object));
    }
    return true;
}

static fs::path executable_path()
{
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n == 0 || n >= buffer.size())
        return {};
    buffer.resize(n);
    return fs::path(buffer);
#elif __APPLE__
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
        return {};
    return fs::path(buffer.c_str());
#elif __linux__
    std::error_code ec;
    auto path = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path{} : path;
#else
    return {};
#endif
}

std::string Interpreter::resolve_module(const std::string &m) const
{
    // Dotted module names represent directory-qualified Lucy modules.
    // For example, `from lists.linked_list import LinkedList` resolves to
    // `lists/linked_list.lucy` on every supported host platform.
    std::string relative_module = m;
    std::replace(relative_module.begin(), relative_module.end(), '.', '/');
    fs::path p = relative_module;
    if (p.extension() != ".lucy")
        p += ".lucy";
    std::vector<fs::path> c;

    if (!current_file_.empty())
        c.push_back(fs::path(current_file_).parent_path() / p);

    const fs::path project_root = lucy_project_root(
        current_file_.empty() ? fs::current_path() : fs::path(current_file_));
    if (!project_root.empty()) {
        const fs::path local_packages = project_root / ".lucy" / "packages";
        c.push_back(local_packages / p);
        const fs::path local_package = local_packages / fs::path(m);
        if (fs::exists(local_package / "src" / "init.lucy"))
            c.push_back(local_package / "src" / "init.lucy");
        // Legacy project packages remain readable for a transition period.
        c.push_back(project_root / "packages" / p);
        const fs::path legacy_package = project_root / "packages" / fs::path(m);
        if (fs::exists(legacy_package / "src" / "init.lucy"))
            c.push_back(legacy_package / "src" / "init.lucy");
    }

    auto add_root = [&](const fs::path &root) {
        if (root.empty()) return;
        c.push_back(root / p);
        c.push_back(root / "stdlib" / p);
        c.push_back(root / "share" / "lucy" / "stdlib" / p);
        c.push_back(root / "packages" / p);
        c.push_back(root / "share" / "lucy" / "packages" / p);

        const fs::path package_root = root / "packages" / fs::path(m);
        if (fs::exists(package_root / "src" / "init.lucy"))
            c.push_back(package_root / "src" / "init.lucy");
    };

    const auto exe = executable_path();
    const fs::path context = current_file_.empty() ? fs::current_path() : fs::path(current_file_);
    const auto cfg = config::load(context, exe);
    const fs::path configured_root = cfg.path("paths.root");
    if (!configured_root.empty()) add_root(configured_root);
    const fs::path configured_stdlib = cfg.path("paths.stdlib");
    if (!configured_stdlib.empty()) c.push_back(configured_stdlib / p);
    const fs::path configured_packages = cfg.path("paths.packages");
    if (!configured_packages.empty()) {
        c.push_back(configured_packages / p);
        const fs::path package_root = configured_packages / fs::path(m);
        if (fs::exists(package_root / "src" / "init.lucy"))
            c.push_back(package_root / "src" / "init.lucy");
    }

    // User-global packages are shared by Lucy and the external Paw package manager.
    // They live under ~/.lucy/packages and do not require project configuration.
#ifdef _WIN32
    const char *lucy_home_env = std::getenv("USERPROFILE");
    if (lucy_home_env && *lucy_home_env) {
        const fs::path global_packages = fs::path(lucy_home_env) / ".lucy" / "packages";
        c.push_back(global_packages / p);
        c.push_back(global_packages / fs::path(m) / "src" / "init.lucy");
    }
#else
    const char *lucy_home_env = std::getenv("HOME");
    if (lucy_home_env && *lucy_home_env) {
        const fs::path global_packages = fs::path(lucy_home_env) / ".lucy" / "packages";
        c.push_back(global_packages / p);
        c.push_back(global_packages / fs::path(m) / "src" / "init.lucy");
    }
#endif

    // Project-local modules are resolved relative to the importing source file above.
    // The process working directory is deliberately not a module or native-extension root.

    // Infer the installation root from the executable for zero-configuration use.
    if (!exe.empty()) {
        const fs::path exe_dir = exe.parent_path();
        c.push_back(exe_dir / "stdlib" / p);
        c.push_back(exe_dir.parent_path() / "stdlib" / p);
        c.push_back(exe_dir.parent_path() / "share" / "lucy" / "stdlib" / p);
    }

#ifndef _WIN32
    c.push_back(fs::path("/usr/local/share/lucy/stdlib") / p);
#endif

    for (auto &x : c)
        if (fs::exists(x))
            return fs::weakly_canonical(x).string();
    throw std::runtime_error("ImportError: module '" + m + "' not found");
}

std::vector<std::pair<std::string, std::string>> Interpreter::list_modules() const
{
    std::vector<fs::path> search_paths;
    std::set<std::string> seen;

    auto add_root = [&](const fs::path &root) {
        if (root.empty()) return;
        search_paths.push_back(root);
        search_paths.push_back(root / "stdlib");
        search_paths.push_back(root / "share" / "lucy" / "stdlib");
        search_paths.push_back(root / "packages");
        search_paths.push_back(root / "share" / "lucy" / "packages");
    };

    if (!interactive_mode_ && !current_file_.empty())
        search_paths.push_back(fs::path(current_file_).parent_path());
    const fs::path project_root = lucy_project_root(
        current_file_.empty() ? fs::current_path() : fs::path(current_file_));
    if (!project_root.empty()) {
        search_paths.push_back(project_root / ".lucy" / "packages");
        search_paths.push_back(project_root / "packages"); // legacy project layout
    }
    const auto exe_for_config = executable_path();
    const fs::path context = current_file_.empty() ? fs::current_path() : fs::path(current_file_);
    const auto cfg = config::load(context, exe_for_config);
    const fs::path configured_root = cfg.path("paths.root");
    if (!configured_root.empty()) add_root(configured_root);
    const fs::path configured_stdlib = cfg.path("paths.stdlib");
    if (!configured_stdlib.empty()) search_paths.push_back(configured_stdlib);
    const fs::path configured_packages = cfg.path("paths.packages");
    if (!configured_packages.empty()) search_paths.push_back(configured_packages);
#ifdef _WIN32
    const char* user_home = std::getenv("USERPROFILE");
#else
    const char* user_home = std::getenv("HOME");
#endif
    if (user_home && *user_home)
        search_paths.push_back(fs::path(user_home) / ".lucy" / "packages");

    search_paths.push_back(fs::current_path() / ".lucy" / "packages");
    search_paths.push_back(fs::current_path() / "packages"); // legacy project layout
    search_paths.push_back(fs::current_path() / "stdlib");

    auto add_executable_install_root = [&](const fs::path &root) {
        if (root.empty()) return;
        // Do not scan an arbitrary executable parent (for example /tmp when
        // running a build-tree binary) as a Lucy module directory.
        const bool looks_like_install = fs::is_directory(root / "stdlib") ||
            fs::is_directory(root / "share" / "lucy" / "stdlib") ||
            fs::is_directory(root / "packages") ||
            fs::is_directory(root / "share" / "lucy" / "packages");
        if (looks_like_install) add_root(root);
    };
    const fs::path exe = executable_path();
    if (!exe.empty()) {
        add_executable_install_root(exe.parent_path());
        add_executable_install_root(exe.parent_path().parent_path());
    }
#ifndef _WIN32
    search_paths.push_back(fs::path("/usr/local/share/lucy/stdlib"));
#endif

    std::vector<std::pair<std::string, std::string>> result;
    for (const auto &base : search_paths) {
        if (!fs::is_directory(base))
            continue;
        for (const auto &entry : fs::directory_iterator(base)) {
            std::string name;
            fs::path module_path;
            if (entry.is_regular_file() && entry.path().extension() == ".lucy") {
                name = entry.path().stem().string();
                module_path = entry.path();
            } else if (entry.is_directory() &&
                       fs::is_regular_file(entry.path() / "src" / "init.lucy")) {
                // Project packages use .lucy/packages/<name>/src/init.lucy.
                name = entry.path().filename().string();
                module_path = entry.path() / "src" / "init.lucy";
            } else {
                continue;
            }
            if (seen.count(name))
                continue;
            seen.insert(name);
            result.emplace_back(name, module_path.lexically_normal().string());
        }
    }

    std::sort(result.begin(), result.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    return result;
}

std::string Interpreter::read_file(const std::string &p) const
{
    std::ifstream f(p);
    if (!f)
        throw std::runtime_error("IOError: cannot read '" + p + "'");
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}
Value Interpreter::run(const std::vector<StmtPtr> &s, bool echo)
{
    Value last;
    for (auto &i : s)
    {
        last = execute(i);
        if (echo && !std::holds_alternative<Nil>(last.data))
            std::cout << last.to_string() << '\n';
    }
    return last;
}
std::vector<std::string> Interpreter::completion_candidates(const std::string &input) const
{
    // Completion is intentionally derived from the live interpreter environment.
    // The REPL must not have a second, stale copy of the standard-library API.
    static const std::vector<std::string> keywords = {
        "if", "unless", "else", "while", "repeat", "do", "for", "foreach", "loop",
        "switch", "case", "default", "func", "lambda", "class", "struct", "return",
        "break", "continue", "import", "from", "as", "const", "let", "var", "global",
        "in", "and", "or", "not", "new", "self", "super", "try", "catch", "finally",
        "throw", "true", "false", "nil"
    };

    static const std::vector<std::string> array_members = method_names("array");
    static const std::vector<std::string> string_members = method_names("string");
    static const std::vector<std::string> map_members = method_names("map");
    static const std::vector<std::string> function_members = {"name", "arity", "required_arity", "parameters", "call"};
    static const std::vector<std::string> class_members = {"name", "superclass", "methods", "is_struct?", "new"};
    static const std::vector<std::string> instance_members = {"class_of", "fields", "to_h", "has_field?", "methods"};
    static const std::vector<std::string> object_members = {
        "to_s", "to_string", "inspect", "type", "type_name", "class_name",
        "nil?", "is_a?", "respond_to?", "equals?"
    };
    static const std::vector<std::string> number_members = method_names("number");

    std::size_t start = input.size();
    while (start > 0) {
        const char ch = input[start - 1];
        if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '.' || ch == '?'))
            break;
        --start;
    }
    const std::string token = input.substr(start);

    std::vector<std::string> result;
    auto add_matching = [&result](const std::vector<std::string>& candidates, const std::string& prefix) {
        for (const auto& candidate : candidates)
            if (candidate.compare(0, prefix.size(), prefix) == 0)
                result.push_back(candidate);
    };
    auto add_member = [&result](const std::string& name, const std::string& prefix) {
        if (name.compare(0, prefix.size(), prefix) == 0)
            result.push_back(name);
    };
    auto add_type_extensions = [this, &add_member](const std::string& type_name, const std::string& prefix) {
        auto type = builtin_type_classes_.find(type_name);
        if (type != builtin_type_classes_.end())
            for (const auto& [name, method] : type->second->methods) add_member(name, prefix);
        auto object = builtin_type_classes_.find("Object");
        if (object != builtin_type_classes_.end())
            for (const auto& [name, method] : object->second->methods) add_member(name, prefix);
    };

    const std::size_t last_dot = token.rfind('.');
    if (last_dot != std::string::npos) {
        const std::string root_name = token.substr(0, last_dot);
        const std::string member_prefix = token.substr(last_dot + 1);

        try {
            std::size_t part_start = 0;
            std::vector<std::string> parts;
            while (part_start <= root_name.size()) {
                const std::size_t dot = root_name.find('.', part_start);
                if (dot == std::string::npos) {
                    parts.push_back(root_name.substr(part_start));
                    break;
                }
                parts.push_back(root_name.substr(part_start, dot - part_start));
                part_start = dot + 1;
            }
            if (parts.empty() || parts.front().empty())
                return result;

            Value object = env_->get(parts.front());
            for (std::size_t i = 1; i < parts.size(); ++i)
                object = const_cast<Interpreter*>(this)->member_get(object, parts[i]);
            add_matching(object_members, member_prefix);

            // Standard modules are ordinary Lucy instances. Native extensions use
            // the same instance representation, so both are completed identically.
            if (auto instance = std::get_if<Value::InstancePtr>(&object.data)) {
                add_matching(instance_members, member_prefix);
                for (const auto& [name, value] : (*instance)->fields)
                    add_member(name, member_prefix);
                for (auto klass = (*instance)->klass; klass; klass = klass->parent)
                    for (const auto& [name, value] : klass->methods)
                        add_member(name, member_prefix);
            } else if (auto klass = std::get_if<Value::ClassPtr>(&object.data)) {
                add_matching(class_members, member_prefix);
                add_member("new", member_prefix);
                for (auto current = *klass; current; current = current->parent)
                    for (const auto& [name, value] : current->methods)
                        add_member(name, member_prefix);
            } else if (std::holds_alternative<Value::FunctionPtr>(object.data)) {
                add_matching(function_members, member_prefix);
                add_type_extensions("Function", member_prefix);
            } else if (std::holds_alternative<Value::ArrayPtr>(object.data)) {
                add_matching(array_members, member_prefix);
                add_type_extensions("Array", member_prefix);
            } else if (std::holds_alternative<std::string>(object.data)) {
                add_matching(string_members, member_prefix);
                add_type_extensions("String", member_prefix);
            } else if (std::holds_alternative<Value::MapPtr>(object.data)) {
                add_matching(map_members, member_prefix);
                add_type_extensions("Map", member_prefix);
            } else if (object.is_number()) {
                add_matching(number_members, member_prefix);
                add_type_extensions(std::holds_alternative<long long>(object.data) ? "Int" : "Double", member_prefix);
                add_type_extensions("Number", member_prefix);
            } else if (std::holds_alternative<bool>(object.data)) {
                add_type_extensions("Bool", member_prefix);
            } else if (std::holds_alternative<Nil>(object.data)) {
                add_type_extensions("Nil", member_prefix);
            }
        } catch (...) {
            // Completion is advisory. Never execute user code or surface a completion error.
        }

        std::sort(result.begin(), result.end());
        result.erase(std::unique(result.begin(), result.end()), result.end());
        return result;
    }

    add_matching(keywords, token);
    for (const auto &[name, function] : builtins_)
        if (name.rfind("__", 0) != 0 && name.compare(0, token.size(), token) == 0)
            result.push_back(name);
    for (const auto &[name, klass] : builtin_type_classes_)
        if (name.compare(0, token.size(), token) == 0)
            result.push_back(name);
    for (auto environment = env_; environment; environment = environment->parent())
        for (const auto &[name, entry] : environment->values())
            if (name.compare(0, token.size(), token) == 0)
                result.push_back(name);

    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

void Interpreter::repl()
{
    current_file_.clear();
    interactive_mode_ = true;
    Lexer lexer("import repl_cli\nrepl_cli.start()\n");
    Parser parser(lexer.scan());
    run(parser.parse(), false);
}
