#include <catch2/catch2.hpp>

#include "rndr/application.hpp"

namespace
{
class CountingHandler final : public Rndr::FrameHandler
{
public:
    CountingHandler(int stop_after, int* frames, bool* destroyed) : m_stop_after(stop_after), m_frames(frames), m_destroyed(destroyed) {}
    ~CountingHandler() override { *m_destroyed = true; }

    bool Frame(Rndr::f32 delta_seconds) override
    {
        CHECK(delta_seconds >= 0);
        REQUIRE_FALSE(*m_destroyed);
        ++*m_frames;
        return *m_frames < m_stop_after;
    }

private:
    int m_stop_after;
    int* m_frames;
    bool* m_destroyed;
};

class OwningHandler final : public Rndr::FrameHandler
{
public:
    explicit OwningHandler(Opal::ScopePtr<Rndr::Application> app) : m_app(std::move(app)) {}

    bool Frame(Rndr::f32) override
    {
        m_app->ProcessSystemEvents();
        return false;
    }

private:
    Opal::ScopePtr<Rndr::Application> m_app;
};
}  // namespace

TEST_CASE("Init", "[init]")
{
    SECTION("Default create and destroy")
    {
        auto app = Rndr::Application::Create();
        REQUIRE(app.HasValue());
        REQUIRE(app.GetValue() != nullptr);
    }
    SECTION("Second live application reports InvalidArgument")
    {
        auto app = Rndr::Application::Create();
        REQUIRE(app.HasValue());
        auto second = Rndr::Application::Create();
        REQUIRE_FALSE(second.HasValue());
        REQUIRE(second.GetError() == Rndr::ErrorCode::InvalidArgument);
    }
}

TEST_CASE("RunFrames", "[init]")
{
    SECTION("Runs until a frame returns false, then destroys the handler")
    {
        int frames = 0;
        bool destroyed = false;
        Rndr::Application::RunFrames(Opal::MakeScoped<Rndr::FrameHandler, CountingHandler>(Opal::GetDefaultAllocator(), 3, &frames, &destroyed));
        REQUIRE(frames == 3);
        REQUIRE(destroyed);
    }
    SECTION("The handler can own the Application")
    {
        auto app = Rndr::Application::Create();
        REQUIRE(app.HasValue());
        Rndr::Application::RunFrames(Opal::MakeScoped<Rndr::FrameHandler, OwningHandler>(Opal::GetDefaultAllocator(), std::move(app).GetValue()));
        REQUIRE(Rndr::Application::Get() == nullptr);
    }
    SECTION("No handler does nothing")
    {
        Rndr::Application::RunFrames(Opal::ScopePtr<Rndr::FrameHandler>());
    }
}
