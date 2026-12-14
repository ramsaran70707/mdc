/* Test runner: each case is Markdown input and the exact expected HTML. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "markdown.h"

static int passed, failed;

static void check_opts(const char *name, const char *md, const char *expected, MdOptions opts) {
    char *got = md_to_html(md, strlen(md), &opts);
    if (strcmp(got, expected) == 0) {
        passed++;
    } else {
        failed++;
        printf("FAIL %s\n--- input ---\n%s\n--- expected ---\n%s--- got ---\n%s\n\n", name, md, expected, got);
    }
    free(got);
}

static void check(const char *name, const char *md, const char *expected) {
    MdOptions o = {0, 0, 0};
    check_opts(name, md, expected, o);
}

static void blocks(void) {
    check("paragraphs", "Hello\nworld\n\nSecond", "<p>Hello\nworld</p>\n<p>Second</p>\n");
    check("atx headings", "# One\n### Three ###\n####### seven", "<h1>One</h1>\n<h3>Three</h3>\n<p>####### seven</p>\n");
    check("heading needs space", "#hashtag", "<p>#hashtag</p>\n");
    check("setext headings", "Title\n=====\nSub\n---", "<h1>Title</h1>\n<h2>Sub</h2>\n");
    check("thematic breaks", "***\n- - -\n___", "<hr />\n<hr />\n<hr />\n");
    check("fenced code", "```c\nint x = 1 < 2;\n```", "<pre><code class=\"language-c\">int x = 1 &lt; 2;\n</code></pre>\n");
    check("tilde fence keeps backticks", "~~~\n```\n~~~", "<pre><code>```\n</code></pre>\n");
    check("unclosed fence runs to end", "```\ncode", "<pre><code>code\n</code></pre>\n");
    check("indented code", "    a\n      b\n\n    c\n\npara",
          "<pre><code>a\n  b\n\nc\n</code></pre>\n<p>para</p>\n");
    check("tabs expand", "\tcode", "<pre><code>code\n</code></pre>\n");
    check("blockquote", "> quote\n> more\n\n> second", "<blockquote>\n<p>quote\nmore</p>\n</blockquote>\n"
          "<blockquote>\n<p>second</p>\n</blockquote>\n");
    check("nested blockquote", "> a\n>> b", "<blockquote>\n<p>a</p>\n<blockquote>\n<p>b</p>\n</blockquote>\n</blockquote>\n");
    check("lazy continuation", "> a\nb", "<blockquote>\n<p>a\nb</p>\n</blockquote>\n");
    check("heading interrupts paragraph", "text\n# H", "<p>text</p>\n<h1>H</h1>\n");
    check("crlf input", "a\r\nb\r\n", "<p>a\nb</p>\n");
}

static void lists(void) {
    check("tight bullet list", "- a\n- b\n- c", "<ul>\n<li>a</li>\n<li>b</li>\n<li>c</li>\n</ul>\n");
    check("loose list", "- a\n\n- b", "<ul>\n<li>\n<p>a</p>\n</li>\n<li>\n<p>b</p>\n</li>\n</ul>\n");
    check("ordered with start", "3. x\n4. y", "<ol start=\"3\">\n<li>x</li>\n<li>y</li>\n</ol>\n");
    check("paren delimiter", "1) x", "<ol>\n<li>x</li>\n</ol>\n");
    check("nested lists", "- a\n  - b\n    - c\n- d",
          "<ul>\n<li>a\n<ul>\n<li>b\n<ul>\n<li>c</li>\n</ul>\n</li>\n</ul>\n</li>\n<li>d</li>\n</ul>\n");
    check("ordered inside bullet", "- a\n  1. one\n  2. two",
          "<ul>\n<li>a\n<ol>\n<li>one</li>\n<li>two</li>\n</ol>\n</li>\n</ul>\n");
    check("changing bullet starts a new list", "- a\n* b", "<ul>\n<li>a</li>\n</ul>\n<ul>\n<li>b</li>\n</ul>\n");
    check("multi-paragraph item", "1. first\n\n   more\n2. next",
          "<ol>\n<li>\n<p>first</p>\n<p>more</p>\n</li>\n<li>\n<p>next</p>\n</li>\n</ol>\n");
    check("code in list item", "- item\n\n  ```\n  x\n  ```",
          "<ul>\n<li>\n<p>item</p>\n<pre><code>x\n</code></pre>\n</li>\n</ul>\n");
    check("task list", "- [ ] todo\n- [x] done",
          "<ul>\n<li><input type=\"checkbox\" disabled /> todo</li>\n"
          "<li><input type=\"checkbox\" checked disabled /> done</li>\n</ul>\n");
    check("number not at start of line isn't a list", "2024. was a year", "<ol start=\"2024\">\n<li>was a year</li>\n</ol>\n");
    check("list after paragraph", "Intro:\n- a\n- b", "<p>Intro:</p>\n<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n");
}

static void inlines(void) {
    check("emphasis", "*em* _em_ **strong** __strong__", "<p><em>em</em> <em>em</em> <strong>strong</strong> <strong>strong</strong></p>\n");
    check("strong emphasis", "***both***", "<p><em><strong>both</strong></em></p>\n");
    check("nested emphasis", "*a **b** c*", "<p><em>a <strong>b</strong> c</em></p>\n");
    check("intraword underscore", "snake_case_name", "<p>snake_case_name</p>\n");
    check("intraword star", "un*frigging*believable", "<p>un<em>frigging</em>believable</p>\n");
    check("spaces don't open emphasis", "a * b * c", "<p>a * b * c</p>\n");
    check("unmatched", "**not closed", "<p>**not closed</p>\n");
    check("strikethrough", "~~gone~~", "<p><del>gone</del></p>\n");
    check("code span", "use `a < b` here", "<p>use <code>a &lt; b</code> here</p>\n");
    check("double backtick code", "``a ` b``", "<p><code>a ` b</code></p>\n");
    check("emphasis not parsed in code", "`*x*`", "<p><code>*x*</code></p>\n");
    check("link", "[site](https://example.com \"Title\")",
          "<p><a href=\"https://example.com\" title=\"Title\">site</a></p>\n");
    check("link with emphasis", "[**bold** link](/x)", "<p><a href=\"/x\"><strong>bold</strong> link</a></p>\n");
    check("link with parens in url", "[w](https://en.wikipedia.org/wiki/C_(language))",
          "<p><a href=\"https://en.wikipedia.org/wiki/C_(language)\">w</a></p>\n");
    check("image", "![alt text](img.png)", "<p><img src=\"img.png\" alt=\"alt text\" /></p>\n");
    check("not a link", "[brackets] (spaced)", "<p>[brackets] (spaced)</p>\n");
    check("autolink", "<https://a.b/c?d=1&e=2>",
          "<p><a href=\"https://a.b/c?d=1&amp;e=2\">https://a.b/c?d=1&amp;e=2</a></p>\n");
    check("email autolink", "<me@example.com>", "<p><a href=\"mailto:me@example.com\">me@example.com</a></p>\n");
    check("escapes", "\\*not em\\* \\# \\[x]", "<p>*not em* # [x]</p>\n");
    check("html escaping", "a < b && c > \"d\"", "<p>a &lt; b &amp;&amp; c &gt; &quot;d&quot;</p>\n");
    check("entities preserved", "&copy; &#169; &amp", "<p>&copy; &#169; &amp;amp</p>\n");
    check("hard break", "line one  \nline two", "<p>line one<br />\nline two</p>\n");
    check("backslash break", "a\\\nb", "<p>a<br />\nb</p>\n");
    check("inline html", "x <span class=\"y\">z</span>", "<p>x <span class=\"y\">z</span></p>\n");
}

static void tables(void) {
    check("table", "| a | b |\n|---|:-:|\n| 1 | **2** |",
          "<table>\n<thead>\n<tr>\n<th>a</th>\n<th style=\"text-align: center\">b</th>\n</tr>\n</thead>\n"
          "<tbody>\n<tr>\n<td>1</td>\n<td style=\"text-align: center\"><strong>2</strong></td>\n</tr>\n</tbody>\n</table>\n");
    check("table without outer pipes", "x | y\n--: | :--\n1 | 2",
          "<table>\n<thead>\n<tr>\n<th style=\"text-align: right\">x</th>\n<th style=\"text-align: left\">y</th>\n</tr>\n"
          "</thead>\n<tbody>\n<tr>\n<td style=\"text-align: right\">1</td>\n<td style=\"text-align: left\">2</td>\n</tr>\n"
          "</tbody>\n</table>\n");
    check("escaped pipe in cell", "| a |\n|---|\n| x \\| y |",
          "<table>\n<thead>\n<tr>\n<th>a</th>\n</tr>\n</thead>\n<tbody>\n<tr>\n<td>x | y</td>\n</tr>\n</tbody>\n</table>\n");
    check("mismatched delimiter isn't a table", "| a | b |\n|---|\n", "<p>| a | b |\n|---|</p>\n");
}

static void options(void) {
    MdOptions ids = {1, 0, 0};
    check_opts("heading ids are deduplicated", "# Intro\n## Intro\n## Hello, World!",
               "<h1 id=\"intro\">Intro</h1>\n<h2 id=\"intro-1\">Intro</h2>\n<h2 id=\"hello-world\">Hello, World!</h2>\n",
               ids);
    MdOptions toc = {0, 1, 0};
    check_opts("table of contents", "# A\n## *B*", "<nav class=\"toc\">\n<ul>\n<li class=\"toc-h1\"><a href=\"#a\">A</a></li>\n"
               "<li class=\"toc-h2\"><a href=\"#b\"><em>B</em></a></li>\n</ul>\n</nav>\n<h1 id=\"a\">A</h1>\n"
               "<h2 id=\"b\"><em>B</em></h2>\n", toc);
    MdOptions safe = {0, 0, 1};
    check_opts("safe mode escapes html", "<script>alert(1)</script>",
               "&lt;script&gt;alert(1)&lt;/script&gt;\n", safe);
    check_opts("safe mode neutralises javascript links", "[x](javascript:alert(1)) [y](JaVaScRiPt:z)",
               "<p><a href=\"#\">x</a> <a href=\"#\">y</a></p>\n", safe);
    check_opts("safe mode inline html", "a <img src=x onerror=alert(1)> b",
               "<p>a &lt;img src=x onerror=alert(1)&gt; b</p>\n", safe);
}

/* Random and adversarial input must never crash (run under ASan with `make asan`). */
static void stress(int iterations) {
    const char *atoms[] = {"*", "**", "_", "`", "``", "[", "]", "(", ")", "!", "<", ">", "#", "-", "+", "1.", "|",
                           "~~", "\\", "\n", "\n\n", " ", "    ", "\t", "a", "word", "&amp;", "&", ":", "---", "```",
                           "> ", "- [ ] ", "http://x", "\"", "'", "\r\n", "<div>", "=", "\xC3\xA9"};
    size_t natoms = sizeof atoms / sizeof *atoms;
    unsigned seed = 12345;
    for (int it = 0; it < iterations; it++) {
        char buf[4096];
        size_t len = 0;
        seed = seed * 1103515245u + 12345u;
        int parts = (int)(seed >> 16) % 200;
        for (int p = 0; p < parts; p++) {
            seed = seed * 1103515245u + 12345u;
            const char *a = atoms[(seed >> 16) % natoms];
            size_t al = strlen(a);
            if (len + al >= sizeof buf) break;
            memcpy(buf + len, a, al);
            len += al;
        }
        MdOptions o = {(int)(seed & 1), (int)((seed >> 1) & 1), (int)((seed >> 2) & 1)};
        free(md_to_html(buf, len, &o));
    }
    /* Deep nesting must not overflow the stack. */
    char deep[20001];
    memset(deep, '>', 20000);
    deep[20000] = '\0';
    free(md_to_html(deep, 20000, NULL));
    memset(deep, '[', 20000);
    free(md_to_html(deep, 20000, NULL));
    for (int i = 0; i < 20000; i += 2) deep[i] = ' ', deep[i + 1] = '-';
    free(md_to_html(deep, 20000, NULL));
    for (int i = 0; i < 20000; i++) deep[i] = "*_"[i % 2];
    free(md_to_html(deep, 20000, NULL));
    passed++;
}

int main(int argc, char **argv) {
    int heavy = argc > 1 && strcmp(argv[1], "--stress") == 0;
    blocks();
    lists();
    inlines();
    tables();
    options();
    stress(heavy ? 20000 : 2000);
    printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
