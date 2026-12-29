#include "files.h"
#include "../platform/platform.h"
#include <string.h>

static void capitals(char *s)
{
    for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 32;
}

static void backslashes(char *s)
{
    for (; *s; s++) if (*s == '/') *s = '\\';
}

static FILE *open_as(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) setvbuf(f, NULL, _IONBF, 0);
    return f;
}

FILE *file_open(const char *path)
{
    char p[CF5_PATH_MAX], *name, *folder;
    size_t n = strlen(path);
    FILE *f;
    if (n > sizeof p - 4) return NULL;
    memcpy(p, path, n + 1);
    name = strchr(p, ':');  /* behind the device's name */
    name = name ? name + 1 : p;

    if (strncmp(p, "cdrom", 5) == 0) {
        /* cdrom0:\RSC3\COM.RSC;1 : the console's driver sees only the first sector of a folder, some 40 files, so
         * tools/mkgame.py spreads them over eight folders, by the sum of the name's letters */
        unsigned sum = 0;
        char *file;
        capitals(name);
        backslashes(name);
        file = strrchr(name, '\\');
        if (!file || file == name) return NULL;
        for (char *q = file + 1; *q; q++) sum += (unsigned char)*q;
        memmove(file + 1, file, strlen(file) + 1);
        *file = (char)('0' + sum % 8);
        memcpy(p + n + 1, ";1", 3);
        return open_as(p);
    }
    if (strncmp(p, "smb", 3) == 0) backslashes(name);
    if ((f = open_as(p)) != NULL) return f;

    /* the file's name in capitals, then its folder's too */
    folder = name;
    for (char *q = name; *q; q++) if ((*q == '/' || *q == '\\') && q[1]) { folder = name; name = q + 1; }
    capitals(name);
    if ((f = open_as(p)) != NULL) return f;
    capitals(folder);
    return open_as(p);
}
