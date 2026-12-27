import * as vscode from 'vscode';
import { ClangdClient } from './completion/clangdClient';
import { NeptuneCompletionProvider } from './completion/provider';
import { NeptuneController } from './controller';
import { findClangd, findSdkPath } from './paths';
import { NeptuneSerializer, newCodeCell } from './serializer';

export function activate(context: vscode.ExtensionContext): void {
  context.subscriptions.push(
    vscode.workspace.registerNotebookSerializer('neptune-notebook', new NeptuneSerializer()),
  );

  const controller = new NeptuneController();
  context.subscriptions.push(controller);

  // clangd is started when the first notebook opens.
  let clangd: ClangdClient | undefined;
  let clangdUnavailable = false;
  const getClangd = (): ClangdClient | undefined => {
    if (clangd || clangdUnavailable) {
      return clangd;
    }
    const configured = vscode.workspace.getConfiguration('neptune').get<string>('clangdPath', '');
    const clangdPath = findClangd(configured);
    if (!clangdPath) {
      clangdUnavailable = true;
      void vscode.window.showWarningMessage(
        "Neptune couldn't find clangd, so autocomplete is off. Install Xcode, or set `neptune.clangdPath`.",
      );
      return undefined;
    }
    clangd = new ClangdClient(clangdPath, findSdkPath());
    return clangd;
  };
  context.subscriptions.push({ dispose: () => clangd?.dispose() });

  const completion = new NeptuneCompletionProvider(getClangd);
  const warmUp = (notebook: vscode.NotebookDocument) => {
    if (notebook.notebookType === 'neptune-notebook') {
      completion.warmUp(notebook).catch(() => undefined);
    }
  };
  vscode.workspace.notebookDocuments.forEach(warmUp);
  context.subscriptions.push(
    vscode.workspace.onDidOpenNotebookDocument(warmUp),
    vscode.languages.registerCompletionItemProvider(
      [
        { notebookType: 'neptune-notebook', language: 'cpp' },
        { notebookType: 'neptune-notebook', language: 'neptune-matrix' },
      ],
      completion,
      '.',
      ':',
      '>',
      '@',
    ),
  );

  context.subscriptions.push(
    vscode.commands.registerCommand('neptune.restartKernel', () => {
      const notebook = vscode.window.activeNotebookEditor?.notebook;
      if (notebook?.notebookType === 'neptune-notebook') {
        controller.restartKernel(notebook);
      }
    }),
    vscode.commands.registerCommand('neptune.newNotebook', async () => {
      const notebook = await vscode.workspace.openNotebookDocument(
        'neptune-notebook',
        new vscode.NotebookData([newCodeCell()]),
      );
      await vscode.window.showNotebookDocument(notebook);
    }),
  );
}

export function deactivate(): void {}
