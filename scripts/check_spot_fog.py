"""Check the side-on spotlight in two 1920x1080 Lit captures of Test.

From the repository root, use the Test35S copy of Test with its matching
.lighting and .lighttiles caches. Use the saved 75 degree FOV and 8 fog
steps. --tile-check 1 restores the bake in Lit and --tile-clusters checks
that GPU clusters and Hi-Z are active. Capture both views with the same build.

build/Release/bin/CarverEngine.exe build/Release/LightingChecks/Test35S.scene.json --offscreen --hide-ui --tile-clusters --frames 40 --tile-check 1 --camera "-6,0.88,-27.05,86,-3" --carver-debug nooverlay --screenshot build/Release/far.bmp
build/Release/bin/CarverEngine.exe build/Release/LightingChecks/Test35S.scene.json --offscreen --hide-ui --tile-clusters --frames 40 --tile-check 1 --camera "-11.3,0.82,-27.15,90,-3" --carver-debug nooverlay --screenshot build/Release/near.bmp

python scripts/check_spot_fog.py build/Release/far.bmp build/Release/near.bmp

This script reads only the two BMPs. Exit 0 means both checks passed,
1 means a visual regression, and 2 means invalid input.
"""

import argparse
from pathlib import Path
from statistics import mean, median
import struct


def read_bmp(path):
    # The engine writes bottom-up, uncompressed BGR24 with no row padding at 1080p.
    with path.open("rb") as image:
        header = image.read(54)
        if (len(header) != 54 or header[:2] != b"BM"
                or struct.unpack_from("<IIiiHHI", header, 10) != (54, 40, 1920, 1080, 1, 24, 0)):
            raise ValueError(f"{path} must be a 1920x1080 BGR24 engine capture")
        size = 1920 * 1080 * 3
        data = image.read(size)
        if len(data) != size:
            raise ValueError(f"{path} has incomplete pixel data")
        return data


def check(path, x0, rows, baseline_mean):
    data = read_bmp(path)

    # Blue separates the white shaft from the green floor. A 29x5 median
    # rejects thin debug lines. Coordinates start at the upper left.
    def profile(x):
        return [median(data[3 * ((1079 - y - j) * 1920 + i)]
                       for j in range(-2, 3) for i in range(x, x + 29)) for y in rows]

    beam = profile(x0)
    level = mean(beam)
    contrast = level - mean(profile(680))  # background strip left of the beam
    # A smooth, single peak rises and falls just once. Measure any extra
    # variation and the deepest dip between two brighter sections.
    variation = sum(abs(a - b) for a, b in zip(beam, beam[1:]))
    excess = variation - (max(beam) - beam[0]) - (max(beam) - beam[-1])
    dip = max(min(max(beam[:i]), max(beam[i + 1:])) - beam[i] for i in range(1, len(beam) - 1))
    # The original sliced beams had excess 326/768 and dips 94/138.
    # Allow small ripples and preserve at least 80% of the original mean.
    passed = excess <= 80 and dip <= 24 and level >= 0.8 * baseline_mean and contrast >= 32
    print(f"{'PASS' if passed else 'FAIL'} {path}  excess {excess} (max 80)  dip {dip} (max 24)  "
          f"mean {level:.1f} (min {0.8 * baseline_mean:.1f})  contrast {contrast:.1f} (min 32)")
    return passed


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("far", type=Path)
    parser.add_argument("near", type=Path)
    args = parser.parse_args()
    try:
        far = check(args.far, 860, range(545, 601), 80.4)
        near = check(args.near, 785, range(549, 678), 123.4)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return 0 if far and near else 1


if __name__ == "__main__":
    raise SystemExit(main())
