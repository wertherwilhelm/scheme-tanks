// editor.h — a minimal multi-line text editor: a cursor over a std::string.
//
// No X11 here, so it can be tested without a display. The UI draws it and feeds it keys.
// The text is owned elsewhere (it is a tank's program source); the editor only points at it.
#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace tanks {

class Editor {
public:
    /// Edit `text` from now on, cursor at the start. `text` must outlive the editor's use.
    void attach(std::string* text) {
        m_text = text;
        m_cursor = 0;
        m_first_visible_line = 0;
    }

    const std::string& text() const { return *m_text; }
    std::size_t cursor() const { return m_cursor; }
    int first_visible_line() const { return m_first_visible_line; }

    /// Offset of the first character of each line.
    std::vector<std::size_t> line_starts() const {
        std::vector<std::size_t> starts{0};
        for (std::size_t i = 0; i < m_text->size(); ++i)
            if ((*m_text)[i] == '\n') starts.push_back(i + 1);
        return starts;
    }

    int line_count() const { return static_cast<int>(line_starts().size()); }

    /// Zero-based line and column of the cursor.
    int cursor_line() const { return line_of(m_cursor, line_starts()); }
    int cursor_column() const {
        const auto starts = line_starts();
        return static_cast<int>(m_cursor - starts[line_of(m_cursor, starts)]);
    }

    // ---- Editing (each returns true if the text changed) ---------------------------------

    bool insert(std::string_view characters) {
        m_text->insert(m_cursor, characters);
        m_cursor += characters.size();
        return !characters.empty();
    }

    bool backspace() {
        if (m_cursor == 0) return false;
        m_text->erase(--m_cursor, 1);
        return true;
    }

    bool erase_forward() {
        if (m_cursor >= m_text->size()) return false;
        m_text->erase(m_cursor, 1);
        return true;
    }

    // ---- Moving --------------------------------------------------------------------------

    void move_left() { if (m_cursor > 0) --m_cursor; }
    void move_right() { if (m_cursor < m_text->size()) ++m_cursor; }
    void move_to_line_start() { m_cursor = line_starts()[cursor_line()]; }
    void move_to_line_end() { m_cursor = line_end(cursor_line(), line_starts()); }
    void move_to_start() { m_cursor = 0; }
    void move_to_end() { m_cursor = m_text->size(); }

    /// Up (negative) or down by whole lines, keeping the column where the line allows.
    void move_lines(int delta) {
        const auto starts = line_starts();
        const int line = line_of(m_cursor, starts);
        const std::size_t column = m_cursor - starts[line];
        const int target = std::clamp(line + delta, 0, static_cast<int>(starts.size()) - 1);
        m_cursor = std::min(starts[target] + column, line_end(target, starts));
    }

    /// Put the cursor at a line/column (as from a mouse click), clamped to the text.
    void move_to(int line, int column) {
        const auto starts = line_starts();
        line = std::clamp(line, 0, static_cast<int>(starts.size()) - 1);
        m_cursor = std::min(starts[line] + static_cast<std::size_t>(std::max(0, column)),
                            line_end(line, starts));
    }

    // ---- Scrolling -----------------------------------------------------------------------

    void scroll_by(int lines) {
        m_first_visible_line = std::clamp(m_first_visible_line + lines, 0, line_count() - 1);
    }

    /// Scroll just enough that the cursor's line is among the `visible_lines` shown.
    void reveal_cursor(int visible_lines) {
        const int line = cursor_line();
        visible_lines = std::max(1, visible_lines);
        if (line < m_first_visible_line) m_first_visible_line = line;
        if (line >= m_first_visible_line + visible_lines) m_first_visible_line = line - visible_lines + 1;
    }

private:
    static int line_of(std::size_t offset, const std::vector<std::size_t>& starts) {
        return static_cast<int>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1;
    }

    /// Offset just past the last character of `line` (before its newline).
    std::size_t line_end(int line, const std::vector<std::size_t>& starts) const {
        return line + 1 < static_cast<int>(starts.size()) ? starts[line + 1] - 1 : m_text->size();
    }

    std::string* m_text = nullptr;
    std::size_t m_cursor = 0;
    int m_first_visible_line = 0;
};

}  // namespace tanks
