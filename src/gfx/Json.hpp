#pragma once
// A small, strict JSON reader for data files (glTF models). Header-only and engine-free.
// Limits: nesting 64 deep, input up to 64 MiB. Numbers are doubles. \uXXXX escapes become UTF-8.
#include <cmath>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace carnage::json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type                     type = Type::Null;
    bool                     boolean = false;
    double                   number  = 0.0;
    std::string              string;
    std::vector<Value>       items;   // Array: the elements. Object: the member values, parallel to `keys`.
    std::vector<std::string> keys;    // Object: the member names, in file order

    bool isObject() const { return type == Type::Object; }
    bool isArray() const  { return type == Type::Array; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }

    // The member called `key` of an object (the last one if repeated), or null.
    const Value* get(std::string_view key) const {
        if (type != Type::Object) return nullptr;
        for (std::size_t i = keys.size(); i-- > 0;)
            if (keys[i] == key) return &items[i];
        return nullptr;
    }
    // Element `i` of an array, or null.
    const Value* at(std::size_t i) const { return type == Type::Array && i < items.size() ? &items[i] : nullptr; }
    std::size_t  size() const { return type == Type::Array || type == Type::Object ? items.size() : 0; }

    double      numberOr(std::string_view key, double def) const {
        const Value* v = get(key);
        return v && v->isNumber() ? v->number : def;
    }
    std::string stringOr(std::string_view key, std::string def = {}) const {
        const Value* v = get(key);
        return v && v->isString() ? v->string : def;
    }
};

namespace detail {

class Parser {
public:
    explicit Parser(std::string_view s) : s_(s) {}

    std::expected<Value, std::string> run() {
        if (s_.size() > (64u << 20)) return fail("input too large");
        Value v;
        if (!value(v, 0)) return std::unexpected(err_);
        ws();
        if (p_ != s_.size()) return fail("unexpected text after the value");
        return v;
    }

private:
    std::expected<Value, std::string> fail(std::string m) {
        err_ = std::move(m);
        return std::unexpected(err_ + " (at byte " + std::to_string(p_) + ")");
    }
    bool bad(const char* m) { err_ = std::string(m) + " (at byte " + std::to_string(p_) + ")"; return false; }

    void ws() { while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\n' || s_[p_] == '\r')) ++p_; }
    bool eat(char c) { ws(); if (p_ < s_.size() && s_[p_] == c) { ++p_; return true; } return false; }

    bool value(Value& out, int depth) {
        if (depth > 64) return bad("nested too deeply");
        ws();
        if (p_ >= s_.size()) return bad("unexpected end");
        const char c = s_[p_];
        if (c == '{') return object(out, depth);
        if (c == '[') return array(out, depth);
        if (c == '"') { out.type = Value::Type::String; return str(out.string); }
        if (c == 't') return word("true", out, Value::Type::Bool, true);
        if (c == 'f') return word("false", out, Value::Type::Bool, false);
        if (c == 'n') return word("null", out, Value::Type::Null, false);
        return num(out);
    }

    bool word(std::string_view w, Value& out, Value::Type t, bool b) {
        if (s_.substr(p_, w.size()) != w) return bad("bad literal");
        p_ += w.size();
        out.type = t;
        out.boolean = b;
        return true;
    }

    bool num(Value& out) {
        const std::size_t a = p_;
        if (p_ < s_.size() && s_[p_] == '-') ++p_;
        const std::size_t digits = p_;
        while (p_ < s_.size() && ((s_[p_] >= '0' && s_[p_] <= '9') || s_[p_] == '.' || s_[p_] == 'e' || s_[p_] == 'E' ||
                                   s_[p_] == '+' || s_[p_] == '-')) ++p_;
        if (p_ == digits) { p_ = a; return bad("expected a value"); }
        const std::string text(s_.substr(a, p_ - a));
        char* end = nullptr;
        const double v = std::strtod(text.c_str(), &end);
        if (end != text.c_str() + text.size() || !std::isfinite(v)) { p_ = a; return bad("bad number"); }
        out.type = Value::Type::Number;
        out.number = v;
        return true;
    }

    static void utf8(std::string& o, std::uint32_t cp) {
        if (cp < 0x80) o += static_cast<char>(cp);
        else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
        else { o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
    }

    bool hex4(std::uint32_t& v) {
        if (p_ + 4 > s_.size()) return bad("bad \\u escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[p_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
            else return bad("bad \\u escape");
        }
        return true;
    }

    bool str(std::string& out) {
        ++p_;   // the opening quote
        out.clear();
        while (p_ < s_.size()) {
            const char c = s_[p_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return bad("control character in a string");
            if (c != '\\') { out += c; continue; }
            if (p_ >= s_.size()) break;
            const char e = s_[p_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00 && s_.substr(p_, 2) == "\\u") {   // a surrogate pair
                        p_ += 2;
                        std::uint32_t lo = 0;
                        if (!hex4(lo)) return false;
                        if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else return bad("bad surrogate pair");
                    } else if (cp >= 0xD800 && cp < 0xE000) {
                        return bad("lone surrogate");
                    }
                    utf8(out, cp);
                    break;
                }
                default: return bad("bad escape");
            }
        }
        return bad("unterminated string");
    }

    bool array(Value& out, int depth) {
        ++p_;
        out.type = Value::Type::Array;
        if (eat(']')) return true;
        for (;;) {
            Value v;
            if (!value(v, depth + 1)) return false;
            out.items.push_back(std::move(v));
            if (eat(',')) continue;
            if (eat(']')) return true;
            return bad("expected ',' or ']'");
        }
    }

    bool object(Value& out, int depth) {
        ++p_;
        out.type = Value::Type::Object;
        if (eat('}')) return true;
        for (;;) {
            ws();
            if (p_ >= s_.size() || s_[p_] != '"') return bad("expected a member name");
            std::string key;
            if (!str(key)) return false;
            if (!eat(':')) return bad("expected ':'");
            Value v;
            if (!value(v, depth + 1)) return false;
            out.keys.push_back(std::move(key));
            out.items.push_back(std::move(v));
            if (eat(',')) continue;
            if (eat('}')) return true;
            return bad("expected ',' or '}'");
        }
    }

    std::string_view s_;
    std::size_t      p_ = 0;
    std::string      err_;
};

} // namespace detail

inline std::expected<Value, std::string> parse(std::string_view text) { return detail::Parser(text).run(); }

} // namespace carnage::json
