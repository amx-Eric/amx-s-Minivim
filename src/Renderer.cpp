#include "Renderer.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "TextLayout.hpp"

namespace sjtu {

namespace {

void AppendClearedLine(std::string& frame, std::string_view contents, std::size_t width, bool newline) {
    const auto visible = contents.substr(0, width);
    frame.append(visible);
    if (visible.size() < width) {
        frame += "\x1b[K";
    }
    if (newline) {
        frame += "\r\n";
    }
}

std::string CursorSequence(std::size_t row, std::size_t column) {
    return "\x1b[" + std::to_string(row) + ';' + std::to_string(column) + 'H';
}

std::string PadLeft(const std::string& value, size_t width) {
    if (value.size() >= width) {
        if (value.size() > width) {
            return value.substr(value.size() - width);
        }
        return value;
    }
    return std::string(width - value.size(), ' ') + value;
}

std::string PadRight(const std::string& value, size_t width) {
    if (value.size() >= width) {
        if (value.size() > width) {
            return value.substr(value.size() - width);
        }
        return value;
    }
    return value + std::string(width - value.size(), ' ');
}

std::string BuildGutter(size_t file_row, size_t line_count, size_t gutter_width, bool show_number,
                        bool show_relativenumber, size_t cursor_row) {
    if (gutter_width == 0) {
        return std::string();
    }
    if (file_row >= line_count) {
        return std::string(gutter_width, ' ');
    }
    size_t field_width = gutter_width - 1;
    std::string field;
    if (show_number && show_relativenumber) {
        if (file_row == cursor_row) {
            field = PadRight(std::to_string(file_row + 1), field_width);
        } else {
            size_t difference = file_row > cursor_row ? file_row - cursor_row : cursor_row - file_row;
            field = PadLeft(std::to_string(difference), field_width);
        }
    } else if (show_number) {
        field = PadLeft(std::to_string(file_row + 1), field_width);
    } else {
        if (file_row == cursor_row) {
            field = PadLeft("0", field_width);
        } else {
            size_t difference = file_row > cursor_row ? file_row - cursor_row : cursor_row - file_row;
            field = PadLeft(std::to_string(difference), field_width);
        }
    }
    return field + " ";
}

constexpr std::string_view kHighlightOn = "\x1b[38;2;0;0;0m\x1b[48;2;240;240;240m";
constexpr std::string_view kHighlightOff = "\x1b[39;49m";

void AppendHighlightedLine(std::string& frame, const std::string& expanded, const std::vector<bool>& highlight,
                           std::size_t left, std::size_t width) {
    std::size_t written = 0;
    bool on = false;
    for (std::size_t column = left; column < highlight.size() && written < width; ++column, ++written) {
        const bool want = highlight[column];
        if (want != on) {
            frame += want ? kHighlightOn : kHighlightOff;
            on = want;
        }
        frame += column < expanded.size() ? expanded[column] : ' ';
    }
    if (on) {
        frame += kHighlightOff;
    }
    if (written < width) {
        frame += "\x1b[K";
    }
    frame += "\r\n";
}

}

std::string Renderer::Render(const Buffer& buffer, const Window& window, const RenderState& state) const {
    const auto& viewport = window.GetViewport();
    size_t width = std::max<std::size_t>(viewport.columns_, 1);
    size_t line_count = buffer.GetLineCount();
    size_t gutter_width = ComputeGutterWidth(line_count, viewport.rows_, state.show_number_, state.show_relativenumber_);
    size_t text_width = (gutter_width < width) ? (width - gutter_width) : 1;
    bool visual_mode = state.mode_ == Mode::Visual || state.mode_ == Mode::VisualLine;
    const Position& cursor = window.GetCursor();

    std::string frame;
    frame.reserve((viewport.rows_ + 1) * (width + 16));
    frame += "\x1b[?25l";
    frame += "\x1b[H";

    for (size_t screen_row = 0; screen_row < viewport.rows_; ++screen_row) {
        size_t buffer_row = viewport.top_ + screen_row;
        std::string gutter = BuildGutter(buffer_row, line_count, gutter_width, state.show_number_,
                                         state.show_relativenumber_, cursor.row_);
        size_t visible_gutter = std::min(gutter.size(), width);
        frame.append(gutter, 0, visible_gutter);
        if (gutter_width < width) {
            if (buffer_row < line_count) {
                std::string_view buffer_line = buffer.GetLineAt(buffer_row);
                std::string expanded = ExpandForDisplay(buffer_line);
                if (visual_mode && state.has_visual_anchor_) {
                    Position first = state.visual_anchor_;
                    Position last = cursor;
                    if (PositionLess(last, first)) {
                        std::swap(first, last);
                    }
                    if (buffer_row >= first.row_ && buffer_row <= last.row_) {
                        bool linewise = (state.mode_ == Mode::VisualLine);
                        std::vector<bool> highlight(expanded.size() + 1, false);
                        size_t from_column = 0;
                        size_t to_column = buffer_line.size();
                        if (!linewise) {
                            if (buffer_row == first.row_) {
                                from_column = std::min(first.column_, buffer_line.size());
                            }
                            if (buffer_row == last.row_) {
                                to_column = std::min(last.column_, buffer_line.size());
                            }
                        }
                        for (size_t column = from_column; column <= to_column; ++column) {
                            size_t from = BufferColumnToRenderColumn(buffer_line, column);
                            size_t to = column < buffer_line.size()
                                            ? BufferColumnToRenderColumn(buffer_line, column + 1)
                                            : from + 1;
                            for (size_t cell = from; cell < to && cell < highlight.size(); ++cell) {
                                highlight[cell] = true;
                            }
                        }
                        AppendHighlightedLine(frame, expanded, highlight, viewport.left_, text_width);
                        continue;
                    }
                }
                std::string visible;
                if (viewport.left_ < expanded.size()) {
                    visible = expanded.substr(viewport.left_, text_width);
                }
                frame.append(visible);
                if (visible.size() < text_width) {
                    frame += "\x1b[K";
                }
            } else {
                std::string tilde = "~";
                std::string visible = tilde.substr(0, text_width);
                frame.append(visible);
                if (visible.size() < text_width) {
                    frame += "\x1b[K";
                }
            }
        }
        frame += "\r\n";
    }

    std::string bottom;
    if (state.mode_ == Mode::CommandLine) {
        bottom = ":" + state.command_;
    } else if (state.mode_ == Mode::Search) {
        bottom = std::string(1, state.search_leader_) + state.search_input_;
    } else if (!state.message_.empty()) {
        bottom = state.message_;
    } else if (state.mode_ == Mode::Insert) {
        bottom = "-- INSERT --";
    } else if (state.mode_ == Mode::Visual) {
        bottom = "-- VISUAL --";
    } else if (state.mode_ == Mode::VisualLine) {
        bottom = "-- VISUAL LINE --";
    }
    AppendClearedLine(frame, bottom, width, false);

    size_t cursor_row = 0;
    size_t cursor_column = 0;
    if (state.mode_ == Mode::CommandLine) {
        cursor_row = viewport.rows_ + 1;
        cursor_column = 2 + state.command_.size();
    } else if (state.mode_ == Mode::Search) {
        cursor_row = viewport.rows_ + 1;
        cursor_column = 2 + state.search_input_.size();
    } else {
        cursor_row = cursor.row_ - viewport.top_ + 1;
        size_t render_column = window.CursorVirtualColumn(buffer);
        size_t visible_column = (render_column >= viewport.left_) ? (render_column - viewport.left_) : 0;
        cursor_column = gutter_width + visible_column + 1;
    }
    cursor_column = std::min(cursor_column, width);

    frame += CursorSequence(cursor_row, cursor_column);
    frame += "\x1b[?25h";
    return frame;
}

std::string Renderer::ExpandForDisplay(std::string_view line) {
    std::string result;
    size_t current_col = 0;
    for (char c : line) {
        if (c == '\t') {
            size_t next_col = NextScreenColumn(current_col, '\t');
            size_t spaces = next_col - current_col;
            result.append(spaces, ' ');
            current_col = next_col;
        } else {
            result.push_back(c);
            current_col++;
        }
    }
    return result;
}

}
