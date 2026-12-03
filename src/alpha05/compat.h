// Daniel DOOM: portability shims for the Doom 0.5 sources (POSIX + MinGW).
#ifndef __COMPAT_H__
#define __COMPAT_H__
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#define strcmpi _stricmp
#else
#include <unistd.h>
#include <strings.h>
#ifndef O_BINARY
#define O_BINARY 0
#endif
#define stricmp strcasecmp
#define _stricmp strcasecmp
#define strcmpi strcasecmp
#define _access access
#define _open open
#define _write write
#define _close close
#define _read read
#define _lseek lseek
#define strnicmp strncasecmp
static inline long filelength(int fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 ? (long) st.st_size : -1;
}
static inline char *strupr(char *s)
{
    char *p;
    for (p = s; *p; ++p)
        if (*p >= 'a' && *p <= 'z') *p -= 32;
    return s;
}
#endif
#endif
