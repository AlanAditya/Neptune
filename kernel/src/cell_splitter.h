// Splits a cell into the pieces CellEngine treats differently: declarations (functions, types,
// #include, ...), which only compile at file scope, variables, which outlive the cell, and
// statements, which run once. Works on tokens: it never needs to know what a name means, except
// for the ones already used by variables (`a * b;` multiplies if `a` is one, else declares `b`).
//

#pragma once
#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace neptune {

struct Chunk {
    enum Kind {
        Declaration,   // file scope, compiled again into every later cell
        Variable,      // `type name init`
        Binding,       // a variable that can't be taken apart like that: a reference, an array, ...
        Statement,
        Expression     // the cell's last line without a `;`: its value is shown
    };
    enum Init { None, Equals, Parens, Braces };

    Kind kind = Statement;
    std::string text;                // for a Binding, without a leading `static`
    int line = 1;                    // in the cell, from 1
    std::vector<std::string> names;  // what it declares
    std::set<std::string> uses;      // identifiers its file-scope code mentions
    bool affectsLayout = false;      // a type, macro or constant: changing it can change what variables look like in memory
    bool objcClass = false;
    bool alias = false;              // a Declaration of a name for part of a variable: `a` of `auto [a, b]`

    // Variable
    std::string type, value;
    int column = 0;                  // of `value` (or an Expression), from 0; `line` is its line too
    Init init = None;
    bool deduced() const { return type.find("auto") != std::string::npos; }
};

class CellSplitter {
public:
    // `variables`: the names that already are variables.
    static std::vector<Chunk> split(const std::string& source, std::set<std::string> variables) {
        CellSplitter s(source, std::move(variables));
        for (size_t i = 0; i < s.tokens.size();) i = s.chunk(i);
        return std::move(s.chunks);
    }

    // Identifiers in `code`, leaving out members and qualified names (`a.x`, `a->x`, `std::x`).
    static std::set<std::string> identifiers(const std::string& code) {
        CellSplitter s(code, {});
        return s.used(0, s.tokens.size());
    }

private:
    struct Token {
        enum Kind { Word, Literal, Punct, Directive } kind;
        std::string_view text;
        int line;
    };
    using Set = std::set<std::string_view>;

    const std::string& source;
    std::set<std::string> variables;
    std::set<std::string> bindings;   // this cell's
    std::vector<Token> tokens;
    std::vector<Chunk> chunks;

    CellSplitter(const std::string& source, std::set<std::string> variables) : source(source), variables(std::move(variables)) { lex(); }

    // --- tokens ---

    static bool wordStart(char c) { return isalpha((unsigned char)c) || c == '_' || c == '$' || (c & 0x80); }
    static bool wordChar(char c) { return wordStart(c) || isdigit((unsigned char)c); }

    void lex() {
        const std::string& s = source;
        size_t i = 0;
        int line = 1;
        bool lineStart = true;
        auto add = [&](Token::Kind kind, size_t end) {
            end = std::min(end, s.size());
            tokens.push_back({kind, std::string_view(s).substr(i, end - i), line});
            for (; i < end; i++) line += s[i] == '\n';
        };
        while (i < s.size()) {
            const char c = s[i], next = i + 1 < s.size() ? s[i + 1] : 0;
            if (c == '\n') { line++; i++; lineStart = true; continue; }
            if (isspace((unsigned char)c)) { i++; continue; }
            if (c == '/' && next == '/') { while (i < s.size() && s[i] != '\n') i++; continue; }
            if (c == '/' && next == '*') {
                const size_t end = std::min(s.find("*/", i + 2), s.size() - 2) + 2;
                for (; i < end; i++) line += s[i] == '\n';
                continue;
            }
            if (c == '#' && lineStart) { add(Token::Directive, directiveEnd(i)); continue; }
            lineStart = false;
            if (wordStart(c)) {
                size_t e = i;
                while (e < s.size() && wordChar(s[e])) e++;
                if (e < s.size() && s[e] == '"' && s[e - 1] == 'R') {   // R"tag( ... )tag"
                    const size_t open = s.find('(', e);
                    const std::string close = open == s.npos ? "\"" : ")" + s.substr(e + 1, open - e - 1) + "\"";
                    const size_t end = s.find(close, open == s.npos ? e + 1 : open);
                    add(Token::Literal, end == s.npos ? s.size() : end + close.size());
                } else {
                    add(Token::Word, e);
                }
            } else if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)next))) {
                size_t e = i + 1;
                while (e < s.size() && (wordChar(s[e]) || s[e] == '.' || (s[e] == '\'' && e + 1 < s.size() && wordChar(s[e + 1])) ||
                                        ((s[e] == '+' || s[e] == '-') && strchr("eEpP", s[e - 1])))) e++;
                add(Token::Literal, e);
            } else if (c == '"' || c == '\'') {
                size_t e = i + 1;
                while (e < s.size() && s[e] != c && s[e] != '\n') e += s[e] == '\\' ? 2 : 1;
                add(Token::Literal, e + 1);
            } else if (c == '@' && wordStart(next)) {
                size_t e = i + 1;
                while (e < s.size() && wordChar(s[e])) e++;
                add(Token::Word, e);
            } else {
                // `>>` stays two tokens, for vector<vector<int>>.
                static const Set pairs = {"::", "->", "&&", "||", "==", "!=", "<=", ">=", "<<", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "++", "--"};
                add(Token::Punct, i + (pairs.count(std::string_view(s).substr(i, 2)) ? 2 : 1));
            }
        }
    }

    // A directive with its continuation lines; #if goes up to its #endif.
    size_t directiveEnd(size_t i) const {
        int depth = 0;
        for (;;) {
            size_t end = i;
            while ((end = source.find('\n', end)) != source.npos && end && source[end - 1] == '\\') end++;
            if (end == source.npos) end = source.size();
            size_t word = source.find_first_not_of(" \t", i);
            if (word < end && source[word] == '#') {
                word = source.find_first_not_of(" \t", word + 1);
                if (word != source.npos && !source.compare(word, 2, "if")) depth++;
                if (word != source.npos && !source.compare(word, 5, "endif")) depth--;
            }
            if (depth <= 0 || end == source.size()) return end;
            i = end + 1;
        }
    }

    std::string_view at(size_t i) const { return i < tokens.size() ? tokens[i].text : std::string_view(); }
    bool isWord(size_t i) const { return i < tokens.size() && tokens[i].kind == Token::Word; }
    static bool opens(std::string_view t) { return t == "(" || t == "[" || t == "{"; }
    static bool closes(std::string_view t) { return t == ")" || t == "]" || t == "}"; }

    // The token after the bracket that closes the one at `i`.
    size_t skipBrackets(size_t i) const {
        int depth = 0;
        for (; i < tokens.size(); i++) {
            if (opens(at(i))) depth++;
            else if (closes(at(i)) && --depth <= 0) return i + 1;
        }
        return i;
    }

    int column(const Token& t) const {
        const size_t offset = t.text.data() - source.data();
        return (int)(offset - (source.rfind('\n', offset) + 1));   // npos + 1 is 0
    }

    std::string textOf(size_t from, size_t to) const {
        if (from >= to) return "";
        const char* begin = tokens[from].text.data();
        return std::string(begin, tokens[to - 1].text.data() + tokens[to - 1].text.size());
    }

    std::set<std::string> used(size_t from, size_t to) const {
        std::set<std::string> names;
        for (size_t i = from; i < to; i++) {
            if (tokens[i].kind == Token::Directive) {   // a macro's body
                const std::string body(tokens[i].text.substr(1));
                names.merge(identifiers(body));
            } else if (isWord(i) && !(i > from && (at(i - 1) == "." || at(i - 1) == "->" || at(i - 1) == "::"))) {
                names.emplace(at(i));
            }
        }
        return names;
    }

    // --- types and declarators ---

    static bool isBuiltin(std::string_view t) {
        static const Set words = {"void", "bool", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "half",
                                  "wchar_t", "char8_t", "char16_t", "char32_t", "__int128", "_Float16", "__bf16"};
        return words.count(t);
    }
    static bool isKeyword(std::string_view t) {   // that can't start or be the name of a variable
        static const Set words = {"return", "delete", "throw", "goto", "new", "co_await", "co_return", "co_yield", "break", "continue", "this", "sizeof",
                                  "case", "default", "operator", "true", "false", "nullptr", "if", "else", "for", "while", "do", "switch", "try", "catch",
                                  "static_cast", "dynamic_cast", "const_cast", "reinterpret_cast", "typeid", "alignof", "noexcept", "requires"};
        return words.count(t);
    }

    size_t skipSpecifiers(size_t i) const {
        static const Set words = {"static", "inline", "extern", "thread_local", "explicit", "virtual", "friend", "constexpr", "consteval", "constinit"};
        for (;;) {
            if (words.count(at(i))) i++;
            else if (at(i) == "[" && at(i + 1) == "[") i = skipBrackets(i);
            else return i;
        }
    }

    // `<...>` at `i`, or 0 if that's a comparison.
    size_t skipAngles(size_t i, size_t end) const {
        int depth = 0;
        while (i < end) {
            const auto t = at(i);
            if (t == "<") depth++;
            else if (t == ">" && !--depth) return i + 1;
            else if (t == ";" || t == "&&" || t == "||" || t == "{") return 0;
            i = t == "(" || t == "[" ? skipBrackets(i) : i + 1;
        }
        return 0;
    }

    // The token after the type that starts at `i` (without its `*` and `&`), or 0 if none does.
    size_t type(size_t i, size_t end) const {
        auto cv = [&] { while (at(i) == "const" || at(i) == "volatile" || at(i) == "typename") i++; };
        cv();
        if (static const Set tags = {"struct", "class", "enum", "union"}; tags.count(at(i))) i++;
        if (isBuiltin(at(i))) {
            while (isBuiltin(at(i)) || at(i) == "const") i++;
            return i;
        }
        if (at(i) == "decltype") {
            i = skipBrackets(i + 1);
        } else {
            if (at(i) == "::") i++;
            for (;;) {
                if (i >= end || !isWord(i) || isKeyword(at(i))) return 0;
                i++;
                if (at(i) == "<") {
                    const size_t after = skipAngles(i, end);
                    if (!after) return 0;
                    i = after;
                }
                if (at(i) != "::") break;
                i++;
            }
        }
        cv();
        return i;
    }

    struct Declarator {
        size_t typeBegin = 0, typeEnd = 0;   // the type, up to the declarator's own `*` and `&`
        size_t begin = 0;                    // where its `*` and `&` start
        size_t name = 0, after = 0;          // `after`: the token behind the (qualified) name
        bool reference = false, pointer = false, structured = false, functionPointer = false;
        std::string named;
        explicit operator bool() const { return after; }
    };

    Declarator declarator(size_t i, size_t end) const {
        Declarator d;
        d.typeBegin = i;
        d.typeEnd = type(i, end);
        if (!d.typeEnd) return {};
        // A constructor or destructor defined outside its class: A::A(...), A::~A(...)
        if (at(d.typeEnd) == "(" && d.typeEnd - i >= 3 && at(d.typeEnd - 2) == "::" && at(d.typeEnd - 1) == at(d.typeEnd - 3)) {
            d.name = i;
            d.after = d.typeEnd;
            d.named = textOf(i, d.typeEnd);
            return d;
        }
        return declarator(d, d.typeEnd, end);
    }

    // The rest of one, from its `*` and `&` on. For `a, b` each has its own.
    Declarator declarator(Declarator d, size_t i, size_t end) const {
        d.begin = i;
        for (;; i++) {
            if (at(i) == "*" || at(i) == "^") d.pointer = true;
            else if (at(i) == "&" || at(i) == "&&") d.reference = true;
            else if (at(i) != "const") break;
        }
        d.name = i;
        if (at(i) == "[" && at(d.typeEnd - 1) == "auto") {
            d.structured = true;
            d.after = skipBrackets(i);
        } else if (at(i) == "(" && (at(i + 1) == "*" || at(i + 1) == "^") && isWord(i + 2) && at(skipBrackets(i)) == "(") {
            d.functionPointer = true;
            d.named = at(i + 2);
            d.after = skipBrackets(i);
        } else {
            while (i < end && at(i) != "operator" && isWord(i) && !isKeyword(at(i)) && at(i + 1) == "::") i += 2;
            if (at(i) == "~") i++;
            if (at(i) == "operator") {
                for (i++; i < end && (at(i) != "(" || at(i + 1) == ")"); i++) if (at(i) == "(") i++;
            } else if (i < end && isWord(i) && !isKeyword(at(i)) && !isBuiltin(at(i)) && at(i)[0] != '@') {
                i++;
            } else {
                return {};
            }
            d.after = i;
            d.named = textOf(d.name, i);
        }
        // `a * b` with a variable `a`
        if ((d.pointer || d.reference) && d.typeEnd - d.typeBegin == 1 && variables.count(std::string(at(d.typeBegin)))) return {};
        return d;
    }

    // Whether the parentheses at `i` hold parameters, not a variable's constructor arguments.
    bool parameters(size_t i) const {
        const size_t end = skipBrackets(i) - 1;
        if (++i >= end) return true;
        if (at(i) == "const" || at(i) == "...") return true;
        const size_t after = type(i, end);
        if (!after || (after - i == 1 && variables.count(std::string(at(i))))) return false;
        i = after;
        while (at(i) == "*" || at(i) == "&" || at(i) == "&&" || at(i) == "const") i++;
        return i >= end || at(i) == "," || (isWord(i) && !isKeyword(at(i)));
    }

    // --- chunks ---

    bool isClassKey(size_t i) const { return at(i) == "struct" || at(i) == "class" || at(i) == "union" || at(i) == "enum"; }

    // Whether the `{` at `brace` starts a block that ends the chunk with its `}`.
    bool endsWithBlock(size_t start, size_t brace, bool assigned) const {
        static const Set blocks = {"if", "for", "while", "do", "switch", "try", "{", "namespace", "@autoreleasepool", "@synchronized", "@try"};
        if (blocks.count(at(start))) return true;
        size_t i = start;
        while (at(i) == "template") {
            i = skipAngles(i + 1, brace);
            if (!i) return true;
        }
        if (at(i) == "extern" && at(i + 1).substr(0, 1) == "\"") {   // extern "C" { or extern "C" void f() {
            i += 2;
            if (i == brace) return true;
        }
        i = skipSpecifiers(i);
        if (at(i) == "namespace") return true;
        if (assigned) return false;
        const Declarator d = declarator(i, brace);
        return d && at(d.after) == "(";
    }

    size_t chunk(size_t start) {
        if (tokens[start].kind == Token::Directive) {
            directive(start);
            return start + 1;
        }
        if (at(start) == ";") return start + 1;
        if (static const Set objc = {"@interface", "@implementation", "@protocol", "@class"}; objc.count(at(start))) {
            size_t end = start + 1;
            while (end < tokens.size() && at(end - 1) != (at(start) == "@class" ? ";" : "@end")) end++;
            add(Chunk::Declaration, start, end).objcClass = true;
            return end;
        }
        bool assigned = false;
        size_t i = start;
        while (i < tokens.size()) {
            const auto t = at(i);
            if (t == ";") {
                if (at(start) == "if" && at(i + 1) == "else") { i++; continue; }
                classify(start, i, true);
                return i + 1;
            }
            if (t == "=" && at(i - 1) != "operator") assigned = true;
            if (t == "{" && endsWithBlock(start, i, assigned)) {
                i = skipBrackets(i);
                if (static const Set more = {"else", "catch", "@catch", "@finally"}; more.count(at(i))) continue;
                if (at(start) == "do") continue;   // up to `while (...);`
                classify(start, i, true);
                return i;
            }
            i = opens(t) ? skipBrackets(i) : i + 1;
        }
        classify(start, tokens.size(), false);
        return tokens.size();
    }

    Chunk& add(Chunk::Kind kind, size_t from, size_t to) {
        Chunk c;
        c.kind = kind;
        c.text = textOf(from, to);
        c.line = tokens[from].line;
        c.column = column(tokens[from]);
        if (kind == Chunk::Declaration) c.uses = used(from, to);
        chunks.push_back(std::move(c));
        return chunks.back();
    }

    void directive(size_t i) {
        Chunk& c = add(Chunk::Declaration, i, i + 1);
        const std::string text(tokens[i].text);
        size_t word = text.find_first_not_of(" \t", 1);
        if (word == text.npos || text.compare(word, 6, "define")) return;
        word = text.find_first_not_of(" \t", word + 6);
        size_t end = word;
        while (end < text.size() && wordChar(text[end])) end++;
        if (word != text.npos) c.names = {text.substr(word, end - word)};
        c.affectsLayout = true;
    }

    // One chunk without its `;`, if it has one (`ended`).
    void classify(size_t start, size_t end, bool ended) {
        const bool semicolon = at(end) == ";" && ended;
        static const Set statements = {"if", "for", "while", "do", "switch", "try", "{", "@autoreleasepool", "@synchronized", "@try", "@throw"};
        if (statements.count(at(start)) || isKeyword(at(start))) {
            const bool expression = !ended && !statements.count(at(start));
            add(expression ? Chunk::Expression : Chunk::Statement, start, end).text += semicolon ? ";" : "";
            return;
        }
        size_t i = start;
        while (at(i) == "template") {
            i = skipAngles(i + 1, end);
            if (!i) break;
        }
        const bool isTemplate = i != start;
        const size_t first = i;
        if (static const Set words = {"namespace", "using", "typedef", "static_assert", "extern", "constexpr", "consteval", "constinit", "concept"};
            isTemplate || words.count(at(i)) || (at(i) == "inline" && at(i + 1) == "namespace") || (at(i) == "static" && at(i + 1) == "constexpr") || definesType(i, end)) {
            Chunk& c = add(Chunk::Declaration, start, end);
            c.text += semicolon ? ";" : "";
            nameDeclaration(c, first, end);
            if (at(start) == "template" && at(start + 2) == ">") c.names.clear();   // a specialization: its name is the template's
            return;
        }
        i = skipSpecifiers(i);
        const Declarator d = declarator(i, end);
        const auto after = at(d.after);
        const bool body = ended && !semicolon;
        if (d && after == "(" && !d.functionPointer && (body || parameters(d.after))) {
            Chunk& c = add(Chunk::Declaration, start, end);
            c.text += body ? "" : ";";
            nameFunction(c, d);
            return;
        }
        if (d && (d.after == end || after == "=" || after == "(" || after == "{" || after == "[" || after == ",")) {
            variable(d, end);
            return;
        }
        add(ended ? Chunk::Statement : Chunk::Expression, start, end).text += semicolon ? ";" : "";
    }

    // `struct P { ... }`, `enum E : int;`, but not `struct P p = ...`.
    bool definesType(size_t i, size_t end) const {
        if (!isClassKey(i)) return false;
        for (i++; i < end && (isWord(i) || at(i) == "::"); i++) if (isWord(i) && isWord(i + 1) && at(i) != "class" && at(i) != "struct" && at(i + 1) != "final") return false;
        return i >= end || at(i) == "{" || at(i) == ":" || at(i) == "<" || at(i) == "(";   // "(": alignas
    }

    void nameDeclaration(Chunk& c, size_t i, size_t end) {
        c.affectsLayout = true;
        i = skipSpecifiers(i);
        if (at(i) == "typedef") {
            if (isWord(end - 1)) c.names = {std::string(at(end - 1))};
        } else if (at(i) == "using" || at(i) == "concept") {
            if (at(i + 2) == "=") c.names = {std::string(at(i + 1))};
        } else if (isClassKey(i)) {
            for (i++; at(i) == "class" || at(i) == "struct"; i++) {}
            if (isWord(i)) c.names = {std::string(at(i))};
        } else if (at(i) == "namespace") {
            if (isWord(i + 1)) c.names = {std::string(at(i + 1))};
        } else if (at(i) != "static_assert") {
            if (const Declarator d = declarator(i, end)) nameFunction(c, d);
            if (!c.names.empty()) c.affectsLayout = at(i - 1) == "constexpr";
        }
    }

    void nameFunction(Chunk& c, const Declarator& d) {
        c.names = {d.named};
        if (at(d.after) != "(") return;
        if (at(d.name) == "operator") c.names[0] += textOf(d.after, skipBrackets(d.after));   // each operator+ is its own
        // A parameter with a variable's name isn't that variable.
        const size_t end = skipBrackets(d.after) - 1;
        for (size_t i = d.after + 2; i < end; i++)
            if (isWord(i) && (at(i + 1) == "," || at(i + 1) == ")" || at(i + 1) == "=") && at(i - 1) != "," && at(i - 1) != "=") c.uses.erase(std::string(at(i)));
    }

    static Declarator typeOnly(const Declarator& d) {
        Declarator t;
        t.typeBegin = d.typeBegin;
        t.typeEnd = d.typeEnd;
        return t;
    }

    // The declarators of `type a = 1, *b, c(2)`, one chunk each.
    void variable(Declarator d, size_t end) {
        for (;;) {
            size_t stop = d.after;
            Declarator next;
            for (; stop < end; stop = opens(at(stop)) ? skipBrackets(stop) : stop + 1) {
                // Template arguments, and not `a < b, c = d > e`.
                if (const size_t after = at(stop) == "<" ? skipAngles(stop, end) : 0) {
                    size_t assigned = stop;
                    while (assigned < after && at(assigned) != "=") assigned = opens(at(assigned)) ? skipBrackets(assigned) : assigned + 1;
                    if (assigned >= after) stop = after - 1;
                }
                if (at(stop) != ",") continue;
                next = declarator(typeOnly(d), stop + 1, end);
                // The comma of `std::pair<int, float>(...)` isn't followed by a declarator.
                static const Set follows = {"=", "(", "{", "[", ","};
                if (next && (next.after == end || follows.count(at(next.after)))) break;
                next = {};
            }
            variableChunk(d, stop);
            if (!next) return;
            d = next;
        }
    }

    // `auto [a, b] = value;`: a variable for the value, and a name for each of its parts.
    void unpack(const Declarator& d, size_t end) {
        Chunk whole;
        whole.kind = Chunk::Variable;
        whole.type = textOf(d.typeBegin, d.typeEnd);
        whole.init = Chunk::Equals;
        whole.value = textOf(d.after + 1, end);
        whole.line = tokens[d.after + 1 < end ? d.after + 1 : d.name].line;
        whole.column = column(tokens[d.after + 1 < end ? d.after + 1 : d.name]);
        whole.uses = used(d.after + 1, end);
        whole.names = {"np_unpacked"};
        std::vector<std::string> parts;
        for (size_t i = d.name + 1; i + 1 < d.after; i++) if (isWord(i)) parts.emplace_back(at(i));
        for (auto& part : parts) whole.names[0] += "_" + part;
        chunks.push_back(whole);
        for (auto& part : parts) {
            Chunk c;
            c.kind = Chunk::Declaration;
            c.alias = true;
            c.line = whole.line;
            c.names = {part};
            c.uses = {whole.names[0]};
            c.text = "static auto& " + part + " = [](auto& np_whole) -> auto& { auto& " + textOf(d.name, d.after) + " = np_whole; return " + part + "; }(" + whole.names[0] + ");";
            chunks.push_back(std::move(c));
            variables.insert(part);
        }
    }

    void variableChunk(const Declarator& d, size_t end) {
        // Deducing a class template's arguments (`std::vector v{1, 2}`) needs the whole declaration.
        static const Set templates = {"vector", "array", "pair", "tuple", "optional", "function", "span", "set", "map"};
        const std::string base = textOf(d.typeBegin, d.typeEnd), pointers = textOf(d.begin, d.name);
        const bool automatic = base.find("auto") != base.npos;
        const auto after = at(d.after);
        if (d.structured && !d.reference && after == "=") {
            unpack(d, end);
            return;
        }
        Chunk c;
        c.line = tokens[d.typeBegin].line;
        // The type of an `auto` is worked out at file scope, which doesn't see the cell's bindings.
        const std::set<std::string> uses = automatic && after == "=" ? used(d.after + 1, end) : std::set<std::string>();
        const bool usesBinding = std::any_of(uses.begin(), uses.end(), [&](auto& name) { return bindings.count(name); });
        if (usesBinding || d.reference || d.structured || d.functionPointer || after == "[" || templates.count(at(d.typeEnd - 1)) ||
            (automatic && (after != "=" || at(d.after + 1) == "{"))) {
            c.kind = Chunk::Binding;
            c.text = base + " " + textOf(d.begin, end);
            if (usesBinding && !d.reference && !d.structured) {
                c.type = base + pointers;
                c.value = textOf(d.after + 1, end);
                c.uses = uses;
            }
            if (d.structured) {
                for (size_t i = d.name + 1; i + 1 < d.after; i++) if (isWord(i)) c.names.emplace_back(at(i));
            } else {
                c.names = {d.named};
            }
            bindings.insert(c.names.begin(), c.names.end());
        } else {
            c.kind = Chunk::Variable;
            c.type = base + pointers;
            c.names = {d.named};
            const Token& first = tokens[d.after + 1 < end ? d.after + 1 : d.name];
            c.line = first.line;
            c.column = column(first);
            if (after == "=") { c.init = Chunk::Equals; c.value = textOf(d.after + 1, end); }
            if (after == "(") { c.init = Chunk::Parens; c.value = textOf(d.after + 1, end - 1); }
            if (after == "{") { c.init = Chunk::Braces; c.value = textOf(d.after + 1, end - 1); }
            c.uses = identifiers(automatic ? c.type + " " + c.value : c.type);
        }
        for (auto& name : c.names) variables.insert(name);
        chunks.push_back(std::move(c));
    }
};

}  // namespace neptune
