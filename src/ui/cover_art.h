#pragma once

#include <string>

#include "gfx.h"
#include "platform/artwork_cache.h"
#include "theme.h"

// Square rounded cover thumbnail widget backed by an ArtworkCache.
//
// paint() renders a rounded card (theme.card fill + theme.border ring) and
// AlphaBlends the cached, premultiplied 32bpp BGRA thumbnail centered inside
// the rect, preserving aspect ratio and clipped to the rounded inner rect.
// It returns false without drawing anything when the path is empty, the file
// has no artwork or decoding failed, so callers can keep their layout compact.
//
// The cache owns every HBITMAP; callers never delete it. Use from a
// COM-initialized thread (the UI thread, STA): no CoInitialize is done here.
class CoverArt {
public:
    // Paints a rounded cover into rect (physical pixels). corner_radius_logical
    // is in logical px and scaled by the canvas DPI. Returns true if real
    // artwork was drawn; false when none is available (nothing is drawn).
    bool paint(Canvas& canvas, const Theme& theme, const std::wstring& path,
               const RECT& rect, int corner_radius_logical);

    // True when the path has usable artwork at the given thumbnail edge (px).
    // Cheap after the first lookup: the cache stores negative results too.
    bool has_art(const std::wstring& path, int edge_px);

    // Drops every cached thumbnail and negative entry.
    void clear();

private:
    ArtworkCache cache_;
};
