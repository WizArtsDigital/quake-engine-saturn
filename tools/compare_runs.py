"""Compares the output of two engine runs number by number.

Use it to check a fixed-point build against the float reference build:

    quake_host -frames 120 -dump > float.txt     (float reference build)
    quake_host -frames 120 -dump > fixed.txt     (fixed-point build)
    python compare_runs.py float.txt fixed.txt

Lines are matched in order. The words must be the same. The numbers may
differ by up to the tolerance (default 0.05 units), because the script prints
positions to one decimal and a value sitting right on a rounding edge can
print either way.
"""
import re
import sys

KEEP = re.compile(r"crate|ball|slider|heartbeat|final|Ran ")
NUMBER = re.compile(r"-?\d+\.\d+|-?\d+")


def load(path):
    with open(path, errors="replace") as f:
        return [line.rstrip("\n") for line in f if KEEP.search(line)]


def main():
    a_path, b_path = sys.argv[1], sys.argv[2]
    tolerance = float(sys.argv[3]) if len(sys.argv) > 3 else 0.05
    a, b = load(a_path), load(b_path)
    if len(a) != len(b):
        print("DIFFERENT: %d lines against %d lines" % (len(a), len(b)))
        return 1
    worst = 0.0
    worst_line = ""
    text_differs = 0
    exact = 0
    for la, lb in zip(a, b):
        if la == lb:
            exact += 1
            continue
        if NUMBER.sub("#", la) != NUMBER.sub("#", lb):
            text_differs += 1
            print("TEXT DIFFERS:\n  %s\n  %s" % (la, lb))
            continue
        for na, nb in zip(NUMBER.findall(la), NUMBER.findall(lb)):
            gap = abs(float(na) - float(nb))
            if gap > worst:
                worst = gap
                worst_line = "  %s\n  %s" % (la, lb)
    print("%d lines, %d identical, largest number gap %.3f" % (len(a), exact, worst))
    if worst_line:
        print("largest gap is on:\n" + worst_line)
    if text_differs or worst > tolerance:
        print("FAIL (tolerance %.3f)" % tolerance)
        return 1
    print("PASS (tolerance %.3f)" % tolerance)
    return 0


if __name__ == "__main__":
    sys.exit(main())
