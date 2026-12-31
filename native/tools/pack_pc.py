"""Make the private 51-file test input from an installed KOTOR I PC copy."""
import argparse
from pathlib import Path
import struct
import zlib


def child(folder, name):
    matches = [f for f in folder.iterdir() if f.name.casefold() == name.casefold()]
    if len(matches) != 1:
        raise ValueError(f"Missing or ambiguous {name}")
    return matches[0]


def get_files(root):
    key = child(root, "chitin.key").read_bytes()
    data = child(root, "data")
    modules = child(root, "modules")
    yield key
    yield child(root, "dialog.tlk").read_bytes()
    for name in ("2da.bif", "layouts.bif"):
        yield child(data, name).read_bytes()
    for name in ("end_m01aa.rim", "end_m01aa_s.rim"):
        yield child(modules, name).read_bytes()
    if key[:8] != b"KEY V1  ":
        raise ValueError("Expected PC KEY V1")
    count, off = struct.unpack_from("<I4xI", key, 12)
    index = {}
    if count > (len(key) - off) // 22:
        raise ValueError("Truncated KEY")
    for i in range(count):
        name, kind, rid = struct.unpack_from("<16sHI", key, off + 22*i)
        index[(name.split(b"\0")[0].lower(), kind)] = rid
    with child(data, "models.bif").open("rb") as model:
        header = model.read(20)
        if header[:8] != b"BIFFV1  ":
            raise ValueError("Expected PC BIFF V1")
        n, _, base = struct.unpack_from("<III", header, 8)
        for suffix in "01a 02a 03a 04a 05a 06a 06b 07a 07b 08a 08b 08c 08d 09 10".split():
            for kind in (2002, 3008, 2016):
                rid = index[(("m01aa_"+suffix).encode(),kind)]
                slot = rid & 0xfffff
                if slot >= n:
                    raise ValueError("Invalid model index")
                model.seek(base + 16*slot)
                actual, pos, size, typ = struct.unpack("<IIII",model.read(16))
                if actual != rid or typ != kind or not 0 < size <= 32*1024**2:
                    raise ValueError("Wrong model archive")
                model.seek(pos)
                blob = model.read(size)
                if len(blob) != size:
                    raise ValueError("Truncated model")
                yield blob


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    files = list(get_files(args.game))
    if len(files) != 51 or sum(map(len,files)) > 96*1024**2:
        raise ValueError("Wrong PC pack size")
    with args.out.open("xb") as f:
        f.write(struct.pack("<8sI",b"K1PC0002",len(files)))
        for payload in files:
            if not 0 < len(payload) <= 32*1024**2:
                raise ValueError("Invalid payload")
            f.write(struct.pack("<II",len(payload),zlib.crc32(payload)))
            f.write(payload)
    print("Private test input only. Do not commit or redistribute.")


if __name__ == "__main__":
    main()
