#include "note_markdown.h"
#include "md4c.h"
#include "entity.h"
#include <stdio.h>
#include <stdlib.h>

/* The parser emits spans, not pre-wrapped strings. Measure each character
 * once, then break across span boundaries using the same glyphs we draw. */
typedef struct {
    note_md_doc doc;
    size_t ncells, cellcap, linecap, start;
    int width, height, y, gap, quote, code, heading, depth, hanging;
    int strong, em, mono, link;
    struct { unsigned next; int ordered; } list[32];
    note_md_measure measure;
    void *ctx;
} layout;

static void *grow(void *p, size_t *cap, size_t size) {
    size_t n = *cap ? *cap * 2 : 128;
    void *next = realloc(p, n * size);
    if (next) *cap = n;
    return next;
}

static int font_size(const layout *l) {
    static const int sizes[] = {40, 64, 55, 49, 45, 42, 40};
    return l->code ? 34 : sizes[l->heading];
}

static int append(layout *l, unsigned cp) {
    if (l->ncells == l->cellcap) {
        void *p = grow(l->doc.cells, &l->cellcap, sizeof *l->doc.cells);
        if (!p) return -1;
        l->doc.cells = p;
    }
    unsigned style = ((l->strong || l->heading) ? NOTE_MD_BOLD : 0) |
                     (l->em ? NOTE_MD_ITALIC : 0) | ((l->mono || l->code) ? NOTE_MD_MONO : 0) |
                     (l->link ? NOTE_MD_LINK : 0);
    int adv = cp == '\n' ? 0 : l->measure(cp, font_size(l), style, l->ctx);
    l->doc.cells[l->ncells++] = (note_md_cell){cp, adv, style};
    return 0;
}

static int add_line(layout *l, size_t first, size_t end, int x, int decoration) {
    if (l->doc.nlines == l->linecap) {
        void *p = grow(l->doc.lines, &l->linecap, sizeof *l->doc.lines);
        if (!p) return -1;
        l->doc.lines = p;
    }
    int px = font_size(l), h = decoration & NOTE_MD_RULE ? 24 : px + 14;
    if (l->y && l->y + l->gap + h > l->height) { l->doc.pages++; l->y = 0; }
    if (l->y) l->y += l->gap;
    l->gap = 0;
    l->doc.lines[l->doc.nlines++] = (note_md_line){first, end - first, l->doc.pages - 1, x, l->y, px, h, decoration};
    l->y += h;
    return 0;
}

static int indent(const layout *l) {
    int x = 32 * l->depth + 30 * l->quote;
    return x < l->width / 3 ? x : l->width / 3;
}

static int flush(layout *l, int gap) {
    size_t i = l->start;
    int decor = (l->quote ? NOTE_MD_QUOTE : 0) | (l->code ? NOTE_MD_CODE : 0);
    int base = indent(l) + (l->code ? 14 : 0), x = base;
    while (i < l->ncells) {
        size_t j = i, space = i;
        int w = 0, available = l->width - x - (l->code ? 14 : 0);
        while (j < l->ncells && l->doc.cells[j].cp != '\n') {
            note_md_cell c = l->doc.cells[j];
            if (!l->code && c.cp == ' ') space = j;
            if (j > i && w + c.advance > available) break;
            w += c.advance;
            j++;
        }
        size_t end = j, next = j;
        if (j < l->ncells) {
            if (l->doc.cells[j].cp == '\n') next++;
            else if (space > i) { end = space; next = space + 1; }
        }
        if (add_line(l, i, end, x, decor)) return -1;
        i = next;
        if (!l->code) while (i < l->ncells && l->doc.cells[i].cp == ' ') i++;
        x = base + l->hanging;
    }
    if (l->start != l->ncells && l->gap < gap) l->gap = gap;
    l->start = l->ncells;
    return 0;
}

static int enter_block(MD_BLOCKTYPE t, void *detail, void *ctx) {
    layout *l = ctx;
    switch (t) {
    case MD_BLOCK_H: l->heading = ((MD_BLOCK_H_DETAIL *)detail)->level; break;
    case MD_BLOCK_CODE: if (flush(l, 10)) return -1; l->code = 1; break;
    case MD_BLOCK_QUOTE: if (flush(l, 8)) return -1; l->quote++; break;
    case MD_BLOCK_UL: case MD_BLOCK_OL:
        if (flush(l, 6)) return -1;
        l->hanging = 0;
        if (l->depth < 32) {
            l->list[l->depth].ordered = t == MD_BLOCK_OL;
            l->list[l->depth].next = t == MD_BLOCK_OL ? ((MD_BLOCK_OL_DETAIL *)detail)->start : 0;
        }
        l->depth++;
        break;
    case MD_BLOCK_LI: {
        if (flush(l, 6)) return -1;
        int d = l->depth - 1;
        size_t first = l->ncells;
        if (d >= 0 && d < 32 && l->list[d].ordered) {
            char mark[24];
            snprintf(mark, sizeof mark, "%u. ", l->list[d].next++);
            for (const char *p = mark; *p; p++) if (append(l, *p)) return -1;
        } else if (append(l, 0x2022) || append(l, ' ')) return -1;
        l->hanging = 0;
        for (size_t i = first; i < l->ncells; i++) l->hanging += l->doc.cells[i].advance;
        break;
    }
    case MD_BLOCK_HR:
        if (flush(l, 10) || add_line(l, l->ncells, l->ncells, indent(l), NOTE_MD_RULE)) return -1;
        l->gap = 12;
        break;
    default: break;
    }
    return 0;
}

static int leave_block(MD_BLOCKTYPE t, void *detail, void *ctx) {
    (void)detail;
    layout *l = ctx;
    switch (t) {
    case MD_BLOCK_H: if (flush(l, 16)) return -1; l->heading = 0; break;
    case MD_BLOCK_CODE: if (flush(l, 12)) return -1; l->code = 0; break;
    case MD_BLOCK_QUOTE: if (flush(l, 10)) return -1; l->quote--; break;
    case MD_BLOCK_UL: case MD_BLOCK_OL: if (flush(l, 8)) return -1; l->depth--; break;
    case MD_BLOCK_LI: if (flush(l, 6)) return -1; l->hanging = 0; break;
    case MD_BLOCK_P: case MD_BLOCK_DOC: return flush(l, 12);
    default: break;
    }
    return 0;
}

static int span(MD_SPANTYPE t, layout *l, int delta) {
    switch (t) {
    case MD_SPAN_EM: l->em += delta; break;
    case MD_SPAN_STRONG: l->strong += delta; break;
    case MD_SPAN_CODE: l->mono += delta; break;
    case MD_SPAN_A: l->link += delta; break;
    default: break;
    }
    return 0;
}
static int enter_span(MD_SPANTYPE t, void *detail, void *ctx) { (void)detail; return span(t, ctx, 1); }
static int leave_span(MD_SPANTYPE t, void *detail, void *ctx) { (void)detail; return span(t, ctx, -1); }

static unsigned decode(const unsigned char **p, const unsigned char *end) {
    unsigned c = *(*p)++;
    if (c < 0x80) return c;
    int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
    if (c < 0xc2 || c > 0xf4 || end - *p < n) return 0xfffd;
    unsigned cp = c & (0x7f >> (n + 1));
    for (int i = 0; i < n; i++) {
        unsigned b = (*p)[i];
        if ((b & 0xc0) != 0x80) return 0xfffd;
        cp = (cp << 6) | (b & 63);
    }
    *p += n;
    if (cp < (n == 1 ? 0x80u : n == 2 ? 0x800u : 0x10000u) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) return 0xfffd;
    return cp;
}

static int markdown_text(MD_TEXTTYPE type, const char *s, MD_SIZE n, void *ctx) {
    layout *l = ctx;
    if (type == MD_TEXT_BR) return append(l, '\n');
    if (type == MD_TEXT_SOFTBR) return append(l, ' ');
    if (type == MD_TEXT_NULLCHAR) return append(l, 0xfffd);
    if (type == MD_TEXT_ENTITY) {
        if (n >= 4 && s[1] == '#') {
            unsigned cp = 0;
            int hex = s[2] == 'x' || s[2] == 'X';
            for (unsigned i = 2 + hex; i < n - 1 && cp <= 0x10ffff; i++) {
                unsigned d = s[i] <= '9' ? s[i] - '0' : (s[i] | 32) - 'a' + 10;
                cp = cp * (hex ? 16 : 10) + d;
            }
            return append(l, !cp || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) ? 0xfffd : cp);
        }
        const ENTITY *e = entity_lookup(s, n);
        if (e) return append(l, e->codepoints[0]) || (e->codepoints[1] && append(l, e->codepoints[1]));
    }
    const unsigned char *p = (const unsigned char *)s, *end = p + n;
    while (p < end) {
        unsigned cp = decode(&p, end);
        if (cp == '\t') {
            for (int i = 0; i < (l->code ? 4 : 1); i++) if (append(l, ' ')) return -1;
        } else if (append(l, cp)) return -1;
    }
    return 0;
}

int note_md_layout(note_md_doc *out, const char *source, size_t len, int width, int height,
                   note_md_measure measure, void *ctx) {
    *out = (note_md_doc){0};
    if (len > NOTE_MD_MAX || width <= 0 || height < 78) return -1;
    layout l = {.doc.pages = 1, .width = width, .height = height, .measure = measure, .ctx = ctx};
    const MD_PARSER parser = {.flags = MD_FLAG_NOHTML | MD_FLAG_COLLAPSEWHITESPACE,
        .enter_block = enter_block, .leave_block = leave_block,
        .enter_span = enter_span, .leave_span = leave_span, .text = markdown_text};
    if (md_parse(source, (MD_SIZE)len, &parser, &l)) { note_md_free(&l.doc); return -1; }
    *out = l.doc;
    return 0;
}

void note_md_free(note_md_doc *doc) {
    free(doc->cells);
    free(doc->lines);
    *doc = (note_md_doc){0};
}
