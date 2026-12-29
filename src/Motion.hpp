#ifndef MINIVIM_MOTION_HPP
#define MINIVIM_MOTION_HPP

#include <array>
#include <optional>
#include <string>

#include "Buffer.hpp"
#include "Command.hpp"
#include "Types.hpp"

namespace sjtu {

struct SearchState {
    std::string pattern{};
    bool forward_{true};
};

struct MotionContext {
    const std::array<std::optional<Position>, 26>* marks_{nullptr};
    const SearchState* search_{nullptr};
    size_t desired_column_{0};
};

struct MotionOutcome {
    enum class CurswantMode {
        Actual,
        Preserve,
        Sentinel,
    };

    bool ok_{false};
    Position target_{};
    CurswantMode curswant_mode_{CurswantMode::Actual};
    bool linewise_{false};
    bool explicit_range_{false};
    bool inclusive_{false};
    Position char_start_{};
    Position char_end_{};
    bool visual_positions_{false};
    Position visual_anchor_{};
    Position visual_active_{};
    size_t line_start_{0};
    size_t line_end_{0};
};

Position NextCharPosition(const Buffer& buffer, Position position);
MotionOutcome ResolveMotion(const Buffer& buffer, const MotionSpec& spec, size_t count,
                            bool has_explicit_count, Position cursor, const MotionContext& context,
                            bool for_operator, bool visual_mode = false);
MotionOutcome ResolveTextObject(const Buffer& buffer, Position cursor, const MotionSpec& spec, size_t count,
                                bool operator_context = false);
MotionOutcome ResolveVisualWordObject(const Buffer& buffer, Position anchor, Position active,
                                      const MotionSpec& spec, size_t count);
MotionOutcome ResolveVisualBracketObject(const Buffer& buffer, Position anchor, Position active,
                                         const MotionSpec& spec, size_t count);
std::optional<Position> FindNextSearch(const Buffer& buffer, const std::string& pattern,
                                       Position cursor, bool forward, size_t count);

}

#endif
