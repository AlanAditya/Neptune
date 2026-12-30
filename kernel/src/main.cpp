// Compiles and runs notebook cells. It's its own process, driven by any UI that speaks a tiny
// newline-delimited JSON protocol over its stdin and stdout:
//
//  in:  {"id": "<cellID>", "language": "<environment>", "source": "..."}
//  out: {"type": "output", "id": "<cellID>", "stderr": bool, "text": "..."}   (0+, streamed live)
//  out: {"type": "done", "id": "<cellID>", "success": bool, "outputs": [...]} (exactly 1, terminal)
//       with "compileUs" if it was compiled and "runUs" if it ran: microseconds. Loading counts as compiling.
//
// Requests are handled one at a time, in the order received. A worker thread reads them and compiles;
// cells run on the main thread, which draws the windows they opened the rest of the time.
//
// "cpp" cells are plain C++. Any other language is an environment (see cell_engine.h): the folder of
// that name in $NEPTUNE_ENVIRONMENTS, or else in ~/.neptune/environments. Each language has its own variables.
//
// Only C++ and POSIX: no Apple API.
//

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include "cell_engine.h"
#include "json.h"

namespace neptune {

// Cells run in this process, so stdin, stdout and stderr are theirs; the protocol gets descriptors
// of its own (see main).
static int protocolIn, protocolOut;

static void sendLine(const std::string& line) {
    static std::mutex mutex;   // a cell's stdout and stderr are read on two threads
    std::lock_guard lock(mutex);
    const std::string bytes = line + "\n";
    for (size_t sent = 0; sent < bytes.size();) {
        const ssize_t n = write(protocolOut, bytes.data() + sent, bytes.size() - sent);
        if (n < 0 && errno != EINTR) return;
        if (n > 0) sent += n;
    }
}
static void sendOutput(const std::string& id, const std::string& text, bool isStderr) {
    sendLine("{\"type\":\"output\",\"id\":" + Json::quote(id) + ",\"stderr\":" + (isStderr ? "true" : "false") + ",\"text\":" + Json::quote(text) + "}");
}
using Time = std::optional<std::chrono::microseconds>;
static void sendDone(const std::string& id, const std::string& error, Time compiled = {}, Time ran = {}) {
    sendLine("{\"type\":\"done\",\"id\":" + Json::quote(id) + ",\"success\":" + (error.empty() ? "true" : "false") + ",\"outputs\":[" +
             (error.empty() ? "" : "{\"kind\":\"error\",\"text\":" + Json::quote(error) + "}") + "]" +
             (compiled ? ",\"compileUs\":" + std::to_string(compiled->count()) : "") + (ran ? ",\"runUs\":" + std::to_string(ran->count()) : "") + "}");
}

// Sends what this process prints as a cell's output, for as long as it lives.
class OutputCapture {
public:
    explicit OutputCapture(const std::string& id) {
        for (int i = 0; i < 2; i++) {
            const int target = i + 1;
            int ends[2];
            if (pipe(ends)) continue;
            fcntl(ends[0], F_SETFD, FD_CLOEXEC);
            saved[i] = fcntl(target, F_DUPFD_CLOEXEC, 3);
            dup2(ends[1], target);
            close(ends[1]);
            readers[i] = std::thread([=] { forward(ends[0], id, target == STDERR_FILENO); });
        }
    }
    ~OutputCapture() {
        std::cout.flush();
        fflush(nullptr);
        for (int i = 0; i < 2; i++) {
            if (!readers[i].joinable()) continue;
            dup2(saved[i], i + 1);   // closes the pipe's last writing end, which ends the reader
            close(saved[i]);
            readers[i].join();
        }
    }

private:
    int saved[2];
    std::thread readers[2];

    static void forward(int fd, const std::string& id, bool isStderr) {
        std::string pending;
        std::vector<char> buffer(1 << 16);
        for (ssize_t n; (n = read(fd, buffer.data(), buffer.size())) > 0;) {
            pending.append(buffer.data(), n);
            // A character can be cut off at the end: keep its bytes for the next read.
            size_t whole = pending.size();
            for (size_t back = 1; back <= 3 && back <= pending.size(); back++) {
                const unsigned char c = pending[pending.size() - back];
                if ((c & 0xC0) == 0x80) continue;
                if (c >= 0xC0 && back < (c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2)) whole -= back;
                break;
            }
            if (whole) sendOutput(id, pending.substr(0, whole), isStderr);
            pending.erase(0, whole);
        }
        if (!pending.empty()) sendOutput(id, pending, isStderr);
        close(fd);
    }
};

// Runs jobs from the worker on the main thread, and `idle` between them.
class MainLoop {
public:
    // Returns once the job has run.
    void run(std::function<void()> next) {
        std::unique_lock lock(mutex);
        job = std::move(next);
        changed.notify_all();
        changed.wait(lock, [&] { return !job; });
    }
    // `idle` is told whether a job has just run, and returns when to call it again: nothing means after the next job.
    [[noreturn]] void loop(const std::function<std::optional<std::chrono::milliseconds>(bool)>& idle) {
        std::unique_lock lock(mutex);
        for (std::optional<std::chrono::milliseconds> wait;;) {
            const auto ready = [&] { return bool(job); };
            if (wait) changed.wait_for(lock, *wait, ready);
            else changed.wait(lock, ready);
            const bool ran = ready();
            if (ran) {
                const auto running = job;
                lock.unlock();
                running();
                lock.lock();
                job = nullptr;
                changed.notify_all();
            }
            lock.unlock();
            wait = idle(ran);
            lock.lock();
        }
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    std::function<void()> job;
};

class Kernel {
public:
    // The worker: until the UI closes our stdin.
    void handleRequests() {
        std::string pending;
        std::vector<char> buffer(1 << 16);
        for (ssize_t n; (n = read(protocolIn, buffer.data(), buffer.size())) > 0 || (n < 0 && errno == EINTR);) {
            if (n < 0) continue;
            pending.append(buffer.data(), n);
            size_t start = 0;
            for (size_t end; (end = pending.find('\n', start)) != pending.npos; start = end + 1) {
                const auto request = Json::strings(pending.substr(start, end - start));
                if (request && request->count("id") && request->count("source")) runCell(request->at("id"), request->count("language") ? request->at("language") : "cpp", request->at("source"));
            }
            pending.erase(0, start);
        }
        for (auto& [language, engine] : engines) engine->cleanUp();
    }

    [[noreturn]] void loop() {
        mainLoop.loop([this](bool ran) -> std::optional<std::chrono::milliseconds> {
            bool windows = false, drawing = false;
            for (CellEngine* engine : started) {
                drawing |= engine->idle(ran);
                windows |= engine->hasWindows();
            }
            if (!windows) return {};
            return std::chrono::milliseconds(drawing ? 4 : 16);   // still windows only wait for input
        });
    }

private:
    MainLoop mainLoop;
    std::map<std::string, std::unique_ptr<CellEngine>> engines;   // by language; the worker's
    std::vector<CellEngine*> started;                             // those that have run a cell; the main thread's
    int cells = 0;

    void runCell(const std::string& id, const std::string& language, const std::string& source) {
        const int cell = ++cells;
        if (!engines.count(language)) {
            const char *folder = getenv("NEPTUNE_ENVIRONMENTS"), *home = getenv("HOME");
            const auto environment = (folder ? std::filesystem::path(folder) : std::filesystem::path(home ? home : ".") / ".neptune/environments") / language;
            if (language != "cpp" && !std::filesystem::is_directory(environment)) {
                sendDone(id, "There is no environment for " + language + " cells: " + environment.string() + " doesn't exist.");
                return;
            }
            engines[language] = std::make_unique<CellEngine>(environment);
        }
        CellEngine* engine = engines[language].get();
        const auto now = std::chrono::steady_clock::now;
        const auto start = now();
        auto prepared = engine->prepare(source, cell);
        auto compiled = now() - start;
        std::string error = prepared.error, frameError;
        if (prepared.ok) {
            mainLoop.run([&] {
                if (std::find(started.begin(), started.end(), engine) == started.end()) started.push_back(engine);
                frameError = engine->takeFrameError();
                OutputCapture capture(id);
                const auto loading = now();
                error = engine->run(prepared);
                compiled += now() - loading - prepared.ran.value_or(std::chrono::microseconds(0));
            });
        }
        if (const std::string notes = frameError + prepared.notes; !notes.empty()) sendOutput(id, notes, true);
        sendDone(id, error, std::chrono::duration_cast<std::chrono::microseconds>(compiled), prepared.ran);
    }
};

}  // namespace neptune

int main() {
    using namespace neptune;
    protocolIn = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3);
    protocolOut = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    const int null = open("/dev/null", O_RDWR);
    for (int fd = 0; fd < 3; fd++) dup2(null, fd);
    setvbuf(stdout, nullptr, _IOLBF, 0);   // so a long cell's output arrives while it runs

    static Kernel kernel;
    std::thread([] {
        kernel.handleRequests();
        _exit(0);   // the main thread may be in the middle of a frame: no destructors
    }).detach();
    kernel.loop();
}
