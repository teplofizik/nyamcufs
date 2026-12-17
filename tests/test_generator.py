"""Tests for tools/nmfs_gen.py and the committed short-file example image."""

from __future__ import annotations

import hashlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
EXAMPLE_DIR = REPO_ROOT / "examples" / "short_files"

sys.path.insert(0, str(TOOLS_DIR))
import nmfs_gen  # noqa: E402


def parse_image(image: bytes) -> dict:
    """Independent format-v1 parser. Returns {name_bytes: ('dir', dict) | ('file', bytes)}."""
    if image[:4] != b"NMFS":
        raise AssertionError("bad magic")
    version, header_size, image_size, root_offset, flags, reserved = struct.unpack_from(
        "<HHIIII", image, 4
    )
    if version != 1 or header_size != 24:
        raise AssertionError("bad version/header size")
    if image_size != len(image) or flags != 0 or reserved != 0:
        raise AssertionError("bad header fields")
    if root_offset < header_size:
        raise AssertionError("root overlaps header")

    visited = set()

    def parse_dir(offset: int) -> dict:
        if offset in visited or offset + 8 > len(image):
            raise AssertionError("bad directory offset")
        visited.add(offset)
        count, dir_reserved = struct.unpack_from("<II", image, offset)
        if dir_reserved != 0:
            raise AssertionError("bad directory reserved field")
        if offset + 8 + count * 16 > len(image):
            raise AssertionError("directory table is out of bounds")
        result = {}
        previous = None
        for index in range(count):
            name_offset, data_offset, size, type_code, r0, r1, r2 = struct.unpack_from(
                "<IIIB3B", image, offset + 8 + index * 16
            )
            if (r0, r1, r2) != (0, 0, 0):
                raise AssertionError("bad entry reserved bytes")
            end = image.find(b"\x00", name_offset)
            if end < 0:
                raise AssertionError("unterminated name")
            name = image[name_offset:end]
            if not name or len(name) > 255 or b"/" in name:
                raise AssertionError("bad name")
            if name in (b".", b".."):
                raise AssertionError("dot entry stored in image")
            if previous is not None and not (previous < name):
                raise AssertionError("directory entries are not strictly sorted")
            previous = name
            if type_code == 2:
                if size != 0:
                    raise AssertionError("directory has non-zero size")
                result[name] = ("dir", parse_dir(data_offset))
            elif type_code == 1:
                if data_offset + size > len(image):
                    raise AssertionError("file data out of bounds")
                result[name] = ("file", image[data_offset:data_offset + size])
            else:
                raise AssertionError("unknown entry type")
        return result

    return parse_dir(root_offset)


def file_data_offsets(image: bytes) -> dict:
    """Independent parser returning {'/path': (data_offset, size)} for regular files."""
    root_offset = struct.unpack_from("<I", image, 12)[0]
    result = {}

    def walk(offset: int, prefix: str) -> None:
        count = struct.unpack_from("<I", image, offset)[0]
        for index in range(count):
            name_offset, data_offset, size, type_code = struct.unpack_from(
                "<IIIB", image, offset + 8 + index * 16
            )
            end = image.find(b"\x00", name_offset)
            name = image[name_offset:end].decode("utf-8")
            path = prefix + "/" + name
            if type_code == 2:
                walk(data_offset, path)
            elif type_code == 1:
                result[path] = (data_offset, size)
            else:
                raise AssertionError("unknown entry type")

    walk(root_offset, "")
    return result


class GeneratorTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = Path(tempfile.mkdtemp(prefix="nyamcufs-gen-"))
        self.addCleanup(shutil.rmtree, self.temp, ignore_errors=True)

    def test_empty_directory(self) -> None:
        image = nmfs_gen.build_image(self.temp)
        self.assertEqual(len(image), 32)
        self.assertEqual(struct.unpack_from("<HHIIII", image, 4), (1, 24, 32, 24, 0, 0))
        self.assertEqual(parse_image(image), {})

    def test_tree_roundtrip_and_sorting(self) -> None:
        (self.temp / "B.txt").write_bytes(b"upper")
        (self.temp / "a.txt").write_bytes(b"lower")
        (self.temp / "Z.txt").write_bytes(b"")
        (self.temp / "empty-dir").mkdir()
        (self.temp / "dir").mkdir()
        (self.temp / "dir" / "nested").mkdir()
        nested = self.temp / "dir" / "nested"
        binary = bytes(range(256)) + b"\x00\xff\x00"
        (nested / "binary.bin").write_bytes(binary)
        (nested / "unicode-имя.txt").write_bytes("данные".encode("utf-8"))
        (self.temp / "dir" / "space name.txt").write_bytes(b"space")

        image = nmfs_gen.build_image(self.temp)
        tree = parse_image(image)
        self.assertEqual(list(tree.keys()), [b"B.txt", b"Z.txt", b"a.txt", b"dir", b"empty-dir"])
        self.assertEqual(tree[b"B.txt"], ("file", b"upper"))
        self.assertEqual(tree[b"Z.txt"], ("file", b""))
        self.assertEqual(tree[b"a.txt"], ("file", b"lower"))
        self.assertEqual(tree[b"empty-dir"], ("dir", {}))
        self.assertEqual(list(tree[b"dir"][1].keys()), [b"nested", b"space name.txt"])
        nested_tree = tree[b"dir"][1][b"nested"][1]
        self.assertEqual(nested_tree[b"binary.bin"], ("file", binary))
        unicode_name = "unicode-имя.txt".encode("utf-8")
        self.assertEqual(nested_tree[unicode_name], ("file", "данные".encode("utf-8")))

    def test_creation_order_does_not_affect_output(self) -> None:
        one = self.temp / "one"
        two = self.temp / "two"
        one.mkdir()
        two.mkdir()
        for name in ("b", "a", "c"):
            (one / name).write_bytes(name.encode())
        for name in ("c", "a", "b"):
            (two / name).write_bytes(name.encode())
        self.assertEqual(nmfs_gen.build_image(one), nmfs_gen.build_image(two))

    def test_layout_prefix(self) -> None:
        (self.temp / "f").write_bytes(b"abc")
        (self.temp / "d").mkdir()
        image = nmfs_gen.build_image(self.temp)
        # Header, root block with two entries, child directory block, then names, then data.
        self.assertEqual(struct.unpack_from("<I", image, 12)[0], 24)
        root_count = struct.unpack_from("<I", image, 24)[0]
        self.assertEqual(root_count, 2)
        child_dir_offset = struct.unpack_from("<I", image, 24 + 8 + 4)[0]
        self.assertEqual(child_dir_offset, 24 + 8 + 2 * 16)
        self.assertEqual(struct.unpack_from("<I", image, child_dir_offset)[0], 0)

    def test_every_byte_roundtrips(self) -> None:
        data = bytes(range(256)) * 3
        (self.temp / "bytes.bin").write_bytes(data)
        image = nmfs_gen.build_image(self.temp)
        self.assertEqual(parse_image(image)[b"bytes.bin"], ("file", data))

    def test_name_validation(self) -> None:
        self.assertEqual(nmfs_gen._encode_name("a" * 255, self.temp), b"a" * 255)
        with self.assertRaises(nmfs_gen.GeneratorError):
            nmfs_gen._encode_name("a" * 256, self.temp)
        with self.assertRaises(nmfs_gen.GeneratorError):
            nmfs_gen._encode_name("bad\udcffname", self.temp)
        with self.assertRaises(nmfs_gen.GeneratorError):
            nmfs_gen._encode_name("", self.temp)
        with self.assertRaises(nmfs_gen.GeneratorError):
            nmfs_gen.validate_symbol("1bad")
        with self.assertRaises(nmfs_gen.GeneratorError):
            nmfs_gen.validate_symbol("bad-name")
        self.assertEqual(nmfs_gen.validate_symbol("romfs_image_2"), "romfs_image_2")

    def test_render_is_independent_of_absolute_path(self) -> None:
        (self.temp / "a.txt").write_bytes(b"hello")
        image = nmfs_gen.build_image(self.temp)
        source_text = nmfs_gen.render_source(image, "my_fs", "my_fs.h")
        header_text = nmfs_gen.render_header(len(image), "my_fs")
        self.assertIn("const uint8_t my_fs_data[%d] = {" % len(image), source_text)
        self.assertIn("const size_t my_fs_size = sizeof(my_fs_data);", source_text)
        self.assertIn('#include "my_fs.h"', source_text)
        self.assertIn("extern const uint8_t my_fs_data[%d];" % len(image), header_text)
        self.assertIn("extern const size_t my_fs_size;", header_text)
        self.assertNotIn(str(self.temp), source_text)
        self.assertNotIn(str(self.temp), header_text)

    def test_symlink_is_rejected(self) -> None:
        target = self.temp / "target.txt"
        target.write_bytes(b"x")
        link = self.temp / "link.txt"
        try:
            link.symlink_to(target)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks are not available")
        with self.assertRaises(nmfs_gen.GeneratorError):
            nmfs_gen.build_image(self.temp)

    def test_cli_generates_source_header_and_raw(self) -> None:
        src = self.temp / "src"
        src.mkdir()
        (src / "x.txt").write_bytes(b"data")
        out_dir = self.temp / "out"
        output = out_dir / "image.c"
        raw = out_dir / "image.bin"
        result = subprocess.run(
            [
                sys.executable,
                str(TOOLS_DIR / "nmfs_gen.py"),
                str(src),
                "-o",
                str(output),
                "--symbol",
                "unit_fs",
                "--raw",
                str(raw),
            ],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(output.is_file())
        self.assertTrue((out_dir / "image.h").is_file())
        self.assertEqual(raw.read_bytes(), nmfs_gen.build_image(src))
        header = (out_dir / "image.h").read_text(encoding="utf-8")
        self.assertIn("extern const uint8_t unit_fs_data[", header)
        self.assertIn("extern const size_t unit_fs_size;", header)

    def test_cli_errors(self) -> None:
        output = self.temp / "out.txt"
        src = self.temp / "src"
        src.mkdir()
        result = subprocess.run(
            [sys.executable, str(TOOLS_DIR / "nmfs_gen.py"), str(src), "-o", str(output)],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn("extension", result.stderr)

        result = subprocess.run(
            [sys.executable, str(TOOLS_DIR / "nmfs_gen.py"), str(self.temp / "missing"), "-o", str(self.temp / "x.c")],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn("not a directory", result.stderr)

    def test_data_alignment(self) -> None:
        (self.temp / "empty.txt").write_bytes(b"")
        (self.temp / "a.txt").write_bytes(b"a")
        (self.temp / "b.bin").write_bytes(b"12345")
        sub = self.temp / "sub"
        sub.mkdir()
        (sub / "c.txt").write_bytes(b"abcdefg")
        (sub / "zero.txt").write_bytes(b"")

        unaligned = nmfs_gen.build_image(self.temp)
        self.assertEqual(unaligned, nmfs_gen.build_image(self.temp, data_align=1))

        for alignment in (2, 4, 8, 16, 64, 256):
            image = nmfs_gen.build_image(self.temp, data_align=alignment)
            tree = parse_image(image)
            self.assertEqual(tree[b"a.txt"], ("file", b"a"))
            self.assertEqual(tree[b"b.bin"], ("file", b"12345"))
            self.assertEqual(tree[b"empty.txt"], ("file", b""))
            self.assertEqual(tree[b"sub"][1][b"c.txt"], ("file", b"abcdefg"))
            self.assertEqual(tree[b"sub"][1][b"zero.txt"], ("file", b""))

            offsets = file_data_offsets(image)
            self.assertEqual(set(offsets), {"/a.txt", "/b.bin", "/empty.txt", "/sub/c.txt", "/sub/zero.txt"})
            for path, (offset, _size) in offsets.items():
                self.assertEqual(offset % alignment, 0, "%s offset %d is not %d-aligned" % (path, offset, alignment))
            self.assertGreaterEqual(len(image), len(unaligned))
            for offset, size in offsets.values():
                self.assertLessEqual(offset + size, len(image))

        for invalid in (0, 3, 6, 100, 131072):
            with self.assertRaises(nmfs_gen.GeneratorError):
                nmfs_gen.build_image(self.temp, data_align=invalid)

    def test_cli_data_align(self) -> None:
        src = self.temp / "src"
        src.mkdir()
        (src / "x.txt").write_bytes(b"12345")
        (src / "y.bin").write_bytes(b"ab")
        output = self.temp / "out" / "aligned.c"
        raw = self.temp / "out" / "aligned.bin"
        result = subprocess.run(
            [
                sys.executable,
                str(TOOLS_DIR / "nmfs_gen.py"),
                str(src),
                "-o",
                str(output),
                "--raw",
                str(raw),
                "--data-align",
                "16",
            ],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        image = raw.read_bytes()
        self.assertEqual(image, nmfs_gen.build_image(src, data_align=16))
        self.assertEqual(parse_image(image)[b"x.txt"], ("file", b"12345"))
        for path, (offset, _size) in file_data_offsets(image).items():
            self.assertEqual(offset % 16, 0, path)

        bad = subprocess.run(
            [
                sys.executable,
                str(TOOLS_DIR / "nmfs_gen.py"),
                str(src),
                "-o",
                str(output),
                "--data-align",
                "3",
            ],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(bad.returncode, 1)
        self.assertIn("power of two", bad.stderr)

    def test_committed_example_is_current(self) -> None:
        image = nmfs_gen.build_image(EXAMPLE_DIR / "assets")
        self.assertEqual(len(image), 227)

        source_text = (EXAMPLE_DIR / "romfs.c").read_text(encoding="utf-8")
        header_text = (EXAMPLE_DIR / "romfs.h").read_text(encoding="utf-8")
        body = re.search(r"example_romfs_data\[\d+\]\s*=\s*\{(.*?)\};", source_text, re.S)
        self.assertIsNotNone(body)
        embedded = bytes(int(token, 16) for token in re.findall(r"0x([0-9A-Fa-f]{2})", body.group(1)))
        self.assertEqual(embedded, image)
        self.assertIn("extern const uint8_t example_romfs_data[%d];" % len(image), header_text)
        self.assertIn("extern const size_t example_romfs_size;", header_text)

        tree = parse_image(image)
        self.assertEqual(tree[b"hello.txt"], ("file", b"Hello, NyaMcuFs!\n"))
        self.assertEqual(tree[b"empty.txt"], ("file", b""))
        self.assertEqual(
            tree[b"docs"],
            (
                "dir",
                {
                    b"notes": ("dir", {b"note.txt": ("file", b"Ni!\n")}),
                    b"readme.txt": ("file", b"Read-only!\n"),
                },
            ),
        )

    def test_raw_blob_and_sha256_manifest(self) -> None:
        blob_path = EXAMPLE_DIR / "romfs.bin"
        self.assertTrue(blob_path.is_file())
        image = nmfs_gen.build_image(EXAMPLE_DIR / "assets")
        self.assertEqual(blob_path.read_bytes(), image)
        blob_hash = hashlib.sha256(image).hexdigest()
        self.assertEqual(blob_hash, "d225a4d3d6431fa1d2c7b705c8c1e41be491b87daffdf1fb97d9f6c3be120581")

        sums_text = (EXAMPLE_DIR / "SHA256SUMS").read_text(encoding="utf-8")
        sums = {}
        for line in sums_text.splitlines():
            if not line.strip():
                continue
            match = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
            self.assertIsNotNone(match, line)
            sums[match.group(2)] = match.group(1)

        expected_paths = {"romfs.bin"}
        for path in (EXAMPLE_DIR / "assets").rglob("*"):
            if path.is_file():
                expected_paths.add(path.relative_to(EXAMPLE_DIR).as_posix())
        self.assertEqual(set(sums), expected_paths)
        for relative_path, digest in sums.items():
            actual = hashlib.sha256((EXAMPLE_DIR / relative_path).read_bytes()).hexdigest()
            self.assertEqual(actual, digest, relative_path)

        contents = (EXAMPLE_DIR / "CONTENTS.md").read_text(encoding="utf-8")
        self.assertIn(blob_hash, contents)
        self.assertIn("| Size | 227 bytes (`0xE3`) |", contents)

        tree = parse_image(image)

        def check_tree(entries: dict, prefix: str) -> None:
            for name, value in entries.items():
                path = prefix + "/" + name.decode("utf-8")
                if value[0] == "dir":
                    self.assertIn("| `%s` | directory | 0 | — |" % path, contents)
                    check_tree(value[1], path)
                else:
                    data = value[1]
                    digest = hashlib.sha256(data).hexdigest()
                    self.assertEqual(sums["assets" + path], digest, path)
                    row = "| `%s` | file | %d | `%s` |" % (path, len(data), digest)
                    self.assertIn(row, contents)

        check_tree(tree, "")


if __name__ == "__main__":
    unittest.main()
