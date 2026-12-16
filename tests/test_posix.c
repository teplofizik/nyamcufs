/* Unit tests for the optional POSIX-style facade. */
#include "nyamcufs/nmfs_posix.h"
#include "romfs.h"

#include <stdio.h>
#include <string.h>

#ifndef NMFS_POSIX_USE_ERRNO
#define NMFS_POSIX_USE_ERRNO 1
#endif

#if NMFS_POSIX_USE_ERRNO
#include <errno.h>
#define CLEAR_ERRNO() (errno = 0)
#define EXPECT_ERRNO(value) CHECK(errno == (value))
#else
#define CLEAR_ERRNO() ((void)0)
#define EXPECT_ERRNO(value) ((void)0)
#endif

#define posix_open NMFS_POSIX_NAME(open)
#define posix_close NMFS_POSIX_NAME(close)
#define posix_read NMFS_POSIX_NAME(read)
#define posix_lseek NMFS_POSIX_NAME(lseek)
#define posix_fstat NMFS_POSIX_NAME(fstat)
#define posix_stat NMFS_POSIX_NAME(stat)
#define posix_opendir NMFS_POSIX_NAME(opendir)
#define posix_readdir NMFS_POSIX_NAME(readdir)
#define posix_closedir NMFS_POSIX_NAME(closedir)
#define posix_rewinddir NMFS_POSIX_NAME(rewinddir)

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int test_mount_state(void)
{
    nmfs_stat_t stat;
    int fd;
    nmfs_posix_dir_t *dir;

    nmfs_posix_unmount();

    CLEAR_ERRNO();
    CHECK(posix_open("/hello.txt", NMFS_O_RDONLY) == -1);
    EXPECT_ERRNO(ENODEV);
    CHECK(posix_stat("/hello.txt", &stat) == -1);
    EXPECT_ERRNO(ENODEV);
    CLEAR_ERRNO();
    CHECK(posix_opendir("/") == NULL);
    EXPECT_ERRNO(ENODEV);

    CHECK(nmfs_posix_mount(NULL, example_romfs_size) == -1);
    CHECK(nmfs_posix_mount(example_romfs_data, 10u) == -1);

    CHECK(nmfs_posix_mount(example_romfs_data, example_romfs_size) == 0);

    /* Remounting invalidates existing descriptors and directory streams. */
    fd = posix_open("/hello.txt", NMFS_O_RDONLY);
    CHECK(fd >= NMFS_POSIX_FD_BASE);
    dir = posix_opendir("/");
    CHECK(dir != NULL);
    CHECK(nmfs_posix_mount(example_romfs_data, example_romfs_size) == 0);
    CLEAR_ERRNO();
    CHECK(posix_read(fd, &stat, 1u) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_readdir(dir) == NULL);
    EXPECT_ERRNO(EBADF);

    nmfs_posix_unmount();
    CLEAR_ERRNO();
    CHECK(posix_stat("/", &stat) == -1);
    EXPECT_ERRNO(ENODEV);
    return 0;
}

static int test_stat_and_paths(void)
{
    nmfs_stat_t stat;

    CHECK(nmfs_posix_mount(example_romfs_data, example_romfs_size) == 0);

    CHECK(posix_stat("/", &stat) == 0);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY && stat.size == 0u);
    CHECK(posix_stat("hello.txt", &stat) == 0);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 17u);
    CHECK(posix_stat("/docs/readme.txt", &stat) == 0);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 11u);
    CHECK(posix_stat("/docs", &stat) == 0);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY);
    CHECK(posix_stat("empty.txt", &stat) == 0);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 0u);

    CLEAR_ERRNO();
    CHECK(posix_stat("/missing", &stat) == -1);
    EXPECT_ERRNO(ENOENT);
    CLEAR_ERRNO();
    CHECK(posix_stat("/hello.txt/", &stat) == -1);
    EXPECT_ERRNO(ENOTDIR);
    CLEAR_ERRNO();
    CHECK(posix_stat("/hello.txt/child", &stat) == -1);
    EXPECT_ERRNO(ENOTDIR);
    CLEAR_ERRNO();
    CHECK(posix_stat("/hello.txt", NULL) == -1);
    EXPECT_ERRNO(EINVAL);
    CLEAR_ERRNO();
    CHECK(posix_stat(NULL, &stat) == -1);
    EXPECT_ERRNO(EINVAL);

    nmfs_posix_unmount();
    return 0;
}

static int test_file_io(void)
{
    nmfs_stat_t stat;
    uint8_t buffer[64];
    int fd;

    CHECK(nmfs_posix_mount(example_romfs_data, example_romfs_size) == 0);

    CLEAR_ERRNO();
    CHECK(posix_open("/hello.txt", NMFS_O_WRONLY) == -1);
    EXPECT_ERRNO(EROFS);
    CLEAR_ERRNO();
    CHECK(posix_open("/hello.txt", NMFS_O_RDWR) == -1);
    EXPECT_ERRNO(EROFS);
    CLEAR_ERRNO();
    CHECK(posix_open("/hello.txt", 0x40) == -1);
    EXPECT_ERRNO(EROFS);
    CLEAR_ERRNO();
    CHECK(posix_open("/", NMFS_O_RDONLY) == -1);
    EXPECT_ERRNO(EISDIR);
    CLEAR_ERRNO();
    CHECK(posix_open("/docs", NMFS_O_RDONLY) == -1);
    EXPECT_ERRNO(EISDIR);
    CLEAR_ERRNO();
    CHECK(posix_open("/missing", NMFS_O_RDONLY) == -1);
    EXPECT_ERRNO(ENOENT);
    CLEAR_ERRNO();
    CHECK(posix_open("/hello.txt/", NMFS_O_RDONLY) == -1);
    EXPECT_ERRNO(ENOTDIR);
    CLEAR_ERRNO();
    CHECK(posix_open(NULL, NMFS_O_RDONLY) == -1);
    EXPECT_ERRNO(EINVAL);

    fd = posix_open("/hello.txt", NMFS_O_RDONLY);
    CHECK(fd == NMFS_POSIX_FD_BASE);
    CHECK(posix_fstat(fd, &stat) == 0);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 17u);
    CLEAR_ERRNO();
    CHECK(posix_fstat(fd, NULL) == -1);
    EXPECT_ERRNO(EINVAL);

    CHECK(posix_read(fd, buffer, 5u) == 5);
    CHECK(memcmp(buffer, "Hello", 5u) == 0);
    CHECK(posix_lseek(fd, 1, NMFS_SEEK_CUR) == 6);
    CHECK(posix_read(fd, buffer, 3u) == 3);
    CHECK(memcmp(buffer, " Ny", 3u) == 0);
    CHECK(posix_lseek(fd, 7, NMFS_SEEK_SET) == 7);
    CHECK(posix_read(fd, buffer, 3u) == 3);
    CHECK(memcmp(buffer, "Nya", 3u) == 0);
    CHECK(posix_lseek(fd, 0, NMFS_SEEK_END) == 17);
    CHECK(posix_read(fd, buffer, sizeof(buffer)) == 0);
    CHECK(posix_lseek(fd, -5, NMFS_SEEK_END) == 12);
    CHECK(posix_read(fd, buffer, sizeof(buffer)) == 5);
    CHECK(memcmp(buffer, "uFs!\n", 5u) == 0);
    CHECK(posix_read(fd, NULL, 0u) == 0);

    /* Positions beyond EOF are legal, reads there return 0. */
    CHECK(posix_lseek(fd, 100, NMFS_SEEK_SET) == 100);
    CHECK(posix_read(fd, buffer, sizeof(buffer)) == 0);
    CHECK(posix_lseek(fd, (nmfs_off_t)0xFFFFFFFFu, NMFS_SEEK_SET) == (nmfs_off_t)0xFFFFFFFFu);
    CHECK(posix_read(fd, buffer, sizeof(buffer)) == 0);

    CLEAR_ERRNO();
    CHECK(posix_lseek(fd, (nmfs_off_t)0x100000000, NMFS_SEEK_SET) == -1);
    EXPECT_ERRNO(EINVAL);
    CLEAR_ERRNO();
    CHECK(posix_lseek(fd, -1, NMFS_SEEK_SET) == -1);
    EXPECT_ERRNO(EINVAL);
    CLEAR_ERRNO();
    CHECK(posix_lseek(fd, 0, 99) == -1);
    EXPECT_ERRNO(EINVAL);
    CLEAR_ERRNO();
    CHECK(posix_read(fd, NULL, 1u) == -1);
    EXPECT_ERRNO(EINVAL);
    CHECK(posix_lseek(fd, 0, NMFS_SEEK_SET) == 0);

    CHECK(posix_close(fd) == 0);
    CLEAR_ERRNO();
    CHECK(posix_close(fd) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_read(fd, buffer, 1u) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_lseek(fd, 0, NMFS_SEEK_SET) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_fstat(fd, &stat) == -1);
    EXPECT_ERRNO(EBADF);

    CLEAR_ERRNO();
    CHECK(posix_close(999) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_close(NMFS_POSIX_FD_BASE - 1) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_read(NMFS_POSIX_FD_BASE - 1, buffer, 1u) == -1);
    EXPECT_ERRNO(EBADF);

    /* Empty file. */
    fd = posix_open("/empty.txt", NMFS_O_RDONLY);
    CHECK(fd >= NMFS_POSIX_FD_BASE);
    CHECK(posix_fstat(fd, &stat) == 0 && stat.size == 0u);
    CHECK(posix_read(fd, buffer, sizeof(buffer)) == 0);
    CHECK(posix_lseek(fd, 0, NMFS_SEEK_END) == 0);
    CHECK(posix_close(fd) == 0);

    /* Descriptor pool exhaustion. */
    {
        int fds[NMFS_POSIX_MAX_FDS];
        int i;
        for (i = 0; i < NMFS_POSIX_MAX_FDS; ++i) {
            fds[i] = posix_open("/hello.txt", NMFS_O_RDONLY);
            CHECK(fds[i] >= NMFS_POSIX_FD_BASE);
            if (i > 0) {
                CHECK(fds[i] != fds[i - 1]);
            }
        }
        CLEAR_ERRNO();
        CHECK(posix_open("/hello.txt", NMFS_O_RDONLY) == -1);
        EXPECT_ERRNO(EMFILE);
        for (i = 0; i < NMFS_POSIX_MAX_FDS; ++i) {
            CHECK(posix_close(fds[i]) == 0);
        }
    }

    nmfs_posix_unmount();
    return 0;
}

static int test_directory_streams(void)
{
    nmfs_posix_dir_t *dir;
    nmfs_posix_dirent_t *entry;
    unsigned char bogus_storage[1];
    nmfs_posix_dir_t *bogus = (nmfs_posix_dir_t *)(void *)bogus_storage;

    CHECK(nmfs_posix_mount(example_romfs_data, example_romfs_size) == 0);

    dir = posix_opendir("/");
    CHECK(dir != NULL);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, ".") == 0 && entry->d_type == NMFS_TYPE_DIRECTORY);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "..") == 0 && entry->d_type == NMFS_TYPE_DIRECTORY);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "docs") == 0 && entry->d_type == NMFS_TYPE_DIRECTORY);
    CHECK(entry->d_size == 0u);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "empty.txt") == 0 && entry->d_type == NMFS_TYPE_FILE);
    CHECK(entry->d_size == 0u);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "hello.txt") == 0 && entry->d_type == NMFS_TYPE_FILE);
    CHECK(entry->d_size == 17u);
    CLEAR_ERRNO();
    CHECK(posix_readdir(dir) == NULL);
    EXPECT_ERRNO(0);
    CHECK(posix_readdir(dir) == NULL);

    posix_rewinddir(dir);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, ".") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "..") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "docs") == 0);
    CHECK(posix_closedir(dir) == 0);

    CLEAR_ERRNO();
    CHECK(posix_closedir(dir) == -1);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_readdir(dir) == NULL);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    posix_rewinddir(dir);
    EXPECT_ERRNO(EBADF);

    dir = posix_opendir("docs");
    CHECK(dir != NULL);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, ".") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "..") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "notes") == 0 && entry->d_type == NMFS_TYPE_DIRECTORY);
    posix_rewinddir(dir);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, ".") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "..") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "notes") == 0 && entry->d_type == NMFS_TYPE_DIRECTORY);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "readme.txt") == 0 && entry->d_size == 11u);
    CHECK(posix_readdir(dir) == NULL);
    CHECK(posix_closedir(dir) == 0);

    dir = posix_opendir("docs/notes");
    CHECK(dir != NULL);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, ".") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "..") == 0);
    entry = posix_readdir(dir);
    CHECK(entry != NULL && strcmp(entry->d_name, "note.txt") == 0 && entry->d_size == 4u);
    CHECK(posix_readdir(dir) == NULL);
    CHECK(posix_closedir(dir) == 0);

    CLEAR_ERRNO();
    CHECK(posix_opendir("hello.txt") == NULL);
    EXPECT_ERRNO(ENOTDIR);
    CLEAR_ERRNO();
    CHECK(posix_opendir("missing") == NULL);
    EXPECT_ERRNO(ENOENT);
    CLEAR_ERRNO();
    CHECK(posix_opendir(NULL) == NULL);
    EXPECT_ERRNO(EINVAL);
    CLEAR_ERRNO();
    CHECK(posix_readdir(bogus) == NULL);
    EXPECT_ERRNO(EBADF);
    CLEAR_ERRNO();
    CHECK(posix_closedir(bogus) == -1);
    EXPECT_ERRNO(EBADF);

    /* Directory stream pool exhaustion. */
    {
        nmfs_posix_dir_t *dirs[NMFS_POSIX_MAX_DIRS];
        int i;
        for (i = 0; i < NMFS_POSIX_MAX_DIRS; ++i) {
            dirs[i] = posix_opendir("/");
            CHECK(dirs[i] != NULL);
        }
        CLEAR_ERRNO();
        CHECK(posix_opendir("/") == NULL);
        EXPECT_ERRNO(EMFILE);
        for (i = 0; i < NMFS_POSIX_MAX_DIRS; ++i) {
            CHECK(posix_closedir(dirs[i]) == 0);
        }
    }

    nmfs_posix_unmount();
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_mount_state();
    failures += test_stat_and_paths();
    failures += test_file_io();
    failures += test_directory_streams();

    if (failures != 0) {
        fprintf(stderr, "%d POSIX test group(s) failed\n", failures);
        return 1;
    }
    printf("all POSIX facade tests passed\n");
    return 0;
}
