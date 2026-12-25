// Per-OS default for the data folder (recordings in ./captures, settings.json).
// ORCSDR_DATA_DIR overrides it; the Pi's unit file keeps ~/orcsdr.
//   Windows  %LOCALAPPDATA%\OrcSDR
//   macOS    ~/Library/Application Support/OrcSDR
//   Linux    $XDG_DATA_HOME/orcsdr, else ~/.local/share/orcsdr

import os from 'node:os';
import path from 'node:path';

export function defaultDataDir(
  platform: NodeJS.Platform = process.platform,
  env: NodeJS.ProcessEnv = process.env,
  home: string = os.homedir(),
): string {
  if (platform === 'win32') {
    const base = env.LOCALAPPDATA ?? path.win32.join(home, 'AppData', 'Local');
    return path.win32.join(base, 'OrcSDR');
  }
  if (platform === 'darwin') return path.posix.join(home, 'Library', 'Application Support', 'OrcSDR');
  const xdg = env.XDG_DATA_HOME;
  return path.posix.join(xdg && xdg.startsWith('/') ? xdg : path.posix.join(home, '.local', 'share'), 'orcsdr');
}
