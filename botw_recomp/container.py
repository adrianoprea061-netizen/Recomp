"""NSP (PFS0), ticket and NCA handling. Only decrypts content the user already owns,
using keys the user supplies."""
import struct
from pathlib import Path

try:
    from Crypto.Cipher import AES
    def _ecb_dec(k, d): return AES.new(k, AES.MODE_ECB).decrypt(d)
    def _ecb_enc(k, d): return AES.new(k, AES.MODE_ECB).encrypt(d)
    def _ctr(k, iv): return AES.new(k, AES.MODE_CTR, nonce=b"", initial_value=iv)
except ImportError:  # fallback: 'cryptography'
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    def _ecb_dec(k, d): return Cipher(algorithms.AES(k), modes.ECB()).decryptor().update(d)
    def _ecb_enc(k, d): return Cipher(algorithms.AES(k), modes.ECB()).encryptor().update(d)
    class _C:
        def __init__(s, k, iv): s.d = Cipher(algorithms.AES(k), modes.CTR(iv)).decryptor()
        def decrypt(s, data): return s.d.update(data)
    def _ctr(k, iv): return _C(k, iv)


class RawFile:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.f.seek(0, 2)
        self.size = self.f.tell()

    def read_at(self, off, size):
        self.f.seek(off)
        return self.f.read(size)


class Slice:
    def __init__(self, src, off, size):
        self.src, self.off, self.size = src, off, size

    def read_at(self, off, size):
        return self.src.read_at(self.off + off, size)


class PFS0:
    def __init__(self, src, base=0):
        hdr = src.read_at(base, 16)
        magic, n, strsz, _ = struct.unpack("<4sIII", hdr)
        if magic != b"PFS0":
            raise ValueError("not a PFS0 container")
        ents = [struct.unpack("<QQII", src.read_at(base + 16 + 24 * i, 24)) for i in range(n)]
        strtab = src.read_at(base + 16 + 24 * n, strsz)
        data0 = base + 16 + 24 * n + strsz
        self.src, self.files = src, {}
        for off, size, noff, _ in ents:
            name = strtab[noff:strtab.index(b"\0", noff)].decode()
            self.files[name] = (data0 + off, size)

    def read(self, name):
        off, size = self.files[name]
        return self.src.read_at(off, size)

    def slice(self, name):
        off, size = self.files[name]
        return Slice(self.src, off, size)


# ---------- crypto helpers ----------
def xts_decrypt(key32, data, sector0=0, sector_size=0x200):
    k1, k2 = key32[:16], key32[16:]
    out = bytearray()
    mask = (1 << 128) - 1
    for s in range(len(data) // sector_size):
        sec = data[s * sector_size:(s + 1) * sector_size]
        t = int.from_bytes(_ecb_enc(k2, (sector0 + s).to_bytes(16, "big")), "little")
        for i in range(0, sector_size, 16):
            x = int.from_bytes(sec[i:i + 16], "little") ^ t
            y = int.from_bytes(_ecb_dec(k1, x.to_bytes(16, "little")), "little") ^ t
            out += y.to_bytes(16, "little")
            t <<= 1
            if t >> 128:
                t = (t & mask) ^ 0x87
    return bytes(out)


def ctr_decrypt(key, section_ctr8, abs_off, data):
    assert abs_off % 16 == 0
    iv = section_ctr8[::-1] + (abs_off >> 4).to_bytes(8, "big")
    return _ctr(key, iv).decrypt(data)


# ---------- tickets ----------
_SIG = {0x10000: 0x200, 0x10001: 0x100, 0x10002: 0x3C, 0x10003: 0x200, 0x10004: 0x100, 0x10005: 0x3C}


def parse_ticket(data):
    sig_type = struct.unpack_from("<I", data, 0)[0]
    body = (4 + _SIG[sig_type] + 0x3F) & ~0x3F
    key_type = data[body + 0x141]
    return {"rights_id": data[body + 0x160:body + 0x170],
            "enc_titlekey": data[body + 0x40:body + 0x50],
            "type": key_type, "mkrev": data[body + 0x145]}


def decrypt_titlekey(keys, ticket, kg):
    if ticket["type"] != 0:
        raise SystemExit("This ticket is personalized (console-unique, RSA wrapped). Use a common/"
                         "standard ticket NSP, or export the title key from your console.")
    n = f"titlekek_{kg:02x}"
    kek = keys.get(n) if keys.has(n) else _ecb_dec(keys.get(f"master_key_{kg:02x}"), keys.get("titlekek_source"))
    return _ecb_dec(kek, ticket["enc_titlekey"])


def key_area_key(keys, kg, idx):
    name = ("application", "ocean", "system")[idx]
    n = f"key_area_key_{name}_{kg:02x}"
    if keys.has(n):
        return keys.get(n)
    master = keys.get(f"master_key_{kg:02x}")
    kek = _ecb_dec(master, keys.get("aes_kek_generation_source"))
    src = _ecb_dec(kek, keys.get(f"key_area_key_{name}_source"))
    return _ecb_dec(src, keys.get("aes_key_generation_source"))


# ---------- NCA ----------
class Section:
    def __init__(self, nca, idx, start, end, fsh):
        self.nca, self.idx, self.start, self.size = nca, idx, start, end - start
        self.fs_type, self.hash_type, self.enc = fsh[2], fsh[3], fsh[4]
        self.fsh = fsh
        self.ctr = fsh[0x140:0x148]

    def read_at(self, off, size):
        if self.enc == 1:
            return self.nca.src.read_at(self.start + off, size)
        if self.enc != 3:
            raise SystemExit(f"section {self.idx}: encryption type {self.enc} unsupported "
                             f"(4 = BKTR patch section; see README roadmap)")
        a = self.start + off
        a0 = a & ~0xF
        pre = a - a0
        n = (pre + size + 15) & ~15
        raw = self.nca.src.read_at(a0, n)
        return ctr_decrypt(self.nca.ctr_key, self.ctr, a0, raw)[pre:pre + size]

    def pfs0_offset(self):
        return struct.unpack_from("<Q", self.fsh, 0x40)[0]

    def romfs_data_range(self):
        return struct.unpack_from("<QQ", self.fsh, 0x90)  # IVFC level 5 (file data level)


class NCA:
    def __init__(self, src, keys, tickets):
        self.src = src
        hdr = xts_decrypt(keys.get("header_key"), src.read_at(0, 0xC00))
        if hdr[0x200:0x204] != b"NCA3":
            raise ValueError("unsupported NCA version " + repr(hdr[0x200:0x204]))
        self.hdr = hdr
        self.content_type = hdr[0x205]
        self.size = struct.unpack_from("<Q", hdr, 0x208)[0]
        self.title_id = struct.unpack_from("<Q", hdr, 0x210)[0]
        kg = max(hdr[0x206], hdr[0x220])
        self.kg = max(kg - 1, 0)
        self.rights_id = hdr[0x230:0x240]
        if any(self.rights_id):
            t = tickets.get(self.rights_id)
            if t is None:
                raise SystemExit(f"NCA needs a ticket for rights id {self.rights_id.hex()}; "
                                 f"include the .tik in the NSP")
            self.ctr_key = decrypt_titlekey(keys, t, self.kg)
        else:
            kak = key_area_key(keys, self.kg, hdr[0x207])
            area = _ecb_dec(kak, hdr[0x300:0x340])
            self.ctr_key = area[0x20:0x30]
        self.sections = {}
        for i in range(4):
            s, e = struct.unpack_from("<II", hdr, 0x240 + 0x10 * i)
            if e:
                fsh = hdr[0x400 + 0x200 * i:0x600 + 0x200 * i]
                self.sections[i] = Section(self, i, s * 0x200, e * 0x200, fsh)


def open_nsp(path, keys):
    raw = RawFile(path)
    pfs = PFS0(raw)
    tickets = {}
    for name in pfs.files:
        if name.endswith(".tik"):
            t = parse_ticket(pfs.read(name))
            tickets[t["rights_id"]] = t
    return raw, pfs, tickets


def find_program_nca(raw, pfs, tickets, keys):
    best = None
    for name, (off, size) in pfs.files.items():
        if not name.endswith(".nca") or name.endswith(".cnmt.nca"):
            continue
        try:
            nca = NCA(Slice(raw, off, size), keys, tickets)
        except ValueError:
            continue
        if nca.content_type == 0 and (best is None or nca.size > best.size):
            best = nca
    if best is None:
        raise SystemExit("no Program NCA found in this NSP (is it a DLC/update-only package?)")
    return best


def open_exefs(nca):
    for s in nca.sections.values():
        if s.fs_type == 1:
            try:
                p = PFS0(s, s.pfs0_offset())
            except ValueError:
                continue
            if "main" in p.files:
                return p
    raise SystemExit("Program NCA has no ExeFS section with a 'main' NSO")


def dump_romfs_blob(nca, out_path, chunk=16 << 20):
    for s in nca.sections.values():
        if s.fs_type == 0 and s.enc in (1, 3):
            off, size = s.romfs_data_range()
            with open(out_path, "wb") as f:
                done = 0
                while done < size:
                    n = min(chunk, size - done)
                    f.write(s.read_at(off + done, n))
                    done += n
            return True
    return False
