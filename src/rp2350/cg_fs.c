/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * newlib file syscalls on FatFs, read and write: the game keeps its stdio
 * (fopen of DATA/..., OPTIONS.TXT, save games). Paths are FatFs paths,
 * relative ones from the current directory (chdir: the harness changes to
 * /carma, then opens "DATA/GENERAL.TXT").
 *
 * Read-only files over 64 KB get a FatFs fast-seek cluster map: without
 * one each seek back walks the FAT chain.
 * Reads go straight into the caller's buffer, PSRAM included: the SD card
 * driver reads with the CPU (spi_read_blocking, at most a FIFO's worth in
 * flight), no DMA, so a slow PSRAM store cannot lose data.
 *
 * Core 0 only: FatFs is built without locks.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "ff.h" /* its directory type is FFDIR: no clash with <dirent.h> */
#include <dirent.h>
#include "frank/platform.h"
#include "cg_platform.h"
#include "pico/stdio.h"
#include "pico/time.h"

#define FIRST_FD   3
#define MAX_FILES  12 /* the game nests 2 or 3 at most */
#define CLMT_WORDS 32 /* a contiguous file needs 4; fragmented ones get a heap map */

typedef struct {
    FIL fil;
    DWORD clmt[CLMT_WORDS];
    DWORD *big_clmt;
    bool used;
} qfile_t;

/* in PSRAM: SRAM is short, and with FF_FS_TINY these are bookkeeping only
 * (the sectors go through the volume's window, in SRAM) */
static qfile_t files[MAX_FILES] __attribute__((section(".psram_bss")));
static qfile_t *file_of(int fd) {
    int i = fd - FIRST_FD;
    return (i >= 0 && i < MAX_FILES && files[i].used) ? &files[i] : NULL;
}

static int fr_errno(FRESULT fr) {
    switch (fr) {
    case FR_OK: return 0;
    case FR_NO_FILE:
    case FR_NO_PATH:
    case FR_INVALID_NAME: return ENOENT;
    case FR_DENIED:
    case FR_WRITE_PROTECTED: return EACCES;
    case FR_EXIST: return EEXIST;
    case FR_TOO_MANY_OPEN_FILES: return EMFILE;
    case FR_NOT_ENOUGH_CORE: return ENOMEM;
    default: return EIO;
    }
}

/* Fast seek for a file opened read-only; harmless if it fails. */
static void map_clusters(qfile_t *f) {
    f->clmt[0] = CLMT_WORDS;
    f->fil.cltbl = f->clmt;
    FRESULT fr = f_lseek(&f->fil, CREATE_LINKMAP);
    if (fr == FR_NOT_ENOUGH_CORE) {
        DWORD need = f->clmt[0];
        f->big_clmt = malloc(need * sizeof(DWORD));
        if (f->big_clmt) {
            f->big_clmt[0] = need;
            f->fil.cltbl = f->big_clmt;
            fr = f_lseek(&f->fil, CREATE_LINKMAP);
        }
    }
    if (fr != FR_OK) {
        f->fil.cltbl = NULL;
        free(f->big_clmt);
        f->big_clmt = NULL;
    }
}

int _open(const char *fn, int oflag, ...) {
    int i;
    for (i = 0; i < MAX_FILES && files[i].used; i++)
        ;
    if (i == MAX_FILES) {
        errno = EMFILE;
        return -1;
    }
    qfile_t *f = &files[i];
    BYTE mode;
    switch (oflag & O_ACCMODE) {
    case O_RDONLY: mode = FA_READ; break;
    case O_WRONLY: mode = FA_WRITE; break;
    default: mode = FA_READ | FA_WRITE; break;
    }
    if (oflag & O_CREAT) {
        if (oflag & O_EXCL) mode |= FA_CREATE_NEW;
        else if (oflag & O_TRUNC) mode |= FA_CREATE_ALWAYS;
        else mode |= FA_OPEN_ALWAYS;
    } else if (oflag & O_TRUNC) {
        mode |= FA_CREATE_ALWAYS;
    }
    if (oflag & O_APPEND) mode |= FA_OPEN_APPEND;

    memset(f, 0, sizeof(*f));
    FRESULT fr = f_open(&f->fil, fn, mode);
    if (fr != FR_OK) {
        /* the game probes for files it may not have: verbose only (~VERB~) */
        static int reported;
        if (frank_verbose || reported++ < 6) printf("open %s (mode %u): FatFs error %d\n", fn, mode, (int)fr);
        errno = fr_errno(fr);
        return -1;
    }
    f->used = true;
    if (mode == FA_READ && f_size(&f->fil) > 64 * 1024) map_clusters(f);
    return FIRST_FD + i;
}

int _close(int fd) {
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    FRESULT fr = f_close(&f->fil);
    free(f->big_clmt);
    f->big_clmt = NULL;
    f->used = false;
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int _read(int fd, char *buf, int len) {
    if (fd == 0) return stdio_get_until(buf, len, at_the_end_of_time);
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    frank_watchdog_feed(); /* a track's load reads for seconds without a frame */
    cg_music_service();    /* and the music plays on meanwhile */
    UINT got = 0;
    FRESULT fr = f_read(&f->fil, buf, (UINT)len, &got);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return (int)got;
}

int _write(int fd, char *buf, int len) {
    if (fd == 1 || fd == 2) {
        stdio_put_string(buf, len, false, true);
        return len;
    }
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    UINT put = 0;
    FRESULT fr = f_write(&f->fil, buf, (UINT)len, &put);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return (int)put;
}

off_t _lseek(int fd, off_t off, int whence) {
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (int64_t)f_tell(&f->fil) : (int64_t)f_size(&f->fil);
    int64_t p = base + off;
    if (p < 0) {
        errno = EINVAL;
        return -1;
    }
    /* a fast-seek map cannot extend the file: seeking past the end of a
     * read-only file only has to fail the next read, as it does */
    if (f->fil.cltbl && p > (int64_t)f_size(&f->fil)) p = (int64_t)f_size(&f->fil);
    FRESULT fr = f_lseek(&f->fil, (FSIZE_t)p);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return (off_t)p;
}

int _fstat(int fd, struct stat *st) {
    memset(st, 0, sizeof(*st));
    if (fd < FIRST_FD) {
        st->st_mode = S_IFCHR;
        return 0;
    }
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    st->st_mode = S_IFREG;
    st->st_size = (off_t)f_size(&f->fil);
    st->st_blksize = 512;
    return 0;
}

int _isatty(int fd) {
    return fd >= 0 && fd < FIRST_FD;
}

int _stat(const char *path, struct stat *st) {
    FILINFO fi;
    memset(st, 0, sizeof(*st));
    FRESULT fr = f_stat(path, &fi);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    st->st_mode = (fi.fattrib & AM_DIR) ? S_IFDIR : S_IFREG;
    st->st_size = (off_t)fi.fsize;
    return 0;
}

int stat(const char *path, struct stat *st) {
    return _stat(path, st);
}

int _unlink(const char *path) {
    FRESULT fr = f_unlink(path);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int _rename(const char *from, const char *to) {
    f_unlink(to); /* POSIX rename replaces the target, FatFs does not */
    FRESULT fr = f_rename(from, to);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int rename(const char *from, const char *to) {
    return _rename(from, to);
}

int remove(const char *path) {
    return _unlink(path);
}

int unlink(const char *path) {
    return _unlink(path);
}

int mkdir(const char *path, mode_t mode) {
    (void)mode;
    FRESULT fr = f_mkdir(path);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

/* ---- directories (OS_GetFirstFileInDirectory: LoadInRegisteeDir) ---- */

struct cg_dir {
    FFDIR dir;
    struct dirent ent;
};

DIR *opendir(const char *path) {
    struct cg_dir *d = malloc(sizeof(*d));
    if (!d) {
        errno = ENOMEM;
        return NULL;
    }
    FRESULT fr = f_opendir(&d->dir, path);
    if (fr != FR_OK) {
        free(d);
        errno = fr_errno(fr);
        return NULL;
    }
    return d;
}

struct dirent *readdir(DIR *d) {
    FILINFO fi;
    if (f_readdir(&d->dir, &fi) != FR_OK || !fi.fname[0]) return NULL;
    d->ent.d_type = (fi.fattrib & AM_DIR) ? DT_DIR : DT_REG;
    strncpy(d->ent.d_name, fi.fname, sizeof(d->ent.d_name) - 1);
    d->ent.d_name[sizeof(d->ent.d_name) - 1] = 0;
    return &d->ent;
}

int closedir(DIR *d) {
    f_closedir(&d->dir);
    free(d);
    return 0;
}

/* ---- the working directory (FatFs keeps it: FF_FS_RPATH 2) ---- */

/* The directory is kept here, not asked of FatFs: f_getcwd cannot walk an
 * exFAT volume (no ".." entries) and answers "0:/", the root, whatever the
 * directory is; the game's data path came out as "0://DATA" and GENERAL.TXT
 * was not found on an exFAT card (the README promises FAT32 or exFAT). */
static char cwd[256] = "/";

int chdir(const char *path) {
    FRESULT fr = f_chdir(path);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    char next[256];
    if (path[0] == '/') {
        snprintf(next, sizeof(next), "%s", path);
    } else if (!strcmp(cwd, "/")) {
        snprintf(next, sizeof(next), "/%s", path);
    } else {
        snprintf(next, sizeof(next), "%s/%s", cwd, path);
    }
    size_t n = strlen(next);
    while (n > 1 && next[n - 1] == '/') next[--n] = '\0';
    memcpy(cwd, next, n + 1);
    return 0;
}

char *getcwd(char *buf, size_t size) {
    static char own[256];
    if (!buf) {
        buf = own;
        size = sizeof(own);
    }
    if (strlen(cwd) + 1 > size) {
        errno = ERANGE;
        return NULL;
    }
    strcpy(buf, cwd);
    return buf;
}

int access(const char *path, int mode) {
    (void)mode;
    FILINFO fi;
    FRESULT fr = f_stat(path, &fi);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}
