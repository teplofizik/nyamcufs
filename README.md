# NyaMcuFs

A small, portable, **read-only filesystem that lives in your application as
`const` data**. It is intended for firmware resources, configuration blobs,
web assets, fonts, lookup tables, and other files that are known at build
time and should be served from flash/ROM without a writable filesystem.

- **C core** (ISO C99): mount (including header-driven `mount_blob`), path
  lookup, open/close, read, seek/tell, file size, path stat, directory
  iteration, and zero-copy access to file bytes (`nmfs_path_data`,
  `nmfs_file_data`).
- **Configurable runtime size type**: `nmfs_size_t` is 32-bit by default and
  automatically 16-bit on AVR/16-bit-pointer targets (`NMFS_SIZE_BITS`);
  the on-image format stays 32-bit and portable.
- **C++ wrapper** (header-only C++11): RAII handles, scoped enums, no
  exceptions/RTTI, no heap, and no C++ standard library headers (works with
  freestanding C++ such as AVR-GCC).
- **Optional POSIX-style facade** (ISO C99): `nmfs_open`, `nmfs_close`,
  `nmfs_read`, `nmfs_lseek`, `nmfs_fstat`, `nmfs_stat`, `nmfs_opendir`,
  `nmfs_readdir`, `nmfs_closedir`, `nmfs_rewinddir`, with an optional empty
  prefix for bare-metal retargeting.
- **Image generator** (`tools/nmfs_gen.py`, Python 3 standard library only):
  packs a directory tree into a deterministic byte image and emits
  compilable C/C++ source; `--data-align N` pads file data offsets to
  2/4/8/... byte alignment for zero-copy casts and DMA.
- **No permissions, users, timestamps, symlinks, or writes.** Directories and
  regular files only.
- **No heap, no global mutable state in the core, no direct libc calls, no
  pointer relocation in the image.** The image is byte-exact, little-endian,
  unaligned-access-safe, and usable at any address.

The project builds with CMake 3.16+ and works as a subdirectory, a git
submodule, a FetchContent dependency, or an installed `find_package(NyaMcuFs)`
package.

## Project layout

```
include/nyamcufs/
  nmfs.h              C core public API
  nmfs.hpp            header-only C++11 wrapper
  nmfs_posix.h        optional POSIX-style facade
src/
  nmfs.c              C core implementation
  nmfs_format.h       private on-image format constants
  nmfs_posix.c        optional POSIX-style facade implementation
tools/
  nmfs_gen.py         directory tree -> C/C++ image generator
examples/short_files/
  assets/             hello.txt, empty.txt, docs/readme.txt, docs/notes/note.txt
  romfs.c, romfs.h    generated image (227 bytes)
  main.c, main.cpp    C and C++ examples
tests/
  test_core.c, test_posix.c, test_cpp.cpp, test_generator.py
docs/
  format.md           on-image data format and worked hex-dump example
  usage.md            API, generator, CMake, and embedded integration guide
  versioning.md       SemVer and format-version policy
CMakeLists.txt
CHANGELOG.md
LICENSE
```

## Quick start (C)

Generate an image from a directory:

```bash
python tools/nmfs_gen.py assets -o generated/romfs.c --symbol my_romfs
```

Use it:

```c
#include "nyamcufs/nmfs.h"
#include "my_romfs.h"   /* my_romfs_data[N], my_romfs_size */

nmfs_fs_t fs;
nmfs_file_t file;
char buffer[32];
size_t got = 0;
nmfs_size_t position = 0;

if (nmfs_fs_mount(&fs, my_romfs_data, my_romfs_size) != NMFS_OK) {
    /* report nmfs_status_string(status) */
}

if (nmfs_file_open(&fs, &file, "/docs/readme.txt", NMFS_O_RDONLY) == NMFS_OK) {
    (void)nmfs_file_size(&file, &position);
    (void)nmfs_file_read(&file, buffer, sizeof(buffer), &got);
    (void)nmfs_file_seek(&file, 0, NMFS_SEEK_SET, &position);
    (void)nmfs_file_close(&file);
}
(void)nmfs_fs_unmount(&fs);
```

If the image is produced by another tool and placed at a fixed flash address
or linker section, no compile-time length is needed:
`nmfs_fs_mount_blob(&fs, image)` takes the length from the image header
(C++: `fs.mount_blob(image)`). The caller guarantees the complete blob is
mapped; offsets and lengths inside it are still validated. See
[fixed-address blobs](docs/usage.md#fixed-address-and-externally-generated-blobs).

## Quick start (C++)

```cpp
#include "nyamcufs/nmfs.hpp"
#include "my_romfs.h"

nmfs::FileSystem fs;
fs.mount(my_romfs_data);            /* array-size overload */

nmfs::File file;
fs.open("/hello.txt", file);

char buffer[64];
size_t bytes = 0;
file.read(buffer, sizeof(buffer), bytes);
```

`nmfs::FileSystem`, `nmfs::File`, and `nmfs::Directory` close their handles
automatically; all errors are returned as `nmfs::Status`.

## Optional POSIX-style facade

Link `NyaMcuFs::nyamcufs_posix` only when you want POSIX-like calls to the ROM
filesystem. Names are prefixed by default, so the facade never replaces libc
unless you explicitly ask for it:

```c
#include "nyamcufs/nmfs_posix.h"
#include "my_romfs.h"

nmfs_posix_mount(my_romfs_data, my_romfs_size);

int fd = nmfs_open("/hello.txt", NMFS_O_RDONLY);
char buffer[32];
nmfs_ssize_t n = nmfs_read(fd, buffer, sizeof(buffer));
nmfs_off_t length = nmfs_lseek(fd, 0, NMFS_SEEK_END);
nmfs_close(fd);
```

The facade uses a fixed static pool of descriptors and directory streams
(`NMFS_POSIX_MAX_FDS=8`, `NMFS_POSIX_MAX_DIRS=4` by default), supports
optional `errno` reporting, and can be built with an empty symbol prefix for
bare-metal retargeting. CMake probes `<errno.h>` and automatically disables
`errno` reporting on toolchains that only provide C-standard error values
(for example IAR DLIB and the ARM Compiler 5/6 C libraries). See
[docs/usage.md](docs/usage.md#4-optional-posix-style-facade) for details and
caveats.

## Short-files example

`examples/short_files` packs four very short files in two nested directories:

```
assets/
  empty.txt          0 bytes
  hello.txt          17 bytes
  docs/
    readme.txt       11 bytes
    notes/
      note.txt       4 bytes
```

The generated image is 227 bytes. `examples/short_files/main.c` and
`main.cpp` mount it, list the directories, stat and read `hello.txt`, seek to
offset 7, and print the result. Build with examples enabled and run:

```bash
cmake -S . -B build -G Ninja -DNYAMCUFS_BUILD_EXAMPLES=ON
cmake --build build
./build/examples/nyamcufs_example_short_files
```

Expected output includes:

```
/docs:
  notes/
  readme.txt (11 bytes)

/hello.txt is 17 bytes
contents: Hello, NyaMcuFs!
bytes at offset 7: Nya
```

The data layout and a complete annotated hex dump of this 227-byte image are
in [docs/format.md](docs/format.md#9-worked-example-short-files).

The same bytes are committed as the raw blob `examples/short_files/romfs.bin`
for fixed-address / externally generated image workflows.
[`CONTENTS.md`](examples/short_files/CONTENTS.md) describes every directory and
file in the blob with size and SHA-256 hash (including the hash of the blob
itself), and
[`SHA256SUMS`](examples/short_files/SHA256SUMS) lists the SHA-256 hashes of
the blob and every source asset in `sha256sum -c` format. The generator tests
rebuild the blob, verify all hashes, and check the description against the
blob contents.

## CMake integration

### add_subdirectory / git submodule

```cmake
add_subdirectory(third_party/NyaMcuFs)
target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs)
```

### FetchContent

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

### Installed package

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /path/to/prefix
```

```cmake
find_package(NyaMcuFs 0.1 CONFIG REQUIRED)
target_link_libraries(app PRIVATE NyaMcuFs::nyamcufs_cpp) # or NyaMcuFs::nyamcufs
```

Targets:

| Target | Description |
| --- | --- |
| `NyaMcuFs::nyamcufs` | Core C library. |
| `NyaMcuFs::nyamcufs_cpp` | Header-only C++11 wrapper; links the core. |
| `NyaMcuFs::nyamcufs_posix` | Optional POSIX-style facade; links the core. |

Key options (all off by default unless noted): `NYAMCUFS_SIZE_BITS=AUTO`
(16 on AVR, 32 elsewhere; may be set to `16` or `32`), `NYAMCUFS_BUILD_POSIX=ON`,
`NYAMCUFS_POSIX_USE_ERRNO=ON`, `NYAMCUFS_BUILD_TESTS=OFF`,
`NYAMCUFS_BUILD_EXAMPLES=OFF`, `NYAMCUFS_INSTALL` (`ON` at top level, `OFF`
as a subproject). Full tables and embedded toolchain notes (IAR, MDK-ARM,
GCC/arm-none-eabi-gcc, hosted systems) are in
[docs/usage.md](docs/usage.md#6-cmake-integration).

## Tests

Tests are optional:

```bash
cmake -S . -B build -G Ninja -DNYAMCUFS_BUILD_TESTS=ON -DNYAMCUFS_BUILD_EXAMPLES=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

CTest targets:

- `nyamcufs.core` — core C API, path rules, malformed images, seek/read edge
  cases, and the path-depth limit.
- `nyamcufs.posix` — POSIX facade, descriptor/stream pools, `errno`
  mapping, dot entries, remount invalidation.
- `nyamcufs.cpp` — C++ wrapper, move semantics, RAII cleanup, directory
  iteration.
- `nyamcufs.generator` — deterministic image generation, sorting, Unicode and
  binary data, error handling, CLI, and a byte-for-byte check of the
  committed example image. Requires Python 3 (skipped automatically if not
  found).

## Portability and verification

- Core and POSIX facade: ISO C99, no compiler extensions. The C++ wrapper:
  ISO C++11, no RTTI/exceptions/heap.
- The complete CMake/CTest build was verified with GCC 16.2 (MinGW-w64) and
  MSVC 19.44; Clang 18.1 compiled the C core, POSIX facade, and C++ wrapper
  (C++ test run with a MinGW GNU target).
- Embedded toolchains verified for static-library CMake builds and direct
  compilation: **IAR ARM 8.40.2.214**, **ARM Compiler 5.06 update 7
  (ARMCC)**, and **ARM Compiler 6.18 (ARMCLANG)**. For all three, the C core,
  POSIX facade, generated image C source, and the C++11 wrapper compile
  cleanly with warnings enabled. These toolchains' C libraries define only
  C-standard `errno` values, so CMake automatically builds the POSIX facade
  with `NMFS_POSIX_USE_ERRNO=0`; manual builds pass that define explicitly.
- Additional cross/embedded toolchains verified by direct compilation of the
  core, POSIX facade, generated image source, and C++11 wrapper with warnings
  enabled:
  - **Linaro GCC 4.9-2016.02 (4.9.4)** `arm-linux-gnueabi`, with POSIX `errno`
    enabled;
  - **Atmel Studio 7 AVR-GCC 5.4.0** (`avr-gcc`/`avr-g++`, ATmega328P,
    16-bit `size_t`, automatic 16-bit `nmfs_size_t`, freestanding C++ without
    libstdc++ headers; the core is ~4.1 KiB (4242 bytes) at `-Os`);
  - **MounRiver Studio II**: WCH GNU Arm Embedded 9.3.1, xPack RISC-V GCC
    8.2.0, RISC-V GCC 12.2.0, and RISC-V GCC 15.2.0 (`rv32imac`/`ilp32`,
    newlib POSIX `errno` enabled).
- `arm-none-eabi-gcc`/`g++` 13.2 (`-mcpu=cortex-m0plus -mthumb
  -ffreestanding`) also compiles the core, POSIX facade, and C++ wrapper.
  No target binaries were executed; the host CTest suite covers runtime
  behavior, including a full run with `-DNYAMCUFS_SIZE_BITS=16` on the
  64-bit host to exercise the 16-bit runtime type and limit checks. Detailed
  commands are in
  [docs/usage.md](docs/usage.md#7-manual-integration-and-embedded-toolchains).
- The image format is little-endian on every target and does not depend on
  host endianness, struct padding, or alignment.

## Versioning

- Library and CMake package: Semantic Versioning 2.0.0; current version
  `0.4.0`.
- On-image format: format version `1`, versioned separately.
- Pre-1.0, minor releases may contain breaking API changes; patches remain
  compatible. The CMake package version file uses `SameMinorVersion` for this
  reason.
- See [CHANGELOG.md](CHANGELOG.md) and
  [docs/versioning.md](docs/versioning.md).

## Documentation

- [docs/format.md](docs/format.md) — on-image format, structures, validation
  rules, generator layout, and worked example.
- [docs/usage.md](docs/usage.md) — C/C++/POSIX API, generator CLI, CMake
  integration, embedded porting notes, footprint and limits.
- [docs/versioning.md](docs/versioning.md) — SemVer, format versioning, and
  release checklist.
- [CHANGELOG.md](CHANGELOG.md) — release history.

## License

MIT License. See [LICENSE](LICENSE).
