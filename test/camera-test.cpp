#include <catch2/catch2.hpp>

#include "rndr/projections.hpp"
#include "rndr/projection-camera.hpp"

TEST_CASE("Perspective", "ProjectionCamera")
{
    constexpr float k_vertical_fov = 90.0f;
    constexpr float k_near_plane = 0.1f;
    constexpr float k_far_plane = 1000.0f;
    constexpr int k_screen_width = 1920;
    constexpr int k_screen_height = 1080;
    constexpr float k_aspect_ratio = static_cast<float>(k_screen_width) / static_cast<float>(k_screen_height);

    const Rndr::Quaternionf identity_rotation = Rndr::Quaternionf::Identity();

    Rndr::ProjectionCameraDesc desc;
    desc.vertical_fov = k_vertical_fov;
    desc.near = k_near_plane;
    desc.far = k_far_plane;
    Rndr::ProjectionCamera camera(Rndr::Point3f{0.0f, 0.0f, 0.0f}, identity_rotation, k_screen_width, k_screen_height, desc);

    REQUIRE(camera.GetPosition() == Rndr::Point3f{0.0f, 0.0f, 0.0f});
    REQUIRE(camera.GetRotation() == identity_rotation);

    REQUIRE(camera.GetDesc().vertical_fov == k_vertical_fov);
    REQUIRE(camera.GetDesc().near == k_near_plane);
    REQUIRE(camera.GetDesc().far == k_far_plane);

    REQUIRE(camera.FromCameraToNDC() == Rndr::PerspectiveOpenGL(k_vertical_fov, k_aspect_ratio, k_near_plane, k_far_plane));

    const Rndr::Quaternionf test_rotation(Opal::Rotate(Rndr::Rotatorf{1.0f, 2.0f, 3.0f}));
    camera.SetPositionAndRotation(Rndr::Point3f{1.0f, 2.0f, 3.0f}, test_rotation);
    REQUIRE(camera.GetPosition() == Rndr::Point3f{1.0f, 2.0f, 3.0f});
    REQUIRE(camera.GetRotation() == test_rotation);
}

TEST_CASE("Orthographic", "ProjectionCamera")
{
    constexpr float k_near_plane = 0.0f;
    constexpr float k_far_plane = 1000.0f;
    constexpr int k_screen_width = 1920;
    constexpr int k_screen_height = 1080;
    constexpr int k_orthographic_width = 100;
    constexpr float k_aspect_ratio = static_cast<float>(k_screen_width) / static_cast<float>(k_screen_height);

    const Rndr::Quaternionf identity_rotation = Rndr::Quaternionf::Identity();

    Rndr::ProjectionCameraDesc desc;
    desc.near = k_near_plane;
    desc.far = k_far_plane;
    desc.projection = Rndr::ProjectionType::Orthographic;
    desc.orthographic_width = k_orthographic_width;
    Rndr::ProjectionCamera camera(Rndr::Point3f{0.0f, 0.0f, 0.0f}, identity_rotation, k_screen_width, k_screen_height, desc);

    REQUIRE(camera.GetPosition() == Rndr::Point3f{0.0f, 0.0f, 0.0f});
    REQUIRE(camera.GetRotation() == identity_rotation);

    // Add test checks for GetProperties.
    REQUIRE(camera.GetDesc().near == k_near_plane);
    REQUIRE(camera.GetDesc().far == k_far_plane);
    REQUIRE(camera.GetDesc().projection == Rndr::ProjectionType::Orthographic);
    REQUIRE(camera.GetDesc().orthographic_width == k_orthographic_width);

    const float half_width = k_orthographic_width / 2.0f;
    const float half_height = half_width / k_aspect_ratio;
    REQUIRE(camera.FromCameraToNDC() ==
            Rndr::OrthographicOpenGL(-half_width, half_width, -half_height, half_height, k_near_plane, k_far_plane));

    const Rndr::Rotatorf test_rotator{1.0f, 2.0f, 3.0f};
    const Rndr::Quaternionf test_rotation(Opal::Rotate(test_rotator));
    camera.SetPositionAndRotation(Rndr::Point3f{1.0f, 2.0f, 3.0f}, test_rotation);
    REQUIRE(camera.GetPosition() == Rndr::Point3f{1.0f, 2.0f, 3.0f});
    REQUIRE(camera.GetRotation() == test_rotation);

    const Rndr::Matrix4x4f ref = Opal::Translate(Rndr::Vector3f{1.0f, 2.0f, 3.0f}) * Opal::Rotate(test_rotation);
    REQUIRE(camera.FromCameraToWorld() == ref);
    REQUIRE(camera.FromWorldToCamera() == Opal::Inverse(ref).GetValue());
}
namespace
{
/** Where @p m takes the view-space point, after the divide by w. */
Rndr::Vector3f Project(const Rndr::Matrix4x4f& m, float x, float y, float z)
{
    float out[4];
    for (int r = 0; r < 4; ++r)
    {
        out[r] = m.elements[r][0] * x + m.elements[r][1] * y + m.elements[r][2] * z + m.elements[r][3];
    }
    return Rndr::Vector3f(out[0] / out[3], out[1] / out[3], out[2] / out[3]);
}

void RequireNear(const Rndr::Vector3f& actual, float x, float y, float z)
{
    REQUIRE(actual.x == Catch::Approx(x).margin(1e-6));
    REQUIRE(actual.y == Catch::Approx(y).margin(1e-6));
    REQUIRE(actual.z == Catch::Approx(z).margin(1e-6));
}
}  // namespace

TEST_CASE("The WebGPU projections keep y up and map depth to 0 to 1", "ProjectionCamera")
{
    SECTION("Orthographic")
    {
        const Rndr::Matrix4x4f m = Rndr::OrthographicWebGPU(-4, 4, -2, 2, 1, 11);
        RequireNear(Project(m, -4, -2, -1), -1, -1, 0);
        RequireNear(Project(m, 4, 2, -11), 1, 1, 1);
        RequireNear(Project(m, 0, 0, -6), 0, 0, 0.5f);
    }
    SECTION("Perspective")
    {
        // A 90 degree field of view reaches y = 1 at a distance of 1, and twice as far across at an aspect of 2.
        const Rndr::Matrix4x4f m = Rndr::PerspectiveWebGPU(90, 2, 1, 10);
        RequireNear(Project(m, 0, 1, -1), 0, 1, 0);
        RequireNear(Project(m, 2, 0, -1), 1, 0, 0);
        RequireNear(Project(m, 0, 0, -10), 0, 0, 1);
    }
    SECTION("Only y differs from the Vulkan pair")
    {
        const Rndr::Matrix4x4f web_perspective = Rndr::PerspectiveWebGPU(60, 1.5f, 0.1f, 100);
        const Rndr::Matrix4x4f vulkan_perspective = Rndr::PerspectiveVulkan(60, 1.5f, 0.1f, 100);
        const Rndr::Matrix4x4f web_orthographic = Rndr::OrthographicWebGPU(-3, 5, -1, 7, 0.5f, 20);
        const Rndr::Matrix4x4f vulkan_orthographic = Rndr::OrthographicVulkan(-3, 5, -1, 7, 0.5f, 20);
        for (int r = 0; r < 4; ++r)
        {
            for (int c = 0; c < 4; ++c)
            {
                const float sign = r == 1 ? -1.0f : 1.0f;
                REQUIRE(web_perspective.elements[r][c] == sign * vulkan_perspective.elements[r][c]);
                REQUIRE(web_orthographic.elements[r][c] == sign * vulkan_orthographic.elements[r][c]);
            }
        }
    }
}
