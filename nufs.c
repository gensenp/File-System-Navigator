#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define FUSE_USE_VERSION 26
#include <fuse.h>

#include "storage.h"

// Check whether path is accessible (i.e., exists in the filesystem).
// Mask is ignored since we do not implement per-user permission checks.
// Returns: 0 if path exists, -ENOENT otherwise
int nufs_access(const char *path, int mask) {
    struct stat st;
    int rv = storage_stat(path, &st);
    printf("access(%s, %04o) -> %d\n", path, mask, rv);
    return rv;
}

// Fill st with metadata for path: mode, size, uid, nlink, and block count.
// This is called by virtually every filesystem tool; returning wrong values
// here will break ls, cat, cp, mv, and other utilities.
// Returns: 0 on success, -ENOENT if path does not exist
int nufs_getattr(const char *path, struct stat *st) {
    int rv = storage_stat(path, st);
    printf("getattr(%s) -> (%d) {mode: %04o, size: %ld}\n",
           path, rv, st->st_mode, st->st_size);
    return rv;
}

// Enumerate the contents of the directory at path.
// Always adds "." (current dir) and ".." (parent); then adds each entry
// returned by storage_list. filler returns 1 if the buffer is full.
// Returns: 0 on success
int nufs_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
                 off_t offset, struct fuse_file_info *fi) {
    struct stat st;

    // Current directory entry
    nufs_getattr(path, &st);
    filler(buf, ".", &st, 0);
    filler(buf, "..", NULL, 0);

    // All named entries in this directory
    slist_t *entries = storage_list(path);
    for (slist_t *cur = entries; cur != NULL; cur = cur->next) {
        filler(buf, cur->data, NULL, 0);
    }
    slist_free(entries);

    printf("readdir(%s) -> 0\n", path);
    return 0;
}

// Create a new regular file or special file at path with the given mode.
// Called when a process opens a file with O_CREAT and the file doesn't exist,
// or when invoking mknod(2) directly.
// Returns: 0 on success, negative error code on failure
int nufs_mknod(const char *path, mode_t mode, dev_t rdev) {
    int rv = storage_mknod(path, mode);
    printf("mknod(%s, %04o) -> %d\n", path, mode, rv);
    return rv;
}

// Create a new directory at path with the given mode.
// Delegates to storage_mknod with the directory type bit set.
// Returns: 0 on success, negative error code on failure
int nufs_mkdir(const char *path, mode_t mode) {
    int rv = storage_mknod(path, mode | 040000);
    printf("mkdir(%s) -> %d\n", path, rv);
    return rv;
}

// Remove the file at path from the filesystem.
// Returns: 0 on success, -ENOENT if not found
int nufs_unlink(const char *path) {
    int rv = storage_unlink(path);
    printf("unlink(%s) -> %d\n", path, rv);
    return rv;
}

// Remove the directory at path (must be empty).
// Returns: 0 on success, -ENOTEMPTY if it still contains entries
int nufs_rmdir(const char *path) {
    int rv = storage_rmdir(path);
    printf("rmdir(%s) -> %d\n", path, rv);
    return rv;
}

// Hard links are not supported by this filesystem.
// Returns: -ENOTSUP always
int nufs_link(const char *from, const char *to) {
    int rv = -ENOTSUP;
    printf("link(%s => %s) -> %d\n", from, to, rv);
    return rv;
}

// Rename or move the entry at from to to.
// Returns: 0 on success, negative error code on failure
int nufs_rename(const char *from, const char *to) {
    int rv = storage_rename(from, to);
    printf("rename(%s => %s) -> %d\n", from, to, rv);
    return rv;
}

// Update file permissions. Accepted but not enforced (always succeeds).
// Returns: 0
int nufs_chmod(const char *path, mode_t mode) {
    int rv = 0;
    printf("chmod(%s, %04o) -> %d\n", path, mode, rv);
    return rv;
}

// Truncate or zero-extend the file at path to exactly size bytes.
// Returns: 0 on success, negative error code on failure
int nufs_truncate(const char *path, off_t size) {
    int rv = storage_truncate(path, size);
    printf("truncate(%s, %ld bytes) -> %d\n", path, size, rv);
    return rv;
}

// Open the file at path. Since FUSE is stateless for our purposes,
// we simply verify that the file exists.
// Returns: 0 if the file exists, -ENOENT otherwise
int nufs_open(const char *path, struct fuse_file_info *fi) {
    struct stat st;
    int rv = storage_stat(path, &st);
    printf("open(%s) -> %d\n", path, rv);
    return rv;
}

// Read up to size bytes from the file at path starting at offset into buf.
// Returns: number of bytes actually read, or negative error code
int nufs_read(const char *path, char *buf, size_t size, off_t offset,
              struct fuse_file_info *fi) {
    int rv = storage_read(path, buf, size, offset);
    printf("read(%s, %ld bytes, @+%ld) -> %d\n", path, size, offset, rv);
    return rv;
}

// Write size bytes from buf into the file at path starting at offset.
// Returns: number of bytes actually written, or negative error code
int nufs_write(const char *path, const char *buf, size_t size, off_t offset,
               struct fuse_file_info *fi) {
    int rv = storage_write(path, buf, size, offset);
    printf("write(%s, %ld bytes, @+%ld) -> %d\n", path, size, offset, rv);
    return rv;
}

// Update access and modification timestamps on the entry at path.
// Returns: 0 on success, negative error code on failure
int nufs_utimens(const char *path, const struct timespec ts[2]) {
    int rv = storage_set_time(path, ts);
    printf("utimens(%s, [%ld, %ld; %ld %ld]) -> %d\n", path,
           ts[0].tv_sec, ts[0].tv_nsec, ts[1].tv_sec, ts[1].tv_nsec, rv);
    return rv;
}

// Extended ioctl operations are not implemented.
// Returns: -1 always
int nufs_ioctl(const char *path, int cmd, void *arg, struct fuse_file_info *fi,
               unsigned int flags, void *data) {
    int rv = -1;
    printf("ioctl(%s, %d, ...) -> %d\n", path, cmd, rv);
    return rv;
}

void nufs_init_ops(struct fuse_operations *ops) {
    memset(ops, 0, sizeof(struct fuse_operations));
    ops->access   = nufs_access;
    ops->getattr  = nufs_getattr;
    ops->readdir  = nufs_readdir;
    ops->mknod    = nufs_mknod;
    ops->mkdir    = nufs_mkdir;
    ops->link     = nufs_link;
    ops->unlink   = nufs_unlink;
    ops->rmdir    = nufs_rmdir;
    ops->rename   = nufs_rename;
    ops->chmod    = nufs_chmod;
    ops->truncate = nufs_truncate;
    ops->open     = nufs_open;
    ops->read     = nufs_read;
    ops->write    = nufs_write;
    ops->utimens  = nufs_utimens;
    ops->ioctl    = nufs_ioctl;
}

struct fuse_operations nufs_ops;

int main(int argc, char *argv[]) {
    assert(argc > 2 && argc < 6);
    storage_init(argv[--argc]);
    nufs_init_ops(&nufs_ops);
    return fuse_main(argc, argv, &nufs_ops, NULL);
}
