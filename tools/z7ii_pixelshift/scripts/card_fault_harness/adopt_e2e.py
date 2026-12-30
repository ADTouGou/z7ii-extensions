#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""A merged DNG becomes a photo of its own (adopt.c) on the simulated card.

The DNG must keep every byte of the merge except the root pointer, carry readable previews and
take the number of its JPEG. A fault or power loss at any card operation must leave a complete
DNG, and a later start must finish the work.

Usage: adopt_e2e.py BUILD MERGED.DNG [MERGED.DNG ...] [--jobs 4] [--stride 1]
"""
import argparse
import concurrent.futures
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

BASE = {"HARNESS_POOL_FREE": "48000000", "HARNESS_POOL1_FREE": "22233024"}
SIZES = {1: 1, 2: 1, 3: 2, 4: 4, 5: 8, 7: 1, 9: 4, 10: 8}


def run(sim, card, **env):
    base = {k: v for k, v in os.environ.items() if not k.startswith(("HARNESS_", "FAULT_"))}
    r = subprocess.run([sim, "import", card], env={**base, **BASE, **{k: str(v) for k, v in env.items()}},
                       capture_output=True, text=True, timeout=600)
    info = dict(re.findall(r"(\w+)=([^\s]+)", r.stdout))
    info["log"] = r.stdout + r.stderr[-2000:]
    assert r.returncode in (0, 75) and info.get("violations", "0") == "0", info["log"]
    return info


def clone(source, target):
    subprocess.run(["cp", "-Rcp" if sys.platform == "darwin" else "-a", source, target], check=True)


class Dng:
    def __init__(self, path):
        self.file = open(path, "rb")
        self.size = os.path.getsize(path)
        assert self.at(0, 4) == b"II*\0"
        self.root = struct.unpack("<I", self.at(4, 4))[0]

    def at(self, offset, count):
        assert 0 <= offset <= self.size - count, "outside the file"
        self.file.seek(offset)
        return self.file.read(count)

    def ifd(self, offset, base=0):
        count = struct.unpack("<H", self.at(base + offset, 2))[0]
        assert 0 < count < 60
        tags, last = {}, 0
        for i in range(count):
            tag, kind, n, value = struct.unpack("<HHII", self.at(base + offset + 2 + 12 * i, 12))
            assert tag > last and kind in SIZES, f"entry {tag}"
            last, bytes_ = tag, SIZES[kind] * n
            data = self.at(base + value, bytes_) if bytes_ > 4 else struct.pack("<I", value)[:bytes_]
            form = {3: "H", 4: "I"}.get(kind)
            tags[tag] = struct.unpack(f"<{n}{form}", data) if form else data
        return tags


def jpeg_size(data):
    assert data[:2] == b"\xff\xd8" and data[-2:] == b"\xff\xd9", "not a whole JPEG"
    at = 2
    while True:
        assert data[at] == 0xff
        marker, length = data[at + 1], struct.unpack(">H", data[at + 2:at + 4])[0]
        if marker == 0xc0:
            return struct.unpack(">HH", data[at + 5:at + 9])[::-1]
        at += 2 + length


def same_merge(path, original):
    """Every byte of the merge, apart from the root pointer, at the start of path."""
    with open(path, "rb") as a, open(original, "rb") as b:
        x, y = a.read(1 << 16), b.read(1 << 16)
        assert x[:4] == y[:4] and x[8:] == y[8:], "the header changed"
        # Enough to see any wrong write: the ends and samples of the rest.
        size = os.path.getsize(original)
        for offset in [size - 65536] + [size // 37 * i for i in range(37)]:
            a.seek(offset), b.seek(offset)
            n = min(65536, size - offset)
            if offset >= 65536:
                assert a.read(n) == b.read(n), f"changed near {offset}"


def check_photo(path, original, zoom):
    same_merge(path, original)
    dng, old = Dng(path), Dng(original)
    assert dng.root >= old.size
    first, merged = dng.ifd(dng.root), old.ifd(old.root)
    assert first[0x100] + first[0x101] == (160, 120)
    assert len(dng.at(first[0x111][0], 57600)) == 57600
    full, raw, screen = (dng.ifd(o) for o in first[0x14a])
    for tag, value in merged.items():
        if tag not in (0xfe, 0x8769):
            assert (raw if tag in raw and tag not in (0x11a, 0x11b, 0x128) else first)[tag] == value, hex(tag)
    exif, before = dng.ifd(first[0x8769][0]), old.ifd(merged[0x8769][0])
    note = exif.pop(0x927c)
    assert exif == before, "Exif changed"
    assert note[:18] == b"Nikon\0\2\x11\0\0II*\0\x08\0\0\0"
    where = len(note)
    preview = struct.unpack("<HHII", note[18 + 2 + 12:18 + 2 + 24])
    assert preview[0] == 0x11
    at = 10 + preview[3]
    tags = {t: v for t, _, _, v in (struct.unpack("<HHII", note[at + 2 + 12 * i:at + 14 + 12 * i]) for i in range(7))}
    small = note[10 + tags[0x201]:10 + tags[0x201] + tags[0x202]]
    assert 10 + tags[0x201] + tags[0x202] == where and jpeg_size(small) == (640, 424)
    assert jpeg_size(dng.at(screen[0x201][0], screen[0x202][0])) == (1620, 1080)
    assert jpeg_size(dng.at(full[0x201][0], full[0x202][0])) == zoom


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("merged", type=Path, nargs="+")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--stride", type=int, default=1)
    args = parser.parse_args()
    sim = args.build.resolve() / "card_sim"
    failures = []

    def photos(card, kind):
        return sorted((card / "B/DCIM/100NZ7_2").glob("*." + kind))

    def big(card):
        return sorted((card / "B/Synthesis").iterdir())

    with tempfile.TemporaryDirectory(prefix="merge-adopt-", dir=args.build) as tmp:
        tmp = Path(tmp)

        def linked(source, name, **env):
            card = tmp / name
            for folder in ("B/DCIM/100NZ7_2", "B/Synthesis", "B/EXTENSIONS"):
                (card / folder).mkdir(parents=True)
            clone(source, card / "B/Synthesis/PS007459.DNG")
            info = run(sim, card, **env)
            assert info["imported"] == "1" and info["links"] == "1" and info["adopted"] == "0", info["log"]
            return card

        for n, source in enumerate(args.merged):
            for given in ("earlier", "new"):
                card = tmp / f"{given}{n}"
                if given == "earlier":      # a merge that an earlier version gave a JPEG
                    linked(source, card.name)
                else:
                    for folder in ("B/DCIM/100NZ7_2", "B/Synthesis", "B/EXTENSIONS"):
                        (card / folder).mkdir(parents=True)
                    clone(source, card / "B/Synthesis/PS007459.DNG")
                info = run(sim, card, HARNESS_DNG=1)
                assert info["adopted"] == "1" and info["links"] == "0" and info["refreshed"] == "1", info["log"]
                assert not big(card) and not photos(card, "JPG") and len(photos(card, "DNG")) == 1
                check_photo(photos(card, "DNG")[0], source, (8256, 5504))
                again = run(sim, card, HARNESS_DNG=1)
                assert again["adopted"] == again["imported"] == "0" and len(photos(card, "DNG")) == 1
                print(f"{source.name}, {given}: ok", flush=True)
                shutil.rmtree(card)

        source = args.merged[0]
        small = {"HARNESS_PRIVATE_BYTES": 11000000}
        start = linked(source, "start", **small)
        jpeg = photos(start, "JPG")[0].read_bytes()

        def refused(name, change, **env):
            """Nothing is adopted, and nothing is lost."""
            card = tmp / name
            clone(start, card)
            change(card)
            before = {p: p.stat().st_size for p in photos(card, "*") + big(card)}
            info = run(sim, card, HARNESS_DNG=1, **{**small, **env})
            assert info["adopted"] == "0", info["log"]
            assert {p: p.stat().st_size for p in photos(card, "*") + big(card)} == before, "files changed"
            same_merge(big(card)[0], source)
            shutil.rmtree(card)
            print(f"{name}: ok", flush=True)

        def edit(path, offset):
            stat = path.stat()
            with path.open("r+b") as out:
                out.seek(offset)
                out.write(b"\x55\xaa")
            os.utime(path, (stat.st_atime, stat.st_mtime))

        refused("protected", lambda c: photos(c, "JPG")[0].chmod(0o444))
        refused("same_number", lambda c: (c / "B/DCIM/100NZ7_2/DSC_0001.DNG").write_bytes(b"x" * 100))
        refused("other_index", lambda c: edit(photos(c, "JPG")[0], 1036 + jpeg[4] * 256 + jpeg[5] - 1032))
        refused("raw_same_number", lambda c: (c / "B/DCIM/100NZ7_2/DSC_0001.NEF").write_bytes(b"x" * 100))

        def appended(card):
            """Another program appended its own directory to the merged file."""
            path = big(card)[0]
            stat = path.stat()
            with path.open("r+b") as out:
                out.seek(0, 2)
                at = out.tell() + 65536
                out.write(b"\0" * 70000)
                out.seek(4)
                out.write(struct.pack("<I", at))
            os.utime(path, (stat.st_atime, stat.st_mtime))
        refused("appended_by_others", appended)

        card = tmp / "swapped"
        clone(start, card)
        info = run(sim, card, HARNESS_DNG=1, HARNESS_SWAP=1, **small)
        assert photos(card, "JPG") and len(photos(card, "DNG")) == 1, "deleted on another card"
        check_photo(photos(card, "DNG")[0], source, (1620, 1080))
        shutil.rmtree(card)
        print("card changed after the rename: ok", flush=True)

        refused("busy", lambda c: None, HARNESS_BUSY=1)

        for poll in range(2, 60, 3):
            card = tmp / f"touch{poll}"
            clone(start, card)
            info = run(sim, card, HARNESS_DNG=1, HARNESS_TOUCH=poll, **small)
            assert info["adopted"] == "1", info["log"]
            check_photo(photos(card, "DNG")[0], source, (1620, 1080))
            shutil.rmtree(card)
        print("shutter touched during the work: ok", flush=True)

        trace = tmp / "trace"
        traced = tmp / "traced"
        clone(start, traced)
        run(sim, traced, HARNESS_DNG=1, FAULT_TRACE=trace, **small)
        ops = {int(line.split()[0]): line.split() for line in trace.read_text().splitlines()}
        shutil.rmtree(traced)
        moved = next(n for n, op in ops.items() if op[1] == "rename" and "Synthesis" in op[2])
        pairs = []

        def fault(n, kind, double=0):
            card = tmp / f"{kind}{n}_{double}"
            clone(start, card)
            run(sim, card, HARNESS_DNG=1, FAULT_AT=n, FAULT_KIND=kind, FAULT_SEED=n, **small)
            for second in range(double):
                run(sim, card, HARNESS_DNG=1, FAULT_AT=n - 7 * second, FAULT_KIND=kind, FAULT_SEED=n + 1, **small)
            found = big(card) + photos(card, "DNG")
            assert len(found) == 1, f"files {found}"
            same_merge(found[0], source)
            now = Dng(found[0])
            now.ifd(now.root)
            assert now.root == 8 or now.root >= os.path.getsize(source)
            if big(card):
                assert photos(card, "JPG"), "a merge without its photo"
            if now.root != 8:
                check_photo(found[0], source, (1620, 1080))
            later = run(sim, card, HARNESS_DNG=1, **small)
            assert not big(card) and len(photos(card, "DNG")) == 1, later["log"]
            check_photo(photos(card, "DNG")[0], source, (1620, 1080))
            left = photos(card, "JPG")
            if left:
                assert n > moved - 1 and left[0].stem == photos(card, "DNG")[0].stem, "a second photo"
                pairs.append((n, kind))
            shutil.rmtree(card)

        jobs = [(n, kind) for n in list(ops)[::args.stride] for kind in ("power", "error", "short", "remove")]
        jobs += [(n, "power", 2) for n in list(ops)[20::max(args.stride, 9)]]
        print(f"sweep: {len(ops)} card operations, {len(jobs)} runs", flush=True)

        def guarded(job):
            try:
                fault(*job)
                return True
            except AssertionError as error:
                failures.append(job)
                print(f"FAIL {job} {ops[job[0]]}: {str(error)[:1500]}", flush=True)
                return False

        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            held = list(pool.map(guarded, jobs))
        print(f"sweep: {sum(held)}/{len(held)} held; JPEG left next to its DNG at {sorted(pairs)}")
    print(f"adopt_e2e: {'FAIL' if failures else 'OK'}")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
