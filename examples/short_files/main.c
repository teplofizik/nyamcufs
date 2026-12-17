/*
 * NyaMcuFs short-files example (C API).
 *
 * The image in romfs.c/.h was generated from the assets/ directory with:
 *   python tools/nmfs_gen.py assets -o romfs.c --symbol example_romfs
 */
#include "nyamcufs/nmfs.h"
#include "romfs.h"

#include <stdio.h>

static int list_directory(const nmfs_fs_t *fs, const char *path)
{
    nmfs_dir_t dir;
    nmfs_dirent_t entry;
    nmfs_status_t status;

    status = nmfs_dir_open(fs, &dir, path);
    if (status != NMFS_OK) {
        fprintf(stderr, "cannot open directory %s: %s\n", path, nmfs_status_string(status));
        return 1;
    }

    printf("%s:\n", path);
    while ((status = nmfs_dir_read(&dir, &entry)) == NMFS_OK) {
        printf("  %s%s", entry.name, (entry.type == NMFS_TYPE_DIRECTORY) ? "/" : "");
        if (entry.type == NMFS_TYPE_FILE) {
            printf(" (%lu bytes)", (unsigned long)entry.size);
        }
        printf("\n");
    }

    if (status != NMFS_END_OF_DIRECTORY) {
        fprintf(stderr, "cannot read directory %s: %s\n", path, nmfs_status_string(status));
        (void)nmfs_dir_close(&dir);
        return 1;
    }
    return (nmfs_dir_close(&dir) == NMFS_OK) ? 0 : 1;
}

int main(void)
{
    nmfs_fs_t fs;
    nmfs_file_t file;
    nmfs_stat_t stat;
    uint8_t buffer[64];
    size_t bytes_read = 0u;
    nmfs_size_t position = 0u;
    nmfs_status_t status;
    int result = 0;

    status = nmfs_fs_mount(&fs, example_romfs_data, example_romfs_size);
    if (status != NMFS_OK) {
        fprintf(stderr, "mount failed: %s\n", nmfs_status_string(status));
        return 1;
    }

    printf("Mounted example image (%lu bytes)\n\n", (unsigned long)example_romfs_size);

    result += list_directory(&fs, "/");
    printf("\n");
    result += list_directory(&fs, "/docs");
    printf("\n");
    result += list_directory(&fs, "/docs/notes");
    printf("\n");

    status = nmfs_path_stat(&fs, "/hello.txt", &stat);
    if (status != NMFS_OK) {
        fprintf(stderr, "stat failed: %s\n", nmfs_status_string(status));
        (void)nmfs_fs_unmount(&fs);
        return 1;
    }
    printf("/hello.txt is %lu bytes\n", (unsigned long)stat.size);

    status = nmfs_file_open(&fs, &file, "/hello.txt", NMFS_O_RDONLY);
    if (status != NMFS_OK) {
        fprintf(stderr, "open failed: %s\n", nmfs_status_string(status));
        (void)nmfs_fs_unmount(&fs);
        return 1;
    }

    status = nmfs_file_read(&file, buffer, sizeof(buffer) - 1u, &bytes_read);
    if (status == NMFS_OK) {
        buffer[bytes_read] = '\0';
        printf("contents: %s", (const char *)buffer);
    }

    /* Move to byte 7 and read the word "Nya". */
    status = nmfs_file_seek(&file, 7, NMFS_SEEK_SET, &position);
    if (status == NMFS_OK) {
        status = nmfs_file_read(&file, buffer, 3u, &bytes_read);
    }
    if (status == NMFS_OK && bytes_read == 3u) {
        printf("bytes at offset %lu: %.*s\n", (unsigned long)position, (int)bytes_read, (const char *)buffer);
    } else if (status != NMFS_OK) {
        fprintf(stderr, "read/seek failed: %s\n", nmfs_status_string(status));
        result += 1;
    }

    (void)nmfs_file_close(&file);
    (void)nmfs_fs_unmount(&fs);
    return (result == 0) ? 0 : 1;
}
