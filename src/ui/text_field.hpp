#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "ui/input.hpp"
#include "ui/screen.hpp"

namespace mod {

// A one-line text input. Main thread.
class TextField {
public:
    explicit TextField(std::string initial = {});

    // True when the key edited or moved inside the field. Left at the start and Right at
    // the end return false, so that a dialog can move its focus.
    bool handle_key(const KeyEvent& key);
    // Pasted text, with line breaks removed.
    void insert(std::string_view bytes);

    // Select All: the whole text is selected, and shown so, until the next key. Typing or a paste
    // replaces it, Backspace or Delete empties the field, and a movement ends the selection.
    void select_all() noexcept { all_ = !text_.empty(); }
    bool all_selected() const noexcept { return all_; }
    void deselect() noexcept { all_ = false; }

    const std::string& text() const noexcept { return text_; }
    void set_text(std::string text);
    bool at_start() const noexcept { return cursor_ == 0; }
    bool at_end() const noexcept { return cursor_ == text_.size(); }

    // `ghost`, when given, is drawn in `ghost_attr` just after the text, as far as the width
    // allows: a suggestion that is not part of the text.
    void render(Screen& screen, int row, int col, int width, Attr attr, bool focused, std::string_view ghost = {}, Attr ghost_attr = {});

private:
    std::size_t next_cluster(std::size_t pos) const;
    std::size_t prev_cluster(std::size_t pos) const;

    std::string text_;
    std::size_t cursor_ = 0;  // byte offset, on a cluster boundary
    int scroll_ = 0;          // display columns hidden on the left
    bool all_ = false;        // the whole text is selected (select_all)
};

}  // namespace mod
