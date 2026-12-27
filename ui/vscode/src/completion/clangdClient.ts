// A minimal LSP client for one private clangd process, used only to ask for
// completions on the virtual documents built by virtualDocument.ts. Free of
// `vscode` imports so it can be tested from plain Node.

import { ChildProcessWithoutNullStreams, spawn } from 'child_process';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import { pathToFileURL } from 'url';
import { createMessageConnection, MessageConnection, StreamMessageReader, StreamMessageWriter } from 'vscode-jsonrpc/node';
import { CompletionItem, CompletionList } from 'vscode-languageserver-protocol';
import { CellLanguage } from './virtualDocument';

export class ClangdClient {
  readonly workDir: string;
  private child: ChildProcessWithoutNullStreams | undefined;
  private connection: MessageConnection | undefined;
  private ready: Promise<void> | undefined;
  private readonly versions = new Map<string, number>();

  constructor(private readonly clangdPath: string, sdkPath: string | undefined) {
    this.workDir = fs.mkdtempSync(path.join(os.tmpdir(), 'neptune-clangd-'));
    this.writeCompileCommands(sdkPath);
  }

  /** Path of the (never actually written) virtual file for one notebook and language. */
  fileFor(notebookKey: string, language: CellLanguage): string {
    const folder = language === 'matrix' ? path.join(this.workDir, 'matrix') : this.workDir;
    return path.join(folder, `notebook-${notebookKey}.${language === 'cpp' ? 'cpp' : 'mm'}`);
  }

  /** Gives clangd the file's current text; it then parses and indexes the headers in the background. */
  async update(file: string, languageId: string, text: string): Promise<void> {
    await this.start();
    const connection = this.connection;
    if (!connection) {
      return;
    }
    const uri = pathToFileURL(file).toString();
    const version = (this.versions.get(uri) ?? 0) + 1;
    this.versions.set(uri, version);
    if (version === 1) {
      await connection.sendNotification('textDocument/didOpen', { textDocument: { uri, languageId, version, text } });
    } else {
      await connection.sendNotification('textDocument/didChange', {
        textDocument: { uri, version },
        contentChanges: [{ text }],
      });
    }
  }

  async complete(
    file: string,
    languageId: string,
    text: string,
    line: number,
    character: number,
  ): Promise<CompletionItem[] | CompletionList | null> {
    await this.update(file, languageId, text);
    if (!this.connection) {
      return null;
    }
    return this.connection.sendRequest('textDocument/completion', {
      textDocument: { uri: pathToFileURL(file).toString() },
      position: { line, character },
    });
  }

  dispose(): void {
    this.connection?.dispose();
    this.child?.kill();
    this.child = undefined;
    this.connection = undefined;
    this.ready = undefined;
    fs.rmSync(this.workDir, { recursive: true, force: true });
  }

  // No -fmodules in any of them: clangd completes nothing in files that import modules.
  // One template entry per language (Matrix has a folder of its own); clangd interpolates flags for every
  // other file in this directory from the closest same-language entry, so
  // each notebook's virtual file needs no entry of its own.
  private writeCompileCommands(sdkPath: string | undefined): void {
    const sysroot = sdkPath ? ['-isysroot', sdkPath] : [];
    const entries = [
      {
        directory: this.workDir,
        file: path.join(this.workDir, 'template.cpp'),
        arguments: ['/usr/bin/clang++', '-std=c++23', ...sysroot, '-x', 'c++', '-c', 'template.cpp'],
      },
    ];
    this.setStandard(this.workDir);
    const matrixFlags = matrixCompileFlags();
    if (matrixFlags) {
      const folder = path.join(this.workDir, 'matrix');
      fs.mkdirSync(folder);
      entries.push({
        directory: folder,
        file: path.join(folder, 'template.mm'),
        arguments: ['/usr/bin/clang++', ...matrixFlags, '-c', 'template.mm'],
      });
      this.setStandard(folder);
    }
    fs.writeFileSync(path.join(this.workDir, 'compile_commands.json'), JSON.stringify(entries, null, 2));
  }

  // clangd drops -std from the flags it interpolates.
  private setStandard(folder: string): void {
    fs.writeFileSync(path.join(folder, '.clangd'), `CompileFlags:\n  Add: [-std=c++23]\n`);
  }

  private start(): Promise<void> {
    if (this.ready) {
      return this.ready;
    }
    const child = spawn(
      this.clangdPath,
      [
        `--compile-commands-dir=${this.workDir}`,
        '--header-insertion=never',
        '--log=error',
        '--pch-storage=memory',
        // The default ("auto") answers with a crude identifier list until the
        // headers have been parsed, so the first completions in a notebook
        // are useless; wait for the real parse instead.
        '--completion-parse=always',
      ],
      { stdio: 'pipe' },
    );
    child.stderr.on('data', () => undefined);
    const connection = createMessageConnection(new StreamMessageReader(child.stdout), new StreamMessageWriter(child.stdin));
    // Diagnostics etc. aren't used - the virtual documents are approximations
    // and would produce misleading errors.
    connection.onNotification(() => undefined);
    connection.listen();

    const reset = () => {
      if (this.child === child) {
        this.child = undefined;
        this.connection = undefined;
        this.ready = undefined;
        this.versions.clear();
      }
    };
    child.on('exit', reset);
    child.on('error', reset);

    this.child = child;
    this.connection = connection;
    this.ready = connection
      .sendRequest('initialize', {
        processId: process.pid,
        rootUri: pathToFileURL(this.workDir).toString(),
        workspaceFolders: null,
        capabilities: {
          textDocument: {
            completion: {
              completionItem: {
                snippetSupport: true,
                documentationFormat: ['markdown', 'plaintext'],
                // Lets clangd put the bare name in `label` and the signature in
                // `labelDetails`, which VS Code shows dimmed beside it.
                labelDetailsSupport: true,
              },
            },
          },
        },
      })
      .then(() => connection.sendNotification('initialized', {}));
    return this.ready;
  }
}

/** What the kernel compiles Matrix cells with, minus modules, if environments/matrix/build.sh has been run. */
function matrixCompileFlags(): string[] | undefined {
  const environment = path.join(process.env.NEPTUNE_ENVIRONMENTS ?? path.join(os.homedir(), '.neptune/environments'), 'matrix');
  try {
    const lines = fs.readFileSync(path.join(environment, 'compile.rsp'), 'utf8').split('\n');
    const flags = lines.filter((line) => line.length > 0 && !/^-f(cxx-)?module/.test(line));
    // build.sh's copy of the headers without modules
    return flags.map((line) => line.replace(`-I${environment}/src`, `-I${environment}/clangd`).replace(/\\"/g, '"'));
  } catch {
    return undefined;
  }
}
