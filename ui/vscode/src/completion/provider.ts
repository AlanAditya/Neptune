// Answers VS Code's completion requests inside Neptune notebook cells by
// asking clangd about a virtual document built from the whole notebook, then
// mapping clangd's positions back into the cell.

import { createHash } from 'crypto';
import * as vscode from 'vscode';
import * as lsp from 'vscode-languageserver-protocol';
import { ClangdClient } from './clangdClient';
import { VSCODE_TO_LANGUAGE } from '../serializer';
import { buildVirtualDocument, CellText } from './virtualDocument';

// Characters that start a completion only in a preprocessor line: `#include <`, not `a < b`.
const DIRECTIVE_TRIGGERS = ['#', '<', '"', '/'];
export const TRIGGERS = ['.', ':', '>', '@', ...DIRECTIVE_TRIGGERS];

export class NeptuneCompletionProvider implements vscode.CompletionItemProvider {
  constructor(private readonly getClient: () => ClangdClient | undefined) {}

  /**
   * Shows clangd a notebook as soon as it opens. Names from headers (`std::`)
   * come from an index it needs a second or two to build; until then it
   * answers with nothing.
   */
  async warmUp(notebook: vscode.NotebookDocument): Promise<void> {
    const cells = codeCellsOf(notebook).map(textOf);
    const last = new Map(cells.map((cell, index) => [cell.language, index]));
    const client = last.size > 0 ? this.getClient() : undefined;
    for (const index of last.values()) {
      const virtual = buildVirtualDocument(cells, index);
      await client?.update(client.fileFor(keyOf(notebook), virtual.language), virtual.languageId, virtual.text);
    }
  }

  async provideCompletionItems(
    document: vscode.TextDocument,
    position: vscode.Position,
    token: vscode.CancellationToken,
    context: vscode.CompletionContext,
  ): Promise<vscode.CompletionList | undefined> {
    const isDirective = document.lineAt(position.line).text.trimStart().startsWith('#');
    if (!isDirective && DIRECTIVE_TRIGGERS.includes(context.triggerCharacter ?? '')) {
      return undefined;
    }
    const notebook = vscode.workspace.notebookDocuments.find(
      (candidate) =>
        candidate.notebookType === 'neptune-notebook' &&
        candidate.getCells().some((cell) => cell.document === document),
    );
    const client = this.getClient();
    if (!notebook || !client) {
      return undefined;
    }

    const codeCells = codeCellsOf(notebook);
    const currentIndex = codeCells.findIndex((cell) => cell.document === document);
    if (currentIndex === -1) {
      return undefined;
    }
    const virtual = buildVirtualDocument(codeCells.map(textOf), currentIndex);
    const virtualLine = virtual.lineOf(position.line);
    let result: lsp.CompletionItem[] | lsp.CompletionList | null;
    try {
      result = await client.complete(
        client.fileFor(keyOf(notebook), virtual.language),
        virtual.languageId,
        virtual.text,
        virtualLine,
        position.character,
      );
    } catch {
      return undefined;
    }
    if (!result || token.isCancellationRequested) {
      return undefined;
    }

    const items = Array.isArray(result) ? result : result.items;
    if (isDirective) {
      items.forEach((item) => replaceCloser(item, document.lineAt(position.line).text[position.character]));
    }
    const isIncomplete = Array.isArray(result) ? false : result.isIncomplete;
    return new vscode.CompletionList(
      items.map((item) => toVSCodeItem(item, virtualLine, position.line)),
      isIncomplete,
    );
  }
}

function codeCellsOf(notebook: vscode.NotebookDocument): vscode.NotebookCell[] {
  return notebook
    .getCells()
    .filter((cell) => cell.kind === vscode.NotebookCellKind.Code && cell.document.languageId in VSCODE_TO_LANGUAGE);
}

function textOf(cell: vscode.NotebookCell): CellText {
  return { language: VSCODE_TO_LANGUAGE[cell.document.languageId], source: cell.document.getText() };
}

function keyOf(notebook: vscode.NotebookDocument): string {
  return createHash('sha1').update(notebook.uri.toString()).digest('hex').slice(0, 12);
}

// clangd's header names end in `>` or `"`; when that is already there, replaces it instead of adding a second one.
function replaceCloser(item: lsp.CompletionItem, next: string | undefined): void {
  const edit = item.textEdit;
  if (next && edit && 'range' in edit && /[>"]$/.test(edit.newText) && edit.newText.endsWith(next)) {
    edit.range.end.character += 1;
  }
}

function toVSCodeItem(item: lsp.CompletionItem, virtualLine: number, cellLine: number): vscode.CompletionItem {
  // clangd pads labels (e.g. " push_back(const T &x)") to line up its own
  // include-insertion bullets; that padding just looks odd in VS Code.
  const label: vscode.CompletionItemLabel = {
    label: item.label.trim(),
    detail: item.labelDetails?.detail,
    description: item.labelDetails?.description,
  };
  // LSP's CompletionItemKind is 1-based; VS Code's enum is the same list, 0-based.
  const result = new vscode.CompletionItem(label, item.kind ? ((item.kind - 1) as vscode.CompletionItemKind) : undefined);
  result.detail = item.detail;
  if (item.documentation) {
    result.documentation =
      typeof item.documentation === 'string' ? item.documentation : new vscode.MarkdownString(item.documentation.value);
  }
  result.sortText = item.sortText;
  result.filterText = item.filterText;
  result.preselect = item.preselect;

  const isSnippet = item.insertTextFormat === lsp.InsertTextFormat.Snippet;
  const asInsertText = (text: string) => (isSnippet ? new vscode.SnippetString(text) : text);
  const edit = item.textEdit;
  const range = edit ? ('range' in edit ? edit.range : edit.insert) : undefined;
  if (edit && range && range.start.line === virtualLine && range.end.line === virtualLine) {
    result.range = new vscode.Range(cellLine, range.start.character, cellLine, range.end.character);
    result.insertText = asInsertText(edit.newText);
  } else {
    result.insertText = asInsertText(item.insertText ?? item.label.trim());
  }
  return result;
}
