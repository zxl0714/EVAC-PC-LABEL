"""Inspect a single G2 XTR frame for screen-sized quads used by a sprite draw.

Requires cramjam for Snappy-compressed captures. With --inject DRAW --output
FILE, replay FILE using rexgpu_trace_bench to see the controlled misdraw.
Use --source wallpaper for the lower silhouette pattern from issue #44.
"""
import argparse
from dataclasses import dataclass, field
from pathlib import Path
import struct


QUAD_BYTES = 4 * 24
SPRITE_SIZE = 4095 | (4095 << 13)
SCENE_SIZE = 639 | (543 << 13)
WALLPAPER_SIZE = 1023 | (1023 << 13)
INDEX_PREFIX = struct.pack(">6H", 0, 1, 2, 1, 3, 2)


def word(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def records(data):
    if len(data) < 48 or word(data, 0) != 1 or word(data, 44) != 0x435A07D8:
        raise ValueError("Expected a format-1 ESPGaluda II XTR")
    offset = 48
    while offset < len(data):
        kind = word(data, offset)
        if kind in (0, 2, 4):
            length = 12 + 4 * word(data, offset + 8)
        elif kind in (1, 3, 5):
            length = 4
        elif kind in (6, 7):
            length = 20 + word(data, offset + 12)
        elif kind in (8, 10, 11):
            header_size = {8: 12, 10: 24, 11: 16}[kind]
            length = header_size + word(data, offset + header_size - 4)
        elif kind == 9:
            length = 8
        else:
            raise ValueError(f"Unknown XTR record {kind} at {offset:#x}")
        if length > len(data) - offset:
            raise ValueError(f"Truncated record at {offset:#x}")
        yield kind, offset, length
        offset += length


@dataclass
class Draw:
    number: int
    format: int
    size: int
    texture: int
    vertex: int
    index: int
    count: int
    # Memory snapshots within this DRAW packet, in playback order.
    reads: list = field(default_factory=list)
    end: int = 0


def draws(data):
    registers = {}
    pending = None
    number = 0
    for kind, pos, length in records(data):
        if kind == 4:
            pending = None
            count = (length - 12) // 4
            if not count:
                continue
            words = struct.unpack_from(f">{count}I", data, pos + 12)
            head = words[0]
            if head >> 30 == 0:
                base = head & 0x7FFF
                for i, value in enumerate(words[1:]):
                    registers[base if head & 0x8000 else base + i] = value
            elif head >> 30 == 3 and (head >> 8) & 127 in (0x22, 0x36):
                number += 1
                # G2 uses DMA-indexed 16-bit triangle lists and vertex slot 95.
                if (head >> 8) & 127 == 0x22 and count == 5 and words[2] & 0xFFFF == 4:
                    fetch = registers.get(0x4801, 0)
                    pending = Draw(number, fetch & 63, registers.get(0x4802, 0),
                                   fetch & ~4095, registers.get(0x48BE, 0) & ~3,
                                   words[3], words[2] >> 16)
        elif kind == 6 and pending is not None:
            pending.reads.append(pos)
        elif kind == 5 and pending is not None:
            pending.end = pos
            yield pending
            pending = None


def captured_prefix(data, draw, address, size):
    """Apply overlapping kMemoryRead records just as TracePlayer does."""
    result = bytearray(size)
    covered = bytearray(size)
    for pos in draw.reads:
        base, encoding, packed, unpacked = struct.unpack_from("<4I", data, pos + 4)
        left, right = max(address, base), min(address + size, base + unpacked)
        if left >= right:
            continue
        raw = memoryview(data)[pos + 20:pos + 20 + packed]
        if encoding == 1:
            import cramjam
            raw = bytes(cramjam.snappy.decompress_raw(bytes(raw)))
        elif encoding != 0:
            raise ValueError(f"Unknown compression {encoding}")
        if len(raw) != unpacked:
            raise ValueError(f"Invalid memory snapshot at {pos:#x}")
        result[left - address:right - address] = raw[left - base:right - base]
        covered[left - address:right - address] = bytes([1]) * (right - left)
    return bytes(result) if all(covered) else None


def read_command(address, value):
    return struct.pack("<5I", 6, address, 0, len(value), len(value)) + value


def presentation_quad(data, indexed):
    # HUD draws may follow the blit. The 640x480 scene occupies 480 rows of
    # a 544-row texture; the four corners can be rotated on the screen.
    expected_uv = {(0, 0), (1, 0), (0, 480), (1, 480)}
    for draw in reversed(indexed):
        if draw.size != SCENE_SIZE or draw.format != 6 or draw.count != 6:
            continue
        quad = captured_prefix(data, draw, draw.vertex, QUAD_BYTES)
        if not quad or captured_prefix(data, draw, draw.index, 12) != INDEX_PREFIX:
            continue
        uv = [struct.unpack_from(">2f", quad, i * 24 + 16) for i in range(4)]
        if all(0 <= v <= 1 for _, v in uv) and {(u, round(v * 544)) for u, v in uv} == expected_uv:
            return draw, quad
    raise ValueError("No captured 640x480 scene quad in this frame")


def wallpaper_quad(data, indexed):
    # The first quad of the four-piece wallpaper batch uses the top 720
    # rows of its 1024-square texture at both known output resolutions.
    expected_uv = [(0, 0), (1, 0), (0, 720 / 1024), (1, 720 / 1024)]
    for draw in reversed(indexed):
        if draw.size != WALLPAPER_SIZE or draw.format != 3 or draw.count != 24:
            continue
        quad = captured_prefix(data, draw, draw.vertex, QUAD_BYTES)
        if not quad or captured_prefix(data, draw, draw.index, 12) != INDEX_PREFIX:
            continue
        points = [struct.unpack_from(">2f8x2f", quad, i * 24) for i in range(4)]
        if [p[2:] for p in points] != expected_uv:
            continue
        (left, top), (right, top2), (left2, bottom), (right2, bottom2) = [p[:2] for p in points]
        if ((left, top) == (left2, top2) == (-0.5, -0.5)
                and (right, bottom) == (right2, bottom2) and right > left and bottom > top):
            return draw, quad
    raise ValueError("No captured four-piece wallpaper batch in this frame")


def inspect(path, inject, output, list_draws, source):
    data = path.read_bytes()
    indexed = list(draws(data))
    if not indexed:
        raise ValueError("No supported indexed draws")
    find_quad = wallpaper_quad if source == "wallpaper" else presentation_quad
    source_draw, donor = find_quad(data, indexed)
    print(f"{source.capitalize()} quad: draw {source_draw.number}. Inspecting the first quad of each 4096x4096 ARGB1555 batch.")
    checked = matches = missing = 0
    original = target = None
    for draw in indexed:
        if draw.format != 3 or draw.size != SPRITE_SIZE or draw.count < 6:
            continue
        vertices = captured_prefix(data, draw, draw.vertex, QUAD_BYTES)
        if vertices is None or captured_prefix(data, draw, draw.index, 12) != INDEX_PREFIX:
            missing += 1
            continue
        checked += 1
        if list_draws and draw.count == 6:
            print(f"Single quad: draw {draw.number}, atlas {draw.texture:#010x}, vertices {draw.vertex:#010x}")
        if vertices == donor:
            print(f"MATCH draw {draw.number}, atlas {draw.texture:#010x}, vertices {draw.vertex:#010x}")
            matches += 1
        if draw.number == inject and draw.count == 6:
            original, target = vertices, draw
    print(f"Checked {checked} sprite batches, {matches} exact matches, {missing} unavailable.")
    if output is None:
        return
    if target is None or original == donor:
        raise ValueError("Choose a captured single-quad sprite draw that differs from the source quad")
    # TracePlayer executes the draw at PacketEnd. Override just these bytes,
    # then restore them before the next packet, even if it reuses this address.
    with output.open("xb") as stream:
        stream.write(memoryview(data)[:target.end])
        stream.write(read_command(target.vertex, donor))
        stream.write(data[target.end:target.end + 4])
        stream.write(read_command(target.vertex, original))
        stream.write(memoryview(data)[target.end + 4:])
    print(f"Replaced four vertices for draw {target.number} only. Wrote {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--inject", type=int, metavar="DRAW", help="one-based draw number in this capture")
    parser.add_argument("--output", type=Path, help="new XTR for offline replay")
    parser.add_argument("--list", action="store_true", help="show eligible sprite draw numbers")
    parser.add_argument("--source", choices=("presentation", "wallpaper"), default="presentation",
                        help="quad to scan for or copy (default: presentation)")
    args = parser.parse_args()
    if (args.inject is None) != (args.output is None):
        parser.error("Use --inject and --output together")
    try:
        inspect(args.trace, args.inject, args.output, args.list, args.source)
    except ModuleNotFoundError as exc:
        if exc.name != "cramjam":
            raise
        parser.exit(2, "Install the decoder with: python -m pip install cramjam\n")
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(2, f"{exc}\n")
