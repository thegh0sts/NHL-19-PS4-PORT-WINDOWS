#!/usr/bin/env python3
"""Launcher updates from the GitHub releases of this port (NHL19.exe runs it with the bundled Python).

  self_update.py check <version>
      Asks GitHub for the newest release (pre-releases, such as the Linux test builds, are not
      "latest") and prints key=value lines for the launcher:
          latest=v0.3.3   newer=1   page=<release page>
      or error=<why>. Exit code 0 either way when GitHub answered; 1 when it could not be asked.
  self_update.py apply <install folder> <launcher pid> <launcher exe>
      Downloads the Windows zip of the newest release, checks its sha256 (the digest GitHub keeps
      for the asset, or the .sha256 file published beside it; neither: no update), extracts it to
      %TEMP%\\NHL19Native-update, and starts a small detached batch file that waits for the
      launcher to close, copies the new files over the install folder (robocopy /E: nothing else
      there is deleted) and starts the launcher again. Settings, saves and the shader cache live in
      %LOCALAPPDATA%\\NHL19Native (or BB_DATA_DIR) and are not touched.

Only the port's own release zip is downloaded; no game files are part of it.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

REPOSITORY = 'thegh0sts/NHL-19-PS4-PORT-WINDOWS'
API = f'https://api.github.com/repos/{REPOSITORY}/releases/latest'
ASSET = 'NHL19Native-windows-x86_64.zip'
PRODUCT = 'NHL19Native'  # the zip's top folder
TIMEOUT = 20


def parse_version(text):
    """'v0.3.2' -> ((0, 3, 2), True). The second value says whether it is a release build: a
    git describe of a later commit ('v0.3.2-4-gabc1234') or a '-dirty' build is not."""
    m = re.match(r'^v?(\d+)\.(\d+)\.(\d+)(.*)$', (text or '').strip())
    if not m:
        return None, False
    rest = m.group(4)
    release = not re.search(r'-\d+-g[0-9a-f]+|dirty', rest)
    return (int(m.group(1)), int(m.group(2)), int(m.group(3))), release


def is_newer(latest, current):
    a, _ = parse_version(latest)
    b, _ = parse_version(current)
    return a is not None and (b is None or a > b)


def request(url, accept='application/vnd.github+json'):
    r = urllib.request.Request(url, headers={'Accept': accept, 'User-Agent': 'NHL19Native-launcher'})
    return urllib.request.urlopen(r, timeout=TIMEOUT)


def latest_release():
    with request(API) as r:
        return json.load(r)


def pick_asset(release):
    """The zip's download URL and where its sha256 comes from: ('digest', hex) or ('file', url)."""
    assets = {a.get('name'): a for a in release.get('assets') or []}
    zip_asset = assets.get(ASSET)
    if not zip_asset:
        raise LookupError(f'the release has no {ASSET}')
    digest = zip_asset.get('digest') or ''
    if digest.startswith('sha256:') and re.fullmatch(r'[0-9a-f]{64}', digest[7:]):
        return zip_asset['browser_download_url'], ('digest', digest[7:])
    side = assets.get(ASSET + '.sha256')
    if side:
        return zip_asset['browser_download_url'], ('file', side['browser_download_url'])
    raise LookupError(f'the release has no sha256 for {ASSET}')


def sha256_text(text):
    """The hash in a sha256sum line ('<hex>  <name>')."""
    m = re.match(r'\s*([0-9a-fA-F]{64})\b', text)
    if not m:
        raise ValueError('the .sha256 file has no hash')
    return m.group(1).lower()


def download(url, path, report=print):
    h = hashlib.sha256()
    with request(url, 'application/octet-stream') as r, open(path, 'wb') as out:
        total = int(r.headers.get('Content-Length') or 0)
        done, shown = 0, -1
        while True:
            chunk = r.read(1 << 20)
            if not chunk:
                break
            out.write(chunk)
            h.update(chunk)
            done += len(chunk)
            if total:
                pct = done * 100 // total
                if pct // 10 != shown:
                    shown = pct // 10
                    report(f'self_update: downloaded {pct}% of {total // (1 << 20)} MB')
    return h.hexdigest()


def extract(archive, target):
    """Extracts the zip into target and returns its NHL19Native folder. Members that would land
    outside target are refused."""
    target = Path(target).resolve()
    with zipfile.ZipFile(archive) as z:
        for member in z.infolist():
            dest = (target / member.filename).resolve()
            if dest != target and target not in dest.parents:
                raise ValueError(f'unsafe zip member {member.filename}')
        z.extractall(target)
    folder = target / PRODUCT
    if not (folder / 'bin').is_dir():
        raise ValueError(f'the zip has no {PRODUCT}\\bin folder')
    return folder


def batch_text(source, install, pid, exe, log):
    """The batch file that swaps the files once the launcher has closed."""
    return '\r\n'.join([
        '@echo off',
        'chcp 65001 >nul',
        'setlocal',
        f'echo Updating "{install}" from "{source}" >> "{log}"',
        f'powershell -NoProfile -NonInteractive -Command "Wait-Process -Id {int(pid)} -Timeout 120 -ErrorAction SilentlyContinue" >nul 2>&1',
        'ping -n 2 127.0.0.1 >nul',
        f'robocopy "{source}" "{install}" /E /R:5 /W:1 /NP /NFL /NDL >> "{log}"',
        f'if errorlevel 8 (echo robocopy failed: the old files may be partly replaced >> "{log}") else (echo done >> "{log}")',
        f'start "" "{exe}"',
        '',
    ])


def apply(install, pid, exe, report=print):
    release = latest_release()
    tag = release.get('tag_name', '?')
    url, (kind, value) = pick_asset(release)
    work = Path(tempfile.gettempdir()) / 'NHL19Native-update'
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    archive = work / ASSET
    report(f'self_update: downloading {tag} ({url})')
    got = download(url, archive, report)
    want = value
    if kind == 'file':
        with request(value, 'application/octet-stream') as r:
            want = sha256_text(r.read(4096).decode('ascii', 'replace'))
    if got != want:
        raise ValueError(f'the download does not match its sha256 ({got} != {want})')
    report(f'self_update: sha256 ok ({got})')
    source = extract(archive, work / 'files')
    archive.unlink()
    log = work / 'update.log'
    script = work / 'update.cmd'
    script.write_text(batch_text(source, install, pid, exe, log), encoding='utf-8')  # chcp 65001: any path
    flags = 0
    if os.name == 'nt':
        flags = subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW
    subprocess.Popen(['cmd.exe', '/d', '/c', str(script)], creationflags=flags, close_fds=True,
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    report(f'self_update: {tag} is ready; the launcher closes and starts again (log: {log})')
    return 0


def check(current):
    try:
        release = latest_release()
    except Exception as e:  # no network, rate limit, proxy
        print(f'error={type(e).__name__}: {e}'.replace('\n', ' '))
        return 1
    tag = release.get('tag_name') or ''
    print(f'latest={tag}')
    print(f'newer={1 if is_newer(tag, current) else 0}')
    print(f"page={release.get('html_url') or f'https://github.com/{REPOSITORY}/releases/latest'}")
    return 0


def main(argv):
    if len(argv) == 3 and argv[1] == 'check':
        return check(argv[2])
    if len(argv) == 5 and argv[1] == 'apply':
        try:
            return apply(argv[2], argv[3], argv[4])
        except Exception as e:
            print(f'self_update: the update failed, nothing was changed: {type(e).__name__}: {e}')
            return 1
    print(__doc__.strip(), file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv))
