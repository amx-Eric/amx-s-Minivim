#ifndef MINIVIM_RENDERER_HPP
#define MINIVIM_RENDERER_HPP

#include <string>
#include <string_view>

#include "Buffer.hpp"
#include "Types.hpp"
#include "Window.hpp"

namespace sjtu {

struct RenderState {
    Mode mode_{Mode::Normal};
    std::string command_{};
    std::string message_{};
    std::string search_input_{};
    char search_leader_{'/'};
    bool show_number_{false};
    bool show_relativenumber_{false};
    bool has_visual_anchor_{false};
    Position visual_anchor_{};
};

class Renderer {
public:
    std::string Render(const Buffer& buffer, const Window& window, const RenderState& state) const;

private:
    static std::string ExpandForDisplay(std::string_view line);
};

}

#endif
