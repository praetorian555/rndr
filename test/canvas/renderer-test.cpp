#include <catch2/catch2.hpp>

#include "canvas-test-common.hpp"

#include "opal/container/ref.h"
#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/renderers/cubemap-renderer.hpp"
#include "rndr/canvas/renderers/grid-renderer.hpp"
#include "rndr/canvas/renderers/pbr-renderer.hpp"
#include "rndr/canvas/renderers/shape-renderer.hpp"
#include "rndr/generic-window.hpp"

// The renderers read their shaders from assets/shaders, which the web bake reads too. A renderer that cannot find or
// compile its shader fails to create, so creating each one checks its file is where the bake and the renderer agree.
TEST_CASE("Canvas renderers load their shaders from the assets", "[canvas]")
{
    Opal::ScopePtr<Rndr::Application> app;
    Opal::Ref<Rndr::GenericWindow> window;
    Rndr::Canvas::Context context = CanvasTest::CreateTestContext(app, window);

    SECTION("Grid")
    {
        CanvasTest::Unwrap(Rndr::Canvas::GridRenderer::Create(Opal::Ref{context}));
    }
    SECTION("Shape")
    {
        CanvasTest::Unwrap(Rndr::Canvas::ShapeRenderer::Create(Opal::Ref{context}));
    }
    SECTION("Cube map")
    {
        CanvasTest::Unwrap(Rndr::Canvas::CubemapRenderer::Create(Opal::Ref{context}));
    }
    SECTION("PBR")
    {
        CanvasTest::Unwrap(Rndr::Canvas::PbrRenderer::Create(Opal::Ref{context}));
    }
}
