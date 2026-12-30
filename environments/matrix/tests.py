#!/usr/bin/env python3
"""Tests of Matrix cells, in a real kernel with the environment build.sh makes.

    tests.py path/to/neptune-kernel [group ...]

See kernel/tests/cells.py for the format. "renderer" opens a window for a few seconds.
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../kernel/tests"))
sys.dont_write_bytecode = True
from cells import FAILS, run

PNG = os.path.join(tempfile.gettempdir(), "neptune_renderer_test.png")

GROUPS = {
    "matrix": [
        ("matrix a = matrix::of<float>({1, 2, 3, 4});", ""),
        ("matrix b = a * a + a;\nb", "{  2  6 12 20 }\n"),
        ("a = b; a", "{  2  6 12 20 }\n"),
        ("a.type", "dtype::Float\n"),
        ("#include <chrono>\nauto t0 = std::chrono::steady_clock::now(); std::chrono::milliseconds ms(3);", ""),   # their full names need <ratio>
        ("t0 <= std::chrono::steady_clock::now() && ms.count() == 3", "1\n"),
        ('NSString* text = @"ab"; id object = text; auto next = ^(int i) { return i + 1; };', ""),
        ("text.length + [object length] + next(1)", "6\n"),
        ('text = @"abc"; text.length', "3\n"),
        ("matrix m = matrix::of<float>({1, 2});\nmatrix twice() { return m + m; }\ntwice()", "{ 2 4 }\n"),
        ("auto scale = [&](matrix x) { return x * m; };\nscale(m)", "{ 1 4 }\n"),
        ("m = m + m; scale(m)", "{  4 16 }\n"),
        ("[[NSArray array] objectAtIndex:3];", [FAILS, "Uncaught exception: NSRangeException"]),
        ("int x = 1; x", "1\n", "cpp"),
        ("x", [FAILS, "undeclared"]),                      # each language has its own variables
        ("matrix::ones({2})", [FAILS, "'matrix'"], "cpp"),
    ],
    "memory": [
        ("matrix big = matrix::rand({4096, 4096}); big.eval_metal();", ""),
        *[("matrix big = matrix::rand({4096, 4096}); big.eval_metal();", "")] * 6,
        ("#include <mach/mach.h>\ntask_vm_info_data_t info; mach_msg_type_number_t count = TASK_VM_INFO_COUNT;\n"
         "task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count);\ninfo.phys_footprint < 400e6", "1\n"),
    ],
    "renderer": [
        ('#include "renderer.h"\nauto r = Renderer::init(640, 400, "Neptune test");\nauto [g] = r.subplots<GraphViewer>();\n'
         "matrix x = matrix::arange(0, 200) * 0.05f;\nauto wave = g->plot(x, matrix::sin(x));", ""),
        ("int frames = 0;\nneptune::on_frame([&] { frames++; wave.update(x, matrix::sin(x + frames * 0.05f)); });", ""),
        ("SLEEP", 1),
        ("frames > 20", "1\n"),
        (f'r.save("{PNG}")', "1\n"),
        ('neptune::on_frame([] { throw std::runtime_error("frame"); });', ""),
        ("SLEEP", 0.2),
        ("r.is_open()", ["on_frame stopped", "frame", "1\n"]),
        ("r.close(); r.is_open()", "0\n"),
        ("x.shape()[0]", "200\n"),
    ],
    "redraw": [   # a window draws only while something changes. Watched from a thread: running a cell is a change
        ('#include "renderer.h"\n#include <thread>\n#include <unistd.h>\nauto r = Renderer::init(400, 300, "Neptune redraw test");\n'
         "auto [v] = r.subplots<Viewer>();\nmatrix points = matrix::rand({100, 3}); points.eval_metal();\n"
         "auto cloud = v->points(points, {1.0f, 1.0f, 1.0f, 1.0f});\nint still = -1, updated = -1;", ""),
        ("SLEEP", 1),
        ("std::thread([] {\n    usleep(500000); auto before = v->current_pass_id;\n    usleep(500000); still = v->current_pass_id - before; before = v->current_pass_id;\n"
         "    cloud.update(points, {1.0f, 0.0f, 0.0f, 1.0f});\n    usleep(500000); updated = v->current_pass_id - before;\n}).detach();", ""),
        ("SLEEP", 1.6),
        ("std::cout << still << (updated > 0);", "01"),
        ("r.close();", ""),
    ],
}

if __name__ == "__main__":
    kernel, names = sys.argv[1], sys.argv[2:] or list(GROUPS)
    sys.exit(bool(sum(run(kernel, name, GROUPS[name], "matrix") for name in names)))
