/*
 * NyaMcuFs - header-only C++11 wrapper over the C core.
 *
 * The wrapper adds type-safe statuses, handles with automatic cleanup, and
 * idiomatic names. It performs no dynamic allocation, uses no exceptions or
 * RTTI, and can be used in freestanding C++11 builds.
 */
#ifndef NYAMCUFS_NMFS_HPP
#define NYAMCUFS_NMFS_HPP

#include "nmfs.h"

namespace nmfs {

/* C++-scoped form of nmfs_status_t. */
enum class Status : int {
    ok = NMFS_OK,
    end_of_directory = NMFS_END_OF_DIRECTORY,
    invalid_argument = NMFS_ERR_INVALID_ARGUMENT,
    not_mounted = NMFS_ERR_NOT_MOUNTED,
    bad_image = NMFS_ERR_BAD_IMAGE,
    unsupported_version = NMFS_ERR_UNSUPPORTED_VERSION,
    not_found = NMFS_ERR_NOT_FOUND,
    not_directory = NMFS_ERR_NOT_DIRECTORY,
    is_directory = NMFS_ERR_IS_DIRECTORY,
    name_too_long = NMFS_ERR_NAME_TOO_LONG,
    path_too_deep = NMFS_ERR_PATH_TOO_DEEP,
    read_only = NMFS_ERR_READ_ONLY
};

/* Return a constant English description of a status. */
inline const char *to_string(Status status) noexcept
{
    return nmfs_status_string(static_cast<nmfs_status_t>(status));
}

enum class Type : int {
    file = NMFS_TYPE_FILE,
    directory = NMFS_TYPE_DIRECTORY
};

enum class SeekOrigin : int {
    set = NMFS_SEEK_SET,
    current = NMFS_SEEK_CUR,
    end = NMFS_SEEK_END
};

/* Runtime size/offset types; 16-bit on AVR by default, 32-bit elsewhere. */
using Size = nmfs_size_t;
using Offset = nmfs_off_t;

struct Stat {
    Type type;
    Size size;
};

struct DirectoryEntry {
    const char *name;
    Type type;
    Size size;
};

namespace detail {

inline Status to_status(nmfs_status_t status) noexcept
{
    return static_cast<Status>(status);
}

inline Type to_type(nmfs_type_t type) noexcept
{
    return (type == NMFS_TYPE_DIRECTORY) ? Type::directory : Type::file;
}

} /* namespace detail */

class FileSystem {
public:
    class File;
    class Directory;

    FileSystem() noexcept : fs_() {}
    ~FileSystem() noexcept = default;

    FileSystem(const FileSystem &) = delete;
    FileSystem &operator=(const FileSystem &) = delete;

    /* Validate and mount an image held in immutable memory. */
    Status mount(const void *image, size_t image_size) noexcept
    {
        return detail::to_status(nmfs_fs_mount(&fs_, image, image_size));
    }

    /* Convenience overload for arrays with a known size (e.g. generated images). */
    template <size_t N>
    Status mount(const uint8_t (&image)[N]) noexcept
    {
        return mount(image, N);
    }

    /*
     * Mount a complete self-describing blob without passing its length.
     * The length is read from the image header; see nmfs_fs_mount_blob().
     */
    Status mount_blob(const void *image) noexcept
    {
        return detail::to_status(nmfs_fs_mount_blob(&fs_, image));
    }

    Status unmount() noexcept
    {
        return detail::to_status(nmfs_fs_unmount(&fs_));
    }

    bool is_mounted() const noexcept
    {
        return fs_.image != nullptr;
    }

    Status stat(const char *path, Stat &result) const noexcept
    {
        nmfs_stat_t raw;
        const Status status = detail::to_status(nmfs_path_stat(&fs_, path, &raw));
        if (status == Status::ok) {
            result.type = detail::to_type(raw.type);
            result.size = raw.size;
        } else {
            result.type = Type::file;
            result.size = 0u;
        }
        return status;
    }

    /*
     * Zero-copy access to a regular file's immutable bytes inside the image.
     * On error bytes is set to nullptr and size to 0.
     */
    Status data(const char *path, const uint8_t *&bytes, Size &data_size) const noexcept
    {
        bytes = nullptr;
        data_size = 0u;
        return detail::to_status(nmfs_path_data(&fs_, path, &bytes, &data_size));
    }

    Status open(const char *path, File &file) const noexcept;
    Status open_directory(const char *path, Directory &directory) const noexcept;

private:
    nmfs_fs_t fs_;
};

class FileSystem::File {
public:
    File() noexcept : file_() {}

    ~File() noexcept
    {
        (void)nmfs_file_close(&file_);
    }

    File(File &&other) noexcept : file_(other.file_)
    {
        (void)nmfs_file_close(&other.file_);
    }

    File &operator=(File &&other) noexcept
    {
        if (this != &other) {
            (void)nmfs_file_close(&file_);
            file_ = other.file_;
            (void)nmfs_file_close(&other.file_);
        }
        return *this;
    }

    File(const File &) = delete;
    File &operator=(const File &) = delete;

    bool is_open() const noexcept
    {
        return file_.fs != nullptr;
    }

    Status close() noexcept
    {
        return detail::to_status(nmfs_file_close(&file_));
    }

    Status read(void *buffer, size_t capacity, size_t &bytes_read) noexcept
    {
        bytes_read = 0u;
        return detail::to_status(nmfs_file_read(&file_, buffer, capacity, &bytes_read));
    }

    Status seek(Offset offset, SeekOrigin origin, Size &new_position) noexcept
    {
        return detail::to_status(
            nmfs_file_seek(&file_, offset, static_cast<int>(origin), &new_position));
    }

    /* Seek overload for callers that do not need the resulting position. */
    Status seek(Offset offset, SeekOrigin origin) noexcept
    {
        Size ignored = 0u;
        return seek(offset, origin, ignored);
    }

    Status tell(Size &position) const noexcept
    {
        return detail::to_status(nmfs_file_tell(&file_, &position));
    }

    Status size(Size &file_size) const noexcept
    {
        return detail::to_status(nmfs_file_size(&file_, &file_size));
    }

    /*
     * Zero-copy access to the complete file contents; the current position is
     * unchanged. On error bytes is set to nullptr and size to 0.
     */
    Status data(const uint8_t *&bytes, Size &data_size) const noexcept
    {
        bytes = nullptr;
        data_size = 0u;
        return detail::to_status(nmfs_file_data(&file_, &bytes, &data_size));
    }

    Status stat(Stat &result) const noexcept
    {
        Size file_size = 0u;
        const Status status = detail::to_status(nmfs_file_size(&file_, &file_size));
        if (status == Status::ok) {
            result.type = Type::file;
            result.size = file_size;
        } else {
            result.type = Type::file;
            result.size = 0u;
        }
        return status;
    }

private:
    friend class FileSystem;
    nmfs_file_t file_;
};

class FileSystem::Directory {
public:
    Directory() noexcept : dir_() {}

    ~Directory() noexcept
    {
        (void)nmfs_dir_close(&dir_);
    }

    Directory(Directory &&other) noexcept : dir_(other.dir_)
    {
        (void)nmfs_dir_close(&other.dir_);
    }

    Directory &operator=(Directory &&other) noexcept
    {
        if (this != &other) {
            (void)nmfs_dir_close(&dir_);
            dir_ = other.dir_;
            (void)nmfs_dir_close(&other.dir_);
        }
        return *this;
    }

    Directory(const Directory &) = delete;
    Directory &operator=(const Directory &) = delete;

    bool is_open() const noexcept
    {
        return dir_.fs != nullptr;
    }

    Status close() noexcept
    {
        return detail::to_status(nmfs_dir_close(&dir_));
    }

    /*
     * Read the next entry. Returns Status::ok with has_entry set to true and
     * entry filled, or Status::ok with has_entry set to false at end of
     * directory. Errors are returned as non-ok statuses with has_entry false.
     */
    Status read(DirectoryEntry &entry, bool &has_entry) noexcept
    {
        nmfs_dirent_t raw;
        has_entry = false;

        const nmfs_status_t raw_status = nmfs_dir_read(&dir_, &raw);
        if (raw_status == NMFS_END_OF_DIRECTORY) {
            return Status::ok;
        }
        if (raw_status != NMFS_OK) {
            return detail::to_status(raw_status);
        }

        entry.name = raw.name;
        entry.type = detail::to_type(raw.type);
        entry.size = raw.size;
        has_entry = true;
        return Status::ok;
    }

    Status rewind() noexcept
    {
        return detail::to_status(nmfs_dir_rewind(&dir_));
    }

private:
    friend class FileSystem;
    nmfs_dir_t dir_;
};

inline Status FileSystem::open(const char *path, File &file) const noexcept
{
    return detail::to_status(nmfs_file_open(&fs_, &file.file_, path, NMFS_O_RDONLY));
}

inline Status FileSystem::open_directory(const char *path, Directory &directory) const noexcept
{
    return detail::to_status(nmfs_dir_open(&fs_, &directory.dir_, path));
}

/* Convenience namespace-level aliases: nmfs::File and nmfs::Directory. */
using File = FileSystem::File;
using Directory = FileSystem::Directory;

} /* namespace nmfs */

#endif /* NYAMCUFS_NMFS_HPP */
