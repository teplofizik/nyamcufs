/*
 * NyaMcuFs - portable read-only filesystem core.
 *
 * This implementation deliberately uses only <stddef.h> and <stdint.h>.
 * The image is read byte by byte, so it may live at any address and in any
 * byte order; no host struct is overlaid on the image.
 */
#include "nyamcufs/nmfs.h"
#include "nmfs_format.h"

/* Compile-time configuration checks (C89-compatible static assertion idiom). */
typedef char nmfs_path_depth_must_be_positive[(NMFS_MAX_PATH_DEPTH >= 1) ? 1 : -1];
typedef char nmfs_size_type_must_fit_size_t[(sizeof(nmfs_size_t) <= sizeof(size_t)) ? 1 : -1];
typedef char nmfs_off_type_must_hold_size_type[(sizeof(nmfs_off_t) > sizeof(nmfs_size_t)) ? 1 : -1];

/* Resolved node inside the image. */
typedef struct nmfs_node {
    nmfs_size_t data_offset; /* File bytes or child directory block. */
    nmfs_size_t size;        /* File length; zero for directories. */
    uint8_t type;            /* NMFS_FMT_TYPE_FILE or NMFS_FMT_TYPE_DIRECTORY. */
} nmfs_node_t;

/* ------------------------------------------------------------------------- */
/* Byte-level helpers                                                        */
/* ------------------------------------------------------------------------- */

static uint16_t nmfs_load_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static uint32_t nmfs_load_u32(const uint8_t *p)
{
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/*
 * Convert an on-image 32-bit size/offset to the runtime type. On 16-bit
 * builds anything above 65535 cannot be represented and marks the image as
 * malformed for this target.
 */
static nmfs_status_t nmfs_decode_size(uint32_t raw, nmfs_size_t *value)
{
#if NMFS_SIZE_BITS == 16
    if (raw > 0xFFFFu) {
        return NMFS_ERR_BAD_IMAGE;
    }
#endif
    *value = (nmfs_size_t)raw;
    return NMFS_OK;
}

static nmfs_status_t nmfs_load_size(const uint8_t *p, nmfs_size_t *value)
{
    return nmfs_decode_size(nmfs_load_u32(p), value);
}

static void nmfs_fs_clear(nmfs_fs_t *fs)
{
    fs->image = NULL;
    fs->image_size = 0u;
    fs->root_dir_offset = 0u;
    fs->header_size = 0u;
}

static void nmfs_file_clear(nmfs_file_t *file)
{
    file->fs = NULL;
    file->data_offset = 0u;
    file->size = 0u;
    file->position = 0u;
}

static void nmfs_dir_clear(nmfs_dir_t *dir)
{
    dir->fs = NULL;
    dir->dir_offset = 0u;
    dir->index = 0u;
}

/* ------------------------------------------------------------------------- */
/* Image validation and navigation                                           */
/* ------------------------------------------------------------------------- */

/*
 * Validate a directory block header and return its entry count.
 * "entry_count" may be NULL.
 */
static nmfs_status_t nmfs_dir_info(const nmfs_fs_t *fs,
                                   nmfs_size_t dir_offset,
                                   nmfs_size_t *entry_count)
{
    uint32_t count_raw;
    uint32_t available;

    if (dir_offset < fs->header_size || dir_offset > fs->image_size) {
        return NMFS_ERR_BAD_IMAGE;
    }
    if ((uint32_t)(fs->image_size - dir_offset) < NMFS_FMT_DIR_HEADER_SIZE) {
        return NMFS_ERR_BAD_IMAGE;
    }
    if (nmfs_load_u32(fs->image + dir_offset + NMFS_FMT_OFF_DIR_RESERVED) != 0u) {
        return NMFS_ERR_BAD_IMAGE;
    }

    count_raw = nmfs_load_u32(fs->image + dir_offset + NMFS_FMT_OFF_DIR_COUNT);
    available = (uint32_t)fs->image_size - (uint32_t)dir_offset - NMFS_FMT_DIR_HEADER_SIZE;
    if (count_raw > (available / NMFS_FMT_ENTRY_SIZE)) {
        return NMFS_ERR_BAD_IMAGE;
    }

    if (entry_count != NULL) {
        /* The table-size check above guarantees count_raw fits nmfs_size_t. */
        *entry_count = (nmfs_size_t)count_raw;
    }
    return NMFS_OK;
}

/*
 * Validate a NUL-terminated name stored at "name_offset".
 * Names must be 1..NMFS_NAME_MAX bytes, contain no '/', and be NUL-terminated
 * inside the image. "name" and "length" are optional.
 */
static nmfs_status_t nmfs_name_info(const nmfs_fs_t *fs,
                                    nmfs_size_t name_offset,
                                    const char **name,
                                    nmfs_size_t *length)
{
    uint32_t available;
    uint32_t limit;
    uint32_t i;

    if (name_offset < fs->header_size || name_offset >= fs->image_size) {
        return NMFS_ERR_BAD_IMAGE;
    }

    available = (uint32_t)fs->image_size - (uint32_t)name_offset;
    limit = available;
    if (limit > (NMFS_NAME_MAX + 1u)) {
        limit = NMFS_NAME_MAX + 1u;
    }

    for (i = 0u; i < limit; ++i) {
        uint8_t c = fs->image[name_offset + (nmfs_size_t)i];
        if (c == 0u) {
            if (i == 0u) {
                return NMFS_ERR_BAD_IMAGE;
            }
            if (name != NULL) {
                *name = (const char *)(fs->image + name_offset);
            }
            if (length != NULL) {
                *length = (nmfs_size_t)i;
            }
            return NMFS_OK;
        }
        if (c == (uint8_t)'/') {
            return NMFS_ERR_BAD_IMAGE;
        }
    }

    /* No NUL within the maximum permitted name length. */
    return NMFS_ERR_BAD_IMAGE;
}

/*
 * Read and validate entry "index" of a directory block. The caller must have
 * validated the directory block and ensured index < entry_count.
 */
static nmfs_status_t nmfs_read_entry(const nmfs_fs_t *fs,
                                     nmfs_size_t dir_offset,
                                     nmfs_size_t index,
                                     nmfs_node_t *node,
                                     const char **name,
                                     nmfs_size_t *name_length)
{
    uint32_t entry_offset;
    nmfs_size_t name_offset;
    nmfs_size_t data_offset;
    nmfs_size_t size;
    uint8_t type;
    const char *entry_name;
    nmfs_size_t entry_name_length;
    nmfs_status_t status;

    /* Compute in uint32_t: 16-bit arithmetic could overflow on small targets. */
    entry_offset = (uint32_t)dir_offset + NMFS_FMT_DIR_HEADER_SIZE +
                   (uint32_t)index * NMFS_FMT_ENTRY_SIZE;

    if (fs->image[entry_offset + NMFS_FMT_OFF_ENTRY_RESERVED] != 0u ||
        fs->image[entry_offset + NMFS_FMT_OFF_ENTRY_RESERVED + 1u] != 0u ||
        fs->image[entry_offset + NMFS_FMT_OFF_ENTRY_RESERVED + 2u] != 0u) {
        return NMFS_ERR_BAD_IMAGE;
    }

    type = fs->image[entry_offset + NMFS_FMT_OFF_ENTRY_TYPE];
    if (type != NMFS_FMT_TYPE_FILE && type != NMFS_FMT_TYPE_DIRECTORY) {
        return NMFS_ERR_BAD_IMAGE;
    }

    status = nmfs_load_size(fs->image + entry_offset + NMFS_FMT_OFF_ENTRY_NAME, &name_offset);
    if (status != NMFS_OK) {
        return status;
    }
    status = nmfs_load_size(fs->image + entry_offset + NMFS_FMT_OFF_ENTRY_DATA, &data_offset);
    if (status != NMFS_OK) {
        return status;
    }
    status = nmfs_load_size(fs->image + entry_offset + NMFS_FMT_OFF_ENTRY_SIZE, &size);
    if (status != NMFS_OK) {
        return status;
    }

    status = nmfs_name_info(fs, name_offset, &entry_name, &entry_name_length);
    if (status != NMFS_OK) {
        return status;
    }

    /* "." and ".." are path syntax, never stored entries. */
    if ((entry_name_length == (nmfs_size_t)1u && entry_name[0] == '.') ||
        (entry_name_length == (nmfs_size_t)2u && entry_name[0] == '.' && entry_name[1] == '.')) {
        return NMFS_ERR_BAD_IMAGE;
    }

    if (type == NMFS_FMT_TYPE_DIRECTORY) {
        if (size != 0u) {
            return NMFS_ERR_BAD_IMAGE;
        }
        status = nmfs_dir_info(fs, data_offset, NULL);
        if (status != NMFS_OK) {
            return status;
        }
    } else {
        if (data_offset < fs->header_size || data_offset > fs->image_size) {
            return NMFS_ERR_BAD_IMAGE;
        }
        if (size > (nmfs_size_t)(fs->image_size - data_offset)) {
            return NMFS_ERR_BAD_IMAGE;
        }
    }

    node->data_offset = data_offset;
    node->size = size;
    node->type = type;
    *name = entry_name;
    *name_length = entry_name_length;
    return NMFS_OK;
}

/*
 * Compare a NUL-terminated entry name with a path component of known length.
 * Both are compared as unsigned byte strings, with the NUL terminator sorting
 * before every other byte. Returns <0, 0 or >0.
 */
static int nmfs_name_compare(const char *name, const char *component, size_t component_length)
{
    size_t i = 0u;
    for (;;) {
        unsigned char name_byte = (unsigned char)name[i];
        unsigned char component_byte = (i < component_length) ? (unsigned char)component[i] : 0u;

        if (name_byte != component_byte) {
            return (name_byte < component_byte) ? -1 : 1;
        }
        if (name_byte == 0u) {
            return 0;
        }
        ++i;
    }
}

/*
 * Find a direct child by name. Directory entries are sorted by name, so a
 * binary search is used. Any structural damage encountered on the way is
 * reported as NMFS_ERR_BAD_IMAGE.
 */
static nmfs_status_t nmfs_lookup(const nmfs_fs_t *fs,
                                 nmfs_size_t dir_offset,
                                 const char *component,
                                 size_t component_length,
                                 nmfs_node_t *result)
{
    nmfs_size_t count;
    nmfs_size_t low;
    nmfs_size_t high;
    nmfs_status_t status;

    status = nmfs_dir_info(fs, dir_offset, &count);
    if (status != NMFS_OK) {
        return status;
    }

    low = 0u;
    high = count;
    while (low < high) {
        nmfs_size_t mid = (nmfs_size_t)(low + ((high - low) / 2u));
        nmfs_node_t node = {0u, 0u, 0u};
        const char *name;
        nmfs_size_t name_length;
        int cmp;

        status = nmfs_read_entry(fs, dir_offset, mid, &node, &name, &name_length);
        if (status != NMFS_OK) {
            return status;
        }

        cmp = nmfs_name_compare(name, component, component_length);
        if (cmp < 0) {
            low = (nmfs_size_t)(mid + 1u);
        } else if (cmp > 0) {
            high = mid;
        } else {
            *result = node;
            return NMFS_OK;
        }
    }

    return NMFS_ERR_NOT_FOUND;
}

/* Resolve a path to a node. Relative paths are resolved from the root. */
static nmfs_status_t nmfs_resolve(const nmfs_fs_t *fs, const char *path, nmfs_node_t *result)
{
    nmfs_size_t parent_stack[NMFS_MAX_PATH_DEPTH];
    size_t depth = 0u;
    nmfs_node_t current;
    const char *p;

    if (fs == NULL || path == NULL || result == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    if (fs->image == NULL) {
        return NMFS_ERR_NOT_MOUNTED;
    }
    if (path[0] == '\0') {
        return NMFS_ERR_NOT_FOUND;
    }

    current.data_offset = fs->root_dir_offset;
    current.size = 0u;
    current.type = NMFS_FMT_TYPE_DIRECTORY;
    p = path;

    while (*p != '\0') {
        const char *start;
        size_t length;
        nmfs_status_t status;

        while (*p == '/') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }

        start = p;
        while (*p != '\0' && *p != '/') {
            ++p;
        }
        length = (size_t)(p - start);

        if (length == 1u && start[0] == '.') {
            if (current.type != NMFS_FMT_TYPE_DIRECTORY) {
                return NMFS_ERR_NOT_DIRECTORY;
            }
            continue;
        }

        if (length == 2u && start[0] == '.' && start[1] == '.') {
            if (current.type != NMFS_FMT_TYPE_DIRECTORY) {
                return NMFS_ERR_NOT_DIRECTORY;
            }
            if (depth > 0u) {
                --depth;
                current.data_offset = parent_stack[depth];
                current.size = 0u;
                current.type = NMFS_FMT_TYPE_DIRECTORY;
            }
            continue;
        }

        if (length > (size_t)NMFS_NAME_MAX) {
            return NMFS_ERR_NAME_TOO_LONG;
        }
        if (current.type != NMFS_FMT_TYPE_DIRECTORY) {
            return NMFS_ERR_NOT_DIRECTORY;
        }

        {
            nmfs_node_t next = {0u, 0u, 0u};
            status = nmfs_lookup(fs, current.data_offset, start, length, &next);
            if (status != NMFS_OK) {
                return status;
            }
            if (next.type == NMFS_FMT_TYPE_DIRECTORY) {
                if (depth >= (size_t)NMFS_MAX_PATH_DEPTH) {
                    return NMFS_ERR_PATH_TOO_DEEP;
                }
                parent_stack[depth] = current.data_offset;
                ++depth;
            }
            current = next;
        }
    }

    /* A trailing slash (but not the root itself) requires a directory. */
    if (current.type != NMFS_FMT_TYPE_DIRECTORY) {
        if (p > path && p[-1] == '/') {
            return NMFS_ERR_NOT_DIRECTORY;
        }
    }

    *result = current;
    return NMFS_OK;
}

/* Validate an open file handle against its (possibly unmounted) filesystem. */
static nmfs_status_t nmfs_file_check(const nmfs_file_t *file)
{
    if (file == NULL || file->fs == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    if (file->fs->image == NULL) {
        return NMFS_ERR_NOT_MOUNTED;
    }
    if (file->data_offset < file->fs->header_size || file->data_offset > file->fs->image_size) {
        return NMFS_ERR_BAD_IMAGE;
    }
    if (file->size > (nmfs_size_t)(file->fs->image_size - file->data_offset)) {
        return NMFS_ERR_BAD_IMAGE;
    }
    return NMFS_OK;
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

const char *nmfs_status_string(nmfs_status_t status)
{
    switch (status) {
    case NMFS_OK:
        return "success";
    case NMFS_END_OF_DIRECTORY:
        return "end of directory";
    case NMFS_ERR_INVALID_ARGUMENT:
        return "invalid argument";
    case NMFS_ERR_NOT_MOUNTED:
        return "filesystem is not mounted";
    case NMFS_ERR_BAD_IMAGE:
        return "malformed filesystem image";
    case NMFS_ERR_UNSUPPORTED_VERSION:
        return "unsupported image format version";
    case NMFS_ERR_NOT_FOUND:
        return "path not found";
    case NMFS_ERR_NOT_DIRECTORY:
        return "not a directory";
    case NMFS_ERR_IS_DIRECTORY:
        return "is a directory";
    case NMFS_ERR_NAME_TOO_LONG:
        return "name is too long";
    case NMFS_ERR_PATH_TOO_DEEP:
        return "path is too deep";
    case NMFS_ERR_READ_ONLY:
        return "filesystem is read-only";
    default:
        return "unknown error";
    }
}

/*
 * Finish mounting after the magic, version, header_size and stored image size
 * have been read. "stored_size" is the size declared by the image header.
 */
static nmfs_status_t nmfs_mount_finish(nmfs_fs_t *fs,
                                       const uint8_t *bytes,
                                       uint32_t stored_size,
                                       uint16_t header_size)
{
    nmfs_fs_t candidate;
    nmfs_size_t root_offset;
    nmfs_status_t status;

    if (stored_size < (uint32_t)NMFS_FORMAT_HEADER_SIZE ||
        header_size < (uint16_t)NMFS_FORMAT_HEADER_SIZE ||
        (uint32_t)header_size > stored_size) {
        return NMFS_ERR_BAD_IMAGE;
    }

    status = nmfs_decode_size(stored_size, &candidate.image_size);
    if (status != NMFS_OK) {
        return status;
    }

    if (nmfs_load_u32(bytes + NMFS_FMT_OFF_FLAGS) != 0u ||
        nmfs_load_u32(bytes + NMFS_FMT_OFF_RESERVED) != 0u) {
        return NMFS_ERR_BAD_IMAGE;
    }

    status = nmfs_load_size(bytes + NMFS_FMT_OFF_ROOT_DIR, &root_offset);
    if (status != NMFS_OK) {
        return status;
    }

    candidate.image = bytes;
    candidate.root_dir_offset = root_offset;
    candidate.header_size = (nmfs_size_t)header_size;

    status = nmfs_dir_info(&candidate, root_offset, NULL);
    if (status != NMFS_OK) {
        return status;
    }

    *fs = candidate;
    return NMFS_OK;
}

nmfs_status_t nmfs_fs_mount(nmfs_fs_t *fs, const void *image, size_t image_size)
{
    const uint8_t *bytes;
    uint16_t version;
    uint16_t header_size;
    uint32_t stored_size;

    if (fs == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_fs_clear(fs);

    if (image == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
#if defined(SIZE_MAX) && (SIZE_MAX > NMFS_SIZE_MAX)
    if (image_size > (size_t)NMFS_SIZE_MAX) {
        return NMFS_ERR_BAD_IMAGE;
    }
#endif
    if (image_size < (size_t)NMFS_FORMAT_HEADER_SIZE) {
        return NMFS_ERR_BAD_IMAGE;
    }

    bytes = (const uint8_t *)image;

    if (bytes[NMFS_FMT_OFF_MAGIC] != (uint8_t)'N' ||
        bytes[NMFS_FMT_OFF_MAGIC + 1u] != (uint8_t)'M' ||
        bytes[NMFS_FMT_OFF_MAGIC + 2u] != (uint8_t)'F' ||
        bytes[NMFS_FMT_OFF_MAGIC + 3u] != (uint8_t)'S') {
        return NMFS_ERR_BAD_IMAGE;
    }

    version = nmfs_load_u16(bytes + NMFS_FMT_OFF_VERSION);
    if (version != (uint16_t)NMFS_FORMAT_VERSION) {
        return NMFS_ERR_UNSUPPORTED_VERSION;
    }

    header_size = nmfs_load_u16(bytes + NMFS_FMT_OFF_HEADER_SIZE);
    stored_size = nmfs_load_u32(bytes + NMFS_FMT_OFF_IMAGE_SIZE);
    if (stored_size != (uint32_t)image_size) {
        return NMFS_ERR_BAD_IMAGE;
    }

    return nmfs_mount_finish(fs, bytes, stored_size, header_size);
}

nmfs_status_t nmfs_fs_mount_blob(nmfs_fs_t *fs, const void *image)
{
    const uint8_t *bytes;
    uint16_t version;
    uint16_t header_size;
    uint32_t stored_size;

    if (fs == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_fs_clear(fs);

    if (image == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    /* The caller guarantees that a complete 24-byte header is mapped. */
    bytes = (const uint8_t *)image;

    if (bytes[NMFS_FMT_OFF_MAGIC] != (uint8_t)'N' ||
        bytes[NMFS_FMT_OFF_MAGIC + 1u] != (uint8_t)'M' ||
        bytes[NMFS_FMT_OFF_MAGIC + 2u] != (uint8_t)'F' ||
        bytes[NMFS_FMT_OFF_MAGIC + 3u] != (uint8_t)'S') {
        return NMFS_ERR_BAD_IMAGE;
    }

    version = nmfs_load_u16(bytes + NMFS_FMT_OFF_VERSION);
    if (version != (uint16_t)NMFS_FORMAT_VERSION) {
        return NMFS_ERR_UNSUPPORTED_VERSION;
    }

    header_size = nmfs_load_u16(bytes + NMFS_FMT_OFF_HEADER_SIZE);
    stored_size = nmfs_load_u32(bytes + NMFS_FMT_OFF_IMAGE_SIZE);

    return nmfs_mount_finish(fs, bytes, stored_size, header_size);
}

nmfs_status_t nmfs_fs_unmount(nmfs_fs_t *fs)
{
    if (fs == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_fs_clear(fs);
    return NMFS_OK;
}

nmfs_status_t nmfs_path_stat(const nmfs_fs_t *fs, const char *path, nmfs_stat_t *stat)
{
    nmfs_node_t node;
    nmfs_status_t status;

    if (stat == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    stat->size = 0u;
    stat->type = NMFS_TYPE_FILE;

    status = nmfs_resolve(fs, path, &node);
    if (status != NMFS_OK) {
        return status;
    }

    stat->size = (node.type == NMFS_FMT_TYPE_DIRECTORY) ? (nmfs_size_t)0u : node.size;
    stat->type = (node.type == NMFS_FMT_TYPE_DIRECTORY) ? NMFS_TYPE_DIRECTORY : NMFS_TYPE_FILE;
    return NMFS_OK;
}

nmfs_status_t nmfs_path_data(const nmfs_fs_t *fs, const char *path, const uint8_t **data, nmfs_size_t *size)
{
    nmfs_file_t file;
    nmfs_status_t status;

    if (data == NULL || size == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    *data = NULL;
    *size = 0u;

    status = nmfs_file_open(fs, &file, path, NMFS_O_RDONLY);
    if (status != NMFS_OK) {
        return status;
    }

    *data = fs->image + file.data_offset;
    *size = file.size;
    return NMFS_OK;
}

nmfs_status_t nmfs_file_open(const nmfs_fs_t *fs, nmfs_file_t *file, const char *path, uint32_t flags)
{
    nmfs_node_t node;
    nmfs_status_t status;

    if (file == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_file_clear(file);

    if (fs == NULL || path == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    if (flags != NMFS_O_RDONLY) {
        return NMFS_ERR_READ_ONLY;
    }

    status = nmfs_resolve(fs, path, &node);
    if (status != NMFS_OK) {
        return status;
    }
    if (node.type == NMFS_FMT_TYPE_DIRECTORY) {
        return NMFS_ERR_IS_DIRECTORY;
    }

    file->fs = fs;
    file->data_offset = node.data_offset;
    file->size = node.size;
    file->position = 0u;
    return NMFS_OK;
}

nmfs_status_t nmfs_file_close(nmfs_file_t *file)
{
    if (file == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_file_clear(file);
    return NMFS_OK;
}

nmfs_status_t nmfs_file_read(nmfs_file_t *file, void *buffer, size_t capacity, size_t *bytes_read)
{
    nmfs_size_t remaining;
    nmfs_size_t count;
    nmfs_size_t i;
    const uint8_t *source;
    uint8_t *destination;
    nmfs_status_t status;

    if (bytes_read == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    *bytes_read = 0u;

    status = nmfs_file_check(file);
    if (status != NMFS_OK) {
        return status;
    }
    if (buffer == NULL && capacity != 0u) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    if (capacity == 0u || file->position >= file->size) {
        return NMFS_OK;
    }

    remaining = (nmfs_size_t)(file->size - file->position);
    count = remaining;
    /* The static assertion at the top guarantees size_t >= nmfs_size_t. */
    if (capacity < (size_t)remaining) {
        count = (nmfs_size_t)capacity;
    }

    source = file->fs->image + file->data_offset + file->position;
    destination = (uint8_t *)buffer;
    for (i = 0u; i < count; ++i) {
        destination[i] = source[i];
    }

    file->position = (nmfs_size_t)(file->position + count);
    *bytes_read = (size_t)count;
    return NMFS_OK;
}

nmfs_status_t nmfs_file_seek(nmfs_file_t *file, nmfs_off_t offset, int whence, nmfs_size_t *new_position)
{
    nmfs_off_t base;
    nmfs_off_t room;
    nmfs_off_t target;
    nmfs_status_t status;

    if (new_position == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    status = nmfs_file_check(file);
    if (status != NMFS_OK) {
        return status;
    }

    switch (whence) {
    case NMFS_SEEK_SET:
        base = 0;
        break;
    case NMFS_SEEK_CUR:
        base = (nmfs_off_t)file->position;
        break;
    case NMFS_SEEK_END:
        base = (nmfs_off_t)file->size;
        break;
    default:
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    if (offset > 0) {
        room = (nmfs_off_t)NMFS_SIZE_MAX - base;
        if (offset > room) {
            return NMFS_ERR_INVALID_ARGUMENT;
        }
    } else if (offset < 0) {
        if (offset < -base) {
            return NMFS_ERR_INVALID_ARGUMENT;
        }
    }

    target = base + offset;
    file->position = (nmfs_size_t)target;
    *new_position = file->position;
    return NMFS_OK;
}

nmfs_status_t nmfs_file_tell(const nmfs_file_t *file, nmfs_size_t *position)
{
    nmfs_status_t status;

    if (position == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    status = nmfs_file_check(file);
    if (status != NMFS_OK) {
        return status;
    }

    *position = file->position;
    return NMFS_OK;
}

nmfs_status_t nmfs_file_size(const nmfs_file_t *file, nmfs_size_t *size)
{
    nmfs_status_t status;

    if (size == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    status = nmfs_file_check(file);
    if (status != NMFS_OK) {
        return status;
    }

    *size = file->size;
    return NMFS_OK;
}

nmfs_status_t nmfs_file_data(const nmfs_file_t *file, const uint8_t **data, nmfs_size_t *size)
{
    nmfs_status_t status;

    if (data == NULL || size == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    *data = NULL;
    *size = 0u;

    status = nmfs_file_check(file);
    if (status != NMFS_OK) {
        return status;
    }

    *data = file->fs->image + file->data_offset;
    *size = file->size;
    return NMFS_OK;
}

nmfs_status_t nmfs_dir_open(const nmfs_fs_t *fs, nmfs_dir_t *dir, const char *path)
{
    nmfs_node_t node;
    nmfs_status_t status;

    if (dir == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_dir_clear(dir);

    if (fs == NULL || path == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }

    status = nmfs_resolve(fs, path, &node);
    if (status != NMFS_OK) {
        return status;
    }
    if (node.type != NMFS_FMT_TYPE_DIRECTORY) {
        return NMFS_ERR_NOT_DIRECTORY;
    }

    status = nmfs_dir_info(fs, node.data_offset, NULL);
    if (status != NMFS_OK) {
        return status;
    }

    dir->fs = fs;
    dir->dir_offset = node.data_offset;
    dir->index = 0u;
    return NMFS_OK;
}

nmfs_status_t nmfs_dir_read(nmfs_dir_t *dir, nmfs_dirent_t *entry)
{
    nmfs_size_t count;
    nmfs_node_t node;
    const char *name;
    nmfs_size_t name_length;
    nmfs_status_t status;

    if (dir == NULL || entry == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    if (dir->fs == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    if (dir->fs->image == NULL) {
        return NMFS_ERR_NOT_MOUNTED;
    }

    status = nmfs_dir_info(dir->fs, dir->dir_offset, &count);
    if (status != NMFS_OK) {
        return status;
    }
    if (dir->index >= count) {
        return NMFS_END_OF_DIRECTORY;
    }

    status = nmfs_read_entry(dir->fs, dir->dir_offset, dir->index, &node, &name, &name_length);
    if (status != NMFS_OK) {
        return status;
    }

    entry->name = name;
    entry->size = (node.type == NMFS_FMT_TYPE_DIRECTORY) ? (nmfs_size_t)0u : node.size;
    entry->type = (node.type == NMFS_FMT_TYPE_DIRECTORY) ? NMFS_TYPE_DIRECTORY : NMFS_TYPE_FILE;
    dir->index = (nmfs_size_t)(dir->index + 1u);
    return NMFS_OK;
}

nmfs_status_t nmfs_dir_rewind(nmfs_dir_t *dir)
{
    nmfs_status_t status;

    if (dir == NULL || dir->fs == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    if (dir->fs->image == NULL) {
        return NMFS_ERR_NOT_MOUNTED;
    }

    status = nmfs_dir_info(dir->fs, dir->dir_offset, NULL);
    if (status != NMFS_OK) {
        return status;
    }

    dir->index = 0u;
    return NMFS_OK;
}

nmfs_status_t nmfs_dir_close(nmfs_dir_t *dir)
{
    if (dir == NULL) {
        return NMFS_ERR_INVALID_ARGUMENT;
    }
    nmfs_dir_clear(dir);
    return NMFS_OK;
}
