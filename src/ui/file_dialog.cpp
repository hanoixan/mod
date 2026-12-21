#include "ui/file_dialog.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <span>

#include "platform/fs.hpp"
#include "platform/path_text.hpp"
#include "text/utf8.hpp"
#include "ui/theme.hpp"

namespace fs = std::filesystem;

namespace mod {
namespace {

constexpr FocusZone kZones[] = {FocusZone::up,        FocusZone::home,      FocusZone::folder,        FocusZone::hidden,
                                FocusZone::filter,    FocusZone::sort_name, FocusZone::sort_size,     FocusZone::sort_modified,
                                FocusZone::list,      FocusZone::filename,  FocusZone::submit,        FocusZone::cancel};
constexpr int kZoneCount = static_cast<int>(sizeof kZones / sizeof kZones[0]);

// The parts as they are laid out, top to bottom, for Shift+arrows: each with where it
// starts across the dialog, in percent; -1 for one as wide as the dialog.
struct GridZone {
    FocusZone zone;
    int x;
};
constexpr GridZone kToolbar[] = {{FocusZone::up, 0}, {FocusZone::home, 5}, {FocusZone::folder, 12}, {FocusZone::hidden, 85}, {FocusZone::filter, 95}};
constexpr GridZone kHeaders[] = {{FocusZone::sort_name, 0}, {FocusZone::sort_size, 65}, {FocusZone::sort_modified, 85}};
constexpr GridZone kList[] = {{FocusZone::list, -1}};
constexpr GridZone kFile[] = {{FocusZone::filename, -1}};
constexpr GridZone kActions[] = {{FocusZone::submit, 0}, {FocusZone::cancel, 8}};
constexpr std::span<const GridZone> kGrid[] = {kToolbar, kHeaders, kList, kFile, kActions};

int zone_index(FocusZone z) {
    for (int i = 0; i < kZoneCount; ++i)
        if (kZones[i] == z) return i;
    return 0;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string strip(const std::string& s) {
    const auto b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t") - b + 1);
}

int text_cols(std::string_view s) {
    int cols = 0;
    for (std::size_t i = 0; i < s.size();) {
        const Decoded d = decode(std::as_bytes(std::span(s.data() + i, s.size() - i)));
        cols += std::max(0, display_width(d, static_cast<std::uint64_t>(cols), 1));
        i += std::max<std::size_t>(1, d.len);
    }
    return cols;
}

// The longest prefix of `s` that fits in `width` columns.
std::string fit(std::string_view s, int width) {
    int cols = 0;
    std::size_t i = 0;
    while (i < s.size()) {
        const Decoded d = decode(std::as_bytes(std::span(s.data() + i, s.size() - i)));
        const int w = std::max(0, display_width(d, static_cast<std::uint64_t>(cols), 1));
        if (cols + w > width) break;
        cols += w;
        i += std::max<std::size_t>(1, d.len);
    }
    return std::string(s.substr(0, i));
}

void print_right(Screen& screen, int row, int end_col, std::string_view text, Attr attr, int width_limit) {
    const std::string t = fit(text, width_limit);
    const int w = text_cols(t);
    screen.print(row, end_col - w, end_col, t, attr);
}

// The look of the File field's completion: its text's, dim instead of bold.
Attr lighter(Attr a) {
    a.flags = static_cast<std::uint8_t>((a.flags & ~kBold) | kDim);
    return a;
}

}  // namespace

FileDialog::FileDialog(FileDialogMode mode, fs::path initial_dir, std::string initial_filename, bool show_hidden)
    : mode_(mode), dir_(std::move(initial_dir)), show_hidden_(show_hidden), filename_(std::move(initial_filename)) {
    dir_ = fs::absolute(dir_).lexically_normal();
    refresh();
}

void FileDialog::refresh() {
    error_.clear();
    auto listing = list_directory(dir_, filter_, show_hidden_);
    if (listing) {
        entries_ = std::move(*listing);
        sort_entries(entries_, sort_col_, sort_asc_);
    } else {
        entries_.clear();
        error_ = listing.error().message;
    }
    selected_ = -1;
    scroll_ = 0;
    match_name_.clear();
    typed_.clear();  // another listing: F3 looks for what is typed next
    folder_field_.reset();
}

void FileDialog::navigate_to(const fs::path& path) {
    std::error_code ec;
    const fs::path abs = fs::absolute(path).lexically_normal();
    if (!fs::is_directory(abs, ec)) return;
    dir_ = abs.has_filename() ? abs : abs.parent_path();
    if (dir_.empty()) dir_ = "/";
    refresh();
}

void FileDialog::update_filename_from_selection() {
    match_name_.clear();
    if (selected_ >= 0 && selected_ < static_cast<int>(entries_.size()) && !entries_[static_cast<std::size_t>(selected_)].is_dir)
        filename_.set_text(entries_[static_cast<std::size_t>(selected_)].name);
}

void FileDialog::ensure_visible(int list_rows) {
    if (selected_ < 0) return;
    if (selected_ < scroll_) scroll_ = selected_;
    else if (selected_ >= scroll_ + list_rows) scroll_ = selected_ - list_rows + 1;
    scroll_ = std::max(0, scroll_);
}

void FileDialog::select(int index, int list_rows) {
    selected_ = index;
    update_filename_from_selection();
    ensure_visible(list_rows);
}

void FileDialog::jump_to_match(bool forward, bool from_current, int list_rows) {
    const int n = static_cast<int>(entries_.size());
    const std::string text = lower(typed_.empty() ? filename_.text() : typed_);
    if (text.empty() || n == 0) return;
    int start;
    if (from_current) start = selected_ >= 0 ? ((selected_ + (forward ? 1 : -1)) % n + n) % n : 0;
    else start = selected_ >= 0 ? selected_ : 0;
    const int step = forward ? 1 : -1;
    for (int k = 0; k < n; ++k) {
        const int idx = (((start + k * step) % n) + n) % n;
        if (lower(entries_[static_cast<std::size_t>(idx)].name).find(text) != std::string::npos) {
            select(idx, list_rows);  // as the arrows do: a file's name goes into the field
            return;
        }
    }
}

void FileDialog::search_field(int list_rows) {
    match_name_.clear();
    const std::string& text = filename_.text();
    typed_ = text;
    if (text.empty() || text.find_first_of("/\\") != std::string::npos) return;
    const std::string want = lower(text);
    int found = -1;
    bool prefix = false;
    for (int i = 0; i < static_cast<int>(entries_.size()); ++i) {
        const std::string name = lower(entries_[static_cast<std::size_t>(i)].name);
        if (name.starts_with(want)) {
            found = i;
            prefix = true;
            break;
        }
        if (found < 0 && name.find(want) != std::string::npos) found = i;
    }
    if (found < 0) return;
    selected_ = found;
    ensure_visible(list_rows);
    match_name_ = entries_[static_cast<std::size_t>(found)].name;
    match_prefix_ = prefix;
}

std::string FileDialog::completion() const {
    if (match_name_.empty() || focus_ != FocusZone::filename || !filename_.at_end()) return {};
    const std::string& text = filename_.text();
    if (match_prefix_) return text.size() < match_name_.size() ? match_name_.substr(text.size()) : std::string();
    return " → " + match_name_;
}

void FileDialog::move_focus(int delta) {
    leave_edit_modes();
    focus_ = kZones[(zone_index(focus_) + delta + kZoneCount) % kZoneCount];
}

bool FileDialog::move_focus_by_arrow(Key arrow) {
    int row = 0;
    int at = 0;
    for (int r = 0; r < static_cast<int>(std::size(kGrid)); ++r) {
        for (int i = 0; i < static_cast<int>(kGrid[r].size()); ++i) {
            if (kGrid[r][static_cast<std::size_t>(i)].zone == focus_) {
                row = r;
                at = i;
            }
        }
    }
    const std::span<const GridZone> here = kGrid[row];
    // A part as wide as the dialog keeps the position it was entered from by Shift+Up/Down;
    // reached any other way (Tab, a click), it counts as the left edge.
    const int x = here[static_cast<std::size_t>(at)].x >= 0 ? here[static_cast<std::size_t>(at)].x : focus_ == nav_zone_ ? nav_x_ : 0;
    FocusZone to = focus_;
    const auto here_at = static_cast<std::size_t>(at);
    if (arrow == Key::Left && here_at > 0) to = here[here_at - 1].zone;
    if (arrow == Key::Right && here_at + 1 < here.size()) to = here[here_at + 1].zone;
    const int target = arrow == Key::Up ? row - 1 : arrow == Key::Down ? row + 1 : -1;
    if (target >= 0 && target < static_cast<int>(std::size(kGrid))) {
        // The part of that row nearest across to this one.
        int best = 0;
        for (int i = 1; i < static_cast<int>(kGrid[target].size()); ++i) {
            if (std::abs(kGrid[target][static_cast<std::size_t>(i)].x - x) < std::abs(kGrid[target][static_cast<std::size_t>(best)].x - x)) best = i;
        }
        to = kGrid[target][static_cast<std::size_t>(best)].zone;
        nav_x_ = x;
        nav_zone_ = to;
    }
    if (to == focus_) return false;
    leave_edit_modes();
    focus_ = to;
    return true;
}

void FileDialog::enter_list(int list_rows) {
    const int n = static_cast<int>(entries_.size());
    if (n == 0) return;
    int idx = -1;
    const std::string& text = filename_.text();
    for (int i = 0; i < n && idx < 0 && !text.empty(); ++i)
        if (entries_[static_cast<std::size_t>(i)].name == text) idx = i;
    for (int i = 0; i < n && idx < 0 && !text.empty(); ++i)
        if (lower(entries_[static_cast<std::size_t>(i)].name) == lower(text)) idx = i;
    if (idx < 0) idx = selected_ >= 0 && selected_ < n ? selected_ : 0;
    select(idx, list_rows);
}

void FileDialog::leave_edit_modes() {
    filter_field_.reset();
    folder_field_.reset();
}

FileDialogResult FileDialog::submit(const std::string& name) {
    if (name.empty()) return {};
    const fs::path full = dir_ / path_from_user(expand_home(name));  // an absolute name replaces dir_
    std::error_code ec;
    if (fs::is_directory(full, ec)) {
        navigate_to(full);
        filename_.set_text({});  // ready for a name in the new folder
        return {};
    }
    return {FileDialogResult::Kind::chosen, full};
}

FileDialogResult FileDialog::activate(FocusZone zone) {
    switch (zone) {
        case FocusZone::up: navigate_to(dir_.parent_path()); break;
        case FocusZone::home:
            if (const auto home = user_home_dir()) navigate_to(*home);
            break;
        case FocusZone::folder: folder_field_.emplace(); break;
        case FocusZone::hidden:
            show_hidden_ = !show_hidden_;
            refresh();
            break;
        case FocusZone::filter: filter_field_.emplace(filter_); break;
        case FocusZone::sort_name:
        case FocusZone::sort_size:
        case FocusZone::sort_modified: {
            const SortColumn col = zone == FocusZone::sort_name ? SortColumn::name : zone == FocusZone::sort_size ? SortColumn::size : SortColumn::modified;
            if (sort_col_ == col) {
                sort_asc_ = !sort_asc_;
            } else {
                sort_col_ = col;
                sort_asc_ = true;
            }
            // The selection stays on the same entry, wherever the sort puts it.
            const std::string chosen = selected_ >= 0 && selected_ < static_cast<int>(entries_.size()) ? entries_[static_cast<std::size_t>(selected_)].name : std::string();
            sort_entries(entries_, sort_col_, sort_asc_);
            if (!chosen.empty()) {
                for (int i = 0; i < static_cast<int>(entries_.size()); ++i)
                    if (entries_[static_cast<std::size_t>(i)].name == chosen) selected_ = i;
            }
            break;
        }
        case FocusZone::submit: return submit(filename_.text());
        case FocusZone::cancel: return {FileDialogResult::Kind::canceled, {}};
        default: break;
    }
    return {};
}

FileDialogResult FileDialog::handle_key(const KeyEvent& key, int list_rows) {
    list_rows = std::max(1, list_rows);
    const FocusZone before = focus_;
    FileDialogResult result = handle_key_here(key, list_rows);
    if (focus_ == FocusZone::list && before != FocusZone::list && result.kind == FileDialogResult::Kind::pending) enter_list(list_rows);
    const bool vertical = key.mods == kShift && (key.key == Key::Up || key.key == Key::Down);
    if (focus_ != before && !vertical) nav_zone_ = FocusZone::up;  // nav_x_ no longer holds
    return result;
}

FileDialogResult FileDialog::handle_key_here(const KeyEvent& key, int list_rows) {
    // A Select All selection lasts only until a key other than typing, Backspace or Delete,
    // wherever the focus goes; the field with the keys deals with those three itself.
    if (!acts_on_field_selection(key) || focus_ != FocusZone::filename) filename_.deselect();
    const bool shift = (key.mods & kShift) != 0;

    // Shift+arrows move between the parts as they are laid out, from anywhere, the two
    // small edit modes included (as Tab does).
    if (key.mods == kShift && (key.key == Key::Up || key.key == Key::Down || key.key == Key::Left || key.key == Key::Right)) {
        move_focus_by_arrow(key.key);
        return {};
    }

    // The two small edit modes of the toolbar.
    if (folder_field_ || filter_field_) {
        TextField& field = folder_field_ ? *folder_field_ : *filter_field_;
        if (key.key == Key::Tab || key.key == Key::BackTab) {
            move_focus(key.key == Key::Tab ? 1 : -1);
            return {};
        }
        if (key.key == Key::Escape) {
            leave_edit_modes();
            return {};
        }
        if (key.key == Key::Enter) {
            const std::string text = strip(field.text());
            if (folder_field_) {
                folder_field_.reset();
                if (!text.empty()) {
                    refresh();
                    if (auto s = make_directory(dir_ / text); !s) error_ = s.error().message;
                    else refresh();
                }
            } else {
                filter_field_.reset();
                if (!text.empty()) filter_ = text;
                refresh();
            }
            return {};
        }
        field.handle_key(key);
        return {};
    }

    if (key.key == Key::Tab || key.key == Key::BackTab) {
        move_focus(key.key == Key::Tab && !shift ? 1 : -1);
        return {};
    }
    if (key.key == Key::Escape) return {FileDialogResult::Kind::canceled, {}};

    const int n = static_cast<int>(entries_.size());
    if (focus_ == FocusZone::list) {
        switch (key.key) {
            case Key::Left:
                if (!shift) move_focus(-1);
                return {};
            case Key::Right:
                if (!shift) move_focus(1);
                return {};
            case Key::Up:
                if (selected_ > 0) --selected_;
                else if (selected_ == -1 && n > 0) selected_ = 0;
                update_filename_from_selection();
                ensure_visible(list_rows);
                return {};
            case Key::Down:
                if (selected_ < n - 1) ++selected_;
                update_filename_from_selection();
                ensure_visible(list_rows);
                return {};
            case Key::F3:
                jump_to_match(!shift, true, list_rows);
                return {};
            case Key::PageUp:
                select(selected_ <= 0 ? 0 : std::max(0, selected_ - list_rows), list_rows);
                return {};
            case Key::PageDown:
                if (n > 0) select(selected_ < 0 ? std::min(n - 1, list_rows - 1) : std::min(n - 1, selected_ + list_rows), list_rows);
                return {};
            case Key::Home:
                if (n > 0) select(0, list_rows);
                return {};
            case Key::End:
                if (n > 0) select(n - 1, list_rows);
                return {};
            case Key::Enter:
                if (selected_ >= 0 && selected_ < n) {
                    const DirEntry& e = entries_[static_cast<std::size_t>(selected_)];
                    if (e.is_dir) navigate_to(dir_ / e.name);
                    else return submit(e.name);
                } else if (!filename_.text().empty()) {
                    return submit(filename_.text());
                }
                return {};
            case Key::Backspace: navigate_to(dir_.parent_path()); return {};
            case Key::Char:
                // Typing goes to the File field, which looks it up.
                if (!(key.mods & kCtrl)) {
                    focus_ = FocusZone::filename;
                    return handle_key(key, list_rows);
                }
                return {};
            default: return {};
        }
    }
    if (focus_ == FocusZone::filename) {
        if (key.key == Key::Enter) return submit(filename_.text());
        if (key.key == Key::Left && filename_.at_start()) {
            move_focus(-1);
            return {};
        }
        if (key.key == Key::Right && filename_.at_end()) {
            if (!completion().empty()) {
                filename_.set_text(match_name_);
                search_field(list_rows);
            } else {
                move_focus(1);
            }
            return {};
        }
        const std::string before = filename_.text();
        filename_.handle_key(key);
        if (filename_.text() != before) search_field(list_rows);
        return {};
    }
    // A button or a header.
    if (key.key == Key::Left) move_focus(-1);
    else if (key.key == Key::Right) move_focus(1);
    else if (key.key == Key::Enter) return activate(focus_);
    return {};
}

bool FileDialog::select_all() {
    TextField* field = folder_field_ ? &*folder_field_ : filter_field_ ? &*filter_field_ : focus_ == FocusZone::filename ? &filename_ : nullptr;
    if (field == nullptr) return false;
    field->select_all();
    return true;
}

void FileDialog::handle_paste(std::string_view bytes) {
    if (folder_field_) folder_field_->insert(bytes);
    else if (filter_field_) filter_field_->insert(bytes);
    else if (focus_ == FocusZone::filename) {
        filename_.insert(bytes);
        search_field(drawn_list_rows_ > 0 ? drawn_list_rows_ : 1);
    }
}

FileDialogResult FileDialog::click(int row, int col, bool double_click, int list_rows) {
    filename_.deselect();
    nav_zone_ = FocusZone::up;  // nav_x_ no longer holds
    const int n = static_cast<int>(entries_.size());
    if (row >= drawn_list_row_ && row < drawn_list_row_ + drawn_list_rows_) {
        const int idx = scroll_ + (row - drawn_list_row_);
        if (idx >= n) return {};
        leave_edit_modes();
        focus_ = FocusZone::list;
        select(idx, list_rows);
        if (double_click) return handle_key(KeyEvent{Key::Enter, 0, 0}, list_rows);
        return {};
    }
    for (const DrawnCrumb& c : drawn_crumbs_) {
        if (row != c.row || col < c.from || col >= c.to) continue;
        leave_edit_modes();
        fs::path p = dir_;
        for (int k = 0; k < c.up; ++k) p = p.parent_path();
        if (p != dir_) navigate_to(p);
        return {};
    }
    for (const DrawnZone& z : drawn_zones_) {
        if (row != z.row || col < z.from || col >= z.to) continue;
        leave_edit_modes();
        focus_ = z.zone;
        if (z.zone == FocusZone::filename) return {};
        return activate(z.zone);
    }
    return {};
}

void FileDialog::wheel(int delta, int list_rows) {
    for (int i = 0; i < std::abs(delta); ++i) handle_list_step(delta < 0, list_rows);
}

void FileDialog::handle_list_step(bool up, int list_rows) {
    const int n = static_cast<int>(entries_.size());
    if (n == 0) return;
    if (up) {
        select(selected_ <= 0 ? 0 : selected_ - 1, list_rows);
    } else {
        select(selected_ < 0 ? 0 : std::min(n - 1, selected_ + 1), list_rows);
    }
}

void FileDialog::render(Screen& screen, Rect area) {
    drawn_zones_.clear();
    drawn_crumbs_.clear();
    drawn_list_rows_ = 0;
    const int W = area.cols;
    const int right = area.col + W;
    const int list_rows = list_rows_for(area.rows);
    int r = 0;
    auto row_ok = [&] { return r < area.rows; };
    auto begin_row = [&](Attr fill = attr_for(Style::Default)) {
        const int row = area.row + r;
        screen.fill(row, area.col, right, fill);
        return row;
    };
    auto zattr = [&](FocusZone z, Attr normal) { return focus_ == z ? attr_for(Style::list_selected) : normal; };
    bool cursor_placed = false;
    auto sep_row = [&](int row) {
        for (int c = area.col; c < right; ++c) screen.print(row, c, right, "─", attr_for(Style::gutter));
    };

    // 1. Title
    if (row_ok()) {
        const int row = begin_row();
        sep_row(row);
        screen.print(row, area.col + 2, right, mode_ == FileDialogMode::open ? " Open File " : " Save As ", attr_for(Style::gutter));
        ++r;
    }
    // 2. Breadcrumb
    if (row_ok()) {
        const int row = begin_row();
        int col = area.col + 1;
        const auto parts = path_parts(dir_);
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) col = screen.print(row, col, right, " > ", attr_for(Style::gutter));
            const int from = col;
            col = screen.print(row, col, right, parts[i], attr_for(Style::md_link_text));
            drawn_crumbs_.push_back({row, from, col, static_cast<int>(parts.size() - 1 - i)});
        }
        ++r;
    }
    // 3. Toolbar
    if (row_ok()) {
        const int row = begin_row();
        int col = area.col + 1;
        const int up_col = col;
        col = screen.print(row, col, right, "[↑Up]", zattr(FocusZone::up, attr_for(Style::Default)));
        drawn_zones_.push_back({row, up_col, col, FocusZone::up});
        const int home_col = col + 1;
        col = screen.print(row, col + 1, right, "[⌂Home]", zattr(FocusZone::home, attr_for(Style::Default))) + 0;
        drawn_zones_.push_back({row, home_col, col, FocusZone::home});
        col += 1;
        if (folder_field_) {
            folder_field_->render(screen, row, col, 14, attr_for(Style::status), true);
            if (folder_field_->text().empty()) screen.print(row, col, col + 14, "folder name", attr_for(Style::status));
            cursor_placed = true;
        } else {
            const int end = screen.print(row, col, right, "[+Folder]", zattr(FocusZone::folder, attr_for(Style::Default)));
            drawn_zones_.push_back({row, col, end, FocusZone::folder});
        }
        // Right side: Hidden and the filter.
        std::string filt = "[" + filter_ + "]";
        const int filt_w = filter_field_ ? 14 : text_cols(filt);
        const int filt_col = right - 1 - filt_w;
        if (filter_field_) {
            filter_field_->render(screen, row, filt_col, filt_w, attr_for(Style::status), true);
            cursor_placed = true;
        } else {
            const int end = screen.print(row, filt_col, right, filt, zattr(FocusZone::filter, attr_for(Style::Default)));
            drawn_zones_.push_back({row, filt_col, end, FocusZone::filter});
        }
        const std::string hidden = show_hidden_ ? "◉Hidden" : "○Hidden";
        const int hidden_col = filt_col - 1 - text_cols(hidden);
        const int hidden_end = screen.print(row, hidden_col, right, hidden, zattr(FocusZone::hidden, attr_for(Style::Default)));
        drawn_zones_.push_back({row, hidden_col, hidden_end, FocusZone::hidden});
        ++r;
    }
    // 4. Header
    const int wn = W * 55 / 100;
    const int ws = W * 20 / 100;
    const int wm = W * 20 / 100;
    const int size_end = area.col + 1 + wn + ws;
    const int mod_end = size_end + wm;
    auto arrow = [&](SortColumn c) { return sort_col_ == c ? (sort_asc_ ? " ▲" : " ▼") : ""; };
    if (row_ok()) {
        const int row = begin_row();
        screen.print(row, area.col + 1, right, std::string("Name") + arrow(SortColumn::name), zattr(FocusZone::sort_name, attr_for(Style::gutter)));
        drawn_zones_.push_back({row, area.col, size_end - ws, FocusZone::sort_name});
        drawn_zones_.push_back({row, size_end - ws, size_end, FocusZone::sort_size});
        drawn_zones_.push_back({row, size_end, right, FocusZone::sort_modified});
        print_right(screen, row, size_end, std::string("Size") + arrow(SortColumn::size), zattr(FocusZone::sort_size, attr_for(Style::gutter)), ws);
        print_right(screen, row, std::min(mod_end, right), std::string("Modified") + arrow(SortColumn::modified), zattr(FocusZone::sort_modified, attr_for(Style::gutter)), wm);
        ++r;
    }
    // 5. Separator
    if (row_ok()) {
        sep_row(begin_row());
        ++r;
    }
    // 6. List
    const int n = static_cast<int>(entries_.size());
    drawn_list_row_ = area.row + r;
    drawn_list_rows_ = std::max(0, std::min(list_rows, area.rows - r));
    for (int i = 0; i < list_rows && row_ok(); ++i) {
        const int idx = scroll_ + i;
        const bool last_slot = i == list_rows - 1;
        if (last_slot && !error_.empty()) {
            const int row = begin_row(attr_for(Style::error));
            screen.print(row, area.col + 1, right, fit(error_, W - 2), attr_for(Style::error));
            ++r;
            continue;
        }
        const bool sel = idx == selected_ && idx < n;
        const int row = begin_row(sel ? attr_for(Style::list_selected) : attr_for(Style::Default));
        if (idx < n) {
            const DirEntry& e = entries_[static_cast<std::size_t>(idx)];
            const Attr base = sel ? attr_for(Style::list_selected) : attr_for(Style::Default);
            const Attr sec = sel ? attr_for(Style::list_selected) : attr_for(Style::gutter);
            screen.print(row, area.col + 1, right, e.is_dir ? "📁" : "📄", base);
            screen.print(row, area.col + 4, right, fit(e.name, std::max(1, wn - 3)), base);
            if (!e.is_dir) print_right(screen, row, size_end, format_size(e.size), sec, ws);
            print_right(screen, row, std::min(mod_end, right), e.modified.size() > 5 ? e.modified.substr(5) : e.modified, sec, wm);
        }
        ++r;
    }
    // 7. Separator
    if (row_ok()) {
        sep_row(begin_row());
        ++r;
    }
    // 8. File
    if (row_ok()) {
        const int row = begin_row();
        const int col = screen.print(row, area.col + 1, right, "File: ", attr_for(Style::Default));
        drawn_zones_.push_back({row, area.col, right, FocusZone::filename});
        const bool focus = focus_ == FocusZone::filename;
        filename_.render(screen, row, col, std::max(1, right - col - 1), focus ? attr_for(Style::list_selected) : attr_for(Style::status), focus && !cursor_placed,
                         completion(), focus ? lighter(attr_for(Style::list_selected)) : attr_for(Style::status));
        if (focus && !cursor_placed) cursor_placed = true;
        ++r;
    }
    // 9. Actions
    if (row_ok()) {
        const int row = begin_row();
        int col = area.col + 1;
        const int submit_col = col;
        col = screen.print(row, col, right, mode_ == FileDialogMode::open ? "[Open]" : "[Save]", zattr(FocusZone::submit, attr_for(Style::gutter_current)));
        drawn_zones_.push_back({row, submit_col, col, FocusZone::submit});
        const int cancel_end = screen.print(row, col + 1, right, "[Cancel]", zattr(FocusZone::cancel, attr_for(Style::Default)));
        drawn_zones_.push_back({row, col + 1, cancel_end, FocusZone::cancel});
        std::string pos;
        if (n > 0 && selected_ >= 0) pos = std::format("{} of {}", selected_ + 1, n);
        else if (n > 0) pos = std::format("{} items", n);
        if (!pos.empty()) print_right(screen, row, right - 1, pos, attr_for(Style::gutter), W);
        ++r;
    }
    if (!cursor_placed) screen.set_cursor(0, 0, false);
}

}  // namespace mod
