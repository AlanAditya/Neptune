// The notebook controller: runs cells by handing them to a neptune-kernel
// process, one kernel per open notebook (matching the native app's one
// kernel per window).

import * as vscode from 'vscode';
import { CellTiming, KernelSession } from './kernelSession';
import { findKernel } from './paths';
import { toCellOutput, VSCODE_TO_LANGUAGE } from './serializer';
import { CellTimings } from './timing';

interface NotebookKernel {
  session: KernelSession;
  executionCount: number;
}

export class NeptuneController implements vscode.Disposable {
  private readonly controller: vscode.NotebookController;
  private readonly kernels = new Map<string, NotebookKernel>();
  private readonly timings = new CellTimings();
  private readonly disposables: vscode.Disposable[] = [];

  constructor() {
    this.controller = vscode.notebooks.createNotebookController(
      'neptune-kernel',
      'neptune-notebook',
      'Neptune (C++ / Matrix)',
    );
    this.controller.supportedLanguages = Object.keys(VSCODE_TO_LANGUAGE);
    this.controller.supportsExecutionOrder = true;
    this.controller.description = 'Cells are compiled and stay loaded in one live process';
    this.controller.executeHandler = (cells, notebook) => this.executeCells(cells, notebook);
    // There's no way to pause code already running in the kernel, so
    // interrupting means killing it (same as the native app's Restart Kernel).
    this.controller.interruptHandler = (notebook) => this.restartKernel(notebook);

    // Without this VS Code asks you to pick a kernel for every new notebook,
    // even though this is the only one that can run them.
    const preferForNeptune = (notebook: vscode.NotebookDocument) => {
      if (notebook.notebookType === 'neptune-notebook') {
        this.controller.updateNotebookAffinity(notebook, vscode.NotebookControllerAffinity.Preferred);
      }
    };
    vscode.workspace.notebookDocuments.forEach(preferForNeptune);

    this.disposables.push(
      this.timings,
      vscode.workspace.onDidOpenNotebookDocument(preferForNeptune),
      vscode.workspace.onDidCloseNotebookDocument((notebook) => {
        const key = notebook.uri.toString();
        this.kernels.get(key)?.session.dispose();
        this.kernels.delete(key);
      }),
    );
  }

  restartKernel(notebook: vscode.NotebookDocument): void {
    const kernel = this.kernels.get(notebook.uri.toString());
    if (kernel) {
      kernel.session.restart();
      kernel.executionCount = 0;
    }
  }

  dispose(): void {
    for (const kernel of this.kernels.values()) {
      kernel.session.dispose();
    }
    this.kernels.clear();
    this.disposables.forEach((disposable) => disposable.dispose());
    this.controller.dispose();
  }

  private async executeCells(cells: vscode.NotebookCell[], notebook: vscode.NotebookDocument): Promise<void> {
    const kernel = this.kernelFor(notebook);
    if (!kernel) {
      return;
    }
    for (const cell of cells) {
      await this.executeCell(cell, kernel);
    }
  }

  private async executeCell(cell: vscode.NotebookCell, kernel: NotebookKernel): Promise<void> {
    const execution = this.controller.createNotebookCellExecution(cell);
    execution.executionOrder = ++kernel.executionCount;
    execution.start(Date.now());
    this.timings.set(cell, undefined);
    await execution.clearOutput();

    const language = VSCODE_TO_LANGUAGE[cell.document.languageId] ?? 'cpp';
    let success = false;
    let timing: CellTiming | undefined;
    // Streamed chunks are appended as they arrive; collected so the execution
    // isn't ended while one is still in flight.
    const streamed: Thenable<void>[] = [];
    try {
      const result = await kernel.session.run(language, cell.document.getText(), (text, isStderr) => {
        streamed.push(execution.appendOutput(toCellOutput(isStderr ? 'stderr' : 'stdout', text)));
      });
      await Promise.all(streamed);
      for (const output of result.outputs) {
        await execution.appendOutput(toCellOutput(output.kind, output.text));
      }
      success = result.success;
      timing = result.timing;
    } catch (error) {
      await Promise.all(streamed);
      const message = error instanceof Error ? error.message : String(error);
      await execution.appendOutput(toCellOutput('error', message));
    }
    // Without an end time VS Code shows no total, which would hide that most of it is compiling.
    execution.end(success, timing ? undefined : Date.now());
    this.timings.set(cell, timing);
  }

  private kernelFor(notebook: vscode.NotebookDocument): NotebookKernel | undefined {
    const key = notebook.uri.toString();
    const existing = this.kernels.get(key);
    if (existing) {
      return existing;
    }
    const configured = vscode.workspace.getConfiguration('neptune').get<string>('kernelPath', '');
    const kernelPath = findKernel(configured);
    if (!kernelPath) {
      void vscode.window.showErrorMessage(
        "Couldn't find the Neptune kernel. Install it from the project's kernel folder, or set `neptune.kernelPath`.",
      );
      return undefined;
    }
    const kernel: NotebookKernel = { session: new KernelSession(kernelPath), executionCount: 0 };
    this.kernels.set(key, kernel);
    return kernel;
  }
}
