"""Reads image sequences (.gtwseq) recorded with gtw_viewer.

    import gtwseq
    with gtwseq.open("recording.gtwseq") as seq:
        print(len(seq), seq.info)
        image = seq[0]            # NumPy array, unpacked, original pixel values
        print(seq.entries[0])     # frame id, time stamps, missing frames

Needs Python 3.9 and NumPy. The file format is described in src/sequencefile.h.
SPDX-License-Identifier: MIT
"""
import builtins
import json
import os
import struct
from collections import namedtuple

import numpy as np

Entry = namedtuple("Entry", "id timestamp host_time missing incomplete")

_HEADER = struct.Struct("<8sIIQQIIIIQQQ")
_ENTRY = struct.Struct("<QQQQII")
_DESCRIPTION = 256

# PFNC code -> (name, layout, significant bits, channels)
_FORMATS = {
    0x01080001: ("Mono8", "8", 8, 1), 0x01100003: ("Mono10", "16", 10, 1), 0x01100005: ("Mono12", "16", 12, 1),
    0x01100025: ("Mono14", "16", 14, 1), 0x01100007: ("Mono16", "16", 16, 1), 0x010C0004: ("Mono10Packed", "gev10", 10, 1),
    0x010C0006: ("Mono12Packed", "gev12", 12, 1), 0x010A0046: ("Mono10p", "p10", 10, 1), 0x010C0047: ("Mono12p", "p12", 12, 1),
    0x02180014: ("RGB8", "8", 8, 3), 0x02180015: ("BGR8", "8", 8, 3),
}
for _i, _c in enumerate(("GR", "RG", "GB", "BG")):
    _FORMATS[0x01080008 + _i] = (f"Bayer{_c}8", "8", 8, 1)
    _FORMATS[0x0110000C + _i] = (f"Bayer{_c}10", "16", 10, 1)
    _FORMATS[0x01100010 + _i] = (f"Bayer{_c}12", "16", 12, 1)
    _FORMATS[0x0110002E + _i] = (f"Bayer{_c}16", "16", 16, 1)
    _FORMATS[0x010C0026 + _i] = (f"Bayer{_c}10Packed", "gev10", 10, 1)
    _FORMATS[0x010C002A + _i] = (f"Bayer{_c}12Packed", "gev12", 12, 1)
for _c, _p10, _p12 in (("BG", 0x52, 0x53), ("GB", 0x54, 0x55), ("GR", 0x56, 0x57), ("RG", 0x58, 0x59)):
    _FORMATS[0x010A0000 + _p10] = (f"Bayer{_c}10p", "p10", 10, 1)
    _FORMATS[0x010C0000 + _p12] = (f"Bayer{_c}12p", "p12", 12, 1)


def _unpack(data, count, layout):
    """Unpacks count values from an array of bytes."""
    if layout == "8":
        return data[:count].copy()
    if layout == "16":
        return data[:2 * count].view("<u2").copy()
    if layout == "p10":
        groups = -(-count // 4)
        b = np.zeros(groups * 5, np.uint8)
        b[:min(len(b), len(data))] = data[:len(b)]
        b = b.reshape(-1, 5).astype(np.uint16)
        out = np.stack([b[:, i] >> 2 * i | (b[:, i + 1] << (8 - 2 * i) & 0x3FF) for i in range(4)], 1)
        return out.reshape(-1)[:count]
    groups = -(-count // 2)
    b = np.zeros(groups * 3, np.uint8)
    b[:min(len(b), len(data))] = data[:len(b)]
    b0, b1, b2 = b.reshape(-1, 3).astype(np.uint16).T
    if layout == "p12":
        pair = (b0 | (b1 & 15) << 8, b1 >> 4 | b2 << 4)
    elif layout == "gev12":
        pair = (b0 << 4 | b1 & 15, b2 << 4 | b1 >> 4)
    else:
        pair = (b0 << 2 | b1 & 3, b2 << 2 | b1 >> 4 & 3)
    return np.stack(pair, 1).reshape(-1)[:count]


class Sequence:
    """An open sequence. Behaves like a list of images."""

    def __init__(self, path):
        self._file = builtins.open(path, "rb")
        try:
            self._read_header(os.path.getsize(path))
        except Exception:
            self._file.close()
            raise

    def _read_header(self, length):
        raw = self._file.read(_HEADER.size)
        if len(raw) < _HEADER.size or raw[:8] != b"GTWSEQ1\0":
            raise ValueError("not a gtw_viewer sequence")
        (_, version, self._start, self._slot, self._size, self.width, self.height, self.pixel_format, text, self._stride, count, index) = _HEADER.unpack(raw)
        if version != 1:
            raise ValueError(f"unknown version {version}")
        if self._start < _DESCRIPTION or not 0 < self._size <= self._slot or text > self._start - _DESCRIPTION:
            raise ValueError("damaged header")
        self._file.seek(_DESCRIPTION)
        text = self._file.read(text).decode("utf-8", "replace")
        self.info = json.loads(text) if text else {}
        """Description written by the viewer: camera, date and settings."""
        self.complete = bool(index) and index + count * _ENTRY.size <= length
        """False if the recording was not finished properly, the entries then hold no time stamps."""
        if self.complete:
            self._file.seek(index)
            table = self._file.read(count * _ENTRY.size)
            self.entries = [Entry(i, t, h, m, bool(f & 1)) for i, t, h, m, f, _ in _ENTRY.iter_unpack(table)]
        else:
            self.entries = [Entry(i, 0, 0, 0, False) for i in range(max(0, length - self._start) // self._slot)]

    def __len__(self):
        return len(self.entries)

    def raw(self, index):
        """Bytes of an image exactly as the camera sent them."""
        if index < 0:
            index += len(self)
        if not 0 <= index < len(self):
            raise IndexError(index)
        self._file.seek(self._start + self._slot * index)
        data = self._file.read(self._size)
        if len(data) != self._size:
            raise EOFError("sequence is truncated")
        return data

    def __getitem__(self, index):
        """Image as an array: height x width, or height x width x 3 in the order R, G, B."""
        if self.pixel_format not in _FORMATS:
            raise ValueError(f"pixel format 0x{self.pixel_format:08X} is not supported, use raw()")
        name, layout, _, channels = _FORMATS[self.pixel_format]
        data = np.frombuffer(self.raw(index), np.uint8)
        per_row = self.width * channels
        if self._stride:
            rows = [_unpack(data[y * self._stride:(y + 1) * self._stride], per_row, layout) for y in range(self.height)]
            image = np.stack(rows)
        else:
            image = _unpack(data, per_row * self.height, layout).reshape(self.height, per_row)
        if channels == 3:
            image = image.reshape(self.height, self.width, 3)
            if name == "BGR8":
                image = image[..., ::-1]
        return image

    def __iter__(self):
        return (self[i] for i in range(len(self)))

    @property
    def format_name(self):
        """Name of the pixel format, for example "BayerRG12p"."""
        return _FORMATS.get(self.pixel_format, (f"0x{self.pixel_format:08X}",))[0]

    @property
    def max_value(self):
        """Largest possible pixel value."""
        return (1 << _FORMATS[self.pixel_format][2]) - 1

    def close(self):
        """Closes the file."""
        self._file.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def open(path):
    """Opens a sequence."""
    return Sequence(path)
