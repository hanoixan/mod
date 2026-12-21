#include <doctest/doctest.h>

#include <optional>
#include <string>

#include "platform/terminal.hpp"
#include "ui/prompt.hpp"
#include "ui/screen.hpp"
#include "ui/theme.hpp"

using namespace mod;

namespace {

class NullTerminal : public Terminal {
public:
    Status enter_raw_mode() override { return {}; }
    void restore() noexcept override {}
    TerminalSize size() override { return {}; }
    Result<std::size_t> read_input(std::span<std::byte>) override { return 0; }
    Status write(std::span<const std::byte>) override { return {}; }
    WaitEvents wait(int) override { return timed_out; }
    void wake() noexcept override {}
};

std::string screen_row(const Screen& s, int row) {
    std::string out;
    for (int c = 0; c < s.cols(); ++c) out.append(s.cell(row, c).utf8.data(), s.cell(row, c).len);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace

TEST_CASE("the text being edited is drawn as the document's text, not as the bar, with one cell after it for the cursor") {
    Prompt p(nullptr);
    p.open(PromptKind::color, "menu color:", "bold black", [](const std::string&) -> std::optional<std::string> { return std::nullopt; });
    NullTerminal term;
    Screen screen(term);
    screen.resize({3, 60});
    p.render(screen, Rect{2, 0, 1, 60});
    const std::string row = screen_row(screen, 2);
    REQUIRE(row == " menu color: bold black");
    const int text = static_cast<int>(row.find("bold"));
    const Attr plain = on_page(attr_for(Style::Default));
    const Attr bar = attr_for(Style::status);
    REQUIRE(plain != bar);
    CHECK(screen.cell(2, 1).attr == bar);  // the label keeps the bar's look
    for (int c = text; c < text + 10; ++c) CHECK(screen.cell(2, c).attr == plain);
    CHECK((screen.cell(2, text).attr.flags & (kBold | kReverse)) == 0);
    CHECK(screen.cell(2, text + 10).attr == plain);  // where the cursor sits at the end
    CHECK(screen.cell(2, text + 11).attr == bar);
    CHECK(screen.cursor_row() == 2);
    CHECK(screen.cursor_col() == text + 10);

    SUBCASE("Select All shows the text in the selection's look") {
        CHECK(p.select_all());
        p.render(screen, Rect{2, 0, 1, 60});
        CHECK(screen.cell(2, text).attr == on_page(attr_for(Style::selection)));
        CHECK(screen.cell(2, text + 10).attr == plain);
    }
}

TEST_CASE("find and replace: both fields are drawn as text") {
    Prompt p(nullptr);
    p.open_find("abc", 0, [] { return std::uint64_t{0}; });
    NullTerminal term;
    Screen screen(term);
    screen.resize({3, 80});
    p.render(screen, Rect{2, 0, 1, 80});
    const std::string row = screen_row(screen, 2);
    const int text = static_cast<int>(row.find("abc"));
    REQUIRE(text > 0);
    CHECK(screen.cell(2, text).attr == on_page(attr_for(Style::Default)));
    CHECK(screen.cell(2, 1).attr == attr_for(Style::status));
}
