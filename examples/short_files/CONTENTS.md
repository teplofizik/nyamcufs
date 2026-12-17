# Short-files blob contents

`romfs.bin` is the raw 227-byte format-version-1 image of the `assets/`
directory. `romfs.c` / `romfs.h` contain the exact same bytes as a C array
(`example_romfs_data`, `example_romfs_size`). The raw blob is the form used
when the filesystem is produced by another tool or placed at a fixed address
in firmware; see
[Fixed-address and externally generated blobs](../../docs/usage.md#fixed-address-and-externally-generated-blobs).

## Blob identity

| Property | Value |
| --- | --- |
| Image format version | 1 |
| Size | 227 bytes (`0xE3`) |
| SHA-256 | `d225a4d3d6431fa1d2c7b705c8c1e41be491b87daffdf1fb97d9f6c3be120581` |
| C symbols | `example_romfs_data[227]`, `example_romfs_size` |
| Generator | `tools/nmfs_gen.py` |

## Contents

Directories have size 0 and no SHA-256 hash. Every regular file, including
the empty file, has a SHA-256 hash of its exact byte contents.

| Path | Type | Size | SHA-256 | Content / notes |
| --- | --- | ---: | --- | --- |
| `/` | directory | 0 | — | Root; children: `docs`, `empty.txt`, `hello.txt` |
| `/docs` | directory | 0 | — | Children: `notes`, `readme.txt` |
| `/docs/notes` | directory | 0 | — | Child: `note.txt` |
| `/docs/notes/note.txt` | file | 4 | `92580e78f8da2bf55e9b916bac2143ee087bec54d2769ef23247c61fcb7722b1` | `Ni!\n` |
| `/docs/readme.txt` | file | 11 | `96594d686205fc2122c5a47b0fc7a7b4bcbc029ac5767745e19aec650fa6261d` | `Read-only!\n` |
| `/empty.txt` | file | 0 | `e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855` | empty file |
| `/hello.txt` | file | 17 | `743f4c5860acee0bc0c02e8284521324dfa26e7cce432c92867b0711d5347b7d` | `Hello, NyaMcuFs!\n` |

## Regenerating and verifying

From the repository root:

```bash
python tools/nmfs_gen.py examples/short_files/assets \
  -o examples/short_files/romfs.c --symbol example_romfs \
  --raw examples/short_files/romfs.bin
python -m unittest discover -s tests -p test_generator.py
```

`SHA256SUMS` contains the same SHA-256 values in `sha256sum` format for the
raw blob and all source asset files. From this directory:

```bash
sha256sum -c SHA256SUMS
```

The Python generator tests also rebuild `romfs.bin` from `assets/`, compare
it with the committed blob, verify every hash in `SHA256SUMS`, and check that
the table above matches the blob contents.

## Mounting the raw blob

The blob starts with the normal 24-byte NyaMcuFs header and carries its own
length in `header.image_size`. A fixed-address placement therefore needs only
the start address:

```c
/* Example: blob linked at a known flash address. */
nmfs_fs_mount_blob(&fs, (const uint8_t *)0x08010000u);
```

If the linker exposes both start and end symbols, the caller-sized API also
works and can detect truncation:

```c
nmfs_fs_mount(&fs, romfs_bin_start,
              (size_t)(romfs_bin_end - romfs_bin_start));
```
