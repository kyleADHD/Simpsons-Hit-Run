"""Extracts every static texture from the game's Pure3D (.p3d) files as PNG.

The output uses the texture pack layout the game looks for (see
src/libs/pure3d/p3d/texture.cpp):

    <out>\\<archive>\\<texture>.png

where <archive> is the .p3d file name without its extension and <texture> is
the texture name with any image extension removed. Only the top mip level of
2D textures is written. Needs Pillow for the DXT-compressed images.

    python -I extract_textures.py <game folder>\\art <out folder>
"""

import io
import os
import struct
import sys

from PIL import Image

P3D_SIGNATURE = 0xFF443350
TEXTURE = 0x00019000
IMAGE = 0x00019001
IMAGE_DATA = 0x00019002

# tImageHandler::Format
IMG_RAW, IMG_PNG, IMG_TGA, IMG_BMP = 0, 1, 2, 3
IMG_DXT, IMG_DXT1, IMG_DXT3, IMG_DXT5 = 5, 6, 8, 10

PDDI_USAGE_STATIC = 0
IMAGE_EXTENSIONS = (".bmp", ".tga", ".png", ".dds", ".jpg", ".tif", ".psd")
BAD_CHARS = set('<>:"/\\|?*')


def file_stem(name):
    """Matches TextureFileStem in texture.cpp."""
    base, ext = os.path.splitext(name)
    if ext.lower() in IMAGE_EXTENSIONS:
        name = base
    name = "".join("_" if c in BAD_CHARS or ord(c) < 32 else c for c in name)
    return name or "unnamed"


class Reader:
    def __init__(self, data, pos=0):
        self.data = data
        self.pos = pos

    def u32(self):
        value = struct.unpack_from("<I", self.data, self.pos)[0]
        self.pos += 4
        return value

    def pstring(self):
        length = self.data[self.pos]
        raw = self.data[self.pos + 1:self.pos + 1 + length]
        self.pos += 1 + length
        return raw.split(b"\0", 1)[0].decode("latin-1")


def chunks(data, start, end):
    """Yields (id, data start, data end, children start, chunk end)."""
    pos = start
    while pos + 12 <= end:
        cid, data_size, total = struct.unpack_from("<III", data, pos)
        if total < 12 or pos + total > end:
            return
        yield cid, pos + 12, pos + data_size, pos + data_size, pos + total
        pos += total


def decode_image(fmt, payload, width, height):
    if fmt in (IMG_PNG, IMG_TGA, IMG_BMP):
        return Image.open(io.BytesIO(payload)).convert("RGBA")
    if fmt in (IMG_DXT, IMG_DXT1, IMG_DXT3, IMG_DXT5):
        if payload[:4] == b"DDS ":
            return Image.open(io.BytesIO(payload)).convert("RGBA")
        codec = {IMG_DXT1: "DXT1", IMG_DXT3: "DXT3", IMG_DXT5: "DXT5"}.get(fmt, "DXT1")
        return Image.frombytes("RGBA", (width, height), payload, "bcn",
                               {"DXT1": 1, "DXT3": 2, "DXT5": 3}[codec])
    raise ValueError(f"image format {fmt}")


def read_texture(data, start, end):
    """Returns (name, usage, top mip image) for a texture chunk."""
    r = Reader(data, start)
    name = r.pstring()
    r.u32()  # version
    width, height = r.u32(), r.u32()
    r.u32(); r.u32(); r.u32(); r.u32()  # bpp, alpha depth, mip count, type
    usage = r.u32()
    for cid, ds, de, cs, ce in chunks(data, end, end_of_chunk(data, start)):
        if cid != IMAGE:
            continue
        ir = Reader(data, ds)
        ir.pstring()
        ir.u32()  # version
        iw, ih = ir.u32(), ir.u32()
        ir.u32(); ir.u32(); ir.u32()  # bpp, palettized, alpha
        fmt = ir.u32()
        for did, dds, dde, dcs, dce in chunks(data, cs, ce):
            if did == IMAGE_DATA:
                size = struct.unpack_from("<I", data, dds)[0]
                payload = data[dds + 4:dds + 4 + size]
                return name, usage, decode_image(fmt, payload, iw, ih)
        break
    return name, usage, None


_ends = {}


def end_of_chunk(data, data_start):
    return _ends[data_start]


def walk(data, start, end, found):
    for cid, ds, de, cs, ce in chunks(data, start, end):
        _ends[ds] = ce
        if cid == TEXTURE:
            found.append((ds, de))
        else:
            walk(data, cs, ce, found)


def extract(art_root, out_root):
    written = skipped = failed = 0
    seen = set()
    for folder, _, files in os.walk(art_root):
        for filename in sorted(files):
            if not filename.lower().endswith(".p3d"):
                continue
            path = os.path.join(folder, filename)
            with open(path, "rb") as fh:
                data = fh.read()
            if len(data) < 12 or struct.unpack_from("<I", data)[0] != P3D_SIGNATURE:
                continue
            archive = os.path.splitext(filename)[0]
            _ends.clear()
            found = []
            header_size = struct.unpack_from("<I", data, 4)[0]
            walk(data, header_size, len(data), found)
            for ds, de in found:
                try:
                    name, usage, image = read_texture(data, ds, de)
                except Exception as error:  # noqa: BLE001 - report and carry on
                    print(f"{path}: {error}", file=sys.stderr)
                    failed += 1
                    continue
                if image is None or usage != PDDI_USAGE_STATIC:
                    skipped += 1
                    continue
                key = (archive.lower(), file_stem(name).lower())
                if key in seen:
                    continue
                seen.add(key)
                target_dir = os.path.join(out_root, archive)
                os.makedirs(target_dir, exist_ok=True)
                image.save(os.path.join(target_dir, file_stem(name) + ".png"))
                written += 1
    print(f"wrote {written} textures, skipped {skipped}, failed {failed}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    extract(sys.argv[1], sys.argv[2])
