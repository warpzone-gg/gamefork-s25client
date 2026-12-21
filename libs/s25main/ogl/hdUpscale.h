// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Point.h"

namespace libsiedler2 {
class PixelBufferBGRA;
}

/// s25coop "Graphics: HD": sprites and textures are uploaded at twice their size, smoothed by an
/// edge-preserving 2x upscale of the player's own S2 graphics, and drawn at the original size.
/// Texture coordinates are normalised everywhere, so nothing but the upload changes.
namespace hd {

/// Scale of uploaded sprite/texture data: 1 = original graphics, 2 = HD.
unsigned textureScale();

/// Upscale `size` pixels at srcPos of src by 2 into dst at dstPos (the target area is 2*size).
/// Which source pixel each target pixel takes is decided on `key` (the same geometry at keyPos), so
/// several layers of one sprite (colour and player-colour mask) are scaled in step.
/// Pixels outside the area count as copies of the nearest edge pixel.
void scale2x(const libsiedler2::PixelBufferBGRA& src, Position srcPos, const libsiedler2::PixelBufferBGRA& key,
             Position keyPos, Extent size, libsiedler2::PixelBufferBGRA& dst, Position dstPos);
inline void scale2x(const libsiedler2::PixelBufferBGRA& src, Position srcPos, Extent size,
                    libsiedler2::PixelBufferBGRA& dst, Position dstPos)
{
    scale2x(src, srcPos, src, srcPos, size, dst, dstPos);
}
/// Upscale a whole buffer by 2 (returns a buffer of twice the size).
libsiedler2::PixelBufferBGRA scale2x(const libsiedler2::PixelBufferBGRA& src);

/// Give fully transparent pixels in the area the colour of their opaque neighbours (alpha stays 0),
/// so linear filtering does not draw dark fringes around sprites.
void bleedTransparent(libsiedler2::PixelBufferBGRA& buf, Position pos, Extent size);

/// Whether the GPU can hold a texture of this size (an HD texture falls back to the original size if not)
bool fitsTexture(const Extent& size);

/// Filter for HD map-object sprites: linear (drawn scaled down at zoom 1, up when zoomed in).
/// Plain bitmaps (terrain, menus) keep their filter: terrain triangles would show seams.
int textureFilter(int originalFilter);

} // namespace hd
