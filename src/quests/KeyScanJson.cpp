#include "KeyScanJson.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace QSO::KeyScanJson
{
    const Value* Value::Find(std::string_view a_key) const
    {
        if (type != Type::kObject) {
            return nullptr;
        }
        for (const auto& [k, v] : obj) {
            if (k == a_key) {
                return &v;
            }
        }
        return nullptr;
    }

    Value* Value::Find(std::string_view a_key)
    {
        return const_cast<Value*>(static_cast<const Value*>(this)->Find(a_key));
    }

    Value& Value::Set(std::string_view a_key, Value a_value)
    {
        if (type == Type::kNull) {
            type = Type::kObject;
        }
        if (auto* v = Find(a_key)) {
            *v = std::move(a_value);
            return *v;
        }
        obj.emplace_back(std::string(a_key), std::move(a_value));
        return obj.back().second;
    }

    void Value::Erase(std::string_view a_key)
    {
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            if (it->first == a_key) {
                obj.erase(it);
                return;
            }
        }
    }

    std::string Value::Str(std::string_view a_key, std::string_view a_default) const
    {
        const auto* v = Find(a_key);
        if (!v) {
            return std::string(a_default);
        }
        if (v->type == Type::kString) {
            return v->s;
        }
        if (v->type == Type::kNumber) {
            char buf[32];
            if (v->n == std::floor(v->n) && std::fabs(v->n) < 1e15) {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v->n));
            } else {
                std::snprintf(buf, sizeof(buf), "%g", v->n);
            }
            return buf;
        }
        if (v->type == Type::kBool) {
            return v->b ? "true" : "false";
        }
        return std::string(a_default);
    }

    double Value::Num(std::string_view a_key, double a_default) const
    {
        const auto* v = Find(a_key);
        return v && v->type == Type::kNumber ? v->n : a_default;
    }

    bool Value::Bool(std::string_view a_key, bool a_default) const
    {
        const auto* v = Find(a_key);
        if (!v) {
            return a_default;
        }
        if (v->type == Type::kBool) {
            return v->b;
        }
        if (v->type == Type::kString) {
            return !v->s.empty();
        }
        if (v->type == Type::kNumber) {
            return v->n != 0.0;
        }
        return a_default;
    }

    Value Value::String(std::string a_s)
    {
        Value v;
        v.type = Type::kString;
        v.s = std::move(a_s);
        return v;
    }
    Value Value::Number(double a_n)
    {
        Value v;
        v.type = Type::kNumber;
        v.n = a_n;
        return v;
    }
    Value Value::Boolean(bool a_b)
    {
        Value v;
        v.type = Type::kBool;
        v.b = a_b;
        return v;
    }
    Value Value::Array()
    {
        Value v;
        v.type = Type::kArray;
        return v;
    }
    Value Value::Object()
    {
        Value v;
        v.type = Type::kObject;
        return v;
    }

    namespace
    {
        struct Parser
        {
            std::string_view t;
            std::size_t      i{ 0 };
            std::string      err;
            int              depth{ 0 };

            bool Fail(const char* a_what)
            {
                if (err.empty()) {
                    err = std::string(a_what) + " at byte " + std::to_string(i);
                }
                return false;
            }

            void Skip()
            {
                while (i < t.size()) {
                    const char c = t[i];
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                        ++i;
                    } else if (c == '/' && i + 1 < t.size() && t[i + 1] == '/') {
                        while (i < t.size() && t[i] != '\n') {
                            ++i;
                        }
                    } else if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
                        i += 2;
                        while (i + 1 < t.size() && !(t[i] == '*' && t[i + 1] == '/')) {
                            ++i;
                        }
                        i = i + 2 <= t.size() ? i + 2 : t.size();
                    } else {
                        break;
                    }
                }
            }

            static void Utf8(std::string& a_out, std::uint32_t a_cp)
            {
                if (a_cp < 0x80) {
                    a_out += static_cast<char>(a_cp);
                } else if (a_cp < 0x800) {
                    a_out += static_cast<char>(0xC0 | (a_cp >> 6));
                    a_out += static_cast<char>(0x80 | (a_cp & 0x3F));
                } else if (a_cp < 0x10000) {
                    a_out += static_cast<char>(0xE0 | (a_cp >> 12));
                    a_out += static_cast<char>(0x80 | ((a_cp >> 6) & 0x3F));
                    a_out += static_cast<char>(0x80 | (a_cp & 0x3F));
                } else {
                    a_out += static_cast<char>(0xF0 | (a_cp >> 18));
                    a_out += static_cast<char>(0x80 | ((a_cp >> 12) & 0x3F));
                    a_out += static_cast<char>(0x80 | ((a_cp >> 6) & 0x3F));
                    a_out += static_cast<char>(0x80 | (a_cp & 0x3F));
                }
            }

            bool Hex4(std::uint32_t& a_out)
            {
                if (i + 4 > t.size()) {
                    return Fail("short \\u escape");
                }
                a_out = 0;
                for (int k = 0; k < 4; ++k) {
                    const char c = t[i++];
                    a_out <<= 4;
                    if (c >= '0' && c <= '9') {
                        a_out |= static_cast<std::uint32_t>(c - '0');
                    } else if (c >= 'a' && c <= 'f') {
                        a_out |= static_cast<std::uint32_t>(c - 'a' + 10);
                    } else if (c >= 'A' && c <= 'F') {
                        a_out |= static_cast<std::uint32_t>(c - 'A' + 10);
                    } else {
                        return Fail("bad \\u escape");
                    }
                }
                return true;
            }

            bool Str(std::string& a_out)
            {
                ++i;  // opening quote
                while (i < t.size()) {
                    const char c = t[i++];
                    if (c == '"') {
                        return true;
                    }
                    if (c != '\\') {
                        a_out += c;
                        continue;
                    }
                    if (i >= t.size()) {
                        break;
                    }
                    const char e = t[i++];
                    switch (e) {
                    case 'n':
                        a_out += '\n';
                        break;
                    case 't':
                        a_out += '\t';
                        break;
                    case 'r':
                        a_out += '\r';
                        break;
                    case 'b':
                        a_out += '\b';
                        break;
                    case 'f':
                        a_out += '\f';
                        break;
                    case 'u':
                        {
                            std::uint32_t cp = 0;
                            if (!Hex4(cp)) {
                                return false;
                            }
                            if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < t.size() && t[i] == '\\' && t[i + 1] == 'u') {
                                i += 2;
                                std::uint32_t lo = 0;
                                if (!Hex4(lo)) {
                                    return false;
                                }
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            }
                            Utf8(a_out, cp);
                            break;
                        }
                    default:
                        a_out += e;  // \" \\ \/ and anything else as itself
                        break;
                    }
                }
                return Fail("unterminated string");
            }

            bool Val(Value& a_out)
            {
                if (++depth > 64) {
                    return Fail("nested too deep");
                }
                Skip();
                if (i >= t.size()) {
                    return Fail("unexpected end");
                }
                const char c = t[i];
                bool       ok = true;
                if (c == '{') {
                    a_out.type = Value::Type::kObject;
                    ++i;
                    for (;;) {
                        Skip();
                        if (i < t.size() && t[i] == '}') {
                            ++i;
                            break;
                        }
                        if (i >= t.size() || t[i] != '"') {
                            ok = Fail("expected a key");
                            break;
                        }
                        std::string key;
                        if (!Str(key)) {
                            ok = false;
                            break;
                        }
                        Skip();
                        if (i >= t.size() || t[i] != ':') {
                            ok = Fail("expected ':'");
                            break;
                        }
                        ++i;
                        Value v;
                        if (!Val(v)) {
                            ok = false;
                            break;
                        }
                        a_out.obj.emplace_back(std::move(key), std::move(v));
                        Skip();
                        if (i < t.size() && t[i] == ',') {
                            ++i;
                            continue;
                        }
                        if (i < t.size() && t[i] == '}') {
                            ++i;
                            break;
                        }
                        ok = Fail("expected ',' or '}'");
                        break;
                    }
                } else if (c == '[') {
                    a_out.type = Value::Type::kArray;
                    ++i;
                    for (;;) {
                        Skip();
                        if (i < t.size() && t[i] == ']') {
                            ++i;
                            break;
                        }
                        Value v;
                        if (!Val(v)) {
                            ok = false;
                            break;
                        }
                        a_out.arr.push_back(std::move(v));
                        Skip();
                        if (i < t.size() && t[i] == ',') {
                            ++i;
                            continue;
                        }
                        if (i < t.size() && t[i] == ']') {
                            ++i;
                            break;
                        }
                        ok = Fail("expected ',' or ']'");
                        break;
                    }
                } else if (c == '"') {
                    a_out.type = Value::Type::kString;
                    ok = Str(a_out.s);
                } else if (t.substr(i, 4) == "true") {
                    a_out = Value::Boolean(true);
                    i += 4;
                } else if (t.substr(i, 5) == "false") {
                    a_out = Value::Boolean(false);
                    i += 5;
                } else if (t.substr(i, 4) == "null") {
                    a_out = Value{};
                    i += 4;
                } else if (c == '-' || (c >= '0' && c <= '9')) {
                    const std::size_t start = i;
                    while (i < t.size() && (std::strchr("+-.eE", t[i]) || (t[i] >= '0' && t[i] <= '9'))) {
                        ++i;
                    }
                    const std::string num(t.substr(start, i - start));
                    char*             end = nullptr;
                    a_out = Value::Number(std::strtod(num.c_str(), &end));
                    if (!end || *end) {
                        ok = Fail("bad number");
                    }
                } else {
                    ok = Fail("unexpected character");
                }
                --depth;
                return ok;
            }
        };

        void WriteTo(std::string& a_out, const Value& a_v)
        {
            switch (a_v.type) {
            case Value::Type::kNull:
                a_out += "null";
                break;
            case Value::Type::kBool:
                a_out += a_v.b ? "true" : "false";
                break;
            case Value::Type::kNumber:
                {
                    char buf[32];
                    if (a_v.n == std::floor(a_v.n) && std::fabs(a_v.n) < 1e15) {
                        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(a_v.n));
                    } else {
                        std::snprintf(buf, sizeof(buf), "%.17g", a_v.n);
                    }
                    a_out += buf;
                    break;
                }
            case Value::Type::kString:
                a_out += Quote(a_v.s);
                break;
            case Value::Type::kArray:
                a_out += '[';
                for (std::size_t k = 0; k < a_v.arr.size(); ++k) {
                    if (k) {
                        a_out += ',';
                    }
                    WriteTo(a_out, a_v.arr[k]);
                }
                a_out += ']';
                break;
            case Value::Type::kObject:
                a_out += '{';
                for (std::size_t k = 0; k < a_v.obj.size(); ++k) {
                    if (k) {
                        a_out += ',';
                    }
                    a_out += Quote(a_v.obj[k].first);
                    a_out += ':';
                    WriteTo(a_out, a_v.obj[k].second);
                }
                a_out += '}';
                break;
            }
        }
    }

    bool Parse(std::string_view a_text, Value& a_out, std::string* a_error)
    {
        if (a_text.size() >= 3 && static_cast<unsigned char>(a_text[0]) == 0xEF && static_cast<unsigned char>(a_text[1]) == 0xBB &&
            static_cast<unsigned char>(a_text[2]) == 0xBF) {
            a_text.remove_prefix(3);
        }
        Parser p{ a_text };
        a_out = Value{};
        bool ok = p.Val(a_out);
        if (ok) {
            p.Skip();
            if (p.i != a_text.size()) {
                ok = p.Fail("text after the value");
            }
        }
        if (!ok && a_error) {
            *a_error = p.err;
        }
        return ok;
    }

    std::string Write(const Value& a_value)
    {
        std::string out;
        WriteTo(out, a_value);
        return out;
    }

    std::string Quote(std::string_view a_text)
    {
        std::string out = "\"";
        for (const char c : a_text) {
            const auto u = static_cast<unsigned char>(c);
            if (c == '"' || c == '\\') {
                out += '\\';
                out += c;
            } else if (u < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(u));
                out += buf;
            } else {
                out += c;
            }
        }
        return out + "\"";
    }
}
