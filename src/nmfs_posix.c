/*
 * NyaMcuFs - optional POSIX-style facade.
 *
 * The facade keeps one mounted filesystem and fixed-size pools of file and
 * directory handles in static storage. It is not thread-safe; protect calls
 * with a lock or give each thread its own core handles if needed.
 */
#include "nyamcufs/nmfs_posix.h"

#ifndef NMFS_POSIX_USE_ERRNO
#define NMFS_POSIX_USE_ERRNO 1
#endif

#if NMFS_POSIX_USE_ERRNO
#include <errno.h>
#if !defined(EBADF) || !defined(EINVAL) || !defined(EMFILE) || !defined(EIO) || \
    !defined(ENOENT) || !defined(ENODEV) || !defined(ENOTDIR) || !defined(EISDIR) || \
    !defined(ENAMETOOLONG) || !defined(EROFS)
#error "NMFS_POSIX_USE_ERRNO=1 requires POSIX errno constants (EBADF, EINVAL, EMFILE, EIO, ENOENT, ENODEV, ENOTDIR, EISDIR, ENAMETOOLONG, EROFS); compile with NMFS_POSIX_USE_ERRNO=0 for toolchains that only provide C-standard errno"
#endif
#endif

/* Compile-time configuration checks. */
typedef char nmfs_posix_max_fds_must_be_positive[(NMFS_POSIX_MAX_FDS > 0) ? 1 : -1];
typedef char nmfs_posix_max_dirs_must_be_positive[(NMFS_POSIX_MAX_DIRS > 0) ? 1 : -1];
typedef char nmfs_posix_fd_base_must_be_non_negative[(NMFS_POSIX_FD_BASE >= 0) ? 1 : -1];

struct nmfs_posix_dir {
    nmfs_dir_t dir;
    nmfs_posix_dirent_t current;
    uint32_t phase; /* 0 = ".", 1 = "..", 2 = real entries from the image. */
};

static nmfs_fs_t g_fs;
static nmfs_file_t g_files[NMFS_POSIX_MAX_FDS];
static unsigned char g_file_used[NMFS_POSIX_MAX_FDS];
static struct nmfs_posix_dir g_dirs[NMFS_POSIX_MAX_DIRS];
static unsigned char g_dir_used[NMFS_POSIX_MAX_DIRS];

/* ------------------------------------------------------------------------- */
/* Error handling                                                            */
/* ------------------------------------------------------------------------- */

#if NMFS_POSIX_USE_ERRNO
#define NMFS_POSIX_SET_ERRNO(error_code) (errno = (error_code))
#else
#define NMFS_POSIX_SET_ERRNO(error_code) ((void)0)
#endif

/*
 * Internal errno tokens keep the no-errno build free of POSIX errno names,
 * which are not available on some freestanding toolchains.
 */
#if NMFS_POSIX_USE_ERRNO
#define NMFS_POSIX_E_BADF EBADF
#define NMFS_POSIX_E_INVAL EINVAL
#define NMFS_POSIX_E_MFILE EMFILE
#define NMFS_POSIX_E_IO EIO
#define NMFS_POSIX_E_NOENT ENOENT
#define NMFS_POSIX_E_NODEV ENODEV
#define NMFS_POSIX_E_NOTDIR ENOTDIR
#define NMFS_POSIX_E_ISDIR EISDIR
#define NMFS_POSIX_E_NAMETOOLONG ENAMETOOLONG
#define NMFS_POSIX_E_ROFS EROFS
#else
#define NMFS_POSIX_E_BADF 0
#define NMFS_POSIX_E_INVAL 0
#define NMFS_POSIX_E_MFILE 0
#define NMFS_POSIX_E_IO 0
#define NMFS_POSIX_E_NOENT 0
#define NMFS_POSIX_E_NODEV 0
#define NMFS_POSIX_E_NOTDIR 0
#define NMFS_POSIX_E_ISDIR 0
#define NMFS_POSIX_E_NAMETOOLONG 0
#define NMFS_POSIX_E_ROFS 0
#endif

static void nmfs_posix_errno_from_status(nmfs_status_t status)
{
#if NMFS_POSIX_USE_ERRNO
    switch (status) {
    case NMFS_ERR_INVALID_ARGUMENT:
        errno = EINVAL;
        break;
    case NMFS_ERR_NOT_MOUNTED:
        errno = ENODEV;
        break;
    case NMFS_ERR_BAD_IMAGE:
    case NMFS_ERR_UNSUPPORTED_VERSION:
        errno = EIO;
        break;
    case NMFS_ERR_NOT_FOUND:
        errno = ENOENT;
        break;
    case NMFS_ERR_NOT_DIRECTORY:
        errno = ENOTDIR;
        break;
    case NMFS_ERR_IS_DIRECTORY:
        errno = EISDIR;
        break;
    case NMFS_ERR_NAME_TOO_LONG:
    case NMFS_ERR_PATH_TOO_DEEP:
        errno = ENAMETOOLONG;
        break;
    case NMFS_ERR_READ_ONLY:
        errno = EROFS;
        break;
    default:
        errno = EIO;
        break;
    }
#else
    (void)status;
#endif
}

static int nmfs_posix_fail(nmfs_status_t status)
{
    nmfs_posix_errno_from_status(status);
    return -1;
}

/* ------------------------------------------------------------------------- */
/* Descriptor and directory stream lookup                                    */
/* ------------------------------------------------------------------------- */

static int nmfs_posix_file_index(int fd)
{
    int index = fd - NMFS_POSIX_FD_BASE;
    if (index < 0 || index >= NMFS_POSIX_MAX_FDS || !g_file_used[index]) {
        return -1;
    }
    return index;
}

static int nmfs_posix_dir_index(const nmfs_posix_dir_t *dir)
{
    int index;
    if (dir == NULL) {
        return -1;
    }
    for (index = 0; index < NMFS_POSIX_MAX_DIRS; ++index) {
        if (&g_dirs[index] == dir) {
            return g_dir_used[index] ? index : -1;
        }
    }
    return -1;
}

static void nmfs_posix_clear_state(void)
{
    int index;
    for (index = 0; index < NMFS_POSIX_MAX_FDS; ++index) {
        (void)nmfs_file_close(&g_files[index]);
        g_file_used[index] = 0u;
    }
    for (index = 0; index < NMFS_POSIX_MAX_DIRS; ++index) {
        (void)nmfs_dir_close(&g_dirs[index].dir);
        g_dirs[index].phase = 0u;
        g_dir_used[index] = 0u;
    }
}

static void nmfs_posix_copy_name(char *destination, const char *source)
{
    size_t i = 0u;
    while (i < (size_t)NMFS_NAME_MAX && source[i] != '\0') {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
}

/* ------------------------------------------------------------------------- */
/* Mounting                                                                  */
/* ------------------------------------------------------------------------- */

int nmfs_posix_mount(const void *image, size_t image_size)
{
    nmfs_status_t status;

    nmfs_posix_clear_state();
    status = nmfs_fs_mount(&g_fs, image, image_size);
    if (status != NMFS_OK) {
        return nmfs_posix_fail(status);
    }
    return 0;
}

void nmfs_posix_unmount(void)
{
    nmfs_posix_clear_state();
    (void)nmfs_fs_unmount(&g_fs);
}

/* ------------------------------------------------------------------------- */
/* File operations                                                           */
/* ------------------------------------------------------------------------- */

int NMFS_POSIX_NAME(open)(const char *path, int flags, ...)
{
    int index;
    nmfs_status_t status;

    if (flags != (int)NMFS_O_RDONLY) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_ROFS);
        return -1;
    }

    for (index = 0; index < NMFS_POSIX_MAX_FDS; ++index) {
        if (!g_file_used[index]) {
            break;
        }
    }
    if (index == NMFS_POSIX_MAX_FDS) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_MFILE);
        return -1;
    }

    status = nmfs_file_open(&g_fs, &g_files[index], path, (uint32_t)flags);
    if (status != NMFS_OK) {
        return nmfs_posix_fail(status);
    }
    g_file_used[index] = 1u;
    return NMFS_POSIX_FD_BASE + index;
}

int NMFS_POSIX_NAME(close)(int fd)
{
    int index = nmfs_posix_file_index(fd);
    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return -1;
    }
    (void)nmfs_file_close(&g_files[index]);
    g_file_used[index] = 0u;
    return 0;
}

nmfs_ssize_t NMFS_POSIX_NAME(read)(int fd, void *buffer, size_t count)
{
    int index = nmfs_posix_file_index(fd);
    size_t bytes_read = 0u;
    nmfs_status_t status;

    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return -1;
    }

    status = nmfs_file_read(&g_files[index], buffer, count, &bytes_read);
    if (status != NMFS_OK) {
        return (nmfs_ssize_t)nmfs_posix_fail(status);
    }
    return (nmfs_ssize_t)bytes_read;
}

nmfs_off_t NMFS_POSIX_NAME(lseek)(int fd, nmfs_off_t offset, int whence)
{
    int index = nmfs_posix_file_index(fd);
    nmfs_size_t new_position = 0u;
    nmfs_status_t status;

    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return -1;
    }

    status = nmfs_file_seek(&g_files[index], offset, whence, &new_position);
    if (status != NMFS_OK) {
        return (nmfs_off_t)nmfs_posix_fail(status);
    }
    return (nmfs_off_t)new_position;
}

int NMFS_POSIX_NAME(fstat)(int fd, nmfs_stat_t *stat)
{
    int index = nmfs_posix_file_index(fd);
    nmfs_size_t size = 0u;
    nmfs_status_t status;

    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return -1;
    }
    if (stat == NULL) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_INVAL);
        return -1;
    }

    status = nmfs_file_size(&g_files[index], &size);
    if (status != NMFS_OK) {
        return nmfs_posix_fail(status);
    }
    stat->size = size;
    stat->type = NMFS_TYPE_FILE;
    return 0;
}

int NMFS_POSIX_NAME(stat)(const char *path, nmfs_stat_t *stat)
{
    nmfs_status_t status;

    if (stat == NULL) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_INVAL);
        return -1;
    }
    status = nmfs_path_stat(&g_fs, path, stat);
    if (status != NMFS_OK) {
        return nmfs_posix_fail(status);
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Directory streams                                                         */
/* ------------------------------------------------------------------------- */

nmfs_posix_dir_t *NMFS_POSIX_NAME(opendir)(const char *path)
{
    int index;
    nmfs_status_t status;

    for (index = 0; index < NMFS_POSIX_MAX_DIRS; ++index) {
        if (!g_dir_used[index]) {
            break;
        }
    }
    if (index == NMFS_POSIX_MAX_DIRS) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_MFILE);
        return NULL;
    }

    status = nmfs_dir_open(&g_fs, &g_dirs[index].dir, path);
    if (status != NMFS_OK) {
        nmfs_posix_errno_from_status(status);
        return NULL;
    }
    g_dirs[index].phase = 0u;
    g_dir_used[index] = 1u;
    return &g_dirs[index];
}

nmfs_posix_dirent_t *NMFS_POSIX_NAME(readdir)(nmfs_posix_dir_t *dir)
{
    int index = nmfs_posix_dir_index(dir);
    struct nmfs_posix_dir *slot;
    nmfs_dirent_t entry;
    nmfs_status_t status;

    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return NULL;
    }
    slot = &g_dirs[index];

    if (slot->phase < 2u) {
        nmfs_posix_copy_name(slot->current.d_name, (slot->phase == 0u) ? "." : "..");
        slot->current.d_size = 0u;
        slot->current.d_type = NMFS_TYPE_DIRECTORY;
        slot->phase += 1u;
        return &slot->current;
    }

    status = nmfs_dir_read(&slot->dir, &entry);
    if (status == NMFS_END_OF_DIRECTORY) {
        return NULL;
    }
    if (status != NMFS_OK) {
        nmfs_posix_errno_from_status(status);
        return NULL;
    }

    nmfs_posix_copy_name(slot->current.d_name, entry.name);
    slot->current.d_size = (entry.type == NMFS_TYPE_DIRECTORY) ? (nmfs_size_t)0u : entry.size;
    slot->current.d_type = entry.type;
    return &slot->current;
}

int NMFS_POSIX_NAME(closedir)(nmfs_posix_dir_t *dir)
{
    int index = nmfs_posix_dir_index(dir);
    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return -1;
    }
    (void)nmfs_dir_close(&g_dirs[index].dir);
    g_dirs[index].phase = 0u;
    g_dir_used[index] = 0u;
    return 0;
}

void NMFS_POSIX_NAME(rewinddir)(nmfs_posix_dir_t *dir)
{
    int index = nmfs_posix_dir_index(dir);
    nmfs_status_t status;

    if (index < 0) {
        NMFS_POSIX_SET_ERRNO(NMFS_POSIX_E_BADF);
        return;
    }
    status = nmfs_dir_rewind(&g_dirs[index].dir);
    if (status != NMFS_OK) {
        nmfs_posix_errno_from_status(status);
        return;
    }
    g_dirs[index].phase = 0u;
}
