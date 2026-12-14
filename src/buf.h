#ifndef MDC_BUF_H
#define MDC_BUF_H

#include <stddef.h>

/* A growable byte buffer. All functions abort on allocation failure. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

void buf_init(Buf *b);
void buf_free(Buf *b);
void buf_grow(Buf *b, size_t extra);
void buf_put(Buf *b, const char *s, size_t n);
void buf_puts(Buf *b, const char *s);
void buf_putc(Buf *b, char c);
void buf_printf(Buf *b, const char *fmt, ...);
/* Appends text with &, <, >, " escaped for HTML. */
void buf_put_escaped(Buf *b, const char *s, size_t n);
/* Returns the NUL-terminated contents and resets the buffer (caller frees). */
char *buf_detach(Buf *b);

#endif
