// Directory manipulation routines.

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "directory.h"
#include "helpers/bitmap.h"
#include "helpers/blocks.h"
#include "inode.h"

// Initialize the root directory at inode 0 on a fresh disk.
// Marks inode 0 as allocated in the inode bitmap, sets its mode to 0755,
// and allocates its data block.
void directory_init() {
    bitmap_put(get_inode_bitmap(), 0, 1);

    inode_t *root = get_inode(0);
    memset(root, 0, sizeof(inode_t));
    root->refs = 1;
    root->mode = 040755;
    root->size = 0;

    for (int i = 0; i < INODE_NPTRS; i++) {
        root->ptrs[i] = -1;
    }

    root->ptrs[0] = alloc_block();
    assert(root->ptrs[0] != -1);
}

// Linear scan of the directory's entry block for an entry matching name.
// Returns: inode number on success, -ENOENT if not found
int directory_lookup(inode_t *di, const char *name) {
    assert(di->ptrs[0] != -1);

    dirent_t *entries = (dirent_t *)blocks_get_block(di->ptrs[0]);
    int count = di->size / sizeof(dirent_t);

    for (int i = 0; i < count; i++) {
        if (strncmp(entries[i].name, name, DIR_NAME_LENGTH) == 0) {
            return entries[i].inum;
        }
    }

    return -ENOENT;
}

// Append a new (name, inum) entry to the directory's entry block.
// Returns: 0 on success, -ENOSPC if 128-entry limit is reached
int directory_put(inode_t *di, const char *name, int inum) {
    int max_entries = BLOCK_SIZE / sizeof(dirent_t);
    int count = di->size / sizeof(dirent_t);

    if (count >= max_entries) {
        return -ENOSPC;
    }

    dirent_t *entries = (dirent_t *)blocks_get_block(di->ptrs[0]);

    strncpy(entries[count].name, name, DIR_NAME_LENGTH - 1);
    entries[count].name[DIR_NAME_LENGTH - 1] = '\0';
    entries[count].inum = inum;
    entries[count]._pad = 0;

    di->size += sizeof(dirent_t);
    return 0;
}

// Remove the entry named name by swapping it with the last entry.
// Returns: 0 on success, -ENOENT if name is not found
int directory_delete(inode_t *di, const char *name) {
    assert(di->ptrs[0] != -1);

    dirent_t *entries = (dirent_t *)blocks_get_block(di->ptrs[0]);
    int count = di->size / sizeof(dirent_t);

    for (int i = 0; i < count; i++) {
        if (strncmp(entries[i].name, name, DIR_NAME_LENGTH) == 0) {
            entries[i] = entries[count - 1];
            memset(&entries[count - 1], 0, sizeof(dirent_t));
            di->size -= sizeof(dirent_t);
            return 0;
        }
    }

    return -ENOENT;
}

// Print all entries in directory di for debugging purposes.
void print_directory(inode_t *di) {
    if (di->ptrs[0] == -1) {
        printf("(empty directory, no data block)\n");
        return;
    }

    dirent_t *entries = (dirent_t *)blocks_get_block(di->ptrs[0]);
    int count = di->size / sizeof(dirent_t);

    printf("directory: %d entries\n", count);
    for (int i = 0; i < count; i++) {
        printf("  [%d] '%s' -> inum %d\n", i, entries[i].name, entries[i].inum);
    }
}