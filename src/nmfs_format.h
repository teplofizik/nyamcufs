/*
 * On-image format constants for NyaMcuFs format version 1.
 *
 * This header is private to the library implementation. The format is
 * documented in docs/format.md. All multi-byte fields are unsigned
 * little-endian integers. Records are byte-packed and may be unaligned.
 */
#ifndef NYAMCUFS_NMFS_FORMAT_H
#define NYAMCUFS_NMFS_FORMAT_H

#define NMFS_FORMAT_VERSION 1u

/* Header: 24 bytes. */
#define NMFS_FORMAT_HEADER_SIZE 24u
#define NMFS_FMT_OFF_MAGIC 0u
#define NMFS_FMT_OFF_VERSION 4u
#define NMFS_FMT_OFF_HEADER_SIZE 6u
#define NMFS_FMT_OFF_IMAGE_SIZE 8u
#define NMFS_FMT_OFF_ROOT_DIR 12u
#define NMFS_FMT_OFF_FLAGS 16u
#define NMFS_FMT_OFF_RESERVED 20u

/* Directory block header: 8 bytes, followed by entry_count 16-byte entries. */
#define NMFS_FMT_DIR_HEADER_SIZE 8u
#define NMFS_FMT_OFF_DIR_COUNT 0u
#define NMFS_FMT_OFF_DIR_RESERVED 4u
#define NMFS_FMT_ENTRY_SIZE 16u

/* Directory entry: 16 bytes. */
#define NMFS_FMT_OFF_ENTRY_NAME 0u
#define NMFS_FMT_OFF_ENTRY_DATA 4u
#define NMFS_FMT_OFF_ENTRY_SIZE 8u
#define NMFS_FMT_OFF_ENTRY_TYPE 12u
#define NMFS_FMT_OFF_ENTRY_RESERVED 13u
#define NMFS_FMT_ENTRY_RESERVED_SIZE 3u

#define NMFS_FMT_TYPE_FILE 1u
#define NMFS_FMT_TYPE_DIRECTORY 2u

#endif /* NYAMCUFS_NMFS_FORMAT_H */
