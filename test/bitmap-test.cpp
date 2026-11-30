#include <catch2/catch2.hpp>

#include "opal/container/in-place-array.h"

#include "rndr/bitmap.hpp"

TEST_CASE("Bitmap", "[bitmap]")
{
    SECTION("Create with zeroed data")
    {
        auto bitmap_result = Rndr::Bitmap::Create(3, 4, 5, Rndr::PixelFormat::R8G8B8A8_UNORM, 1);
        REQUIRE(bitmap_result.HasValue());
        Rndr::Bitmap bitmap = std::move(bitmap_result).GetValue();
        REQUIRE(bitmap.IsValid());
        REQUIRE(bitmap.GetWidth() == 3);
        REQUIRE(bitmap.GetHeight() == 4);
        REQUIRE(bitmap.GetDepth() == 5);
        REQUIRE(bitmap.GetComponentCount() == 4);
        REQUIRE(bitmap.GetPixelSize() == 4);
        REQUIRE(bitmap.GetRowSize() == 12);
        REQUIRE(bitmap.GetSize2D() == 48);
        REQUIRE(bitmap.GetSize3D() == 240);
        REQUIRE(bitmap.GetData() != nullptr);
        REQUIRE(bitmap.GetData()[0] == 0);
        REQUIRE(bitmap.GetData()[60] == 0);
        REQUIRE(bitmap.GetData()[123] == 0);
        REQUIRE(bitmap.GetData()[239] == 0);
    }
    SECTION("Create with custom data that fit and low precision components")
    {
        constexpr int k_width = 1;
        constexpr int k_height = 2;
        constexpr int k_depth = 3;
        constexpr int k_size = k_width * k_height * k_depth * 4;
        Opal::InPlaceArray<uint8_t, k_size> data;
        for (int i = 0; i < k_size; ++i)
        {
            (*data[i]) = static_cast<uint8_t>(i + 1);
        }
        auto bitmap_result = Rndr::Bitmap::Create(k_width, k_height, k_depth, Rndr::PixelFormat::R8G8B8A8_UNORM, 1, Opal::AsWritableBytes(data));
        REQUIRE(bitmap_result.HasValue());
        Rndr::Bitmap bitmap = std::move(bitmap_result).GetValue();
        REQUIRE(bitmap.IsValid());
        REQUIRE(bitmap.GetWidth() == 1);
        REQUIRE(bitmap.GetHeight() == 2);
        REQUIRE(bitmap.GetDepth() == 3);
        REQUIRE(bitmap.GetComponentCount() == 4);
        REQUIRE(bitmap.GetPixelSize() == 4);
        REQUIRE(bitmap.GetRowSize() == 4);
        REQUIRE(bitmap.GetSize2D() == 8);
        REQUIRE(bitmap.GetSize3D() == 24);
        REQUIRE(bitmap.GetData() != nullptr);
        REQUIRE(bitmap.GetData()[0] == 1);
        REQUIRE(bitmap.GetData()[3] == 4);
        REQUIRE(bitmap.GetData()[9] == 10);
        REQUIRE(bitmap.GetData()[23] == 24);

        SECTION("Get pixel")
        {
            const Rndr::Vector4f ref_pixel{21 / 255.0f, 22 / 255.0f, 23 / 255.0f, 24 / 255.0f};
            REQUIRE(Opal::IsEqual(bitmap.GetPixel(0, 1, 2), ref_pixel, 0.000001f) == true);
        }
        SECTION("Set pixel")
        {
            const Rndr::Vector4f ref_pixel{21 / 255.0f, 22 / 255.0f, 23 / 255.0f, 24 / 255.0f};
            REQUIRE(Opal::IsEqual(bitmap.GetPixel(0, 1, 2), ref_pixel, 0.000001f) == true);
            const Rndr::Vector4f new_pixel{5 / 255.0f, 6 / 255.0f, 7 / 255.0f, 8 / 255.0f};
            bitmap.SetPixel(0, 1, 2, 0, new_pixel);
            REQUIRE(Opal::IsEqual(bitmap.GetPixel(0, 1, 2), new_pixel, 0.000001f) == true);
        }
    }
    SECTION("Create with custom data that fit and high precision components")
    {
        constexpr int k_width = 1;
        constexpr int k_height = 2;
        constexpr int k_depth = 3;
        constexpr int k_size = k_width * k_height * k_depth * 4;
        Opal::InPlaceArray<float, k_size> data_float;
        for (int i = 0; i < k_size; ++i)
        {
            (*data_float[i]) = static_cast<float>(i + 1);
        }
        Opal::InPlaceArray<uint8_t, k_size * sizeof(float)> data;
        memcpy(data.GetData(), data_float.GetData(), k_size * sizeof(float));
        auto bitmap_result = Rndr::Bitmap::Create(k_width, k_height, k_depth, Rndr::PixelFormat::R32G32B32A32_SFLOAT, 1, Opal::AsWritableBytes(data));
        REQUIRE(bitmap_result.HasValue());
        Rndr::Bitmap bitmap = std::move(bitmap_result).GetValue();
        REQUIRE(bitmap.IsValid());
        REQUIRE(bitmap.GetWidth() == 1);
        REQUIRE(bitmap.GetHeight() == 2);
        REQUIRE(bitmap.GetDepth() == 3);
        REQUIRE(bitmap.GetComponentCount() == 4);
        REQUIRE(bitmap.GetPixelSize() == 16);
        REQUIRE(bitmap.GetRowSize() == 16);
        REQUIRE(bitmap.GetSize2D() == 32);
        REQUIRE(bitmap.GetSize3D() == 96);
        REQUIRE(bitmap.GetData() != nullptr);

        SECTION("Get pixel")
        {
            const Rndr::Vector4f ref_pixel{21.0f, 22.0f, 23.0f, 24.0f};
            REQUIRE(Opal::IsEqual(bitmap.GetPixel(0, 1, 2), ref_pixel, 0.000001f) == true);
        }
        SECTION("Set pixel")
        {
            const Rndr::Vector4f ref_pixel{21.0f, 22.0f, 23.0f, 24.0f};
            REQUIRE(Opal::IsEqual(bitmap.GetPixel(0, 1, 2), ref_pixel, 0.000001f) == true);
            const Rndr::Vector4f new_pixel{1.0f, 2.0f, 3.0f, 4.0f};
            bitmap.SetPixel(0, 1, 2, 0, new_pixel);
            REQUIRE(Opal::IsEqual(bitmap.GetPixel(0, 1, 2), new_pixel, 0.000001f) == true);
        }
    }
    SECTION("Create with custom data that is smaller then the bitmap")
    {
        constexpr int k_width = 1;
        constexpr int k_height = 2;
        constexpr int k_depth = 3;
        constexpr int k_size = k_width * k_height * k_depth * 4;
        Opal::InPlaceArray<uint8_t, k_size / 2> data;
        for (int i = 0; i < k_size / 2; ++i)
        {
            (*data[i]) = static_cast<uint8_t>(i + 1);
        }
        auto bitmap_result = Rndr::Bitmap::Create(k_width, k_height, k_depth, Rndr::PixelFormat::R8G8B8A8_UNORM, 1, Opal::AsWritableBytes(data));
        REQUIRE(bitmap_result.HasValue());
        Rndr::Bitmap bitmap = std::move(bitmap_result).GetValue();
        REQUIRE(bitmap.IsValid());
        REQUIRE(bitmap.GetWidth() == 1);
        REQUIRE(bitmap.GetHeight() == 2);
        REQUIRE(bitmap.GetDepth() == 3);
        REQUIRE(bitmap.GetComponentCount() == 4);
        REQUIRE(bitmap.GetPixelSize() == 4);
        REQUIRE(bitmap.GetRowSize() == 4);
        REQUIRE(bitmap.GetSize2D() == 8);
        REQUIRE(bitmap.GetSize3D() == 24);
        REQUIRE(bitmap.GetData() != nullptr);
        REQUIRE(bitmap.GetData()[0] == 1);
        REQUIRE(bitmap.GetData()[3] == 4);
        REQUIRE(bitmap.GetData()[9] == 10);
        REQUIRE(bitmap.GetData()[20] == 0);
        REQUIRE(bitmap.GetData()[23] == 0);
    }
    SECTION("Create with custom data that is larger then bitmap")
    {
        constexpr int k_width = 1;
        constexpr int k_height = 2;
        constexpr int k_depth = 3;
        constexpr int k_size = k_width * k_height * k_depth * 4;
        Opal::InPlaceArray<uint8_t, k_size * 2> data;
        for (int i = 0; i < k_size * 2; ++i)
        {
            (*data[i]) = static_cast<uint8_t>(i + 1);
        }
        auto bitmap_result = Rndr::Bitmap::Create(k_width, k_height, k_depth, Rndr::PixelFormat::R8G8B8A8_UNORM, 1, Opal::AsWritableBytes(data));
        REQUIRE(bitmap_result.HasValue());
        Rndr::Bitmap bitmap = std::move(bitmap_result).GetValue();
        REQUIRE(bitmap.IsValid());
        REQUIRE(bitmap.GetWidth() == 1);
        REQUIRE(bitmap.GetHeight() == 2);
        REQUIRE(bitmap.GetDepth() == 3);
        REQUIRE(bitmap.GetComponentCount() == 4);
        REQUIRE(bitmap.GetPixelSize() == 4);
        REQUIRE(bitmap.GetRowSize() == 4);
        REQUIRE(bitmap.GetSize2D() == 8);
        REQUIRE(bitmap.GetSize3D() == 24);
        REQUIRE(bitmap.GetData() != nullptr);
        REQUIRE(bitmap.GetData()[0] == 1);
        REQUIRE(bitmap.GetData()[3] == 4);
        REQUIRE(bitmap.GetData()[9] == 10);
        REQUIRE(bitmap.GetData()[23] == 24);
    }
    SECTION("Creating invalid bitmaps")
    {
        REQUIRE(Rndr::Bitmap::Create(0, 0, 0, Rndr::PixelFormat::R8G8B8A8_UNORM, 1).GetError() == Rndr::ErrorCode::InvalidArgument);
        REQUIRE(Rndr::Bitmap::Create(-1, 2, 2, Rndr::PixelFormat::R8G8B8A8_UNORM, 1).GetError() == Rndr::ErrorCode::InvalidArgument);
        REQUIRE(Rndr::Bitmap::Create(2, -1, 2, Rndr::PixelFormat::R8G8B8A8_UNORM, 1).GetError() == Rndr::ErrorCode::InvalidArgument);
        REQUIRE(Rndr::Bitmap::Create(2, 2, 0, Rndr::PixelFormat::R8G8B8A8_UNORM, 1).GetError() == Rndr::ErrorCode::InvalidArgument);
        REQUIRE(Rndr::Bitmap::Create(2, 2, -1, Rndr::PixelFormat::R8G8B8A8_UNORM, 1).GetError() == Rndr::ErrorCode::InvalidArgument);
        REQUIRE(Rndr::Bitmap::Create(2, 2, 2, Rndr::PixelFormat::Undefined, 1).GetError() == Rndr::ErrorCode::InvalidArgument);
    }
    SECTION("Check if pixel format is supported")
    {
        REQUIRE(Rndr::Bitmap::IsPixelFormatSupported(Rndr::PixelFormat::R8G8B8A8_UNORM) == true);
        REQUIRE(Rndr::Bitmap::IsPixelFormatSupported(Rndr::PixelFormat::R32G32B32A32_SFLOAT)
                == true);
        REQUIRE(Rndr::Bitmap::IsPixelFormatSupported(Rndr::PixelFormat::Undefined) == false);
    }
}
