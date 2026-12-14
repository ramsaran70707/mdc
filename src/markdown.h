#ifndef MDC_MARKDOWN_H
#define MDC_MARKDOWN_H

#include <stddef.h>

typedef struct {
    int heading_ids;   /* add id="slug" to headings */
    int toc;           /* emit a table of contents before the document */
    int safe;          /* drop raw HTML and javascript: URLs */
} MdOptions;

/*
 * Converts Markdown to an HTML fragment. Returns a malloc'd NUL-terminated
 * string the caller must free. Never returns NULL (aborts on out-of-memory).
 *
 * Supported: ATX and setext headings, paragraphs, hard breaks, emphasis,
 * strong, strikethrough, inline code, fenced code blocks with language,
 * indented code blocks, block quotes, nested ordered/unordered lists, task
 * lists, thematic breaks, links, images, autolinks, GFM tables, backslash
 * escapes and HTML escaping.
 */
char *md_to_html(const char *input, size_t len, const MdOptions *opts);

#endif
