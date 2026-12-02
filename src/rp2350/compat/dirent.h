/*
 * frank-carma — a minimal <dirent.h> over FatFs (newlib has none on bare
 * metal); implemented in src/rp2350/cg_fs.c.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CG_COMPAT_DIRENT_H
#define CG_COMPAT_DIRENT_H

#define DT_UNKNOWN 0
#define DT_DIR     4
#define DT_REG     8

struct dirent {
    unsigned char d_type;
    char d_name[256];
};

typedef struct cg_dir DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);

#endif
