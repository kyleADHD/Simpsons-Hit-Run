//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================

#include <pddi/gl/gl.hpp>
#include <pddi/gl/gldisplay.hpp>
#include <pddi/gl/gltex.hpp>
#include <pddi/gl/glcon.hpp>
#include <pddi/gl/glshader.hpp>

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <vector>
#include <pddi/base/debug.hpp>
#include <radmemory.hpp>

#include <microprofile.h>

#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT  0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT  0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT  0x83F3
#define GL_BGRA_EXT                       0x80E1 // TODO(3UR): why cant we use GL_BGRA

static inline GLenum PickPixelFormat(pddiPixelFormat format)
{
    switch (format)
    {
    case PDDI_PIXEL_RGB555:
    case PDDI_PIXEL_RGB565: return GL_RGB5;
    case PDDI_PIXEL_ARGB1555: return GL_RGB5_A1;
    case PDDI_PIXEL_ARGB4444: return GL_RGBA4;
    // Match the fixed-function color response used by the S3TC uploads.
    case PDDI_PIXEL_RGB888: return GL_RGB8;
    case PDDI_PIXEL_ARGB8888: return GL_RGBA8;
    case PDDI_PIXEL_PAL8: return GL_RGB8;
    case PDDI_PIXEL_PAL4: return GL_RGB8;
    case PDDI_PIXEL_LUM8: return GL_R8;
    case PDDI_PIXEL_DUDV88: return GL_RG8;
    case PDDI_PIXEL_DXT1: return GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
    case PDDI_PIXEL_DXT3: return GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
    case PDDI_PIXEL_DXT5: return GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
    }
    PDDIASSERT(false);
    return GL_INVALID_ENUM;
};

static inline pddiPixelFormat PickPixelFormat(pddiTextureType type, int bitDepth, int alphaDepth)
{
    switch (type)
    {
    case PDDI_TEXTYPE_RGB:
        switch (alphaDepth)
        {
        case 0:
            return (bitDepth <= 16) ? PDDI_PIXEL_RGB565 : PDDI_PIXEL_RGB888;
        case 1:
            return (bitDepth <= 16) ? PDDI_PIXEL_ARGB1555 : PDDI_PIXEL_ARGB8888;
        default:
            return (bitDepth <= 16) ? PDDI_PIXEL_ARGB4444 : PDDI_PIXEL_ARGB8888;
        }
        break;

    case PDDI_TEXTYPE_PALETTIZED:
        return PDDI_PIXEL_PAL8;

    case PDDI_TEXTYPE_LUMINANCE:
        return PDDI_PIXEL_LUM8;

    case PDDI_TEXTYPE_BUMPMAP:
        return PDDI_PIXEL_DUDV88;

    case PDDI_TEXTYPE_DXT1:
        return PDDI_PIXEL_DXT1;

    case PDDI_TEXTYPE_DXT2:
        return PDDI_PIXEL_DXT2;

    case PDDI_TEXTYPE_DXT3:
        return PDDI_PIXEL_DXT3;

    case PDDI_TEXTYPE_DXT4:
        return PDDI_PIXEL_DXT4;

    case PDDI_TEXTYPE_DXT5:
        return PDDI_PIXEL_DXT5;

    case PDDI_TEXTYPE_YUV:
        return PDDI_PIXEL_YUV;
    }
    PDDIASSERT(false);
    return PDDI_PIXEL_UNKNOWN;
};

namespace
{
// Catmull-Rom weights for the two quarter-texel sample positions in a 2x resize.
constexpr int cubicWeights[2][4] = { { -3, 29, 111, -9 }, { -9, 111, 29, -3 } };

void UpscaleTexture2x(const unsigned char* source, int width, int height, unsigned char* output)
{
    for (int y = 0; y < height * 2; ++y)
    {
        const int sourceY = (y - 1) / 2 - (y == 0 ? 1 : 0);
        const auto& weightsY = cubicWeights[y & 1];
        const unsigned char* rows[4];
        for (int tap = 0; tap < 4; ++tap)
            rows[tap] = source + 4 * width * std::clamp(sourceY + tap - 1, 0, height - 1);

        for (int x = 0; x < width * 2; ++x)
        {
            const int sourceX = (x - 1) / 2 - (x == 0 ? 1 : 0);
            const auto& weightsX = cubicWeights[x & 1];
            int columns[4];
            for (int tap = 0; tap < 4; ++tap)
                columns[tap] = 4 * std::clamp(sourceX + tap - 1, 0, width - 1);

            for (int channel = 0; channel < 4; ++channel)
            {
                int value = 0;
                for (int row = 0; row < 4; ++row)
                {
                    int horizontal = 0;
                    for (int tap = 0; tap < 4; ++tap)
                        horizontal += weightsX[tap] * rows[row][columns[tap] + channel];
                    value += weightsY[row] * horizontal;
                }

                // Bound overshoot at sharp edges.
                const auto limits = std::minmax({ rows[1][columns[1] + channel], rows[1][columns[2] + channel],
                                                  rows[2][columns[1] + channel], rows[2][columns[2] + channel] });
                *output++ = static_cast<unsigned char>(std::clamp((value + 8192) / 16384,
                    static_cast<int>(limits.first), static_cast<int>(limits.second)));
            }
        }
    }
}
}

namespace
{
// Resamples a text texture by 2 or 4. Glyph textures are mostly transparent,
// so colour is filtered premultiplied by alpha; filtering straight colour
// would pull the black of empty texels into the edges of the letters.
std::vector<unsigned char> UpscaleGlyphTexture(const unsigned char* source, int width, int height, int factor)
{
    std::vector<unsigned char> current(source, source + width * height * 4);
    for (size_t i = 0; i < current.size(); i += 4)
    {
        const int alpha = current[i + 3];
        for (int channel = 0; channel < 3; ++channel)
            current[i + channel] = static_cast<unsigned char>((current[i + channel] * alpha + 127) / 255);
    }

    for (int scale = 1; scale < factor; scale *= 2)
    {
        std::vector<unsigned char> larger(current.size() * 4);
        UpscaleTexture2x(current.data(), width, height, larger.data());
        current.swap(larger);
        width *= 2;
        height *= 2;
    }

    // Resampling softens edges in proportion to the scale. Steepen alpha
    // around its midpoint to keep strokes as firm as the original artwork.
    const int contrast = factor >= 4 ? 160 : 132; // percent
    for (size_t i = 0; i < current.size(); i += 4)
    {
        const int premultipliedAlpha = current[i + 3];
        const int alpha = std::clamp(128 + (premultipliedAlpha - 128) * contrast / 100, 0, 255);
        current[i + 3] = static_cast<unsigned char>(alpha);
        for (int channel = 0; channel < 3; ++channel)
        {
            // Undo the premultiply against the filtered alpha, then apply the new alpha's coverage.
            const int straight = premultipliedAlpha ? std::min(255, current[i + channel] * 255 / premultipliedAlpha) : 0;
            current[i + channel] = static_cast<unsigned char>(straight);
        }
    }
    return current;
}
}

bool pglTexture::EnableGlyphUpscale(int factor)
{
    if ((factor == 2 || factor == 4) && !gltexture && !upscale2x && !replaced && lock.depth == 32 &&
        (lock.format == PDDI_PIXEL_RGB888 || lock.format == PDDI_PIXEL_ARGB8888) &&
        xSize * factor <= context->GetMaxTextureDimension() &&
        ySize * factor <= context->GetMaxTextureDimension())
    {
        glyphUpscale = factor;
        return true;
    }
    return false;
}

void pglTexture::EnableUpscale2x()
{
    if (!gltexture && !replaced && lock.depth == 32 && (lock.format == PDDI_PIXEL_RGB888 || lock.format == PDDI_PIXEL_ARGB8888) &&
        xSize >= 8 && ySize >= 8 && xSize <= 128 && ySize <= 128 &&
        xSize * 2 <= context->GetMaxTextureDimension() && ySize * 2 <= context->GetMaxTextureDimension())
    {
        upscale2x = true;
    }
}

void pglTexture::SetGLState(void)
{
    MICROPROFILE_SCOPEI("PDDI", "pglTexture::SetGLState", MP_RED);

    glEnable(GL_TEXTURE_2D);
    // Changing display mode keeps the SDL OpenGL context and its textures alive.
    const bool needsStorage = gltexture == 0;
    if (needsStorage)
        glGenTextures(1, &gltexture);
    glBindTexture(GL_TEXTURE_2D, gltexture);

    if(!valid && replacement)
    {
        // A texture pack image. Formats without alpha stay without it, so
        // alpha left in a replacement cannot make an opaque surface see-through.
        const bool opaque = lock.format == PDDI_PIXEL_RGB888 || lock.format == PDDI_PIXEL_RGB565 ||
                            lock.format == PDDI_PIXEL_RGB555;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, opaque ? GL_RGB8 : GL_RGBA8, replacementWidth, replacementHeight,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, replacement);
        uploadedWidth = replacementWidth;
        uploadedHeight = replacementHeight;
        free(replacement);
        replacement = nullptr;

        mipmapped = false;
        if (glGenerateMipmap != NULL)
        {
            glGenerateMipmap(GL_TEXTURE_2D);
            mipmapped = true;
        }
        valid = true;
        return;
    }

    if(!valid)
    {
        if (type == PDDI_TEXTYPE_DXT1 || type == PDDI_TEXTYPE_DXT3 || type == PDDI_TEXTYPE_DXT5)
        {
            unsigned int blocksize = lock.format == PDDI_PIXEL_DXT1 ? 8 : 16;
            const GLenum internalFormat = PickPixelFormat(lock.format);
            glCompressedTexImage2D(GL_TEXTURE_2D, 0, internalFormat, xSize,
                ySize, 0, (int)(ceil(xSize/4.0)*ceil(ySize/4.0)*blocksize), (GLvoid*)bits[0]);
            uploadedWidth = xSize;
            uploadedHeight = ySize;
        }
        else
        {
            const GLenum format = lock.native ? GL_BGRA_EXT : GL_RGBA;
            const int scale = upscale2x ? 2 : glyphUpscale;
            const int uploadWidth = xSize * scale;
            const int uploadHeight = ySize * scale;
            const void* pixels = bits[0];
            std::vector<unsigned char> upscaledPixels;
            if (upscale2x)
            {
                upscaledPixels.resize(uploadWidth * uploadHeight * 4);
                UpscaleTexture2x(reinterpret_cast<const unsigned char*>(bits[0]),
                                xSize, ySize, upscaledPixels.data());
                pixels = upscaledPixels.data();
            }
            else if (glyphUpscale > 1)
            {
                upscaledPixels = UpscaleGlyphTexture(reinterpret_cast<const unsigned char*>(bits[0]),
                                                     xSize, ySize, glyphUpscale);
                pixels = upscaledPixels.data();
            }
            // A replacement may have left storage of another size behind.
            if (needsStorage || uploadedWidth != uploadWidth || uploadedHeight != uploadHeight)
                glTexImage2D(GL_TEXTURE_2D, 0, PickPixelFormat(lock.format), uploadWidth, uploadHeight,
                             0, format, GL_UNSIGNED_BYTE, pixels);
            else
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, uploadWidth, uploadHeight, format, GL_UNSIGNED_BYTE, pixels);
            uploadedWidth = uploadWidth;
            uploadedHeight = uploadHeight;

            // Build the mip chain so distant surfaces filter instead of
            // shimmering. Textures that change every frame (movies) skip it.
            mipmapped = false;
            // Text is drawn close to 1:1, where mipmaps only blur it.
            if (!dynamic && glyphUpscale == 1 && pglModernRendering() && glGenerateMipmap != NULL)
            {
                glGenerateMipmap(GL_TEXTURE_2D);
                mipmapped = true;
            }
        }

        valid = true;
    }
}

int fastlog2(int x)
{
    int r = 0;
    int tmp = x;
    while(tmp > 1)
    {
        r++;
        tmp = tmp >> 1;

        if((tmp << r) != x)
            // not power of 2
            return -1;
    }
    return r;
}

bool pglTexture::Create(int x, int y, int bpp, int alphaDepth, int nMip, pddiTextureType textureType, pddiTextureUsageHint usageHint)
{
    xSize = x;
    ySize = y;
    nMipMap = nMip;
    type = textureType;
    dynamic = usageHint != PDDI_USAGE_STATIC;

    log2X = fastlog2(xSize);
    log2Y = fastlog2(ySize);

    if((log2X == -1) || (log2Y == -1))
    {
        lastError = PDDI_TEX_NOT_POW_2;
        return false;
    }

    if ((xSize > context->GetMaxTextureDimension()) ||
        (ySize > context->GetMaxTextureDimension()))
    {
        lastError = PDDI_TEX_TOO_BIG;
        return false;
    }

    // TODO palletized
    if (textureType == PDDI_TEXTYPE_PALETTIZED)
    {
        textureType = PDDI_TEXTYPE_RGB;
        bpp = 32;
    }

    bits = new char* [nMipMap + 1];
    if (type == PDDI_TEXTYPE_DXT1 || type == PDDI_TEXTYPE_DXT3 || type == PDDI_TEXTYPE_DXT5)
    {
        unsigned int blocksize = type == PDDI_TEXTYPE_DXT1 ? 8 : 16;
        for(int i = 0; i < nMipMap+1; i++)
            bits[i] = (char*)radMemoryAllocAligned(radMemoryGetCurrentAllocator(), (size_t)(ceil(double(xSize>>i)/4)*ceil(double(ySize>>i)/4)*blocksize), 16);
    }
    else
    {
        for(int i = 0; i < nMipMap+1; i++)
            bits[i] = (char*)radMemoryAllocAligned(radMemoryGetCurrentAllocator(), ((xSize>>i)*(ySize>>i)*bpp)/8, 16);
    }

    lock.depth = bpp;
    lock.format = PickPixelFormat(textureType, bpp, alphaDepth);

    if(context->GetDisplay()->ExtBGRA())
    {
        lock.native = true;
        lock.rgbaLShift[0] = lock.rgbaRShift[0] =
        lock.rgbaLShift[1] = lock.rgbaRShift[1] =
        lock.rgbaLShift[2] = lock.rgbaRShift[2] =
        lock.rgbaLShift[3] = lock.rgbaRShift[3] = 0;

        lock.rgbaMask[0] = 0x00ff0000;
        lock.rgbaMask[1] = 0x0000ff00;
        lock.rgbaMask[2] = 0x000000ff;
        lock.rgbaMask[3] = 0xff000000;
    }
    else
    {
        lock.native = false;
        lock.rgbaRShift[0] = 16;
        lock.rgbaLShift[2] = 16;

        lock.rgbaLShift[0] = 
        lock.rgbaLShift[1] = lock.rgbaRShift[1] =
        lock.rgbaRShift[2] =
        lock.rgbaLShift[3] = lock.rgbaRShift[3] = 0;

        lock.rgbaMask[0] = 0x000000ff;
        lock.rgbaMask[1] = 0x0000ff00;
        lock.rgbaMask[2] = 0x00ff0000;
        lock.rgbaMask[3] = 0xff000000;
    }

    context->ADD_STAT(PDDI_STAT_TEXTURE_ALLOC_32BIT, (float)((xSize * ySize * lock.depth) / 8192));
    context->ADD_STAT(PDDI_STAT_TEXTURE_COUNT_32BIT, 1);

    return true;
}

pglTexture::pglTexture(pglContext* c)
{
    context = c;
    bits = NULL;
    gltexture = 0;
    priority = 15;
    valid = false;
}

pglTexture::~pglTexture()
{
    if(gltexture) glDeleteTextures(1, &gltexture);
    free(replacement);

    for(int i = 0; i < nMipMap+1; i++)
        radMemoryFreeAligned(bits[i]);

    if(bits) delete [] bits;

    context->ADD_STAT(PDDI_STAT_TEXTURE_ALLOC_32BIT, -(float)((xSize * ySize * lock.depth) / 8192));
    context->ADD_STAT(PDDI_STAT_TEXTURE_COUNT_32BIT, -1);
}

pddiPixelFormat pglTexture::GetPixelFormat()
{
    return PDDI_PIXEL_ARGB8888;
}

int   pglTexture::GetWidth()
{
    return xSize;
}

int   pglTexture::GetHeight()
{
    return ySize;
}

int   pglTexture::GetDepth()
{
    return 32;
}

int   pglTexture::GetNumMipMaps()
{
    return nMipMap;
}

int pglTexture::GetAlphaDepth()
{
    return 8;
}

pddiLockInfo* pglTexture::Lock(int mipMap, pddiRect* rect)
{
    PDDIASSERT(mipMap <= nMipMap);

    lock.width = 1 << (log2X-mipMap);
    lock.height = 1 << (log2Y-mipMap);
    if (lock.format == PDDI_PIXEL_DXT1 || lock.format == PDDI_PIXEL_DXT3 || lock.format == PDDI_PIXEL_DXT5)
    {
        unsigned int blocksize = lock.format == PDDI_PIXEL_DXT1 ? 8 : 16;
        lock.pitch = (int)ceil( double( xSize >> mipMap ) / 4 ) * blocksize;
        lock.bits = bits[mipMap];
    }
    else if (lock.format == PDDI_PIXEL_YUV)
    {
        lock.pitch = (lock.width * lock.depth) / 8;
        lock.bits = bits[mipMap];
    }
    else
    {
        lock.pitch = -(lock.width * 4);
        lock.bits = bits[mipMap] + (lock.width * (lock.height - 1) * 4);
    }

    return &lock;
}

void pglTexture::Unlock(int mipLevel)
{
    valid = false;
}

void pglTexture::SetPriority(int p)
{
    priority = p;
}

int pglTexture::GetPriority(void)
{
    return priority;
}

// paging control
void pglTexture::Prefetch(void)
{
}

void pglTexture::Discard(void)
{
}

// palette managment
int pglTexture::GetNumPaletteEntries(void)
{
    return 0;
}

void pglTexture::SetPalette(int nEntries, pddiColour* palette)
{
}

int pglTexture::GetPalette(pddiColour* palette)
{
    return 0;
}



//=============================================================================
// Texture packs
//=============================================================================
namespace
{
void Expand565(unsigned value, unsigned char* rgb)
{
    const unsigned r = (value >> 11) & 31, g = (value >> 5) & 63, b = value & 31;
    rgb[0] = static_cast<unsigned char>((r << 3) | (r >> 2));
    rgb[1] = static_cast<unsigned char>((g << 2) | (g >> 4));
    rgb[2] = static_cast<unsigned char>((b << 3) | (b >> 2));
}

// Decodes one 4x4 DXT block into texels[16][4], row by row.
void DecodeDxtBlock(const unsigned char* block, pddiPixelFormat format, unsigned char texels[16][4])
{
    const unsigned char* colourBlock = format == PDDI_PIXEL_DXT1 ? block : block + 8;
    const unsigned c0 = colourBlock[0] | (colourBlock[1] << 8);
    const unsigned c1 = colourBlock[2] | (colourBlock[3] << 8);

    unsigned char palette[4][4];
    Expand565(c0, palette[0]);
    Expand565(c1, palette[1]);
    palette[0][3] = palette[1][3] = 255;
    if (format != PDDI_PIXEL_DXT1 || c0 > c1)
    {
        for (int i = 0; i < 3; ++i)
        {
            palette[2][i] = static_cast<unsigned char>((2 * palette[0][i] + palette[1][i]) / 3);
            palette[3][i] = static_cast<unsigned char>((palette[0][i] + 2 * palette[1][i]) / 3);
        }
        palette[2][3] = palette[3][3] = 255;
    }
    else
    {
        for (int i = 0; i < 3; ++i)
        {
            palette[2][i] = static_cast<unsigned char>((palette[0][i] + palette[1][i]) / 2);
            palette[3][i] = 0;
        }
        palette[2][3] = 255;
        palette[3][3] = 0;
    }

    const unsigned indices = colourBlock[4] | (colourBlock[5] << 8) | (colourBlock[6] << 16) |
                             (static_cast<unsigned>(colourBlock[7]) << 24);
    for (int i = 0; i < 16; ++i)
        memcpy(texels[i], palette[(indices >> (2 * i)) & 3], 4);

    if (format == PDDI_PIXEL_DXT3)
    {
        for (int i = 0; i < 16; ++i)
        {
            const unsigned nibble = (block[i / 2] >> ((i & 1) * 4)) & 15;
            texels[i][3] = static_cast<unsigned char>(nibble * 17);
        }
    }
    else if (format == PDDI_PIXEL_DXT5)
    {
        unsigned char alphas[8];
        alphas[0] = block[0];
        alphas[1] = block[1];
        if (alphas[0] > alphas[1])
        {
            for (int i = 1; i < 7; ++i)
                alphas[i + 1] = static_cast<unsigned char>(((7 - i) * alphas[0] + i * alphas[1]) / 7);
        }
        else
        {
            for (int i = 1; i < 5; ++i)
                alphas[i + 1] = static_cast<unsigned char>(((5 - i) * alphas[0] + i * alphas[1]) / 5);
            alphas[6] = 0;
            alphas[7] = 255;
        }
        unsigned long long bitsField = 0;
        for (int i = 0; i < 6; ++i)
            bitsField |= static_cast<unsigned long long>(block[2 + i]) << (8 * i);
        for (int i = 0; i < 16; ++i)
            texels[i][3] = alphas[(bitsField >> (3 * i)) & 7];
    }
}
}

bool pglTexture::ReadImage(unsigned char* rgba) const
{
    if (!bits || !bits[0] || xSize <= 0 || ySize <= 0)
        return false;

    if (lock.format == PDDI_PIXEL_DXT1 || lock.format == PDDI_PIXEL_DXT3 || lock.format == PDDI_PIXEL_DXT5)
    {
        const int blockSize = lock.format == PDDI_PIXEL_DXT1 ? 8 : 16;
        const int blocksWide = (xSize + 3) / 4;
        const int blocksHigh = (ySize + 3) / 4;
        const unsigned char* block = reinterpret_cast<const unsigned char*>(bits[0]);
        unsigned char texels[16][4];
        for (int by = 0; by < blocksHigh; ++by)
        {
            for (int bx = 0; bx < blocksWide; ++bx, block += blockSize)
            {
                DecodeDxtBlock(block, lock.format, texels);
                for (int ty = 0; ty < 4 && by * 4 + ty < ySize; ++ty)
                    for (int tx = 0; tx < 4 && bx * 4 + tx < xSize; ++tx)
                        memcpy(rgba + 4 * ((by * 4 + ty) * xSize + bx * 4 + tx), texels[ty * 4 + tx], 4);
            }
        }
        return true;
    }

    if (lock.depth != 32 || lock.format == PDDI_PIXEL_YUV)
        return false;

    const unsigned char* source = reinterpret_cast<const unsigned char*>(bits[0]);
    const size_t count = static_cast<size_t>(xSize) * ySize;
    const bool hasAlpha = !(lock.format == PDDI_PIXEL_RGB888 || lock.format == PDDI_PIXEL_RGB565 ||
                            lock.format == PDDI_PIXEL_RGB555);
    for (size_t i = 0; i < count; ++i, source += 4, rgba += 4)
    {
        // The native layout is BGRA in memory; the other is RGBA.
        rgba[0] = lock.native ? source[2] : source[0];
        rgba[1] = source[1];
        rgba[2] = lock.native ? source[0] : source[2];
        rgba[3] = hasAlpha ? source[3] : 255;
    }
    return true;
}

bool pglTexture::SetReplacement(int width, int height, unsigned char* rgba)
{
    if (!rgba || width <= 0 || height <= 0 || dynamic ||
        width > context->GetMaxTextureDimension() || height > context->GetMaxTextureDimension())
    {
        free(rgba);
        return false;
    }

    free(replacement);
    replacement = rgba;
    replacementWidth = width;
    replacementHeight = height;
    replaced = true;
    upscale2x = false;
    glyphUpscale = 1;
    valid = false;
    return true;
}
