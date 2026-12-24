#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""LZ-pack two big constant tables of firmware/src for dsp.c lz_unpack: the boot splash's run-length data
(splash_img.h) and the 128 DX7 voices (dx7_rom.h, in blocks of 8 voices, so one voice needs only 1 KB).
The source headers stay the originals; their raw arrays are no longer referenced, so they are not linked."""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = ROOT / "firmware" / "src"


def lz_pack_fn():
    text = (ROOT / "tools" / "gen_tables.py").read_text()
    ns = {}
    exec(re.search(r"^def lz_pack.*?(?=^\S)", text, re.M | re.S)[0], ns)
    return ns["lz_pack"]


def table(name, var):
    body = re.search(var + r"\b[^=]*=\s*\{(.*?)\};", (SRC / name).read_text(), re.S)[1]
    body = re.sub(r"/\*.*?\*/|//[^\n]*", "", body, flags=re.S)
    return bytes(int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", body))


def unpack(b, n):
    o, i = bytearray(), 0
    while len(o) < n:
        c, i = b[i], i + 1
        if c < 0x80:
            o += b[i:i + c + 1]
            i += c + 1
        else:
            d = (b[i] | b[i + 1] << 8) + 1
            i += 2
            for _ in range((c & 0x7F) + 3):
                o.append(o[-d])
    return bytes(o)


def c_array(name, data):
    rows = [", ".join(str(x) for x in data[k:k + 24]) for k in range(0, len(data), 24)]
    return f"static const uint8_t {name}[{len(data)}] = {{\n    " + ",\n    ".join(rows) + "}; \n"


def main(out):
    lz = lz_pack_fn()
    splash = table("splash_img.h", "SPLASH_RLE")
    packed = lz(splash)
    assert unpack(packed, len(splash)) == splash
    dx7 = table("dx7_rom.h", "DX7_ROM")
    assert len(dx7) == 128 * 128
    blocks, offs = bytearray(), []
    for k in range(0, len(dx7), 1024):
        offs.append(len(blocks))
        p = lz(dx7[k:k + 1024])
        assert unpack(p, 1024) == dx7[k:k + 1024]
        blocks += p
    (out / "splash_lz.h").write_text(f"#define SPLASH_RLE_N {len(splash)}u\n" + c_array("SPLASH_LZ", packed))
    (out / "dx7_lz.h").write_text("static const uint16_t DX7_LZ_OFF[16] = {" + ", ".join(map(str, offs)) + "};\n"
                                  + c_array("DX7_LZ", blocks))
    print(f"packed: splash {len(splash)} -> {len(packed)} B, DX7 {len(dx7)} -> {len(blocks) + 32} B")


if __name__ == "__main__":
    main(pathlib.Path(sys.argv[1]))
