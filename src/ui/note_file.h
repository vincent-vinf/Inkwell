#ifndef NOTE_FILE_H
#define NOTE_FILE_H

#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

enum { NOTE_FILE_OK, NOTE_FILE_TOO_LARGE, NOTE_FILE_ERROR };

/* cap includes the terminator. Read one extra byte to distinguish a full
 * buffer from a truncated file, even if the file grew since the list scan. */
static int note_read(const char *path, char *buf, size_t cap, size_t *len) {
    *len = 0;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return NOTE_FILE_ERROR;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); return NOTE_FILE_ERROR; }
    if (st.st_size >= (off_t)cap) { close(fd); return NOTE_FILE_TOO_LARGE; }
    FILE *f = fdopen(fd, "r");
    if (!f) { close(fd); return NOTE_FILE_ERROR; }
    size_t n = fread(buf, 1, cap, f);
    int bad = ferror(f);
    if (fclose(f)) bad = 1;
    if (bad) return NOTE_FILE_ERROR;
    if (n == cap) return NOTE_FILE_TOO_LARGE;
    buf[n] = 0;
    *len = n;
    return NOTE_FILE_OK;
}

#endif
