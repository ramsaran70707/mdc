/*
 * Markdown to HTML compiler.
 *
 * Two phases, like CommonMark implementations:
 *   1. Block parsing works on an array of line "views" (pointer + length into
 *      one normalised copy of the input). Containers such as block quotes and
 *      list items are parsed recursively by stripping their prefixes, which
 *      only moves pointers, so nothing is copied.
 *   2. Inline parsing turns the text of paragraphs, headings and table cells
 *      into HTML (emphasis, code spans, links, images, autolinks, escapes).
 */
#include "markdown.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"

#define MAX_DEPTH 32

typedef struct {
    const char *s;
    size_t n;
} Line;

typedef struct {
    int level;
    char *id;
    char *html;
} Heading;

typedef struct {
    const MdOptions *opts;
    int depth;
    Heading *headings;
    size_t nheadings, capheadings;
} Ctx;

static void parse_blocks(Ctx *c, Line *lines, size_t n, Buf *out, int tight);
static void render_inline(Ctx *c, const char *s, size_t n, Buf *out);

/* ---- small helpers -------------------------------------------------------- */

static size_t indent_of(Line l) {
    size_t i = 0;
    while (i < l.n && l.s[i] == ' ') i++;
    return i;
}

static int is_blank(Line l) { return indent_of(l) == l.n; }

static Line skip(Line l, size_t k) {
    if (k > l.n) k = l.n;
    Line r = {l.s + k, l.n - k};
    return r;
}

static Line trim(Line l) {
    while (l.n && (l.s[0] == ' ')) l.s++, l.n--;
    while (l.n && (l.s[l.n - 1] == ' ')) l.n--;
    return l;
}

static int is_punct(char ch) { return ch && strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", ch) != NULL; }

/* ---- block recognisers ------------------------------------------------------ */

static int atx_level(Line l) {
    size_t ind = indent_of(l);
    if (ind > 3) return 0;
    size_t i = ind, lvl = 0;
    while (i < l.n && l.s[i] == '#') i++, lvl++;
    if (lvl < 1 || lvl > 6) return 0;
    if (i < l.n && l.s[i] != ' ') return 0;
    return (int)lvl;
}

static int is_thematic_break(Line l) {
    if (indent_of(l) > 3) return 0;
    char mark = 0;
    int count = 0;
    for (size_t i = 0; i < l.n; i++) {
        char ch = l.s[i];
        if (ch == ' ') continue;
        if (ch != '*' && ch != '-' && ch != '_') return 0;
        if (mark && ch != mark) return 0;
        mark = ch;
        count++;
    }
    return count >= 3;
}

/* Returns the fence length (>=3) and sets *ch, or 0. */
static size_t fence_open(Line l, char *ch) {
    size_t ind = indent_of(l);
    if (ind > 3 || ind >= l.n) return 0;
    char f = l.s[ind];
    if (f != '`' && f != '~') return 0;
    size_t k = ind;
    while (k < l.n && l.s[k] == f) k++;
    size_t len = k - ind;
    if (len < 3) return 0;
    if (f == '`' && memchr(l.s + k, '`', l.n - k)) return 0; /* backtick info strings can't contain ` */
    *ch = f;
    return len;
}

static int is_quote(Line l) {
    size_t ind = indent_of(l);
    return ind <= 3 && ind < l.n && l.s[ind] == '>';
}

typedef struct {
    int ordered;
    char delim;      /* '-', '*', '+' for bullets; '.' or ')' for ordered */
    long start;
    size_t content;  /* column where the item's content starts */
    size_t marker_indent;
} ListMarker;

static int list_marker(Line l, ListMarker *m) {
    size_t ind = indent_of(l);
    if (ind > 3 || ind >= l.n) return 0;
    size_t i = ind;
    memset(m, 0, sizeof *m);
    m->marker_indent = ind;
    if (strchr("-*+", l.s[i])) {
        m->delim = l.s[i];
        i++;
    } else if (isdigit((unsigned char)l.s[i])) {
        long v = 0;
        size_t d = 0;
        while (i < l.n && isdigit((unsigned char)l.s[i]) && d < 9) v = v * 10 + (l.s[i++] - '0'), d++;
        if (i >= l.n || (l.s[i] != '.' && l.s[i] != ')')) return 0;
        m->ordered = 1;
        m->start = v;
        m->delim = l.s[i++];
    } else {
        return 0;
    }
    if (i < l.n && l.s[i] != ' ') return 0;
    size_t spaces = 0;
    while (i + spaces < l.n && l.s[i + spaces] == ' ') spaces++;
    if (i + spaces == l.n) spaces = 1;          /* empty item */
    else if (spaces > 4) spaces = 1;            /* indented code inside item */
    m->content = i + spaces;
    return 1;
}

static int is_table_delim(Line l, size_t *cols) {
    Line t = trim(l);
    if (t.n == 0 || !memchr(t.s, '-', t.n)) return 0;
    size_t count = 0;
    size_t i = 0;
    if (t.s[0] == '|') i++;
    int cell_has_dash = 0, in_cell = 0;
    for (; i < t.n; i++) {
        char ch = t.s[i];
        if (ch == '|') {
            if (!cell_has_dash) return 0;
            count++;
            cell_has_dash = 0;
            in_cell = 0;
        } else if (ch == '-') {
            cell_has_dash = 1;
            in_cell = 1;
        } else if (ch == ':' || ch == ' ') {
            in_cell = in_cell || ch == ':';
        } else {
            return 0;
        }
    }
    if (cell_has_dash) count++;
    else if (in_cell) return 0;
    *cols = count;
    return count > 0;
}

/* Starts a new block that interrupts a paragraph? */
static int interrupts_paragraph(Line l) {
    char ch;
    ListMarker m;
    if (atx_level(l) || is_thematic_break(l) || fence_open(l, &ch) || is_quote(l)) return 1;
    if (list_marker(l, &m) && m.content < l.n && (!m.ordered || m.start == 1)) return 1;
    return 0;
}

/* ---- headings, slugs, TOC ------------------------------------------------------ */

static char *slugify(Ctx *c, const char *s, size_t n) {
    Buf b;
    buf_init(&b);
    int dash = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (isalnum(ch) || ch >= 0x80) {
            if (dash && b.len) buf_putc(&b, '-');
            dash = 0;
            buf_putc(&b, (char)(ch < 0x80 ? tolower(ch) : ch));
        } else if (ch == ' ' || ch == '-') {
            dash = 1;
        }
    }
    if (b.len == 0) buf_puts(&b, "section");
    /* De-duplicate: intro, intro-1, intro-2 ... */
    char *base = buf_detach(&b);
    Buf copy;
    buf_init(&copy);
    buf_puts(&copy, base);
    char *slug = buf_detach(&copy);
    for (int k = 1;; k++) {
        int clash = 0;
        for (size_t h = 0; h < c->nheadings; h++) clash |= strcmp(c->headings[h].id, slug) == 0;
        if (!clash) break;
        free(slug);
        Buf t;
        buf_init(&t);
        buf_printf(&t, "%s-%d", base, k);
        slug = buf_detach(&t);
    }
    free(base);
    return slug;
}

static void emit_heading(Ctx *c, int level, Line text, Buf *out) {
    text = trim(text);
    /* Remove a closing sequence of #s: "## Title ##" */
    size_t end = text.n;
    while (end && text.s[end - 1] == '#') end--;
    if (end < text.n && (end == 0 || text.s[end - 1] == ' ')) {
        text.n = end;
        text = trim(text);
    }
    Buf inner;
    buf_init(&inner);
    render_inline(c, text.s, text.n, &inner);
    if (c->opts->heading_ids || c->opts->toc) {
        char *id = slugify(c, text.s, text.n);
        buf_printf(out, "<h%d id=\"%s\">%s</h%d>\n", level, id, inner.data ? inner.data : "", level);
        if (c->nheadings == c->capheadings) {
            c->capheadings = c->capheadings ? c->capheadings * 2 : 16;
            c->headings = realloc(c->headings, c->capheadings * sizeof *c->headings);
            if (!c->headings) abort();
        }
        c->headings[c->nheadings].level = level;
        c->headings[c->nheadings].id = id;
        c->headings[c->nheadings].html = buf_detach(&inner);
        c->nheadings++;
    } else {
        buf_printf(out, "<h%d>%s</h%d>\n", level, inner.data ? inner.data : "", level);
    }
    buf_free(&inner);
}

/* ---- tables ---------------------------------------------------------------------- */

static size_t split_cells(Line l, Line *cells, size_t max) {
    Line t = trim(l);
    size_t i = 0, n = 0, start;
    if (t.n && t.s[0] == '|') i++;
    start = i;
    for (; i <= t.n && n < max; i++) {
        int at_end = i == t.n;
        if (!at_end && t.s[i] == '\\' && i + 1 < t.n) {
            i++;
            continue;
        }
        if (at_end || t.s[i] == '|') {
            Line cell = {t.s + start, i - start};
            if (!(at_end && cell.n == 0 && n > 0)) cells[n++] = trim(cell); /* trailing pipe */
            start = i + 1;
        }
    }
    return n;
}

static size_t parse_table(Ctx *c, Line *lines, size_t n, Buf *out) {
    enum { MAXC = 64 };
    Line head[MAXC], delim[MAXC], row[MAXC];
    size_t ncols = split_cells(lines[0], head, MAXC);
    size_t nd = split_cells(lines[1], delim, MAXC);
    if (nd != ncols) return 0;
    const char *align[MAXC];
    for (size_t k = 0; k < ncols; k++) {
        int left = delim[k].n && delim[k].s[0] == ':';
        int right = delim[k].n && delim[k].s[delim[k].n - 1] == ':';
        align[k] = left && right ? " style=\"text-align: center\"" : right ? " style=\"text-align: right\""
                 : left ? " style=\"text-align: left\"" : "";
    }
    buf_puts(out, "<table>\n<thead>\n<tr>\n");
    for (size_t k = 0; k < ncols; k++) {
        buf_printf(out, "<th%s>", align[k]);
        render_inline(c, head[k].s, head[k].n, out);
        buf_puts(out, "</th>\n");
    }
    buf_puts(out, "</tr>\n</thead>\n");
    size_t i = 2;
    int body = 0;
    for (; i < n && !is_blank(lines[i]) && memchr(lines[i].s, '|', lines[i].n); i++) {
        if (!body) buf_puts(out, "<tbody>\n"), body = 1;
        size_t nc = split_cells(lines[i], row, MAXC);
        buf_puts(out, "<tr>\n");
        for (size_t k = 0; k < ncols; k++) {
            buf_printf(out, "<td%s>", align[k]);
            if (k < nc) render_inline(c, row[k].s, row[k].n, out);
            buf_puts(out, "</td>\n");
        }
        buf_puts(out, "</tr>\n");
    }
    if (body) buf_puts(out, "</tbody>\n");
    buf_puts(out, "</table>\n");
    return i;
}

/* ---- lists --------------------------------------------------------------------------- */

static int same_list(const ListMarker *a, const ListMarker *b) {
    return a->ordered == b->ordered && a->delim == b->delim;
}

static size_t parse_list(Ctx *c, Line *lines, size_t n, Buf *out) {
    ListMarker first;
    list_marker(lines[0], &first);
    size_t i = 0;
    int loose = 0;

    /* First pass: find item boundaries and whether the list is loose. */
    size_t starts[1024], ends[1024], contents[1024];
    size_t nitems = 0;
    while (i < n && nitems < 1024) {
        ListMarker m;
        if (!list_marker(lines[i], &m) || !same_list(&m, &first) || m.marker_indent > first.marker_indent + 3) break;
        size_t start = i++;
        size_t content = m.content;
        size_t last_nonblank = start;
        while (i < n) {
            Line l = lines[i];
            if (is_blank(l)) {
                i++;
                continue;
            }
            size_t ind = indent_of(l);
            int prev_blank = is_blank(lines[i - 1]);
            if (ind >= content) {                          /* indented continuation */
                last_nonblank = i++;
                continue;
            }
            ListMarker m2;
            if (list_marker(l, &m2)) break;                /* sibling or a different list */
            if (!prev_blank && !interrupts_paragraph(l)) { /* lazy paragraph continuation */
                last_nonblank = i++;
                continue;
            }
            break;
        }
        /* Blank lines between this item and the next make the list loose. */
        if (i < n && last_nonblank + 1 < i && list_marker(lines[i], &(ListMarker){0})) loose = 1;
        for (size_t k = start + 1; k < last_nonblank; k++)
            if (is_blank(lines[k]) && indent_of(lines[k + 1]) >= content) loose = 1;
        starts[nitems] = start;
        ends[nitems] = last_nonblank + 1;
        contents[nitems] = content;
        nitems++;
        if (i < n && is_blank(lines[i - 1]) && !(list_marker(lines[i], &m) && same_list(&m, &first))) break;
    }
    size_t consumed = nitems ? ends[nitems - 1] : 1;

    if (first.ordered) {
        if (first.start != 1) buf_printf(out, "<ol start=\"%ld\">\n", first.start);
        else buf_puts(out, "<ol>\n");
    } else {
        buf_puts(out, "<ul>\n");
    }

    for (size_t it = 0; it < nitems; it++) {
        size_t cnt = ends[it] - starts[it];
        Line *sub = malloc(cnt * sizeof *sub);
        if (!sub) abort();
        for (size_t k = 0; k < cnt; k++) {
            Line l = lines[starts[it] + k];
            if (k == 0) sub[k] = skip(l, contents[it]);
            else sub[k] = indent_of(l) >= contents[it] ? skip(l, contents[it]) : skip(l, indent_of(l));
        }
        buf_puts(out, "<li>");
        /* GFM task list item: "[ ] " or "[x] " */
        if (sub[0].n >= 3 && sub[0].s[0] == '[' && sub[0].s[2] == ']' && strchr(" xX", sub[0].s[1])
            && (sub[0].n == 3 || sub[0].s[3] == ' ')) {
            buf_puts(out, sub[0].s[1] == ' ' ? "<input type=\"checkbox\" disabled /> "
                                             : "<input type=\"checkbox\" checked disabled /> ");
            sub[0] = skip(sub[0], sub[0].n == 3 ? 3 : 4);
        }
        if (loose) buf_putc(out, '\n');
        c->depth++;
        parse_blocks(c, sub, cnt, out, !loose);
        c->depth--;
        /* Tight items end with inline text; drop a trailing newline before </li>. */
        if (!loose && out->len && out->data[out->len - 1] == '\n' && out->len >= 2 && out->data[out->len - 2] != '>')
            out->len--, out->data[out->len] = '\0';
        buf_puts(out, "</li>\n");
        free(sub);
    }
    buf_puts(out, first.ordered ? "</ol>\n" : "</ul>\n");
    return consumed;
}

/* ---- block parser --------------------------------------------------------------------------- */

static void emit_code(Buf *out, Line *lines, size_t n, size_t strip, const char *lang, size_t langlen) {
    if (langlen) {
        buf_puts(out, "<pre><code class=\"language-");
        buf_put_escaped(out, lang, langlen);
        buf_puts(out, "\">");
    } else {
        buf_puts(out, "<pre><code>");
    }
    for (size_t k = 0; k < n; k++) {
        size_t ind = indent_of(lines[k]);
        Line l = skip(lines[k], ind < strip ? ind : strip);
        buf_put_escaped(out, l.s, l.n);
        buf_putc(out, '\n');
    }
    buf_puts(out, "</code></pre>\n");
}

static int is_html_block_start(Line l) {
    Line t = trim(l);
    if (t.n < 2 || t.s[0] != '<') return 0;
    size_t i = 1;
    if (t.s[i] == '!') return 1; /* comment or doctype */
    if (t.s[i] == '/') i++;
    size_t name = i;
    while (i < t.n && isalnum((unsigned char)t.s[i])) i++;
    /* A tag name must be followed by space, '>' or '/'; this rules out autolinks like <https://...>. */
    return i > name && isalpha((unsigned char)t.s[name]) && (i == t.n || t.s[i] == ' ' || t.s[i] == '>' || t.s[i] == '/');
}

static void parse_blocks(Ctx *c, Line *lines, size_t n, Buf *out, int tight) {
    size_t i = 0;
    while (i < n) {
        Line l = lines[i];
        char fch;
        size_t flen;
        ListMarker lm;
        size_t cols;

        if (is_blank(l)) {
            i++;
            continue;
        }
        if (c->depth > MAX_DEPTH) { /* pathological nesting: render the rest as text */
            Buf t;
            buf_init(&t);
            for (; i < n; i++) buf_put_escaped(&t, lines[i].s, lines[i].n), buf_putc(&t, '\n');
            buf_puts(out, "<p>");
            buf_put(out, t.data, t.len);
            buf_puts(out, "</p>\n");
            buf_free(&t);
            return;
        }
        if ((flen = fence_open(l, &fch))) {
            size_t ind = indent_of(l);
            Line info = trim(skip(l, ind + flen));
            size_t langlen = 0;
            while (langlen < info.n && info.s[langlen] != ' ') langlen++;
            size_t j = i + 1;
            for (; j < n; j++) {
                Line t = lines[j];
                size_t ti = indent_of(t), k = ti;
                while (k < t.n && t.s[k] == fch) k++;
                if (ti <= 3 && k - ti >= flen && trim(skip(t, k)).n == 0) break;
            }
            emit_code(out, lines + i + 1, j - (i + 1), ind, info.s, langlen);
            i = j < n ? j + 1 : n;
            continue;
        }
        if (indent_of(l) >= 4) {
            size_t j = i, last = i;
            while (j < n && (is_blank(lines[j]) || indent_of(lines[j]) >= 4)) {
                if (!is_blank(lines[j])) last = j;
                j++;
            }
            emit_code(out, lines + i, last + 1 - i, 4, NULL, 0);
            i = last + 1;
            continue;
        }
        int level = atx_level(l);
        if (level) {
            emit_heading(c, level, skip(l, indent_of(l) + (size_t)level), out);
            i++;
            continue;
        }
        if (is_thematic_break(l)) {
            buf_puts(out, "<hr />\n");
            i++;
            continue;
        }
        if (is_quote(l)) {
            size_t j = i;
            Line *sub = malloc((n - i) * sizeof *sub);
            if (!sub) abort();
            size_t cnt = 0;
            while (j < n) {
                Line t = lines[j];
                if (is_quote(t)) {
                    Line s = skip(t, indent_of(t) + 1);
                    if (s.n && s.s[0] == ' ') s = skip(s, 1);
                    sub[cnt++] = s;
                } else if (!is_blank(t) && cnt && !is_blank(sub[cnt - 1]) && !interrupts_paragraph(t)) {
                    sub[cnt++] = t; /* lazy continuation */
                } else {
                    break;
                }
                j++;
            }
            buf_puts(out, "<blockquote>\n");
            c->depth++;
            parse_blocks(c, sub, cnt, out, 0);
            c->depth--;
            buf_puts(out, "</blockquote>\n");
            free(sub);
            i = j;
            continue;
        }
        if (list_marker(l, &lm)) {
            i += parse_list(c, lines + i, n - i, out);
            continue;
        }
        if (i + 1 < n && memchr(l.s, '|', l.n) && is_table_delim(lines[i + 1], &cols)) {
            size_t used = parse_table(c, lines + i, n - i, out);
            if (used) {
                i += used;
                continue;
            }
        }
        if (is_html_block_start(l)) {
            size_t j = i;
            while (j < n && !is_blank(lines[j])) j++;
            for (size_t k = i; k < j; k++) {
                if (c->opts->safe) buf_put_escaped(out, lines[k].s, lines[k].n);
                else buf_put(out, lines[k].s, lines[k].n);
                buf_putc(out, '\n');
            }
            i = j;
            continue;
        }

        /* Paragraph (possibly a setext heading). */
        size_t j = i + 1;
        int setext = 0;
        while (j < n && !is_blank(lines[j])) {
            Line t = trim(lines[j]);
            if (indent_of(lines[j]) <= 3 && t.n) {
                size_t k = 0;
                while (k < t.n && t.s[k] == t.s[0]) k++;
                if (k == t.n && (t.s[0] == '=' || t.s[0] == '-')) {
                    setext = t.s[0] == '=' ? 1 : 2;
                    break;
                }
            }
            if (interrupts_paragraph(lines[j])) break;
            j++;
        }
        Buf text;
        buf_init(&text);
        for (size_t k = i; k < j; k++) {
            Line t = skip(lines[k], indent_of(lines[k]));
            if (k + 1 < j) {
                buf_put(&text, t.s, t.n);
                buf_putc(&text, '\n');
            } else {
                buf_put(&text, trim(t).s, trim(t).n); /* last line: trailing spaces aren't a hard break */
            }
        }
        if (setext) {
            Line h = {text.data, text.len};
            emit_heading(c, setext, h, out);
            j++;
        } else {
            if (!tight) buf_puts(out, "<p>");
            render_inline(c, text.data, text.len, out);
            buf_puts(out, tight ? "\n" : "</p>\n");
        }
        buf_free(&text);
        i = j;
    }
}

/* ---- inline parser ------------------------------------------------------------------------------ */

static int is_entity(const char *s, size_t n) {
    /* &name; or &#123; or &#x1F; */
    size_t i = 1;
    if (i < n && s[i] == '#') {
        i++;
        if (i < n && (s[i] == 'x' || s[i] == 'X')) i++;
        size_t st = i;
        while (i < n && isxdigit((unsigned char)s[i]) && i - st < 8) i++;
        return i > st && i < n && s[i] == ';' ? (int)(i + 1) : 0;
    }
    size_t st = i;
    while (i < n && isalnum((unsigned char)s[i]) && i - st < 32) i++;
    return i > st && i < n && s[i] == ';' ? (int)(i + 1) : 0;
}

static void put_text(Buf *out, const char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        int e;
        if (s[i] == '&' && (e = is_entity(s + i, n - i))) {
            buf_put(out, s + i, (size_t)e);
            i += (size_t)e;
        } else {
            buf_put_escaped(out, s + i, 1);
            i++;
        }
    }
}

static int unsafe_url(const char *u, size_t n) {
    while (n && *u == ' ') u++, n--;
    const char *bad[] = {"javascript:", "vbscript:", "data:"};
    for (size_t k = 0; k < 3; k++) {
        size_t bl = strlen(bad[k]);
        if (n >= bl) {
            size_t m = 0;
            while (m < bl && tolower((unsigned char)u[m]) == bad[k][m]) m++;
            if (m == bl) return !(k == 2 && n >= 11 && strncmp(u, "data:image/", 11) == 0);
        }
    }
    return 0;
}

static void put_url(Ctx *c, Buf *out, const char *u, size_t n) {
    if (c->opts->safe && unsafe_url(u, n)) {
        buf_puts(out, "#");
        return;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)u[i];
        if (ch == '\\' && i + 1 < n && is_punct(u[i + 1])) continue; /* backslash escape in URL */
        if (ch == ' ') buf_puts(out, "%20");
        else if (ch == '&') buf_puts(out, "&amp;");
        else if (ch == '"') buf_puts(out, "%22");
        else if (ch == '<') buf_puts(out, "%3C");
        else if (ch == '>') buf_puts(out, "%3E");
        else buf_putc(out, (char)ch);
    }
}

/* Finds the end of a code span starting at s[i] (a run of k backticks). Returns
 * the index after the closing run, or 0. Sets cs and ce to the content bounds. */
static size_t code_span(const char *s, size_t n, size_t i, size_t *cs, size_t *ce) {
    size_t k = 0;
    while (i + k < n && s[i + k] == '`') k++;
    size_t j = i + k;
    while (j < n) {
        if (s[j] == '`') {
            size_t r = 0;
            while (j + r < n && s[j + r] == '`') r++;
            if (r == k) {
                *cs = i + k;
                *ce = j;
                return j + r;
            }
            j += r;
        } else {
            j++;
        }
    }
    return 0;
}

/* Matching ']' for '[' at s[i], honouring nesting, escapes and code spans. */
static size_t match_bracket(const char *s, size_t n, size_t i) {
    int depth = 0;
    for (size_t j = i; j < n; j++) {
        if (s[j] == '\\') {
            j++;
            continue;
        }
        if (s[j] == '`') {
            size_t a, b, e = code_span(s, n, j, &a, &b);
            if (e) {
                j = e - 1;
                continue;
            }
        }
        if (s[j] == '[') depth++;
        else if (s[j] == ']' && --depth == 0) return j;
    }
    return 0;
}

/* Parses "(url "title")" at s[i]. Returns index after ')' or 0. */
static size_t link_dest(const char *s, size_t n, size_t i, size_t *us, size_t *ue, size_t *ts, size_t *te) {
    if (i >= n || s[i] != '(') return 0;
    size_t j = i + 1;
    while (j < n && s[j] == ' ') j++;
    *ts = *te = 0;
    if (j < n && s[j] == '<') {
        *us = ++j;
        while (j < n && s[j] != '>' && s[j] != '\n') j++;
        if (j >= n || s[j] != '>') return 0;
        *ue = j++;
    } else {
        *us = j;
        int parens = 0;
        while (j < n && s[j] != ' ' && s[j] != '\n') {
            if (s[j] == '\\' && j + 1 < n) {
                j += 2;
                continue;
            }
            if (s[j] == '(') parens++;
            if (s[j] == ')') {
                if (parens == 0) break;
                parens--;
            }
            j++;
        }
        *ue = j;
    }
    while (j < n && (s[j] == ' ' || s[j] == '\n')) j++;
    if (j < n && (s[j] == '"' || s[j] == '\'')) {
        char q = s[j++];
        *ts = j;
        while (j < n && s[j] != q) j++;
        if (j >= n) return 0;
        *te = j++;
        while (j < n && s[j] == ' ') j++;
    }
    if (j >= n || s[j] != ')') return 0;
    return j + 1;
}

/* Finds a closing delimiter run of exactly `k` chars `ch` for emphasis that
 * opened at s[from]. Skips nested runs of other lengths, code spans and escapes. */
static size_t find_closer(const char *s, size_t n, size_t from, char ch, size_t k) {
    for (size_t j = from; j < n; j++) {
        if (s[j] == '\\') {
            j++;
            continue;
        }
        if (s[j] == '`') {
            size_t a, b, e = code_span(s, n, j, &a, &b);
            if (e) {
                j = e - 1;
                continue;
            }
        }
        if (s[j] == ch) {
            size_t r = 0;
            while (j + r < n && s[j + r] == ch) r++;
            int can_close = j > from && s[j - 1] != ' ' && s[j - 1] != '\n';
            if (ch == '_' && j + r < n && isalnum((unsigned char)s[j + r])) can_close = 0;
            if (can_close && r == k) return j;
            if (can_close && r == 3 && k <= 2) return j + (3 - k); /* "***" closes "*" + "**" */
            j += r - 1;
        }
    }
    return 0;
}

static void render_inline(Ctx *c, const char *s, size_t n, Buf *out) {
    size_t i = 0, text_start = 0;
#define FLUSH() put_text(out, s + text_start, i - text_start)
    c->depth++;
    if (c->depth > MAX_DEPTH * 4) { /* runaway nesting: emit as text */
        put_text(out, s, n);
        c->depth--;
        return;
    }
    while (i < n) {
        char ch = s[i];

        if (ch == '\\' && i + 1 < n && (is_punct(s[i + 1]) || s[i + 1] == '\n')) {
            FLUSH();
            if (s[i + 1] == '\n') buf_puts(out, "<br />\n");
            else buf_put_escaped(out, s + i + 1, 1);
            i += 2;
            text_start = i;
            continue;
        }
        if (ch == '\n') {
            /* two trailing spaces = hard line break */
            size_t sp = 0;
            while (sp < i - text_start && s[i - 1 - sp] == ' ') sp++;
            size_t keep = i;
            i -= sp;
            FLUSH();
            i = keep;
            buf_puts(out, sp >= 2 ? "<br />\n" : "\n");
            i++;
            text_start = i;
            continue;
        }
        if (ch == '`') {
            size_t cs, ce, end = code_span(s, n, i, &cs, &ce);
            if (end) {
                FLUSH();
                /* strip one leading+trailing space if both present and content isn't all spaces */
                if (ce - cs >= 2 && s[cs] == ' ' && s[ce - 1] == ' ') {
                    size_t k = cs;
                    while (k < ce && s[k] == ' ') k++;
                    if (k < ce) cs++, ce--;
                }
                buf_puts(out, "<code>");
                for (size_t k = cs; k < ce; k++) buf_put_escaped(out, s[k] == '\n' ? " " : s + k, 1);
                buf_puts(out, "</code>");
                i = end;
                text_start = i;
                continue;
            }
            size_t k = 0;
            while (i + k < n && s[i + k] == '`') k++;
            i += k; /* unmatched backticks are literal */
            continue;
        }
        if (ch == '<') {
            /* autolink <https://...> or <user@host> */
            size_t j = i + 1;
            while (j < n && s[j] != '>' && s[j] != ' ' && s[j] != '<' && s[j] != '\n') j++;
            if (j < n && s[j] == '>' && j > i + 1) {
                const char *u = s + i + 1;
                size_t ul = j - i - 1;
                const char *colon = memchr(u, ':', ul);
                const char *at = memchr(u, '@', ul);
                if (colon && colon > u && isalpha((unsigned char)u[0])) {
                    FLUSH();
                    buf_puts(out, "<a href=\"");
                    put_url(c, out, u, ul);
                    buf_puts(out, "\">");
                    put_text(out, u, ul);
                    buf_puts(out, "</a>");
                    i = j + 1;
                    text_start = i;
                    continue;
                }
                if (at && at > u && !colon) {
                    FLUSH();
                    buf_puts(out, "<a href=\"mailto:");
                    put_url(c, out, u, ul);
                    buf_puts(out, "\">");
                    put_text(out, u, ul);
                    buf_puts(out, "</a>");
                    i = j + 1;
                    text_start = i;
                    continue;
                }
            }
            /* inline raw HTML tag */
            if (!c->opts->safe && i + 1 < n && (isalpha((unsigned char)s[i + 1]) || s[i + 1] == '/')) {
                const char *gt = memchr(s + i, '>', n - i);
                if (gt) {
                    FLUSH();
                    size_t len = (size_t)(gt - (s + i)) + 1;
                    buf_put(out, s + i, len);
                    i += len;
                    text_start = i;
                    continue;
                }
            }
        }
        if (ch == '[' || (ch == '!' && i + 1 < n && s[i + 1] == '[')) {
            int image = ch == '!';
            size_t open = i + (size_t)image;
            size_t close = match_bracket(s, n, open);
            size_t us, ue, ts, te, end;
            if (close && (end = link_dest(s, n, close + 1, &us, &ue, &ts, &te))) {
                FLUSH();
                if (image) {
                    buf_puts(out, "<img src=\"");
                    put_url(c, out, s + us, ue - us);
                    buf_puts(out, "\" alt=\"");
                    put_text(out, s + open + 1, close - open - 1);
                    buf_putc(out, '"');
                    if (te > ts) {
                        buf_puts(out, " title=\"");
                        put_text(out, s + ts, te - ts);
                        buf_putc(out, '"');
                    }
                    buf_puts(out, " />");
                } else {
                    buf_puts(out, "<a href=\"");
                    put_url(c, out, s + us, ue - us);
                    buf_putc(out, '"');
                    if (te > ts) {
                        buf_puts(out, " title=\"");
                        put_text(out, s + ts, te - ts);
                        buf_putc(out, '"');
                    }
                    buf_putc(out, '>');
                    render_inline(c, s + open + 1, close - open - 1, out);
                    buf_puts(out, "</a>");
                }
                i = end;
                text_start = i;
                continue;
            }
        }
        if (ch == '~' && i + 1 < n && s[i + 1] == '~' && i + 2 < n && s[i + 2] != ' ' && s[i + 2] != '~') {
            for (size_t j = i + 2; j + 1 < n; j++) {
                if (s[j] == '~' && s[j + 1] == '~' && s[j - 1] != ' ') {
                    FLUSH();
                    buf_puts(out, "<del>");
                    render_inline(c, s + i + 2, j - i - 2, out);
                    buf_puts(out, "</del>");
                    i = j + 2;
                    text_start = i;
                    goto next;
                }
            }
        }
        if (ch == '*' || ch == '_') {
            size_t k = 0;
            while (i + k < n && s[i + k] == ch) k++;
            int left_flanking = i + k < n && s[i + k] != ' ' && s[i + k] != '\n';
            if (ch == '_' && i > 0 && isalnum((unsigned char)s[i - 1])) left_flanking = 0; /* snake_case */
            if (left_flanking && k >= 3) {
                size_t j = find_closer(s, n, i + 3, ch, 3);
                if (j) {
                    FLUSH();
                    buf_puts(out, "<em><strong>");
                    render_inline(c, s + i + 3, j - i - 3, out);
                    buf_puts(out, "</strong></em>");
                    i = j + 3;
                    text_start = i;
                    continue;
                }
            }
            if (left_flanking && k >= 2) {
                size_t j = find_closer(s, n, i + 2, ch, 2);
                if (j) {
                    FLUSH();
                    buf_puts(out, "<strong>");
                    render_inline(c, s + i + 2, j - i - 2, out);
                    buf_puts(out, "</strong>");
                    i = j + 2;
                    text_start = i;
                    continue;
                }
            }
            if (left_flanking) {
                size_t j = find_closer(s, n, i + 1, ch, 1);
                if (j) {
                    FLUSH();
                    buf_puts(out, "<em>");
                    render_inline(c, s + i + 1, j - i - 1, out);
                    buf_puts(out, "</em>");
                    i = j + 1;
                    text_start = i;
                    continue;
                }
            }
            i += k; /* literal delimiter run */
            continue;
        }
        i++;
    next:;
    }
    FLUSH();
    c->depth--;
#undef FLUSH
}

/* ---- entry point ------------------------------------------------------------------------ */

char *md_to_html(const char *input, size_t len, const MdOptions *opts) {
    static const MdOptions defaults = {0, 0, 0};
    Ctx c = {opts ? opts : &defaults, 0, NULL, 0, 0};

    /* Normalise: expand tabs (stop 4), drop CR, replace NUL. */
    Buf norm;
    buf_init(&norm);
    size_t col = 0;
    for (size_t i = 0; i < len; i++) {
        char ch = input[i];
        if (ch == '\r') continue;
        if (ch == '\t') {
            do buf_putc(&norm, ' '), col++;
            while (col % 4);
            continue;
        }
        if (ch == '\0') {
            buf_puts(&norm, "\xEF\xBF\xBD"); /* U+FFFD */
            col++;
            continue;
        }
        buf_putc(&norm, ch);
        col = ch == '\n' ? 0 : col + 1;
    }
    char *text = buf_detach(&norm);
    size_t tlen = strlen(text);

    size_t nlines = 1;
    for (size_t i = 0; i < tlen; i++) nlines += text[i] == '\n';
    Line *lines = malloc(nlines * sizeof *lines);
    if (!lines) abort();
    size_t n = 0, start = 0;
    for (size_t i = 0; i <= tlen; i++) {
        if (i == tlen || text[i] == '\n') {
            if (i == tlen && i == start && n > 0) break; /* no empty line after a final newline */
            lines[n].s = text + start;
            lines[n].n = i - start;
            n++;
            start = i + 1;
        }
    }

    Buf body;
    buf_init(&body);
    parse_blocks(&c, lines, n, &body, 0);

    Buf out;
    buf_init(&out);
    if (c.opts->toc && c.nheadings) {
        buf_puts(&out, "<nav class=\"toc\">\n<ul>\n");
        for (size_t h = 0; h < c.nheadings; h++) {
            buf_printf(&out, "<li class=\"toc-h%d\"><a href=\"#%s\">%s</a></li>\n", c.headings[h].level,
                       c.headings[h].id, c.headings[h].html);
        }
        buf_puts(&out, "</ul>\n</nav>\n");
    }
    if (body.len) buf_put(&out, body.data, body.len);

    for (size_t h = 0; h < c.nheadings; h++) free(c.headings[h].id), free(c.headings[h].html);
    free(c.headings);
    buf_free(&body);
    free(lines);
    free(text);
    return buf_detach(&out);
}
