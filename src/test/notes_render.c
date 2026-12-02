/* Host framebuffer verification. Uses Notes' real layout, fonts and draw. */
#define main notes_main
#include "../ui/notes.c"
#undef main
#include <assert.h>
#include <limits.h>

/* Measure the same text in both styles, and its actual black coverage. */
static unsigned sample(const char *source, int *ink_height) {
    note_md_doc doc;
    assert(!note_md_layout(&doc, source, strlen(source), W - 2 * MARGIN,
                           H - READ_Y - READ_BOTTOM, md_reader_measure, 0));
    assert(doc.nlines == 1);
    fill(0, 0, W, H, WHITE);
    draw_markdown_page(&doc, 0);
    unsigned ink = 0;
    int top = H, bottom = -1;
    for (int y = READ_Y; y < READ_Y + doc.lines[0].height; y++)
        for (int x = MARGIN - 4; x < W - MARGIN; x++) {
            unsigned darkness = 255 - fb[y * PITCH + x];
            ink += darkness;
            if (darkness > 95) { if (y < top) top = y; bottom = y; }
        }
    *ink_height = bottom >= top ? bottom - top + 1 : 0;
    note_md_free(&doc);
    return ink;
}

static int check_table_padding(void) {
    const char source[] = "| 国 |\n| --- |\n| 国 |\n";
    note_md_doc doc;
    if (note_md_layout(&doc, source, strlen(source), W - 2 * MARGIN,
                       H - READ_Y - READ_BOTTOM, md_reader_measure, 0)) return 0;
    fill(0, 0, W, H, WHITE);
    draw_markdown_page(&doc, 0);
    int ok = doc.nlines == 2;
    for (size_t i = 0; ok && i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        int top = l.height, bottom = -1;
        for (int dy = 1; dy < l.height - 1; dy++)
            for (int x = MARGIN + l.x; x < MARGIN + l.x + 48; x++)
                if (fb[(READ_Y + l.y + dy) * PITCH + x] < 0x60) {
                    if (dy < top) top = dy;
                    bottom = dy;
                }
        int lower = l.height - 1 - bottom;
        printf("Table %s ink margins: %d px top / %d px bottom\n", i ? "body" : "header", top, lower);
        ok = bottom >= top && abs(top - lower) <= 2;
    }
    note_md_free(&doc);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 3 || argc > 5) return 2;
    int check = 0, page = 1;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strncmp(argv[i], "--page=", 7)) {
            char *end;
            long value = strtol(argv[i] + 7, &end, 10);
            if (*end || value < 1 || value > INT_MAX) return 2;
            page = (int)value;
        } else return 2;
    }
    W = 1072; H = 1448; PITCH = 1088; /* compatible with tools/fbshot.py */
    fb = malloc(PITCH * H);
    if (!fb || fonts_load()) return 2;
    md_reader_type han_face = md_reader_face(0x4e2d, 40, 0);
    md_reader_type han_bold_face = md_reader_face(0x4e2d, 40, NOTE_MD_BOLD);
    if (han_face.kind == MD_READER_LATIN || han_bold_face.kind == MD_READER_LATIN) return 2;
    printf("Han faces: %s / %s\n", han_face.face->file, han_bold_face.face->file);
    char source[MAXTEXT];
    size_t len;
    if (note_read(argv[1], source, sizeof source, &len)) return 2;
    note_md_doc doc;
    assert(!note_md_layout(&doc, source, len, W - 2 * MARGIN, H - READ_Y - READ_BOTTOM, md_reader_measure, 0));
    int en_h, bold_en_h, han_h, bold_han_h;
    unsigned en = sample("The quick brown fox", &en_h);
    unsigned en_bold = sample("**The quick brown fox**", &bold_en_h);
    unsigned han = sample("中文普通正文墨水屏", &han_h);
    unsigned han_bold = sample("**中文普通正文墨水屏**", &bold_han_h);
    printf("Latin ink: %u regular / %u bold; height %d / %d px\n", en, en_bold, en_h, bold_en_h);
    printf("Han ink: %u regular / %u bold; height %d / %d px\n", han, han_bold, han_h, bold_han_h);
    /* Symbols come from the monochrome fallback face, never a blank gap. */
    int tick_h, arrow_h;
    unsigned tick = sample("✅", &tick_h);
    unsigned arrow = sample("→", &arrow_h);
    printf("Symbol ink: check mark %u (%d px), arrow %u (%d px)\n", tick, tick_h, arrow, arrow_h);
    if (page > doc.pages) { fprintf(stderr, "Document has %d pages\n", doc.pages); return 2; }
    memset(fb, WHITE, PITCH * H);
    header("Markdown");
    pill((rect){W - MARGIN - 164, 40, 164, 80}, "Edit", 1);
    draw_markdown_page(&doc, page - 1);
    char label[32];
    snprintf(label, sizeof label, "%d / %d", page, doc.pages);
    text_center(&f_ui, 30, W / 2, H - 85, label, 0x50);
    if (page > 1) pill((rect){MARGIN, H - 109, 230, 78}, "Previous", 0);
    if (page < doc.pages) pill((rect){W - MARGIN - 230, H - 109, 230, 78}, "Next", 0);
    FILE *out = fopen(argv[2], "wb");
    if (!out || fwrite(fb, PITCH, H, out) != (size_t)H || fclose(out)) return 2;
    note_md_free(&doc);
    int centered = !check || check_table_padding();
    free(fb);
    if (!centered) { fputs("Expected centered ink in table header and body\n", stderr); return 1; }
    if (check && !(en * 110 < en_bold * 100 && han * 115 < han_bold * 100 && han_h >= en_h && tick > 5000 && arrow > 2000)) {
        fputs("Expected visible bold hierarchy in both scripts, Han glyphs at least as tall as Latin,"
              " and symbols drawn from the fallback face\n", stderr);
        return 1;
    }
    return 0;
}
