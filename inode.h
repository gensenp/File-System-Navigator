// Inode definitions and manipulation routines.

#ifndef INODE_H
#define INODE_H

#include "helpers/blocks.h"

// Maximum number of inodes supported by the filesystem
#define INODE_COUNT 128

// Number of direct block pointers per inode
#define INODE_NPTRS 5

// An inode stores all metadata for a file or directory.
// Must be exactly 32 bytes so 128 fit in one 4096-byte block.
//   refs: 4, mode: 4, size: 4, ptrs[5]: 20  => total 32 bytes
typedef struct inode {
    int refs;              // number of directory entries pointing to this inode
    int mode;              // file type and permission bits (e.g., 0100644)
    int size;              // file size in bytes
    int ptrs[INODE_NPTRS]; // direct block pointers; -1 means unallocated
} inode_t;

// Print inode fields to stdout for debugging.
void print_inode(inode_t *node);

// Return a pointer to the inode with the given inode number.
// The inode table is stored in block 1 of the disk image.
inode_t *get_inode(int inum);

// Find a free inode, mark it allocated, and initialize its fields.
// Returns: inode number on success, -1 if no free inodes remain
int alloc_inode();

// Free the inode with the given number and release all its data blocks.
void free_inode(int inum);

#endif