#ifndef MINIVIM_WINDOW_HPP
#define MINIVIM_WINDOW_HPP

#include <cstddef>
#include <optional>

#include "Buffer.hpp"
#include "Types.hpp"

namespace sjtu {

class Window {
public:
    void Resize(ScreenSize size);
    void ApplyMotion(const Buffer& buffer, Motion motion);
    void EnsureCursorVisible(const Buffer& buffer);
    void SetCursor(const Buffer& buffer, Position position, bool allow_line_end);
    void SetCursorKeepColumn(const Buffer& buffer, Position position, bool allow_line_end);
    void SetCursorAndDesired(const Buffer& buffer, Position position, size_t desired_column, bool allow_line_end);

    const Position& GetCursor() const;
    const Viewport& GetViewport() const;

    void SetGutterWidth(size_t width);
    size_t GetGutterWidth() const;
    size_t TextColumns() const;

    void SetCursorContext(bool insert, std::optional<Position> anchor);
    void InvalidateVirtualColumn();
    size_t CursorVirtualColumn(const Buffer& buffer) const;

    size_t GetDesiredColumn() const;
    void SetDesiredColumn(size_t desired_column);

    Position ClampPosition(const Buffer& buffer, Position position, bool allow_line_end) const;
    size_t ColumnFromDesired(const Buffer& buffer, size_t row) const;

    void MoveLeft(const Buffer& buffer, size_t count);
    void MoveRight(const Buffer& buffer, size_t count);
    bool MoveUp(const Buffer& buffer, size_t count);
    bool MoveDown(const Buffer& buffer, size_t count);

    void SetViewportTop(const Buffer& buffer, size_t top);
    void ResetViewport();

private:
    Position cursor_{};
    Viewport viewport_{};
    size_t desired_column_{0};
    size_t gutter_width_{0};
    bool insert_context_{false};
    std::optional<Position> anchor_context_;
    mutable bool vcol_valid_{false};
    mutable Position vcol_position_{};
    mutable size_t vcol_version_{0};
    mutable size_t vcol_{0};
};

}

#endif
