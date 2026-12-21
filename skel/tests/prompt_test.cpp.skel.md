---
role: test
stamp: source 43c5bb39, stand-in 6ea1a7fe
---
# module: prompt_test

Rendering a prompt draws its label and the rest of the bar in the `status` look, and the text being edited, with one cell after it where the cursor sits at its end, in the document's text look (`text` on the `page`), neither bold nor reversed; the cursor is placed after the text; Select All draws the text in the `selection` look; the find bar's field is drawn the same way.

- **Owns:** test fixtures only.
- **Access:** run by CTest.
- **Required:** conditional — when `MOD_BUILD_TESTS` is ON.
- **Failure modes:** none.
- **Depends on:** [Prompt](../src/ui/prompt.hpp.skel.md#class-prompt)
- **Depends on:** [Screen](../src/ui/screen.hpp.skel.md#class-screen)
- **Unknowns:** none
- **Referred by:** [tests/CMakeLists.txt](./CMakeLists.txt.skel.md)
