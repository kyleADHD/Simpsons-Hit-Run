"""Extracts every static texture from the game's Pure3D (.p3d) files as PNG.

The output uses the texture pack layout the game looks for (see
src/libs/pure3d/p3d/texture.cpp):

    <out>\\<archive>\\<texture>.png

where <archive> is the .p3d file name without its extension and <texture> is
the texture or sprite name with any image extension removed. Only the top mip
level of 2D textures is written. Sprites (menu, loading screen and HUD art)
are stored as tiles; they are written whole. Needs Pillow for the DXT-compressed images.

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
SPRITE = 0x00019005
SPRITE_LIST = "sprites.txt"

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


def read_image(data, ds, cs, ce):
    """Decodes an image chunk given its data start and children range."""
    ir = Reader(data, ds)
    ir.pstring()
    ir.u32()  # version
    width, height = ir.u32(), ir.u32()
    ir.u32(); ir.u32(); ir.u32()  # bpp, palettized, alpha
    fmt = ir.u32()
    for did, dds, dde, dcs, dce in chunks(data, cs, ce):
        if did == IMAGE_DATA:
            size = struct.unpack_from("<I", data, dds)[0]
            return decode_image(fmt, data[dds + 4:dds + 4 + size], width, height)
    return None


def read_texture(data, start, end):
    """Returns (name, usage, top mip image) for a texture chunk."""
    r = Reader(data, start)
    name = r.pstring()
    r.u32()  # version
    r.u32(); r.u32()  # width, height
    r.u32(); r.u32(); r.u32(); r.u32()  # bpp, alpha depth, mip count, type
    usage = r.u32()
    for cid, ds, de, cs, ce in chunks(data, end, end_of_chunk(data, start)):
        if cid == IMAGE:
            return name, usage, read_image(data, ds, cs, ce)
    return name, usage, None


def read_sprite(data, start, end):
    """Returns (name, image) for a sprite chunk, its tiles put back together.

    Sprites are stored as tiles of at most 256 pixels that each overlap their
    neighbours by blitBorder pixels. The tiles are laid out as tSprite's tile
    constructor (src/libs/pure3d/p3d/sprite.cpp) lays them out.
    """
    r = Reader(data, start)
    name = r.pstring()
    r.u32(); r.u32()  # native screen size
    r.pstring()  # shader
    width, height, count, border = r.u32(), r.u32(), r.u32(), r.u32()
    tiles = [read_image(data, ds, cs, ce)
             for cid, ds, de, cs, ce in chunks(data, end, end_of_chunk(data, start)) if cid == IMAGE]
    tiles = [tile for tile in tiles if tile is not None]
    if not tiles or width == 0 or height == 0:
        return name, None
    if len(tiles) == 1 and tiles[0].size == (width, height):
        return name, tiles[0]
    canvas = Image.new("RGBA", (width, height))
    index = 0
    y = -border
    while y < height - 1 and index < len(tiles):
        x = -border
        tile_height = 0
        while x < width - 1 and index < len(tiles):
            tile = tiles[index]
            tile_height = tile.height
            # Paste only the tile's inside, so overlapping borders agree.
            inside = tile.crop((border, border, tile.width - border, tile.height - border))
            canvas.paste(inside, (x + border, y + border))
            index += 1
            x += tile.width - 2 * border
        y += tile_height - 2 * border
    return name, canvas


_ends = {}


def end_of_chunk(data, data_start):
    return _ends[data_start]


def walk(data, start, end, found):
    for cid, ds, de, cs, ce in chunks(data, start, end):
        _ends[ds] = ce
        if cid in (TEXTURE, SPRITE):
            found.append((cid, ds, de))
        else:
            walk(data, cs, ce, found)


def extract(art_root, out_root):
    written = skipped = failed = 0
    seen = set()
    sprites = []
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
            for cid, ds, de in found:
                try:
                    if cid == SPRITE:
                        name, image = read_sprite(data, ds, de)
                        usage = PDDI_USAGE_STATIC
                    else:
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
                if cid == SPRITE:
                    sprites.append(f"{archive}/{file_stem(name)}.png")
                written += 1
    # make_pack.py treats these as screen art rather than repeating surfaces.
    with open(os.path.join(out_root, SPRITE_LIST), "w", encoding="utf-8") as fh:
        fh.write("\n".join(sprites) + "\n")
    print(f"wrote {written} textures, skipped {skipped}, failed {failed}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    extract(sys.argv[1], sys.argv[2])
