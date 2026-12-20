#pragma once

#include <eg/render/BackendKind.hpp>
#include <eg/render/IRenderer.hpp>

#include <memory>

namespace eg::render {

// Creates the renderer for a backend kind. Returns null when the kind is
// not compiled in (for example bgfx before D2).
std::unique_ptr<IRenderer> CreateRenderer(BackendKind kind);

} // namespace eg::render
