#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "engine/render/webgpu/recovering_renderer.hpp"
#include "engine/window/sdl/sdl_window.hpp"

namespace trillek::client {

struct Graphics {
	std::unique_ptr<engine::window::SdlWindow> window;
	std::unique_ptr<engine::render::RecoveringRenderer> renderer; // draws into `window`, so it goes first
};

// Opens the Client's window and starts the GPU as the Framework's RunApp does on the desktop, which the Client can't use
// because its Session steps around each Frame. The Player is asked before the game runs on a software adapter, and told
// when graphics can't start or stop for good. A run with CI set is never asked or told, so it can't hang on a message
// box. The result is empty when there is nothing to draw with; the reason is logged.
[[nodiscard]] Graphics StartGraphics(int width, int height, const std::string& title);

} // namespace trillek::client
