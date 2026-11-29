#ifndef NOTE_MARKDOWN_H
#define NOTE_MARKDOWN_H

#include <stddef.h>

#define NOTE_MD_MAX (256 * 1024)

enum { NOTE_MD_BOLD = 1, NOTE_MD_ITALIC = 2, NOTE_MD_MONO = 4, NOTE_MD_LINK = 8 };
enum { NOTE_MD_QUOTE = 1, NOTE_MD_CODE = 2, NOTE_MD_RULE = 4 };

typedef struct { unsigned cp; int advance; unsigned style; } note_md_cell;
typedef struct {
    size_t first, count;
    int page, x, y, px, height, decoration;
} note_md_line;
typedef struct {
    note_md_cell *cells;
    note_md_line *lines;
    size_t nlines;
    int pages;
} note_md_doc;

typedef int (*note_md_measure)(unsigned cp, int px, unsigned style, void *ctx);

/* Builds a document for a viewport of width x height. Output is empty on
 * failure and owned by the caller on success. Coordinates are viewport-relative. */
int note_md_layout(note_md_doc *out, const char *source, size_t len, int width, int height,
                   note_md_measure measure, void *ctx);
void note_md_free(note_md_doc *doc);

#endif
