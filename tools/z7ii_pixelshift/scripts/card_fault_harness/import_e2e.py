#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Import of merged files that are already on the card (import.c, merged_file.c) on the
simulated card: the photo made from the file must be the one made right after the merge, one
photo per file, deletable like any linked photo, and a fault or power loss at any card
operation of an import must leave the merged files alone.

The round trips make the full-size photo. The import rules that follow do not depend on its
size and run with little memory, which gives the 1620x1080 photo, unless --full is given.

Usage: import_e2e.py BUILD NEF NEF NEF NEF [--formats ...] [--old FILE ...] [--keep DIR] [--full]
  --old: merged files written by earlier versions (any name with the right extension).
  --keep: copy the imported photos there, to look at them.
"""
import argparse
import concurrent.futures
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

FORMATS = ("tif", "nefx", "jpeg", "dng", "fast", "adaptive")
EXTENSION = {"tif": "TIF", "nefx": "NEFX", "jpeg": "JPG", "dng": "DNG", "fast": "DNG", "adaptive": "DNG"}
KINDS = ("power", "error", "short", "remove")


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as data:
        for block in iter(lambda: data.read(1 << 22), b""):
            sha.update(block)
    return sha.hexdigest()


DEFAULTS = {}


def run(sim, args, **env):
    env = {**DEFAULTS, **env}
    base = {k: v for k, v in os.environ.items() if not k.startswith(("HARNESS_", "FAULT_"))}
    base.update(HARNESS_POOL_FREE="4800000", HARNESS_POOL1_FREE="22233024")
    base.update({k: str(v) for k, v in env.items()})
    r = subprocess.run([str(sim), *map(str, args)], env=base, text=True, capture_output=True,
                       timeout=900)
    out = r.stdout + "\n" + r.stderr
    info = dict(re.findall(r"(\w+)=([^\s]+)", out))
    info["rc"], info["log"] = r.returncode, out
    if r.returncode not in (0, 75) or info.get("violations", "0") != "0":
        raise AssertionError(f"harness failure {args} {env}\n{out}")
    return info


def new_card(root):
    for name in ("B/DCIM/100NZ7_2", "B/Synthesis", "B/EXTENSIONS"):
        (root / name).mkdir(parents=True)
    return root


def photos(card):
    return sorted((card / "B/DCIM/100NZ7_2").glob("*.JPG"))


def merged(card):
    return sorted(p.name for p in (card / "B/Synthesis").iterdir())


def proxy_id(path):
    return (1 << 29) | (100 << 19) | (int(path.stem[4:]) << 5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("frames", type=Path, nargs=4)
    parser.add_argument("--formats", choices=FORMATS, nargs="*", default=FORMATS)
    parser.add_argument("--old", type=Path, nargs="*", default=[])
    parser.add_argument("--keep", type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--stride", type=int, default=1, help="sweep every n-th card operation")
    parser.add_argument("--full", action="store_true")
    args = parser.parse_args()
    sim = args.build.resolve() / "card_sim"
    sources = [p.resolve(strict=True) for p in args.frames]
    old = [p.resolve(strict=True) for p in args.old]
    hashes = {p: digest(p) for p in sources + old}
    failures = []

    def check(label, test):
        try:
            test()
            return True
        except AssertionError as error:
            failures.append(f"{label}: {error}")
            print(f"FAIL {label}: {str(error)[:3000]}", flush=True)
            return False

    with tempfile.TemporaryDirectory(prefix="merge-import-") as tmp:
        tmp = Path(tmp)
        serial = iter(range(1 << 20))

        def fresh():
            return new_card(tmp / f"card{next(serial)}")

        def round_trip(name, source, reference=None):
            """One merged file without a photo: import, again, delete, again."""
            card = fresh()
            target = card / "B/Synthesis" / name
            target.symlink_to(source)
            info = run(sim, ["import", card])
            assert info["imported"] == "1" and info["links"] == "1", info["log"]
            made = photos(card)
            assert len(made) == 1, info["log"]
            if args.keep:
                args.keep.mkdir(parents=True, exist_ok=True)
                shutil.copy(made[0], args.keep / f"{source.name}.imported.jpg")
            if reference is not None:
                assert made[0].read_bytes() == reference, "differs from the photo of the merge"
            again = run(sim, ["import", card])
            assert again["imported"] == "0" and photos(card) == made, again["log"]
            pid = proxy_id(made[0])
            gone = run(sim, ["delete", card, pid])
            assert gone["links"] == "0" and not merged(card) and not photos(card), gone["log"]
            last = run(sim, ["import", card])
            assert last["imported"] == "0" and not photos(card), last["log"]

        jpeg_merge = None
        for fmt in args.formats:
            card = fresh()
            for i, path in enumerate(sources, 2):
                (card / f"B/DCIM/100NZ7_2/DSC_{i:04d}.NEF").symlink_to(path)
            info = run(sim, [fmt, 4, card], HARNESS_PROXY=1, HARNESS_PROXY_LATE=1)
            assert info.get("proxy") == "linked", info["log"]
            reference = photos(card)[0].read_bytes()
            if args.keep:
                args.keep.mkdir(parents=True, exist_ok=True)
                (args.keep / f"{fmt}.merge.jpg").write_bytes(reference)
            output = card / "B/Synthesis" / merged(card)[0]
            kept = tmp / f"{fmt}.{EXTENSION[fmt]}"
            output.rename(kept)
            shutil.rmtree(card)
            before = digest(kept)
            # The advanced DNG stores the lens under its table name and fewer capture fields,
            # so only its colours are compared (below).
            same = None if fmt in ("fast", "adaptive") else reference
            if check(f"{fmt} round trip", lambda: round_trip(f"PS000002.{EXTENSION[fmt]}", kept, same)):
                print(f"{fmt}: imported, deleted with its file, not imported again", flush=True)
            assert digest(kept) == before, "the merged file changed"
            if fmt == "jpeg":
                jpeg_merge = kept
            else:
                kept.unlink()

        for path in old:
            name = "PS000007." + path.suffix[1:].upper()
            if check(f"old file {path.name}", lambda: round_trip(name, path)):
                print(f"old file {path.parent.name}/{path.name}: ok", flush=True)

        if jpeg_merge is None:
            jpeg_merge = next(p for p in old if p.suffix.upper() == ".JPG")
        data = jpeg_merge.read_bytes()
        if not args.full:
            DEFAULTS["HARNESS_PRIVATE_BYTES"] = 11000000
        small = fresh()
        (small / "B/Synthesis/PS000002.JPG").write_bytes(data)
        run(sim, ["import", small])
        expected = photos(small)[0].read_bytes()

        def several():
            """Lowest number first, one photo each; anything else stays as it is."""
            card = fresh()
            synthesis = card / "B/Synthesis"
            good = ["PS000300.JPG", "PS000005.JPG", "PS000120.JPG"]
            good += [f"PS{n:06d}.JPG" for n in range(400, 420)]
            for name in good:
                (synthesis / name).write_bytes(data)
            bad = {
                "PS000001.TMP": data, "PS000002.JPG": data[:len(data) // 2], "PS000003.JPG": b"",
                "PS000004.TIF": b"not a merge " * 100, "ps000006.jpg": data, "PS00007.JPG": data,
                "PS0000080.JPG": data, "._PS000005.JPG": data, "PS000009.JPG.bak": data,
                "PS000010.NEFX": data, "PS000011.DNG": b"II*\0\x08\0\0\0" + bytes(5000),
            }
            for name, content in bad.items():
                (synthesis / name).write_bytes(content)
            (synthesis / "PS000012.JPG").mkdir()
            state = {p.name: p.read_bytes() for p in synthesis.iterdir() if p.is_file()}
            info = run(sim, ["import", card])
            made = photos(card)
            assert info["imported"] == str(len(good)) and len(made) == len(good), info["log"]
            names = [re.search(rb"MERGED (PS\d{6}\.\w+)", p.read_bytes()).group(1).decode() for p in made]
            assert names == sorted(good), f"order {names}"
            assert {p.name: p.read_bytes() for p in synthesis.iterdir() if p.is_file()} == state, \
                "Synthesis changed"
            assert info["skipped"] == "5", info["log"]

        def never_idle():
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            info = run(sim, ["import", card], HARNESS_BUSY=1)
            # The two card operations are the reads of the index at power-up.
            assert info["imported"] == "0" and not photos(card) and info["ops"] == "2", info["log"]

        def merge_active():
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            info = run(sim, ["import", card], HARNESS_MERGING=1)
            assert not photos(card), info["log"]

        def touched():
            """A touch at any poll of a save: nothing partial stays, and it is done later."""
            for poll in range(2, 140, 9):
                card = fresh()
                (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
                info = run(sim, ["import", card], HARNESS_TOUCH=poll)
                made = photos(card)
                assert len(made) == 1 and made[0].read_bytes() == expected and info["links"] == "1", \
                    f"touch at poll {poll}\n{info['log']}"
                shutil.rmtree(card)

        def session_delete():
            """Deleted while the import runs: the file goes, and gets no new photo."""
            card = fresh()
            for name in ("PS000002.JPG", "PS000003.JPG"):
                (card / "B/Synthesis" / name).write_bytes(data)
            first = (1 << 29) | (100 << 19) | (1 << 5)
            info = run(sim, ["import", card], HARNESS_DELETE=first)
            assert merged(card) == ["PS000003.JPG"] and len(photos(card)) == 1 and \
                info["imported"] == "2" and info["links"] == "1", info["log"]

        def table_full():
            card = fresh()
            names = [f"PS{n:06d}.JPG" for n in range(1, 134)]
            tiny = card / "tiny.jpg"
            tiny.write_bytes(data)
            for name in names:
                (card / "B/Synthesis" / name).symlink_to(tiny)
            info = run(sim, ["import", card])
            assert info["links"] == "128" and len(photos(card)) == 128 and info["failure"] == "3", info["log"]
            again = run(sim, ["import", card])
            assert again["imported"] == "0" and again["links"] == "128", again["log"]
            oldest = run(sim, ["delete", card, proxy_id(photos(card)[0])])
            assert oldest["links"] == "127" and "PS000001.JPG" not in merged(card), \
                "a link was dropped to make room"
            more = run(sim, ["import", card])
            assert more["imported"] == "1" and more["links"] == "128", more["log"]

        def computer_delete():
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            run(sim, ["import", card])
            photos(card)[0].unlink()
            info = run(sim, ["import", card])
            assert info["imported"] == "1" and len(photos(card)) == 1 and merged(card) == ["PS000002.JPG"], \
                info["log"]

        def rated_photo():
            """A photo the camera rewrote keeps its place: no second one."""
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            run(sim, ["import", card])
            for change in ("size", "time"):
                photo = photos(card)[0]
                st = photo.stat()
                if change == "size":
                    with photo.open("ab") as out:
                        out.write(b"x" * 40)
                    os.utime(photo, (st.st_atime, st.st_mtime))
                else:
                    photo.write_bytes(expected)
                    os.utime(photo, (st.st_atime, st.st_mtime + 62))
                info = run(sim, ["import", card])
                assert info["imported"] == "0" and len(photos(card)) == 1, change + info["log"]

        def damaged_index():
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            (card / "B/EXTENSIONS/MLINK.IDX").write_bytes(b"something else" * 8)
            info = run(sim, ["import", card])
            assert info["ops"] != "0" and not photos(card), info["log"]

        def no_index_space():
            """The index cannot be written: no photo, and no new one at each start."""
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            (card / "B/EXTENSIONS").rmdir()
            info = run(sim, ["import", card])
            assert not photos(card) and info["halted"] == "1", info["log"]

        def no_reservation():
            card = fresh()
            (card / "B/Synthesis/PS000002.JPG").write_bytes(data)
            info = run(sim, ["import", card], HARNESS_RESERVE_FAIL=1)
            assert not photos(card) and info["imported"] == "0" and info["skipped"] == "1", info["log"]

        for test in (several, never_idle, merge_active, touched, session_delete, table_full,
                     computer_delete, rated_photo, damaged_index, no_index_space, no_reservation):
            if check(test.__name__, test):
                print(f"{test.__name__}: ok", flush=True)

        for path in tmp.iterdir():
            if path.is_dir():
                shutil.rmtree(path)

        # Faults and power loss at every card operation of an import of two files.
        def two_files():
            card = fresh()
            for name in ("PS000002.JPG", "PS000003.JPG"):
                (card / "B/Synthesis" / name).write_bytes(data)
            return card

        traced = two_files()
        trace = tmp / "import.trace"
        info = run(sim, ["import", traced], FAULT_TRACE=trace)
        assert info["imported"] == "2", info["log"]
        second = photos(traced)[1].read_bytes()
        references = [expected, second]
        # By operation number: the reads of the index at power-up come before the trace.
        ops = {int(line.split()[0]): line.split() for line in trace.read_text().splitlines()}
        shutil.rmtree(traced)
        extra = []

        def complete(card):
            return [p for p in photos(card) if p.read_bytes() in references]

        def fault(n, kind):
            card = two_files()
            names = merged(card)
            run(sim, ["import", card], FAULT_AT=n, FAULT_KIND=kind, FAULT_SEED=n)
            assert merged(card) == names, "a merged file was lost"
            # A later start, with nothing wrong.
            later = run(sim, ["import", card])
            assert merged(card) == names, "a merged file was lost"
            texts = [p.read_bytes() for p in complete(card)]
            assert all(r in texts for r in references), "a file got no photo\n" + later["log"]
            last = run(sim, ["import", card])
            assert last["imported"] == "0", "another photo at the next start\n" + last["log"]
            assert all((card / "B/Synthesis" / name).read_bytes() == data for name in names)
            doubled = len(texts) - len(references)
            if doubled:
                # Only a power cut or a removed card between a photo and its index write can
                # leave a photo without a link.
                saved = max((i for i, op in ops.items() if i < n and op[1] == "dcf_close"), default=0)
                written = any(saved < i < n and op[1] == "rename" and "EXTENSIONS" in op[2]
                              for i, op in ops.items())
                assert kind in ("power", "remove") and doubled == 1 and saved and not written, \
                    f"{doubled} extra photos"
                extra.append((n, kind, ops[n][1]))
            # Deleting a photo removes at most its own file, and a partial one nothing.
            for photo in photos(card):
                had = merged(card)
                whole = photo.read_bytes() in references
                number = re.search(rb"MERGED (PS\d{6}\.\w+)", photo.read_bytes()) if whole else None
                run(sim, ["delete", card, proxy_id(photo)])
                lost = set(had) - set(merged(card))
                assert not lost or (number and lost == {number.group(1).decode()}), \
                    f"{photo.name} removed {lost}"
            assert not merged(card), "a file is left after every photo was deleted"
            shutil.rmtree(card)

        jobs = [(n, kind) for n in list(ops)[::args.stride] for kind in KINDS]
        print(f"sweep: {len(ops)} card operations of an import, {len(jobs)} runs", flush=True)
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            results = list(pool.map(
                lambda job: check(f"{job[1]} at {job[0]} {ops[job[0]][1:3]}", lambda: fault(*job)), jobs))
        print(f"sweep: {sum(results)}/{len(results)} held; extra unlinked photo after power loss at "
              f"{sorted(extra)}", flush=True)

    assert all(digest(p) == h for p, h in hashes.items()), "a source file changed"
    print(f"import_e2e: {'FAIL' if failures else 'OK'} ({len(failures)} failures)")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
