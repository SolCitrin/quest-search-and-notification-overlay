#pragma once

// 0.2.2: a small JSON reader / writer (no JSON library is among the pinned dependencies). Enough for the exported
// scan files, MCM Helper config.json / keybinds.json and SKSE plugin JSON configs: objects keep their key order, numbers
// are doubles, strings are UTF-8 with \uXXXX decoded. Plain C++ (no game types), so tools can test it outside the game.
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace QSO::KeyScanJson
{
    struct Value
    {
        enum class Type
        {
            kNull,
            kBool,
            kNumber,
            kString,
            kArray,
            kObject
        };

        Type                                        type{ Type::kNull };
        bool                                        b{ false };
        double                                      n{ 0.0 };
        std::string                                 s;
        std::vector<Value>                          arr;
        std::vector<std::pair<std::string, Value>> obj;

        bool IsNull() const { return type == Type::kNull; }
        bool IsObject() const { return type == Type::kObject; }
        bool IsArray() const { return type == Type::kArray; }
        bool IsString() const { return type == Type::kString; }
        bool IsNumber() const { return type == Type::kNumber; }

        // object member or nullptr
        const Value* Find(std::string_view a_key) const;
        Value*       Find(std::string_view a_key);
        // set (replace or append) an object member; turns a null into an object
        Value& Set(std::string_view a_key, Value a_value);
        void   Erase(std::string_view a_key);

        std::string Str(std::string_view a_key, std::string_view a_default = {}) const;  // member as text
        double      Num(std::string_view a_key, double a_default = 0.0) const;
        bool        Bool(std::string_view a_key, bool a_default = false) const;

        static Value String(std::string a_s);
        static Value Number(double a_n);
        static Value Boolean(bool a_b);
        static Value Array();
        static Value Object();
    };

    // false on a syntax error (a_error says where); trailing commas and // comments are tolerated (some mods' JSON has them)
    bool        Parse(std::string_view a_text, Value& a_out, std::string* a_error = nullptr);
    std::string Write(const Value& a_value);  // compact
    std::string Quote(std::string_view a_text);  // a JSON string literal
}
