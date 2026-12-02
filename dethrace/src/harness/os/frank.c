/*
 * frank-carma: the OS layer for the RP2350 (from os/null.c). Files
 * are FatFs (case-insensitive) through newlib's stdio and the dirent of
 * src/rp2350/cg_fs.c; the game lives in /carma on the SD card. No signals,
 * no sockets.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "harness/os.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CG_BASEDIR "/carma"

static DIR* directory_iterator;
static char name_buf[256];

void OS_InstallSignalHandler(char* program_name) {
}

void OS_RemoveSignalHandler(void) {
}

char* OS_GetFirstFileInDirectory(char* path) {
    if (directory_iterator != NULL) {
        closedir(directory_iterator);
    }
    directory_iterator = opendir(path);
    if (directory_iterator == NULL) {
        return NULL;
    }
    return OS_GetNextFileInDirectory();
}

// Required: continue directory iteration. If no more files, return NULL
char* OS_GetNextFileInDirectory(void) {
    struct dirent* entry;

    if (directory_iterator == NULL) {
        return NULL;
    }
    while ((entry = readdir(directory_iterator)) != NULL) {
        if (entry->d_type == DT_REG) {
            return entry->d_name;
        }
    }
    closedir(directory_iterator);
    directory_iterator = NULL;
    return NULL;
}

FILE* OS_fopen(const char* pathname, const char* mode) {
    return fopen(pathname, mode);
}

size_t OS_ConsoleReadPassword(char* pBuffer, size_t pBufferLen) {
    pBuffer[0] = '\0';
    return 0;
}

char* OS_Dirname(const char* path) {
    char* slash;

    strncpy(name_buf, path, sizeof(name_buf) - 1);
    name_buf[sizeof(name_buf) - 1] = '\0';
    slash = strrchr(name_buf, '/');
    if (slash == NULL) {
        strcpy(name_buf, ".");
    } else if (slash == name_buf) {
        name_buf[1] = '\0';
    } else {
        *slash = '\0';
    }
    return name_buf;
}

char* OS_Basename(const char* path) {
    const char* slash = strrchr(path, '/');

    strncpy(name_buf, slash ? slash + 1 : path, sizeof(name_buf) - 1);
    name_buf[sizeof(name_buf) - 1] = '\0';
    return name_buf;
}

char* OS_GetWorkingDirectory(char* argv0) {
    return CG_BASEDIR;
}

int OS_GetPrefPath(char* dest, char* name) {
    strcpy(dest, CG_BASEDIR "/");
    return 0;
}

int OS_GetAdapterAddress(char* name, void* pSockaddr_in) {
    return 0;
}

int OS_InitSockets(void) {
    return -1;
}

int OS_GetLastSocketError(void) {
    return 0;
}

void OS_CleanupSockets(void) {
}

int OS_SetSocketNonBlocking(int socket) {
    return -1;
}

int OS_CloseSocket(int socket) {
    return -1;
}
