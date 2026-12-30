// Talks to one neptune-kernel process over its newline-delimited JSON protocol
// (see kernel/src/main.cpp). Deliberately free of any `vscode` import so it
// can be exercised directly from plain Node against the real kernel binary.

import { ChildProcessWithoutNullStreams, spawn } from 'child_process';

export type KernelLanguage = 'cpp' | 'matrix';

export interface KernelOutput {
  kind: 'stdout' | 'stderr' | 'error' | 'result';
  text: string;
}

/** In microseconds. A cell that didn't compile has no `runUs`. */
export interface CellTiming {
  compileUs: number;
  runUs?: number;
}

export interface RunResult {
  success: boolean;
  /** Terminal outputs from the kernel's `done` message (e.g. a compile error). */
  outputs: KernelOutput[];
  /** Missing if the cell wasn't compiled, or from an older kernel. */
  timing?: CellTiming;
}

export type OutputHandler = (text: string, isStderr: boolean) => void;

interface PendingRun {
  onOutput: OutputHandler;
  resolve: (result: RunResult) => void;
  reject: (error: Error) => void;
}

export class KernelSession {
  private process: ChildProcessWithoutNullStreams | undefined;
  private incoming = '';
  private readonly pending = new Map<string, PendingRun>();
  // The kernel handles one request at a time; chaining here keeps "Run All"
  // and overlapping run requests in the order they were issued.
  private queue: Promise<unknown> = Promise.resolve();
  private nextRequestId = 0;

  constructor(private readonly kernelPath: string) {}

  run(language: KernelLanguage, source: string, onOutput: OutputHandler): Promise<RunResult> {
    const job = this.queue.then(() => this.runNow(language, source, onOutput));
    this.queue = job.catch(() => undefined);
    return job;
  }

  /** Kills the kernel process, discarding all session state. The next run starts a fresh one. */
  restart(): void {
    const process = this.process;
    this.process = undefined;
    this.incoming = '';
    process?.kill('SIGTERM');
    this.failAll('The kernel was restarted.');
  }

  dispose(): void {
    this.restart();
  }

  private runNow(language: KernelLanguage, source: string, onOutput: OutputHandler): Promise<RunResult> {
    return new Promise((resolve, reject) => {
      let process: ChildProcessWithoutNullStreams;
      try {
        process = this.ensureStarted();
      } catch (error) {
        reject(error instanceof Error ? error : new Error(String(error)));
        return;
      }
      const id = `req-${++this.nextRequestId}`;
      this.pending.set(id, { onOutput, resolve, reject });
      process.stdin.write(JSON.stringify({ id, language, source }) + '\n');
    });
  }

  private ensureStarted(): ChildProcessWithoutNullStreams {
    if (this.process) {
      return this.process;
    }
    const process = spawn(this.kernelPath, [], { stdio: 'pipe' });
    process.stdout.setEncoding('utf8');
    process.stdout.on('data', (chunk: string) => this.handleData(chunk));
    // The kernel's own stderr is diagnostics for us, not cell output.
    process.stderr.on('data', () => undefined);
    process.on('error', (error) => {
      if (this.process === process) {
        this.process = undefined;
        this.failAll(`Couldn't start the Neptune kernel at ${this.kernelPath}: ${error.message}`);
      }
    });
    process.on('exit', (code, signal) => {
      if (this.process === process) {
        this.process = undefined;
        this.failAll(`The kernel process exited unexpectedly (${signal ?? `code ${code}`}). Run the cell again to start a new one.`);
      }
    });
    this.process = process;
    return process;
  }

  private handleData(chunk: string): void {
    this.incoming += chunk;
    let newline: number;
    while ((newline = this.incoming.indexOf('\n')) !== -1) {
      const line = this.incoming.slice(0, newline);
      this.incoming = this.incoming.slice(newline + 1);
      if (line.length > 0) {
        this.handleLine(line);
      }
    }
  }

  private handleLine(line: string): void {
    let message: { type?: string; id?: string; text?: string; stderr?: boolean; success?: boolean; outputs?: KernelOutput[]; compileUs?: number; runUs?: number };
    try {
      message = JSON.parse(line);
    } catch {
      return;
    }
    const run = message.id ? this.pending.get(message.id) : undefined;
    if (!run) {
      return;
    }
    if (message.type === 'output') {
      run.onOutput(message.text ?? '', message.stderr === true);
    } else if (message.type === 'done') {
      this.pending.delete(message.id!);
      const { compileUs, runUs } = message;
      const timing = compileUs === undefined ? undefined : { compileUs, runUs };
      run.resolve({ success: message.success === true, outputs: message.outputs ?? [], timing });
    }
  }

  private failAll(reason: string): void {
    const runs = [...this.pending.values()];
    this.pending.clear();
    for (const run of runs) {
      run.reject(new Error(reason));
    }
  }
}
