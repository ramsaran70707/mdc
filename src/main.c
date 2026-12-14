/* mdc: command-line Markdown to HTML compiler. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "markdown.h"

static const char *USAGE =
    "usage: mdc [options] [input.md]   (reads stdin when no file is given)\n"
    "  -o FILE        write output to FILE instead of stdout\n"
    "  -s, --standalone  wrap the result in a complete HTML page\n"
    "  -t, --title T  page title for --standalone (default: first heading)\n"
    "  --toc          add a table of contents (implies --ids)\n"
    "  --ids          add id attributes to headings\n"
    "  --safe         escape raw HTML and neutralise javascript: links\n"
    "  -h, --help     show this help\n";

static const char *CSS =
    "body{max-width:760px;margin:40px auto;padding:0 20px;font:16px/1.6 system-ui,sans-serif;color:#1f2328}"
    "pre{background:#f6f8fa;padding:14px;border-radius:6px;overflow:auto}"
    "code{background:#f6f8fa;padding:2px 4px;border-radius:4px;font-size:90%}pre code{padding:0}"
    "blockquote{margin:0;padding:0 1em;color:#59636e;border-left:4px solid #d1d9e0}"
    "table{border-collapse:collapse}th,td{border:1px solid #d1d9e0;padding:6px 12px}"
    "img{max-width:100%}a{color:#0969da}.toc{background:#f6f8fa;padding:8px 16px;border-radius:6px}"
    ".toc ul{list-style:none;padding-left:0}.toc-h2{margin-left:1em}.toc-h3{margin-left:2em}"
    ".toc-h4,.toc-h5,.toc-h6{margin-left:3em}";

static char *read_all(FILE *f, size_t *len) {
    Buf b;
    buf_init(&b);
    char chunk[8192];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) buf_put(&b, chunk, n);
    *len = b.len;
    return buf_detach(&b);
}

/* Plain text of the first heading, used as the default page title. */
static void first_heading(const char *html, Buf *title) {
    const char *h = strstr(html, "<h1");
    if (!h) h = strstr(html, "<h2");
    if (!h) return;
    h = strchr(h, '>');
    if (!h) return;
    int in_tag = 0;
    for (h++; *h && strncmp(h, "</h", 3) != 0; h++) {
        if (*h == '<') in_tag = 1;
        else if (*h == '>') in_tag = 0;
        else if (!in_tag) buf_putc(title, *h);
    }
}

int main(int argc, char **argv) {
    MdOptions opts = {0, 0, 0};
    const char *in_path = NULL, *out_path = NULL, *title = NULL;
    int standalone = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            fputs(USAGE, stdout);
            return 0;
        } else if (!strcmp(a, "-o") && i + 1 < argc) {
            out_path = argv[++i];
        } else if (!strcmp(a, "-t") || !strcmp(a, "--title")) {
            if (i + 1 >= argc) break;
            title = argv[++i];
        } else if (!strcmp(a, "-s") || !strcmp(a, "--standalone")) {
            standalone = 1;
        } else if (!strcmp(a, "--toc")) {
            opts.toc = 1;
        } else if (!strcmp(a, "--ids")) {
            opts.heading_ids = 1;
        } else if (!strcmp(a, "--safe")) {
            opts.safe = 1;
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "mdc: unknown option %s\n\n%s", a, USAGE);
            return 2;
        } else if (!in_path) {
            in_path = a;
        } else {
            fprintf(stderr, "mdc: only one input file is supported\n");
            return 2;
        }
    }

    FILE *in = in_path ? fopen(in_path, "rb") : stdin;
    if (!in) {
        perror(in_path);
        return 1;
    }
    size_t len;
    char *src = read_all(in, &len);
    if (in != stdin) fclose(in);

    char *html = md_to_html(src, len, &opts);
    free(src);

    FILE *out = out_path ? fopen(out_path, "wb") : stdout;
    if (!out) {
        perror(out_path);
        free(html);
        return 1;
    }
    if (standalone) {
        Buf t;
        buf_init(&t);
        if (title) buf_puts(&t, title);
        else first_heading(html, &t);
        Buf esc;
        buf_init(&esc);
        if (t.len) buf_put_escaped(&esc, t.data, t.len);
        fprintf(out,
                "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
                "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
                "<title>%s</title>\n<style>%s</style>\n</head>\n<body>\n",
                esc.len ? esc.data : "Document", CSS);
        fputs(html, out);
        fputs("</body>\n</html>\n", out);
        buf_free(&t);
        buf_free(&esc);
    } else {
        fputs(html, out);
    }
    free(html);
    if (out != stdout && fclose(out) != 0) {
        perror(out_path);
        return 1;
    }
    return 0;
}
