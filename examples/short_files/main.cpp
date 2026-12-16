/*
 * NyaMcuFs short-files example (C++ wrapper).
 *
 * Shows the header-only nmfs::FileSystem API over the same generated image.
 */
#include "nyamcufs/nmfs.hpp"
#include "romfs.h"

#include <cstdio>

int main()
{
    nmfs::FileSystem fs;
    nmfs::Directory dir;
    nmfs::File file;
    nmfs::DirectoryEntry entry;
    nmfs::Stat stat;
    char buffer[64];
    std::size_t bytes_read = 0u;
    bool has_entry = false;

    if (fs.mount(example_romfs_data) != nmfs::Status::ok) {
        std::fprintf(stderr, "mount failed\n");
        return 1;
    }

    std::printf("root entries (C++ wrapper):\n");
    if (fs.open_directory("/", dir) == nmfs::Status::ok) {
        while (dir.read(entry, has_entry) == nmfs::Status::ok && has_entry) {
            std::printf("  %s\n", entry.name);
        }
    }

    if (fs.stat("/hello.txt", stat) != nmfs::Status::ok) {
        std::fprintf(stderr, "stat failed\n");
        return 1;
    }
    std::printf("/hello.txt is %lu bytes\n", static_cast<unsigned long>(stat.size));

    if (fs.open("/hello.txt", file) != nmfs::Status::ok) {
        std::fprintf(stderr, "open failed\n");
        return 1;
    }
    if (file.read(buffer, sizeof(buffer) - 1u, bytes_read) != nmfs::Status::ok) {
        std::fprintf(stderr, "read failed\n");
        return 1;
    }
    buffer[bytes_read] = '\0';
    std::printf("contents: %s", buffer);

    (void)fs.unmount();
    return 0;
}
