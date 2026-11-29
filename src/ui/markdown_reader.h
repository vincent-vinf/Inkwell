#ifndef INKWELL_MARKDOWN_READER_H
#define INKWELL_MARKDOWN_READER_H
#include "eink.h"
#include "note_markdown.h"

/* Shared framebuffer typography and painting for Notes and Code Panel.
 * The caller places runs of layout lines; the reader owns paint order,
 * font fallback, baselines and all Markdown decorations. */
static font md_reader_medium = {.file = "NotoSansSC-Medium.otf"};
static font md_reader_bold = {.file = "NotoSansSC-Bold.otf"};
static font md_reader_legacy = {.file = "NotoSansSC.ttf"};

enum { MD_READER_LATIN, MD_READER_CJK_STATIC, MD_READER_CJK_LEGACY };
typedef struct { font *face; int px, kind; } md_reader_type;

static md_reader_type md_reader_face(unsigned cp, int px, unsigned style) {
    font *face = use(style & NOTE_MD_MONO ? &f_mono : style & NOTE_MD_ITALIC ? &f_serif_italic :
                     style & NOTE_MD_BOLD ? &f_ui_bold : &f_ui);
    if (cp >= 0x2e80 && !stbtt_FindGlyphIndex(&face->info, cp)) {
        int cjk_px = (px * 125 + 50) / 100;
        font *fixed = use(style & NOTE_MD_BOLD ? &md_reader_bold : &md_reader_medium);
        if (stbtt_FindGlyphIndex(&fixed->info, cp)) return (md_reader_type){fixed, cjk_px, MD_READER_CJK_STATIC};
        font *legacy = use(&md_reader_legacy);
        if (stbtt_FindGlyphIndex(&legacy->info, cp)) return (md_reader_type){legacy, cjk_px, MD_READER_CJK_LEGACY};
    }
    return (md_reader_type){face, px, MD_READER_LATIN};
}

static int md_reader_measure(unsigned cp, int px, unsigned style, void *ctx) {
    (void)ctx;
    md_reader_type t = md_reader_face(cp, px, style);
    int adv, lsb;
    stbtt_GetCodepointHMetrics(&t.face->info, cp, &adv, &lsb);
    return (int)(adv * stbtt_ScaleForPixelHeight(&t.face->info, t.px) + 0.5f);
}

static int md_reader_mask(const glyph *g, int x, int y) {
    return x >= 0 && x < g->w && y >= 0 && y < g->h ? g->bm[y * g->w + x] : 0;
}

/* Static medium/bold faces have the right outlines; add weight only to
 * the legacy Thin fallback and Latin bold italic. */
static void md_reader_weight(const glyph *g, int x, int baseline, int horizontal, int vertical) {
    if (!g->w || !g->h) return;
    for (int j = -1; j <= g->h; j++) {
        int yy = baseline + g->oy + j;
        if (yy < 0 || yy >= H) continue;
        for (int i = -1; i <= g->w; i++) {
            int xx = x + g->ox + i;
            if (xx < 0 || xx >= W) continue;
            int a = md_reader_mask(g, i, j);
            int l = md_reader_mask(g, i - 1, j), r = md_reader_mask(g, i + 1, j);
            int u = md_reader_mask(g, i, j - 1), d = md_reader_mask(g, i, j + 1);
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

static int md_reader_table_baseline(const note_md_line *l) {
    unsigned cp = 0x56fd; /* 国, a representative full-height Han glyph. */
    unsigned style = l->decoration & NOTE_MD_TABLE_HEAD ? NOTE_MD_BOLD : 0;
    md_reader_type t = md_reader_face(cp, l->px, style);
    int shift = t.kind != MD_READER_LATIN;
    if (!shift) { cp = 'H'; t = md_reader_face(cp, l->px, style); }
    const glyph *g = glyph_get(t.face, t.px, cp);
    return (l->height - g->h) / 2 - g->oy - shift;
}

typedef struct {
    size_t first, end; /* half-open range in doc->lines */
    int dy;           /* screen y = layout y + dy */
    int borders;      /* additional NOTE_MD_TABLE_TOP/BOTTOM at page breaks */
} md_reader_run;

static void md_reader_box(const note_md_line *l, int left, int y, int borders) {
    int flags = l->decoration;
    if (!(flags & NOTE_MD_TABLE)) return;
    int x = left + l->box_x, w = l->box_width, h = l->height;
    if (flags & NOTE_MD_TABLE_HEAD) fill(x, y, w, h, 0xe8);
    fill(x, y, 1, h, 0x70);
    fill(x + w - 1, y, 1, h, 0x70);
    if ((flags | borders) & NOTE_MD_TABLE_TOP) fill(x, y, w, 1, 0x70);
    if ((flags | borders) & NOTE_MD_TABLE_BOTTOM) fill(x, y + h - 1, w, 1, 0x70);
    if (flags & NOTE_MD_QUOTE) fill(x - 21, y, 4, h, 0x60);
}

static void md_reader_line(const note_md_doc *doc, const note_md_line *l, int left, int right, int y) {
    int x = left + l->x, flags = l->decoration;
    if (flags & NOTE_MD_RULE) { fill(x, y + 11, right - x, 2, 0x60); return; }
    if (flags & NOTE_MD_CODE) fill(x - 8, y, right - x + 8, l->height, 0xeb);
    int in_table = flags & NOTE_MD_TABLE, baseline;
    if (in_table) {
        if (!l->count) return;
        y += l->text_dy;
        baseline = y + md_reader_table_baseline(l);
    } else {
        if (flags & NOTE_MD_QUOTE) fill(x - 21, y, 4, l->height, 0x60);
        baseline = y + 4 + font_ascent(&f_ui, l->px);
    }
    for (size_t i = l->first; i < l->first + l->count; i++) {
        note_md_cell c = doc->cells[i];
        md_reader_type t = md_reader_face(c.cp, l->px, c.style);
        const glyph *g = glyph_get(t.face, t.px, c.cp);
        if ((c.style & NOTE_MD_MONO) && !(flags & NOTE_MD_CODE)) {
            int inset = in_table ? 3 : 1;
            fill(x, y + inset, c.advance, l->height - 2 * inset, 0xeb);
        }
        if (t.kind == MD_READER_CJK_STATIC) draw_glyph(g, x, baseline + 1, BLACK);
        else if (t.kind == MD_READER_CJK_LEGACY) {
            int bold = c.style & NOTE_MD_BOLD;
            md_reader_weight(g, x, baseline + 1, bold ? 220 : 144, bold ? 208 : 128);
        } else if ((c.style & (NOTE_MD_BOLD | NOTE_MD_ITALIC | NOTE_MD_MONO)) == (NOTE_MD_BOLD | NOTE_MD_ITALIC))
            md_reader_weight(g, x, baseline, 128, 88);
        else draw_glyph(g, x, baseline, BLACK);
        if (c.style & NOTE_MD_LINK) fill(x, baseline + 4, c.advance, 2, 0x60);
        x += c.advance;
    }
}

static void md_reader_draw(const note_md_doc *doc, int left, int right, const md_reader_run *runs, size_t count) {
    /* A centered cell can cross a strip edge. Paint every table background
     * before any glyph, including headers repeated on a continued page. */
    for (int boxes = 1; boxes >= 0; boxes--)
        for (size_t r = 0; r < count; r++)
            for (size_t i = runs[r].first; i < runs[r].end; i++) {
                const note_md_line *l = &doc->lines[i];
                int y = l->y + runs[r].dy;
                if (boxes) md_reader_box(l, left, y, runs[r].borders);
                else md_reader_line(doc, l, left, right, y);
            }
}
#endif
