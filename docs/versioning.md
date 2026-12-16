# Versioning policy

NyaMcuFs uses [Semantic Versioning 2.0.0](https://semver.org/) for the
library, its headers, and the CMake package. The on-image format has its own
version number.

## Library version

The version is present in three places and must be kept in sync:

- `project(NyaMcuFs VERSION ...)` in `CMakeLists.txt`;
- `NMFS_VERSION_MAJOR`, `NMFS_VERSION_MINOR`, `NMFS_VERSION_PATCH`,
  `NMFS_VERSION_STRING` in `include/nyamcufs/nmfs.h`;
- `GENERATOR_VERSION` in `tools/nmfs_gen.py`.

Git release tags are named `vMAJOR.MINOR.PATCH` (for example `v0.1.0`).
`CHANGELOG.md` follows the Keep a Changelog structure.

### What counts as the public API

- The installed headers `nyamcufs/nmfs.h`, `nyamcufs/nmfs.hpp`, and
  `nyamcufs/nmfs_posix.h`: documented types, constants, macros, and
  functions.
- Documented semantics: status codes, path rules, handle ownership, and
  error behavior described in `docs/format.md` and `docs/usage.md`.
- CMake targets `NyaMcuFs::nyamcufs`, `NyaMcuFs::nyamcufs_cpp`, and
  `NyaMcuFs::nyamcufs_posix`, the package name `NyaMcuFs`, and documented
  CMake options and cache variables.
- Function symbol names and macro names. The default POSIX prefix `nmfs_` is
  part of the API; changing the prefix is an explicit build-time choice.

The fields of `nmfs_fs_t`, `nmfs_file_t`, and `nmfs_dir_t` are visible so
callers can allocate them without a heap, but they are **not** public API:
applications must treat them as opaque and must not depend on their size or
layout beyond allocating the object. Implementation files under `src/`
(including `src/nmfs_format.h`) are private.

### Pre-1.0 releases (0.y.z)

The library is currently in the `0.y.z` phase:

- A **minor** bump (`0.1.x` to `0.2.0`) may contain breaking API changes.
  The changelog calls them out explicitly.
- A **patch** bump (`0.1.0` to `0.1.1`) contains only backwards-compatible
  bug fixes, documentation fixes, and internal changes; additive API changes
  may also appear in a patch while pre-1.0, but they are listed in the
  changelog.
- CMake's version file uses the `SameMinorVersion` compatibility mode while
  the major version is `0`, so a consumer requesting `0.1` accepts `0.1.x`
  but not `0.2.0`. This matches the pre-1.0 rule above.

### From 1.0.0 onward

Standard SemVer applies: incompatible API changes bump the major version,
backwards-compatible functionality bumps the minor version, and
backwards-compatible fixes bump the patch version. Deprecations are announced
in the changelog and kept for at least one minor release before removal.

## Image format version

The on-image format version is stored in the image header and in
`src/nmfs_format.h` (`NMFS_FORMAT_VERSION`). It is independent of the library
version:

- Adding a core C API function, a C++ wrapper method, a new CMake option, or
  a POSIX facade feature does not change the format version.
- Changing the meaning or binary layout of existing fields requires a format
  version bump. Readers must reject unknown versions with
  `NMFS_ERR_UNSUPPORTED_VERSION`.
- The generator writes the format version it implements. A library release
  notes supported format versions in `CHANGELOG.md` and `docs/format.md`.
- Images generated for format version 1 remain readable by any library that
  supports format version 1, regardless of the library's own version.

## Release checklist

1. Update the version in `CMakeLists.txt`, `include/nyamcufs/nmfs.h`, and
   `tools/nmfs_gen.py`.
2. Move the changelog entries from `Unreleased` to the new version with the
   release date.
3. Regenerate and commit the example image if the generator or assets
   changed.
4. Build and run the tests, and cross-compile the C core for an embedded
   target when the change affects portability.
5. Tag the release commit with an annotated tag: `git tag -a vX.Y.Z -m "vX.Y.Z"`.
