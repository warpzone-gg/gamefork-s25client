// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Settings.h"
#include "ogl/glSmartBitmap.h"
#include "ogl/glTexturePacker.h"
#include "ogl/hdUpscale.h"
#include "uiHelper/uiHelpers.hpp"
#include "libsiedler2/ArchivItem_Bitmap_Raw.h"
#include "libsiedler2/PixelBufferBGRA.h"
#include <boost/test/unit_test.hpp>
#include <array>

BOOST_TEST_DONT_PRINT_LOG_VALUE(libsiedler2::ColorBGRA)

using libsiedler2::ColorBGRA;
using libsiedler2::PixelBufferBGRA;

namespace {
const ColorBGRA red(0, 0, 0xFF, 0xFF);
const ColorBGRA clear{};

struct HdOn
{
    HdOn() { SETTINGS.video.hdGraphics = true; }
    ~HdOn() { SETTINGS.video.hdGraphics = false; }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(HdGraphics, uiHelper::Fixture)

BOOST_AUTO_TEST_CASE(OriginalIsDefault)
{
    BOOST_TEST(!SETTINGS.video.hdGraphics);
    BOOST_TEST(hd::textureScale() == 1u);
    HdOn on;
    BOOST_TEST(hd::textureScale() == 2u);
}

BOOST_AUTO_TEST_CASE(UniformStaysUniform)
{
    const PixelBufferBGRA src(3, 4, red);
    const PixelBufferBGRA dst = hd::scale2x(src);
    BOOST_TEST_REQUIRE(dst.getWidth() == 6u);
    BOOST_TEST_REQUIRE(dst.getHeight() == 8u);
    for(unsigned i = 0; i < dst.getNumPixels(); ++i)
        BOOST_TEST(dst.get(i) == red);
}

BOOST_AUTO_TEST_CASE(DiagonalEdgeIsSmoothed)
{
    // R R .
    // R . .    -> the hole at the corner gets its upper-left quarter filled
    // . . .
    PixelBufferBGRA src(3, 3, clear);
    src.set(0, 0, red);
    src.set(1, 0, red);
    src.set(0, 1, red);
    const PixelBufferBGRA dst = hd::scale2x(src);
    BOOST_TEST(dst.get(2, 2) == red);
    BOOST_TEST(dst.get(3, 2) == clear);
    BOOST_TEST(dst.get(2, 3) == clear);
    BOOST_TEST(dst.get(3, 3) == clear);
    // Opaque pixels keep their colour
    BOOST_TEST(dst.get(0, 0) == red);
    BOOST_TEST(dst.get(1, 1) == red);
}

BOOST_AUTO_TEST_CASE(KeyDecidesForAllLayers)
{
    // The same edge decision is applied to a second layer with other colours
    PixelBufferBGRA key(3, 3, clear);
    key.set(0, 0, red);
    key.set(1, 0, red);
    key.set(0, 1, red);
    const ColorBGRA blue(0xFF, 0, 0, 0xFF);
    PixelBufferBGRA layer(3, 3, clear);
    layer.set(0, 1, blue);
    PixelBufferBGRA dst(6, 6);
    hd::scale2x(layer, Position(0, 0), key, Position(0, 0), Extent(3, 3), dst, Position(0, 0));
    BOOST_TEST(dst.get(2, 2) == blue);
}

BOOST_AUTO_TEST_CASE(BleedKeepsAlphaZero)
{
    PixelBufferBGRA buf(3, 1, clear);
    buf.set(0, 0, red);
    hd::bleedTransparent(buf, Position(0, 0), Extent(3, 1));
    BOOST_TEST(buf.get(1, 0).getAlpha() == 0u);
    BOOST_TEST(buf.get(1, 0).getRed() == 0xFFu);
    BOOST_TEST(buf.get(2, 0) == clear); // only direct neighbours
}

BOOST_AUTO_TEST_CASE(PackerHoldsTwiceThePixelsAtTheSameCoords)
{
    HdOn on;
    std::array<libsiedler2::ArchivItem_Bitmap_Raw, 3> bmps;
    std::array<glSmartBitmap, 3> smartBmps;
    glTexturePacker packer;
    for(unsigned i = 0; i < bmps.size(); ++i)
    {
        PixelBufferBGRA buffer(5 + i, 11 + i * 3, ColorBGRA(0xFFFFFFFF));
        bmps[i].create(buffer);
        smartBmps[i].add(&bmps[i]);
        packer.add(smartBmps[i]);
    }
    BOOST_TEST_REQUIRE(packer.pack());
    BOOST_TEST_REQUIRE(packer.getTextures().size() == 1u);
    const PointF size(packer.getTextures()[0].getSize());
    // Texture coordinates address the same share of a texture that is twice as large,
    // half a texel inwards on every side (linear filtering must not reach the neighbours)
    for(const auto& bmp : smartBmps)
    {
        const auto curTexSize = bmp.texCoords[2] - bmp.texCoords[0];
        BOOST_TEST(curTexSize.x == (2.f * bmp.getRequiredTexSize().x - 1.f) / size.x,
                   boost::test_tools::tolerance(1e-5f));
        BOOST_TEST(curTexSize.y == (2.f * bmp.getRequiredTexSize().y - 1.f) / size.y,
                   boost::test_tools::tolerance(1e-5f));
    }
}

BOOST_AUTO_TEST_CASE(SmartBitmapScaledDrawFillsTwiceTheArea)
{
    HdOn on;
    PixelBufferBGRA src(4, 4, ColorBGRA(0xFFFFFFFF));
    libsiedler2::ArchivItem_Bitmap_Raw bmp;
    bmp.create(src);
    glSmartBitmap smart;
    smart.add(&bmp);
    PixelBufferBGRA out(8, 8);
    smart.drawScaledTo(out, Extent(0, 0), 2);
    for(unsigned i = 0; i < out.getNumPixels(); ++i)
        BOOST_TEST(out.get(i) == ColorBGRA(0xFFFFFFFF));
}

BOOST_AUTO_TEST_SUITE_END()
