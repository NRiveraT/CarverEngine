"""Makes one clothed and rigged character from a recipe:

  python -I make.py recipes/dockhand.json out.glb

Options:
  --sheet PICTURE.png   also render a contact sheet: front, side, face and a bent pose
  --profile FOLDER      the profile that setup.py prepared (default: the same default as there)
  --blender PATH        blender.exe to use (default: the one setup.py used)

Writes out.glb, and out.json with the details. A recipe that cannot be built ends with one line of text and exit code 1.
"""
import argparse
import json
from pathlib import Path
import sys
import time

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True  # keeps __pycache__ out of the project
sys.path.insert(0, str(HERE))  # python -I leaves out the script's own folder
from setup import ADDON, Refuse, find_blender, log_end, profile_folder, read_record, run_blender, run_script, say


def run_inside_blender(blender, profile, script, *arguments, success):
    """Runs one of the scripts in this folder. It worked if a line of its output starts with the word `success`."""
    log = run_blender(blender, profile, '--python-exit-code', '1', '-P', HERE / script, '--', *arguments)
    lines = log.splitlines()
    for line in lines:
        if line.startswith('REFUSED: '):
            raise Refuse(line[len('REFUSED: '):])
    if not any(line.startswith(success) for line in lines):
        raise Refuse(f'{script} stopped without a result. The end of its log:{log_end(log)}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('recipe', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--sheet', type=Path, metavar='PICTURE.png')
    parser.add_argument('--profile', metavar='FOLDER')
    parser.add_argument('--blender', metavar='PATH')
    options = parser.parse_args()

    recipe, out = options.recipe.resolve(), options.out.resolve()
    sheet = options.sheet and options.sheet.resolve()
    details = out.with_suffix('.json')
    if not recipe.is_file():
        raise Refuse(f'No recipe at {recipe}')
    if out.suffix != '.glb':
        raise Refuse(f'The model name must end in .glb: {out.name}')
    if sheet and sheet.suffix != '.png':
        raise Refuse(f'The contact sheet name must end in .png: {sheet.name}')
    profile = profile_folder(options.profile)
    if not (profile / ADDON).is_dir():
        raise Refuse(f'No character profile in {profile}. Run setup.py first')
    used = read_record(profile).get('blender')
    blender = find_blender(options.blender or (used if used and Path(used).is_file() else None))

    started = time.monotonic()
    out.parent.mkdir(parents=True, exist_ok=True)
    run_inside_blender(blender, profile, 'character.py', recipe, out, success='CHARACTER ')
    info = json.loads(details.read_text('utf-8'))
    say(f'Made {info["name"]} in {time.monotonic() - started:.1f} s: {sum(info["joints"])} joints, '
        f'{info["vertices"]:,} vertices, {info["triangles"]:,} triangles, {len(info["materials"])} materials, '
        f'{len(info["textures"])} textures, {info["megabytes"]} MB')
    say(f'Model: {out}')
    say(f'Details: {details}')
    for note in info['notes']:
        say(f'Note: {note}')
    if sheet:
        sheet.parent.mkdir(parents=True, exist_ok=True)
        run_inside_blender(blender, profile, 'sheet.py', out, sheet, success='SHEET ')
        say(f'Contact sheet: {sheet}')


if __name__ == '__main__':
    run_script(main)
