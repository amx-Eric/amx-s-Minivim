#include "Window.hpp"
#include "TextLayout.hpp"

#include <algorithm>
#include <cctype>

namespace sjtu {


void Window::Resize(ScreenSize terminal_size) {
    //底部留一行给命令或提示,其余作为正文区域;正文行数和列数都至少取1
    viewport_.rows_ = std::max<size_t>(1, terminal_size.rows_ - 1);
    viewport_.columns_ = std::max<size_t>(1, terminal_size.columns_);
    //修改视口即可
}

void Window::ApplyMotion(const Buffer& buffer, Motion motion) {
    //1. 根据方向调用对应的移动函数,Basic中每次移动一步,在Advanced中你可以改变count/添加别的case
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

    //2. 将行列限制在Normal模式的合法范围内(Buffer应始终至少有一行)
    std::string_view current_line = buffer.GetLineAt(cursor_.row_);
    if (!current_line.empty()) {
        cursor_.column_ = std::max<size_t>(0, std::min(cursor_.column_, current_line.size() - 1));
    } else {
        cursor_.column_ = 0;
    }

    //3. 调整视口,让移动后的光标可见(EnsureCursorVisible)
    EnsureCursorVisible(buffer);
}

void Window::EnsureCursorVisible(const Buffer& buffer) {
    //1. 光标高于或低于可见区域时,调整top_,使光标刚好进入区域
    if (cursor_.row_ < viewport_.top_) {
        viewport_.top_ = cursor_.row_;
    }
    else if (cursor_.row_ >= viewport_.top_ + viewport_.rows_) {
        viewport_.top_ = cursor_.row_ - viewport_.rows_ + 1;
    }

    //2. 把光标的字符下标换算成显示列,再用相同思路调整left_
    std::string_view current_line = buffer.GetLineAt(cursor_.row_);
    size_t render_column = BufferColumnToRenderColumn(current_line, cursor_.column_);
    if (render_column < viewport_.left_){
        viewport_.left_ = render_column;
    }
    else if (render_column >= viewport_.left_ + viewport_.columns_) {
        viewport_.left_ = render_column - viewport_.columns_ + 1;
    }
}

const Position& Window::GetCursor() const {
    //返回当前光标位置的只读引用
    return cursor_;
}

const Viewport& Window::GetViewport() const {
    //返回当前可见区域的只读引用,供Renderer绘制
   return viewport_;
}


void Window::SetCursor(const Buffer& buffer, Position position, bool allow_line_end) {
    //1. 先限制行号,再根据该行长度和allow_line_end限制列号
    //2. 用新位置更新上下移动时的目标显示列(是desired_column_吗???)
    //3. 调整视口,保证光标可见
    position.row_ = std::min(position.row_, buffer.GetLineCount() - 1);
    std::string_view current_line = buffer.GetLineAt(position.row_);
    if (allow_line_end) {
        position.column_ = std::min(position.column_, current_line.size());
    } else {
        if (!current_line.empty()) {
            position.column_ = std::max<size_t>(0, std::min(position.column_, current_line.size() - 1));
        } else {
            position.column_ = 0;
        }
    }

    cursor_ = position;

    desired_column_ = BufferColumnToRenderColumn(current_line, cursor_.column_);

    EnsureCursorVisible(buffer);
}


void Window::MoveLeft(const Buffer& buffer, std::size_t count) {
    //向左移动count个字符,最多到行首,并更新目标显示列
    cursor_.column_ = (cursor_.column_ >= count) ? (cursor_.column_ - count) : 0;
    std::string_view current_line = buffer.GetLineAt(cursor_.row_);
    desired_column_ = BufferColumnToRenderColumn(current_line, cursor_.column_);
}

void Window::MoveRight(const Buffer& buffer, std::size_t count) {
    //向右移动count个字符,最多到最后一个字符,并更新目标显示列
    std::string_view current_line = buffer.GetLineAt(cursor_.row_);
    if (!current_line.empty()) {
        cursor_.column_ = std::max<size_t>(0, std::min(cursor_.column_ + count, current_line.size() - 1));
    }
    desired_column_ = BufferColumnToRenderColumn(current_line, cursor_.column_);
}


void Window::MoveUp(const Buffer& buffer, std::size_t count) {
    //先算目标行,最多到第一行,再将期望的显示列换算成目标行的字符下标
    //经过短行时不要更新desired_screen_column_,这样继续移动到长行时能回到原来的列
    cursor_.row_ = (cursor_.row_ >= count) ? (cursor_.row_ - count) : 0;

    std::string_view current_line = buffer.GetLineAt(cursor_.row_);
    cursor_.column_ = RenderColumnToBufferColumn(current_line, desired_column_);
    if (!current_line.empty()) {
        cursor_.column_ = std::max<size_t>(0, std::min(cursor_.column_, current_line.size() - 1));
    } else {
        cursor_.column_ = 0;
    }
}

void Window::MoveDown(const Buffer& buffer, std::size_t count) {
    //先算目标行,最多到最后一行,再根据desired_screen_column_寻找目标字符
    //与向上移动一样,保留期望显示列
    cursor_.row_ = std::min(cursor_.row_ + count, buffer.GetLineCount() - 1);

    std::string_view current_line = buffer.GetLineAt(cursor_.row_);
    cursor_.column_ = RenderColumnToBufferColumn(current_line, desired_column_);
    if (!current_line.empty()) {
        cursor_.column_ = std::max<size_t>(0, std::min(cursor_.column_, current_line.size() - 1));
    } else {
        cursor_.column_ = 0;
    }
}

} // namespace sjtu