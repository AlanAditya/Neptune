# Neptune for VS Code

Opens `.nbcpp` notebooks (the same files the Neptune Mac app uses) as VS Code
notebooks, runs C++ and Matrix cells through the Neptune kernel, and
gives `clangd`-based autocomplete that knows about variables, functions and
classes from earlier cells.

## Requirements

- The kernel, installed as in [`kernel/`](../../kernel). The extension looks in
  `~/.neptune/bin`, then Homebrew's and `/usr/local`'s `bin`, or uses
  `neptune.kernelPath`.
- Xcode, for the compiler, the macOS SDK and `clangd` (autocomplete; override
  with `neptune.clangdPath`).
- For Matrix cells: the [`matrix` environment](../../environments/matrix).

What cells can do is described in [`kernel/`](../../kernel#cells).

## Develop / run

```bash
npm install
npm run compile
```

Then open this folder in VS Code and press F5 (**Run Neptune Extension**).

## How it works

- `src/serializer.ts`: reads and writes the Mac app's exact `.nbcpp` JSON.
- `src/controller.ts` + `src/kernelSession.ts`: one kernel process per
  open notebook, spoken to over the same JSON-lines protocol as the Mac app
  (see `kernel/README.md`). Interrupt and **Neptune: Restart Kernel** both
  kill the kernel; the next run starts a fresh one.
- `src/completion/`: builds one virtual C++ file from the notebook's
  cells (includes hoisted, declaration cells at file scope, everything else
  inside a function body) and asks a private `clangd` for completions at the
  matching position.

## Known limitations

- Autocomplete is based on cell order, not on what has actually been run.
- Deciding whether a cell is a declaration is heuristic. A cell that starts
  with a function definition but also contains statements may complete
  imperfectly.
- Markdown cells are saved with language `markdown`. The Mac app shows them as
  plain code cells.
