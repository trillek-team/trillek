#include "graphics.hpp"

#include <expected>
#include <utility>

#include <spdlog/spdlog.h>

#include "engine/core/core.hpp"
#include "engine/gfx/gfx.hpp"
#include "engine/render/webgpu/webgpu_renderer.hpp"

namespace trillek::client {

namespace {

using engine::render::RecoveringRenderer;
using engine::render::WebGpuRenderer;
using engine::window::SdlWindow;

bool Unattended() { return engine::core::ReadEnv("CI").has_value(); }

// ENGINE_NO_HARDWARE_GPU leaves GPUs out, to try the software path on a PC that has one.
engine::gfx::GpuStartOptions GpuOptions(const SdlWindow& window) {
	engine::gfx::GpuStartOptions options{.hardware = !engine::core::ReadEnv("ENGINE_NO_HARDWARE_GPU").has_value()};
	if (!Unattended()) {
		options.run_on_software = [&window](const std::string_view reason) {
			return window.Ask(
				engine::gfx::NoHardwareAdapterMessage(reason),
				engine::gfx::kRunAnywayButton,
				engine::gfx::kQuitButton
			);
		};
	}
	return options;
}

// The Renderer on `gpu`, made again on a new device when the device is lost.
std::unique_ptr<RecoveringRenderer>
MakeRenderer(engine::gfx::Gpu gpu, SdlWindow& window, engine::gfx::GpuStartOptions options) {
	// Nobody is asked again: a software adapter only when the game already ran on one.
	options.run_on_software = [software = gpu.software](std::string_view) { return software; };
	const std::string assetDirectory = window.AssetDirectory();
	auto first = std::make_unique<WebGpuRenderer>(std::move(gpu), window.Surface(), assetDirectory);
	auto restart = [&window, assetDirectory, options]() -> std::expected<std::unique_ptr<WebGpuRenderer>, std::string> {
		auto restarted = engine::gfx::RestartGpu(options);
		if (!restarted) {
			return std::unexpected(std::move(restarted.error().reason));
		}
		if (!*restarted) {
			return nullptr;
		}
		window.AttachGpu(**restarted);
		return std::make_unique<WebGpuRenderer>(**std::move(restarted), window.Surface(), assetDirectory);
	};
	auto failed = [&window](const std::string_view reason) {
		if (!Unattended()) {
			window.ShowError(engine::gfx::RecoveryFailedMessage(reason));
		}
	};
	return std::make_unique<RecoveringRenderer>(std::move(first), std::move(restart), std::move(failed));
}

} // namespace

Graphics StartGraphics(const int width, const int height, const std::string& title) {
	auto window = std::make_unique<SdlWindow>();
	window->Init(width, height, title);
	if (!window->IsOpen()) {
		return {};
	}
	const auto options = GpuOptions(*window);
	auto gpu = engine::gfx::StartGpu(options);
	if (!gpu) {
		spdlog::critical("The game can't start its graphics: {}", gpu.error().reason);
		// A Player who quit at the software prompt has already been told; anyone else hears why.
		if (gpu.error().kind != engine::gfx::GpuStartError::Kind::Declined && !Unattended()) {
			window->ShowError(engine::gfx::NoAdapterMessage(gpu.error().reason));
		}
		return {};
	}
	window->AttachGpu(*gpu);
	auto renderer = MakeRenderer(*std::move(gpu), *window, options);
	return {.window = std::move(window), .renderer = std::move(renderer)};
}

} // namespace trillek::client
