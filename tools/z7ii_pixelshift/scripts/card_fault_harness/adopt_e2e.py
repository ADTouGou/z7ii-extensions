#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""A merged file becomes a photo of its own (adopt.c) on the simulated card.

A DNG must keep every byte of the merge except the root pointer, a TIF or NEFX every byte
except the 16 of the view, and a JPEG its whole compressed image. Each must carry readable
previews and take the number of its copy. A fault or power loss at any card operation must
leave a complete merge, and a later start must finish the work.

Usage: adopt_e2e.py BUILD MERGED [MERGED ...] [--jobs 4] [--stride 1]
MERGED: files of one format and of any size. The first one gets the faults.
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


VIEW = {".TIF": 1008, ".NEFX": 8}


def same_merge(path, original):
    """Every byte of the merge, apart from the root pointer or the view, at the start of path."""
    if path.suffix == ".JPG":
        return same_jpeg(path, original)
    with open(path, "rb") as a, open(original, "rb") as b:
        x, y = a.read(1 << 16), b.read(1 << 16)
        at, n = (VIEW[path.suffix], 16) if path.suffix in VIEW else (4, 4)
        assert x[:at] == y[:at] and x[at + n:] == y[at + n:], "the header changed"
        assert path.suffix not in VIEW or x[at:at + n] == y[at:at + n] or x[at:at + 8] == b"Z72VIEW1"
        # Enough to see any wrong write: the ends and samples of the rest.
        size = os.path.getsize(original)
        for offset in [size - 65536] + [size // 37 * i for i in range(37)]:
            a.seek(offset), b.seek(offset)
            n = min(65536, size - offset)
            if offset >= 65536:
                assert a.read(n) == b.read(n), f"changed near {offset}"


def same_jpeg(path, original):
    a, b = path.read_bytes(), Path(original).read_bytes()
    if a != b:
        at = a.find(b[1036:1036 + 4096])
        end = len(b) if b[-2:] == b"\xff\xd9" else len(b) - 16
        assert at > 0 and a[at:at + end - 1036] == b[1036:end], "the image changed"


def check_jpeg(path, original):
    same_jpeg(path, original)
    a, b = path.read_bytes(), Path(original).read_bytes()
    assert a[:4] == b"\xff\xd8\xff\xe1" and a[12 + 1008:12 + 1024] == b"Z72 MERGED PHOTO"
    index = 4 + int.from_bytes(a[4:6], "big")
    assert a[index:index + 2] == b"\xff\xe2" and a[index + 4:index + 8] == b"MPF\0"
    t, main = index + 8, struct.unpack_from("<I", a, index + 8 + 54)[0]
    end = len(b) if b[-2:] == b"\xff\xd9" else len(b) - 16
    assert main == index + 128 + end - 1036 and jpeg_size(a[:main]) == (8256, 5504)
    at = main
    for entry, size in ((70, (640, 424)), (86, (1620, 1080))):
        length, offset = struct.unpack_from("<II", a, t + entry)
        assert t + offset == at and a[at + 2:at + 4] == b"\xff\xe0" and jpeg_size(a[at:at + length]) == size
        at += length
    assert at == len(a), "something follows the previews"
    exif = a[12:12 + 1024]
    ifd = struct.unpack_from("<I", exif, [10 + 12 * i for i in range(20) if exif[10 + 12 * i:12 + 12 * i] == b"\x69\x87"][0] + 8)[0]
    tags = {t: v for t, _, _, v in (struct.unpack_from("<HHII", exif, ifd + 2 + 12 * i) for i in range(exif[ifd]))}
    assert (tags[0xa002], tags[0xa003]) == (8256, 5504)
    check_note(exif[tags[0x927c]:], b"JPG", 2)


def without_note(path):
    """Takes the MakerNote out of a copy: the first versions wrote none."""
    stat = path.stat()
    a = bytearray(path.read_bytes())
    exif = memoryview(a)[12:12 + 1024]
    ifd = struct.unpack_from("<I", exif, [10 + 12 * i for i in range(20) if exif[10 + 12 * i:12 + 12 * i] == b"\x69\x87"][0] + 8)[0]
    count = exif[ifd]
    at = next(ifd + 2 + 12 * i for i in range(count) if exif[ifd + 2 + 12 * i:ifd + 4 + 12 * i] == b"\x7c\x92")
    size, note = struct.unpack_from("<II", exif, at + 4)
    end = ifd + 2 + 12 * count + 4
    exif[at:end] = bytes(exif[at + 12:end]) + bytes(12)
    exif[ifd] = count - 1
    exif[note:note + size] = bytes(size)
    path.write_bytes(a)
    os.utime(path, (stat.st_atime, stat.st_mtime))


def check_note(note, quality, entries):
    """The start of a MakerNote, whose quality text names the kind of file. Returns its last entry."""
    assert note[:18] == b"Nikon\0\2\x11\0\0II*\0\x08\0\0\0" and note[18] == entries
    found = [struct.unpack("<HHII", note[20 + 12 * i:32 + 12 * i]) for i in range(entries)]
    assert found[1][:3] == (4, 2, 8) and note[10 + found[1][3]:][:8] == quality.ljust(8, b"\0")
    return found[-1]


def view_of(path):
    """The root that the camera follows."""
    dng = Dng(path)
    if path.suffix in VIEW:
        a, root, check = struct.unpack("<8sII", dng.at(VIEW[path.suffix], 16))
        return root if a == b"Z72VIEW1" and root ^ check == 0xffffffff else dng.root
    return dng.root


def check_photo(path, original, zoom):
    if path.suffix == ".JPG":
        return check_jpeg(path, original)
    same_merge(path, original)
    dng, old = Dng(path), Dng(original)
    nefx = path.suffix == ".NEFX"
    assert path.suffix == ".DNG" or dng.root == old.root, "another root for the others"
    dng.root = view_of(path)
    assert dng.root >= old.size
    first, merged = dng.ifd(dng.root), old.ifd(old.root)
    assert first[0x100] + first[0x101] == (160, 120)
    assert len(dng.at(first[0x111][0], 57600)) == 57600
    full, raw, screen = (dng.ifd(o) for o in first[0x14a])
    if nefx:
        assert first[0x14a][1] == merged[0x14a][1], "other samples"
        gone = {0xfe, 0x100, 0x101, 0x102, 0x103, 0x106, 0x111, 0x115, 0x116, 0x117, 0x11a, 0x11b, 0x11c, 0x14a}
        merged = {t: v for t, v in merged.items() if t not in gone}
    for tag, value in merged.items():
        if tag not in (0xfe, 0x8769):
            assert (raw if tag in raw and tag not in (0x11a, 0x11b, 0x128) else first)[tag] == value, hex(tag)
    exif, before = dng.ifd(first[0x8769][0]), old.ifd(merged[0x8769][0])
    note = exif.pop(0x927c)
    assert (before.pop(0x927c, None) is not None) == nefx
    assert exif == before, "Exif changed"
    large = raw[0x100][0] > 8256
    preview = check_note(note, b" " * large + path.suffix[1:].encode(), 3)
    where = len(note)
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
    ext = args.merged[0].suffix[1:].upper()
    is_jpeg = ext == "JPG"
    failures = []

    def photos(card, kind):
        return sorted((card / "B/DCIM/100NZ7_2").glob("*." + kind))

    def big(card):
        return sorted(p for p in (card / "B/Synthesis").iterdir() if p.suffix != ".TMP")

    def merged_photos(card):
        found = photos(card, ext)
        return [p for p in found if p.read_bytes()[1020:1036] == b"Z72 MERGED PHOTO"] if is_jpeg else found

    def copies(card):
        found = merged_photos(card)
        return [p for p in photos(card, "JPG") if p not in found]

    with tempfile.TemporaryDirectory(prefix="merge-adopt-", dir=args.build) as tmp:
        tmp = Path(tmp)

        def linked(source, name, **env):
            card = tmp / name
            for folder in ("B/DCIM/100NZ7_2", "B/Synthesis", "B/EXTENSIONS"):
                (card / folder).mkdir(parents=True)
            clone(source, card / ("B/Synthesis/PS007459." + ext))
            info = run(sim, card, **env)
            assert info["imported"] == "1" and info["links"] == "1" and info["adopted"] == "0", info["log"]
            return card

        for n, source in enumerate(args.merged):
            double = is_jpeg and jpeg_size(source.read_bytes()[:4096] + b"\xff\xd9") != (8256, 5504)
            for given in ("earlier", "new"):
                card = tmp / f"{given}{n}"
                if given == "earlier":      # a merge that an earlier version gave a JPEG
                    linked(source, card.name)
                    if is_jpeg:
                        without_note(copies(card)[0])
                else:
                    for folder in ("B/DCIM/100NZ7_2", "B/Synthesis", "B/EXTENSIONS"):
                        (card / folder).mkdir(parents=True)
                    clone(source, card / ("B/Synthesis/PS007459." + ext))
                info = run(sim, card, HARNESS_DNG=1)
                if double:      # playback could not enlarge it: it stays with its copy
                    assert info["adopted"] == "0" and info["links"] == "1", info["log"]
                    assert len(big(card)) == len(copies(card)) == 1 and not merged_photos(card)
                    print(f"{source.name}, {given}, kept with its copy: ok", flush=True)
                    shutil.rmtree(card)
                    continue
                assert info["adopted"] == "1" and info["links"] == "0" and info["refreshed"] == "1", info["log"]
                assert not list((card / "B/Synthesis").iterdir()) and not copies(card) and len(merged_photos(card)) == 1
                check_photo(merged_photos(card)[0], source, (8256, 5504))
                again = run(sim, card, HARNESS_DNG=1)
                assert again["adopted"] == again["imported"] == "0" and len(merged_photos(card)) == 1
                print(f"{source.name}, {given}: ok", flush=True)
                shutil.rmtree(card)

        source = args.merged[0]
        assert not is_jpeg or jpeg_size(source.read_bytes()[:4096] + b"\xff\xd9") == (8256, 5504)
        small = {"HARNESS_PRIVATE_BYTES": 11000000}
        start = linked(source, "start", **small)
        jpeg = photos(start, "JPG")[0].read_bytes()

        def refused(name, change, foreign=False, **env):
            """Nothing is adopted, and nothing is lost."""
            card = tmp / name
            clone(start, card)
            change(card)
            before = {p: p.stat().st_size for p in photos(card, "*") + big(card)}
            info = run(sim, card, HARNESS_DNG=1, **{**small, **env})
            assert info["adopted"] == "0", info["log"]
            assert {p: p.stat().st_size for p in photos(card, "*") + big(card)} == before, "files changed"
            if not foreign:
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
        for other in () if is_jpeg else ("DNG", "TIF", "NEFX", "NEF"):
            refused("same_number_" + other, lambda c: (c / ("B/DCIM/100NZ7_2/DSC_0001." + other)).write_bytes(b"x" * 100))
        refused("other_index", lambda c: edit(photos(c, "JPG")[0], 1036 + jpeg[4] * 256 + jpeg[5] - 1032))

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
        if not is_jpeg:
            refused("appended_by_others", appended, foreign=True)
        refused("merge_changed", lambda c: edit(big(c)[0], os.path.getsize(source) // 2), foreign=True)

        card = tmp / "swapped"
        clone(start, card)
        info = run(sim, card, HARNESS_DNG=1, HARNESS_SWAP=1, **small)
        assert big(card) if is_jpeg else copies(card), "deleted on another card"
        # A JPEG then has a photo of another time than its link says, and may get a second one,
        # as after a power loss at this point.
        assert len(merged_photos(card)) in ((1, 2) if is_jpeg else (1,)), info["log"]
        for one in merged_photos(card):
            check_photo(one, source, (1620, 1080))
        shutil.rmtree(card)
        print("card changed after the rename: ok", flush=True)

        refused("busy", lambda c: None, HARNESS_BUSY=1)

        if is_jpeg:
            card = tmp / "stuck"
            clone(start, card)
            big(card)[0].chmod(0o444)
            for _ in range(3):
                info = run(sim, card, HARNESS_DNG=1, **small)
                assert info["adopted"] == "0" and info["links"] == "1", info["log"]
                assert len(big(card)) == len(photos(card, "*")) == len(merged_photos(card)) == 1, "another photo"
                check_photo(merged_photos(card)[0], source, (1620, 1080))
            big(card)[0].chmod(0o644)
            info = run(sim, card, HARNESS_DNG=1, **small)
            assert info["adopted"] == "1" and info["links"] == "0" and not big(card), info["log"]
            assert len(photos(card, "*")) == 1
            check_photo(merged_photos(card)[0], source, (1620, 1080))
            shutil.rmtree(card)
            print("merge that cannot be deleted: ok", flush=True)

        for poll in range(2, 60, 3):
            card = tmp / f"touch{poll}"
            clone(start, card)
            info = run(sim, card, HARNESS_DNG=1, HARNESS_TOUCH=poll, **small)
            assert info["adopted"] == "1", info["log"]
            check_photo(merged_photos(card)[0], source, (1620, 1080))
            shutil.rmtree(card)
        print("shutter touched during the work: ok", flush=True)

        trace = tmp / "trace"
        traced = tmp / "traced"
        clone(start, traced)
        run(sim, traced, HARNESS_DNG=1, FAULT_TRACE=trace, **small)
        ops = {int(line.split()[0]): line.split() for line in trace.read_text().splitlines()}
        shutil.rmtree(traced)
        moved = next(n for n, op in ops.items() if op[1] == "rename" and "Synthesis" in op[2])
        pairs, doubles = [], []

        def fault(n, kind, double=0):
            card = tmp / f"{kind}{n}_{double}"
            clone(start, card)
            run(sim, card, HARNESS_DNG=1, FAULT_AT=n, FAULT_KIND=kind, FAULT_SEED=n, **small)
            for second in range(double):
                run(sim, card, HARNESS_DNG=1, FAULT_AT=n - 7 * second, FAULT_KIND=kind, FAULT_SEED=n + 1, **small)
            found = big(card) + merged_photos(card)
            both = is_jpeg and len(big(card)) == len(merged_photos(card)) == 1
            twice = both and kind in ("power", "remove") and n >= moved
            assert len(found) == 1 or both and n >= moved, f"files {found}"
            for one in found:
                same_merge(one, source)
            for one in merged_photos(card):
                check_photo(one, source, (1620, 1080))
            if not is_jpeg:
                now = Dng(found[0])
                now.ifd(now.root)
                if big(card):
                    assert copies(card), "a merge without its photo"
                if view_of(found[0]) != Dng(source).root:
                    check_photo(found[0], source, (1620, 1080))
            later = run(sim, card, HARNESS_DNG=1, **small)
            assert not list((card / "B/Synthesis").iterdir()), later["log"]
            assert len(merged_photos(card)) == (2 if twice else 1), later["log"]
            for one in merged_photos(card):
                check_photo(one, source, (1620, 1080))
            left = copies(card)
            if twice:
                doubles.append((n, kind))
            elif left:
                assert n > moved - 1 and left[0].stem == merged_photos(card)[0].stem, "a second photo"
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
        print(f"sweep: {sum(held)}/{len(held)} held; copy left at {sorted(pairs)}, picture twice at {sorted(doubles)}")
    print(f"adopt_e2e: {'FAIL' if failures else 'OK'}")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
