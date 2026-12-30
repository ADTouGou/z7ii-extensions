#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""End to end on the simulated card: merge, proxy in DCIM, link, stock delete of the proxy.

Runs the real output.c, proxy.c, dcf_jpeg.c and link.c (card_sim, see build.sh). Checks that
the merged file goes only with a cascading delete of its own unchanged proxy, and that power
loss or a card fault at any card operation never removes it otherwise.

Usage: link_e2e.py BUILD NEF NEF NEF NEF --second NEF NEF NEF NEF [--formats jpeg ...] [--sweep-format jpeg] [--jobs 4]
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
KINDS = ("power", "error", "short", "remove")


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as data:
        for block in iter(lambda: data.read(1 << 22), b""):
            sha.update(block)
    return sha.hexdigest()


class Card:
    def __init__(self, sim, root, sources=None, clone=None):
        self.sim, self.root = sim, Path(root)
        if clone:
            shutil.copytree(clone.root, self.root, symlinks=True)
            return
        dcim = self.root / "B/DCIM/100NZ7_2"
        dcim.mkdir(parents=True)
        (self.root / "B/Synthesis").mkdir()
        (self.root / "B/EXTENSIONS").mkdir()
        # A file of the user that no scenario may touch.
        (self.root / "B/Synthesis/PS000900.TIF").write_bytes(b"not linked " * 1000)
        for i, path in enumerate(sources, 2):
            (dcim / f"DSC_{i:04d}.NEF").symlink_to(path)

    def run(self, args, **env):
        base = {k: v for k, v in os.environ.items() if not k.startswith(("HARNESS_", "FAULT_"))}
        base.update(HARNESS_POOL_FREE="4800000", HARNESS_POOL1_FREE="22233024")
        base.update({k: str(v) for k, v in env.items()})
        r = subprocess.run([str(self.sim), *map(str, args)], env=base, text=True,
                           capture_output=True, timeout=900)
        out = r.stdout + "\n" + r.stderr
        info = dict(re.findall(r"(\w+)=([^\s]+)", out))
        info["rc"], info["log"] = r.returncode, out
        if r.returncode not in (0, 75) or info.get("violations", "0") != "0":
            raise AssertionError(f"harness failure {args} {env}\n{out}")
        return info

    def merge(self, fmt, **env):
        return self.run([fmt, 4, self.root], HARNESS_PROXY=1, **env)

    def merge_second(self, fmt, **env):
        """Another series: the same one is not merged twice."""
        dcim = self.root / "B/DCIM/100NZ7_2"
        for i, path in enumerate(self.second, 2):
            (dcim / f"DSC_{i:04d}.NEF").unlink()
            (dcim / f"DSC_{i:04d}.NEF").symlink_to(path)
        return self.merge(fmt, **env)

    def delete(self, *ids, **env):
        return self.run(["delete", self.root, *ids], **env)

    def big(self):
        """Merged files, without temporaries and the user's own file."""
        return sorted(p for p in (self.root / "B/Synthesis").iterdir()
                      if p.suffix != ".TMP" and p.name != "PS000900.TIF")

    def proxies(self):
        return sorted((self.root / "B/DCIM/100NZ7_2").glob("*.JPG"))

    def intact(self):
        assert (self.root / "B/Synthesis/PS000900.TIF").read_bytes() == b"not linked " * 1000, \
            "the user's own file changed"

    def index(self, name="IDX"):
        return self.root / f"B/EXTENSIONS/MLINK.{name}"


def proxy_id(path):
    return (1 << 29) | (100 << 19) | (int(path.stem[4:]) << 5)


def linked(card, fmt):
    """One clean merge with its proxy and link. Returns the proxy ID."""
    info = card.merge(fmt)
    assert info.get("status") == "0" and info.get("proxy") == "linked", info["log"]
    assert len(card.proxies()) == 1 and len(card.big()) == 1, info["log"]
    assert int(info["proxy_id"]) == proxy_id(card.proxies()[0]), info["log"]
    assert card.index("IDX").exists() or card.index("BAK").exists(), "no index"
    return int(info["proxy_id"])


def scenarios(card, pid, fresh):
    """Every case starts from a clone of `card`, which holds one linked merge."""
    big_name = card.big()[0].name

    def gone(c):
        assert not c.big(), "the merged file is still there"
        c.intact()

    def stays(c):
        assert [p.name for p in c.big()] == [big_name], f"merged file lost: {c.big()}"
        c.intact()

    def delete_proxy():
        c = fresh(card)
        assert c.delete(pid)["links"] == "0"
        gone(c)
        assert not c.proxies()
        c.delete(pid)
        gone(c)

    def non_cascading():
        c = fresh(card)
        assert c.delete(pid, HARNESS_PLAIN=1)["links"] == "0"
        stays(c)

    def refused():
        c = fresh(card)
        assert c.delete(pid, HARNESS_RESULT=11)["links"] == "1"
        stays(c)
        assert c.proxies()

    def protected():
        c = fresh(card)
        c.proxies()[0].chmod(0o444)
        c.delete(pid)
        stays(c)

    def proxy_changed():
        c = fresh(card)
        with c.proxies()[0].open("ab") as f:
            f.write(b"x")
        c.delete(pid)
        stays(c)

    def proxy_redated():
        c = fresh(card)
        st = c.proxies()[0].stat()
        os.utime(c.proxies()[0], (st.st_atime, st.st_mtime + 2))
        c.delete(pid)
        stays(c)

    def zone_changed():
        # A new time zone moves every catalogue time; the photo is the same.
        c = fresh(card)
        st = c.proxies()[0].stat()
        os.utime(c.proxies()[0], (st.st_atime, st.st_mtime + 3600 * 5 + 1800))
        c.delete(pid)
        gone(c)

    def big_changed():
        c = fresh(card)
        with c.big()[0].open("r+b") as f:
            f.seek(100)
            byte = f.read(1)
            f.seek(100)
            f.write(bytes([byte[0] ^ 1]))
        c.delete(pid)
        stays(c)

    def other_photo():
        c = fresh(card)
        c.delete((1 << 29) | (100 << 19) | (2 << 5) | 1)
        stays(c)

    def swapped():
        for when in (1, 2):
            c = fresh(card)
            c.delete(pid, HARNESS_SWAP=when)
            stays(c)

    def merge_writing():
        c = fresh(card)
        c.delete(pid, HARNESS_MERGING=1)
        stays(c)

    def powering_off():
        c = fresh(card)
        c.delete(pid, HARNESS_POWEROFF=1)
        stays(c)

    def deleted_elsewhere():
        # On a computer: no stock delete, so nothing cascades, now or later.
        c = fresh(card)
        c.proxies()[0].unlink()
        c.delete()
        stays(c)
        c.delete(pid)
        stays(c)

    def damaged_index():
        c = fresh(card)
        for name in ("IDX", "BAK"):
            if c.index(name).exists():
                data = bytearray(c.index(name).read_bytes())
                data[20] ^= 1
                c.index(name).write_bytes(data)
        c.delete(pid)
        stays(c)

    def unrelated_index():
        c = fresh(card)
        c.index("IDX").write_bytes(b"something else" * 8)
        c.delete(pid)
        stays(c)

    return [delete_proxy, non_cascading, refused, protected, proxy_changed, proxy_redated, zone_changed,
            big_changed, other_photo, swapped, merge_writing, powering_off, deleted_elsewhere,
            damaged_index, unrelated_index]


def two_merges(card, pid, fresh, fmt):
    """Two linked merges, then Delete All; and one of the two."""
    both = fresh(card)
    info = both.merge_second(fmt)
    assert info.get("proxy") == "linked" and info["links"] == "2", info["log"]
    second = int(info["proxy_id"])
    assert second != pid and len(both.big()) == 2
    one = fresh(both)
    one.delete(second)
    assert [p.name for p in one.big()] == [both.big()[0].name]
    one.intact()
    assert both.delete(pid, second)["links"] == "0"
    assert not both.big()
    both.intact()


def merged_again(card, pid, fresh, fmt):
    """The merged file is removed on a computer and made again under the same name: the old
    proxy must not take the new file with it."""
    c = fresh(card)
    name = c.big()[0].name
    c.big()[0].unlink()
    info = c.merge(fmt)
    assert info.get("proxy") == "linked" and info["links"] == "1", info["log"]
    assert [p.name for p in c.big()] == [name]
    c.delete(pid)
    assert [p.name for p in c.big()] == [name], "an old proxy removed the new merge"
    c.delete(int(info["proxy_id"]))
    assert not c.big()
    c.intact()


def merged_again_unreadable(card, pid, fresh, fmt):
    """As above, but the camera cannot read the index while it merges again, so the old link
    survives. The new file must differ from the one that link describes."""
    c = fresh(card)
    old = c.big()[0]
    name, before = old.name, old.read_bytes()
    old.unlink()
    index = c.index("IDX") if c.index("IDX").exists() else c.index("BAK")
    saved = index.read_bytes()
    index.write_bytes(b"something else" * 8)
    info = c.merge(fmt)
    assert info.get("status") == "0" and info.get("proxy") == "link", info["log"]
    after = (c.root / "B/Synthesis" / name).read_bytes()
    assert after[:-16] == before, "only the stamp may differ"
    index.write_bytes(saved)
    c.delete(pid)
    assert [p.name for p in c.big()] == [name], "an old proxy removed the new merge"
    c.intact()


def card_ops(card, trace):
    return [line.split() for line in trace.read_text().splitlines()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("frames", type=Path, nargs=4)
    parser.add_argument("--second", type=Path, nargs=4, required=True, help="another series")
    parser.add_argument("--formats", choices=FORMATS, nargs="+", default=FORMATS)
    parser.add_argument("--sweep-format", choices=FORMATS, default="jpeg")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--stride", type=int, default=1, help="sweep every n-th card operation")
    args = parser.parse_args()
    sim = args.build.resolve() / "card_sim"
    Card.second = [p.resolve(strict=True) for p in args.second]
    sources = [p.resolve(strict=True) for p in args.frames]
    hashes = {p: digest(p) for p in sources + Card.second}
    failures = []

    with tempfile.TemporaryDirectory(prefix="merge-link-") as tmp:
        tmp = Path(tmp)
        serial = iter(range(1 << 20))

        def fresh(clone=None):
            root = tmp / f"card{next(serial)}"
            return Card(sim, root, clone=clone) if clone else Card(sim, root, sources)

        def check(label, test):
            try:
                test()
                return True
            except AssertionError as error:
                failures.append(f"{label}: {error}")
                print(f"FAIL {label}: {str(error)[:2000]}", flush=True)
                return False

        for fmt in args.formats:
            card = fresh()
            if not check(f"{fmt} merge and link", lambda: linked(card, fmt)):
                continue
            pid = proxy_id(card.proxies()[0])
            cases = scenarios(card, pid, fresh)
            if fmt != args.sweep_format:
                cases = cases[:2]
            passed = sum(check(f"{fmt} {case.__name__}", case) for case in cases)
            if fmt == args.sweep_format:
                passed += check(f"{fmt} two merges", lambda: two_merges(card, pid, fresh, fmt))
                passed += check(f"{fmt} merged again", lambda: merged_again(card, pid, fresh, fmt))
                passed += check(f"{fmt} merged again, index unreadable",
                                lambda: merged_again_unreadable(card, pid, fresh, fmt))
                cases += [None, None, None]
            print(f"{fmt}: merge, proxy and link ok; {passed}/{len(cases)} cases", flush=True)
            for path in tmp.iterdir():
                shutil.rmtree(path)

        fmt = args.sweep_format
        base = fresh()
        traced = fresh()
        trace = tmp / "merge.trace"
        info = traced.merge(fmt, FAULT_TRACE=trace)
        assert info.get("proxy") == "linked", info["log"]
        ops = card_ops(traced, trace)
        reference = digest(traced.big()[0])
        proxy_reference = digest(traced.proxies()[0])
        big_name = traced.big()[0].name
        # From the rename that commits the merged file to the last index operation.
        commit = next(int(op[0]) for op in ops if op[1] == "rename" and "\\Synthesis\\" in op[2])

        def merge_fault(n, kind, prior=None):
            c = fresh(prior or base)
            old = proxy_id(c.proxies()[0]) if prior else None
            c.merge(fmt, FAULT_AT=n, FAULT_KIND=kind, FAULT_SEED=n)
            c.intact()
            new = [p for p in c.proxies() if old is None or proxy_id(p) != old]
            complete = [p for p in new if digest(p) == proxy_reference]
            committed = [p for p in c.big() if p.name == big_name]
            if committed and kind == "power" and n > commit:
                assert digest(committed[0]) == reference, "the merged file is damaged"
            if old is not None:
                # The proxy of the file this name had before.
                c.delete(old)
                if n > commit:
                    assert [p for p in c.big() if p.name == big_name], \
                        "an old proxy removed the new merge"
            for p in new:
                had = [b.name for b in c.big()]
                c.delete(proxy_id(p))
                c.intact()
                if [b.name for b in c.big()] != had:
                    assert p in complete and not c.big(), "removed through an incomplete proxy"
            shutil.rmtree(c.root)

        # A merge that is made again while a link still names the file.
        prior = fresh()
        linked(prior, fmt)
        prior.big()[0].unlink()
        again = fresh(prior)
        again_trace = tmp / "again.trace"
        again.merge(fmt, FAULT_TRACE=again_trace)
        again_ops = card_ops(again, again_trace)
        again_commit = next(int(op[0]) for op in again_ops
                            if op[1] == "rename" and "\\Synthesis\\" in op[2])
        forget = [int(op[0]) for op in again_ops
                  if int(op[0]) < again_commit and op[1] == "create" and "EXTENSIONS" in op[2]]
        assert len(forget) == 2, "both banks are written before the commit"

        def again_fault(n):
            c = fresh(prior)
            old = proxy_id(c.proxies()[0])
            c.merge(fmt, FAULT_AT=n, FAULT_KIND="power", FAULT_SEED=n)
            before = [p.name for p in c.big()]
            c.delete(old)
            c.intact()
            assert [p.name for p in c.big()] == before, "an old proxy removed the new merge"
            shutil.rmtree(c.root)

        # The delete side: one of two linked merges.
        two = fresh()
        first = linked(two, fmt)
        info = two.merge_second(fmt)
        second = int(info["proxy_id"])
        names = [p.name for p in two.big()]
        assert len(names) == 2
        probe = fresh(two)
        delete_trace = tmp / "delete.trace"
        probe.delete(first, FAULT_TRACE=delete_trace)
        delete_ops = card_ops(probe, delete_trace)
        assert [p.name for p in probe.big()] == names[1:]

        def delete_fault(n, kind):
            c = fresh(two)
            c.delete(first, FAULT_AT=n, FAULT_KIND=kind, FAULT_SEED=n)
            c.intact()
            proxy_left = any(proxy_id(p) == first for p in c.proxies())
            left = [p.name for p in c.big()]
            assert left in (names, names[1:]), f"wrong file removed: {left}"
            assert not (proxy_left and left != names), "removed although the proxy is there"
            # The camera starts again: a delete is never repeated by itself.
            c.delete()
            assert [p.name for p in c.big()] == left, "removed without a delete"
            # The other link survives the fault.
            c.delete(second)
            c.intact()
            assert names[1] not in [p.name for p in c.big()], "the other link was lost"
            assert (names[0] in [p.name for p in c.big()]) == (names[0] in left)
            shutil.rmtree(c.root)

        jobs = []
        for n in range(commit, len(ops) + 1, args.stride):
            for kind in KINDS:
                jobs.append((f"merge {kind} at {n} {ops[n - 1][1:3]}", merge_fault, (n, kind)))
        for n in range(forget[0], again_commit + 4, args.stride):
            jobs.append((f"merged again, power at {n}", again_fault, (n,)))
        for n in range(1, len(delete_ops) + 1, args.stride):
            for kind in KINDS:
                jobs.append((f"delete {kind} at {n} {delete_ops[n - 1][1:3]}", delete_fault, (n, kind)))
        print(f"sweep ({fmt}): {len(ops) - commit + 1} merge operations from the commit, "
              f"{again_commit + 4 - forget[0]} around the purge, {len(delete_ops)} delete operations, "
              f"{len(jobs)} runs", flush=True)
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            results = list(pool.map(lambda job: check(job[0], lambda: job[1](*job[2])), jobs))
        print(f"sweep: {sum(results)}/{len(results)} held", flush=True)

    assert all(digest(p) == h for p, h in hashes.items()), "a source NEF changed"
    print(f"link_e2e: {'FAIL' if failures else 'OK'} ({len(failures)} failures)")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
