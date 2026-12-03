#include "note_markdown.h"
#include "md4c.h"
#include "entity.h"
#include <stdio.h>
#include <stdlib.h>

enum { TABLE_COLS = 128, TABLE_MIN_WIDTH = 112, TABLE_COMPACT = 48, TABLE_PAD = 10, TABLE_PX = 34, TABLE_LINE = 48 };
typedef struct { size_t first, end; MD_ALIGN align; } table_cell;
typedef struct { size_t first, end; int column; } table_value;
typedef struct {
    int columns, band, left, width, column, in_cell, head, head_placed, head_height;
    int preferred[TABLE_COLS], widths[TABLE_COLS];
    table_cell header[TABLE_COLS], row[TABLE_COLS];
    /* Retain only nonempty cells and one end marker per row. MD4C pads
     * short input rows with empty cells, which can easily dominate memory. */
    table_value *values;
    size_t nvalues, valcap;
} table_layout;

/* The parser emits spans, not pre-wrapped strings. Measure each character
 * once, then break across span boundaries using the same glyphs we draw. */
typedef struct {
    note_md_doc doc;
    size_t ncells, cellcap, linecap, start;
    int width, height, y, gap, quote, code, heading, depth, hanging;
    int strong, em, mono, link;
    struct { unsigned next; int ordered; } list[32];
    table_layout table;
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
    return l->table.in_cell ? TABLE_PX : l->code ? 34 : sizes[l->heading];
}

static int append(layout *l, unsigned cp) {
    if (l->ncells == l->cellcap) {
        void *p = grow(l->doc.cells, &l->cellcap, sizeof *l->doc.cells);
        if (!p) return -1;
        l->doc.cells = p;
    }
    unsigned style = ((l->strong || l->heading || l->table.head) ? NOTE_MD_BOLD : 0) |
                     (l->em ? NOTE_MD_ITALIC : 0) | ((l->mono || l->code) ? NOTE_MD_MONO : 0) |
                     (l->link ? NOTE_MD_LINK : 0);
    int adv = cp == '\n' ? 0 : l->measure(cp, font_size(l), style, l->ctx);
    l->doc.cells[l->ncells++] = (note_md_cell){cp, adv, style};
    return 0;
}

static int record_line(layout *l, note_md_line line) {
    if (l->doc.nlines == l->linecap) {
        void *p = grow(l->doc.lines, &l->linecap, sizeof *l->doc.lines);
        if (!p) return -1;
        l->doc.lines = p;
    }
    line.page = l->doc.pages - 1;
    line.y = l->y;
    l->doc.lines[l->doc.nlines++] = line;
    return 0;
}

static void next_page(layout *l) { l->doc.pages++; l->y = 0; }

static int add_line(layout *l, size_t first, size_t end, int x, int decoration) {
    int px = font_size(l), h = decoration & NOTE_MD_RULE ? 24 : px + 14;
    if (l->y && l->y + l->gap + h > l->height) next_page(l);
    if (l->y) l->y += l->gap;
    l->gap = 0;
    if (record_line(l, (note_md_line){.first = first, .count = end - first, .x = x,
                                  .px = px, .height = h, .decoration = decoration})) return -1;
    l->y += h;
    return 0;
}

static int indent(const layout *l) {
    int x = 32 * l->depth + 30 * l->quote;
    return x < l->width / 3 ? x : l->width / 3;
}

typedef struct { size_t end, next; int width; } wrapped;

static int east_asian_letter(unsigned cp) {
    return (cp >= 0x3041 && cp <= 0x30ff) || (cp >= 0x3400 && cp <= 0x9fff) ||
           (cp >= 0xac00 && cp <= 0xd7a3) || (cp >= 0xf900 && cp <= 0xfaff) ||
           (cp >= 0x20000 && cp <= 0x323af) || cp == 0x3005 || cp == 0x3007;
}

static int closing_punctuation(unsigned cp) {
    switch (cp) {
    case ')': case ']': case '}': case ',': case '.': case ':': case ';': case '!': case '?':
    case 0x2019: case 0x201d: case 0x3001: case 0x3002: case 0x3009: case 0x300b:
    case 0x300d: case 0x300f: case 0x3011: case 0xff01: case 0xff09: case 0xff0c:
    case 0xff1a: case 0xff1b: case 0xff1f: case 0xff3d: case 0xff5d:
        return 1;
    default: return 0;
    }
}

static int opening_punctuation(unsigned cp) {
    switch (cp) {
    case '(': case '[': case '{': case 0x2018: case 0x201c: case 0x3008: case 0x300a:
    case 0x300c: case 0x300e: case 0x3010: case 0xff08: case 0xff3b: case 0xff5b:
        return 1;
    default: return 0;
    }
}

/* Break after a Chinese sentence mark, not before it. This also gives a
 * wrapped URL a clean starting point instead of splitting the preceding
 * Chinese word at the only Han boundary before the URL. ASCII dots are
 * excluded so a URL does not become a chain of one-character lines. */
static int sentence_punctuation(unsigned cp) {
    switch (cp) {
    case 0x2026: case 0x3001: case 0x3002: case 0xff01: case 0xff0c:
    case 0xff1a: case 0xff1b: case 0xff1f:
        return 1;
    default: return 0;
    }
}

static wrapped wrap_line(const note_md_cell *cells, size_t first, size_t limit, int available, int code) {
    size_t j = first;
    int w = 0;
    wrapped brk = {first, first, 0};
    while (j < limit && cells[j].cp != '\n') {
        note_md_cell c = cells[j];
        if (!code && j > first && cells[j - 1].cp != ' ') {
            unsigned prev = cells[j - 1].cp;
            if (c.cp == ' ') {
                size_t next = j + 1;
                while (next < limit && cells[next].cp == ' ') next++;
                if (!opening_punctuation(prev) && (next == limit || !closing_punctuation(cells[next].cp)))
                    brk = (wrapped){j, next, w};
            } else if (!opening_punctuation(prev) && !closing_punctuation(c.cp) &&
                       (east_asian_letter(prev) || east_asian_letter(c.cp))) {
                /* Prefer the last fitting Han boundary over an earlier
                 * space; boundaries inside a Latin word are not preferred. */
                brk = (wrapped){j, j, w};
            } else if (sentence_punctuation(prev) && !opening_punctuation(c.cp) &&
                       !closing_punctuation(c.cp)) {
                brk = (wrapped){j, j, w};
            }
        }
        if (j > first && w + c.advance > available) break;
        w += c.advance;
        j++;
    }
    wrapped line = {j, j, w};
    if (j < limit) {
        if (cells[j].cp == '\n') line.next++;
        else if (brk.end > first) line = brk;
        else if (!code) {
            /* An overlong unbroken token must wrap. Avoid stranding a
             * bracket or closing mark even on this emergency path. */
            while (line.end > first + 1 && (closing_punctuation(cells[line.end].cp) ||
                   opening_punctuation(cells[line.end - 1].cp))) {
                line.next = --line.end;
                line.width -= cells[line.end].advance;
            }
        }
    }
    if (!code) while (line.next < limit && cells[line.next].cp == ' ') line.next++;
    return line;
}

static int flush(layout *l, int gap) {
    size_t i = l->start;
    int decor = (l->quote ? NOTE_MD_QUOTE : 0) | (l->code ? NOTE_MD_CODE : 0);
    int base = indent(l) + (l->code ? 14 : 0), x = base;
    while (i < l->ncells) {
        wrapped line = wrap_line(l->doc.cells, i, l->ncells, l->width - x - (l->code ? 14 : 0), l->code);
        if (add_line(l, i, line.end, x, decor)) return -1;
        i = line.next;
        x = base + l->hanging;
    }
    if (l->start != l->ncells && l->gap < gap) l->gap = gap;
    l->start = l->ncells;
    return 0;
}

static int band_columns(const table_layout *t, int first) {
    return t->columns - first < t->band ? t->columns - first : t->band;
}

static int cell_pad(int width) { return width < 10 * TABLE_PAD ? width / 10 : TABLE_PAD; }

static void size_columns(table_layout *t) {
    for (int first = 0; first < t->columns; first += t->band) {
        int n = band_columns(t, first), remaining = t->width;
        if (n == 1) { t->widths[first] = remaining; continue; }
        /* Give each column up to a readable base width, but never more
         * than its content needs. Share the rest among columns that wrap. */
        for (int i = first; i < first + n; i++) {
            int want = t->preferred[i];
            t->widths[i] = want < TABLE_MIN_WIDTH ? want : TABLE_MIN_WIDTH;
            remaining -= t->widths[i];
        }
        while (remaining > 0) {
            int active = 0;
            for (int i = first; i < first + n; i++) active += t->widths[i] < t->preferred[i];
            if (!active) break; /* Small tables need not fill the viewport. */
            int share = remaining / active;
            if (!share) share = 1;
            for (int i = first; i < first + n && remaining > 0; i++) {
                int need = t->preferred[i] - t->widths[i];
                int add = need < share ? need : share;
                if (add > remaining) add = remaining;
                t->widths[i] += add;
                remaining -= add;
            }
        }
    }
}

static int push_table_value(table_layout *t, table_value value) {
    if (t->nvalues == t->valcap) {
        void *p = grow(t->values, &t->valcap, sizeof *t->values);
        if (!p) return -1;
        t->values = p;
    }
    t->values[t->nvalues++] = value;
    return 0;
}

static int finish_table_cell(layout *l) {
    table_layout *t = &l->table;
    int col = t->column++;
    table_cell *cell = &t->row[col];
    cell->end = l->ncells;
    t->in_cell = 0;
    int pad = 2 * cell_pad(t->width), w = pad;
    for (size_t i = cell->first; i < cell->end; i++) {
        note_md_cell c = l->doc.cells[i];
        if (c.cp == '\n') w = pad;
        else if (c.advance >= t->width - w) w = t->width;
        else w += c.advance;
        if (w > t->preferred[col]) t->preferred[col] = w;
        if (t->preferred[col] == t->width) break;
    }
    if (!t->head && cell->first != cell->end)
        return push_table_value(t, (table_value){cell->first, cell->end, col});
    return 0;
}

/* Fold wide tables into bands instead of making text tiny or clipping columns.
 * Avoid drawing bands consisting only of trailing empty cells in body rows. */
static int row_columns(const table_layout *t, const table_cell *row, int head) {
    int n = t->columns;
    if (!head) while (n > t->band && row[n - 1].first == row[n - 1].end) n--;
    return n;
}

static int band_height(const layout *l, const table_cell *row, int first, int n, int *counts) {
    int lines = 1;
    for (int i = first; i < first + n; i++) {
        int width = l->table.widths[i], count = 0;
        for (size_t p = row[i].first; p < row[i].end; count++)
            p = wrap_line(l->doc.cells, p, row[i].end, width - 2 * cell_pad(width), 0).next;
        if (counts) counts[i - first] = count;
        if (count > lines) lines = count;
    }
    return lines;
}

static int row_height(const layout *l, const table_cell *row, int head) {
    int h = 0;
    for (int first = 0; first < row_columns(&l->table, row, head); first += l->table.band)
        h += TABLE_LINE * band_height(l, row, first, band_columns(&l->table, first), NULL);
    return h;
}

static int emit_table_row(layout *l, const table_cell *row, int head);

static int repeat_header_height(const layout *l) {
    /* Leave most of continuation pages for the data, not a very tall header. */
    return l->table.head_height <= l->height / 2 ? l->table.head_height : 0;
}

static int table_next_page(layout *l, int head) {
    next_page(l);
    if (!head && repeat_header_height(l))
        return emit_table_row(l, l->table.header, 1);
    return 0;
}

static int emit_table_row(layout *l, const table_cell *row, int head) {
    const table_layout *t = &l->table;
    int cols = row_columns(t, row, head);
    for (int first = 0; first < cols; first += t->band) {
        int n = band_columns(t, first), counts[TABLE_COLS];
        int lines = band_height(l, row, first, n, counts);
        size_t pos[TABLE_COLS];
        for (int i = 0; i < n; i++) pos[i] = row[first + i].first;
        while (lines > 0) {
            if (l->y + TABLE_LINE > l->height && table_next_page(l, head)) return -1;
            int fragment = (l->height - l->y) / TABLE_LINE;
            if (fragment > lines) fragment = lines;
            /* Center shorter content within the current page's portion of
             * the row. Keep an exact half-line offset for even-height rows. */
            int dy[TABLE_COLS];
            for (int i = 0; i < n; i++)
                dy[i] = counts[i] < fragment ? (fragment - counts[i]) * (TABLE_LINE / 2) : 0;
            for (int strip = 0; strip < fragment; strip++, l->y += TABLE_LINE) {
                int decor = NOTE_MD_TABLE | (head ? NOTE_MD_TABLE_HEAD : 0);
                if (strip == 0) decor |= NOTE_MD_TABLE_TOP;
                if (strip + 1 == fragment) decor |= NOTE_MD_TABLE_BOTTOM;
                for (int i = 0, bx = t->left; i < n; i++) {
                    int w = t->widths[first + i];
                    int pad = cell_pad(w), x = bx + pad, available = w - 2 * pad;
                    table_cell cell = row[first + i];
                    wrapped line = {pos[i], pos[i], 0};
                    int offset = 0;
                    if (counts[i] && strip >= dy[i] / TABLE_LINE) {
                        line = wrap_line(l->doc.cells, pos[i], cell.end, available, 0);
                        offset = dy[i] % TABLE_LINE;
                        counts[i]--;
                    }
                    if (line.width < available) {
                        if (cell.align == MD_ALIGN_CENTER) x += (available - line.width) / 2;
                        if (cell.align == MD_ALIGN_RIGHT) x += available - line.width;
                    }
                    int flags = decor | (l->quote && i == 0 ? NOTE_MD_QUOTE : 0);
                    if (record_line(l, (note_md_line){.first = pos[i], .count = line.end - pos[i],
                            .x = x, .px = TABLE_PX, .height = TABLE_LINE, .decoration = flags,
                            .box_x = bx, .box_width = w, .text_dy = offset})) return -1;
                    pos[i] = line.next;
                    bx += w;
                }
            }
            lines -= fragment;
        }
    }
    return 0;
}

static int place_table_header(layout *l, int body_height) {
    table_layout *t = &l->table;
    int want = t->head_height + body_height;
    if (want > l->height) {
        /* Prefer the whole first row, then at least one line with the header. */
        want = t->head_height + TABLE_LINE;
        if (want > l->height) want = t->head_height > l->height ? TABLE_LINE : t->head_height;
    }
    if (l->y && l->y + l->gap + want > l->height) next_page(l);
    if (l->y) l->y += l->gap;
    l->gap = 0;
    t->head_placed = 1;
    return emit_table_row(l, t->header, 1);
}

static int place_table_body_row(layout *l) {
    table_layout *t = &l->table;
    int h = row_height(l, t->row, 0), repeat = repeat_header_height(l);
    if (!t->head_placed) {
        if (place_table_header(l, h)) return -1;
    } else if (l->y > repeat && h <= l->height - repeat && l->y + h > l->height) {
        /* Keep short rows together; taller rows continue strip by strip. */
        if (table_next_page(l, 0)) return -1;
    }
    return emit_table_row(l, t->row, 0);
}

static int finish_table(layout *l) {
    table_layout *t = &l->table;
    size_columns(t);
    t->head_height = row_height(l, t->header, 1);
    /* Replay rows only after all column measurements are available. The
     * header determines alignment for the whole column, even when empty. */
    if (!t->nvalues) return place_table_header(l, 0);
    for (size_t pos = 0; pos < t->nvalues; pos++) {
        for (int i = 0; i < t->columns; i++) t->row[i] = (table_cell){0, 0, t->header[i].align};
        while (t->values[pos].column >= 0) {
            table_value v = t->values[pos++];
            t->row[v.column] = (table_cell){v.first, v.end, t->header[v.column].align};
        }
        if (place_table_body_row(l)) return -1;
    }
    return 0;
}

static int enter_block(MD_BLOCKTYPE t, void *detail, void *ctx) {
    layout *l = ctx;
    switch (t) {
    case MD_BLOCK_TABLE: {
        const MD_BLOCK_TABLE_DETAIL *d = detail;
        if (!d->col_count || d->col_count > TABLE_COLS || flush(l, 12)) return -1;
        table_layout *table = &l->table;
        table->columns = (int)d->col_count;
        table->head_placed = 0;
        table->nvalues = 0;
        table->left = indent(l);
        table->width = l->width - table->left;
        for (int i = 0; i < table->columns; i++)
            table->preferred[i] = table->width < TABLE_COMPACT ? table->width : TABLE_COMPACT;
        table->band = table->width / TABLE_MIN_WIDTH;
        if (!table->band) table->band = 1;
        if (table->band > table->columns) table->band = table->columns;
        break;
    }
    case MD_BLOCK_THEAD: l->table.head = 1; break;
    case MD_BLOCK_TR: l->table.column = 0; break;
    case MD_BLOCK_TH: case MD_BLOCK_TD: {
        table_layout *table = &l->table;
        if (table->column >= table->columns) return -1;
        table->in_cell = 1;
        table->row[table->column] = (table_cell){l->ncells, l->ncells, ((MD_BLOCK_TD_DETAIL *)detail)->align};
        break;
    }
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
        } else if (append(l, ' ') || append(l, ' ') || append(l, ' ')) return -1;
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
    case MD_BLOCK_TH: case MD_BLOCK_TD: return finish_table_cell(l);
    case MD_BLOCK_TR:
        if (!l->table.head) return push_table_value(&l->table, (table_value){0, 0, -1});
        for (int i = 0; i < l->table.columns; i++) l->table.header[i] = l->table.row[i];
        break;
    case MD_BLOCK_THEAD: l->table.head = 0; break;
    case MD_BLOCK_TABLE:
        if (finish_table(l)) return -1;
        l->start = l->ncells;
        l->gap = 12;
        break;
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
    const MD_PARSER parser = {.flags = MD_FLAG_NOHTML | MD_FLAG_COLLAPSEWHITESPACE | MD_FLAG_TABLES,
        .enter_block = enter_block, .leave_block = leave_block,
        .enter_span = enter_span, .leave_span = leave_span, .text = markdown_text};
    int failed = md_parse(source, (MD_SIZE)len, &parser, &l);
    free(l.table.values);
    if (failed) { note_md_free(&l.doc); return -1; }
    *out = l.doc;
    return 0;
}

void note_md_free(note_md_doc *doc) {
    free(doc->cells);
    free(doc->lines);
    *doc = (note_md_doc){0};
}
