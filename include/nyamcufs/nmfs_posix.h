/*
 * NyaMcuFs - optional POSIX-style facade.
 *
 * This layer is separate from the core, keeps a small fixed descriptor table
 * in static memory, and never calls malloc(). By default all POSIX function
 * names are prefixed with nmfs_ (for example nmfs_open, nmfs_read) so the
 * layer can be linked into a hosted application without replacing libc.
 *
 * For bare-metal retargeting, set NMFS_POSIX_PREFIX to an empty token at
 * compile time (both for the library and for code including this header) to
 * export open(), close(), read(), lseek(), stat(), fstat(), opendir(),
 * readdir(), closedir() and rewinddir(). In that mode do not include the
 * host's POSIX headers in the same translation unit: this header defines its
 * own nmfs_* types instead of relying on struct stat, DIR, ssize_t or off_t
 * from a C library.
 */
#ifndef NYAMCUFS_NMFS_POSIX_H
#define NYAMCUFS_NMFS_POSIX_H

#include "nmfs.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compile-time table sizes of the optional POSIX facade. */
#ifndef NMFS_POSIX_MAX_FDS
#define NMFS_POSIX_MAX_FDS 8
#endif
#ifndef NMFS_POSIX_MAX_DIRS
#define NMFS_POSIX_MAX_DIRS 4
#endif
#ifndef NMFS_POSIX_FD_BASE
#define NMFS_POSIX_FD_BASE 3
#endif

/*
 * Symbol prefix for POSIX names. Defaults to "nmfs_", which gives nmfs_open,
 * nmfs_read, and so on. Define NMFS_POSIX_PREFIX= (empty) before including
 * this header to get the unprefixed names instead.
 */
#ifndef NMFS_POSIX_PREFIX
#define NMFS_POSIX_PREFIX nmfs_
#endif

#define NMFS_POSIX_JOIN_INNER(a, b) a##b
#define NMFS_POSIX_JOIN(a, b) NMFS_POSIX_JOIN_INNER(a, b)
#define NMFS_POSIX_NAME(name) NMFS_POSIX_JOIN(NMFS_POSIX_PREFIX, name)

/*
 * POSIX-like signed size and offset types. They follow nmfs_off_t from
 * nmfs.h: int32_t on 16-bit nmfs_size_t builds (AVR), int64_t on 32-bit.
 */
typedef nmfs_off_t nmfs_ssize_t;

/* Opaque directory stream backed by a static slot (no allocation). */
typedef struct nmfs_posix_dir nmfs_posix_dir_t;

/* Entry returned by readdir(). d_name is NUL-terminated and valid until the next call. */
typedef struct nmfs_posix_dirent {
    char d_name[NMFS_NAME_MAX + 1u];
    nmfs_size_t d_size; /* File length in bytes; zero for directories and dot entries. */
    nmfs_type_t d_type;
} nmfs_posix_dirent_t;

/*
 * Mount an image for the POSIX facade. Calling mount again remounts and
 * invalidates all descriptors and directory streams. Returns 0 on success,
 * -1 on failure (errno is set when NMFS_POSIX_USE_ERRNO is enabled).
 */
int nmfs_posix_mount(const void *image, size_t image_size);

/* Unmount and close all descriptors and directory streams. */
void nmfs_posix_unmount(void);

/*
 * Open a file read-only. The variadic argument is accepted for POSIX call
 * compatibility and ignored. Only flags == NMFS_O_RDONLY is supported;
 * other flags fail with EROFS. Returns a descriptor (starting at
 * NMFS_POSIX_FD_BASE) or -1.
 */
int NMFS_POSIX_NAME(open)(const char *path, int flags, ...);

/* Close a descriptor. Returns 0 or -1 (EBADF for an invalid descriptor). */
int NMFS_POSIX_NAME(close)(int fd);

/*
 * Read up to count bytes. Returns the number of bytes read (0 at end of
 * file), or -1 with errno set. Reading past end of file returns 0.
 */
nmfs_ssize_t NMFS_POSIX_NAME(read)(int fd, void *buffer, size_t count);

/*
 * Reposition a descriptor using NMFS_SEEK_SET, NMFS_SEEK_CUR or
 * NMFS_SEEK_END. Returns the new offset or -1 (errno set to EINVAL for a
 * negative/out-of-range result or bad whence; EBADF for a bad fd).
 */
nmfs_off_t NMFS_POSIX_NAME(lseek)(int fd, nmfs_off_t offset, int whence);

/* Store metadata for an open descriptor. Returns 0 or -1. */
int NMFS_POSIX_NAME(fstat)(int fd, nmfs_stat_t *stat);

/* Store metadata for a path. Returns 0 or -1. */
int NMFS_POSIX_NAME(stat)(const char *path, nmfs_stat_t *stat);

/*
 * Open a directory stream. Returns a pointer to a static slot or NULL.
 * readdir() yields ".", "..", then the real entries in image order.
 */
nmfs_posix_dir_t *NMFS_POSIX_NAME(opendir)(const char *path);

/*
 * Return the next directory entry, or NULL at end of directory/on error.
 * End of directory is not an error and does not change errno.
 */
nmfs_posix_dirent_t *NMFS_POSIX_NAME(readdir)(nmfs_posix_dir_t *dir);

/* Close a directory stream. Returns 0 or -1 (EBADF for an invalid stream). */
int NMFS_POSIX_NAME(closedir)(nmfs_posix_dir_t *dir);

/* Reset a directory stream to "."; errors are reported through errno. */
void NMFS_POSIX_NAME(rewinddir)(nmfs_posix_dir_t *dir);

#ifdef __cplusplus
}
#endif

#endif /* NYAMCUFS_NMFS_POSIX_H */
