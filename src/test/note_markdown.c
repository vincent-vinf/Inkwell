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
        nested |= l.x == 64 && l.count;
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

static void mixed_language_wrapping(void) {
    const char source[] = "先读 **Preview** 再继续阅读这一段中文。";
    note_md_doc doc;
    assert(!note_md_layout(&doc, source, strlen(source), 170, 200, measure, 0));
    /* The word and several following Han characters fit on the first line. */
    assert(doc.nlines == 2 && doc.lines[0].count == 17);
    assert(doc.cells[doc.lines[0].first + 3].cp == 'P');
    assert(doc.cells[doc.lines[0].first + 11].cp == 0x518d); /* 再 */
    note_md_free(&doc);

    const char latin_word[] = "中文中文Preview结束。";
    assert(!note_md_layout(&doc, latin_word, strlen(latin_word), 75, 240, measure, 0));
    assert(doc.nlines == 3 && doc.lines[0].count == 4);
    note_md_line second = doc.lines[1];
    assert(second.count == 7 && doc.cells[second.first].cp == 'P' && doc.cells[second.first + 6].cp == 'w');
    note_md_free(&doc);

    const char punctuation[] = "甲乙丙丁（测试），换行。";
    assert(!note_md_layout(&doc, punctuation, strlen(punctuation), 50, 240, measure, 0));
    assert(doc.lines[0].count == 4); /* Don't leave the opening mark behind. */
    for (size_t i = 0; i < doc.nlines; i++) {
        unsigned first = doc.cells[doc.lines[i].first].cp;
        assert(first != 0xff09 && first != 0xff0c && first != 0x3002);
    }
    note_md_free(&doc);

    /* A long URL after a two-character Chinese word must not split the word.
     * The sentence comma is the preferred break, so the URL starts line 2. */
    const char url[] = "暂停，https://github.com/mlcommons/training_results_v6.0";
    assert(!note_md_layout(&doc, url, strlen(url), 90, 240, measure, 0));
    assert(doc.lines[0].count == 3);
    assert(doc.cells[doc.lines[0].first].cp == 0x6682);
    assert(doc.cells[doc.lines[0].first + 2].cp == 0xff0c);
    assert(doc.lines[1].first == 3 && doc.cells[3].cp == 'h');
    note_md_free(&doc);
}

static void tables(void) {
    static const char source[] =
        "| Left | Center | Right |\n"
        "| :--- | :----: | ----: |\n"
        "| 中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文中文 | C | `R` |\n"
        "| saved \\| pipe | Z | |\n\nAfter the table.\n";
    note_md_doc doc;
    assert(note_md_layout(&doc, source, strlen(source), 390, 160, measure, 0) == 0);
    int headers[16] = {0}, rows[16] = {0}, han = 0, pipes = 0, center = 0, right = 0;
    assert(doc.pages > 1 && doc.pages < 16);
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        assert(l.y >= 0 && l.y + l.height <= 160);
        if (!(l.decoration & NOTE_MD_TABLE)) continue;
        assert(l.box_x >= 0 && l.box_width > 0 && l.box_x + l.box_width <= 390);
        int end = l.x;
        for (size_t j = l.first; j < l.first + l.count; j++) {
            note_md_cell c = doc.cells[j];
            end += c.advance;
            han += c.cp == 0x4e2d || c.cp == 0x6587;
            pipes += c.cp == '|';
            if (l.decoration & NOTE_MD_TABLE_HEAD) assert(c.style & NOTE_MD_BOLD);
        }
        assert(l.x >= l.box_x && end <= l.box_x + l.box_width);
        if (l.decoration & NOTE_MD_TABLE_HEAD) {
            assert(!rows[l.page]);
            headers[l.page]++;
        } else {
            rows[l.page]++;
            if (l.count == 1 && doc.cells[l.first].cp == 'C')
                center = abs((l.x + end) - (2 * l.box_x + l.box_width)) <= 1;
            if (l.count == 1 && doc.cells[l.first].cp == 'R')
                right = l.x > l.box_x + l.box_width / 2 && (doc.cells[l.first].style & NOTE_MD_MONO);
        }
    }
    for (int p = 0; p < doc.pages; p++) if (rows[p]) assert(headers[p] == 3);
    assert(han == 80 && pipes == 1 && center && right);
    assert(!(doc.lines[doc.nlines - 1].decoration & NOTE_MD_TABLE));
    note_md_free(&doc);

    const char punctuation[] = "| A |\n| --- |\n| 一二三四五六七八九十甲乙丙。 |\n";
    assert(!note_md_layout(&doc, punctuation, strlen(punctuation), 124, 200, measure, 0));
    assert(doc.nlines == 3);
    int mark = 0;
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        if (l.count && doc.cells[l.first + l.count - 1].cp == 0x3002) {
            assert(l.count > 1);
            mark++;
        }
    }
    assert(mark == 1);
    note_md_free(&doc);
}

static void vertically_centered_cells(void) {
    const char source[] = "| ID | Description |\n| --- | --- |\n| X | abcdefghijklmnopqrstuvwxyz1234 |\n";
    note_md_doc doc;
    assert(!note_md_layout(&doc, source, strlen(source), 250, 240, measure, 0));
    int row_top = -1, row_bottom = 0, short_top = -1, short_height = 0;
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        if (!(l.decoration & NOTE_MD_TABLE) || (l.decoration & NOTE_MD_TABLE_HEAD)) continue;
        if (row_top < 0) row_top = l.y;
        if (l.y + l.height > row_bottom) row_bottom = l.y + l.height;
        if (l.count == 1 && doc.cells[l.first].cp == 'X') { short_top = l.y + l.text_dy; short_height = l.height; }
    }
    assert(doc.pages == 1 && short_height && row_bottom - row_top == 2 * short_height);
    assert(short_top - row_top == row_bottom - short_top - short_height);
    note_md_free(&doc);
}

static void automatic_columns(void) {
    static const char source[] =
        "| ID | Description | Qty |\n| :--- | :--- | ---: |\n"
        "| 1 | Short | 2 |\n"
        "| 2 | A much longer description belongs in the wide middle column. It arrives late but must size the whole table. | 3 |\n"
        "| 3 | Last row. | 400 |\n";
    note_md_doc doc;
    assert(!note_md_layout(&doc, source, strlen(source), 540, 145, measure, 0));
    assert(doc.pages > 1);
    int widths[3], seen_header = 0;
    for (int i = 0; i < 3; i++) widths[i] = doc.lines[i].box_width;
    assert(widths[1] > 2 * widths[0] && widths[1] > 2 * widths[2]);
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        assert(l.decoration & NOTE_MD_TABLE);
        int col = l.box_x == 0 ? 0 : l.box_x == widths[0] ? 1 : 2;
        assert(l.box_width == widths[col]);
        assert(l.box_x + l.box_width <= 540);
        if (l.page > 0 && (l.decoration & NOTE_MD_TABLE_HEAD)) seen_header = 1;
    }
    assert(seen_header);
    note_md_free(&doc);

    const char small[] = "| A | B |\n| - | - |\n| x | y |\n\n| C | D |\n| - | - |\n| a longer cell | z |\n";
    assert(!note_md_layout(&doc, small, strlen(small), 540, 300, measure, 0));
    assert(doc.nlines == 8);
    assert(doc.lines[0].box_width == doc.lines[1].box_width);
    assert(doc.lines[4].box_width > doc.lines[0].box_width);
    assert(doc.lines[5].box_width == doc.lines[1].box_width);
    assert(doc.lines[5].box_x + doc.lines[5].box_width < 270);
    note_md_free(&doc);
}

static void wide_table(void) {
    /* Three one-column bands; the header cannot be repeated in this small viewport. */
    const char source[] = "> | A | B | C |\n> | --- | --- | --- |\n> | X | | Z |\n";
    note_md_doc doc;
    assert(!note_md_layout(&doc, source, strlen(source), 175, 125, measure, 0));
    assert(doc.pages == 3);
    int header = 0, body = 0, last = 0, empty = 0;
    for (size_t i = 0; i < doc.nlines; i++) {
        note_md_line l = doc.lines[i];
        assert((l.decoration & (NOTE_MD_TABLE | NOTE_MD_QUOTE)) == (NOTE_MD_TABLE | NOTE_MD_QUOTE));
        assert(l.box_x > 0 && l.box_x + l.box_width == 175 && l.y + l.height <= 125);
        if (l.decoration & NOTE_MD_TABLE_HEAD) header++;
        else {
            body++;
            empty += l.count == 0;
            last += l.count == 1 && doc.cells[l.first].cp == 'Z';
        }
    }
    assert(header == 3 && body == 3 && last == 1 && empty == 1);
    note_md_free(&doc);

    const char only_header[] = "| A | B |\n| --- | --- |\n";
    assert(!note_md_layout(&doc, only_header, strlen(only_header), 300, 125, measure, 0));
    assert(doc.pages == 1 && doc.nlines == 2);
    assert((doc.lines[0].decoration & NOTE_MD_TABLE_HEAD) && (doc.lines[1].decoration & NOTE_MD_TABLE_HEAD));
    note_md_free(&doc);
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
    mixed_language_wrapping();
    tables();
    vertically_centered_cells();
    automatic_columns();
    wide_table();
    file_limit();
    puts("Notes Markdown tests passed");
    return 0;
}
