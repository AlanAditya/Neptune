#!/usr/bin/env python3
"""Runs cells through a real neptune-kernel, over its own protocol.

    cells.py path/to/neptune-kernel [group ...]

Each group is one kernel session: a list of (cell, expected), or (cell, expected, language) for
other than plain C++ cells. `expected` is the exact output, or a list of strings the output has to
contain; a cell that should fail starts its list with FAILS.
"""
import json
import subprocess
import sys
import time

FAILS = object()

GROUPS = {
    "state": [
        ("#include <vector>\nstd::vector<int> a{1, 2, 3};", ""),
        ("int total = 0;\nfor (int i : a) total += i;\ntotal", "6\n"),
        ("int runs = 0;", ""),
        ("runs++;", ""),
        ("runs", "1\n"),                                   # nothing is replayed
        ("a.push_back(4); a.size()", "4\n"),
        ('auto [p, q] = std::pair<int, std::string>(7, "seven");\nfloat v[3] = {1, 2, 3};\nint& alias = p;', ""),
        ("alias = 8; std::cout << p << q << v[2];", "8seven3"),
        ("std::vector w{3, 1, 2}; const float lr = 0.5f; std::unique_ptr<int> u(new int(5));", ""),
        ("w.size() + lr + *u", "8.5\n"),
        ("float s = 1, *ps = &s, t(3); s = 2; *ps + t", "5\n"),
        ('auto [one, two] = std::pair(std::string("one"), 2); auto both = one + "!"; int three() { return two + 1; }\nstd::cout << both << three();', "one!3"),
        ("two * 10", "20\n"),
        ("int two = 7; std::cout << one << two;", "one7"),
        ("std::vector c{4, 5}; auto last = c.back(); auto sum = [&](int i) { return c[0] + last + i; };\nsum(1)", "10\n"),
        ("c[0] = 1; sum(1) + last", "12\n"),
    ],
    "redefine": [
        ("float lr = 1;", ""),
        ("float step(float x) { return x * lr; }", ""),
        ("step(10)", "10\n"),
        ("float lr = 2; step(10)", "20\n"),                # the same storage, so step() sees it at once
        ("float lr = lr * 2; lr", "4\n"),
        ("float step(float x) { return x + lr; }\nstep(10)", "14\n"),
        ("double lr = 0.5;", ""),
        ("step(10)", "10.5\n"),
        ("struct P { int x = 1; int get() { return x; } };\nP s;", ""),
        ("s.get()", "1\n"),
        ("struct P { double y = 2; int x = 3; int get() { return x * 100; } };", ["s (In [9]) was removed"]),
        ("P().get()", "300\n"),                            # not the first P's get()
        ("s", [FAILS, "undeclared identifier 's'"]),
        ("std::string lr = \"slow\";", ["step (In [6]) no longer compiles"]),
        ("lr", "slow\n"),
        ("namespace n { int f() { return 1; } }", ""),
        ("namespace n { int f() { return 2; } }\nn::f()", "2\n"),
        ("float sq(float x) { return x * x; }\nint sq(int x) { return -x; }", ""),
        ("std::cout << sq(3) << sq(2.f)", ["-34"]),
        ("int r = 2;", ""),
        ("int twice() { return r * 2; }\nint four() { return twice() * 2; }", ""),
        ("#include <deque>\nauto r = std::deque<int>{1, 2, 3};", ["twice (In [21]) no longer compiles"]),   # r needs the new #include
        ("r.size()", "3\n"),
        ("int q = 2;\nint thrice() { return q * 3; }\nint nine() { return thrice() + 3; }", ""),
        ("#include <bitset>", ""),
        ("long q = 5;\nnine()", "18\n"),                  # moved after the #include, with what uses it
        ("auto q = std::bitset<4>(5); q", ["0101"]),
    ],
    "lambdas": [
        ("int k = 3;\nauto scale = [&](int x) { return x * k; };", ""),
        ("scale(2)", "6\n"),
        ("k = 5; scale(2)", "10\n"),
        ("auto counter = [n = 0]() mutable { return ++n; };\ncounter();", ""),
        ("counter()", "2\n"),
        ("#include <functional>\nstd::function<int(int)> fib = [&](int i) { return i < 2 ? i : fib(i - 1) + fib(i - 2); };", ""),
        ("fib(10)", "55\n"),
        ("template <class T> T cube(T x) { return x * x * x; }\n#define TWICE(x) ((x) + (x))\nconstexpr int N = 3;", ""),
        ("int grid[N]; TWICE(cube(N))", "54\n"),
    ],
    "errors": [
        ("int x = 1;", ""),
        ("int y = 2;\nx = nope;", [FAILS, "In [2]:2:5: error: use of undeclared", "nope"]),
        ("y", [FAILS, "undeclared"]),
        ("x", "1\n"),
        ('x = 5; int x = [] { throw std::runtime_error("boom"); return 9; }(); int z = 3;', [FAILS, "Uncaught exception: boom"]),
        ("x", "5\n"),
        ("z", [FAILS, "undeclared"]),
        ("float w = 2 *\n   oops(3);", [FAILS, "In [8]:2:4: error", "2 |    oops(3)\n"]),
        ("  x + oops", [FAILS, "In [9]:1:7: error", "1 |   x + oops\n"]),
        ("undefined_function();", [FAILS, "undeclared"]),
        ("void later(); later();", [FAILS, "later()"]),
        ('fprintf(stderr, "to stderr\\n"); printf("é✓\\n");', ["to stderr", "é✓"]),
        ("int c = getchar(); c", "-1\n"),
        ("@interface A : NSObject\n@end", [FAILS, "Objective-C classes"]),
        ("// nothing", ""),
        ("for (int i = 0; i < 200000; i++) puts(\"0123456789\");", ["0123456789"]),
        ("x", "5\n"),
    ],
    "protocol": [
        ("int x = 1; std::vector<int> v{3, 1, 2}; std::sort(v.begin(), v.end());", [FAILS, "vector"]),
        ("#include <algorithm>\n#include <vector>\nint x = 1; std::vector<int> v{3, 1, 2}; std::sort(v.begin(), v.end());", ""),
        ("for (int i : v) std::cout << i;\nx", "1231\n"),
        ('throw std::out_of_range("far");', [FAILS, "Uncaught exception: far"]),
        ("throw 3;", [FAILS, "unknown type"]),
        ("x", [FAILS, "no environment for fortran cells"], "fortran"),
        ('std::string s = "tab\\t\\"q\\" \U0001F30A é \u4e2d"; s', 'tab\t"q" \U0001F30A é \u4e2d\n'),
        ("s.size()", "19\n"),
        ('std::cout << "a\\xff\\xc3" << "b\\x01" "c";', "a\ufffd\ufffdb\x01c"),   # not UTF-8
        ('#include <unistd.h>\nstd::cout << "\\xe4\\xb8" << std::flush; usleep(50000); std::cout << "\\xad";', "\u4e2d"),   # a character in two writes
        ("int n = 0; neptune::on_frame([&] { n++; });", ""),
        ("SLEEP", 0.3),
        ("n > 20", "1\n"),
        ("neptune::stop_frames();", ""),
        ("struct Polled { int polls = 0; bool is_open() { return true; } int poll() { return ++polls; } };\nPolled w;", ""),
        ("SLEEP", 0.3),
        ("w.polls > 20", "1\n"),                          # as often as frames
        ("struct Still { int calls = 0, changes = 0; bool is_open() { return true; } int poll() { return -1; }\n"
         "    bool refresh(bool changed) { calls++; changes += changed; return false; } };\nStill s;", ""),
        ("int calls = s.calls, changes = s.changes;", ""),
        ("s.changes - changes", "1\n"),                   # the cell above, and nothing since
        ("neptune::on_frame([] {});", ""),
        ("SLEEP", 0.3),
        ("s.changes - changes > 20", "1\n"),
        ("neptune::stop_frames();", ""),
    ],
}


def run(kernel, name, cells, default_language="cpp"):
    process = subprocess.Popen([kernel], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    failures = 0
    for source, expected, *language in cells:
        if source == "SLEEP":
            time.sleep(expected)
            continue
        start = time.time()
        process.stdin.write(json.dumps({"id": "cell", "language": language[0] if language else default_language, "source": source}) + "\n")
        process.stdin.flush()
        output = ""
        while True:
            line = process.stdout.readline()
            if not line:
                print(f"{name}: the kernel died (status {process.wait()}) in:\n{source}")
                return failures + 1
            message = json.loads(line)
            if message["type"] == "done":
                break
            output += message["text"]
        output += "".join(o["text"] for o in message["outputs"])
        should_fail = isinstance(expected, list) and expected[0] is FAILS
        parts = [e for e in expected if e is not FAILS] if isinstance(expected, list) else []
        good = message["success"] != should_fail and (all(e in output for e in parts) if parts else output == expected)
        good = good and (should_fail or (message["compileUs"] > 0 and message["runUs"] >= 0))
        failures += not good
        title = source.replace("\n", " ")[:70]
        print(f"{name}: {'ok  ' if good else 'FAIL'} {time.time() - start:5.2f}s  {title}")
        if not good:
            print(f"    success={message['success']} output={output[:1500]!r}")
    process.stdin.close()
    if process.wait(10):
        print(f"{name}: exit status {process.returncode}")
        failures += 1
    return failures


if __name__ == "__main__":
    kernel, names = sys.argv[1], sys.argv[2:] or list(GROUPS)
    sys.exit(bool(sum(run(kernel, name, GROUPS[name]) for name in names)))
