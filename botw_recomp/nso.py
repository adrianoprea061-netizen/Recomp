"""NSO loader: LZ4 segments, relocation, imports, function-start hints."""
import struct


def lz4_block(src, out_size):
    out = bytearray()
    i, n = 0, len(src)
    while i < n:
        tok = src[i]; i += 1
        lit = tok >> 4
        if lit == 15:
            while True:
                b = src[i]; i += 1; lit += b
                if b != 255:
                    break
        out += src[i:i + lit]; i += lit
        if i >= n:
            break
        off = src[i] | (src[i + 1] << 8); i += 2
        ml = tok & 15
        if ml == 15:
            while True:
                b = src[i]; i += 1; ml += b
                if b != 255:
                    break
        ml += 4
        s = len(out) - off
        if off == 0 or s < 0:
            raise ValueError("corrupt LZ4 stream")
        if off >= ml:
            out += out[s:s + ml]
        else:
            out += (bytes(out[s:]) * (ml // off + 1))[:ml]
    if len(out) != out_size:
        raise ValueError(f"LZ4 size mismatch {len(out)} != {out_size}")
    return bytes(out)


class NSO:
    def __init__(self, data, base=0x08000000):
        if data[:4] != b"NSO0":
            raise ValueError("not an NSO")
        flags = struct.unpack_from("<I", data, 0xC)[0]
        segs = [struct.unpack_from("<III", data, 0x10 + 0x10 * i) for i in range(3)]
        bss = struct.unpack_from("<I", data, 0x3C)[0]
        comp = struct.unpack_from("<III", data, 0x60)
        self.build_id = data[0x40:0x60].hex()
        self.base = base
        end = max(m + s for _, m, s in segs) + bss
        end = (end + 0xFFF) & ~0xFFF
        img = bytearray(end)
        for i, (fo, mo, sz) in enumerate(segs):
            raw = data[fo:fo + comp[i]] if (flags >> i) & 1 else data[fo:fo + sz]
            if (flags >> i) & 1:
                raw = lz4_block(raw, sz)
            img[mo:mo + sz] = raw
        self.image = img
        self.text = (segs[0][1], segs[0][1] + segs[0][2])
        self.ro = (segs[1][1], segs[1][1] + segs[1][2])
        self.data = (segs[2][1], segs[2][1] + segs[2][2])
        self.imports = {}      # guest address of GOT slot -> symbol name
        self.reloc_ptrs = []   # image offsets that hold pointers (RELATIVE relocs)
        self._relocate()

    def u32(self, o): return struct.unpack_from("<I", self.image, o)[0]
    def i32(self, o): return struct.unpack_from("<i", self.image, o)[0]
    def u64(self, o): return struct.unpack_from("<Q", self.image, o)[0]

    def _relocate(self):
        mod = self.u32(4)
        if self.image[mod:mod + 4] != b"MOD0":
            self.eh_hdr = None
            return
        dyn = mod + self.i32(mod + 4)
        self.eh_hdr = (mod + self.i32(mod + 0x10), mod + self.i32(mod + 0x14))
        tags, p = {}, dyn
        while True:
            t, v = struct.unpack_from("<QQ", self.image, p)
            if t == 0:
                break
            tags[t] = v
            p += 16
        symtab, strtab = tags.get(6), tags.get(5)
        rels = []
        if 7 in tags:
            rels.append((tags[7], tags.get(8, 0)))
        if 23 in tags:
            rels.append((tags[23], tags.get(2, 0)))
        for start, size in rels:
            for o in range(start, start + size, 24):
                off, info, addend = struct.unpack_from("<QQq", self.image, o)
                typ, sym = info & 0xFFFFFFFF, info >> 32
                if typ == 0x403:                       # R_AARCH64_RELATIVE
                    struct.pack_into("<Q", self.image, off, self.base + addend)
                    self.reloc_ptrs.append(off)
                elif typ in (0x101, 0x401, 0x402) and symtab:  # ABS64 / GLOB_DAT / JUMP_SLOT
                    so = symtab + 24 * sym
                    nameoff, _, _, shndx, value, _ = struct.unpack_from("<IBBHQQ", self.image, so)
                    if shndx != 0 and value:
                        struct.pack_into("<Q", self.image, off, self.base + value + addend)
                        self.reloc_ptrs.append(off)
                    else:
                        e = self.image.index(b"\0", strtab + nameoff)
                        self.imports[self.base + off] = bytes(self.image[strtab + nameoff:e]).decode()

    def eh_function_starts(self):
        """Function starts from .eh_frame_hdr's binary-search table (when present)."""
        if not self.eh_hdr:
            return []
        o = self.eh_hdr[0]
        ver, pe, ce, te = self.image[o:o + 4]
        if (ver, ce, te) != (1, 0x03, 0x3B):
            return []
        count = self.u32(o + 8)
        return [self.base + o + self.i32(o + 12 + 8 * i) for i in range(count)]

    def reloc_text_pointers(self):
        lo, hi = self.base + self.text[0], self.base + self.text[1]
        out = set()
        for off in self.reloc_ptrs:
            v = self.u64(off)
            if lo <= v < hi and v % 4 == 0:
                out.add(v)
        return out
