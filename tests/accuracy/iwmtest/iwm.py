"""Brumby IWMTest 1.0 result layout shared by live and historical captures."""
from hashlib import sha256

BASE = 0x337B
SLOTS = 180
GROUPS = [f"status-{i:02x}" for i in range(16)] + ["write", "read", "command-08", "command-0d"]
TABLE_HASH = "a1d72171d36e0340c0a136102dc2867fdafb04fe7e5ef2a206e810e4c7ca6ffb"


def decode(manifest, data, tables, screen):
    """Validate every screen cell before returning any measurements."""
    if len(data) != SLOTS or sha256(tables).hexdigest() != TABLE_HASH:
        raise ValueError("unexpected result length or IWMTest tables")
    lines = screen.splitlines()
    if len(lines) < 20 or "Test Results:" not in lines[8] or any(len(s) < 76 for s in lines[10:20]):
        raise ValueError("incomplete results screen")
    observations = {}
    for i, actual in enumerate(data):
        group, col = divmod(i, 9)
        mark = lines[10 + group % 10][19 + 40 * (group // 10) + 2 * col]
        if not tables[i]:
            if mark != " ":
                raise ValueError(f"unexpected screen mark at unused slot {i}")
            continue
        key = f"{GROUPS[group]}.{col+1}"
        lo, hi = tables[SLOTS+i], tables[2*SLOTS+i]
        spec = manifest["checks"].get(key)
        if not spec or spec["range"] != [lo, hi]:
            raise ValueError(f"manifest disagrees with tables at slot {i}")
        if mark not in ("DE" if lo <= actual <= hi else "X\x18"):
            raise ValueError(f"screen disagrees at {key} (slot {i})")
        evidence = dict(address=f"${BASE+i:04X}", slot=i, mark=mark)
        observations[key] = dict(actual=actual, evidence=evidence)
    if len(observations) != 67 or observations.keys() != manifest["checks"].keys():
        raise ValueError("expected exactly 67 active checks")
    return observations
