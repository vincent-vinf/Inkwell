/* Plain text and Markdown files in /mnt/us/notes. Only the editor writes
 * files; the Markdown reader and unsaved preview share the same layout. */
#include "ui.h"
#include "note_markdown.h"
#include "note_file.h"
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

#define DIR_NOTES "/mnt/us/notes"
#define MAXTEXT 16384
#define NAME_SIZE 256
#define PATH_SIZE (sizeof DIR_NOTES + NAME_SIZE)

typedef struct { char file[NAME_SIZE], title[96], preview[160]; time_t mtime; } note;

static int is_markdown(const char *name) {
    size_t n = strlen(name);
    return n > 3 && !strcmp(name + n - 3, ".md");
}
static note notes[200];
static int nnotes, scroll;

static int by_mtime(const void *a, const void *b) {
    time_t x = ((const note *)a)->mtime, y = ((const note *)b)->mtime;
    return x < y ? 1 : x > y ? -1 : 0;
}

static void load_list(void) {
    nnotes = 0;
    mkdir(DIR_NOTES, 0755);
    DIR *d = opendir(DIR_NOTES);
    struct dirent *e;
    while (d && (e = readdir(d)) && nnotes < 200) {
        int n = strlen(e->d_name);
        int md = is_markdown(e->d_name);
        if (n >= NAME_SIZE || (!md && (n < 5 || strcmp(e->d_name + n - 4, ".txt")))) continue;
        note *t = &notes[nnotes];
        char path[PATH_SIZE], buf[512] = "";
        snprintf(t->file, sizeof t->file, "%s", e->d_name);
        snprintf(path, sizeof path, DIR_NOTES "/%s", e->d_name);
        struct stat st;
        if (lstat(path, &st) || !S_ISREG(st.st_mode)) continue;
        t->mtime = st.st_mtime;
        FILE *f = fopen(path, "r");
        int len = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
        if (f) fclose(f);
        buf[len] = 0;
        char *nl = strchr(buf, '\n');
        if (nl) *nl = 0;
        const char *title = buf;
        if (md) {
            const char *p = title;
            while (*p == '#' && p - title < 6) p++;
            if (p > title && *p == ' ') title = p + 1;
        }
        snprintf(t->title, sizeof t->title, "%s", *title ? title : md ? e->d_name : "Untitled");
        snprintf(t->preview, sizeof t->preview, "%s", nl ? nl + 1 : "");
        for (char *p = t->preview; *p; p++) if (*p == '\n') *p = ' ';
        nnotes++;
    }
    if (d) closedir(d);
    qsort(notes, nnotes, sizeof *notes, by_mtime);
}

/* ---- the list ------------------------------------------------------------------- */

#define LIST_Y 330
#define ROW_H 170
static rect new_btn, more_btn;

static int rows_fit(void) { return (H - LIST_Y - 60) / ROW_H; }
static rect row_rect(int i) { return (rect){MARGIN, LIST_Y + i * ROW_H, W - 2 * MARGIN, ROW_H}; }

static void draw_list(void) {
    header("Notes");
    new_btn = (rect){MARGIN, 190, 300, 100};
    pill(new_btn, "+ New note", 1);
    char count[32];
    snprintf(count, sizeof count, "%d note%s", nnotes, nnotes == 1 ? "" : "s");
    text_right(&f_ui, 34, W - MARGIN, 220, count, 0x60);
    if (!nnotes) {
        icon_page(W / 2, 640, 260);
        text_center(&f_serif_italic, 60, W / 2, 820, "An empty notebook", 0x30);
        text_center(&f_ui, 34, W / 2, 910, "Copy .md or .txt files into /notes", 0x70);
    }
    int fit = rows_fit();
    for (int i = 0; i < fit && scroll + i < nnotes; i++) {
        note *t = &notes[scroll + i];
        rect r = row_rect(i);
        char buf[200], when[64];
        text_fit(&f_serif_bold, 52, t->title, r.w - 20, buf, sizeof buf);
        text(&f_serif_bold, 52, r.x + 4, r.y + 18, buf, BLACK);
        strftime(when, sizeof when, "%-d %b, %H:%M", localtime(&t->mtime));
        int wx = text(&f_ui_bold, 28, r.x + 4, r.y + 96, when, 0x50) + 24;
        text_fit(&f_ui, 30, t->preview, r.x + r.w - wx, buf, sizeof buf);
        text(&f_ui, 30, wx, r.y + 94, buf, 0x70);
        fill(r.x, r.y + r.h - 2, r.w, 2, 0xC0);
    }
    more_btn = (rect){0, 0, 0, 0};
    if (nnotes > fit) {
        more_btn = (rect){W / 2 - 160, H - 120, 320, 84};
        pill(more_btn, scroll + fit < nnotes ? "More" : "Back to top", 0);
    }
    flip();
}

/* ---- the editor ------------------------------------------------------------------ */

static char text_buf[MAXTEXT];
static int text_len;
#define ED_Y 170
#define ED_PX 40
#define ED_LINE 54
static rect del_btn, preview_btn;

typedef struct { int y, count, max_lines; char last[512]; } wrapctx;
static void emit_line(const char *s, int n, void *v) {
    wrapctx *c = v;
    n = n < (int)sizeof c->last - 1 ? n : (int)sizeof c->last - 1;
    memcpy(c->last, s, n);
    c->last[n] = 0;
    c->count++;
    text(&f_ui, ED_PX, MARGIN, c->y, c->last, BLACK);
    c->y += ED_LINE;
}

/* Skips the first n wrapped lines of s, wrapping the same way text_wrap does. */
static const char *skip_lines(const char *s, int n, int w) {
    while (n-- > 0 && *s) {
        const char *p = s, *brk = 0;
        int lw = 0;
        while (*p && *p != '\n') {
            const char *q = p;
            int cw = glyph_get(&f_ui, ED_PX, utf8_next(&q))->adv;
            if (lw + cw > w && p > s) break;
            if (*p == ' ') brk = p;
            lw += cw;
            p = q;
        }
        const char *end = (*p && *p != '\n' && brk) ? brk : p;
        s = end + ((*end == ' ' || *end == '\n') ? 1 : 0);
    }
    return s;
}

/* Draws the text so its end (where typing happens) is always on screen, with
 * a caret after the last character. */
static void draw_text_area(void) {
    int top = ED_Y + 10, bottom = KB_TOP - 40, max_lines = (bottom - top) / ED_LINE, w = W - 2 * MARGIN;
    fill(0, top, W, bottom - top + 10, WHITE);
    int newline_end = text_len && text_buf[text_len - 1] == '\n';
    int total = text_wrap(&f_ui, ED_PX, text_buf, w, 0, 0) + newline_end;
    const char *start = skip_lines(text_buf, total - max_lines, w);
    wrapctx c = {top, 0, max_lines, ""};
    text_wrap(&f_ui, ED_PX, start, w, emit_line, &c);
    int cx = MARGIN, cy = top;
    if (c.count) {
        cy = top + (c.count - 1) * ED_LINE;
        cx = MARGIN + text_width(&f_ui, ED_PX, c.last);
    }
    if (newline_end) { cx = MARGIN; cy += c.count ? ED_LINE : 0; }
    fill(cx + 3, cy + 4, 4, ED_LINE - 6, BLACK);
}

static void editor_frame(int md) {
    header("Note");
    del_btn = (rect){W - MARGIN - 168, 40, 168, 80};
    preview_btn = (rect){del_btn.x - 190, 40, md ? 176 : 0, 80};
    pill(del_btn, "Delete", 0);
    if (md) pill(preview_btn, "Preview", 1);
    kb_enter_label = "return";
    kb_draw();
    draw_text_area();
}

/* Returns 0 when the note is safely on the drive. */
static int save(const char *file) {
    char path[PATH_SIZE];
    snprintf(path, sizeof path, DIR_NOTES "/%s", file);
    if (text_len == 0) {
        if (unlink(path) && errno != ENOENT) return -1;
        sync();
        return 0;
    }
    FILE *f = save_begin(path);
    if (f) fwrite(text_buf, 1, text_len, f);
    return save_end(f, path, 1);
}

/* Saves on the way out of the editor, and says so if it didn't work, since
 * the owner would otherwise believe the note was kept. */
static void save_or_warn(const char *file) {
    if (save(file) == 0) return;
    toast("Couldn't save the note. Is the drive full?");
    sleep(3);
}

/* Keep the same autosave schedule in the editor and its preview. */
#define AUTOSAVE_S 20
typedef struct { const char *file; int pending; time_t last_save; } draft;

static void autosave(draft *d, int idle) {
    if (!d || !d->pending) return;
    time_t now = time(0), elapsed = now - d->last_save;
    if (elapsed < 5 || (!idle && elapsed < AUTOSAVE_S)) return;
    if (save(d->file) == 0) d->pending = 0;
    d->last_save = now;
}

/* ---- the Markdown reader --------------------------------------------------------- */

#define READ_Y (HEADER_H + 24)
#define READ_BOTTOM 132

enum { READER_BACK, READER_EDIT, READER_POWER };
static font f_note_cjk_medium = {.file = "NotoSansSC-Medium.otf"};
static font f_note_cjk_bold = {.file = "NotoSansSC-Bold.otf"};
static font f_note_cjk_legacy = {.file = "NotoSansSC.ttf"};

enum { READER_LATIN, READER_CJK_STATIC, READER_CJK_LEGACY };
typedef struct { font *face; int px, kind; } reader_type;

static reader_type reader_type_for(unsigned cp, int px, unsigned style) {
    font *face = use(style & NOTE_MD_MONO ? &f_mono : style & NOTE_MD_ITALIC ? &f_serif_italic :
                     style & NOTE_MD_BOLD ? &f_ui_bold : &f_ui);
    if (cp >= 0x2e80 && !stbtt_FindGlyphIndex(&face->info, cp)) {
        /* Keep the current visual size, but use the actual Medium/Bold
         * outlines so Chinese doesn't get a synthetic gray fringe. */
        int cjk_px = (px * 125 + 50) / 100;
        font *fixed = use(style & NOTE_MD_BOLD ? &f_note_cjk_bold : &f_note_cjk_medium);
        if (stbtt_FindGlyphIndex(&fixed->info, cp)) return (reader_type){fixed, cjk_px, READER_CJK_STATIC};
        font *legacy = use(&f_note_cjk_legacy);
        if (stbtt_FindGlyphIndex(&legacy->info, cp)) return (reader_type){legacy, cjk_px, READER_CJK_LEGACY};
    }
    return (reader_type){face, px, READER_LATIN};
}

static int reader_measure(unsigned cp, int px, unsigned style, void *ctx) {
    (void)ctx;
    reader_type t = reader_type_for(cp, px, style);
    /* Layout must not rasterize the entire document just to find its pages. */
    int adv, lsb;
    stbtt_GetCodepointHMetrics(&t.face->info, cp, &adv, &lsb);
    return (int)(adv * stbtt_ScaleForPixelHeight(&t.face->info, t.px) + 0.5f);
}

static int glyph_mask(const glyph *g, int x, int y) {
    return x >= 0 && x < g->w && y >= 0 && y < g->h ? g->bm[y * g->w + x] : 0;
}

/* Mask expansion for legacy Thin fallback and Latin bold italic only.
 * Static Chinese Medium and Bold already have the right outlines. */
static void draw_reader_weight(const glyph *g, int x, int baseline, int horizontal, int vertical) {
    if (!g->w || !g->h) return;
    for (int j = -1; j <= g->h; j++) {
        int yy = baseline + g->oy + j;
        if (yy < 0 || yy >= H) continue;
        for (int i = -1; i <= g->w; i++) {
            int xx = x + g->ox + i;
            if (xx < 0 || xx >= W) continue;
            int a = glyph_mask(g, i, j);
            int l = glyph_mask(g, i - 1, j), r = glyph_mask(g, i + 1, j);
            int u = glyph_mask(g, i, j - 1), d = glyph_mask(g, i, j + 1);
            int h = (l > r ? l : r) * horizontal / 255;
            int v = (u > d ? u : d) * vertical / 255;
            if (h > a) a = h;
            if (v > a) a = v;
            if (a) {
                unsigned char *dst = fb + yy * PITCH + xx;
                *dst = (unsigned char)(*dst * (255 - a) / 255);
            }
        }
    }
}

static int table_baseline(const note_md_line *l, int head) {
    unsigned cp = 0x56fd; /* 国: a representative full-height Han glyph. */
    unsigned style = head ? NOTE_MD_BOLD : 0;
    reader_type t = reader_type_for(cp, l->px, style);
    int shift = t.kind != READER_LATIN;
    if (!shift) { cp = 'H'; t = reader_type_for(cp, l->px, style); }
    const glyph *g = glyph_get(t.face, t.px, cp);
    /* Keep a shared baseline across cells, but center the ink rather than
     * the font's ascent, which includes unused space below most glyphs. */
    return (l->height - g->h) / 2 - g->oy - shift;
}

static void draw_table_box(const note_md_line *l) {
    int x = MARGIN + l->box_x, y = READ_Y + l->y, w = l->box_width, h = l->height;
    if (l->decoration & NOTE_MD_TABLE_HEAD) fill(x, y, w, h, 0xE8);
    fill(x, y, 1, h, 0x70);
    fill(x + w - 1, y, 1, h, 0x70);
    if (l->decoration & NOTE_MD_TABLE_TOP) fill(x, y, w, 1, 0x70);
    if (l->decoration & NOTE_MD_TABLE_BOTTOM) fill(x, y + h - 1, w, 1, 0x70);
    if (l->decoration & NOTE_MD_QUOTE) fill(x - 21, y, 4, h, 0x60);
}

static void draw_markdown_page(const note_md_doc *doc, int page) {
    size_t lo = 0, hi = doc->nlines;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (doc->lines[mid].page < page) lo = mid + 1;
        else hi = mid;
    }
    size_t end = lo;
    /* Paint table backgrounds first: centered text can cross strip edges. */
    for (; end < doc->nlines && doc->lines[end].page == page; end++)
        if (doc->lines[end].decoration & NOTE_MD_TABLE) draw_table_box(&doc->lines[end]);
    int table_base[2] = {-1, -1};
    for (; lo < end; lo++) {
        const note_md_line *l = &doc->lines[lo];
        int x = MARGIN + l->x, y = READ_Y + l->y, right = W - MARGIN;
        if (l->decoration & NOTE_MD_RULE) { fill(x, y + 11, right - x, 2, 0x60); continue; }
        if (l->decoration & NOTE_MD_CODE) fill(x - 8, y, right - x + 8, l->height, 0xEB);
        int in_table = l->decoration & NOTE_MD_TABLE, baseline;
        if (in_table) {
            if (!l->count) continue;
            int head = !!(l->decoration & NOTE_MD_TABLE_HEAD);
            if (table_base[head] < 0) table_base[head] = table_baseline(l, head);
            y += l->text_dy;
            baseline = y + table_base[head];
        } else {
            if (l->decoration & NOTE_MD_QUOTE) fill(x - 21, y, 4, l->height, 0x60);
            baseline = y + 4 + font_ascent(&f_ui, l->px);
        }
        for (size_t i = l->first; i < l->first + l->count; i++) {
            note_md_cell c = doc->cells[i];
            reader_type t = reader_type_for(c.cp, l->px, c.style);
            const glyph *g = glyph_get(t.face, t.px, c.cp);
            if ((c.style & NOTE_MD_MONO) && !(l->decoration & NOTE_MD_CODE)) {
                int inset = in_table ? 3 : 1;
                fill(x, y + inset, c.advance, l->height - 2 * inset, 0xEB);
            }
            if (t.kind == READER_CJK_STATIC)
                draw_glyph(g, x, baseline + 1, BLACK);
            else if (t.kind == READER_CJK_LEGACY) {
                int bold = c.style & NOTE_MD_BOLD;
                draw_reader_weight(g, x, baseline + 1, bold ? 220 : 144, bold ? 208 : 128);
            } else if ((c.style & (NOTE_MD_BOLD | NOTE_MD_ITALIC | NOTE_MD_MONO)) == (NOTE_MD_BOLD | NOTE_MD_ITALIC))
                draw_reader_weight(g, x, baseline, 128, 88);
            else
                draw_glyph(g, x, baseline, BLACK);
            if (c.style & NOTE_MD_LINK) fill(x, baseline + 4, c.advance, 2, 0x60);
            x += c.advance;
        }
    }
}

static int read_markdown(const char *source, size_t len, draft *editing) {
    int preview = editing != 0;
    note_md_doc doc;
    int failed = note_md_layout(&doc, source, len, W - 2 * MARGIN, H - READ_Y - READ_BOTTOM, reader_measure, 0);
    int can_edit = !preview && len < MAXTEXT && !memchr(source, 0, len);
    rect edit_btn = {W - MARGIN - 164, 40, can_edit ? 164 : 0, 80};
    int result = READER_BACK;
    for (int page = 0; ; ) {
        header(preview ? "Preview" : "Markdown");
        if (can_edit) pill(edit_btn, "Edit", 1);
        else if (!preview) text_right(&f_ui, 30, W - MARGIN, 65, "Read only", 0x50);
        if (failed || !doc.nlines)
            text_center(&f_ui, 36, W / 2, READ_Y + 60, failed ? "Couldn't render Markdown" : "Empty note", BLACK);
        else draw_markdown_page(&doc, page);
        rect prev = {MARGIN, H - 109, page > 0 ? 230 : 0, 78};
        rect next = {W - MARGIN - 230, H - 109, page + 1 < doc.pages ? 230 : 0, 78};
        if (prev.w) pill(prev, "Previous", 0);
        if (next.w) pill(next, "Next", 0);
        if (!failed) {
            char label[32];
            snprintf(label, sizeof label, "%d / %d", page + 1, doc.pages);
            text_center(&f_ui, 30, W / 2, H - 85, label, 0x50);
        }
        flip();
        int delta = 0;
        for (;;) {
            event e = input_wait(editing && editing->pending ? 1000 : -1);
            /* Switching views does not force a save; the draft still gets
             * its periodic autosave while this view is open. */
            autosave(editing, 0);
            if (e.type == EV_POWER) { result = READER_POWER; break; }
            rect buttons[] = {back_btn, edit_btn, prev, next};
            for (int i = 0; i < 4; i++) {
                if (!hit(buttons[i], e.x, e.y)) continue;
                if (e.type == EV_DOWN) press_on(buttons[i]);
                if (e.type != EV_TAP) break;
                press_forget();
                if (i == 1) result = READER_EDIT;
                if (i >= 2) delta = i == 2 ? -1 : 1;
                goto turn_or_exit;
            }
            if (e.type == EV_TAP) press_off();
        }
turn_or_exit:
        if (!delta) break;
        page += delta;
    }
    note_md_free(&doc);
    return result;
}

static int open_markdown(const char *file) {
    char path[PATH_SIZE];
    snprintf(path, sizeof path, DIR_NOTES "/%s", file);
    char *source = malloc(NOTE_MD_MAX + 1);
    size_t len;
    int rc = source ? note_read(path, source, NOTE_MD_MAX + 1, &len) : NOTE_FILE_ERROR;
    int result = READER_BACK;
    if (rc == NOTE_FILE_OK) result = read_markdown(source, len, 0);
    else {
        toast(rc == NOTE_FILE_TOO_LARGE ? "Markdown exceeds 256 KiB" : "Couldn't open the note");
        sleep(2);
    }
    free(source);
    return result;
}

/* Edits a note in place. A NULL file starts a new Markdown note. */
static void edit(const char *file) {
    char name[NAME_SIZE], path[PATH_SIZE];
    text_len = 0;
    if (file) {
        snprintf(name, sizeof name, "%s", file);
        snprintf(path, sizeof path, DIR_NOTES "/%s", file);
        size_t len;
        int rc = note_read(path, text_buf, sizeof text_buf, &len);
        if (rc == NOTE_FILE_OK && memchr(text_buf, 0, len)) rc = NOTE_FILE_ERROR;
        if (rc != NOTE_FILE_OK) {
            toast(rc == NOTE_FILE_TOO_LARGE ? "Note is too large to edit" : "Couldn't open the note");
            sleep(2);
            return;
        }
        text_len = (int)len;
    } else {
        time_t now = time(0);
        char stamp[32];
        strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", localtime(&now));
        for (unsigned i = 0; ; i++) {
            snprintf(name, sizeof name, "note-%s-%u.md", stamp, i);
            snprintf(path, sizeof path, DIR_NOTES "/%s", name);
            struct stat st;
            if (lstat(path, &st)) break;
        }
        text_buf[0] = 0;
    }
    int md = is_markdown(name);
    /* Digits remain on the letter layer; reuse their duplicate symbol row. */
    kb_symbols[0] = md ? "<>`~" : "1234567890";
    kb_shift = kb_sym = 0;
    editor_frame(md);
    flip();
    int dirty = 0, area_top = ED_Y + 10, area_h = KB_TOP - 30 - area_top;
    draft d = {.file = name, .last_save = time(0)};
    for (;;) {
        event e = input_wait(dirty ? 700 : d.pending ? AUTOSAVE_S * 1000 : -1);
        autosave(&d, e.type == EV_NONE);
        if (e.type == EV_NONE) {
            if (dirty) { refresh(0, area_top, W, area_h, WF_GL16, 0, 0); dirty = 0; }
            continue;
        }
        if (e.type == EV_POWER) { if (d.pending) save_or_warn(name); return; }
        if (e.type == EV_DOWN) {
            if (hit(back_btn, e.x, e.y)) press_on(back_btn);
            else if (hit(del_btn, e.x, e.y)) press_on(del_btn);
            else if (hit(preview_btn, e.x, e.y)) press_on(preview_btn);
            else kb_down(e.x, e.y);
            continue;
        }
        if (e.type != EV_TAP) continue;
        if (hit(back_btn, e.x, e.y)) { press_forget(); if (d.pending) save_or_warn(name); return; }
        if (hit(del_btn, e.x, e.y)) { press_forget(); text_len = 0; save_or_warn(name); return; }
        if (hit(preview_btn, e.x, e.y)) {
            press_forget();
            if (read_markdown(text_buf, text_len, &d) == READER_POWER) {
                if (d.pending) save_or_warn(name);
                return;
            }
            editor_frame(md);
            flip();
            dirty = 0;
            continue;
        }
        int c = kb_tap(e.x, e.y);
        if (c == K_NONE) continue;
        if (c == K_BACK) {
            while (text_len > 0 && (text_buf[text_len - 1] & 0xC0) == 0x80) text_len--;
            if (text_len > 0) text_len--;
        } else if (c == K_ENTER) {
            if (text_len < MAXTEXT - 1) text_buf[text_len++] = '\n';
        } else if (c > 0 && text_len < MAXTEXT - 1) {
            text_buf[text_len++] = (char)c;
        }
        text_buf[text_len] = 0;
        draw_text_area();
        refresh(0, area_top, W, area_h, WF_A2, 0, 0);
        dirty = d.pending = 1;
    }
}

int main(void) {
    if (fb_open() || fonts_load()) return 1;
    input_open();
    load_list();
    draw_list();
    for (;;) {
        event e = input_wait(-1);
        if (e.type == EV_POWER) return 0;
        int fit = rows_fit();
        if (e.type == EV_DOWN) {
            if (hit(back_btn, e.x, e.y)) press_on(back_btn);
            else if (hit(new_btn, e.x, e.y)) press_on(new_btn);
            else if (more_btn.w && hit(more_btn, e.x, e.y)) press_on(more_btn);
            else for (int i = 0; i < fit && scroll + i < nnotes; i++) if (hit(row_rect(i), e.x, e.y)) press_on(row_rect(i));
            continue;
        }
        if (e.type != EV_TAP) continue;
        press_forget();
        if (hit(back_btn, e.x, e.y)) return 0;
        if (hit(new_btn, e.x, e.y)) { edit(0); load_list(); scroll = 0; draw_list(); continue; }
        if (more_btn.w && hit(more_btn, e.x, e.y)) { scroll = scroll + fit < nnotes ? scroll + fit : 0; draw_list(); continue; }
        int opened = 0;
        for (int i = 0; i < fit && scroll + i < nnotes; i++)
            if (hit(row_rect(i), e.x, e.y)) {
                const char *file = notes[scroll + i].file;
                if (!is_markdown(file)) edit(file);
                else {
                    int result = open_markdown(file);
                    if (result == READER_POWER) return 0;
                    if (result == READER_EDIT) edit(file);
                }
                load_list(); draw_list(); opened = 1; break;
            }
        if (!opened) press_off();
    }
}
