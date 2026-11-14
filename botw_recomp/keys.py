"""Loads the user's own prod.keys. Nothing is bundled with this tool."""
from pathlib import Path


class Keys:
    def __init__(self, d):
        self.d = d

    def has(self, name):
        return name in self.d

    def get(self, name):
        v = self.d.get(name)
        if v is None:
            raise KeyError(f"prod.keys is missing '{name}'. Dump fresh keys from your own console "
                           f"(Lockpick_RCM) and make sure they match your firmware version.")
        return bytes.fromhex(v)

    def newest_master_generation(self):
        n = -1
        for k in self.d:
            if k.startswith("master_key_") and len(k) == 13:
                try:
                    n = max(n, int(k[-2:], 16))
                except ValueError:
                    pass
        return n


def load_keys(path):
    d = {}
    for line in Path(path).read_text(errors="ignore").splitlines():
        line = line.strip()
        if not line or line[0] in "#;" or "=" not in line:
            continue
        k, v = line.split("=", 1)
        d[k.strip().lower()] = v.strip().lower()
    return Keys(d)


def check_firmware(fw_dir, keys):
    """Light sanity check of the user's firmware dump (folder of .nca files)."""
    fw = Path(fw_dir)
    if not fw.is_dir():
        raise SystemExit(f"firmware folder not found: {fw}")
    ncas = list(fw.rglob("*.nca"))
    if not ncas:
        raise SystemExit(f"no .nca files in {fw}: point --firmware at your extracted firmware dump")
    return {"nca_count": len(ncas), "newest_master_key_in_prod_keys": keys.newest_master_generation()}
