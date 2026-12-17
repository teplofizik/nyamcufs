# Using and integrating NyaMcuFs

This guide covers the C core, the C++ wrapper, the optional POSIX-style
facade, the image generator, and integration into CMake and embedded builds.
The on-image format is specified separately in [format.md](format.md).

## 1. Layers and files

```
                    tools/nmfs_gen.py
                           |
                           v
               const uint8_t image[] in ROM/flash
                           |
        +------------------+------------------+
        |                  |                  |
   C core (nmfs.h)    C++ wrapper       POSIX facade (optional)
   src/nmfs.c         nmfs.hpp          src/nmfs_posix.c
        |                  |                  |
        +------------------+------------------+
                     application
```

| Piece | Files | Required? |
| --- | --- | --- |
| C core | `include/nyamcufs/nmfs.h`, `src/nmfs.c`, `src/nmfs_format.h` | Yes |
| C++ wrapper | `include/nyamcufs/nmfs.hpp` | Optional, header-only |
| POSIX-style facade | `include/nyamcufs/nmfs_posix.h`, `src/nmfs_posix.c` | Optional |
| Image generator | `tools/nmfs_gen.py` (host Python 3) | Build-time tool |

The core has no dynamic allocation, no global mutable state, no direct C
library calls, and no dependency on an RTOS. Each open file/directory handle
is independent, so separate handles can be used from separate threads or
interrupt contexts as long as they do not share one handle and the same
mounted image stays alive. A single handle is not internally synchronized.

The core compiles as ISO C99. The C++ wrapper requires C++11 and needs no
C++ standard library headers: it relies only on `<stddef.h>` and `<stdint.h>`
included through `nmfs.h`, so it also works with freestanding C++ toolchains
such as AVR-GCC that ship no libstdc++ headers. The optional POSIX facade is
ISO C99 as well.

Sizes and offsets in the runtime API use `nmfs_size_t` (and signed seek
offsets use `nmfs_off_t`). The on-image format always stores 32-bit fields,
but the runtime type is `uint16_t` when `NMFS_SIZE_BITS == 16` (selected
automatically on AVR) and `uint32_t` when `NMFS_SIZE_BITS == 32`. A 16-bit
build accepts images and files up to 65535 bytes, which is the practical RAM
and flash limit of those targets, and roughly halves handle sizes and offset
arithmetic cost. The default 32-bit build keeps the full 4 GiB range.

## 2. C core quick start

```c
#include "nyamcufs/nmfs.h"
#include "my_romfs.h"   /* generated: my_romfs_data, my_romfs_size */

nmfs_fs_t fs;
nmfs_file_t file;
char buffer[32];
size_t got = 0;
nmfs_size_t position = 0;
nmfs_status_t status;

status = nmfs_fs_mount(&fs, my_romfs_data, my_romfs_size);
if (status != NMFS_OK) {
    /* handle nmfs_status_string(status) */
}

status = nmfs_file_open(&fs, &file, "/docs/readme.txt", NMFS_O_RDONLY);
if (status == NMFS_OK) {
    status = nmfs_file_size(&file, &position);
    status = nmfs_file_read(&file, buffer, sizeof(buffer), &got);
    status = nmfs_file_seek(&file, 0, NMFS_SEEK_SET, &position);
    (void)nmfs_file_close(&file);
}
```

Paths are resolved from the filesystem root; a leading `/` is optional. The
image bytes must remain valid and unmodified for as long as the filesystem
handle is used. The filesystem handle must outlive all files and directories
opened from it. `nmfs_fs_unmount()` clears the handle and makes existing open
handles return `NMFS_ERR_NOT_MOUNTED`.

### 2.1 Core data structures

Handles are caller-allocated so the library needs no heap. Their fields are
implementation details; application code must only pass them to the API.

| Type | Purpose | Typical size |
| --- | --- | --- |
| `nmfs_fs_t` | Mounted image handle: image pointer, size, root offset, header size | 8 bytes on AVR (16-bit), 16 on 32-bit MCU, 24 on 64-bit host |
| `nmfs_file_t` | Open file: filesystem pointer, data offset, size, current position | 8 bytes on AVR (16-bit), 16 on 32-bit MCU, 24 on 64-bit host |
| `nmfs_dir_t` | Directory iterator: filesystem pointer, directory block offset, next index | 6 bytes on AVR (16-bit), 12 on 32-bit MCU, 16 on 64-bit host |
| `nmfs_stat_t` | Result of `nmfs_path_stat()`: `type`, `size` | 8 bytes on 32-bit `nmfs_size_t` builds, about half on AVR |
| `nmfs_dirent_t` | Result of `nmfs_dir_read()`: `name`, `size`, `type` | pointer + size + type; proportional to `nmfs_size_t` |

`nmfs_dirent_t.name` points directly into the image and is NUL-terminated.
It remains valid while the image is alive and mounted; the pointer is not a
copy. `size` is zero for directories.

Runtime size and offset types:

| Type / macro | `NMFS_SIZE_BITS == 16` | `NMFS_SIZE_BITS == 32` |
| --- | --- | --- |
| `nmfs_size_t` | `uint16_t` (0..65535) | `uint32_t` (0..4294967295) |
| `nmfs_off_t` | `int32_t` | `int64_t` |
| `NMFS_SIZE_MAX` | `0xFFFFu` | `0xFFFFFFFFu` |
| Image/file limit | 65535 bytes (on-image fields above it are rejected as `NMFS_ERR_BAD_IMAGE`) | 4 GiB - 1 |

`NMFS_SIZE_BITS` is auto-selected in `nmfs.h`: 16 on targets with 16-bit
pointers (`__AVR__` or `UINTPTR_MAX <= 0xFFFF`), 32 otherwise. It can be
forced to `16` or `32` with a compiler define or CMake's
`NYAMCUFS_SIZE_BITS`; the library and every consumer of `nmfs.h` must use the
same value (CMake propagates it as a public compile definition when set
explicitly). `NMFS_SIZE_BITS=32` requires `sizeof(size_t) >= 4`; a 16-bit
`size_t` target such as AVR must use 16. The on-image format itself is
unchanged: descriptors are still 32-bit on disk and are range-checked when
loaded into 16-bit runtime fields.

### 2.2 Core functions

| Function | Behavior |
| --- | --- |
| `nmfs_status_string(status)` | Constant English string for logging. Never returns `NULL`. |
| `nmfs_fs_mount(fs, image, image_size)` | Validates the header and root directory block, initializes `fs`. `image` may have any alignment. On error `fs` is cleared. Checks that `image_size` fits `nmfs_size_t` and equals the header's `image_size`. |
| `nmfs_fs_mount_blob(fs, image)` | Header-driven mount for a complete self-describing blob placed at a fixed address/linker section: takes the length from the header's `image_size` instead of a separate argument. The caller must guarantee a complete 24-byte header and all bytes declared by it are mapped contiguously; truncation cannot be detected, but all offsets/lengths and the 16-bit size limit are still validated. |
| `nmfs_fs_unmount(fs)` | Clears `fs`. Existing handles referring to it become `NMFS_ERR_NOT_MOUNTED`. |
| `nmfs_path_stat(fs, path, stat)` | Resolves a path and returns type and length. |
| `nmfs_path_data(fs, path, data, size)` | Resolves a regular file and returns a read-only pointer directly into the mounted image plus its size; no copy. A directory returns `NMFS_ERR_IS_DIRECTORY`. On error `*data = NULL`, `*size = 0`. |
| `nmfs_file_open(fs, file, path, flags)` | Opens a regular file. `flags` must be `NMFS_O_RDONLY` (`0`); any other value returns `NMFS_ERR_READ_ONLY`. Opening a directory returns `NMFS_ERR_IS_DIRECTORY`. On error `file` is cleared. |
| `nmfs_file_close(file)` | Clears a file handle. Closing an already cleared handle succeeds. |
| `nmfs_file_read(file, buffer, capacity, bytes_read)` | Reads up to `capacity` bytes from the current position and advances it. `*bytes_read` is zeroed first. At or beyond EOF it returns `NMFS_OK` with 0 bytes. `buffer == NULL` is allowed only when `capacity == 0`. `capacity` and `*bytes_read` are `size_t`; on 16-bit builds a single call transfers at most 65535 bytes. |
| `nmfs_file_seek(file, offset, whence, new_position)` | Moves the position using `NMFS_SEEK_SET`, `NMFS_SEEK_CUR`, or `NMFS_SEEK_END`. Positions `0..NMFS_SIZE_MAX` are valid, including positions past EOF; a read there returns 0. A negative or out-of-range result returns `NMFS_ERR_INVALID_ARGUMENT`. |
| `nmfs_file_tell(file, position)` | Stores the current position. |
| `nmfs_file_size(file, size)` | Stores the file length. |
| `nmfs_file_data(file, data, size)` | Returns a read-only pointer directly into the mounted image plus the complete file length; no copy. The current file position is unchanged. On error `*data = NULL`, `*size = 0`. |
| `nmfs_dir_open(fs, dir, path)` | Opens a directory for iteration. A file path returns `NMFS_ERR_NOT_DIRECTORY`. |
| `nmfs_dir_read(dir, entry)` | Returns `NMFS_OK` and fills `entry`, or `NMFS_END_OF_DIRECTORY` when done. Only real entries are returned, sorted bytewise; `.` and `..` are not stored. |
| `nmfs_dir_rewind(dir)` | Resets the iterator to the first entry. |
| `nmfs_dir_close(dir)` | Clears a directory iterator. Closing an already cleared handle succeeds. |

Out-pointer arguments (except optional `bytes_read` behavior noted above) are
required and must not be `NULL`. Passing `NULL` for an object pointer returns
`NMFS_ERR_INVALID_ARGUMENT` (or `NMFS_ERR_NOT_MOUNTED` where documented above
for an unmounted filesystem).

### 2.3 Status codes

| Code | Meaning |
| --- | --- |
| `NMFS_OK` (0) | Success. |
| `NMFS_END_OF_DIRECTORY` (1) | Non-error end of directory from `nmfs_dir_read()`. |
| `NMFS_ERR_INVALID_ARGUMENT` | Null pointer, bad `whence`, negative seek target, closed handle, or invalid buffer/count combination. |
| `NMFS_ERR_NOT_MOUNTED` | `fs->image` is `NULL` (unmounted or failed mount). |
| `NMFS_ERR_BAD_IMAGE` | Malformed image header, table, entry, offset, or length. |
| `NMFS_ERR_UNSUPPORTED_VERSION` | Recognized magic but unknown `format_version`. |
| `NMFS_ERR_NOT_FOUND` | Path or component does not exist. |
| `NMFS_ERR_NOT_DIRECTORY` | A non-directory was used as a directory, or a trailing `/` was applied to a file. |
| `NMFS_ERR_IS_DIRECTORY` | `nmfs_file_open()` was called on a directory. |
| `NMFS_ERR_NAME_TOO_LONG` | A path component exceeds `NMFS_NAME_MAX` (255 bytes). |
| `NMFS_ERR_PATH_TOO_DEEP` | Path resolution descended more than `NMFS_MAX_PATH_DEPTH` directories. |
| `NMFS_ERR_READ_ONLY` | Non-read-only open flags were requested. |

### 2.4 Compile-time settings

| Macro | Default | Effect |
| --- | --- | --- |
| `NMFS_SIZE_BITS` | auto: `16` on AVR/16-bit pointers, `32` otherwise | Width of `nmfs_size_t`/`nmfs_off_t` and of the runtime image/file limit. Must be identical for the library and all users of `nmfs.h`. |
| `NMFS_MAX_PATH_DEPTH` | `32` | Number of parent offsets kept on the resolver's local stack (`sizeof(nmfs_size_t) * value` bytes: 64 on AVR with 16-bit sizes, 128 on 32-bit builds). Override when compiling `src/nmfs.c` if deeper paths are required. |
| `NMFS_NAME_MAX` | `255u` | Fixed format limit, not intended to be overridden. |
| `NMFS_POSIX_*` | see section 4 | Configure only the optional POSIX facade. |

### 2.5 Zero-copy access to file bytes

For assets stored in flash/ROM it is often unnecessary (and expensive in RAM)
to copy bytes through `nmfs_file_read()`. Two functions return pointers
directly into the immutable image:

```c
const uint8_t *bytes = NULL;
nmfs_size_t size = 0;

/* By path: no open handle required. */
if (nmfs_path_data(&fs, "/fonts/font.bin", &bytes, &size) == NMFS_OK) {
    /* bytes[0..size-1] is valid while the image stays mounted. */
}

/* By open handle: always the complete file, current position is unchanged. */
nmfs_file_t file;
if (nmfs_file_open(&fs, &file, "/hello.txt", NMFS_O_RDONLY) == NMFS_OK) {
    if (nmfs_file_data(&file, &bytes, &size) == NMFS_OK) {
        /* size == 17, even if the file was partially read before. */
    }
}
```

Rules and caveats:

- The returned memory is read-only (`const uint8_t *`) and points inside the
  mounted image. It must not be modified or freed and is valid only while the
  image is alive and mounted.
- The functions do not allocate or copy and do not change any seek position.
- A path to a directory returns `NMFS_ERR_IS_DIRECTORY`. For a zero-length
  file `*size` is 0 and `*data` is a valid non-`NULL` pointer that must not be
  dereferenced.
- On error both output values are cleared (`*data = NULL`, `*size = 0`).
- The data offset of an arbitrary file is not guaranteed to be aligned for
  wider types or DMA. Use the generator's `--data-align N` option (see section
  5) to place every file at an offset relative to the image start that is a
  multiple of `N`; also ensure the image base itself is `N`-byte aligned if
  absolute alignment is required. Casting `bytes` to `uint16_t *`, `uint32_t *`
  or a DMA descriptor type requires checking both conditions.

## 3. C++ wrapper

`include/nyamcufs/nmfs.hpp` is a header-only C++11 wrapper over the C core.
It compiles with exceptions and RTTI disabled (`-fno-exceptions -fno-rtti`),
performs no dynamic allocation, and owns handles through destructors.

```cpp
#include "nyamcufs/nmfs.hpp"
#include "my_romfs.h"

nmfs::FileSystem fs;
if (fs.mount(my_romfs_data) != nmfs::Status::ok) {  /* handle error */ }

nmfs::File file;
if (fs.open("/hello.txt", file) != nmfs::Status::ok) { /* ... */ }

char buffer[64];
size_t bytes = 0;
file.read(buffer, sizeof(buffer), bytes);

nmfs::Directory dir;
nmfs::DirectoryEntry entry;
bool has_entry = false;
if (fs.open_directory("/docs", dir) == nmfs::Status::ok) {
    while (dir.read(entry, has_entry) == nmfs::Status::ok && has_entry) {
        /* entry.name, entry.type, entry.size */
    }
}
```

Key points:

- `nmfs::Status` is a scoped enum mirroring `nmfs_status_t`;
  `nmfs::to_string(status)` returns the same text as the C function.
- `Type` is `nmfs::Type::file` or `nmfs::Type::directory`;
  `Stat` has `type` and `size`. `nmfs::Size` is an alias of `nmfs_size_t`
  and `nmfs::Offset` is an alias of `nmfs_off_t`; `Stat::size`,
  `DirectoryEntry::size`, `tell()`, `size()`, and the `seek()` result use
  `nmfs::Size`, while `seek()` offsets use `nmfs::Offset`. On default 32-bit
  builds these are `uint32_t` and `int64_t`; on AVR they are `uint16_t` and
  `int32_t`.
- `FileSystem::mount(const uint8_t (&image)[N])` is a convenience
  overload for complete arrays such as generated images. The generated header
  declares `extern const uint8_t <symbol>_data[N]`, so the array bound is
  known. Use `mount(pointer, size)` for `void *` buffers or partial arrays,
  and `mount_blob(pointer)` when the image is a complete self-describing blob
  at a fixed address whose length is not available as a value (see section
  7).
- `Directory::read(entry, has_entry)` returns `Status::ok` with
  `has_entry == false` at end of directory. Errors return a non-ok status and
  set `has_entry` to `false`.
- `fs.data(path, bytes, size)` and `file.data(bytes, size)` expose the
  zero-copy access described in section 2.5. On error they return a non-ok
  status and set `bytes = nullptr`, `size = 0`.
- `File` and `Directory` are move-only. Moving transfers the open handle and
  clears the source. Destruction closes the handle if it is still open.
- `FileSystem` is non-copyable. It must outlive any `File`/`Directory` opened
  from it. Calling `unmount()` invalidates open handles; subsequent operations
  return `Status::not_mounted`.
- No exception classes or RTTI are used. All failures are returned as
  `Status`.

## 4. Optional POSIX-style facade

The facade is a separate library target (`nyamcufs_posix`) over the C core.
It is **optional**: link it only when you want POSIX-shaped calls to the ROM
filesystem. In particular, do not link it into a hosted application that
already uses the system libc for file access unless you intentionally want
these calls. By default its symbols are prefixed with `nmfs_`, so even then
they do not replace `open`, `read`, or `close`.

### 4.1 Setup and state

```c
#include "nyamcufs/nmfs_posix.h"
#include "my_romfs.h"

if (nmfs_posix_mount(my_romfs_data, my_romfs_size) != 0) {
    /* errno is set when NMFS_POSIX_USE_ERRNO is enabled */
}

int fd = nmfs_open("/hello.txt", NMFS_O_RDONLY);
if (fd >= 0) {
    char buffer[32];
    nmfs_ssize_t n = nmfs_read(fd, buffer, sizeof(buffer));
    nmfs_off_t end = nmfs_lseek(fd, 0, NMFS_SEEK_END);
    nmfs_close(fd);
    (void)n;
    (void)end;
}
```

The facade has one global mounted filesystem and fixed static tables:

| Macro | Default | Meaning |
| --- | --- | --- |
| `NMFS_POSIX_MAX_FDS` | `8` | Number of open descriptors. |
| `NMFS_POSIX_MAX_DIRS` | `4` | Number of simultaneously open directory streams. |
| `NMFS_POSIX_FD_BASE` | `3` | First descriptor number returned by `open` (3 avoids 0/1/2 stdio descriptors). |
| `NMFS_POSIX_PREFIX` | `nmfs_` | Symbol prefix for POSIX names; empty gives `open`, `read`, etc. |
| `NMFS_POSIX_USE_ERRNO` | `1` (source default) | Set `errno` on failures. Requires POSIX errno constants; define `0` for C-standard-only toolchains. CMake probes the compiler and selects `0` automatically when the constants are missing. |

`nmfs_posix_mount(image, size)` remounts if already mounted and invalidates
all previous descriptors and directory streams. `nmfs_posix_unmount()` closes
everything and clears the mounted filesystem. The facade is not thread-safe;
guard it or use the core directly for concurrent access.

### 4.2 Functions

With the default prefix, these are the available functions:

| Function | Semantics |
| --- | --- |
| `nmfs_open(path, flags, ...)` | Opens a regular file read-only. Only `flags == NMFS_O_RDONLY` (`0`) is accepted; any other flags fail with `EROFS`. The variadic argument is accepted for POSIX call compatibility and ignored. |
| `nmfs_close(fd)` | Closes a descriptor. Returns 0 or -1 (`EBADF`). |
| `nmfs_read(fd, buffer, count)` | Returns bytes read (0 at/past EOF) or -1. `buffer == NULL` with `count == 0` is allowed. |
| `nmfs_lseek(fd, offset, whence)` | `whence` is `NMFS_SEEK_SET`, `NMFS_SEEK_CUR`, or `NMFS_SEEK_END` (values 0, 1, 2). Returns the new offset or -1. Positions past EOF are allowed. |
| `nmfs_fstat(fd, stat)` | Fills `nmfs_stat_t` (`type`, `size`). Returns 0 or -1. |
| `nmfs_stat(path, stat)` | Same for a path. Returns 0 or -1. |
| `nmfs_opendir(path)` | Returns a pointer to a static stream slot or `NULL`. |
| `nmfs_readdir(dir)` | Yields `"."`, `".."`, then the real entries; returns `NULL` at end (without changing `errno`) or on error. |
| `nmfs_closedir(dir)` | Closes a stream. Returns 0 or -1 (`EBADF`). |
| `nmfs_rewinddir(dir)` | Resets a stream to `"."`. Returns `void`; invalid streams report through `errno`. |

`nmfs_posix_dirent_t` contains `d_name[NMFS_NAME_MAX + 1]`, `d_size` (type
`nmfs_size_t`), and `d_type` (`NMFS_TYPE_FILE`/`NMFS_TYPE_DIRECTORY`). The
returned pointer is valid until the next `readdir`/`closedir` on that stream.

The signed facade types follow the core's runtime size width:
`nmfs_off_t` is `int32_t` when `NMFS_SIZE_BITS == 16` and `int64_t` when it is
`32`; `nmfs_ssize_t` is an alias of `nmfs_off_t`. On 16-bit builds `lseek()`
accepts offsets and returns positions in `0..NMFS_SIZE_MAX` (65535), and
`read()` returns at most that many bytes per call.

### 4.3 errno mapping

When `NMFS_POSIX_USE_ERRNO` is enabled (the source default), failures set
`errno`. This mode requires all of `EBADF`, `EINVAL`, `EMFILE`, `EIO`,
`ENOENT`, `ENODEV`, `ENOTDIR`, `EISDIR`, `ENAMETOOLONG`, and `EROFS` to be
defined by `<errno.h>`. IAR DLIB and the ARM Compiler 5/6 C libraries define
only the C-standard values (`EDOM`, `ERANGE`, `EILSEQ`), so the source stops
with a descriptive `#error` if errno mode is requested there; CMake detects
this during configuration and builds the facade with `NMFS_POSIX_USE_ERRNO=0`.
For a manual build on such a toolchain, pass `-DNMFS_POSIX_USE_ERRNO=0`.

When enabled, failures map as follows:

| Condition | errno |
| --- | --- |
| `NMFS_ERR_INVALID_ARGUMENT`, `NULL` stat argument, bad/negative seek | `EINVAL` |
| Not mounted (`nmfs_posix_mount` not called or unmounted) | `ENODEV` |
| Malformed/unsupported image | `EIO` |
| Path not found | `ENOENT` |
| Non-directory used as a directory or trailing slash on a file | `ENOTDIR` |
| `open` on a directory | `EISDIR` |
| Name/path component too long or too deep | `ENAMETOOLONG` |
| Non-read-only open flags | `EROFS` |
| Invalid/closed descriptor or directory stream | `EBADF` |
| Descriptor or directory stream pool exhausted | `EMFILE` |

End of directory is not an error and does not change `errno`. With
`NMFS_POSIX_USE_ERRNO=0`, the facade does not include `<errno.h>` and does not
set `errno`; return values alone report failure.

### 4.4 Differences from full POSIX and prefix modes

- The filesystem is read-only; there is no `write`, `unlink`, `mkdir`, etc.
- `fstat`/`stat` fill the small `nmfs_stat_t` rather than the host's
  `struct stat`, and there are no permission bits, owner, or timestamps.
- The core has no working directory; every path is resolved from the image
  root (`.`, `..`, and absolute/relative forms still work relative to root).
- Directory streams come from a fixed static pool; `closedir` does not free
  heap memory because nothing was allocated.
- With the default prefix, use `nmfs_open`, `nmfs_read`, `nmfs_lseek`,
  `nmfs_stat`, and so on. The POSIX header is self-contained and does not
  include the host `<fcntl.h>`, `<unistd.h>`, `<dirent.h>`, or
  `<sys/stat.h>`.
- For bare-metal retargeting where the application expects the unprefixed
  names, configure `NYAMCUFS_POSIX_PREFIX` to an empty string (or define
  `NMFS_POSIX_PREFIX=`). This exports `open`, `close`, `read`, `lseek`,
  `fstat`, `stat`, `opendir`, `readdir`, `closedir`, and `rewinddir`. In that
  mode this header's own types are used; do not mix it with host POSIX headers
  in the same translation unit, and verify that your C library's expected
  calling convention/ABI matches `nmfs_ssize_t`/`nmfs_off_t` (`int64_t` on
  32-bit size builds, `int32_t` on 16-bit size builds).
  If you need to plug into a hosted libc, a thin retarget layer in application
  code calling the default `nmfs_*` functions is usually safer.

## 5. Image generator

`tools/nmfs_gen.py` is a standalone Python 3 script (standard library only).

```text
python tools/nmfs_gen.py <source-dir> -o <output.c> [--symbol NAME] [--raw FILE] [--data-align N]

options:
  -o, --output PATH   output .c/.cpp/.cc/.cxx source; matching .h is written next to it
  --symbol NAME       base C identifier, default nmfs_image
  --raw FILE          also write the raw binary image (useful for tests/debugging)
  --data-align N      pad file data start offsets to a power-of-two alignment N
                      (1..65536, default 1)
  --version           print generator version
```

Examples:

```bash
python tools/nmfs_gen.py assets -o generated/romfs.c --symbol my_romfs
python tools/nmfs_gen.py assets -o generated/romfs.c --symbol my_romfs --raw build/romfs.bin
python tools/nmfs_gen.py assets -o generated/romfs.c --symbol my_romfs --data-align 4
```

Generated files:

- `romfs.h` declares:

  ```c
  extern const uint8_t my_romfs_data[1234];
  extern const size_t my_romfs_size;
  ```

  with `extern "C"` guards for C++.
- `romfs.c` defines the array and `const size_t my_romfs_size = sizeof(my_romfs_data);`.
  The generated source is valid C and C++ (the header's `extern "C"`
  declaration gives the definitions C linkage when compiled as C++).

Generator rules:

- Only regular files and directories are packed. Symbolic links and special
  files (devices, FIFOs, sockets) are rejected with an error.
- Names are encoded as UTF-8 and must fit in 1..255 bytes. Names that are not
  valid UTF-8 are rejected. `/` and NUL cannot occur in names.
- Entries are sorted by encoded name bytes; output is byte-for-byte
  deterministic for the same tree and independent of absolute paths.
- Empty files and empty directories are supported. Files' permissions and
  timestamps are ignored by design.
- `--data-align N` inserts zero padding before each file's data so its
  `data_offset` (relative to the start of the image) is a multiple of `N`.
  `N` must be a power of two from 1 through 65536; the default is 1, which
  produces the compact layout without padding. Empty files receive an aligned
  offset as well. Absolute alignment additionally requires the image base to
  be `N`-byte aligned. This is useful for zero-copy access (section 2.5), DMA,
  or casting file data to wider types. It does not change the image format
  version and the reader does not need to know the alignment.
- The image limit is 4 GiB - 1; larger trees fail with an error.
- Output parent directories are created as needed. Keep the output outside the
  packed source directory so a previous generation is not packed on the next
  run.

## 6. CMake integration

### 6.1 Targets and options

| Target | Kind | Links |
| --- | --- | --- |
| `NyaMcuFs::nyamcufs` | Static C library | none |
| `NyaMcuFs::nyamcufs_cpp` | Header-only C++11 interface | `NyaMcuFs::nyamcufs` |
| `NyaMcuFs::nyamcufs_posix` | Optional static C library | `NyaMcuFs::nyamcufs` |

`target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs_cpp)` is enough to get
both the wrapper header and the core C library. `NyaMcuFs::nyamcufs_posix`
exists only when `NYAMCUFS_BUILD_POSIX` is `ON`.

| Option / cache variable | Default | Description |
| --- | --- | --- |
| `NYAMCUFS_SIZE_BITS` | `AUTO` | Runtime size/offset width: `AUTO` (16 on AVR/16-bit pointers, 32 otherwise), `16`, or `32`. When set explicitly it is exported as the public compile definition `NMFS_SIZE_BITS=...`. |
| `NYAMCUFS_BUILD_POSIX` | `ON` | Build the optional POSIX facade target. |
| `NYAMCUFS_POSIX_USE_ERRNO` | `ON` | Set `errno` from facade calls when POSIX errno constants exist. |
| `NYAMCUFS_POSIX_PREFIX` | `nmfs_` | POSIX symbol prefix; empty exports unprefixed names. |
| `NYAMCUFS_POSIX_MAX_FDS` | `8` | Descriptor table size. |
| `NYAMCUFS_POSIX_MAX_DIRS` | `4` | Directory stream table size. |
| `NYAMCUFS_POSIX_FD_BASE` | `3` | First descriptor number. |
| `NYAMCUFS_BUILD_TESTS` | `OFF` | Build and register C/C++/Python tests (needs Python 3 for generator tests). |
| `NYAMCUFS_BUILD_EXAMPLES` | `OFF` | Build the short-files C and C++ examples. |
| `NYAMCUFS_INSTALL` | `ON` for top-level, `OFF` as a subproject | Generate install and package export rules. |

The C++ wrapper target is always created. C++ is enabled only when tests or
examples are requested, or when the parent project already enables C++; a pure
C embedded build does not need a C++ compiler.

The C library targets do not use `target_compile_features()` or
`C_STANDARD` target properties, because CMake's feature tables do not cover
ARMCC 5 or IAR and would reject those compilers at generate time. Instead the
required dialect flags are added per compiler (`--c99` for ARMCC, `-std=c99`
for GNU/Clang/ARMClang, no extra flag for MSVC and IAR). The C++ wrapper
interface adds `--cpp11` only for ARMCC; other C++ compilers keep the standard
chosen by the consuming project (C++11 or newer is required). Static-library
CMake builds were verified with IAR 8.40, ARMCC 5.06, and ARMCLANG 6.18
toolchain files, in addition to full GCC/MSVC builds.

### 6.2 FetchContent

```cmake
include(FetchContent)
FetchContent_Declare(NyaMcuFs
  GIT_REPOSITORY <repository-url>
  GIT_TAG        v0.4.0
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(NyaMcuFs)

target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs)
```

Options such as `NYAMCUFS_BUILD_TESTS` can be set before
`FetchContent_MakeAvailable`; they default to OFF so the dependency does not
add tests/examples to the parent build.

### 6.3 Git submodule / add_subdirectory

```bash
git submodule add <repository-url> third_party/NyaMcuFs
```

```cmake
add_subdirectory(third_party/NyaMcuFs)
target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs)
```

When used as a subproject, install rules are off by default. Set
`NYAMCUFS_INSTALL ON` before `add_subdirectory` if the parent installs this
dependency too.

### 6.4 Installed package

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /path/to/prefix
```

```cmake
find_package(NyaMcuFs 0.1 CONFIG REQUIRED)
target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs)
# optional:
# target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs_posix)
# target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs_cpp)
```

The package installs headers under `<prefix>/include/nyamcufs`, libraries
under `<prefix>/lib`, and CMake package files under
`<prefix>/lib/cmake/NyaMcuFs`. The package version file uses
`SameMinorVersion` compatibility, matching the pre-1.0 policy in
[versioning.md](versioning.md).

### 6.5 Building and testing this repository

```bash
cmake -S . -B build -G Ninja \
  -DNYAMCUFS_BUILD_TESTS=ON \
  -DNYAMCUFS_BUILD_EXAMPLES=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

CTest runs the core C tests, POSIX facade tests (when enabled), C++ wrapper
tests (when a C++ compiler is available), and Python generator tests (when
Python 3 is found). The example programs are `nyamcufs_example_short_files`
and `nyamcufs_example_short_files_cpp`.

## 7. Manual integration and embedded toolchains

The library needs no generated configuration header. For a manual build,
add the include directory and compile the C sources directly:

- Core only: `src/nmfs.c` (plus `src/nmfs_format.h` and
  `include/nyamcufs/nmfs.h`).
- With POSIX facade: also compile `src/nmfs_posix.c`; both headers are in
  `include/nyamcufs/`.
- C++ wrapper: add `include/nyamcufs/nmfs.hpp` to the include path; nothing
  extra to compile. Link the core.

The core uses only `<stddef.h>` and `<stdint.h>` and contains no heap or
stdio calls. The compiler may still emit calls to `memcpy`/`memset` for
block moves/initializations at higher optimization levels; these are normally
provided by the toolchain runtime (newlib, IAR DLIB, ARM C library, or a
freestanding `memcpy`/`memset` implementation in the application).

Place the generated image array in non-volatile memory. A plain
`const uint8_t` array normally goes to `.rodata`; if the linker script copies
`.rodata` to RAM, put the object into a flash section (for example with a
linker section attribute or an object-specific section option) so it is not
copied at startup. The core does not require any particular alignment for the
image.

### Fixed-address and externally generated blobs

The library does not require the C array produced by `nmfs_gen.py` or a
compile-time known length. Any tool that emits a valid format-v1 binary
(`nmfs_gen.py --raw` or another generator) can place the image in firmware
at a fixed flash address, in a custom linker section, or append it with
`objcopy`/`incbin`. In that case the size may only be known to the linker
script, or stored in the image header itself.

Three mounting options, in order of increasing independence:

1. **Linker start/end symbols.** `objcopy -I binary` and many linker scripts
   expose both ends of the blob:

   ```c
   extern const uint8_t _binary_romfs_bin_start[];
   extern const uint8_t _binary_romfs_bin_end[];
   (void)nmfs_fs_mount(&fs, _binary_romfs_bin_start,
                       (size_t)(_binary_romfs_bin_end - _binary_romfs_bin_start));
   ```

2. **Compile-time array.** If the blob is included as a complete C array,
   use `sizeof(array)` (or the C++ `fs.mount(array)` overload). The separate
   `<symbol>_size` variable emitted by the generator is only a convenience.

3. **Header-declared length.** If only the start address is available (for
   example a fixed flash offset `const uint8_t *image = (const uint8_t *)0x08010000;`
   or a single linker symbol), call:

   ```c
   nmfs_status_t status = nmfs_fs_mount_blob(&fs, image);
   ```

   `nmfs_fs_mount_blob(fs, image)` reads `image_size` from the 24-byte image
   header and then applies the same structural validation as
   `nmfs_fs_mount()`. The caller must guarantee that the complete header and
   all bytes declared by it are mapped contiguously: unlike the two-argument
   form, this function cannot detect that the actual allocation is shorter
   than the header's declared size. All relative offsets and lengths, and on
   16-bit builds the 65535-byte limit, are still checked. The C++ equivalent
   is `fs.mount_blob(image)`.

No separate `size` value has to be stored in firmware for option 3 beyond
the `image_size` field already present in every image header.

For zero-copy access to files that will be cast to wider types or passed to
DMA, generate the image with `--data-align 4` (or 2/8/...) and place the blob
at an address aligned to the same boundary; then every file's `data_offset`
and absolute address are aligned.

A concrete raw blob is committed as `examples/short_files/romfs.bin`. Its
human-readable description is
[`examples/short_files/CONTENTS.md`](../examples/short_files/CONTENTS.md),
which lists every directory and file, sizes, and SHA-256 hashes for all files
and for the blob itself. `examples/short_files/SHA256SUMS` contains the same
hashes in `sha256sum -c` format for the blob and all source assets; the
generator tests verify both files against the rebuilt image.

The embedded sections below were verified with the toolchains listed.
Compilation was checked for the C core, POSIX facade, generated image source,
and C++ wrapper; no target binary was executed (the host CTest suite covers
runtime behavior).

### IAR Embedded Workbench for ARM

Verified with **IAR ANSI C/C++ Compiler 8.40.2.214/W32 for ARM**. Direct
compilation with strict warnings and full optimization passed for all
library pieces:

```bat
set ICCARM=C:\Program Files (x86)\IAR Systems\Embedded Workbench 8.3\arm\bin\iccarm.exe
set DLIB=C:\Program Files (x86)\IAR Systems\Embedded Workbench 8.3\arm\inc\c\DLib_Config_Normal.h

"%ICCARM%" --cpu=Cortex-M0+ --fpu=None --endian=little "--dlib_config=%DLIB%" ^
  --strict --warnings_affect_exit_code -Ohz -Iinclude -c src/nmfs.c
"%ICCARM%" --cpu=Cortex-M0+ --fpu=None --endian=little "--dlib_config=%DLIB%" ^
  --strict --warnings_affect_exit_code -Ohz -DNMFS_POSIX_USE_ERRNO=0 -Iinclude -c src/nmfs_posix.c
"%ICCARM%" --cpu=Cortex-M0+ --fpu=None --endian=little "--dlib_config=%DLIB%" ^
  --strict --warnings_affect_exit_code -Ohz -Iinclude -Iexamples\short_files -c examples\short_files\romfs.c
"%ICCARM%" --cpu=Cortex-M0+ --fpu=None --endian=little "--dlib_config=%DLIB%" ^
  --strict --warnings_affect_exit_code -Ohz --c++ --no_exceptions --no_rtti ^
  -Iinclude -Iexamples\short_files -c app.cpp
```

1. Add `include` to the include paths and add `src/nmfs.c` (and optionally
   `src/nmfs_posix.c`) plus the generated image `.c` to the project. The
   sources use C99 and compile cleanly with the IAR C compiler; the C++
   wrapper compiles with `--c++ --no_exceptions --no_rtti`.
2. IAR DLIB's `<errno.h>` defines only `EDOM`, `ERANGE`, `EFPOS`, and
   `EILSEQ`, not the POSIX constants. Compile `nmfs_posix.c` with
   `NMFS_POSIX_USE_ERRNO=0` (CMake does this automatically) and check return
   values directly.
3. If the POSIX facade is used, keep the default `NMFS_POSIX_PREFIX=nmfs_`
   and call `nmfs_open`, `nmfs_read`, etc., or set `NMFS_POSIX_PREFIX=` for
   both the library source and application files to export unprefixed names.
4. For a CMake static-library build, use `CMAKE_SYSTEM_NAME Generic`,
   `CMAKE_SYSTEM_PROCESSOR arm`, `CMAKE_TRY_COMPILE_TARGET_TYPE
   STATIC_LIBRARY`, `CMAKE_C_COMPILER=.../iccarm.exe`, and put `--cpu`,
   `--fpu`, `--endian`, and `--dlib_config` in `CMAKE_C_FLAGS_INIT`. Use the
   8.3 short path (`C:/PROGRA~2/IARSYS~1/EMBEDD~1.3/...`) if the install path
   contains spaces, because CMake splits unquoted flags. The errno probe then
   fails and the facade is automatically built with `NMFS_POSIX_USE_ERRNO=0`.
5. To expose the image through the C library's stdio, write the usual IAR
   low-level I/O hooks (the exact hook names and prototypes depend on the
   DLIB configuration) and forward them to the core or facade calls. Keep
   the ROM filesystem as the only backing store if you want all file I/O
   served from it.

### MDK-ARM (ARM Compiler 5 and 6)

Verified with **ARM Compiler 5.06 update 7 (build 960)** (`armcc.exe`) and
**Arm Compiler for Embedded 6.18** (`armclang.exe`) from MDK-Plus 5.37.

ARM Compiler 5.06:

```bat
set ARMCC=C:\Dev\Keil_v5\ARM\ARM_Compiler_5.06u7\bin\armcc.exe
"%ARMCC%" --c99 --cpu=Cortex-M0+ --littleend --thumb --diag_error=warning -Ospace ^
  -Iinclude -c src/nmfs.c
"%ARMCC%" --c99 --cpu=Cortex-M0+ --littleend --thumb --diag_error=warning -Ospace ^
  -Iinclude -DNMFS_POSIX_USE_ERRNO=0 -c src/nmfs_posix.c
"%ARMCC%" --cpp --cpp11 --cpu=Cortex-M0+ --littleend --thumb --diag_error=warning -Ospace ^
  -Iinclude -Iexamples\short_files -c app.cpp
```

ARM Compiler 6.18:

```bat
set ARMCLANG=C:\Dev\Keil_v5\ARM\ARMCLANG\bin\armclang.exe
"%ARMCLANG%" --target=arm-arm-none-eabi -mcpu=cortex-m0plus -mthumb -std=c99 ^
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -Iinclude -c src/nmfs.c
"%ARMCLANG%" --target=arm-arm-none-eabi -mcpu=cortex-m0plus -mthumb -std=c99 ^
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -Iinclude ^
  -DNMFS_POSIX_USE_ERRNO=0 -c src/nmfs_posix.c
"%ARMCLANG%" --target=arm-arm-none-eabi -mcpu=cortex-m0plus -mthumb -std=c++11 ^
  -fno-exceptions -fno-rtti -Wall -Wextra -Wpedantic -Werror -Iinclude -Iexamples\short_files ^
  -c app.cpp
```

1. Add `src/nmfs.c` (and optionally `src/nmfs_posix.c`), the generated image
   `.c`, and the `include` directory to the target. ARM Compiler 5 uses
   `--c99` for C files; ARM Compiler 6 accepts `-std=c99`. For the C++ wrapper
   use `--cpp --cpp11` with ARM Compiler 5, or `-std=c++11` with ARM Compiler
   6; no exceptions or RTTI are needed.
2. Both ARM C libraries define only C-standard errno values by default, so
   compile the POSIX facade with `NMFS_POSIX_USE_ERRNO=0` (CMake detects this
   automatically when the compiler probe fails).
3. The default `nmfs_` POSIX prefix avoids clashing with the ARM C library.
   Forward the library's retarget hooks (`_sys_open`, `_sys_read`,
   `_sys_close`, `_sys_seek`, `_sys_flen`, etc., for microlib or the standard
   library as configured in your project) to the facade or core.
4. For CMake static-library builds, CMake 3.28 recognizes ARMCC 5.06 and
   ARMClang 6.18 directly. Set `CMAKE_SYSTEM_NAME Generic`,
   `CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY`, the respective compiler
   path, and CPU flags (`--cpu=Cortex-M0+ --littleend --thumb` for ARMCC,
   `CMAKE_SYSTEM_PROCESSOR=cortex-m0plus` and
   `CMAKE_C_COMPILER_TARGET=arm-arm-none-eabi` for ARMClang). The generated
   library targets avoid CMake compile-feature tables, so ARMCC 5 configures
   and archives without errors.

### Atmel Studio 7 / AVR-GCC (8-bit AVR)

Verified with the **AVR 8-bit GNU Toolchain 3.6.2 (avr-gcc/avr-g++ 5.4.0)**
bundled with Atmel Studio 7.0, targeting `atmega328p`:

```bat
set AVR=C:\Program Files (x86)\Atmel\Studio\7.0\toolchain\avr8\avr8-gnu-toolchain\bin
"%AVR%\avr-gcc.exe" -mmcu=atmega328p -std=c99 -Os -Wall -Wextra ^
  -Wconversion -Wshadow -Werror -Iinclude -c src/nmfs.c
"%AVR%\avr-gcc.exe" -mmcu=atmega328p -std=c99 -Os -Wall -Wextra ^
  -Wconversion -Wshadow -Werror -Iinclude -DNMFS_POSIX_USE_ERRNO=0 -c src/nmfs_posix.c
"%AVR%\avr-g++.exe" -mmcu=atmega328p -std=gnu++11 -fno-exceptions -fno-rtti -Os ^
  -Wall -Wextra -Wconversion -Wshadow -Werror -Iinclude -c app.cpp
```

Notes for 8-bit AVR:

- AVR has 16-bit pointers and `size_t`, so `nmfs.h` automatically selects
  `NMFS_SIZE_BITS=16`: `nmfs_size_t` is `uint16_t`, `nmfs_off_t` is
  `int32_t`, and `NMFS_SIZE_MAX` is 65535. Images and files are therefore
  limited to 65535 bytes, which matches the addressable memory of these
  devices. The on-image format is unchanged (32-bit fields); the loader
  rejects images/files that do not fit into the 16-bit runtime type with
  `NMFS_ERR_BAD_IMAGE`. Forcing `NMFS_SIZE_BITS=32` on AVR is rejected at
  compile time.
- Handles are 8 bytes (`nmfs_fs_t`, `nmfs_file_t`) and 6 bytes (`nmfs_dir_t`)
  on AVR. The resolver parent stack is 64 bytes at the default depth.
- The C++ wrapper includes no libstdc++ headers. It uses only `<stddef.h>`
  and `<stdint.h>` from `nmfs.h`, so it compiles with freestanding AVR-G++
  where `<cstddef>`/`<cstdint>` are unavailable. Wrapper types are
  `nmfs::Size` (`uint16_t`) and `nmfs::Offset` (`int32_t`) on AVR;
  `size_t` is in the global namespace.
- avr-libc's `<errno.h>` defines the POSIX errno names as aliases of
  `ENOERR` (0). The default `NMFS_POSIX_USE_ERRNO=1` therefore compiles, but
  `errno` does not distinguish errors; check return values, or pass
  `-DNMFS_POSIX_USE_ERRNO=0` to remove the errno code (`-Os` sizes below:
  1.67 KiB text with errno vs 1.43 KiB without, both 1.14 KiB static tables
  with default pools).
- For reference, `src/nmfs.c` compiled with `-Os -mmcu=atmega328p` produces
  about 4.1 KiB (4242 bytes) of code and no static RAM with the 16-bit
  runtime type (versus 4910 bytes when it was fixed at 32-bit). The host
  test suite can also be run with `-DNYAMCUFS_SIZE_BITS=16` to exercise the
  16-bit runtime type on a 64-bit host.

### MounRiver Studio II (WCH ARM and RISC-V)

Verified with the toolchains bundled under MounRiver Studio II
(`...\resources\app\resources\win32\components\WCH\Toolchain`):

| Toolchain | Compiler | Target flags |
| --- | --- | --- |
| WCH GNU Arm Embedded 9-2020-q2-update (9.3.1) | `arm-none-eabi-gcc` / `g++` | `-mcpu=cortex-m0plus -mthumb` |
| xPack GNU RISC-V Embedded GCC 8.2.0 | `riscv-none-embed-gcc` / `g++` | `-march=rv32imac -mabi=ilp32` |
| WCH RISC-V GCC 12.2.0 | `riscv-wch-elf-gcc` / `g++` | `-march=rv32imac -mabi=ilp32` |
| WCH RISC-V GCC 15.2.0 | `riscv32-wch-elf-gcc` / `g++` | `-march=rv32imac -mabi=ilp32` |

```bat
"%TOOLCHAIN%\bin\riscv-none-embed-gcc.exe" -march=rv32imac -mabi=ilp32 ^
  -std=c99 -Os -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror ^
  -Iinclude -c src/nmfs.c
"%TOOLCHAIN%\bin\riscv-none-embed-gcc.exe" -march=rv32imac -mabi=ilp32 ^
  -std=c99 -Os -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror ^
  -Iinclude -c src/nmfs_posix.c
"%TOOLCHAIN%\bin\riscv-none-embed-g++.exe" -march=rv32imac -mabi=ilp32 ^
  -std=c++11 -fno-exceptions -fno-rtti -Os -Wall -Wextra -Werror ^
  -Iinclude -c app.cpp
```

All four toolchains compiled the core, POSIX facade, generated image C
source, and C++11 wrapper cleanly with warnings as errors. Their newlib-based
C libraries provide the POSIX errno constants, so the facade compiled with
the default `NMFS_POSIX_USE_ERRNO=1`. No RISC-V or ARM target was executed.

### GCC (including Linaro and arm-none-eabi-gcc)

Linaro GCC 4.9-2016.02 (`arm-linux-gnueabi-gcc/g++` 4.9.4, glibc target)
compiled the core, POSIX facade with default `errno` enabled, generated image
source, and C++11 wrapper with `-std=c99`/`-std=c++11 -fno-exceptions
-fno-rtti`, `-pedantic`, and warnings as errors.

```bash
arm-none-eabi-gcc -std=c99 -Os -mcpu=cortex-m4 -mthumb \
  -Iinclude -c src/nmfs.c
arm-none-eabi-gcc -std=c99 -Os -mcpu=cortex-m4 -mthumb \
  -Iinclude -DNMFS_POSIX_USE_ERRNO=0 -c src/nmfs_posix.c
arm-none-eabi-gcc -std=c99 -Os -mcpu=cortex-m4 -mthumb \
  -Iinclude -c generated/romfs.c
```

Link the resulting objects with the application. For newlib-based projects,
either call `nmfs_*` directly, or implement newlib's syscall stubs (`_open`,
`_read`, `_close`, `_lseek`, `_fstat`, etc.) in application code on top of the
facade. `NMFS_POSIX_USE_ERRNO` can remain enabled with newlib since its
`<errno.h>` provides the required constants.

### Hosted systems

On a desktop/server system that already has a filesystem, use the core (or
C++ wrapper) and do not link the POSIX facade into libc's namespace. The
default `nmfs_` prefix lets both layers coexist in one binary if needed, for
example when the embedded firmware runs as a host test executable.

## 8. Footprint and limits

- Core data structures are fixed-size and caller-allocated (see section 2.1).
- `nmfs_resolve()` uses a local parent stack of
  `sizeof(nmfs_size_t) * NMFS_MAX_PATH_DEPTH` bytes (64 bytes on AVR with
  16-bit sizes, 128 bytes on 32-bit builds at the default depth). No recursion
  or heap is used.
- The POSIX facade adds static tables for `NMFS_POSIX_MAX_FDS` files and
  `NMFS_POSIX_MAX_DIRS` directory streams, regardless of whether they are
  open. Reduce these values for very small MCUs.
- Every file operation validates offsets against the image size, so corrupt
  images fail with an error status instead of reading out of bounds.
- Runtime file lengths and image size are limited to `NMFS_SIZE_MAX`:
  4 GiB - 1 with the default 32-bit runtime type, or 65535 bytes with
  `NMFS_SIZE_BITS=16`. The core seek API rejects targets outside
  `0..NMFS_SIZE_MAX`. The on-image format itself always has 32-bit fields.
- Reference footprint (32-bit runtime type): `arm-none-eabi-gcc` 13.2 with
  `-Os -mcpu=cortex-m0plus -mthumb -ffreestanding` produced 2246 bytes
  (about 2.2 KiB) of code and no static RAM for `src/nmfs.c`, and 925 bytes of
  code, no `.data`, and 1276 bytes of `.bss` for `src/nmfs_posix.c` with
  `NMFS_POSIX_USE_ERRNO=0` and default pools. On AVR `-Os -mmcu=atmega328p`
  with automatic 16-bit sizes, `src/nmfs.c` is 4242 bytes (about 4.1 KiB) of
  code and no static RAM. These figures include all entry points
  (`nmfs_fs_mount_blob()`, zero-copy access, etc.); builds that do not use
  some of them can drop unused functions with `-ffunction-sections` at
  compile time and `--gc-sections` at link time (or link-time optimization).

## 9. Versioning and releases

The project follows Semantic Versioning 2.0.0 and keeps a human-readable
[CHANGELOG](../CHANGELOG.md). Git tags mark releases as `vMAJOR.MINOR.PATCH`.
The on-image format version is tracked separately from the library version:
a library release may add APIs without changing the format, and a format
change requires a format version bump and corresponding generator/core
updates. See [versioning.md](versioning.md) for the full policy.
