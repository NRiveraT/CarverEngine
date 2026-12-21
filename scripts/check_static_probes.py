"""Read 1080p static GI captures. Compare identical cameras across a 2 cm wall."""

import argparse
from pathlib import Path

from check_spot_fog import read_bmp


def measure(path):
    data = read_bmp(path)
    # The bottom third contains the divider, both corners and the floor.
    # Count missing support separately. A black or unsupported pair fails.
    band = data[:len(data) // 3]
    lit = sum(value > 8 for value in band[1::3])
    missing = sum(r > 220 and b > 220 and g < 20
                  for b, g, r in zip(data[0::3], data[1::3], data[2::3]))
    return lit / (len(band) // 3), missing / (len(data) // 3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dark", type=Path)
    parser.add_argument("bright", type=Path)
    args = parser.parse_args()
    dark, missing_dark = measure(args.dark)
    bright, missing_bright = measure(args.bright)
    print(f"{args.dark.stem} above 8/255 in lower third {dark:.4%} dark, "
          f"{bright:.4%} lit. Unsupported {missing_dark:.4%}, {missing_bright:.4%}.")
    return int(dark >= .01 or bright < .5 or max(missing_dark, missing_bright) >= .01)


if __name__ == "__main__":
    raise SystemExit(main())
