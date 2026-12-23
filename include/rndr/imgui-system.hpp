#pragma once

#include "opal/clonable-base.h"

#include "rndr/export.h"
#include "rndr/generic-window.hpp"
#include "rndr/system-message-handler.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

class Application;

struct ImGuiContextDesc : Opal::ClonableBase<ImGuiContextDesc>
{
    bool enable_keyboard_navigation = true;
    bool enable_gamepad_navigation = false;
    Opal::StringUtf8 font_path;
    f32 font_size_in_pixels = 16;
    f32 alpha_multiplier = 1.0f;

    OPAL_CLONE_FIELDS(enable_keyboard_navigation, enable_gamepad_navigation, font_path, font_size_in_pixels, alpha_multiplier);
};

class RNDR_API ImGuiContext : public SystemMessageHandler
{
public:
    ImGuiContext(Opal::Ref<Application> app, Opal::Ref<GenericWindow> window, const ImGuiContextDesc& desc = {});
    ~ImGuiContext() override;

    bool Destroy();

    void StartFrame();
    void EndFrame();

    bool OnWindowClose(GenericWindow&) override { return false; }
    void OnWindowSizeChanged(const GenericWindow& window, i32 width, i32 height) override;
    bool OnButtonDown(const GenericWindow& window, InputPrimitive key_code, bool is_repeated) override;
    bool OnButtonUp(const GenericWindow& window, InputPrimitive key_code, bool is_repeated) override;
    bool OnCharacter(const GenericWindow& window, uchar32 character, bool is_repeated) override;
    bool OnMouseButtonDown(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseButtonUp(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseDoubleClick(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseWheel(const GenericWindow& window, f32 wheel_delta, const Vector2i& cursor_position) override;
    bool OnMouseMove(const GenericWindow& window, f32 delta_x, f32 delta_y, const Vector2i& cursor_position) override;

private:
    Opal::Ref<Application> m_app;
    Opal::Ref<GenericWindow> m_window;

    bool m_is_initialized = false;
    bool m_frame_started = false;
    bool m_is_demo_window_opened = false;
};

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES
