// Compiles each cell into a dynamic library and loads it into this process, where it stays. So a cell
// runs once, its variables are live objects (GPU buffers, a window), and later cells use those same
// objects.
//
// A cell's library is one file: every declaration so far, a reference to each variable's storage, and
// np_run(), with the cell's statements and the initializers of its own variables. Declaring a
// variable again with the same type puts the new value in the old one's place, so whatever refers to
// it sees the change; with another type it gets new storage, and the old value is never freed.
// It's all in a namespace, so a cell can use names the libraries have too (matrix.h's `r`).
//
// What cells can use besides the standard library is up to an environment, a folder with
//     compile.rsp   compiler arguments, one per line
//     link.rsp      linker arguments, one per line
//     prelude.h     included before the first cell
// The kernel knows nothing about any of them. If its cells are Objective-C++ (-x objective-c++), the
// runtime below also gives them autorelease pools and catches Objective-C exceptions.
//

#pragma once
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <tuple>
#include <unistd.h>
#include "cell_splitter.h"

extern char** environ;

namespace neptune {

// What a cell can call back; the same struct is in kCellRuntime.
struct Host {
    void* self;
    void (*defined)(void* self, int variable, void* address, const char* type, unsigned long size);
    void (*idle)(void* self, void* object, bool (*poll)(void*, bool changed));
    void (*frame)(void* self, void* function, void (*call)(void*));
    void (*failed)(void* self, const char* error);
};

static constexpr const char* kCellRuntime = R"CPP(
#include <concepts>
#include <cstdio>
#include <exception>
#include <iostream>
#include <new>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#ifdef __OBJC__
#import <Foundation/Foundation.h>
#endif
namespace np {
struct Host {
    void* self;
    void (*defined)(void*, int, void*, const char*, unsigned long);
    void (*idle)(void*, void*, bool (*)(void*, bool));
    void (*frame)(void*, void*, void (*)(void*));
    void (*failed)(void*, const char*);
};
static Host* host;

// Runs `f`, and reports what it throws. Nothing gets out of a cell's library.
template <class F> void guard(F f) {
    const auto failed = [](const std::string& what) { host->failed(host->self, ("Uncaught exception: " + what).c_str()); };
#ifdef __OBJC__
    @autoreleasepool { @try {
#endif
    try {
        f();
    } catch (const std::exception& e) {
        failed(e.what());
    } catch (const std::string& e) {
        failed(e);
    } catch (const char* e) {
        failed(e);
    }
#ifdef __OBJC__
    } @catch (NSException* e) {
        failed(std::string(e.name.UTF8String) + ": " + (e.reason.UTF8String ?: ""));
    } @catch (...) {
        failed("of an unknown type");
    } }
#else
    catch (...) {
        failed("of an unknown type");
    }
#endif
}

template <class T> constexpr std::string_view type_name() {
    std::string_view s = __PRETTY_FUNCTION__;
    s.remove_prefix(s.find("T = ") + 4);
    return s.substr(0, s.rfind(']'));
}
template <class T> struct Type { using type = T; };
// An earlier cell's variable. A template, because there an Objective-C pointer is __strong without saying so.
template <class T, unsigned long Size> requires (sizeof(T) == Size) T& at(void* address) { return *(T*)address; }
// Whether T is the type that was printed as `name`, which doesn't have the cells' own namespace.
template <class T> constexpr bool prints_as(std::string_view name) {
    const std::string_view full = type_name<T>(), ours = "np_cells::";
    size_t n = 0;
    for (size_t i = 0; i < full.size(); i++) {
        if (full.substr(i, ours.size()) == ours) i += ours.size() - 1;
        else if (n == name.size() || full[i] != name[n++]) return false;
    }
    return n == name.size();
}

// Where a variable goes: over the old one of that name if the type is still the same.
template <class T, class Old> T& place(void* storage, void* old) {
    return *(T*)(old && std::is_same_v<T, Old> ? old : storage);
}
// Lets a window draw. Returns whether it wants to again for the next frame: one without refresh() always does.
template <class T> bool poll(void* window, bool changed) {
    bool drawing = true;
    guard([&] {
        if constexpr (requires(T& w) { { w.refresh(changed) } -> std::same_as<bool>; }) drawing = ((T*)window)->refresh(changed);
        else ((T*)window)->poll();
    });
    return drawing;
}
template <class T> void define(int variable, T& at) {
    static const std::string name(type_name<T>());
    void* p = const_cast<void*>((const volatile void*)std::addressof(at));
    host->defined(host->self, variable, p, name.c_str(), sizeof(T));
    if constexpr (requires { at.is_open(); at.poll(); }) host->idle(host->self, p, poll<T>);
}
template <class T, class F> void init(int variable, T& at, bool live, F value) {
    using U = std::remove_const_t<decltype(value())>;   // for a lambda, not T but its twin
    static_assert(sizeof(U) == sizeof(T));
    void* p = const_cast<void*>((const volatile void*)std::addressof(at));
    if (!live) {
        ::new (p) U(value());
    } else if constexpr (std::is_move_constructible_v<U>) {
        U next(value());   // may use the old value
        std::destroy_at((U*)p);
        ::new (p) U(std::move(next));
    } else {
        std::destroy_at((U*)p);
        ::new (p) U(value());
    }
    define(variable, at);
}
struct Show {};
template <class T> void operator,(Show, T&& value) {
    if constexpr (requires { value.print(); }) value.print();
    else if constexpr (requires { std::cout << value; }) std::cout << value << "\n";
}
}
namespace neptune {
// Calls `f` before every frame while no cell is running, until the next on_frame or stop_frames.
template <class F> void on_frame(F f) { np::host->frame(np::host->self, new F(std::move(f)), [](void* p) { np::guard([&] { (*(F*)p)(); }); }); }
inline void stop_frames() { np::host->frame(np::host->self, nullptr, nullptr); }
}
)CPP";

class CellEngine {
    // A declaration or variable that later cells see.
    struct Entry {
        Chunk chunk;
        int cell = 0;
        int variable = -1;            // index into a cell's `defined` calls, while it's being defined
        void* address = nullptr;      // a variable's storage
        std::string type;             // its type as the compiler prints it
        unsigned long size = 0;
        bool asWritten = false;       // `type` doesn't compile, so later cells get it from the cell's own text

        bool isVariable() const { return chunk.kind != Chunk::Declaration; }
        // A lambda's type has no name, so later cells get it by compiling the lambda again.
        bool nameless() const { return type.find("(lambda") != type.npos || type.find("(unnamed") != type.npos || type.find("(anonymous") != type.npos; }
        std::set<std::string> uses() const { return isVariable() && address && !nameless() && !asWritten ? CellSplitter::identifiers(type) : chunk.uses; }
        bool declares(const std::string& name) const { return std::count(chunk.names.begin(), chunk.names.end(), name); }
        bool usesAny(const std::set<std::string>& names) const {
            for (auto& u : uses()) if (names.count(u)) return true;
            return false;
        }
        std::string label() const { return (chunk.names.empty() ? "a declaration" : chunk.names[0]) + " (In [" + std::to_string(cell) + "])"; }
    };
    using Entries = std::vector<Entry>;

public:
    struct Prepared {
        bool ok = false;
        std::string error, notes, library;
        Entries entries, old;   // `old`: the variables this cell declares again
        std::optional<std::chrono::microseconds> ran;   // how long its own code took, once it has run
    };

    // `environment` may not exist: then cells have the standard library.
    explicit CellEngine(const std::filesystem::path& environment) : environment(environment) {
        std::string pattern = (std::filesystem::temp_directory_path() / "neptune-XXXXXX").string();
        if (mkdtemp(pattern.data())) folder = pattern;
        if (std::filesystem::exists(environment / "prelude.h")) {
            Entry prelude;
            prelude.chunk.kind = Chunk::Declaration;
            prelude.chunk.text = "#include \"" + (environment / "prelude.h").string() + "\"";
            entries.push_back(prelude);
        }
        host = {this,
            [](void* self, int variable, void* address, const char* type, unsigned long size) {
                ((CellEngine*)self)->defined[variable] = {address, without(type, "np_cells::"), size};
            },
            [](void* self, void* object, bool (*poll)(void*, bool)) { ((CellEngine*)self)->windows[object] = poll; },
            [](void* self, void* function, void (*call)(void*)) { ((CellEngine*)self)->frame = {function, call}; },
            [](void* self, const char* error) { ((CellEngine*)self)->failure = error; }};
    }
    CellEngine(const CellEngine&) = delete;

    // Compiles a cell. Any thread, but not while another cell is compiling or running.
    Prepared prepare(const std::string& source, int cell) {
        Prepared p;
        std::set<std::string> variables;
        for (auto& e : entries) if (e.isVariable() || e.chunk.alias) variables.insert(e.chunk.names.begin(), e.chunk.names.end());
        const std::vector<Chunk> chunks = CellSplitter::split(source, variables);
        for (auto& c : chunks) {
            if (c.objcClass) p.error = "Cells can't define Objective-C classes.";
            if (c.kind == Chunk::Declaration && c.names == std::vector<std::string>{"std"}) p.error = "Cells can't add to namespace std.";
            if (!p.error.empty()) return p;
        }

        const std::string base = (folder / ("cell" + std::to_string(cell))).string();
        p.entries = entries;
        merge(p, chunks, cell);
        // Changing a type or a signature can break older declarations. Those go, but only if they
        // are all that's wrong: an error in the new cell is reported and changes nothing.
        for (;;) {
            std::ofstream(base + ".cpp") << generate(p, chunks, cell);
            const std::string errors = compile(base);
            if (errors.empty()) break;
            const auto broken = brokenEntry(p.entries, errors, cell);
            if (broken == p.entries.end()) {
                p.error = errors;
                p.notes.clear();
                return p;
            }
            // What the compiler prints can name things that no header the cell included declares.
            if (broken->address && !broken->nameless() && !broken->asWritten && !(broken->chunk.deduced() ? broken->chunk.value : broken->chunk.type).empty()) {
                broken->asWritten = true;
                continue;
            }
            p.notes += "note: " + broken->label() + " no longer compiles and was removed.\n";
            p.entries.erase(broken);
        }
        p.library = base + ".so";
        p.ok = true;
        return p;
    }

    // Loads and runs a prepared cell. Main thread: a cell may open windows. Returns what it threw, if anything.
    std::string run(Prepared& p) {
        void* library = dlopen(p.library.c_str(), RTLD_NOW | RTLD_LOCAL);
        unlink(p.library.c_str());
        if (!library) return dlerror();
        defined.clear();
        failure.clear();
        const auto start = std::chrono::steady_clock::now();
        ((void (*)(Host*))dlsym(library, "np_run"))(&host);
        p.ran = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start);
        const std::string error = std::exchange(failure, "");
        // A variable it didn't get to stays what it was.
        for (auto& old : p.old) {
            const auto now = std::find_if(p.entries.begin(), p.entries.end(), [&](const Entry& e) { return e.variable >= 0 && e.declares(old.chunk.names[0]); });
            if (now != p.entries.end() && !defined.count(now->variable)) *now = old;
        }
        for (size_t i = 0; i < p.entries.size(); i++) {
            Entry& e = p.entries[i];
            if (e.variable < 0) continue;
            const auto d = defined.find(e.variable);
            if (d != defined.end()) {
                std::tie(e.address, e.type, e.size) = d->second;
                e.variable = -1;
                if (!e.nameless() || !e.chunk.value.empty()) continue;
                p.notes += "note: later cells can't use " + e.chunk.names[0] + ": its type has no name.\n";
            }
            p.entries.erase(p.entries.begin() + i--);
        }
        entries = std::move(p.entries);
        return error;
    }

    // Draws the windows cells opened and calls on_frame's function. Main thread, between cells.
    // `changed`: a cell has run since the last call. Returns whether to call it again for the next frame.
    bool hasWindows() const { return !windows.empty() || frame.second; }
    bool idle(bool changed) {
        bool drawing = false;
        if (frame.second) {
            changed = drawing = true;
            failure.clear();
            const auto f = frame;
            f.second(f.first);
            if (!failure.empty()) {
                frame = {};
                frameError = "on_frame stopped: " + std::exchange(failure, "") + "\n";
            }
        }
        for (auto& [object, poll] : windows) drawing |= poll(object, changed);
        return drawing;
    }
    std::string takeFrameError() { return std::exchange(frameError, ""); }

    void cleanUp() {
        std::error_code ignored;
        if (!folder.empty()) std::filesystem::remove_all(folder, ignored);
    }

private:
    std::filesystem::path environment, folder;
    Entries entries;
    Host host;
    std::map<int, std::tuple<void*, std::string, unsigned long>> defined;   // by the running cell
    std::map<void*, bool (*)(void*, bool)> windows;
    std::pair<void*, void (*)(void*)> frame{};
    std::string failure, frameError;   // what the running cell, or the last frame, threw

    // --- what later cells see ---

    // Adds a cell's declarations and variables to p.entries, each replacing the old one of its name.
    void merge(Prepared& p, const std::vector<Chunk>& chunks, int cell) {
        dropStale(p, chunks);
        int variable = 0;
        for (const Chunk& c : chunks) {
            if (c.kind == Chunk::Statement || c.kind == Chunk::Expression) continue;
            if (c.kind != Chunk::Binding) {
                Entry e;
                e.chunk = c;
                e.cell = cell;
                if (c.kind == Chunk::Variable) e.variable = variable++;
                insert(p, std::move(e));
                continue;
            }
            for (auto& name : c.names) {   // later cells need each name's address, not the whole declaration
                Entry e;
                e.chunk = c;
                e.chunk.names = {name};
                e.cell = cell;
                e.variable = variable++;
                insert(p, std::move(e));
            }
        }
    }

    // A changed type leaves the variables that contain it with the old layout.
    void dropStale(Prepared& p, const std::vector<Chunk>& chunks) {
        std::set<std::string> changed;
        for (auto& e : p.entries)
            for (auto& c : chunks)
                if (c.affectsLayout && c.kind == Chunk::Declaration && !e.isVariable() && c.names == e.chunk.names && c.text != e.chunk.text) changed.insert(c.names.begin(), c.names.end());
        if (changed.empty()) return;
        for (size_t before = 0; before != changed.size();) {
            before = changed.size();
            for (auto& e : p.entries) if (e.chunk.affectsLayout && e.usesAny(changed)) changed.insert(e.chunk.names.begin(), e.chunk.names.end());
        }
        std::erase_if(p.entries, [&](const Entry& e) {
            if (!e.isVariable() || !e.usesAny(changed)) return false;
            if (std::none_of(chunks.begin(), chunks.end(), [&](auto& c) { return c.names == e.chunk.names; }))
                p.notes += "note: " + e.label() + " was removed: its type changed.\n";
            return true;
        });
    }

    void insert(Prepared& p, Entry e) {
        Entries& list = p.entries;
        const auto same = [&](const Entry& o) {
            if (o.cell == e.cell) return false;
            if (e.chunk.names.empty()) return o.chunk.names.empty() && o.chunk.text == e.chunk.text;
            return o.declares(e.chunk.names[0]);
        };
        size_t at = std::find_if(list.begin(), list.end(), same) - list.begin();
        if (at == list.size()) {
            list.push_back(std::move(e));
            return;
        }
        if (list[at].isVariable() && e.isVariable()) p.old.push_back(list[at]);
        list.erase(std::remove_if(list.begin() + at, list.end(), same), list.end());
        // In the old one's place, unless it uses something declared after that, or may: there's no telling
        // what an #include or a using namespace declares. Then it goes last, followed by everything that uses it.
        const std::set<std::string> uses = e.uses(), name(e.chunk.names.begin(), e.chunk.names.end());
        const auto needed = [&](const Entry& o) { return std::any_of(o.chunk.names.begin(), o.chunk.names.end(), [&](auto& n) { return uses.count(n); }); };
        if (std::none_of(list.begin() + at, list.end(), [&](const Entry& o) { return needed(o) || (o.chunk.names.empty() && !o.usesAny(name)); })) {
            list.insert(list.begin() + at, std::move(e));
            return;
        }
        std::set<std::string> moving = name;
        Entries kept(list.begin(), list.begin() + at), moved;
        for (size_t i = at; i < list.size(); i++) {
            const bool moves = !needed(list[i]) && list[i].usesAny(moving);
            if (moves) moving.insert(list[i].chunk.names.begin(), list[i].chunk.names.end());
            (moves ? moved : kept).push_back(std::move(list[i]));
        }
        kept.push_back(std::move(e));
        std::move(moved.begin(), moved.end(), std::back_inserter(kept));
        list = std::move(kept);
    }

    // --- a cell's source ---

    static std::string without(std::string text, const std::string& part) {
        for (size_t i; (i = text.find(part)) != text.npos;) text.erase(i, part.size());
        return text;
    }

    static std::string lineMark(int cell, int line) { return "\n#line " + std::to_string(line) + " \"In [" + std::to_string(cell) + "]\"\n"; }

    // An initializer or expression on the line and column it has in its cell, for the compiler's messages.
    static std::string value(int cell, const Chunk& c) {
        return lineMark(cell, c.line) + std::string(c.column, ' ') + (c.kind == Chunk::Expression ? c.text : c.value) + "\n";
    }

    std::string generate(const Prepared& p, const std::vector<Chunk>& chunks, int cell) const {
        std::ostringstream out;
        out << "#line 1 \"neptune\"\n" << kCellRuntime;
        for (size_t i = 0; i < p.entries.size(); i++) {
            const Entry& e = p.entries[i];
            const Chunk& c = e.chunk;
            const std::string id = std::to_string(i), name = c.names.empty() ? "" : c.names[0];
            // Everything of an entry is on lines of its cell, which is how brokenEntry finds it.
            if (!e.isVariable() && c.text[0] == '#') {
                out << lineMark(e.cell, c.line) << c.text;
                continue;
            }
            out << "\nnamespace np_cells {";
            if (!e.isVariable()) {
                out << lineMark(e.cell, c.line) << c.text;
            } else if (e.variable < 0) {
                out << lineMark(e.cell, c.line) << "inline auto np_type" << id << "() { return np::Type<"
                    << (!e.nameless() && !e.asWritten ? e.type : c.deduced() ? "decltype(auto(" + value(e.cell, c) + "))" : c.type) << ">{}; }"
                    << " static auto& " << name << " = np::at<decltype(np_type" << id << "())::type, " << e.size << ">((void*)" << e.address << ");";
                if (e.asWritten) out << " static_assert(np::prints_as<decltype(np_type" << id << "())::type>(\"" << e.type << "\"));";
            } else if (c.kind == Chunk::Variable) {
                const auto old = std::find_if(p.old.begin(), p.old.end(), [&](const Entry& o) { return o.declares(name); });
                const bool reuse = old != p.old.end() && !old->nameless() && old->chunk.kind == Chunk::Variable;
                const std::string v = std::to_string(e.variable);
                out << lineMark(cell, c.line);
                if (c.deduced()) {
                    out << "inline auto np_type" << id << "() { return np::Type<" << (c.type.find("const") != c.type.npos ? "const " : "")
                        << "decltype(auto(" << value(cell, c) << "))>{}; } using np_T" << v << " = decltype(np_type" << id << "())::type;";
                } else {
                    out << "using np_T" << v << " = " << c.type << ";";
                }
                out << " alignas(np_T" << v << ") static unsigned char np_storage" << v << "[sizeof(np_T" << v << ")];"
                    << " static auto& " << name << " = np::place<np_T" << v << ", " << (reuse ? old->type : "void") << ">(np_storage" << v << ", (void*)" << (reuse ? old->address : nullptr) << ");";
            }
            out << "\n}";
        }
        out << "\n#line 1 \"neptune\"\nnamespace np_cells {\nstatic void np_cell() {";
        int variable = 0;
        for (const Chunk& c : chunks) {
            if (c.kind == Chunk::Declaration) continue;
            out << lineMark(cell, c.line);
            if (c.kind == Chunk::Statement) out << c.text;
            if (c.kind == Chunk::Expression) out << "np::Show{}, (" << value(cell, c) << ");";
            if (c.kind == Chunk::Binding) {
                out << "static " << c.text << ";";
                for (auto& name : c.names) out << " np::define(" << variable++ << ", " << name << ");";
            }
            if (c.kind == Chunk::Variable) {
                const std::string v = std::to_string(variable++), T = "np_T" + v;
                out << "np::init(" << v << ", " << c.names[0] << ", (void*)std::addressof(" << c.names[0] << ") != np_storage" << v << ", [&]"
                    << (c.deduced() ? "" : "() -> " + T) << " { return ";
                if (c.init == Chunk::Equals) out << value(cell, c);
                if (c.init == Chunk::Parens) out << T << "(" << value(cell, c) << ")";
                if (c.init == Chunk::Braces) out << T << "{" << value(cell, c) << "}";
                if (c.init == Chunk::None) out << T << "()";
                out << "; });";
            }
        }
        out << "\n}\n}\nextern \"C\" __attribute__((visibility(\"default\"))) void np_run(np::Host* host) {\n"
               "np::host = host;\nnp::guard([] { np_cells::np_cell(); });\n}\n";
        return out.str();
    }

    // The compiler's first error, or "".
    std::string compile(const std::string& base) const {
        std::vector<std::string> command = {"c++", "-O2", "-Wfatal-errors", "-shared", "-fPIC"};
        const auto argumentsFrom = [&](const char* file, const std::vector<std::string>& otherwise) {
            if (std::filesystem::exists(environment / file)) command.push_back("@" + (environment / file).string());
            else command.insert(command.end(), otherwise.begin(), otherwise.end());
        };
        argumentsFrom("compile.rsp", {"-std=c++23", "-w"});
        command.push_back(base + ".cpp");
        argumentsFrom("link.rsp", {});
        command.insert(command.end(), {"-o", base + ".so"});
        std::string errors;
        const bool ok = execute(command, errors);
        unlink((base + ".cpp").c_str());
        if (ok) return "";
        return errors.empty() ? "Compilation failed." : without(without(without(errors, "np_cells::"), "1 error generated.\n"), "fatal ");
    }

    // Runs a command to its end, with its stderr in `errors`.
    static bool execute(const std::vector<std::string>& command, std::string& errors) {
        int ends[2];
        if (pipe(ends)) return false;
        for (int end : ends) fcntl(end, F_SETFD, FD_CLOEXEC);
        std::vector<char*> arguments;
        for (auto& a : command) arguments.push_back(const_cast<char*>(a.c_str()));
        arguments.push_back(nullptr);
        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_adddup2(&files, ends[1], STDERR_FILENO);
        pid_t child;
        const int failed = posix_spawnp(&child, arguments[0], &files, nullptr, arguments.data(), environ);
        posix_spawn_file_actions_destroy(&files);
        close(ends[1]);
        if (failed) {
            close(ends[0]);
            errors = "Couldn't run " + command[0] + ": " + strerror(failed);
            return false;
        }
        char buffer[4096];
        for (ssize_t n; (n = read(ends[0], buffer, sizeof buffer)) > 0 || (n < 0 && errno == EINTR);) if (n > 0) errors.append(buffer, n);
        close(ends[0]);
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    // The older entry the first error is in, or end() if it's in the cell itself (or nowhere we know).
    static Entries::iterator brokenEntry(Entries& entries, const std::string& errors, int cell) {
        int in = 0, line = 0;
        std::istringstream lines(errors);
        std::string l;
        while (std::getline(lines, l))
            if (l.find("error: ") != l.npos) {
                if (sscanf(l.c_str(), "In [%d]:%d:", &in, &line) != 2) in = 0;
                break;
            }
        if (!in || in == cell) return entries.end();
        // Several variables can be on one line of a cell. The code the message quotes has the number of the right one.
        size_t index = 0;
        if (std::getline(lines, l))
            if (const size_t at = l.find("inline auto np_type"); at != l.npos && sscanf(l.c_str() + at, "inline auto np_type%zu", &index) == 1 && index < entries.size()) return entries.begin() + index;
        return std::find_if(entries.begin(), entries.end(), [&](const Entry& e) {
            const int first = e.chunk.line, last = first + (int)std::count(e.chunk.text.begin(), e.chunk.text.end(), '\n');
            return e.cell == in && line >= first && line <= last;
        });
    }
};

}  // namespace neptune
