/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef MY_SYS_STAT_H
#define MY_SYS_STAT_H
#include <sys/types.h>
/* Teaching ABI: all guests share this 13 x uint64 layout. */
struct stat {
    unsigned long st_dev;
    unsigned long st_ino;
    unsigned long st_mode;
    unsigned long st_nlink;
    unsigned long st_uid;
    unsigned long st_gid;
    unsigned long st_rdev;
    unsigned long st_size;
    unsigned long st_blksize;
    unsigned long st_blocks;
    unsigned long st_atime;
    unsigned long st_mtime;
    unsigned long st_ctime;
};
#define S_IFMT   0170000UL
#define S_IFSOCK 0140000UL
#define S_IFLNK  0120000UL
#define S_IFREG  0100000UL
#define S_IFBLK  0060000UL
#define S_IFDIR  0040000UL
#define S_IFCHR  0020000UL
#define S_IFIFO  0010000UL
#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#endif
