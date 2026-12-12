//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================


#ifndef _GLTEX_HPP_
#define _GLTEX_HPP_
                 
#include <pddi/pddi.hpp>
#include <pddi/pdditype.hpp>
class pglContext;
         
class pglTexture : public pddiTexture
{
public:
    pglTexture(pglContext*);
    ~pglTexture();

    bool Create(int xSize, int ySize, int bpp, int alphaDepth, int nMip, pddiTextureType type = PDDI_TEXTYPE_RGB, pddiTextureUsageHint usageHint = PDDI_USAGE_STATIC);

    pddiPixelFormat GetPixelFormat();
    int GetWidth();
    int GetHeight();
    int GetDepth();
    int GetNumMipMaps();
    int GetAlphaDepth();

    // palette managment
    int GetNumPaletteEntries(void);
    void SetPalette(int nEntries, pddiColour* palette);
    int GetPalette(pddiColour* palette);

    // texture upload
    pddiLockInfo* Lock(int mipLevel, pddiRect* rect = 0);
    void Unlock(int mipLevel);

    // paging control
    void Prefetch(void);
    void Discard(void);
    void SetPriority(int priority);
    int GetPriority();

    // gl specific stuff
    void SetGLState(void);
    void EnableUpscale2x();

    // Uploads the texture at 2x or 4x its size, resampled for text: colour
    // is filtered with premultiplied alpha and glyph edges are kept firm.
    // UVs are normalized, so glyph placement is unchanged. Returns false if
    // the texture is not an uncompressed 32-bit image that fits.
    bool EnableGlyphUpscale(int factor);

    // Texture packs (see p3d/texture.cpp).
    //
    // Copies the top mip level to rgba (GetWidth() x GetHeight() x 4 bytes)
    // as 8-bit RGBA, bottom row first like OpenGL, decoding DXT1/3/5.
    // Returns false for formats it cannot read.
    bool ReadImage(unsigned char* rgba) const;

    // Uploads rgba (width x height x 4 bytes, 8-bit RGBA, bottom row first,
    // allocated with malloc) in place of the original image. Takes ownership
    // of rgba whether or not it succeeds. GetWidth()/GetHeight() keep the
    // original size, so UVs and anything sized from them are unchanged.
    bool SetReplacement(int width, int height, unsigned char* rgba);
    bool IsReplaced() const { return replaced; }

    // True once the uploaded image has a generated mip chain.
    bool IsMipmapped() const { return mipmapped; }

protected:
    pglContext* context;

    int log2X, log2Y;
    int xSize, ySize;
    pddiTextureType type;
    int nMipMap;

    bool valid;
    bool upscale2x = false;
    int glyphUpscale = 1;
    bool dynamic = false;
    bool mipmapped = false;
    bool replaced = false;
    unsigned char* replacement = nullptr;
    int replacementWidth = 0, replacementHeight = 0;
    int uploadedWidth = 0, uploadedHeight = 0;
    unsigned int gltexture;
    int priority;

    pddiLockInfo lock;

    char** bits;
};
#endif

