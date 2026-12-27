// Reads/writes .nbcpp files in exactly the JSON shape the native Neptune app
// uses (NPNotebookDocument / NPCell / NPCellOutput), so a notebook can be
// opened in either.

import { randomUUID } from 'crypto';
import * as vscode from 'vscode';
import { KernelLanguage } from './kernelSession';

interface RawOutput {
  kind: string;
  text: string;
}

interface RawCell {
  id?: string;
  language?: string;
  source?: string;
  outputs?: RawOutput[];
  executionCount?: number;
}

interface RawNotebook {
  format?: number;
  cells?: RawCell[];
}

// Notebook-format language <-> VS Code language id. "markdown" isn't
// something the native app knows how to render; it round-trips through it
// untouched but shows up there as an (unrunnable) code cell.
const LANGUAGE_TO_VSCODE: Record<string, string> = {
  cpp: 'cpp',
  matrix: 'neptune-matrix',
};
export const VSCODE_TO_LANGUAGE: Record<string, KernelLanguage> = {
  cpp: 'cpp',
  'neptune-matrix': 'matrix',
};

export const STDOUT_MIME = 'application/vnd.code.notebook.stdout';
export const STDERR_MIME = 'application/vnd.code.notebook.stderr';

export class NeptuneSerializer implements vscode.NotebookSerializer {
  deserializeNotebook(content: Uint8Array): vscode.NotebookData {
    const text = new TextDecoder().decode(content).trim();
    const raw: RawNotebook = text.length > 0 ? JSON.parse(text) : {};
    const cells = (raw.cells ?? []).map(toCellData);
    if (cells.length === 0) {
      cells.push(newCodeCell());
    }
    return new vscode.NotebookData(cells);
  }

  serializeNotebook(data: vscode.NotebookData): Uint8Array {
    // Keys in sorted order, matching the native app's NSJSONWritingSortedKeys
    // output so saving from one editor doesn't reshuffle the other's file.
    const cells = data.cells.map((cell) => ({
      executionCount: cell.executionSummary?.executionOrder ?? 0,
      id: typeof cell.metadata?.id === 'string' ? cell.metadata.id : randomUUID().toUpperCase(),
      language: cell.kind === vscode.NotebookCellKind.Markup ? 'markdown' : (VSCODE_TO_LANGUAGE[cell.languageId] ?? 'cpp'),
      outputs: (cell.outputs ?? []).flatMap(fromCellOutput),
      source: cell.value,
    }));
    return new TextEncoder().encode(JSON.stringify({ cells, format: 1 }, null, 2) + '\n');
  }
}

export function newCodeCell(languageId = 'cpp'): vscode.NotebookCellData {
  const cell = new vscode.NotebookCellData(vscode.NotebookCellKind.Code, '', languageId);
  cell.metadata = { id: randomUUID().toUpperCase() };
  return cell;
}

/** Converts one kernel/notebook-format output into a VS Code cell output. */
export function toCellOutput(kind: string, text: string): vscode.NotebookCellOutput {
  const item =
    kind === 'stdout' || kind === 'result'
      ? vscode.NotebookCellOutputItem.stdout(text)
      : vscode.NotebookCellOutputItem.stderr(text);
  return new vscode.NotebookCellOutput([item], { kind });
}

function toCellData(raw: RawCell): vscode.NotebookCellData {
  const isMarkdown = raw.language === 'markdown';
  const cell = new vscode.NotebookCellData(
    isMarkdown ? vscode.NotebookCellKind.Markup : vscode.NotebookCellKind.Code,
    raw.source ?? '',
    isMarkdown ? 'markdown' : (LANGUAGE_TO_VSCODE[raw.language ?? 'cpp'] ?? 'cpp'),
  );
  cell.metadata = { id: raw.id ?? randomUUID().toUpperCase() };
  cell.outputs = (raw.outputs ?? []).map((output) => toCellOutput(output.kind, output.text));
  if (raw.executionCount && raw.executionCount > 0) {
    cell.executionSummary = { executionOrder: raw.executionCount };
  }
  return cell;
}

function fromCellOutput(output: vscode.NotebookCellOutput): RawOutput[] {
  const decoder = new TextDecoder();
  return output.items
    .filter((item) => item.mime === STDOUT_MIME || item.mime === STDERR_MIME || item.mime === 'text/plain')
    .map((item) => ({
      kind: typeof output.metadata?.kind === 'string' ? output.metadata.kind : item.mime === STDERR_MIME ? 'stderr' : 'stdout',
      text: decoder.decode(item.data),
    }));
}
