/* Unit tests for the header-only C++ wrapper. */
#include "nyamcufs/nmfs.hpp"
#include "romfs.h"

#include <cstdio>
#include <cstring>
#include <utility>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int test_mount_and_stat()
{
    nmfs::FileSystem fs;
    nmfs::FileSystem second;
    nmfs::Stat stat;

    CHECK(!fs.is_mounted());
    CHECK(fs.stat("/", stat) == nmfs::Status::not_mounted);
    CHECK(fs.mount(example_romfs_data, 10u) == nmfs::Status::bad_image);
    CHECK(!fs.is_mounted());

    CHECK(fs.mount(example_romfs_data) == nmfs::Status::ok);
    CHECK(fs.is_mounted());
    CHECK(second.mount(example_romfs_data, example_romfs_size) == nmfs::Status::ok);

    CHECK(fs.stat("/", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::directory && stat.size == 0u);
    CHECK(fs.stat("hello.txt", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::file && stat.size == 17u);
    CHECK(fs.stat("/docs/readme.txt", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::file && stat.size == 11u);
    CHECK(fs.stat("/docs/notes/../notes/note.txt", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::file && stat.size == 4u);
    CHECK(fs.stat("empty.txt", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::file && stat.size == 0u);
    CHECK(fs.stat("docs", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::directory && stat.size == 0u);

    CHECK(fs.stat("/missing", stat) == nmfs::Status::not_found);
    CHECK(stat.type == nmfs::Type::file && stat.size == 0u);
    CHECK(fs.stat("/hello.txt/", stat) == nmfs::Status::not_directory);
    CHECK(fs.stat("/hello.txt/x", stat) == nmfs::Status::not_directory);
    CHECK(fs.stat("", stat) == nmfs::Status::not_found);
    CHECK(fs.stat(nullptr, stat) == nmfs::Status::invalid_argument);

    CHECK(std::strcmp(nmfs::to_string(nmfs::Status::ok), "success") == 0);
    CHECK(std::strcmp(nmfs::to_string(nmfs::Status::not_found), "path not found") == 0);
    CHECK(std::strcmp(nmfs::to_string(nmfs::Status::read_only), "filesystem is read-only") == 0);
    CHECK(nmfs::to_string(static_cast<nmfs::Status>(12345)) != nullptr);

    /* Zero-copy path access. */
    {
        const uint8_t *bytes = nullptr;
        nmfs::Size data_size = 0u;
        CHECK(fs.data("/hello.txt", bytes, data_size) == nmfs::Status::ok);
        CHECK(bytes != nullptr && data_size == 17u);
        CHECK(std::memcmp(bytes, "Hello, NyaMcuFs!\n", 17u) == 0);
        CHECK(fs.data("/empty.txt", bytes, data_size) == nmfs::Status::ok);
        CHECK(bytes != nullptr && data_size == 0u);
        CHECK(fs.data("/", bytes, data_size) == nmfs::Status::is_directory);
        CHECK(bytes == nullptr && data_size == 0u);
        CHECK(fs.data("/missing", bytes, data_size) == nmfs::Status::not_found);
        CHECK(bytes == nullptr && data_size == 0u);
        CHECK(fs.data(nullptr, bytes, data_size) == nmfs::Status::invalid_argument);
        CHECK(bytes == nullptr && data_size == 0u);
    }

    CHECK(fs.unmount() == nmfs::Status::ok);
    CHECK(!fs.is_mounted());
    CHECK(fs.stat("/", stat) == nmfs::Status::not_mounted);

    /* Header-driven mount for fixed-address blobs. */
    CHECK(fs.mount_blob(nullptr) == nmfs::Status::invalid_argument);
    CHECK(fs.mount_blob(example_romfs_data) == nmfs::Status::ok);
    CHECK(fs.stat("/docs/readme.txt", stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::file && stat.size == 11u);
    CHECK(fs.unmount() == nmfs::Status::ok);
    return 0;
}

static int test_file_io()
{
    nmfs::FileSystem fs;
    nmfs::File file;
    nmfs::File moved;
    nmfs::Stat stat;
    char buffer[64];
    size_t bytes = 0u;
    nmfs::Size value = 0u;
    const uint8_t *data_ptr = nullptr;
    nmfs::Size data_size = 0u;

    CHECK(fs.mount(example_romfs_data) == nmfs::Status::ok);

    CHECK(!file.is_open());
    CHECK(fs.open(nullptr, file) == nmfs::Status::invalid_argument);
    CHECK(fs.open("/", file) == nmfs::Status::is_directory);
    CHECK(fs.open("/docs", file) == nmfs::Status::is_directory);
    CHECK(fs.open("/missing", file) == nmfs::Status::not_found);
    CHECK(fs.open("/hello.txt/", file) == nmfs::Status::not_directory);
    CHECK(!file.is_open());

    CHECK(fs.open("/hello.txt", file) == nmfs::Status::ok);
    CHECK(file.is_open());
    CHECK(file.size(value) == nmfs::Status::ok && value == 17u);
    CHECK(file.tell(value) == nmfs::Status::ok && value == 0u);
    CHECK(file.stat(stat) == nmfs::Status::ok);
    CHECK(stat.type == nmfs::Type::file && stat.size == 17u);

    CHECK(file.read(buffer, 5u, bytes) == nmfs::Status::ok && bytes == 5u);
    CHECK(std::memcmp(buffer, "Hello", 5u) == 0);
    CHECK(file.read(buffer, sizeof(buffer), bytes) == nmfs::Status::ok && bytes == 12u);
    CHECK(std::memcmp(buffer, ", NyaMcuFs!\n", 12u) == 0);
    CHECK(file.read(buffer, sizeof(buffer), bytes) == nmfs::Status::ok && bytes == 0u);
    CHECK(file.tell(value) == nmfs::Status::ok && value == 17u);

    /* Zero-copy file access returns the whole file and leaves the position. */
    CHECK(file.data(data_ptr, data_size) == nmfs::Status::ok);
    CHECK(data_ptr != nullptr && data_size == 17u);
    CHECK(std::memcmp(data_ptr, "Hello, NyaMcuFs!\n", 17u) == 0);
    CHECK(file.tell(value) == nmfs::Status::ok && value == 17u);

    CHECK(file.seek(7, nmfs::SeekOrigin::set, value) == nmfs::Status::ok && value == 7u);
    CHECK(file.read(buffer, 3u, bytes) == nmfs::Status::ok && bytes == 3u);
    CHECK(std::memcmp(buffer, "Nya", 3u) == 0);
    CHECK(file.seek(-5, nmfs::SeekOrigin::end) == nmfs::Status::ok);
    CHECK(file.read(buffer, sizeof(buffer), bytes) == nmfs::Status::ok && bytes == 5u);
    CHECK(std::memcmp(buffer, "uFs!\n", 5u) == 0);
    CHECK(file.seek(100, nmfs::SeekOrigin::set, value) == nmfs::Status::ok && value == 100u);
    CHECK(file.read(buffer, sizeof(buffer), bytes) == nmfs::Status::ok && bytes == 0u);
    CHECK(file.seek(-1, nmfs::SeekOrigin::set) == nmfs::Status::invalid_argument);
    CHECK(file.seek(-101, nmfs::SeekOrigin::current) == nmfs::Status::invalid_argument);
    CHECK(file.seek(static_cast<nmfs::Offset>(NMFS_SIZE_MAX), nmfs::SeekOrigin::set, value) ==
          nmfs::Status::ok);
    CHECK(value == static_cast<nmfs::Size>(NMFS_SIZE_MAX));
    CHECK(file.seek(static_cast<nmfs::Offset>(NMFS_SIZE_MAX) + 1, nmfs::SeekOrigin::set, value) ==
          nmfs::Status::invalid_argument);
    CHECK(file.read(nullptr, 1u, bytes) == nmfs::Status::invalid_argument && bytes == 0u);
    CHECK(file.read(nullptr, 0u, bytes) == nmfs::Status::ok && bytes == 0u);

    CHECK(file.close() == nmfs::Status::ok);
    CHECK(!file.is_open());
    CHECK(file.read(buffer, 1u, bytes) == nmfs::Status::invalid_argument && bytes == 0u);
    CHECK(file.data(data_ptr, data_size) == nmfs::Status::invalid_argument);
    CHECK(data_ptr == nullptr && data_size == 0u);
    CHECK(file.close() == nmfs::Status::ok);

    /* Move construction and assignment transfer ownership. */
    CHECK(fs.open("/docs/readme.txt", file) == nmfs::Status::ok);
    nmfs::File moved_from(std::move(file));
    CHECK(!file.is_open());
    CHECK(moved_from.is_open());
    CHECK(moved_from.read(buffer, sizeof(buffer), bytes) == nmfs::Status::ok && bytes == 11u);
    CHECK(std::memcmp(buffer, "Read-only!\n", 11u) == 0);
    CHECK(moved_from.close() == nmfs::Status::ok);

    CHECK(fs.open("/docs/readme.txt", file) == nmfs::Status::ok);
    moved = std::move(file);
    CHECK(!file.is_open());
    CHECK(moved.is_open());
    CHECK(moved.seek(0, nmfs::SeekOrigin::set) == nmfs::Status::ok);
    CHECK(moved.read(buffer, 4u, bytes) == nmfs::Status::ok && bytes == 4u);
    CHECK(std::memcmp(buffer, "Read", 4u) == 0);

    /* Unmounting invalidates an open file handle. */
    CHECK(fs.open("/hello.txt", file) == nmfs::Status::ok);
    CHECK(fs.unmount() == nmfs::Status::ok);
    CHECK(file.read(buffer, sizeof(buffer), bytes) == nmfs::Status::not_mounted && bytes == 0u);
    CHECK(file.tell(value) == nmfs::Status::not_mounted);
    CHECK(file.close() == nmfs::Status::ok);
    return 0;
}

static int test_directories()
{
    nmfs::FileSystem fs;
    nmfs::Directory dir;
    nmfs::Directory moved;
    nmfs::DirectoryEntry entry;
    bool has_entry = true;

    CHECK(fs.mount(example_romfs_data) == nmfs::Status::ok);

    CHECK(!dir.is_open());
    CHECK(fs.open_directory(nullptr, dir) == nmfs::Status::invalid_argument);
    CHECK(fs.open_directory("/hello.txt", dir) == nmfs::Status::not_directory);
    CHECK(fs.open_directory("/missing", dir) == nmfs::Status::not_found);
    CHECK(!dir.is_open());

    CHECK(fs.open_directory("/", dir) == nmfs::Status::ok);
    CHECK(dir.is_open());

    CHECK(dir.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "docs") == 0 && entry.type == nmfs::Type::directory && entry.size == 0u);
    CHECK(dir.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "empty.txt") == 0 && entry.type == nmfs::Type::file && entry.size == 0u);
    CHECK(dir.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "hello.txt") == 0 && entry.type == nmfs::Type::file && entry.size == 17u);
    CHECK(dir.read(entry, has_entry) == nmfs::Status::ok && !has_entry);
    CHECK(dir.read(entry, has_entry) == nmfs::Status::ok && !has_entry);

    CHECK(dir.rewind() == nmfs::Status::ok);
    CHECK(dir.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "docs") == 0);
    CHECK(dir.close() == nmfs::Status::ok);
    CHECK(!dir.is_open());
    CHECK(dir.read(entry, has_entry) == nmfs::Status::invalid_argument && !has_entry);
    CHECK(dir.close() == nmfs::Status::ok);

    CHECK(fs.open_directory("/docs", dir) == nmfs::Status::ok);
    moved = std::move(dir);
    CHECK(!dir.is_open());
    CHECK(moved.is_open());
    CHECK(moved.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "notes") == 0 && entry.type == nmfs::Type::directory);
    CHECK(moved.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "readme.txt") == 0 && entry.type == nmfs::Type::file && entry.size == 11u);
    CHECK(moved.read(entry, has_entry) == nmfs::Status::ok && !has_entry);
    CHECK(moved.close() == nmfs::Status::ok);

    CHECK(fs.open_directory("/docs/notes", dir) == nmfs::Status::ok);
    nmfs::Directory moved_from(std::move(dir));
    CHECK(!dir.is_open());
    CHECK(moved_from.read(entry, has_entry) == nmfs::Status::ok && has_entry);
    CHECK(std::strcmp(entry.name, "note.txt") == 0 && entry.size == 4u);
    CHECK(moved_from.read(entry, has_entry) == nmfs::Status::ok && !has_entry);
    (void)moved_from;

    CHECK(fs.unmount() == nmfs::Status::ok);
    return 0;
}

int main()
{
    int failures = 0;

    failures += test_mount_and_stat();
    failures += test_file_io();
    failures += test_directories();

    if (failures != 0) {
        std::fprintf(stderr, "%d C++ test group(s) failed\n", failures);
        return 1;
    }
    std::printf("all C++ wrapper tests passed\n");
    return 0;
}
