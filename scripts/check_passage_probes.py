"""Compare paired 1080p Lit frames of Main, with the same GI cache and camera.

See OFFLINE_LIGHTING.md for both camera positions and the four commands.
A functioning chrome sphere is the positive control. A black or unprobed
frame must not be able to pass the checks for the dark passage.
"""

import argparse
from pathlib import Path
from statistics import mean

from check_spot_fog import read_bmp


def check(plain, lit, regions):
    # Use green to avoid the colour shift on the two fogged walls.
    ref = read_bmp(plain)[1::3]
    frame = read_bmp(lit)[1::3]
    passed = True
    for name, x, y, width, height, chrome in regions:
        diff = sorted(abs(frame[k] - ref[k])
                      for row in range(y, y + height)
                      for k in range((1079 - row) * 1920 + x, (1079 - row) * 1920 + x + width)
                      if chrome or ref[k] < 12)
        if len(diff) < width * height // 2:
            raise ValueError(f"{name} is outside the expected dark region. Check camera and scene.")
        # Ignore individual dither pixels but retain narrow clusters of bright pixels.
        p99 = diff[int(.99 * (len(diff) - 1))]
        ok = (p99 >= 32 and mean(diff) >= 4) if chrome else (p99 <= 10 and mean(diff) <= 2)
        print(f"{'PASS' if ok else 'FAIL'} {name}, mean change {mean(diff):.2f}, p99 {p99} / 255")
        passed = passed and ok
    return passed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("outside_plain", "outside_lit", "inside_plain", "inside_lit"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    try:
        outside = check(args.outside_plain, args.outside_lit, [
            ("floor", 650, 707, 238, 72, False),
            ("outer bend", 959, 552, 150, 132, False),
            ("chrome control", 913, 438, 40, 52, True),
        ])
        inside = check(args.inside_plain, args.inside_lit, [
            ("inner bend", 221, 197, 560, 630, False),
            ("ceiling", 685, 180, 250, 180, False),
        ])
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return 0 if outside and inside else 1


if __name__ == "__main__":
    raise SystemExit(main())
