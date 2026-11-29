#include "note_markdown.h"
#include "note_file.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static int measure(unsigned cp, int px, unsigned style, void *ctx) {
    (void)cp; (void)ctx;
    return px / 4 + !!(style & NOTE_MD_MONO);
}

static void structure(void) {
    static const char source[] =
        "# Title\n\nA **bold *both*** `code` &amp; &#x4E2D; [link](https://example.com) ![alt](pic.png)\n\n"
        "3. first\n   - nested\n4. second\n\n> quote\n\n---\n\n```\n  a\n\n  b\n```\n\n<b>literal</b>\n";
    note_md_doc doc;
    assert(note_md_layout(&doc, source, strlen(source), 760, 250, measure, 0) == 0);
    assert(doc.pages > 1 && doc.lines[0].px > doc.lines[1].px);
    int mixed = 0, mono = 0, link = 0, amp = 0, han = 0, literal = 0;
    int nested = 0, ordered = 0, quote = 0, rule = 0, code_lines = 0, blank_code = 0;
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        assert(l.y >= 0 && l.y + l.height <= 250);
        if (i && l.page != doc.lines[i - 1].page) assert(l.y == 0);
        nested |= l.x == 64 && l.count && doc.cells[l.first].cp == 0x2022;
        ordered |= l.x == 32 && l.count && doc.cells[l.first].cp == '3';
        quote |= !!(l.decoration & NOTE_MD_QUOTE);
        rule |= !!(l.decoration & NOTE_MD_RULE);
        if (l.decoration & NOTE_MD_CODE) { code_lines++; blank_code |= !l.count; }
        for (size_t j = l.first; j < l.first + l.count; j++) {
            note_md_cell c = doc.cells[j];
            mixed |= (c.style & (NOTE_MD_BOLD | NOTE_MD_ITALIC)) == (NOTE_MD_BOLD | NOTE_MD_ITALIC);
            mono |= !!(c.style & NOTE_MD_MONO);
            link |= !!(c.style & NOTE_MD_LINK);
            amp |= c.cp == '&'; han |= c.cp == 0x4e2d; literal |= c.cp == '<';
        }
    }
    assert(mixed && mono && link && amp && han && literal);
    assert(nested && ordered && quote && rule && code_lines == 3 && blank_code);
    note_md_free(&doc);
}

static void wrapping(void) {
    const char source[] = "abc **def**ghi\n\n中文中文中文中文\n\n```\n12345678901234567890\n```\n";
    note_md_doc doc;
    assert(note_md_layout(&doc, source, strlen(source), 90, 108, measure, 0) == 0);
    assert(doc.lines[0].count == 3);
    assert(doc.lines[1].count == 6);
    assert(doc.lines[2].count == 8 && doc.cells[doc.lines[2].first].cp == 0x4e2d);
    size_t code_cells = 0;
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        int width = l.x;
        for (size_t j = l.first; j < l.first + l.count; j++) width += doc.cells[j].advance;
        assert(width <= 90);
        if (l.decoration & NOTE_MD_CODE) code_cells += l.count;
    }
    assert(code_cells == 20 && doc.pages >= 3);
    note_md_free(&doc);
    assert(note_md_layout(&doc, "", 0, 90, 108, measure, 0) == 0);
    assert(doc.pages == 1 && !doc.nlines);
    note_md_free(&doc);
    assert(note_md_layout(&doc, "", NOTE_MD_MAX + 1, 90, 108, measure, 0) != 0);
    assert(!doc.lines && !doc.cells);
}

static void file_limit(void) {
    char path[] = "/tmp/inkwell-note-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    assert(write(fd, "12345678", 8) == 8);
    char editor[8], reader[9];
    size_t len;
    assert(note_read(path, editor, sizeof editor, &len) == NOTE_FILE_TOO_LARGE && len == 0);
    assert(note_read(path, reader, sizeof reader, &len) == NOTE_FILE_OK && len == 8);
    assert(!strcmp(reader, "12345678"));
    assert(ftruncate(fd, 7) == 0);
    assert(note_read(path, editor, sizeof editor, &len) == NOTE_FILE_OK && len == 7);
    assert(!strcmp(editor, "1234567"));
    assert(close(fd) == 0 && unlink(path) == 0);
}

int main(void) {
    structure();
    wrapping();
    file_limit();
    puts("Notes Markdown tests passed");
    return 0;
}
