# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
The on-image format has a separate version documented in
[docs/format.md](docs/format.md).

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
