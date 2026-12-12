//=============================================================================
// Copyright (c) 2002 Radical Games Ltd.  All rights reserved.
//=============================================================================

#include <pddi/gl/gl.hpp>
#include <pddi/gl/glcon.hpp>
#include <pddi/gl/gldisplay.hpp>
#include <pddi/gl/glshader.hpp>
#include <pddi/gl/glshadow.hpp>
#include <pddi/base/debug.hpp>
#include <SDL2/SDL.h>

#include<stdio.h>
#include<string.h>
#include<math.h>

#ifdef RAD_WIN32
#include <windows.h>
#include <libpng16/png.h>
#include <ctime>
#include <filesystem>
#include <vector>

namespace
{
// F12 saves the frame about to be presented to screenshots\SRR2_<time>.png
// next to the game. Reading the back buffer before the swap captures what
// the game drew, which screen capture tools can miss when a borderless
// window is presented directly to the display.
void SaveScreenshotPng( int width, int height )
{
    if( width <= 0 || height <= 0 )
    {
        return;
    }

    std::vector<unsigned char> pixels( static_cast<size_t>( width ) * height * 3 );
    glPixelStorei( GL_PACK_ALIGNMENT, 1 );
    glReadBuffer( GL_BACK );
    glReadPixels( 0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data() );

    std::error_code error;
    std::filesystem::create_directories( "screenshots", error );

    char path[ 64 ];
    const std::time_t now = std::time( nullptr );
    std::tm local = {};
    localtime_s( &local, &now );
    std::strftime( path, sizeof( path ), "screenshots\\SRR2_%Y%m%d_%H%M%S.png", &local );

    png_image image = {};
    image.version = PNG_IMAGE_VERSION;
    image.width = static_cast<png_uint_32>( width );
    image.height = static_cast<png_uint_32>( height );
    image.format = PNG_FORMAT_RGB;
    // A negative stride writes the rows bottom-up, which flips OpenGL's
    // bottom-left origin to the PNG's top-left.
    if( png_image_write_to_file( &image, path, 0, pixels.data(), -width * 3, nullptr ) )
    {
        SDL_Log( "Saved screenshot %s (%dx%d)", path, width, height );
    }
    else
    {
        SDL_Log( "Could not save screenshot %s: %s", path, image.message );
    }
}
}
#endif

bool pglDisplay::CheckExtension( const char *extName )
{
    return SDL_GL_ExtensionSupported(extName) == SDL_TRUE;
}

pglDisplay ::pglDisplay(pddiDisplayInfo* info)
{
    displayInfo = info;
    mode = PDDI_DISPLAY_WINDOW;
    winWidth = 640;
    winHeight = 480;
    winBitDepth = 32;

    context = NULL;

    win = NULL;
    hRC = NULL;
    prevRC = NULL;

    extBGRA = false;

    gammaR = gammaG = gammaB = 1.0f;

    reset = true;
	m_ForceVSync = false;
}

pglDisplay ::~pglDisplay()
{
    /* release and free the device context and rendering context */
    SDL_GL_DeleteContext(hRC);
    SDL_SetWindowGammaRamp(win, initialGammaRamp[0], initialGammaRamp[1], initialGammaRamp[2]);
}

#define KEYPRESSED(x) (GetKeyState((x)) & (1<<(sizeof(int)*8)-1))

long pglDisplay ::ProcessWindowMessage(SDL_Window* win, const SDL_WindowEvent* event)
{
    switch (event->event)
    {
        case SDL_WINDOWEVENT_SIZE_CHANGED:
            SDL_GL_GetDrawableSize( win, &winWidth, &winHeight );
            break;

        case SDL_WINDOWEVENT_CLOSE:
            /* release and free the device context and rendering context */
            SDL_GL_DeleteContext(hRC);
            break;

		default:
            return 0;
     }
     /* return 1 if handled message, 0 if not */

     return 1;
}


void pglDisplay ::SetWindow(SDL_Window* wnd)
{
    SDL_GetWindowGammaRamp(wnd, initialGammaRamp[0], initialGammaRamp[1], initialGammaRamp[2]);
    win = wnd;
}

bool pglDisplay ::InitDisplay(int x, int y, int bpp)
{
    // check we are not trying to init to the same resolution
    if((x == winWidth) &&  (y == winHeight) && (bpp == winBitDepth))
    {
        return true;
    }

    // fill in the relevent portions of the casced display init structure
    displayInit.xsize = x;
    displayInit.ysize = y;
    displayInit.bpp = bpp;

    // do the full init
    return InitDisplay(&displayInit);
}

#ifdef RAD_DEBUG
void GLAPIENTRY
MessageCallback(GLenum source,
    GLenum type,
    GLuint id,
    GLenum severity,
    GLsizei length,
    const GLchar* message,
    const void* userParam)
{
    switch(severity)
    {
        case GL_DEBUG_SEVERITY_HIGH:
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
            break;
        case GL_DEBUG_SEVERITY_MEDIUM:
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
            break;
        case GL_DEBUG_SEVERITY_LOW:
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
            break;
        case GL_DEBUG_SEVERITY_NOTIFICATION:
            SDL_LogVerbose(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
            break;
    }
}
#endif

bool pglDisplay ::InitDisplay(const pddiDisplayInit* init)
{
    int x = init->xsize;
    int y = init->ysize;
    int bpp = init->bpp;
    pddiDisplayMode m = init->displayMode;
    int colourBufferCount = 1;
    unsigned bufMask = init->bufferMask;
    unsigned nSamples = 0;

    reset = true;

#ifndef __SWITCH__
    Uint32 fullscreenFlags = 0;
    if (m == PDDI_DISPLAY_FULLSCREEN)
    {
        SDL_DisplayMode requested = {}, matched = {};
        requested.w = x;
        requested.h = y;
        const int display = SDL_GetWindowDisplayIndex(win);
        if (!SDL_GetClosestDisplayMode(display, &requested, &matched) ||
            matched.w != x || matched.h != y ||
            SDL_SetWindowDisplayMode(win, &matched) < 0)
        {
            return false;
        }
        fullscreenFlags = SDL_WINDOW_FULLSCREEN;
    }
    else if (m == PDDI_DISPLAY_BORDERLESS)
    {
        fullscreenFlags = SDL_WINDOW_FULLSCREEN_DESKTOP;
    }

    if (SDL_SetWindowFullscreen(win, fullscreenFlags) < 0)
        return false;

    if (m == PDDI_DISPLAY_WINDOW)
    {
        int windowWidth, windowHeight;
        SDL_GetWindowSize(win, &windowWidth, &windowHeight);
        if (windowWidth != x || windowHeight != y)
        {
            SDL_SetWindowSize(win, x, y);
            const int display = SDL_GetWindowDisplayIndex(win);
            if (display >= 0)
                SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                      SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        }
    }
#endif
    displayInit = *init;
    mode = m;
    SDL_GL_GetDrawableSize( win, &winWidth, &winHeight );
    winBitDepth = bpp;

    if (hRC)
        return true;

    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, bpp == 16 ? 5 : 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, bpp == 16 ? 6 : 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, bpp == 16 ? 5 : 8);
    if (init->bufferMask & PDDI_BUFFER_DEPTH)
#ifdef __SWITCH__
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, init->bufferMask & PDDI_BUFFER_STENCIL ? 24 : 32);
#else
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#endif
    else
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    if (init->bufferMask & PDDI_BUFFER_STENCIL)
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    else
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, SDL_TRUE);
#ifdef RAD_DEBUG
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif

    prevRC = SDL_GL_GetCurrentContext();
    hRC = SDL_GL_CreateContext(win);
    if (!hRC)
        SDL_Log("SDL_GL_CreateContext() error: %s", SDL_GetError());
    PDDIASSERT(hRC);

    if (!gladLoadGLLoader( (GLADloadproc)SDL_GL_GetProcAddress ))
        return false;

    char* glVendor   = (char*)glGetString(GL_VENDOR);
    char* glRenderer = (char*)glGetString(GL_RENDERER);
    char* glVersion  = (char*)glGetString(GL_VERSION);
    char* glExtensions = (char*)glGetString(GL_EXTENSIONS);

    static bool doExtensions = false;

    if(doExtensions)
    {
        doExtensions = false;
        char* buffer = new char[strlen(glExtensions) + 2];
        strcpy(buffer, glExtensions);

        char* walk = buffer;
        char* last = buffer;
        while(*walk)
        {
            if(*walk == ' ')
            {
                *walk = 0;
                SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", last);
                last = walk+1;
            }
            walk++;
        }
        SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "%s", last);
    }

    extBGRA = CheckExtension("GL_EXT_bgra") || CheckExtension("GL_EXT_texture_format_BGRA8888");

    SDL_Log("OpenGL - Vendor: %s, Renderer: %s, Version: %s",glVendor,glRenderer,glVersion);

    {
        int depthBits = 0, stencilBits = 0, samples = 0;
        SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &depthBits);
        SDL_GL_GetAttribute(SDL_GL_STENCIL_SIZE, &stencilBits);
        SDL_GL_GetAttribute(SDL_GL_MULTISAMPLESAMPLES, &samples);
        SDL_Log("OpenGL - Depth: %d bits, Stencil: %d bits, MSAA: %dx", depthBits, stencilBits, samples);
        if (samples > 0)
            glEnable(GL_MULTISAMPLE);
    }

#if defined RAD_DEBUG
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(MessageCallback, NULL);
#endif

    return true;
}

pddiDisplayInfo* pglDisplay ::GetDisplayInfo(void)
{
    return displayInfo;
}

unsigned pglDisplay ::GetFreeTextureMem()
{
    return unsigned(-1);
}

unsigned pglDisplay ::GetBufferMask()
{
    return unsigned(-1);
}

int pglDisplay ::GetHeight()
{
    return winHeight;
}

int pglDisplay ::GetWidth()
{
    return winWidth;
}

int pglDisplay::GetDepth()
{
    return winBitDepth;
}

pddiDisplayMode pglDisplay::GetDisplayMode(void)
{
    return mode;
}

int pglDisplay::GetNumColourBuffer(void)
{
    return 2;
}

void pglDisplay::GetGamma(float* r, float* g, float* b)
{
    *r = gammaR;
    *g = gammaG;
    *b = gammaB;
}

void pglDisplay::SetGamma(float r, float g, float b)
{
    gammaR = r;
    gammaG = g;
    gammaB = b;

    Uint16 gamma[3][256];

    double igr = 1.0 / (double)r;
    double igg = 1.0 / (double)g;
    double igb = 1.0 / (double)b;

    const double n = 1.0 / 65535.0;

    for(int i=0; i < 256; i++)
    {
        double gcr = pow((double)initialGammaRamp[0][i]   * n, igr);
        double gcg = pow((double)initialGammaRamp[1][i] * n, igg);
        double gcb = pow((double)initialGammaRamp[2][i]  * n, igb);

        gamma[0][i] =   (Uint16)(65535.0 * ((1.0 < gcr) ? 1.0 : gcr));
        gamma[1][i] = (Uint16)(65535.0 * ((1.0 < gcg) ? 1.0 : gcg));
        gamma[2][i] =  (Uint16)(65535.0 * ((1.0 < gcb) ? 1.0 : gcb));
    }

    SDL_SetWindowGammaRamp(win, gamma[0], gamma[1], gamma[2]);
}

void pglDisplay::SwapBuffers(void)
{
#ifdef RAD_WIN32
    static bool screenshotKeyWasDown = false;
    const bool screenshotKeyDown = ( ::GetAsyncKeyState( VK_F12 ) & 0x8000 ) != 0;
    if( screenshotKeyDown && !screenshotKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        SaveScreenshotPng( winWidth, winHeight );
    }
    screenshotKeyWasDown = screenshotKeyDown;

    // F11 switches between the modern and classic renderers.
    static bool rendererKeyWasDown = false;
    const bool rendererKeyDown = ( ::GetAsyncKeyState( VK_F11 ) & 0x8000 ) != 0;
    if( rendererKeyDown && !rendererKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        pglToggleModernRendering();
    }
    rendererKeyWasDown = rendererKeyDown;

    // F10 switches cartoon outlines.
    static bool outlineKeyWasDown = false;
    const bool outlineKeyDown = ( ::GetAsyncKeyState( VK_F10 ) & 0x8000 ) != 0;
    if( outlineKeyDown && !outlineKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        pglToggleOutlines();
    }
    outlineKeyWasDown = outlineKeyDown;

    // F9 switches cel shading.
    static bool celKeyWasDown = false;
    const bool celKeyDown = ( ::GetAsyncKeyState( VK_F9 ) & 0x8000 ) != 0;
    if( celKeyDown && !celKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        pglToggleCelShading();
    }
    celKeyWasDown = celKeyDown;

    // F8 switches per-pixel and per-vertex lighting.
    static bool lightingKeyWasDown = false;
    const bool lightingKeyDown = ( ::GetAsyncKeyState( VK_F8 ) & 0x8000 ) != 0;
    if( lightingKeyDown && !lightingKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        pglTogglePerVertexLighting();
    }
    lightingKeyWasDown = lightingKeyDown;

    // F7 cycles the screen effects: on, split screen, off.
    static bool postKeyWasDown = false;
    const bool postKeyDown = ( ::GetAsyncKeyState( VK_F7 ) & 0x8000 ) != 0;
    if( postKeyDown && !postKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        pglTogglePostProcessing();
    }
    postKeyWasDown = postKeyDown;

    // F6 switches real-time shadows.
    static bool shadowKeyWasDown = false;
    const bool shadowKeyDown = ( ::GetAsyncKeyState( VK_F6 ) & 0x8000 ) != 0;
    if( shadowKeyDown && !shadowKeyWasDown && ( SDL_GetWindowFlags( win ) & SDL_WINDOW_INPUT_FOCUS ) )
    {
        pglToggleShadows();
    }
    shadowKeyWasDown = shadowKeyDown;
#endif
    SDL_GL_SwapWindow(win);
    reset = false;
}

    
unsigned pglDisplay::Screenshot(pddiColour* buffer, int nBytes)
{
    if(nBytes < (winHeight * winWidth * 4))
        return 0;

    glReadBuffer(GL_FRONT);
    glReadPixels(0, 0,  winWidth, winHeight, GL_BGRA, GL_UNSIGNED_BYTE, buffer);
    glReadBuffer(GL_BACK);

    unsigned tmp[2048];
    PDDIASSERT(winWidth < 2048);

    for(int i = 0; i < winHeight / 2; i++)
    {
        pddiColour* a = buffer + (i * winWidth);
        pddiColour* b = buffer + (((winHeight - 1) - i) * winWidth);
        memcpy(tmp, a, winWidth * 4);
        memcpy(a, b, winWidth * 4);
        memcpy(b, tmp, winWidth * 4);
    }

    return winHeight * winWidth * 4;
}

unsigned pglDisplay::FillDisplayModes(int displayIndex, pddiModeInfo* displayModes)
{
    int nModes = 0;

    SDL_DisplayMode devMode;

    for (int i = 0; i < SDL_GetNumDisplayModes(displayIndex); i++)
    {
        if(SDL_GetDisplayMode(displayIndex, i, &devMode) == 0)
        {
            displayModes[nModes].width = devMode.w;
            displayModes[nModes].height = devMode.h;
            displayModes[nModes].bpp = 32;
            nModes++;
        }
    }

    return nModes;
}
    
  
void pglDisplay::BeginTiming()
{
    beginTime = (float)SDL_GetTicks();
}

float pglDisplay::EndTiming()
{
    return (float)SDL_GetTicks() - beginTime;
}

void pglDisplay::BeginContext(void)
{
    prevRC = SDL_GL_GetCurrentContext();
    PDDIASSERT(prevRC != hRC);
    int error = SDL_GL_MakeCurrent(win, hRC);
    PDDIASSERT(!error);
}

void pglDisplay::EndContext(void)
{
    int error = SDL_GL_MakeCurrent(win, prevRC);
    PDDIASSERT(!error);
}

