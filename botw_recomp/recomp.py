"""Pipeline: NSP + prod.keys (+ firmware) -> ExeFS -> NSO -> function discovery -> C++."""
import argparse, bisect, collections, shutil, sys
from pathlib import Path

from . import __version__
from .a64 import lift, sx
from .keys import load_keys, check_firmware
from .nso import NSO


def discover(nso, extra=()):
    base = nso.base
    t0, t1 = nso.text
    n = (t1 - t0) // 4
    words = memoryview(nso.image)[t0:t0 + n * 4].cast("I")
    lo, hi = base + t0, base + t0 + n * 4
    starts = {lo}
    starts.update(a for a in nso.eh_function_starts() if lo <= a < hi)
    starts.update(a for a in nso.reloc_text_pointers() if lo <= a < hi)
    starts.update(a for a in extra if lo <= a < hi)
    bl_idx, b_idx = [], []
    for i in range(n):
        top = words[i] >> 26
        if top == 0x25:
            bl_idx.append(i)
        elif top == 5:
            b_idx.append(i)
    for i in bl_idx:
        t = lo + 4 * i + sx(words[i] & 0x3FFFFFF, 26) * 4
        if lo <= t < hi:
            starts.add(t)
    for _ in range(4):                       # tail-call targets that leave their function
        srt = sorted(starts)
        new = set()
        for i in b_idx:
            a = lo + 4 * i
            t = a + sx(words[i] & 0x3FFFFFF, 26) * 4
            j = bisect.bisect_right(srt, a) - 1
            fs, fe = srt[j], (srt[j + 1] if j + 1 < len(srt) else hi)
            if lo <= t < hi and not (fs <= t < fe) and t not in starts:
                new.add(t)
        if not new:
            break
        starts |= new
    return sorted(starts), words, lo, hi


def emit_function(start, end, words, lo, starts, stats):
    insns = []
    for a in range(start, end, 4):
        w = words[(a - lo) // 4]
        l = lift(w, a)
        stats[l.mn if l.kind != "unimpl" else f"UNIMPL op={(w >> 24) & 0xFF:02x}"] += 1
        insns.append((a, l))
    uses_br = any(l.kind == "br" for _, l in insns)
    labels = set()
    for a, l in insns:
        if l.kind in ("b", "cb") and start <= l.target < end:
            labels.add(l.target)
        if uses_br and l.kind in ("b", "cb", "ret", "br") and a + 4 < end:
            labels.add(a + 4)

    def jump(t):
        if start <= t < end:
            return f"goto L_{t:x};"
        if t in starts:
            return f"f_{t:x}(c); return;"
        return f"rt_call(c, 0x{t:x}ull); return;"

    out = [f"void f_{start:x}(Ctx& c) {{"]
    for a, l in insns:
        if a in labels:
            out.append(f"L_{a:x}:;")
        k = l.kind
        if k in ("seq", "unimpl"):
            out += l.lines
        elif k == "b":
            out.append(jump(l.target))
        elif k == "cb":
            out.append(f"if ({l.cond}) {{ {jump(l.target)} }}")
        elif k == "bl":
            call = f"f_{l.target:x}(c);" if l.target in starts else f"rt_call(c, 0x{l.target:x}ull);"
            out.append(f"c.x[30] = 0x{a + 4:x}ull; {call}")
        elif k == "ret":
            out.append("return;")
        elif k == "br":
            cases = " ".join(f"case 0x{t:x}ull: goto L_{t:x};" for t in sorted(labels))
            out.append(f"{{ uint64_t t = c.x[{l.reg}]; switch (t) {{ {cases} default: rt_call(c, t); return; }} }}")
    last = insns[-1][1].kind if insns else "ret"
    if last not in ("b", "ret", "br"):
        out.append(f"f_{end:x}(c);" if end in starts else f"RT_UNIMPL(c, 0x{end:x}ull, 0u);")
    out.append("}")
    return "\n".join(out)


def recompile_image(nso, outdir, funcs_per_file=400, limit=None):
    outdir = Path(outdir)
    (outdir / "src").mkdir(parents=True, exist_ok=True)
    starts, words, lo, hi = discover(nso)
    if limit:
        starts = starts[:limit]
    sset = set(starts)
    stats = collections.Counter()
    protos = []
    for part, i in enumerate(range(0, len(starts), funcs_per_file)):
        chunk = starts[i:i + funcs_per_file]
        body = ['#include "botw_rt.h"', '#include "functions.h"', ""]
        for s in chunk:
            j = bisect.bisect_right(starts, s)
            end = starts[j] if j < len(starts) else hi
            body.append(emit_function(s, end, words, lo, sset, stats))
            protos.append(f"void f_{s:x}(Ctx& c);")
        (outdir / "src" / f"part_{part:04d}.cpp").write_text("\n".join(body) + "\n")
    (outdir / "src" / "functions.h").write_text('#include "botw_rt.h"\n' + "\n".join(protos) + "\n")
    reg = ['#include "botw_rt.h"', '#include "functions.h"', "void rt_register_all() {"]
    reg += [f"  rt_register(0x{s:x}ull, f_{s:x});" for s in starts]
    reg.append("}")
    (outdir / "src" / "table.cpp").write_text("\n".join(reg) + "\n")
    (outdir / "imports.txt").write_text("".join(f"0x{a:x} {n}\n" for a, n in sorted(nso.imports.items())))
    total = sum(stats.values())
    bad = sum(v for k, v in stats.items() if k.startswith("UNIMPL"))
    print(f"functions: {len(starts)}  instructions: {total}  lifted: {total - bad} ({100 * (total - bad) / max(total, 1):.1f}%)")
    for k, v in stats.most_common(12):
        if k.startswith("UNIMPL"):
            print(f"  not yet lifted: {k}  x{v}")
    return stats


def main(argv=None):
    ap = argparse.ArgumentParser(prog="botw_recomp", description="Static recompiler front-end for your own BOTW dump")
    ap.add_argument("--keys", required=True, help="your prod.keys")
    ap.add_argument("--firmware", required=True, help="folder with your extracted firmware (.nca files)")
    ap.add_argument("--nsp", required=True, help="base game NSP")
    ap.add_argument("--update", help="update NSP (its ExeFS is used if given)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--base-addr", type=lambda x: int(x, 0), default=0x08000000)
    ap.add_argument("--extract-only", action="store_true", help="stop after ExeFS extraction")
    ap.add_argument("--romfs", action="store_true", help="also dump the base game's RomFS data level")
    ap.add_argument("--funcs-per-file", type=int, default=400)
    ap.add_argument("--limit", type=int, help="only lift the first N functions (quick test)")
    a = ap.parse_args(argv)

    from .container import open_nsp, find_program_nca, open_exefs, dump_romfs_blob
    keys = load_keys(a.keys)
    print("firmware:", check_firmware(a.firmware, keys))
    out = Path(a.out)
    (out / "exefs").mkdir(parents=True, exist_ok=True)

    chosen = None
    for label, path in (("update", a.update), ("base", a.nsp)):
        if not path:
            continue
        raw, pfs, tickets = open_nsp(path, keys)
        nca = find_program_nca(raw, pfs, tickets, keys)
        print(f"{label}: program NCA title {nca.title_id:016x}, key generation {nca.kg}")
        if label == "base" and a.romfs:
            print("RomFS dumped" if dump_romfs_blob(nca, out / "romfs.bin") else "no plain RomFS section")
        if chosen is None:
            chosen = open_exefs(nca)
    for name in chosen.files:
        (out / "exefs" / name).write_bytes(chosen.read(name))
    print("ExeFS files:", ", ".join(chosen.files))
    if a.extract_only:
        return 0
    nso = NSO(chosen.read("main"), base=a.base_addr)
    print(f"main NSO: build id {nso.build_id[:16]}..., image {len(nso.image) >> 20} MiB, "
          f"{len(nso.imports)} imports, {len(nso.reloc_ptrs)} relocated pointers")
    (out / "image.bin").write_bytes(bytes(nso.image))
    recompile_image(nso, out, a.funcs_per_file, a.limit)
    rt = Path(__file__).resolve().parent.parent / "runtime"
    shutil.copytree(rt, out / "runtime", dirs_exist_ok=True)
    print(f"done -> {out}  (build with: cmake -S {out}/runtime -B {out}/build)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
