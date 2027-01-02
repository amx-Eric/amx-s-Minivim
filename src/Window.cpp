#include "Window.hpp"

#include <algorithm>

#include "TextLayout.hpp"

namespace sjtu {

void Window::Resize(ScreenSize size) {
    viewport_.rows_ = std::max<size_t>(1, size.rows_ > 0 ? size.rows_ - 1 : 1);
    viewport_.columns_ = std::max<size_t>(1, size.columns_);
}

void Window::ApplyMotion(const Buffer& buffer, Motion motion) {
    switch (motion) {
    case Motion::Left:
        MoveLeft(buffer, 1);
        break;
    case Motion::Right:
        MoveRight(buffer, 1);
        break;
    case Motion::Up:
        MoveUp(buffer, 1);
        break;
    case Motion::Down:
        MoveDown(buffer, 1);
        break;
    }
}

void Window::EnsureCursorVisible(const Buffer& buffer) {
    viewport_.rows_ = std::max<size_t>(1, viewport_.rows_);
    viewport_.columns_ = std::max<size_t>(1, viewport_.columns_);
    if (cursor_.row_ < viewport_.top_) {
        viewport_.top_ = cursor_.row_;
    } else if (cursor_.row_ >= viewport_.top_ + viewport_.rows_) {
        viewport_.top_ = cursor_.row_ - viewport_.rows_ + 1;
    }
    size_t width = TextColumns();
    const auto& line = buffer.GetLineAt(cursor_.row_);
    size_t render_column = BufferColumnToRenderColumn(line, cursor_.column_);
    if (render_column < viewport_.left_) {
        viewport_.left_ = render_column;
    } else if (render_column >= viewport_.left_ + width) {
        viewport_.left_ = render_column - width + 1;
    }
}

Position Window::ClampPosition(const Buffer& buffer, Position position, bool allow_line_end) const {
    const auto& lines = buffer.Lines();
    if (lines.empty()) {
        return Position{0, 0};
    }
    if (position.row_ >= lines.size()) {
        position.row_ = lines.size() - 1;
    }
    const auto& line = lines[position.row_];
    if (allow_line_end) {
        if (position.column_ > line.size()) {
            position.column_ = line.size();
        }
    } else {
        if (line.empty()) {
            position.column_ = 0;
        } else if (position.column_ >= line.size()) {
            position.column_ = line.size() - 1;
        }
    }
    return position;
}

void Window::SetCursor(const Buffer& buffer, Position position, bool allow_line_end) {
    cursor_ = ClampPosition(buffer, position, allow_line_end);
    desired_column_ = CursorVirtualColumn(buffer);
}

void Window::SetCursorKeepColumn(const Buffer& buffer, Position position, bool allow_line_end) {
    cursor_ = ClampPosition(buffer, position, allow_line_end);
}

void Window::SetCursorAndDesired(const Buffer& buffer, Position position, size_t desired_column, bool allow_line_end) {
    cursor_ = ClampPosition(buffer, position, allow_line_end);
    desired_column_ = desired_column;
}

const Position& Window::GetCursor() const {
    return cursor_;
}

const Viewport& Window::GetViewport() const {
    return viewport_;
}

void Window::SetGutterWidth(size_t width) {
    gutter_width_ = width;
}

size_t Window::GetGutterWidth() const {
    return gutter_width_;
}

size_t Window::TextColumns() const {
    return std::max<size_t>(1, viewport_.columns_ - std::min(viewport_.columns_, gutter_width_));
}

void Window::SetCursorContext(bool insert, std::optional<Position> anchor) {
    insert_context_ = insert;
    anchor_context_ = anchor;
}

void Window::InvalidateVirtualColumn() {
    vcol_valid_ = false;
}

size_t Window::CursorVirtualColumn(const Buffer& buffer) const {
    if (vcol_valid_ && PositionEqual(vcol_position_, cursor_) && vcol_version_ == buffer.GetVersion()) {
        return vcol_;
    }
    const auto& line = buffer.GetLineAt(cursor_.row_);
    size_t column = BufferColumnToRenderColumn(line, cursor_.column_);
    const bool before_anchor = anchor_context_.has_value() && !PositionLess(*anchor_context_, cursor_);
    if (cursor_.column_ < line.size() && line[cursor_.column_] == '	' && !insert_context_ && !before_anchor) {
        column = BufferColumnToRenderColumn(line, cursor_.column_ + 1) - 1;
    }
    vcol_valid_ = true;
    vcol_position_ = cursor_;
    vcol_version_ = buffer.GetVersion();
    vcol_ = column;
    return column;
}

size_t Window::GetDesiredColumn() const {
    return desired_column_;
}

void Window::SetDesiredColumn(size_t desired_column) {
    desired_column_ = desired_column;
}

size_t Window::ColumnFromDesired(const Buffer& buffer, size_t row) const {
    const auto& line = buffer.GetLineAt(row);
    size_t column = RenderColumnToBufferColumn(line, desired_column_);
    if (line.empty()) {
        return 0;
    }
    if (column >= line.size()) {
        return line.size() - 1;
    }
    return column;
}

void Window::MoveLeft(const Buffer& buffer, size_t count) {
    const auto& line = buffer.GetLineAt(cursor_.row_);
    if (line.empty() || cursor_.column_ == 0) {
        return;
    }
    size_t next_column = (count >= cursor_.column_) ? 0 : cursor_.column_ - count;
    if (next_column == cursor_.column_) {
        return;
    }
    cursor_.column_ = next_column;
    desired_column_ = CursorVirtualColumn(buffer);
}

void Window::MoveRight(const Buffer& buffer, size_t count) {
    const auto& line = buffer.GetLineAt(cursor_.row_);
    if (line.empty()) {
        return;
    }
    size_t max_column = line.size() - 1;
    if (cursor_.column_ >= max_column) {
        return;
    }
    size_t remaining = max_column - cursor_.column_;
    size_t next_column = (count >= remaining) ? max_column : cursor_.column_ + count;
    if (next_column == cursor_.column_) {
        return;
    }
    cursor_.column_ = next_column;
    desired_column_ = CursorVirtualColumn(buffer);
}

bool Window::MoveUp(const Buffer& buffer, size_t count) {
    if (cursor_.row_ == 0) {
        return false;
    }
    if (count >= cursor_.row_) {
        cursor_.row_ = 0;
    } else {
        cursor_.row_ -= count;
    }
    cursor_.column_ = ColumnFromDesired(buffer, cursor_.row_);
    return true;
}

bool Window::MoveDown(const Buffer& buffer, size_t count) {
    size_t last_row = buffer.GetLineCount() - 1;
    if (cursor_.row_ >= last_row) {
        return false;
    }
    size_t remaining = last_row - cursor_.row_;
    if (count >= remaining) {
        cursor_.row_ = last_row;
    } else {
        cursor_.row_ += count;
    }
    cursor_.column_ = ColumnFromDesired(buffer, cursor_.row_);
    return true;
}

void Window::SetViewportTop(const Buffer& buffer, size_t top) {
    size_t max_top = buffer.GetLineCount() > 0 ? buffer.GetLineCount() - 1 : 0;
    viewport_.top_ = std::min(top, max_top);
}

void Window::ResetViewport() {
    viewport_.top_ = 0;
    viewport_.left_ = 0;
}

}
