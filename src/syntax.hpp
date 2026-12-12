#pragma once
#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

inline std::string syntaxCheck(std::string_view code) {
    std::string out;
    auto word = [](unsigned char ch) { return std::isalnum(ch) || ch == '_'; };
    for (size_t i = 0; i < code.size();) {
        auto rest = code.substr(i);
        size_t start = i;
        char c = code[i];
        if (c == '"' || c == '\'') {
            ++i;
            while (i < code.size()) {
                char next = code[i++];
                if (next == '\\' && i < code.size()) ++i;
                else if (next == c || next == '\n') break;
            }
        } else if (rest.starts_with("/*")) {
            auto end = code.find("*/", i + 2);
            if (end == code.npos) return "GLua:" + std::to_string(1 + std::count(out.begin(),out.end(),'\n')) + ": незакрытый комментарий";
            for (; i < end + 2; ++i) out += code[i] == '\n' ? '\n' : ' ';
            continue;
        } else if (c == '[' || rest.starts_with("--") || rest.starts_with("//")) {
            bool comment = c != '[';
            if (comment) i += 2;
            auto eq = i + 1;
            while (eq < code.size() && code[eq] == '=') ++eq;
            if (!rest.starts_with("//") && eq < code.size() && code[i] == '[' && code[eq] == '[') {
                std::string close = "]" + std::string(eq - i - 1,'=') + "]";
                auto pos = code.find(close, eq + 1);
                i = pos == code.npos ? code.size() : pos + close.size();
            } else if (comment) {
                auto pos = code.find_first_of("\r\n",i);
                i = pos == code.npos ? code.size() : pos;
                out += "--";
                start += 2;
            } else ++i;
        } else if (word(c)) {
            while (i < code.size() && word(code[i])) ++i;
            if (code.substr(start,i-start) == "continue") {
                out += " if true then break end ";
                continue;
            }
        } else if (rest.starts_with("!=") || rest.starts_with("&&") || rest.starts_with("||")) {
            out += c == '!' ? "~=" : c == '&' ? " and " : " or ";
            i += 2;
            continue;
        } else if (c == '!') {
            out += " not ";
            ++i;
            continue;
        } else ++i;
        out += code.substr(start,i-start);
    }
    if (!out.empty() && out.front() == '\x1b') return "GLua:1: нужен исходный текст";
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), lua_close);
    if (!state) return "Недостаточно памяти";
    if (luaL_loadbuffer(state.get(),out.data(),out.size(),"@GLua")) {
        const auto* msg = lua_tostring(state.get(),-1);
        return msg ? msg : "Ошибка компиляции";
    }
    return {};
}

