# mdc demo

A **fast**, _dependency-free_ Markdown compiler written in C11. Supports `inline code`,
[links](https://example.com), ~~strikethrough~~ and more.

## Features

- [x] Tables, task lists and fenced code
- [ ] Footnotes (planned)
  1. nested
  2. lists

> Block quotes can contain **anything**,
> including lists:
> - like this

| Feature | Status |
|:--------|:------:|
| Tables  | ✓      |
| Safe mode | ✓    |

```c
int main(void) { return 0; }
```
