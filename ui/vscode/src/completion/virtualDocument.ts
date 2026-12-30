// Turns a notebook (a list of cell sources) into one ordinary C++ file
// that clangd can analyze, mirroring how the kernel actually executes cells:
// everything earlier in the notebook is in scope for the cell being edited.
//
// Notebook cells freely mix things that are only legal at file scope
// (function/class definitions, #include) with things only legal inside a
// function (bare statements like `std::cout << x;`). The kernel splits each cell
// into the two at run time (cell_splitter.h); for clangd this approximates it:
//   - preprocessor lines from every cell are hoisted to the top (and blanked
//     in place, so line numbers inside the current cell are unchanged),
//   - "declaration" cells go at file scope, in order,
//   - every other cell goes, in order, into one function body - so a variable
//     declared in an earlier statement cell is a visible local in later ones.
// Kept free of `vscode` imports so it can be tested from plain Node.

export type CellLanguage = 'cpp' | 'matrix';

export interface CellText {
  language: CellLanguage;
  source: string;
}

export interface VirtualDocument {
  text: string;
  /** Line in `text` for a line of the current cell; preprocessor lines have been hoisted. */
  lineOf(cellLine: number): number;
  language: CellLanguage;
  languageId: 'cpp' | 'objective-cpp';
}

// What cells of each language have already included: the kernel's own runtime,
// or the environment's prelude.h.
const PRELUDE: Record<CellLanguage, string[]> = {
  cpp: ['cstdio', 'exception', 'iostream', 'memory', 'new', 'string', 'string_view', 'type_traits', 'utility'].map(
    (header) => `#include <${header}>`,
  ),
  matrix: ['#include "matrix.h"'],
};

// The kernel's own functions, as cell_engine.h gives them to every cell.
const NEPTUNE = [
  'namespace neptune {',
  '/// Calls `f` before every frame while no cell is running, until the next on_frame or stop_frames.',
  'template <class F> void on_frame(F f);',
  "/// Stops calling on_frame's function. Windows stay open.",
  'void stop_frames();',
  '}',
];

const DECLARATION_START =
  /^(template|namespace|class|struct|union|enum|typedef|extern|@interface|@implementation|@protocol|@class)\b/;
const CONTROL_START = /^(if|for|while|switch|do|return|else|try|catch|goto)\b/;
// `<return type> <name>(<params>) [const] [noexcept] {` at the start of a cell.
const FUNCTION_DEFINITION =
  /^[A-Za-z_][\w:<>,\s*&]*?[\s*&]+[A-Za-z_~][\w:~]*\s*\([^;{}]*\)\s*(const\s*)?(noexcept\s*)?(override\s*)?\{/;

export function buildVirtualDocument(cells: CellText[], currentIndex: number): VirtualDocument {
  const language = cells[currentIndex].language;
  const hoisted: string[] = [];
  const topLevel: string[] = [];
  const body: string[] = [];
  let currentIsTopLevel = false;
  let currentLines: string[] = [];
  const currentHoisted = new Map<number, number>();

  cells.slice(0, currentIndex + 1).forEach((cell, index) => {
    if (cell.language !== language) {
      return;
    }
    const lines = cell.source.split('\n').map((line, cellLine) => {
      if (line.trimStart().startsWith('#')) {
        if (index === currentIndex) {
          currentHoisted.set(cellLine, PRELUDE[language].length + hoisted.length);
        }
        hoisted.push(line);
        return '';
      }
      return line;
    });
    const isTopLevel = isDeclarationCell(lines.join('\n'));
    if (index === currentIndex) {
      currentIsTopLevel = isTopLevel;
      currentLines = lines;
    } else {
      (isTopLevel ? topLevel : body).push(...lines);
    }
  });

  const output = [...PRELUDE[language], ...hoisted, ...NEPTUNE, ...topLevel];
  let cellStartLine: number;
  if (currentIsTopLevel) {
    cellStartLine = output.length;
    output.push(...currentLines, 'void __neptune_cells__() {', ...body);
  } else {
    output.push('void __neptune_cells__() {', ...body);
    cellStartLine = output.length;
    output.push(...currentLines);
  }
  output.push('}', '');

  return {
    text: output.join('\n'),
    lineOf: (cellLine) => currentHoisted.get(cellLine) ?? cellStartLine + cellLine,
    language,
    languageId: language === 'cpp' ? 'cpp' : 'objective-cpp',
  };
}

export function isDeclarationCell(source: string): boolean {
  const code = source
    .replace(/\/\*[\s\S]*?\*\//g, '')
    .replace(/\/\/.*$/gm, '')
    .trim();
  if (DECLARATION_START.test(code)) {
    return true;
  }
  if (CONTROL_START.test(code)) {
    return false;
  }
  return FUNCTION_DEFINITION.test(code);
}
