#!/usr/bin/env python3
"""Pack a directory into a NyaMcuFs image and emit compilable C (or C++) code.

The generated files contain an immutable byte image; no filesystem code is
generated. Link the image with the NyaMcuFs library and mount it with
nmfs_fs_mount() or nmfs::FileSystem::mount().

Format version 1 layout (all integers are unsigned little-endian):
    header (24 bytes) | directory blocks | names | file data
See docs/format.md for the full specification.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import List, Optional, Sequence, Tuple

GENERATOR_VERSION = "0.4.0"

FORMAT_VERSION = 1
HEADER_SIZE = 24
DIR_HEADER_SIZE = 8
ENTRY_SIZE = 16
NAME_MAX = 255
U32_MAX = 0xFFFFFFFF
MAGIC = b"NMFS"
TYPE_FILE = 1
TYPE_DIRECTORY = 2

_IDENTIFIER_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_]*$")


class GeneratorError(Exception):
    """A user-facing error: bad input tree, invalid option, or size limit."""


@dataclass
class _Node:
    """Directory or regular file while the image is being laid out."""

    name: bytes
    is_dir: bool
    data: bytes = b""
    children: List["_Node"] = field(default_factory=list)
    dir_offset: int = 0
    name_offset: int = 0
    data_offset: int = 0


def _encode_name(name: str, parent: Path) -> bytes:
    try:
        encoded = name.encode("utf-8")
    except UnicodeEncodeError as exc:
        raise GeneratorError(
            "file name is not valid UTF-8 in %s: %r" % (parent, name)
        ) from exc

    if not encoded:
        raise GeneratorError("empty file name in %s" % (parent,))
    if len(encoded) > NAME_MAX:
        raise GeneratorError(
            "file name is %d bytes long (limit %d) in %s: %s"
            % (len(encoded), NAME_MAX, parent, name)
        )
    if b"/" in encoded or b"\x00" in encoded:
        raise GeneratorError("unsupported character in file name in %s: %r" % (parent, name))
    if encoded in (b".", b".."):
        raise GeneratorError("reserved file name in %s: %r" % (parent, name))
    return encoded


def _scan_directory(directory: Path) -> List[_Node]:
    """Read one directory and return its children sorted by encoded name."""
    scanned = []
    with os.scandir(directory) as iterator:
        for entry in iterator:
            scanned.append((_encode_name(entry.name, directory), entry))
    scanned.sort(key=lambda item: item[0])

    nodes: List[_Node] = []
    previous_name: Optional[bytes] = None
    for encoded_name, entry in scanned:
        if previous_name == encoded_name:
            raise GeneratorError("duplicate name in %s: %r" % (directory, entry.name))
        previous_name = encoded_name

        child_path = Path(entry.path)
        try:
            if entry.is_symlink():
                raise GeneratorError("symbolic links are not supported: %s" % (child_path,))
            if entry.is_dir(follow_symlinks=False):
                nodes.append(_Node(name=encoded_name, is_dir=True, children=_scan_directory(child_path)))
            elif entry.is_file(follow_symlinks=False):
                nodes.append(_Node(name=encoded_name, is_dir=False, data=child_path.read_bytes()))
            else:
                raise GeneratorError("unsupported file type (only files and directories): %s" % (child_path,))
        except OSError as exc:
            raise GeneratorError("cannot read %s: %s" % (child_path, exc)) from exc
    return nodes


def _collect_directories(node: _Node, output: List[_Node]) -> None:
    """Append descendant directories in pre-order (without the starting node)."""
    for child in node.children:
        if child.is_dir:
            output.append(child)
            _collect_directories(child, output)


def _validate_data_align(data_align: int) -> int:
    if data_align < 1 or data_align > 65536 or (data_align & (data_align - 1)) != 0:
        raise GeneratorError(
            "data alignment must be a power of two between 1 and 65536: %r"
            % (data_align,)
        )
    return data_align


def _align_up(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def _layout_image(root: _Node, data_align: int = 1) -> bytes:
    _validate_data_align(data_align)
    directories = [root]
    _collect_directories(root, directories)

    # 1. Header followed by directory blocks in pre-order.
    cursor = HEADER_SIZE
    for directory in directories:
        directory.dir_offset = cursor
        cursor += DIR_HEADER_SIZE + ENTRY_SIZE * len(directory.children)

    # 2. Name pool, in directory order and sorted entry order.
    for directory in directories:
        for child in directory.children:
            child.name_offset = cursor
            cursor += len(child.name) + 1

    # 3. File data, in directory order and sorted entry order. With
    # --data-align > 1, padding bytes are inserted before each file so its
    # absolute offset is a multiple of data_align (assuming the image base is
    # aligned too). Empty files do not consume data bytes but still get an
    # aligned offset.
    for directory in directories:
        for child in directory.children:
            if not child.is_dir:
                cursor = _align_up(cursor, data_align)
                child.data_offset = cursor
                cursor += len(child.data)

    if cursor > U32_MAX:
        raise GeneratorError("image is %d bytes; format version 1 is limited to %d bytes" % (cursor, U32_MAX))

    image = bytearray(cursor)
    struct.pack_into(
        "<4sHHIIII",
        image,
        0,
        MAGIC,
        FORMAT_VERSION,
        HEADER_SIZE,
        cursor,
        root.dir_offset,
        0,
        0,
    )

    for directory in directories:
        struct.pack_into("<II", image, directory.dir_offset, len(directory.children), 0)
        position = directory.dir_offset + DIR_HEADER_SIZE
        for child in directory.children:
            if child.is_dir:
                data_offset = child.dir_offset
                size = 0
                entry_type = TYPE_DIRECTORY
            else:
                data_offset = child.data_offset
                size = len(child.data)
                entry_type = TYPE_FILE
            struct.pack_into(
                "<IIIB3x",
                image,
                position,
                child.name_offset,
                data_offset,
                size,
                entry_type,
            )
            position += ENTRY_SIZE

    for directory in directories:
        for child in directory.children:
            start = child.name_offset
            image[start:start + len(child.name)] = child.name
            image[start + len(child.name)] = 0

    for directory in directories:
        for child in directory.children:
            if not child.is_dir:
                start = child.data_offset
                image[start:start + len(child.data)] = child.data

    return bytes(image)


def build_image(source: Path, data_align: int = 1) -> bytes:
    """Build and return a format-version-1 image for the *source* directory.

    data_align must be a power of two in 1..65536. It pads the start of each
    file's data so its offset relative to the image start is a multiple of
    data_align (the image base must also be aligned for absolute alignment).
    """
    _validate_data_align(data_align)
    root_path = Path(source)
    if not root_path.is_dir():
        raise GeneratorError("source is not a directory: %s" % (root_path,))
    try:
        children = _scan_directory(root_path)
    except OSError as exc:
        raise GeneratorError("cannot read directory %s: %s" % (root_path, exc)) from exc
    return _layout_image(_Node(name=b"", is_dir=True, children=children), data_align)


def validate_symbol(symbol: str) -> str:
    if not _IDENTIFIER_RE.match(symbol):
        raise GeneratorError(
            "symbol must be a C identifier starting with a letter: %r" % (symbol,)
        )
    return symbol


def render_header(image_size: int, symbol: str) -> str:
    guard = "NYAMCUFS_%s_H" % (symbol.upper(),)
    return (
        "/* Generated by tools/nmfs_gen.py. Do not edit. */\n"
        "#ifndef %(guard)s\n"
        "#define %(guard)s\n"
        "\n"
        "#include <stddef.h>\n"
        "#include <stdint.h>\n"
        "\n"
        "#ifdef __cplusplus\n"
        "extern \"C\" {\n"
        "#endif\n"
        "\n"
        "extern const uint8_t %(symbol)s_data[%(size)d];\n"
        "extern const size_t %(symbol)s_size;\n"
        "\n"
        "#ifdef __cplusplus\n"
        "}\n"
        "#endif\n"
        "\n"
        "#endif /* %(guard)s */\n"
    ) % {"guard": guard, "symbol": symbol, "size": image_size}


def render_source(image: bytes, symbol: str, header_name: str) -> str:
    lines = [
        "/* Generated by tools/nmfs_gen.py. Do not edit. */",
        '#include "%s"' % (header_name,),
        "",
        "const uint8_t %s_data[%d] = {" % (symbol, len(image)),
    ]
    bytes_per_line = 12
    for offset in range(0, len(image), bytes_per_line):
        chunk = image[offset:offset + bytes_per_line]
        text = "    " + ", ".join("0x%02x" % (byte,) for byte in chunk)
        if offset + bytes_per_line < len(image):
            text += ","
        lines.append(text)
    lines.append("};")
    lines.append("")
    lines.append("const size_t %s_size = sizeof(%s_data);" % (symbol, symbol))
    lines.append("")
    return "\n".join(lines)


def _write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as stream:
        stream.write(text)


def _write_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as stream:
        stream.write(data)


def generate(
    source: Path,
    output: Path,
    symbol: str = "nmfs_image",
    raw: Optional[Path] = None,
    data_align: int = 1,
) -> Tuple[Path, Path, bytes]:
    """Generate <output> and a matching .h file. Returns (source, header, image)."""
    validate_symbol(symbol)
    output = Path(output)
    if output.suffix.lower() not in (".c", ".cpp", ".cc", ".cxx"):
        raise GeneratorError(
            "output must have a .c, .cpp, .cc, or .cxx extension: %s" % (output,)
        )

    image = build_image(source, data_align=data_align)
    header = output.with_suffix(".h")
    source_text = render_source(image, symbol, header.name)
    header_text = render_header(len(image), symbol)

    _write_text(header, header_text)
    _write_text(output, source_text)
    if raw is not None:
        _write_bytes(Path(raw), image)
    return output, header, image


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="nmfs_gen.py",
        description="Pack a directory into a read-only NyaMcuFs image as C/C++ source.",
    )
    parser.add_argument("source", type=Path, help="directory to pack (files and directories only)")
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        required=True,
        help="output C/C++ source path; the header is written next to it with a .h extension",
    )
    parser.add_argument(
        "--symbol",
        default="nmfs_image",
        help="base C identifier; emits <symbol>_data and <symbol>_size (default: nmfs_image)",
    )
    parser.add_argument(
        "--raw",
        type=Path,
        default=None,
        help="optional path to also write the raw binary image",
    )
    parser.add_argument(
        "--data-align",
        type=int,
        default=1,
        metavar="N",
        help="pad file data start offsets to a power-of-two alignment N (1..65536, default: 1)",
    )
    parser.add_argument(
        "--version",
        action="version",
        version="%(prog)s " + GENERATOR_VERSION,
    )
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = _build_parser()
    args = parser.parse_args(argv)
    try:
        output, header, image = generate(
            source=args.source,
            output=args.output,
            symbol=args.symbol,
            raw=args.raw,
            data_align=args.data_align,
        )
    except (GeneratorError, OSError) as exc:
        print("nmfs_gen.py: error: %s" % (exc,), file=sys.stderr)
        return 1

    print("wrote %s and %s (%d bytes of image)" % (output, header, len(image)), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
