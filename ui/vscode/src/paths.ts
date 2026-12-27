// Locating the tools the extension drives. Settings win; otherwise fall back
// to where a normal install puts them.

import { execFileSync } from 'child_process';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';

/** The installed kernel (see kernel/README.md); the Mac app looks in the same places. */
export function findKernel(configured: string): string | undefined {
  const candidates = [
    configured,
    process.env.NEPTUNE_KERNEL ?? '',
    path.join(os.homedir(), '.neptune/bin/neptune-kernel'),
    '/opt/homebrew/bin/neptune-kernel',
    '/usr/local/bin/neptune-kernel',
  ];
  return candidates.find((candidate) => candidate && isExecutable(candidate));
}

export function findClangd(configured: string): string | undefined {
  if (configured) {
    return configured;
  }
  // Xcode's clangd pairs with the Apple SDK headers it ships next to.
  return execOrUndefined('xcrun', ['--find', 'clangd']);
}

export function findSdkPath(): string | undefined {
  return execOrUndefined('xcrun', ['--show-sdk-path']);
}

function execOrUndefined(command: string, args: string[]): string | undefined {
  try {
    const output = execFileSync(command, args, { encoding: 'utf8' }).trim();
    return output.length > 0 ? output : undefined;
  } catch {
    return undefined;
  }
}

function isExecutable(file: string): boolean {
  try {
    fs.accessSync(file, fs.constants.X_OK);
    return fs.statSync(file).isFile();
  } catch {
    return false;
  }
}
