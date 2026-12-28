"""Prepares a separate Blender profile for the character scripts. Run it once per computer:

  python -I setup.py

Options:
  --profile FOLDER   where the profile goes (default: %LOCALAPPDATA%/CarverEngine/blender)
  --from FOLDER      take the files from this folder, or one level below it, instead of downloading them
  --blender PATH     blender.exe to use (default: the newest in C:/Program Files/Blender Foundation)

Your own Blender settings are not touched. Everything goes into the profile folder, so deleting that folder undoes the
setup. Running this again is safe: finished steps are skipped.
"""
import argparse
import contextlib
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import ssl
import subprocess
import sys
from typing import Callable, NamedTuple
import urllib.request
import zipfile

BLENDER_HOME = Path('C:/Program Files/Blender Foundation')
OLDEST_BLENDER = (4, 2)  # the oldest version that MPFB 2.0.18 accepts
RECORD = 'character_setup.json'  # marks a profile as ours and lists its finished steps
ADDON = 'extensions/user_default/mpfb'
ASSETS = 'extensions/.user/user_default/mpfb/data'


class Refuse(Exception):
    """A problem the user can act on. It is shown as one line, without a traceback."""


def say(text):
    print(text, flush=True)


def run_script(main):
    """Runs a script's main function. A refusal becomes one line of text and exit code 1."""
    sys.stdout.reconfigure(errors='replace')
    try:
        main()
    except (Refuse, OSError) as problem:
        say(f'REFUSED: {problem}')
        sys.exit(1)
    except KeyboardInterrupt:
        say('Stopped. Run the same command again to continue.')
        sys.exit(1)


# ---------------------------------------------------------------- Blender and its profile

def find_blender(wanted=None):
    """The blender.exe that was asked for, or the newest installed one that MPFB accepts."""
    if wanted:
        path = Path(wanted).resolve()
        if path.is_dir():
            path /= 'blender.exe'
        if not path.is_file():
            raise Refuse(f'No Blender at {path}')
        return path
    found = []
    for path in BLENDER_HOME.glob('Blender*/blender.exe'):
        version = tuple(int(n) for n in re.findall(r'\d+', path.parent.name)[:2])
        if version >= OLDEST_BLENDER:
            found.append((version, path))
    if not found:
        raise Refuse(f'No Blender 4.2 or newer in {BLENDER_HOME}. Install it from blender.org or pass --blender PATH')
    return max(found)[1]


def run_blender(blender, profile, *arguments):
    """Runs Blender without a window on four threads. The profile is set for that process only."""
    # Any other BLENDER_ variable could lead back to the user's own settings, so none is passed on.
    environment = {k: v for k, v in os.environ.items() if not k.upper().startswith('BLENDER_')}
    environment['BLENDER_USER_RESOURCES'] = str(profile)
    command = [str(blender), '-b', '-t', '4', *map(str, arguments)]
    try:
        return subprocess.run(command, env=environment, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=600).stdout
    except subprocess.TimeoutExpired:
        raise Refuse('Blender did not finish within 10 minutes') from None


def log_end(log, lines=12):
    return ''.join(f'\n  {line}' for line in log.strip().splitlines()[-lines:])


def profile_folder(wanted=None):
    if wanted:
        return Path(wanted).resolve()
    if not os.environ.get('LOCALAPPDATA'):
        raise Refuse('LOCALAPPDATA is not set, so there is no default profile folder. Pass --profile FOLDER')
    return Path(os.environ['LOCALAPPDATA'], 'CarverEngine', 'blender')


def read_record(profile):
    """What was finished in this profile. Empty if there is no record, or a damaged one."""
    try:
        return json.loads((profile / RECORD).read_text('utf-8'))
    except (FileNotFoundError, ValueError):
        return {}


def write_record(profile, record):
    (profile / RECORD).write_text(json.dumps(record, indent=2), 'utf-8')


def claim(profile):
    """Accepts a new, empty or earlier prepared folder. Anything else may be somebody's own Blender profile."""
    if not (profile / RECORD).is_file():
        if profile.is_dir() and any(profile.iterdir()):
            raise Refuse(f'{profile} already holds other files. Choose a new or empty folder with --profile')
        profile.mkdir(parents=True, exist_ok=True)
        write_record(profile, {})
    return read_record(profile)


# ---------------------------------------------------------------- getting the files

def problem_with(path, step):
    """Why this is not the pinned file, or None if it is."""
    size = path.stat().st_size
    if size != step.size:
        return f'{path} has {size:,} bytes, expected {step.size:,}'
    digest = hashlib.sha256()
    with path.open('rb') as data:
        while block := data.read(1 << 20):
            digest.update(block)
    if digest.hexdigest() != step.sha256:
        return f'{path} has SHA-256 {digest.hexdigest()}, expected {step.sha256}'
    return None


def find_local(step, folder):
    names = dict.fromkeys([step.name, step.url.rsplit('/', 1)[1]])
    found = [path for name in names for pattern in (name, f'*/{name}') for path in folder.glob(pattern)]
    if not found:
        raise Refuse(f'{folder} has no {step.name}. It can be downloaded from {step.url}')
    problems = []
    for path in found:
        problem = problem_with(path, step)
        if not problem:
            return path
        problems.append(problem)
    raise Refuse(problems[0])


def certificate_checks():
    """The usual checks of certificate and host name, against the root certificates of Windows.

    Python would also load the intermediate certificates that Windows has collected over the years. If one of those has
    expired, Python prefers it to the valid copy a site sends, and refuses the site. That happened with Blender's.
    """
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    for certificate, encoding, trust in ssl.enum_certificates('ROOT'):
        if encoding == 'x509_asn' and (trust is True or ssl.Purpose.SERVER_AUTH.oid in trust):
            with contextlib.suppress(ssl.SSLError):  # an unreadable certificate is simply not trusted
                context.load_verify_locations(cadata=certificate)
    return context


def download(step, folder):
    """Fetches one file. It gets its final name only after its size and checksum were found right."""
    path = folder / step.name
    if path.is_file() and not problem_with(path, step):
        return path
    folder.mkdir(exist_ok=True)
    say(f'Downloading {step.name}, {step.size / 1e6:.1f} MB, from {step.url.split("/")[2]}')
    part = folder / (step.name + '.part')
    request = urllib.request.Request(step.url, headers={'User-Agent': 'generic-client'})
    try:
        with urllib.request.urlopen(request, timeout=60, context=certificate_checks()) as reply, part.open('wb') as out:
            left = step.size + 1  # one byte more than expected is enough to notice a longer file
            while left and (block := reply.read(min(left, 1 << 20))):
                out.write(block)
                left -= len(block)
        problem = problem_with(part, step)
        if problem:
            raise Refuse(f'{step.url} no longer gives the expected file: {problem}')
        part.replace(path)
    except (OSError, http.client.HTTPException) as problem:
        raise Refuse(f'Could not download {step.url} ({problem}). You can fetch it in a browser and pass its folder '
                     'with --from') from None
    finally:
        part.unlink(missing_ok=True)
    return path


def refuse_unsafe_paths(archive):
    """Stops if an entry could end up outside the folder that the archive is unpacked into."""
    with zipfile.ZipFile(archive) as data:
        for entry in data.infolist():
            name = entry.orig_filename
            is_link = ((entry.external_attr >> 16) & 0o170000) == 0o120000
            if name.startswith('/') or '..' in name.split('/') or set(name) & set('\\:\0') or is_link:
                raise Refuse(f'{archive.name} contains an unsafe path: {name!r}')


# ---------------------------------------------------------------- the steps

def install_addon(step, archive, blender, profile):
    say('Installing the MPFB 2.0.18 add-on into the profile')
    log = run_blender(blender, profile, '--command', 'extension', 'install-file', '-r', 'user_default', '-e', archive)
    if not (profile / step.proof).is_file():
        raise Refuse(f'Blender did not install the add-on. The end of its log:{log_end(log)}')


def unpack_assets(step, archive, blender, profile):
    say('Unpacking the CC0 clothes, hair, skins, eyes and teeth into the profile')
    with zipfile.ZipFile(archive) as data:
        data.extractall(profile / ASSETS)


def copy_clip(step, clip, blender, profile):
    say(f'Copying the CC0 clip to {profile / step.proof}')
    (profile / step.proof).parent.mkdir(exist_ok=True)
    shutil.copyfile(clip, profile / step.proof)


class Step(NamedTuple):
    """One pinned file, what to do with it, and a file that the profile contains once that is done."""
    name: str
    size: int
    sha256: str
    url: str
    install: Callable
    proof: str


MESH2MOTION = 'https://raw.githubusercontent.com/Mesh2Motion/mesh2motion-app/main/static/assets/human/animations/'
STEPS = (
    Step('mpfb-2.0.18.zip', 45956992, 'c075b3e9b94b8e5556a5f03f4653602d02ea306de08126e8f55ed6dee28a2dad',
         'https://extensions.blender.org/download/'
         'sha256:c075b3e9b94b8e5556a5f03f4653602d02ea306de08126e8f55ed6dee28a2dad/add-on-mpfb-v2.0.18.zip',
         install_addon, ADDON + '/blender_manifest.toml'),
    Step('makehuman_system_assets_cc0.zip', 280737770,
         'b542127a8e25547c7c29c19f2d1d2adb9a664c80396ecd694095dbc8028a0107',
         'https://files.makehumancommunity.org/asset_packs/makehuman_system_assets/makehuman_system_assets_cc0.zip',
         unpack_assets, ASSETS + '/packs/makehuman_system_assets.json'),
    Step('walk.glb', 62692, 'c961d6dd99856f597ef6f4d986260b5636fb55e8132ff6d0a3765cd8a34aeef1',
         MESH2MOTION + 'walk.glb', copy_clip, 'clips/walk.glb'),
    Step('idle-a.glb', 61684, '87b14d162867d6448bdf4f3e854e7fbd2901bcabafcc45aa06b64590c88eec15',
         MESH2MOTION + 'idle-a.glb', copy_clip, 'clips/idle-a.glb'),
)

# Runs inside Blender. It asks MPFB itself, so it also proves that the add-on is switched on.
# These lines are licensed like the scripts that run inside Blender: GPL-3.0-or-later.
TEST = """
import importlib, sys
name = next((m for m in sys.modules if m.endswith('mpfb.services.assetservice')), None)
if name:
    assets = importlib.import_module(name).AssetService
    print('FOUND', len(assets.list_mhclo_assets('clothes')), len(assets.list_mhclo_assets('hair')),
          len(assets.list_mhmat_assets('skins')))
"""


def test(blender, profile):
    say('Testing: starting Blender and asking MPFB for its assets')
    log = run_blender(blender, profile, '--python-expr', TEST)
    found = re.search(r'^FOUND (\d+) (\d+) (\d+)', log, re.M)
    if not found or '0' in found.groups():
        raise Refuse(f'MPFB does not work in {profile}. Delete that folder and run setup.py again.{log_end(log)}')
    return 'MPFB works and finds {} garments, {} hair styles and {} skins'.format(*found.groups())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--profile', metavar='FOLDER')
    parser.add_argument('--from', dest='source', metavar='FOLDER', type=Path)
    parser.add_argument('--blender', metavar='PATH')
    options = parser.parse_args()
    if options.source and not options.source.is_dir():
        raise Refuse(f'No folder {options.source}')
    blender = find_blender(options.blender)
    say(f'Using {blender}')
    profile = profile_folder(options.profile)
    record = claim(profile)
    say(f'Preparing the profile in {profile}')

    # Every file is fetched and checked first, so a bad one stops the setup before anything is installed.
    installed = record.setdefault('installed', {})
    waiting = []
    for step in STEPS:
        if installed.get(step.name) == step.sha256 and (profile / step.proof).is_file():
            say(f'Already installed: {step.name}')
            continue
        file = find_local(step, options.source.resolve()) if options.source else download(step, profile / 'downloads')
        if file.suffix == '.zip':
            refuse_unsafe_paths(file)
        say(f'Checked {file}: size and SHA-256 are right')
        waiting.append((step, file))
    for step, file in waiting:
        step.install(step, file, blender, profile)
        installed[step.name] = step.sha256
        write_record(profile, record)

    result = test(blender, profile)
    record['blender'] = str(blender)
    write_record(profile, record)
    say(f'Ready: {result}')
    elsewhere = f' --profile "{profile}"' if options.profile else ''
    say(f'Next: python -I make.py recipes/dockhand.json out.glb{elsewhere}')


if __name__ == '__main__':
    run_script(main)
