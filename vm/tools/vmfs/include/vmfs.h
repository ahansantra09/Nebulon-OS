/*
 * vmfs.h - Nebulon EFI partition FUSE mount tool surface.
 *
 * Presents the image's EFI FAT32 partition as a real directory tree
 * so every file operation (ls, cp, cat, rm, mkdir, mv, df, ...)
 * happens with ordinary shell tools against the mountpoint.
 */

#ifndef NEB_VMFS_TOOL_H
#define NEB_VMFS_TOOL_H

#define VMFS_TOOL_VERSION "1.0.0"

void vmfs_usage(const char *prog);

/* Mount the EFI partition of <image> at <mountpoint> and run the
 * FUSE loop.  Returns only when the filesystem is unmounted again
 * (foreground) - or never, because the process daemonises first and
 * the parent returns 0 once the mount is up (background).
 * debug: log every FUSE operation to stderr (implies foreground). */
int vmfs_cmd_mount(const char *image, const char *mountpoint,
                   int foreground, int debug);

/* Unmount <mountpoint> (fusermount3 -u, falling back to umount(2)). */
int vmfs_cmd_umount(const char *mountpoint);

#endif /* NEB_VMFS_TOOL_H */
