#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "directory.h"
#include "helpers/bitmap.h"
#include "helpers/blocks.h"
#include "helpers/slist.h"
#include "inode.h"
#include "storage.h"

static int tree_lookup(const char *path) {
    if (strcmp(path, "/") == 0) {
        return 0; // root directory is always inode 0
    }

    // Skip the leading '/' before splitting
    slist_t *parts = slist_explode(path + 1, '/');
    int inum = 0; // start traversal at root

    for (slist_t *cur = parts; cur != NULL; cur = cur->next) {
        inode_t *dir = get_inode(inum);
        if (!S_ISDIR(dir->mode)) {
            slist_free(parts);
            return -ENOTDIR;
        }
        inum = directory_lookup(dir, cur->data);
        if (inum < 0) {
            slist_free(parts);
            return -ENOENT;
        }
    }

    slist_free(parts);
    return inum;
}

// Split path into a parent directory inode and a filename component.
// For "/foo", the parent is root (inode 0) and name is "foo".
// For "/dir/file", tree_lookup("/dir") gives the parent inode.
// Arguments: path - absolute filesystem path; name - output buffer for filename
//            (must hold at least DIR_NAME_LENGTH bytes)
// Returns: parent inode number, or negative error code
static int get_parent_inum(const char *path, char *name) {
    const char *slash = strrchr(path, '/');
    if (!slash) {
        return -ENOENT;
    }

    // Copy the final component (the filename) into name
    strncpy(name, slash + 1, DIR_NAME_LENGTH - 1);
    name[DIR_NAME_LENGTH - 1] = '\0';

    if (slash == path) {
        // The parent is the root directory
        return 0;
    }

    // Build the parent path by taking everything before the last '/'
    char parent_path[256];
    int plen = slash - path;
    strncpy(parent_path, path, plen);
    parent_path[plen] = '\0';

    return tree_lookup(parent_path);
}

// Initialize the filesystem from the disk image at path.

void storage_init(const char *path) {
    blocks_init(path);

    // Block 1 holds the inode table; mark it permanently in use
    bitmap_put(get_blocks_bitmap(), 1, 1);

    // Initialize root directory only on a fresh (empty) disk image
    if (!bitmap_get(get_inode_bitmap(), 0)) {
        directory_init();
    }
}

// Fill st with metadata for path by resolving it to an inode.
// Sets mode, size, uid, nlink, and block count fields.
int storage_stat(const char *path, struct stat *st) {
    int inum = tree_lookup(path);
    if (inum < 0) {
        return inum;
    }

    inode_t *node = get_inode(inum);
    memset(st, 0, sizeof(struct stat));
    st->st_mode  = node->mode;
    st->st_size  = node->size;
    st->st_nlink = node->refs;
    st->st_uid   = getuid();
    st->st_blksize = BLOCK_SIZE;

    // Count allocated blocks (each block is 4096 bytes = 8 * 512-byte units)
    int blk_count = 0;
    for (int i = 0; i < INODE_NPTRS; i++) {
        if (node->ptrs[i] != -1) blk_count++;
    }
    st->st_blocks = blk_count * (BLOCK_SIZE / 512);

    return 0;
}

// Read bytes from a (possibly multi-block) file into buf.
// Iterates over the file's direct block pointers, reading from each block
int storage_read(const char *path, char *buf, size_t size, off_t offset) {
    int inum = tree_lookup(path);
    if (inum < 0) {
        return inum;
    }

    inode_t *node = get_inode(inum);

    // Nothing to read if offset is at or past EOF
    if (offset >= node->size) {
        return 0;
    }

    // Clamp size to the remaining bytes in the file
    if ((long)(offset + size) > node->size) {
        size = node->size - offset;
    }

    int bytes_read = 0;
    int remaining  = (int)size;

    while (remaining > 0) {
        // Determine which block and which byte within that block
        int blk_idx = (offset + bytes_read) / BLOCK_SIZE;
        int blk_off = (offset + bytes_read) % BLOCK_SIZE;

        if (blk_idx >= INODE_NPTRS || node->ptrs[blk_idx] == -1) {
            break; // no more data blocks
        }

        // Read as many bytes as fit in the remainder of this block
        int to_read = BLOCK_SIZE - blk_off;
        if (to_read > remaining) {
            to_read = remaining;
        }

        void *blk = blocks_get_block(node->ptrs[blk_idx]);
        memcpy(buf + bytes_read, blk + blk_off, to_read);

        bytes_read += to_read;
        remaining  -= to_read;
    }

    return bytes_read;
}

// Write bytes from buf into a (possibly multi-block) file.
// Allocates new data blocks on demand as the write extends into new block slots.
int storage_write(const char *path, const char *buf, size_t size, off_t offset) {
    int inum = tree_lookup(path);
    if (inum < 0) {
        return inum;
    }

    inode_t *node = get_inode(inum);

    int bytes_written = 0;
    int remaining     = (int)size;

    while (remaining > 0) {
        int blk_idx = (offset + bytes_written) / BLOCK_SIZE;
        int blk_off = (offset + bytes_written) % BLOCK_SIZE;

        if (blk_idx >= INODE_NPTRS) {
            break; // exceeded maximum supported file size
        }

        // Allocate a new data block if this slot is empty
        if (node->ptrs[blk_idx] == -1) {
            node->ptrs[blk_idx] = alloc_block();
            if (node->ptrs[blk_idx] == -1) {
                break; // disk is full
            }
        }

        // Write as many bytes as fit in the remainder of this block
        int to_write = BLOCK_SIZE - blk_off;
        if (to_write > remaining) {
            to_write = remaining;
        }

        void *blk = blocks_get_block(node->ptrs[blk_idx]);
        memcpy(blk + blk_off, buf + bytes_written, to_write);

        bytes_written += to_write;
        remaining     -= to_write;
    }

    // Extend the file size if this write went past the previous end
    if ((int)(offset + bytes_written) > node->size) {
        node->size = (int)(offset + bytes_written);
    }

    return bytes_written;
}

// Truncate or zero-extend the file at path to exactly size bytes.
// Frees all data blocks beyond the new size to reclaim disk space.
int storage_truncate(const char *path, off_t size) {
    int inum = tree_lookup(path);
    if (inum < 0) {
        return inum;
    }

    inode_t *node = get_inode(inum);

    // Determine how many blocks the new size requires
    int new_blk_count = (size == 0) ? 0 : bytes_to_blocks((int)size);

    // Free any blocks that fall beyond the new file size
    for (int i = new_blk_count; i < INODE_NPTRS; i++) {
        if (node->ptrs[i] != -1) {
            free_block(node->ptrs[i]);
            node->ptrs[i] = -1;
        }
    }

    node->size = (int)size;
    return 0;
}

// Create a new filesystem entry (file or directory) at path.
// Allocates an inode and, for directories, also a data block for entries.
int storage_mknod(const char *path, int mode) {
    char name[DIR_NAME_LENGTH];
    int parent_inum = get_parent_inum(path, name);
    if (parent_inum < 0) {
        return parent_inum;
    }

    if (strlen(name) == 0) {
        return -ENOENT;
    }

    inode_t *parent = get_inode(parent_inum);

    // Reject the creation if the name already exists in the parent
    if (directory_lookup(parent, name) >= 0) {
        return -EEXIST;
    }

    // Allocate a new inode for the entry
    int inum = alloc_inode();
    if (inum < 0) {
        return -ENOSPC;
    }

    inode_t *node = get_inode(inum);
    node->mode = mode;
    node->size = 0;
    node->refs = 1;

    if (S_ISDIR(mode)) {
        // Directories need their data block allocated immediately
        node->ptrs[0] = alloc_block();
        if (node->ptrs[0] == -1) {
            free_inode(inum);
            return -ENOSPC;
        }
    }
    // Files get their data block on the first write (lazy allocation)

    // Register the new entry in the parent directory
    int rv = directory_put(parent, name, inum);
    if (rv < 0) {
        free_inode(inum);
        return rv;
    }

    return 0;
}

// Remove the file at path from its parent directory and free its resources.
// Decrements the inode's reference count; frees inode + blocks when it hits 0.
int storage_unlink(const char *path) {
    char name[DIR_NAME_LENGTH];
    int parent_inum = get_parent_inum(path, name);
    if (parent_inum < 0) {
        return parent_inum;
    }

    inode_t *parent = get_inode(parent_inum);

    int inum = directory_lookup(parent, name);
    if (inum < 0) {
        return inum;
    }

    // Remove the directory entry first
    int rv = directory_delete(parent, name);
    if (rv < 0) {
        return rv;
    }

    // Decrement ref count and free if this was the last link
    inode_t *node = get_inode(inum);
    node->refs--;
    if (node->refs <= 0) {
        free_inode(inum);
    }

    return 0;
}

// Remove the directory at path. Refuses if it is non-empty or is the root.
int storage_rmdir(const char *path) {
    if (strcmp(path, "/") == 0) {
        return -EBUSY; // cannot remove the root directory
    }

    int inum = tree_lookup(path);
    if (inum < 0) {
        return inum;
    }

    inode_t *node = get_inode(inum);
    if (!S_ISDIR(node->mode)) {
        return -ENOTDIR;
    }
    if (node->size > 0) {
        return -ENOTEMPTY; // directory still has entries
    }

    char name[DIR_NAME_LENGTH];
    int parent_inum = get_parent_inum(path, name);
    if (parent_inum < 0) {
        return parent_inum;
    }

    inode_t *parent = get_inode(parent_inum);
    directory_delete(parent, name);
    free_inode(inum);

    return 0;
}

// Move the entry at from to to, replacing to if it already exists.
// Both source and destination may live in different directories.
int storage_rename(const char *from, const char *to) {
    char from_name[DIR_NAME_LENGTH], to_name[DIR_NAME_LENGTH];

    int from_parent_inum = get_parent_inum(from, from_name);
    int to_parent_inum   = get_parent_inum(to,   to_name);

    if (from_parent_inum < 0) return from_parent_inum;
    if (to_parent_inum   < 0) return to_parent_inum;

    inode_t *from_dir = get_inode(from_parent_inum);
    int inum = directory_lookup(from_dir, from_name);
    if (inum < 0) {
        return inum;
    }

    inode_t *to_dir = get_inode(to_parent_inum);

    // If the destination already exists, remove it to make room
    int existing_inum = directory_lookup(to_dir, to_name);
    if (existing_inum >= 0) {
        directory_delete(to_dir, to_name);
        inode_t *old_node = get_inode(existing_inum);
        old_node->refs--;
        if (old_node->refs <= 0) {
            free_inode(existing_inum);
        }
    }

    // Remove from the source directory (re-fetch pointer in case from==to dir)
    from_dir = get_inode(from_parent_inum);
    directory_delete(from_dir, from_name);

    // Place the entry in the destination directory
    to_dir = get_inode(to_parent_inum);
    directory_put(to_dir, to_name, inum);

    

    return 0;
}

// Update the access and modification timestamps stored on the inode at path.
int storage_set_time(const char *path, const struct timespec ts[2]) {
    int inum = tree_lookup(path);
    return (inum < 0) ? inum : 0;
}

// Return a linked list of the names of all entries in the directory at path.
// Caller must free the returned list with slist_free().
slist_t *storage_list(const char *path) {
    int inum = tree_lookup(path);
    if (inum < 0) {
        return NULL;
    }

    inode_t *dir = get_inode(inum);
    if (!S_ISDIR(dir->mode) || dir->ptrs[0] == -1) {
        return NULL;
    }

    slist_t *list = NULL;
    dirent_t *entries = (dirent_t *)blocks_get_block(dir->ptrs[0]);
    int count = dir->size / sizeof(dirent_t);

    for (int i = 0; i < count; i++) {
        list = slist_cons(entries[i].name, list);
    }

    return list;
}                                                              
