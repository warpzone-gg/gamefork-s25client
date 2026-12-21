// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ogl/hdUpscale.h"
#include "Settings.h"
#include "libsiedler2/PixelBufferBGRA.h"
#include <glad/glad.h>
#include <algorithm>
#include <cstdlib>

namespace hd {

using libsiedler2::ColorBGRA;
using libsiedler2::PixelBufferBGRA;

unsigned textureScale()
{
    return SETTINGS.video.hdGraphics ? 2u : 1u;
}

int textureFilter(int originalFilter)
{
    return textureScale() > 1 ? GL_LINEAR : originalFilter;
}

bool fitsTexture(const Extent& size)
{
    glTexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, size.x, size.y, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    GLint width = 0;
    glGetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    return width > 0;
}

namespace {
    /// S2 graphics are dithered, so "same colour" must allow small differences, else the
    /// upscale finds almost no edges. Transparency must match exactly in kind.
    bool similar(ColorBGRA a, ColorBGRA b)
    {
        const int aa = a.getAlpha(), ab = b.getAlpha();
        if(aa == 0 || ab == 0)
            return aa == ab;
        const int diff = std::abs(int(a.getRed()) - b.getRed()) + std::abs(int(a.getGreen()) - b.getGreen())
                         + std::abs(int(a.getBlue()) - b.getBlue()) + std::abs(aa - ab);
        return diff <= 48;
    }
} // namespace

void scale2x(const PixelBufferBGRA& src, Position srcPos, const PixelBufferBGRA& key, Position keyPos, Extent size,
             PixelBufferBGRA& dst, Position dstPos)
{
    if(size.x == 0 || size.y == 0)
        return;
    const int w = size.x, h = size.y;
    auto clampX = [w](int x) { return std::clamp(x, 0, w - 1); };
    auto clampY = [h](int y) { return std::clamp(y, 0, h - 1); };
    auto k = [&](int x, int y) { return key.get(keyPos.x + clampX(x), keyPos.y + clampY(y)); };
    auto s = [&](int x, int y) { return src.get(srcPos.x + clampX(x), srcPos.y + clampY(y)); };

    for(int y = 0; y < h; ++y)
    {
        for(int x = 0; x < w; ++x)
        {
            //   A B C
            //   D E F    E -> E0 E1
            //   G H I         E2 E3
            const ColorBGRA B = k(x, y - 1), D = k(x - 1, y), F = k(x + 1, y), H = k(x, y + 1);
            const ColorBGRA E = s(x, y);
            ColorBGRA out[4] = {E, E, E, E};
            if(!similar(B, H) && !similar(D, F))
            {
                // Take the neighbour's pixel from src (not key), so every layer gets its own colour
                if(similar(D, B))
                    out[0] = s(x - 1, y);
                if(similar(B, F))
                    out[1] = s(x + 1, y);
                if(similar(D, H))
                    out[2] = s(x - 1, y);
                if(similar(H, F))
                    out[3] = s(x + 1, y);
            }
            const unsigned dx = dstPos.x + 2 * x, dy = dstPos.y + 2 * y;
            dst.set(dx, dy, out[0]);
            dst.set(dx + 1, dy, out[1]);
            dst.set(dx, dy + 1, out[2]);
            dst.set(dx + 1, dy + 1, out[3]);
        }
    }
}

PixelBufferBGRA scale2x(const PixelBufferBGRA& src)
{
    PixelBufferBGRA result(src.getWidth() * 2, src.getHeight() * 2);
    scale2x(src, Position(0, 0), Extent(src.getWidth(), src.getHeight()), result, Position(0, 0));
    return result;
}

void bleedTransparent(PixelBufferBGRA& buf, Position pos, Extent size)
{
    const int w = size.x, h = size.y;
    if(w == 0 || h == 0)
        return;
    // Read from a copy, so the bleed does not run across the whole sprite in one pass
    PixelBufferBGRA orig(w, h);
    for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x)
            orig.set(x, y, buf.get(pos.x + x, pos.y + y));
    for(int y = 0; y < h; ++y)
    {
        for(int x = 0; x < w; ++x)
        {
            if(orig.get(x, y).getAlpha() != 0)
                continue;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for(const auto& d : {Position(-1, 0), Position(1, 0), Position(0, -1), Position(0, 1)})
            {
                const int nx = x + d.x, ny = y + d.y;
                if(nx < 0 || ny < 0 || nx >= w || ny >= h)
                    continue;
                const ColorBGRA c = orig.get(nx, ny);
                if(c.getAlpha() == 0)
                    continue;
                r += c.getRed();
                g += c.getGreen();
                b += c.getBlue();
                ++n;
            }
            if(n)
                buf.set(pos.x + x, pos.y + y, ColorBGRA(b / n, g / n, r / n, 0));
        }
    }
}

} // namespace hd
