// Shows how long a cell took to compile and to run, under the cell. VS Code's
// own label is one number, the sum of the two.

import * as vscode from 'vscode';
import { CellTiming } from './kernelSession';

export class CellTimings implements vscode.NotebookCellStatusBarItemProvider, vscode.Disposable {
  private readonly timings = new WeakMap<vscode.NotebookCell, CellTiming>();
  private readonly changed = new vscode.EventEmitter<void>();
  private readonly registration = vscode.notebooks.registerNotebookCellStatusBarItemProvider('neptune-notebook', this);
  readonly onDidChangeCellStatusBarItems = this.changed.event;

  set(cell: vscode.NotebookCell, timing: CellTiming | undefined): void {
    if (timing) {
      this.timings.set(cell, timing);
    } else {
      this.timings.delete(cell);
    }
    this.changed.fire();
  }

  provideCellStatusBarItems(cell: vscode.NotebookCell): vscode.NotebookCellStatusBarItem[] {
    const timing = this.timings.get(cell);
    // Clearing a cell's outputs clears its executionSummary too.
    if (!timing || cell.executionSummary?.success === undefined) {
      return [];
    }
    let text = `Compile ${format(timing.compileUs)}`;
    if (timing.runUs !== undefined) {
      text += ` · Run ${format(timing.runUs)}`;
    }
    const item = new vscode.NotebookCellStatusBarItem(text, vscode.NotebookCellStatusBarAlignment.Left);
    item.tooltip = 'Compile: building and loading the cell. Run: its own code.';
    return [item];
  }

  dispose(): void {
    this.registration.dispose();
    this.changed.dispose();
  }
}

function format(us: number): string {
  if (us < 1000) {
    return `${us} µs`;
  }
  if (us < 1e6) {
    return `${(us / 1000).toFixed(us < 1e4 ? 1 : 0)} ms`;
  }
  return us < 6e7 ? `${(us / 1e6).toFixed(2)} s` : `${Math.floor(us / 6e7)} min ${Math.floor((us % 6e7) / 1e6)} s`;
}
