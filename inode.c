// Inode manipulation routines.
//
// The inode table occupies block 1 of the disk. Each inode is 32 bytes,
// fitting 128 inodes per block. The inode bitmap (in block 0, after the
// block bitmap) tracks which inodes are in use.

#include <stdio.h>
#include <string.h>

#include "helpers/bitmap.h"
#include "helpers/blocks.h"
#include "inode.h"

// Print all fields of an inode for debugging.
// Arguments: node - inode to display
void print_inode(inode_t *node) {
    printf("inode{refs=%d, mode=%04o, size=%d, ptrs=[",
           node->refs, node->mode, node->size);
    for (int i = 0; i < INODE_NPTRS; i++) {
        printf("%d", node->ptrs[i]);
        if (i < INODE_NPTRS - 1) printf(", ");
    }
    printf("]}\n");
}

// Get a pointer to inode inum from the inode table in block 1.
// Arguments: inum - inode number, must be in [0, INODE_COUNT)
// Returns: pointer to the inode in the mmap'd disk image
inode_t *get_inode(int inum) {
    inode_t *table = (inode_t *)blocks_get_block(1);
    return &table[inum];
}

// Find the first free inode in the bitmap, mark it used, and initialize it.
// All block pointers are set to -1 (unallocated) and refs is set to 1.
// Returns: the new inode number, or -1 if the inode table is full
int alloc_inode() {
    void *ibm = get_inode_bitmap();

    for (int i = 0; i < INODE_COUNT; i++) {
        if (!bitmap_get(ibm, i)) {
            bitmap_put(ibm, i, 1);

            inode_t *node = get_inode(i);
            memset(node, 0, sizeof(inode_t));
            node->refs = 1;
            for (int j = 0; j < INODE_NPTRS; j++) {
                node->ptrs[j] = -1;
            }

            printf("+ alloc_inode() -> %d\n", i);
            return i;
        }
    }

    return -1; // no free inodes
}

// Free all data blocks belonging to inode inum, then release the inode itself.
// Iterates all block pointers and calls free_block on each allocated one.
// Arguments: inum - inode number to free
void free_inode(int inum) {
    printf("+ free_inode(%d)\n", inum);

    inode_t *node = get_inode(inum);

    // Release every data block this inode holds
    for (int i = 0; i < INODE_NPTRS; i++) {
        if (node->ptrs[i] != -1) {
            free_block(node->ptrs[i]);
            node->ptrs[i] = -1;
        }
    }

    // Zero the inode and mark it free in the bitmap
    memset(node, 0, sizeof(inode_t));
    bitmap_put(get_inode_bitmap(), inum, 0);
}
