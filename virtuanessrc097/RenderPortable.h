// Portable counterparts to the original x86 renderers.
void CDirectDraw::RenderPortable(LPBYTE source, DDSURFACEDESC2& surface, int bytes, bool twice, bool scanline)
{
    const int scale = twice ? 2 : 1;
    BYTE* target = static_cast<BYTE*>(surface.lpSurface);
    for (int y = 0; y < SCREEN_HEIGHT; ++y, source += RENDER_WIDTH) {
        const BYTE mode = m_LineColormode[y];
        const DWORD* light = (mode & 0x80) ? m_mnPalette[mode & 7] : m_cnPalette[mode & 7];
        const DWORD* dark = (mode & 0x80) ? m_msPalette[mode & 7] : m_csPalette[mode & 7];
        for (int row = 0; row < scale; ++row, target += surface.lPitch) {
            const bool shaded = scanline && (twice ? row == 1 : (y & 1) != 0);
            const DWORD* palette = shaded ? dark : light;
            BYTE* dest = target;
            for (int x = 0; x < SCREEN_WIDTH; ++x) {
                DWORD pixel = bytes == 1 ? (source[x] | (shaded ? 0x80 : 0x40)) : palette[source[x]];
                memcpy(dest, &pixel, bytes);
                dest += bytes;
                if (twice) {
                    memcpy(dest, &pixel, bytes);
                    dest += bytes;
                }
            }
        }
    }
}

#define PORTABLE_RENDER(bits, name, twice, scanline) \
    void CDirectDraw::Render##bits##bpp_##name(LPBYTE source, LPBYTE, DDSURFACEDESC2& surface, BOOL) { \
        RenderPortable(source, surface, bits / 8, twice, scanline); \
    }
#define PORTABLE_DEPTH(bits) \
    PORTABLE_RENDER(bits, Normal, false, false) \
    PORTABLE_RENDER(bits, Scanline, false, true) \
    PORTABLE_RENDER(bits, Double, true, false) \
    PORTABLE_RENDER(bits, DoubleScanline, true, true)
PORTABLE_DEPTH(8)
PORTABLE_DEPTH(16)
PORTABLE_DEPTH(24)
PORTABLE_DEPTH(32)
#undef PORTABLE_DEPTH
#undef PORTABLE_RENDER

#define SCALE_FALLBACK(filter, bits) \
    void CDirectDraw::nx_##filter##_##bits##bpp(LPBYTE source, LPBYTE, DDSURFACEDESC2& surface, BOOL) { \
        RenderPortable(source, surface, bits / 8, true, false); \
    }
#define SCALE_FILTER(filter) SCALE_FALLBACK(filter, 16) SCALE_FALLBACK(filter, 32)
SCALE_FILTER(2xSaI)
SCALE_FILTER(Super2xSaI)
SCALE_FILTER(SuperEagle)
SCALE_FILTER(Scale2x)
SCALE_FILTER(hq2x)
SCALE_FILTER(lq2x)
#undef SCALE_FILTER
#undef SCALE_FALLBACK
