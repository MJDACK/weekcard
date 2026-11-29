// 极简 JSON：只做这个项目需要的解析和输出，不引第三方库。
// 文本一律按 UTF-8 存，界面用 UTF-16，转一次即可。
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace json {

enum class Type { Null, Bool, Number, String, Array, Object };

struct Value;
using Ptr = std::shared_ptr<Value>;

struct Value {
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string text;                       // UTF-8
    std::vector<Ptr> array;
    std::vector<std::pair<std::string, Ptr>> object;

    const Ptr* find(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        for (auto& kv : object)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    Ptr get(const std::string& key) const {
        const Ptr* p = find(key);
        return p ? *p : nullptr;
    }
    std::string str(const std::string& key, const std::string& def = "") const {
        Ptr v = get(key);
        return (v && v->type == Type::String) ? v->text : def;
    }
    double num(const std::string& key, double def = 0) const {
        Ptr v = get(key);
        return (v && v->type == Type::Number) ? v->number : def;
    }
    bool flag(const std::string& key, bool def = false) const {
        Ptr v = get(key);
        return (v && v->type == Type::Bool) ? v->boolean : def;
    }
    size_t size() const {
        if (type == Type::Array) return array.size();
        if (type == Type::Object) return object.size();
        return 0;
    }
};

class Parser {
public:
    static Ptr parse(const std::string& s) {
        Parser p(s);
        p.skipWs();
        if (!p.pos) {} // noop
        Ptr v = p.value();
        return v;
    }

private:
    explicit Parser(const std::string& s) : src_(s) { skipBom(); }

    const std::string& src_;
    size_t i_ = 0;
    size_t pos = 0;  // 兼容占位

    void skipBom() {
        if (src_.size() >= 3 && (unsigned char)src_[0] == 0xEF &&
            (unsigned char)src_[1] == 0xBB && (unsigned char)src_[2] == 0xBF)
            i_ = 3;
    }
    char peek() const { return i_ < src_.size() ? src_[i_] : '\0'; }
    char get() { return i_ < src_.size() ? src_[i_++] : '\0'; }
    void skipWs() {
        while (i_ < src_.size()) {
            char c = src_[i_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') i_++;
            else break;
        }
    }

    Ptr value() {
        skipWs();
        auto v = std::make_shared<Value>();
        char c = peek();
        switch (c) {
            case '{': object(v); break;
            case '[': array(v); break;
            case '"': v->type = Type::String; v->text = string(); break;
            case 't': literal("true"); v->type = Type::Bool; v->boolean = true; break;
            case 'f': literal("false"); v->type = Type::Bool; v->boolean = false; break;
            case 'n': literal("null"); v->type = Type::Null; break;
            default: number(v); break;
        }
        return v;
    }

    void literal(const char* word) {
        size_t n = 0;
        while (word[n]) n++;
        if (src_.compare(i_, n, word) == 0) i_ += n;
    }

    void number(Ptr& v) {
        size_t start = i_;
        if (peek() == '-') i_++;
        while (i_ < src_.size()) {
            char c = src_[i_];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' ||
                c == '+' || c == '-')
                i_++;
            else
                break;
        }
        v->type = Type::Number;
        try { v->number = std::stod(src_.substr(start, i_ - start)); } catch (...) {}
    }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += (char)cp;
        } else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        } else {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }

    std::string string() {
        std::string out;
        get();  // "
        while (i_ < src_.size()) {
            char c = get();
            if (c == '"') break;
            if (c != '\\') { out += c; continue; }
            char e = get();
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case '/': out += '/'; break;
                case '\\': out += '\\'; break;
                case '"': out += '"'; break;
                case 'u': {
                    uint32_t cp = 0;
                    for (int k = 0; k < 4 && i_ < src_.size(); k++) {
                        char h = get();
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= h - '0';
                        else if (h >= 'a' && h <= 'f') cp |= h - 'a' + 10;
                        else if (h >= 'A' && h <= 'F') cp |= h - 'A' + 10;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: out += e; break;
            }
        }
        return out;
    }

    void array(Ptr& v) {
        v->type = Type::Array;
        get();  // [
        skipWs();
        if (peek() == ']') { get(); return; }
        while (i_ < src_.size()) {
            v->array.push_back(value());
            skipWs();
            char c = get();
            if (c == ']') break;
            if (c != ',') break;
        }
    }

    void object(Ptr& v) {
        v->type = Type::Object;
        get();  // {
        skipWs();
        if (peek() == '}') { get(); return; }
        while (i_ < src_.size()) {
            skipWs();
            if (peek() != '"') break;
            std::string k = string();
            skipWs();
            if (get() != ':') break;
            v->object.emplace_back(k, value());
            skipWs();
            char c = get();
            if (c == '}') break;
            if (c != ',') break;
        }
    }
};

inline std::string encode(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += (char)c;
                }
        }
    }
    out += "\"";
    return out;
}

}  // namespace json
