#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The same set merged twice in the same format is refused, anything else is merged.

usage: repeat_e2e.py CARD_SIM WORK SET_A SET_B
CARD_SIM: card_sim built with HARNESS_CARD_ONLY=1. SET_A, SET_B: directories with the four
NEFs of two different series. Both get the same file names, as after a numbering restart.
"""
import concurrent.futures
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys

EXISTS = 0x114
EXT = {"tif": "TIF", "nefx": "NEFX", "jpeg": "JPG", "dng": "DNG", "fast": "DNG", "adaptive": "DNG"}
sim, work, *sets = [pathlib.Path(a).resolve() for a in sys.argv[1:5]]
sets = [sorted(s.glob("*.NEF"))[:4] for s in sets]


def originals(card, files):
    dcim = card / "B/DCIM/100NZ7_2"
    for old in dcim.glob("*.NEF"):
        old.unlink()
    for i, path in enumerate(files, 2):
        (dcim / f"DSC_{i:04d}.NEF").symlink_to(path)


def make(card):
    shutil.rmtree(card, ignore_errors=True)
    for name in ("B/DCIM/100NZ7_2", "B/Synthesis", "B/EXTENSIONS"):
        (card / name).mkdir(parents=True)


def files(card):
    return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in (card / "B/Synthesis").iterdir()}


def merge(card, fmt):
    env = dict(os.environ, HARNESS_POOL_FREE="22000000", HARNESS_POOL1_FREE="22233024")
    out = subprocess.run([sim, fmt, "4", card], env=env, capture_output=True, text=True)
    status = re.search(r"^status=(\S+) .*open_handles=0", out.stdout, re.M)
    assert out.returncode == 0 and status, (fmt, out.stdout, out.stderr[-500:])
    return int(status[1], 0)


def moved(card, fmt):
    """Found as well after the DNG became a photo in DCIM (adopt.c), behind other DNG files."""
    make(card)
    originals(card, sets[0])
    dcim = card / "B/DCIM/100NZ7_2"
    for i in range(3000, 3040):
        (dcim / f"DSC_{i:04d}.DNG").write_bytes(b"II*\0" + bytes(3000))
    assert merge(card, fmt) == 0
    env = dict(os.environ, HARNESS_DNG="1", HARNESS_POOL_FREE="48000000", HARNESS_POOL1_FREE="22233024")
    out = subprocess.run([sim, "import", card], env=env, capture_output=True, text=True)
    assert "adopted=1 " in out.stdout and not files(card), out.stdout + out.stderr[-500:]
    assert merge(card, fmt) == EXISTS and not files(card), "repeated after the move"
    originals(card, sets[1])
    assert merge(card, fmt) == 0, "another series after the move"


def check(fmt):
    card = work / fmt
    ext = EXT[fmt]
    make(card)
    originals(card, sets[0])
    assert merge(card, fmt) == 0
    first = files(card)
    assert list(first) == [f"PS000002.{ext}"], first
    assert merge(card, fmt) == EXISTS and files(card) == first, "repeated"

    originals(card, sets[1])
    assert merge(card, fmt) == 0, "another series with the same number"
    both = files(card)
    assert set(both) == {f"PS000002.{ext}", f"PS010002.{ext}"} and first.items() <= both.items()
    assert merge(card, fmt) == EXISTS and files(card) == both, "found after another file"

    # A gap before the match, then a damaged file under the right name.
    (card / f"B/Synthesis/PS000002.{ext}").unlink()
    assert merge(card, fmt) == EXISTS, "found after a gap"
    with open(card / f"B/Synthesis/PS010002.{ext}", "r+b") as f:
        f.truncate(100000)
    assert merge(card, fmt) == 0, "a damaged file does not count"
    if fmt == "fast":
        (card / f"B/Synthesis/PS010002.{ext}").unlink()
        for other in ("adaptive", "dng"):
            assert merge(card, other) == 0, "another DNG method"
            assert merge(card, other) == EXISTS
    if ext == "DNG":
        moved(card, fmt)
    shutil.rmtree(card)
    return fmt


with concurrent.futures.ThreadPoolExecutor(3) as pool:
    for done in pool.map(check, EXT):
        print("ok", done)
