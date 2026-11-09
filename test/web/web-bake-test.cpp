// The web build of what rndr_bake generated for test/shaders/bake-test.slang: the step runs the host's tool, and this
// compiles the generated header, with its static_asserts, and the source under emscripten. For now it only reports
// what the shader holds; filling its buffers on a GPU and reading them back is the next step of the bake plan.

#include <cstdio>

#include "bake-test.baked.hpp"

int main()
{
    namespace Baked = Rndr::Test::Baked::BakeTest;
    const Baked::FrameConstants frame{};
    std::printf("bake-test: %llu bytes of WGSL, %llu bindings, FrameConstants is %zu bytes\n",
                static_cast<unsigned long long>(Baked::k_shader.code_size), static_cast<unsigned long long>(Baked::k_shader.binding_count),
                sizeof(frame));
    return 0;
}
