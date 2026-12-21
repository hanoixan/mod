---
role: product
stamp: source ae99cf26, stand-in 6d724582
---
# resource: colors.md

A page of the user manual, `docs/manual/`, in plain Markdown with relative links only. Installed to `<prefix>/share/mod/doc/` by [CMakeLists.txt](../../CMakeLists.txt.skel.md).

Contents: the Colors editor (keys, samples, `*`), color specs (every word, the 16-color rule and why), a table of **every** color name with what it colors and its default, under the editor's five headings (Code (language servers) explained as the token kinds every language server reports, five of them also used by mod's own syntax coloring) (the merge colors: mergeBanner for a conflict's marker lines, and yours', theirs' and both's insertions and deletions, each a color name), the modifiers and how they combine, darkness (normal and night alike; paper's table of how each color turns around, your own colors included, and the flags kept; vt100's fallbacks), the `colors` member of settings.json with an example, and a note that the terminal's own palette decides the actual shades.

- **Required:** optional — the editor works without its manual.
- **Failure modes:** the page drifts from the code; [docs_test](../../tests/docs_test.cpp.skel.md) checks that it names every color name in backticks.
- **Depends on:** [color_names](../../src/ui/theme.hpp.skel.md#function-color_names)
- **Unknowns:** none
- **Referred by:** [CMakeLists.txt](../../CMakeLists.txt.skel.md)
- **Referred by:** [docs_test](../../tests/docs_test.cpp.skel.md)
