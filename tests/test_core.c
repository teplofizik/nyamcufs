/* Unit tests for the NyaMcuFs C core. */
#include "nyamcufs/nmfs.h"
#include "romfs.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static uint32_t load_u32(const uint8_t *p)
{
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void put_u16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value & 0xFFu);
    p[1] = (uint8_t)((value >> 8) & 0xFFu);
}

static void put_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value & 0xFFu);
    p[1] = (uint8_t)((value >> 8) & 0xFFu);
    p[2] = (uint8_t)((value >> 16) & 0xFFu);
    p[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static void copy_image(uint8_t *destination, const uint8_t *source, size_t size)
{
    size_t i;
    for (i = 0u; i < size; ++i) {
        destination[i] = source[i];
    }
}

static void copy_string(char *destination, const char *source)
{
    for (;;) {
        *destination = *source;
        if (*source == '\0') {
            break;
        }
        ++destination;
        ++source;
    }
}

static int test_mount_and_status(void)
{
    nmfs_fs_t fs;
    uint8_t image[sizeof(example_romfs_data)];
    size_t i;

    CHECK(example_romfs_size == sizeof(example_romfs_data));

    CHECK(nmfs_fs_mount(NULL, example_romfs_data, example_romfs_size) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_fs_mount(&fs, NULL, example_romfs_size) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(fs.image == NULL);
    CHECK(nmfs_fs_mount(&fs, example_romfs_data, 10u) == NMFS_ERR_BAD_IMAGE);
    CHECK(fs.image == NULL);
#if (SIZE_MAX > NMFS_SIZE_MAX)
    CHECK(nmfs_fs_mount(&fs, example_romfs_data, (size_t)NMFS_SIZE_MAX + 1u) == NMFS_ERR_BAD_IMAGE);
    CHECK(fs.image == NULL);
#endif
    CHECK(nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size) == NMFS_OK);
    CHECK(nmfs_file_open(&fs, &(nmfs_file_t){0}, "/hello.txt", NMFS_O_RDONLY) == NMFS_OK);
    CHECK(nmfs_fs_unmount(NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    CHECK(fs.image == NULL);
    CHECK(nmfs_file_open(&fs, &(nmfs_file_t){0}, "/hello.txt", NMFS_O_RDONLY) == NMFS_ERR_NOT_MOUNTED);

    /* Header-driven mount: the size comes from the image, not the caller. */
    CHECK(nmfs_fs_mount_blob(NULL, example_romfs_data) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_fs_mount_blob(&fs, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(fs.image == NULL);
    CHECK(nmfs_fs_mount_blob(&fs, example_romfs_data) == NMFS_OK);
    {
        nmfs_stat_t blob_stat;
        CHECK(nmfs_path_stat(&fs, "/hello.txt", &blob_stat) == NMFS_OK);
        CHECK(blob_stat.type == NMFS_TYPE_FILE && blob_stat.size == 17u);
        CHECK(nmfs_path_stat(&fs, "/docs/notes/note.txt", &blob_stat) == NMFS_OK);
        CHECK(blob_stat.type == NMFS_TYPE_FILE && blob_stat.size == 4u);
    }
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* Corrupt copies of the header must be rejected. */
    copy_image(image, example_romfs_data, sizeof(image));
    image[0] = 'X';
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);
    CHECK(fs.image == NULL);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u16(image + 4, 2u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_UNSUPPORTED_VERSION);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u16(image + 6, 23u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);
    put_u16(image + 6, 25u);
    /* The root offset (24) would overlap a 25-byte header. */
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);
    put_u16(image + 6, 0xFFFFu);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 8, (uint32_t)(sizeof(image) + 1u));
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 16, 1u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 20, 1u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 12, 8u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 12, (uint32_t)(sizeof(image) - 4u));
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 24, 0xFFFFFFFFu);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 28, 1u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_ERR_BAD_IMAGE);

    /* Header-driven mount validates the same fields against the declared size. */
    copy_image(image, example_romfs_data, sizeof(image));
    image[0] = 'X';
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_BAD_IMAGE);
    copy_image(image, example_romfs_data, sizeof(image));
    put_u16(image + 4, 2u);
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_UNSUPPORTED_VERSION);
    copy_image(image, example_romfs_data, sizeof(image));
    put_u16(image + 6, 23u);
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_BAD_IMAGE);
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 8, 32u);
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_BAD_IMAGE);
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 8, 0u);
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_BAD_IMAGE);
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 16, 1u);
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_BAD_IMAGE);
#if NMFS_SIZE_BITS == 16
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + 8, 0x10000u);
    CHECK(nmfs_fs_mount_blob(&fs, image) == NMFS_ERR_BAD_IMAGE);
#endif
    CHECK(fs.image == NULL);

    /* Mounting an unaligned copy must work too. */
    {
        uint8_t unaligned[sizeof(example_romfs_data) + 1u];
        copy_image(unaligned + 1, example_romfs_data, sizeof(example_romfs_data));
        CHECK(nmfs_fs_mount(&fs, unaligned + 1, sizeof(example_romfs_data)) == NMFS_OK);
        CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    }

    for (i = 0u; i < 20u; ++i) {
        CHECK(nmfs_status_string((nmfs_status_t)((int)i - 12)) != NULL);
    }
    CHECK(strcmp(nmfs_status_string(NMFS_OK), "success") == 0);
    CHECK(strcmp(nmfs_status_string(NMFS_ERR_NOT_FOUND), "path not found") == 0);
    return 0;
}

static int test_paths(void)
{
    nmfs_fs_t fs;
    nmfs_stat_t stat;

    CHECK(nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size) == NMFS_OK);

    CHECK(nmfs_path_stat(NULL, "/", &stat) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_path_stat(&fs, NULL, &stat) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_path_stat(&fs, "/", NULL) == NMFS_ERR_INVALID_ARGUMENT);

    CHECK(nmfs_path_stat(&fs, "/", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY && stat.size == 0u);
    CHECK(nmfs_path_stat(&fs, "//", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, ".", &stat) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "..", &stat) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/..", &stat) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/docs/..", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, "/docs/../docs/./notes/../readme.txt", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 11u);
    CHECK(nmfs_path_stat(&fs, "docs//notes//note.txt", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 4u);
    CHECK(nmfs_path_stat(&fs, "hello.txt", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 17u);
    CHECK(nmfs_path_stat(&fs, "empty.txt", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_FILE && stat.size == 0u);
    CHECK(nmfs_path_stat(&fs, "/docs/", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, "/docs/notes", &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY);

    CHECK(nmfs_path_stat(&fs, "", &stat) == NMFS_ERR_NOT_FOUND);
    CHECK(nmfs_path_stat(&fs, "missing", &stat) == NMFS_ERR_NOT_FOUND);
    CHECK(nmfs_path_stat(&fs, "/docs/missing", &stat) == NMFS_ERR_NOT_FOUND);
    CHECK(nmfs_path_stat(&fs, "/hello.txt/", &stat) == NMFS_ERR_NOT_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, "/hello.txt/x", &stat) == NMFS_ERR_NOT_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, "/hello.txt/.", &stat) == NMFS_ERR_NOT_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, "/hello.txt/..", &stat) == NMFS_ERR_NOT_DIRECTORY);
    CHECK(nmfs_path_stat(&fs, "/hello.txt/./", &stat) == NMFS_ERR_NOT_DIRECTORY);

    {
        char long_component[300];
        size_t i;
        for (i = 0u; i < 256u; ++i) {
            long_component[i] = 'a';
        }
        long_component[256] = '\0';
        CHECK(nmfs_path_stat(&fs, long_component, &stat) == NMFS_ERR_NAME_TOO_LONG);
        CHECK(nmfs_path_stat(&fs, "/docs/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &stat) == NMFS_ERR_NOT_FOUND);
        /* A component of exactly 255 bytes is looked up, not rejected early. */
        long_component[255] = '\0';
        CHECK(nmfs_path_stat(&fs, long_component, &stat) == NMFS_ERR_NOT_FOUND);
    }

    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/", &stat) == NMFS_ERR_NOT_MOUNTED);
    return 0;
}

static int test_file_io(void)
{
    nmfs_fs_t fs;
    nmfs_file_t file;
    uint8_t buffer[64];
    size_t bytes;
    nmfs_size_t value;
    size_t i;

    CHECK(nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size) == NMFS_OK);

    CHECK(nmfs_file_open(NULL, &file, "/hello.txt", NMFS_O_RDONLY) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_open(&fs, NULL, "/hello.txt", NMFS_O_RDONLY) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_open(&fs, &file, NULL, NMFS_O_RDONLY) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_open(&fs, &file, "/", NMFS_O_RDONLY) == NMFS_ERR_IS_DIRECTORY);
    CHECK(nmfs_file_open(&fs, &file, "docs", NMFS_O_RDONLY) == NMFS_ERR_IS_DIRECTORY);
    CHECK(nmfs_file_open(&fs, &file, "missing", NMFS_O_RDONLY) == NMFS_ERR_NOT_FOUND);
    CHECK(nmfs_file_open(&fs, &file, "/docs/readme.txt/", NMFS_O_RDONLY) == NMFS_ERR_NOT_DIRECTORY);
    CHECK(nmfs_file_open(&fs, &file, "/hello.txt", NMFS_O_WRONLY) == NMFS_ERR_READ_ONLY);
    CHECK(nmfs_file_open(&fs, &file, "/hello.txt", NMFS_O_RDWR) == NMFS_ERR_READ_ONLY);
    CHECK(nmfs_file_open(&fs, &file, "/hello.txt", 0x100u) == NMFS_ERR_READ_ONLY);
    CHECK(file.fs == NULL);

    CHECK(nmfs_file_open(&fs, &file, "hello.txt", NMFS_O_RDONLY) == NMFS_OK);
    CHECK(nmfs_file_size(&file, &value) == NMFS_OK && value == 17u);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 0u);

    for (i = 0u; i < sizeof(buffer); ++i) {
        buffer[i] = 0xAAu;
    }
    CHECK(nmfs_file_read(&file, NULL, 0u, &bytes) == NMFS_OK && bytes == 0u);
    CHECK(nmfs_file_read(&file, buffer, 5u, &bytes) == NMFS_OK && bytes == 5u);
    CHECK(memcmp(buffer, "Hello", 5u) == 0);
    CHECK(buffer[5] == 0xAAu);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 5u);

    CHECK(nmfs_file_read(&file, buffer, sizeof(buffer), &bytes) == NMFS_OK && bytes == 12u);
    CHECK(memcmp(buffer, ", NyaMcuFs!\n", 12u) == 0);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 17u);

    CHECK(nmfs_file_read(&file, buffer, sizeof(buffer), &bytes) == NMFS_OK && bytes == 0u);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 17u);

    CHECK(nmfs_file_read(NULL, buffer, 1u, &bytes) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_read(&file, buffer, 1u, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_read(&file, NULL, 1u, &bytes) == NMFS_ERR_INVALID_ARGUMENT && bytes == 0u);

    /* Seek operations. */
    CHECK(nmfs_file_seek(&file, 7, NMFS_SEEK_SET, &value) == NMFS_OK && value == 7u);
    CHECK(nmfs_file_read(&file, buffer, 3u, &bytes) == NMFS_OK && bytes == 3u);
    CHECK(memcmp(buffer, "Nya", 3u) == 0);

    CHECK(nmfs_file_seek(&file, 0, NMFS_SEEK_END, &value) == NMFS_OK && value == 17u);
    CHECK(nmfs_file_seek(&file, -5, NMFS_SEEK_END, &value) == NMFS_OK && value == 12u);
    CHECK(nmfs_file_read(&file, buffer, sizeof(buffer), &bytes) == NMFS_OK && bytes == 5u);
    CHECK(memcmp(buffer, "uFs!\n", 5u) == 0);

    CHECK(nmfs_file_seek(&file, -1, NMFS_SEEK_CUR, &value) == NMFS_OK && value == 16u);
    CHECK(nmfs_file_read(&file, buffer, 1u, &bytes) == NMFS_OK && bytes == 1u && buffer[0] == '\n');

    CHECK(nmfs_file_seek(&file, 100, NMFS_SEEK_SET, &value) == NMFS_OK && value == 100u);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 100u);
    CHECK(nmfs_file_read(&file, buffer, sizeof(buffer), &bytes) == NMFS_OK && bytes == 0u);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 100u);

    CHECK(nmfs_file_seek(&file, (nmfs_off_t)NMFS_SIZE_MAX, NMFS_SEEK_SET, &value) == NMFS_OK);
    CHECK(value == (nmfs_size_t)NMFS_SIZE_MAX);
    CHECK(nmfs_file_seek(&file, (nmfs_off_t)NMFS_SIZE_MAX + 1, NMFS_SEEK_SET, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_seek(&file, -1, NMFS_SEEK_SET, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_seek(&file, -((nmfs_off_t)NMFS_SIZE_MAX + 1), NMFS_SEEK_CUR, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_seek(&file, (nmfs_off_t)NMFS_SIZE_MAX - 17, NMFS_SEEK_END, &value) == NMFS_OK);
    CHECK(value == (nmfs_size_t)NMFS_SIZE_MAX);
    CHECK(nmfs_file_seek(&file, (nmfs_off_t)NMFS_SIZE_MAX - 16, NMFS_SEEK_END, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_seek(&file, 0, 99, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == (nmfs_size_t)NMFS_SIZE_MAX);

    CHECK(nmfs_file_seek(NULL, 0, NMFS_SEEK_SET, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_seek(&file, 0, NMFS_SEEK_SET, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_tell(&file, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_size(&file, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_tell(NULL, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_size(NULL, &value) == NMFS_ERR_INVALID_ARGUMENT);

    CHECK(nmfs_file_close(&file) == NMFS_OK);
    CHECK(file.fs == NULL);
    CHECK(nmfs_file_close(&file) == NMFS_OK);
    CHECK(nmfs_file_close(NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_read(&file, buffer, 1u, &bytes) == NMFS_ERR_INVALID_ARGUMENT && bytes == 0u);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_size(&file, &value) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_file_seek(&file, 0, NMFS_SEEK_SET, &value) == NMFS_ERR_INVALID_ARGUMENT);

    /* Empty file. */
    CHECK(nmfs_file_open(&fs, &file, "/empty.txt", NMFS_O_RDONLY) == NMFS_OK);
    CHECK(nmfs_file_size(&file, &value) == NMFS_OK && value == 0u);
    CHECK(nmfs_file_read(&file, buffer, sizeof(buffer), &bytes) == NMFS_OK && bytes == 0u);
    CHECK(nmfs_file_seek(&file, 0, NMFS_SEEK_END, &value) == NMFS_OK && value == 0u);
    CHECK(nmfs_file_close(&file) == NMFS_OK);

    /* Unmounting invalidates open files. */
    CHECK(nmfs_file_open(&fs, &file, "/docs/notes/note.txt", NMFS_O_RDONLY) == NMFS_OK);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    CHECK(nmfs_file_read(&file, buffer, sizeof(buffer), &bytes) == NMFS_ERR_NOT_MOUNTED && bytes == 0u);
    CHECK(nmfs_file_tell(&file, &value) == NMFS_ERR_NOT_MOUNTED);
    CHECK(nmfs_file_size(&file, &value) == NMFS_ERR_NOT_MOUNTED);
    CHECK(nmfs_file_close(&file) == NMFS_OK);
    return 0;
}

static int test_directory_iteration(void)
{
    nmfs_fs_t fs;
    nmfs_dir_t dir;
    nmfs_dirent_t entry;

    CHECK(nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size) == NMFS_OK);

    CHECK(nmfs_dir_open(NULL, &dir, "/") == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_open(&fs, NULL, "/") == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_open(&fs, &dir, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_open(&fs, &dir, "/hello.txt") == NMFS_ERR_NOT_DIRECTORY);
    CHECK(nmfs_dir_open(&fs, &dir, "/missing") == NMFS_ERR_NOT_FOUND);
    CHECK(dir.fs == NULL);

    CHECK(nmfs_dir_open(&fs, &dir, "/") == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK);
    CHECK(strcmp(entry.name, "docs") == 0 && entry.type == NMFS_TYPE_DIRECTORY && entry.size == 0u);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK);
    CHECK(strcmp(entry.name, "empty.txt") == 0 && entry.type == NMFS_TYPE_FILE && entry.size == 0u);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK);
    CHECK(strcmp(entry.name, "hello.txt") == 0 && entry.type == NMFS_TYPE_FILE && entry.size == 17u);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_END_OF_DIRECTORY);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_END_OF_DIRECTORY);
    CHECK(nmfs_dir_rewind(&dir) == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK && strcmp(entry.name, "docs") == 0);
    CHECK(nmfs_dir_close(&dir) == NMFS_OK);
    CHECK(nmfs_dir_close(&dir) == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_rewind(&dir) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_close(NULL) == NMFS_ERR_INVALID_ARGUMENT);

    CHECK(nmfs_dir_open(&fs, &dir, "docs") == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK);
    CHECK(strcmp(entry.name, "notes") == 0 && entry.type == NMFS_TYPE_DIRECTORY);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK);
    CHECK(strcmp(entry.name, "readme.txt") == 0 && entry.type == NMFS_TYPE_FILE && entry.size == 11u);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_END_OF_DIRECTORY);
    CHECK(nmfs_dir_close(&dir) == NMFS_OK);

    CHECK(nmfs_dir_open(&fs, &dir, "docs/notes") == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK);
    CHECK(strcmp(entry.name, "note.txt") == 0 && entry.type == NMFS_TYPE_FILE && entry.size == 4u);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_END_OF_DIRECTORY);
    CHECK(nmfs_dir_read(NULL, &entry) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_read(&dir, NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_rewind(NULL) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_dir_close(&dir) == NMFS_OK);

    CHECK(nmfs_dir_open(&fs, &dir, ".") == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK && strcmp(entry.name, "docs") == 0);
    CHECK(nmfs_dir_close(&dir) == NMFS_OK);

    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    return 0;
}

static int test_zero_copy_data(void)
{
    nmfs_fs_t fs;
    nmfs_file_t file;
    const uint8_t *data;
    const uint8_t *file_data;
    nmfs_size_t size;
    nmfs_size_t file_size;
    size_t bytes;
    nmfs_size_t value;

    CHECK(nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size) == NMFS_OK);

    data = NULL;
    size = 123u;
    CHECK(nmfs_path_data(NULL, "/hello.txt", &data, &size) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(data == NULL && size == 0u);
    CHECK(nmfs_path_data(&fs, "/hello.txt", NULL, &size) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(nmfs_path_data(&fs, "/hello.txt", &data, NULL) == NMFS_ERR_INVALID_ARGUMENT);

    data = (const uint8_t *)1;
    size = 99u;
    CHECK(nmfs_path_data(&fs, NULL, &data, &size) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(data == NULL && size == 0u);
    data = (const uint8_t *)1;
    size = 99u;
    CHECK(nmfs_path_data(&fs, "/missing", &data, &size) == NMFS_ERR_NOT_FOUND);
    CHECK(data == NULL && size == 0u);
    data = (const uint8_t *)1;
    size = 99u;
    CHECK(nmfs_path_data(&fs, "/", &data, &size) == NMFS_ERR_IS_DIRECTORY);
    CHECK(data == NULL && size == 0u);
    data = (const uint8_t *)1;
    size = 99u;
    CHECK(nmfs_path_data(&fs, "/docs", &data, &size) == NMFS_ERR_IS_DIRECTORY);
    CHECK(data == NULL && size == 0u);
    data = (const uint8_t *)1;
    size = 99u;
    CHECK(nmfs_path_data(&fs, "/hello.txt/", &data, &size) == NMFS_ERR_NOT_DIRECTORY);
    CHECK(data == NULL && size == 0u);

    CHECK(nmfs_path_data(&fs, "/hello.txt", &data, &size) == NMFS_OK);
    CHECK(data != NULL && size == 17u);
    CHECK(memcmp(data, "Hello, NyaMcuFs!\n", 17u) == 0);
    CHECK(data >= fs.image && (data + size) <= (fs.image + fs.image_size));

    {
        const uint8_t *other = NULL;
        nmfs_size_t other_size = 0u;

        CHECK(nmfs_path_data(&fs, "/empty.txt", &other, &other_size) == NMFS_OK);
        CHECK(other != NULL && other_size == 0u);
        CHECK(other >= fs.image && other <= (fs.image + fs.image_size));

        CHECK(nmfs_path_data(&fs, "/docs/readme.txt", &other, &other_size) == NMFS_OK);
        CHECK(other != NULL && other_size == 11u);
        CHECK(memcmp(other, "Read-only!\n", 11u) == 0);

        CHECK(nmfs_path_data(&fs, "/docs/notes/note.txt", &other, &other_size) == NMFS_OK);
        CHECK(other != NULL && other_size == 4u);
        CHECK(memcmp(other, "Ni!\n", 4u) == 0);
    }

    /* File handle access always returns the whole file and keeps the position. */
    CHECK(nmfs_file_open(&fs, &file, "/hello.txt", NMFS_O_RDONLY) == NMFS_OK);
    {
        uint8_t prefix[5];
        char rest[12];
        CHECK(nmfs_file_read(&file, prefix, 5u, &bytes) == NMFS_OK && bytes == 5u);
        CHECK(memcmp(prefix, "Hello", 5u) == 0);

        file_data = NULL;
        file_size = 0u;
        CHECK(nmfs_file_data(&file, &file_data, &file_size) == NMFS_OK);
        CHECK(file_data != NULL && file_size == 17u);
        CHECK(file_data == data);
        CHECK(memcmp(file_data, "Hello, NyaMcuFs!\n", 17u) == 0);
        CHECK(nmfs_file_tell(&file, &value) == NMFS_OK && value == 5u);

        CHECK(nmfs_file_data(NULL, &file_data, &file_size) == NMFS_ERR_INVALID_ARGUMENT);
        CHECK(file_data == NULL && file_size == 0u);
        CHECK(nmfs_file_data(&file, NULL, &file_size) == NMFS_ERR_INVALID_ARGUMENT);
        CHECK(nmfs_file_data(&file, &file_data, NULL) == NMFS_ERR_INVALID_ARGUMENT);

        CHECK(nmfs_file_read(&file, rest, 12u, &bytes) == NMFS_OK && bytes == 12u);
        CHECK(memcmp(rest, ", NyaMcuFs!\n", 12u) == 0);
    }
    CHECK(nmfs_file_close(&file) == NMFS_OK);

    file_data = (const uint8_t *)1;
    file_size = 99u;
    CHECK(nmfs_file_data(&file, &file_data, &file_size) == NMFS_ERR_INVALID_ARGUMENT);
    CHECK(file_data == NULL && file_size == 0u);

    CHECK(nmfs_file_open(&fs, &file, "/empty.txt", NMFS_O_RDONLY) == NMFS_OK);
    file_data = NULL;
    file_size = 99u;
    CHECK(nmfs_file_data(&file, &file_data, &file_size) == NMFS_OK);
    CHECK(file_data != NULL && file_size == 0u);
    CHECK(file_data >= fs.image && file_data <= (fs.image + fs.image_size));
    CHECK(nmfs_file_close(&file) == NMFS_OK);

    /* Unmounting invalidates zero-copy access as well. */
    CHECK(nmfs_file_open(&fs, &file, "/hello.txt", NMFS_O_RDONLY) == NMFS_OK);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    data = (const uint8_t *)1;
    size = 99u;
    CHECK(nmfs_path_data(&fs, "/hello.txt", &data, &size) == NMFS_ERR_NOT_MOUNTED);
    CHECK(data == NULL && size == 0u);
    file_data = (const uint8_t *)1;
    file_size = 99u;
    CHECK(nmfs_file_data(&file, &file_data, &file_size) == NMFS_ERR_NOT_MOUNTED);
    CHECK(file_data == NULL && file_size == 0u);
    CHECK(nmfs_file_close(&file) == NMFS_OK);
    return 0;
}

static int test_corrupt_entries(void)
{
    nmfs_fs_t fs;
    nmfs_stat_t stat;
    nmfs_dir_t dir;
    nmfs_dirent_t entry;
    uint8_t image[sizeof(example_romfs_data)];
    uint32_t root_entry_0;

    /* Root directory block: offset 24, header 8, entries start at 32. */
    root_entry_0 = 32u;

    /* Corrupt the first root entry ("docs") type. */
    copy_image(image, example_romfs_data, sizeof(image));
    image[root_entry_0 + 12u] = 9u;
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/docs", &stat) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_dir_open(&fs, &dir, "/") == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* Corrupt a reserved byte in the "hello.txt" entry (index 2). */
    copy_image(image, example_romfs_data, sizeof(image));
    image[root_entry_0 + 2u * 16u + 14u] = 1u;
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/hello.txt", &stat) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* File data range exceeds the image. */
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + root_entry_0 + 2u * 16u + 8u, 0xFFFFFFFFu);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/hello.txt", &stat) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* Name offset outside the image. */
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + root_entry_0 + 2u * 16u, (uint32_t)(sizeof(image) + 10u));
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/hello.txt", &stat) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* Directory entry must not carry a non-zero size. */
    copy_image(image, example_romfs_data, sizeof(image));
    put_u32(image + root_entry_0 + 8u, 1u);
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/docs", &stat) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* A child directory block with a huge entry count is rejected. */
    copy_image(image, example_romfs_data, sizeof(image));
    {
        uint32_t docs_offset = load_u32(image + root_entry_0 + 4u);
        put_u32(image + docs_offset, 0x00100000u);
    }
    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);
    CHECK(nmfs_path_stat(&fs, "/docs/readme.txt", &stat) == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_dir_open(&fs, &dir, "/docs") == NMFS_ERR_BAD_IMAGE);
    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);

    /* Header must advertise the actual image size. */
    CHECK(nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size - 1u) == NMFS_ERR_BAD_IMAGE);
    return 0;
}

static int test_path_depth_limit(void)
{
    enum { LEVELS = 33, DIR_BLOCK = 24 };
    uint8_t image[24 + (LEVELS + 1) * DIR_BLOCK + 2];
    char path[LEVELS * 2 + 8];
    nmfs_fs_t fs;
    nmfs_dir_t dir;
    nmfs_dirent_t entry;
    nmfs_stat_t stat;
    size_t name_offset = 24u + (size_t)(LEVELS + 1) * (size_t)DIR_BLOCK;
    size_t image_size = sizeof(image);
    int level;
    int pos;
    uint8_t *block;

    memset(image, 0, sizeof(image));
    image[0] = 'N';
    image[1] = 'M';
    image[2] = 'F';
    image[3] = 'S';
    put_u16(image + 4, 1u);
    put_u16(image + 6, 24u);
    put_u32(image + 8, (uint32_t)image_size);
    put_u32(image + 12, 24u);
    put_u32(image + 16, 0u);
    put_u32(image + 20, 0u);

    for (level = 0; level <= LEVELS; ++level) {
        block = image + 24 + level * DIR_BLOCK;
        if (level == LEVELS) {
            put_u32(block, 0u);
            put_u32(block + 4, 0u);
        } else {
            put_u32(block, 1u);
            put_u32(block + 4, 0u);
            put_u32(block + 8, (uint32_t)name_offset);                /* name */
            put_u32(block + 12, (uint32_t)(24 + (level + 1) * DIR_BLOCK)); /* child dir */
            put_u32(block + 16, 0u);                                  /* size */
            block[20] = 2u;                                           /* directory */
        }
    }
    image[name_offset] = (uint8_t)'d';
    image[name_offset + 1u] = 0u;

    pos = 0;
    for (level = 0; level < LEVELS; ++level) {
        if (level > 0) {
            path[pos++] = '/';
        }
        path[pos++] = 'd';
    }
    path[pos] = '\0';

    CHECK(nmfs_fs_mount(&fs, image, sizeof(image)) == NMFS_OK);

    /* The first 32 nested components are within NMFS_MAX_PATH_DEPTH (32). */
    path[32 * 2 - 1] = '\0'; /* 32 components: 63 characters */
    CHECK(nmfs_path_stat(&fs, path, &stat) == NMFS_OK);
    CHECK(stat.type == NMFS_TYPE_DIRECTORY);
    CHECK(nmfs_dir_open(&fs, &dir, path) == NMFS_OK);
    CHECK(nmfs_dir_read(&dir, &entry) == NMFS_OK && entry.type == NMFS_TYPE_DIRECTORY);
    CHECK(nmfs_dir_close(&dir) == NMFS_OK);

    path[32 * 2 - 1] = '/';
    path[pos] = '\0';
    CHECK(nmfs_path_stat(&fs, path, &stat) == NMFS_ERR_PATH_TOO_DEEP);
    CHECK(nmfs_dir_open(&fs, &dir, path) == NMFS_ERR_PATH_TOO_DEEP);

    /* Going up with ".." releases stack entries. */
    copy_string(path + pos, "/..");
    CHECK(nmfs_path_stat(&fs, path, &stat) == NMFS_ERR_PATH_TOO_DEEP);
    {
        char shorter[LEVELS * 2 + 8];
        int i;
        for (i = 0; i < 32 * 2 - 1; ++i) {
            shorter[i] = path[i];
        }
        copy_string(shorter + 32 * 2 - 1, "/../..");
        CHECK(nmfs_path_stat(&fs, shorter, &stat) == NMFS_OK);
        CHECK(stat.type == NMFS_TYPE_DIRECTORY);
    }

    CHECK(nmfs_fs_unmount(&fs) == NMFS_OK);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_mount_and_status();
    failures += test_paths();
    failures += test_file_io();
    failures += test_directory_iteration();
    failures += test_zero_copy_data();
    failures += test_corrupt_entries();
    failures += test_path_depth_limit();

    if (failures != 0) {
        fprintf(stderr, "%d core test group(s) failed\n", failures);
        return 1;
    }
    printf("all core tests passed\n");
    return 0;
}
