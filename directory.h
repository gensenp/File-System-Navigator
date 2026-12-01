// Directory entry definitions and manipulation routines.
//
// Each directory stores its entries in a single 4096-byte data block.
// A dirent_t is 32 bytes, so one block holds 128 entries.
//
// The root directory lives at inode 0.

#ifndef DIRECTORY_H
#define DIRECTORY_H

#include "helpers/blocks.h"
#include "helpers/slist.h"
#include "inode.h"

// Maximum filename length including the null terminator.
#define DIR_NAME_LENGTH 24

// A single directory entry: name + inode number, exactly 32 bytes.
//   name[24]: 24 bytes, inum: 4 bytes, _pad: 4 bytes => 32 bytes total
typedef struct dirent {
    char name[DIR_NAME_LENGTH]; // null-terminated filename
    int inum;                   // inode number of this entry
    int _pad;                   // padding to reach 32 bytes
} dirent_t;

// Initialize the root directory (inode 0) on a fresh disk image.
void directory_init();

// Search directory di for an entry named name.
// Returns: inode number of the entry, or -ENOENT if not found
int directory_lookup(inode_t *di, const char *name);

// Append a new entry (name -> inum) to directory di.
// Returns: 0 on success, -ENOSPC if the directory block is full
int directory_put(inode_t *di, const char *name, int inum);

// Remove the entry named name from directory di.
// Returns: 0 on success, -ENOENT if name is not found
int directory_delete(inode_t *di, const char *name);

// Print all entries in directory di to stdout for debugging.
void print_directory(inode_t *di);

#endif