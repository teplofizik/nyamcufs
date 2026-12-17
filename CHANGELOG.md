# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
The on-image format has a separate version documented in
[docs/format.md](docs/format.md).

## 0.2.0 - 2026-12-17

### Added

- Configurable runtime size/offset width via `NMFS_SIZE_BITS`:
  - `nmfs_size_t` is `uint16_t` with `NMFS_SIZE_BITS=16` and `uint32_t`
    with `NMFS_SIZE_BITS=32`; `nmfs_off_t` is `int32_t` or `int64_t`
    respectively; `NMFS_SIZE_MAX` is provided.
  - Auto-selection in `nmfs.h`: `16` on targets with 16-bit pointers (AVR,
    `UINTPTR_MAX <= 0xFFFF`) and `32` elsewhere. `NMFS_SIZE_BITS=32` on a
    16-bit-`size_t` target is rejected with a compile-time error.
  - CMake option `NYAMCUFS_SIZE_BITS` (`AUTO` default, or `16`/`32`); an
    explicit value is exported publicly as `NMFS_SIZE_BITS=...` so the
    library and consumers agree. `-DNYAMCUFS_SIZE_BITS=16` on a host runs the
    complete CTest suite in 16-bit runtime mode.
  - C++ wrapper exposes `nmfs::Size` and `nmfs::Offset` aliases and uses them
    for `Stat`, `DirectoryEntry`, `seek`, `tell`, and `size`.
  - POSIX facade `nmfs_off_t`/`nmfs_ssize_t` follow the runtime width
    (`int32_t` on 16-bit builds, `int64_t` on 32-bit builds);
    `nmfs_posix_dirent_t::d_size` is `nmfs_size_t`.
- 16-bit runtime builds accept images and files up to `NMFS_SIZE_MAX`
  (65535 bytes); larger on-image fields are rejected with
  `NMFS_ERR_BAD_IMAGE`. The on-image format is unchanged (format version 1,
  32-bit fields everywhere).

### Changed

- Public size/position fields and arguments in the C API now use
  `nmfs_size_t`/`nmfs_off_t` instead of fixed `uint32_t`/`int64_t`. On the
  default 32-bit build these are the same underlying types as before, so the
  32-bit API/ABI is unchanged. On AVR the AVR API now uses 16-bit sizes and
  16-bit offsets by default; this is why the release is a minor bump while
  pre-1.0.
- The resolver parent stack is `sizeof(nmfs_size_t) * NMFS_MAX_PATH_DEPTH`
  bytes (64 bytes on AVR, 128 bytes on 32-bit builds at default depth).
- `nmfs_file_read()` relies on the compile-time guarantee
  `sizeof(nmfs_size_t) <= sizeof(size_t)` and compares `capacity` in
  `size_t`; the temporary `uintmax_t` comparison from 0.1.2 is no longer
  needed.
- IAR, ARM Compiler 5/6, Linaro GCC 4.9, WCH ARM/RISC-V, and AVR-GCC builds
  were rechecked with the new types. On ATmega328P `-Os`, `src/nmfs.c`
  dropped from ~4.9 KiB to ~3.76 KiB of code with 16-bit runtime sizes.

## 0.1.2 - 2026-12-17

### Fixed

- `nmfs_file_read()` now compares `capacity` and the remaining file length in
  `uintmax_t` instead of casting the 32-bit remaining length to `size_t`.
  This makes reads safe on targets with 16-bit `size_t` such as 8-bit AVR,
  where a remaining length above 65,535 could otherwise bypass the buffer
  limit.
- Initialized the lookup result in `nmfs_resolve()` to avoid a false
  `-Wmaybe-uninitialized` diagnostic from AVR-GCC 5.4 at `-Os`.
- The C++ wrapper no longer includes `<cstddef>`/`<cstdint>` or uses
  `std::size_t`/`std::uint*`/`std::int64_t`; it relies only on
  `<stddef.h>`/`<stdint.h>` from `nmfs.h` and the global `size_t`, `uint32_t`,
  and `int64_t` types. This allows `nmfs.hpp` to compile with freestanding
  C++ toolchains that ship no libstdc++ headers (verified with AVR-G++ 5.4).
  The underlying parameter types are unchanged.

### Added

- Verified compilation with additional compilers:
  - Linaro GCC 4.9-2016.02 (4.9.4) `arm-linux-gnueabi`, including POSIX
    facade with `errno` enabled and the C++11 wrapper;
  - Atmel Studio 7 AVR-GCC/AVR-G++ 5.4.0 (`atmega328p`, 16-bit `size_t`,
    no libstdc++ headers);
  - MounRiver Studio II toolchains: WCH GNU Arm Embedded 9.3.1, xPack
    RISC-V GCC 8.2.0, WCH RISC-V GCC 12.2.0, and WCH RISC-V GCC 15.2.0
    (`rv32imac`/`ilp32`).
- Documented commands and notes for AVR-GCC, Linaro GCC, and MounRiver
  Studio II in `docs/usage.md`; updated the README verification matrix and
  C++ wrapper examples (global `size_t`).

## 0.1.1 - 2026-12-17

### Added

- CMake probe for the POSIX `errno` constants required by the optional
  POSIX facade: when the toolchain's `<errno.h>` lacks them, configuration
  reports it and the facade is built with `NMFS_POSIX_USE_ERRNO=0`.
- Verified compilation with IAR ARM 8.40.2, ARM Compiler 5.06 update 7, and
  ARM Compiler 6.18 (C core, POSIX facade, generated image source, and C++11
  wrapper), plus static-library CMake builds for all three.

### Changed

- `src/nmfs_posix.c` now stops with a clear `#error` explaining
  `NMFS_POSIX_USE_ERRNO=0` when errno mode is requested on a toolchain whose
  `<errno.h>` only defines C-standard values (as IAR DLIB and the ARM C
  libraries do).
- CMake C library targets no longer use `target_compile_features()` or
  `C_STANDARD` properties, because CMake's feature tables do not support
  ARMCC 5 or IAR there. Dialect and warning flags are selected per compiler;
  the tests use the effective errno setting.
- The C++ wrapper interface adds `--cpp11` for ARMCC consumers instead of
  requiring `cxx_std_11` through CMake compile features.

### Documentation

- Added IAR, ARMCC, and ARMCLANG commands, CMake toolchain notes, and the
  errno-support behavior to `docs/usage.md`; updated the README verification
  matrix.

## 0.1.0 - 2026-12-16

First public release. On-image format version: **1**.

### Added

- Portable ISO C99 core in `src/nmfs.c` / `include/nyamcufs/nmfs.h` for a
  read-only filesystem stored as immutable bytes:
  - mount/unmount, path resolution with `.`/`..`, path stat;
  - read-only file open/close/read/seek/tell/size;
  - directory open/read/rewind/close;
  - fixed-size caller-allocated handles, no heap, no global state, no direct
    libc calls;
  - structural validation that reports `NMFS_ERR_BAD_IMAGE` for corrupt
    images instead of reading out of bounds.
- Optional POSIX-style facade (`nmfs_posix.h` / `nmfs_posix.c`):
  - prefixed symbols by default (`nmfs_open`, `nmfs_read`, `nmfs_lseek`,
    `nmfs_stat`, `nmfs_fstat`, `nmfs_opendir`, `nmfs_readdir`,
    `nmfs_closedir`, `nmfs_rewinddir`);
  - configurable prefix, descriptor base, and static descriptor/directory
    pools;
  - optional `errno` reporting (can be disabled for freestanding builds).
- Header-only C++11 wrapper (`nmfs.hpp`) over the C core with scoped enums,
  move-only RAII handles, array-size `mount()` overload, and no exceptions,
  RTTI, or dynamic allocation.
- Python 3 image generator `tools/nmfs_gen.py` that packs a directory tree
  into deterministic format-version-1 C/C++ source, with optional raw binary
  output.
- Format version 1 documentation in `docs/format.md`, including the full
  data layout and an annotated hex dump of the short-files example.
- Short-files example in `examples/short_files` with committed C/C++ image,
  C example, and C++ example.
- CMake 3.16+ build with `add_subdirectory`/FetchContent support, install and
  `find_package(NyaMcuFs CONFIG)` package export, optional POSIX target,
  C++ interface target, optional tests, and optional examples.
- Unit tests for the C core, POSIX facade, C++ wrapper, and generator; tests
  are enabled with `NYAMCUFS_BUILD_TESTS=ON`.
- Documentation for usage, integration, and versioning in `docs/`.
