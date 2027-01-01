#ifndef MINIVIM_TYPES_HPP
#define MINIVIM_TYPES_HPP

#include <algorithm>
#include <cstddef>

namespace sjtu {

struct Position {
    size_t row_{0};
    size_t column_{0};
};

struct ScreenSize {
    size_t rows_{0};
    size_t columns_{0};
};

struct Viewport {
    size_t top_{0};
    size_t left_{0};
    size_t rows_{1};
    size_t columns_{1};
};

enum class Mode {
    Normal,
    Insert,
    CommandLine,
    Visual,
    VisualLine,
    Search,
};

enum class Motion {
    Left,
    Down,
    Up,
    Right,
};

inline bool PositionLess(const Position& a, const Position& b) {
    if (a.row_ != b.row_) {
        return a.row_ < b.row_;
    }
    return a.column_ < b.column_;
}

inline bool PositionEqual(const Position& a, const Position& b) {
    return a.row_ == b.row_ && a.column_ == b.column_;
}

inline size_t DecimalDigits(size_t value) {
    size_t digits = 1;
    while (value >= 10) {
        value /= 10;
        ++digits;
    }
    return digits;
}

inline size_t ComputeGutterWidth(size_t line_count, size_t viewport_rows, bool show_number, bool show_relativenumber) {
    if (!show_number && !show_relativenumber) {
        return 0;
    }
    size_t target = line_count;
    if (show_relativenumber && !show_number) {
        target = viewport_rows;
    } else if (show_relativenumber && show_number) {
        target = std::max(line_count, viewport_rows);
    }
    size_t digits = DecimalDigits(target);
    size_t field_width = std::max<size_t>(digits, 3);
    return field_width + 1;
}

}

#endif
