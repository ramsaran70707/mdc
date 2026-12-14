# mdc

A fast, **dependency-free Markdown to HTML compiler** written in C11. It covers the everyday CommonMark syntax plus GitHub-style tables, task lists and strikethrough, and has a safe mode for untrusted input. The whole compiler is about 1,300 lines of C, tested with AddressSanitizer and UndefinedBehaviorSanitizer against random and adversarial input.

![Rendered output](docs/screenshot.png)

*`docs/sample.md` rendered with `mdc -s --toc docs/sample.md`*

## Features

| Blocks | Inlines | Extras |
|---|---|---|
| ATX (`#`) and setext (`===`) headings | `*em*`, `**strong**`, `***both***` | GFM tables with column alignment |
| Paragraphs, hard line breaks | `` `code` `` and ``` `` co`de `` ``` | Task lists `- [x]` |
| Fenced code (` ``` ` / `~~~`) with language class | `[links](url "title")`, `![images](src)` | `~~strikethrough~~` |
| Indented code blocks | `<https://autolinks>`, `<me@mail.com>` | Heading ids and table of contents |
| Nested block quotes (with lazy continuation) | Backslash escapes, HTML entities | `--safe` mode for untrusted input |
| Nested ordered/unordered lists, tight and loose | Inline HTML | Standalone page with built-in CSS |
| Thematic breaks, HTML blocks | Intraword `_` handling (`snake_case`) | |

## Build and use

```bash
make                         # builds ./mdc (any C11 compiler)
./mdc README.md > out.html
./mdc -s --toc notes.md -o notes.html    # full page with a table of contents
cat comment.md | ./mdc --safe            # untrusted input: escape HTML, block javascript: links
```

On Windows (or anywhere with CMake): `cmake -S . -B build && cmake --build build --config Release`.

| Option | |
|---|---|
| `-o FILE` | Write to a file instead of stdout |
| `-s`, `--standalone` | Complete HTML page with clean default styling |
| `-t`, `--title T` | Page title (defaults to the first heading) |
| `--toc` | Table of contents linked to the headings |
| `--ids` | `id` attributes on headings (deduplicated: `intro`, `intro-1`, …) |
| `--safe` | Escape raw HTML; replace `javascript:`, `vbscript:` and non-image `data:` URLs with `#` |

It can also be used as a library: `char *html = md_to_html(text, len, &opts);` (see `src/markdown.h`).

## How it works

The compiler works in two phases, the same split real CommonMark implementations use:

1. **Block parsing.** The input is normalised (tabs expanded, CRs removed) and split into an array of *line views*, each a pointer plus a length into one buffer. Container blocks such as block quotes and list items are parsed **recursively** by stripping their prefix (`> ` or the item's indentation) from each line. Since that only moves a pointer, nested structures cost no copying. List parsing finds item boundaries and indentation-based continuation lines, and decides whether the list is tight or loose.

2. **Inline parsing.** A single left-to-right scanner handles backslash escapes, code spans (matching backtick runs of equal length), autolinks, links and images (bracket matching that respects nesting, escapes and code), and emphasis. Emphasis uses delimiter-run rules: an opener must be left-flanking, `_` can't open or close inside a word, and closers skip nested runs of a different length, so `*a **b** c*` nests correctly.

**Robustness**
- All output goes through one growable buffer type, so there are no fixed-size output buffers
- Recursion depth is capped, so 20,000 nested `>` or `[` characters degrade to text instead of overflowing the stack
- NUL bytes in the input are replaced with U+FFFD

## Tests

```bash
make test     # 60 input → expected-HTML cases + a 2,000-iteration stress test
make asan     # the same tests plus 20,000 random documents under ASan + UBSan
```

The cases cover every feature above, plus edge cases such as unclosed fences, changing bullet characters, multi-paragraph list items, code inside list items, mismatched table delimiters, escaped pipes in cells, entity passthrough, heading id deduplication, and each safe-mode protection. CI builds with **gcc and clang using `-Werror`** on Linux and macOS, with **MSVC** on Windows, and runs the sanitizer job.

## Limitations

mdc implements the commonly used subset of CommonMark rather than every corner case of the spec. Reference-style links (`[text][ref]`) and footnotes are not supported yet, and would be good next steps.

## License

MIT
