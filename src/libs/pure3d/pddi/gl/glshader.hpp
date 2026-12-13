//=============================================================================
// File:        glshader.hpp
//
// Description: The modern rendering path for the OpenGL device.
//
//              A GLSL 1.20 program that reads the same fixed-function state
//              the engine already sets (matrices, lights, material, fog) and
//              computes lighting per pixel instead of per vertex. Alpha test
//              and blending still run in fixed-function hardware after it.
//
//              SRR2_RENDERER=classic turns the modern path off: no shader,
//              mipmaps or anisotropic filtering, as the game originally drew.
//=============================================================================

#ifndef PGL_SHADER_HPP
#define PGL_SHADER_HPP

// Whether the modern path is in use. Starts from SRR2_RENDERER; F11
// switches it while the game runs, to compare the two.
bool pglModernRendering();
void pglToggleModernRendering();

// Binds the lighting program for the draw that follows and sets its inputs
// from the current fixed-function state. Does nothing on the classic path
// or if the program could not be built.
void pglApplyShader(bool textured, bool lit);

// Whether the draw that follows, with the lighting program bound, reads the
// real-time shadow map (see glshadow.hpp). Binding a material turns it off.
void pglSetShadowReceiving(bool receive);

// Tells the lighting program that a GL light was switched on or off. Call it
// alongside glEnable/glDisable(GL_LIGHTn).
void pglSetLightEnabled(int index, bool enabled);

// Called for each material pass. When an alpha-tested pass (keep alpha above
// cutoff) can use alpha to coverage, turns it on and returns true; the caller
// then leaves the fixed-function alpha test off. Otherwise turns it off and
// returns false. SRR2_ALPHA_COVERAGE=0 keeps the plain alpha test.
bool pglSetAlphaTest(bool enabled, float cutoff);

// Turns the rim light on for the draw about to happen: characters, cars and
// props, the meshes that also get outlines. SRR2_RIM sets the strength,
// 0 to 2 (default 0.35), or 0 for none.
void pglSetRimLight(bool enabled);

// Cel shading: lit surfaces take two flat tones instead of a smooth
// gradient. On by default on the modern path; SRR2_CEL=0 turns it off and
// F9 switches it in game.
void pglToggleCelShading();

// Lighting per pixel (default) or per vertex like the classic renderer,
// plus two split-screen comparison modes. SRR2_LIGHTING=vertex, split or
// classicsplit picks the starting mode; F8 cycles them in game.
void pglTogglePerVertexLighting();

// True in the classic | per-pixel comparison mode: each mesh is drawn twice,
// fixed function on the left half of the screen and shaded on the right.
bool pglClassicSplit();

// Cartoon outlines around lit, opaque meshes. On by default on the modern
// path; SRR2_OUTLINES=0 turns them off and F10 switches them in game.
bool pglOutlinesEnabled();
void pglToggleOutlines();

// Set up the outline pass for the mesh just drawn; returns false if it
// should be skipped. Draw the mesh again, then call pglEndOutline().
bool pglBeginOutline();
void pglEndOutline();

// Screen effects on the finished 3D frame: gentle sharpening, a soft glow
// around bright areas, richer colour and a light vignette. On by default on
// the modern path; SRR2_POST=0 turns them off and SRR2_POST=split shows the
// untouched frame on the left half. F7 cycles on, split and off in game.
void pglTogglePostProcessing();

// Applies the screen effects to the back buffer, which is width x height.
// Needs framebuffer objects (OpenGL 3.0); does nothing without them.
void pglPostProcessScene(int width, int height);

// Records the lens of a full screen perspective camera. The last one set
// before the screen effects run is the one ambient occlusion reads the depth
// buffer with; frames without one (split screen) get no occlusion.
// SRR2_AO sets its strength: 0 or off, on (0.85), a number from 0 to 1, or
// debug to show the occlusion alone.
void pglSetSceneLens(float nearPlane, float farPlane, float tanHalfX, float tanHalfY);

// Largest anisotropic filtering level the driver supports, or 0 if none.
float pglMaxAnisotropy();

// The renderer options the in-game graphics menu changes, all applied at
// once and taking effect from the next frame.
struct pglGraphicsSettings
{
    bool modern = true;        // SRR2_RENDERER (classic when false)
    bool outlines = true;      // SRR2_OUTLINES
    bool cel = true;           // SRR2_CEL
    bool screenEffects = true; // SRR2_POST
    bool shadows = true;       // SRR2_SHADOWS
    float occlusion = 0.85f;   // SRR2_AO, 0 to 1
};
pglGraphicsSettings pglGetGraphicsSettings();
void pglSetGraphicsSettings(const pglGraphicsSettings& settings);

// Draws movie frames with bicubic filtering between these calls; the
// rectangle is the part of the texture the frame fills, in texture
// coordinates. Returns false (bilinear) if unavailable or turned off with
// SRR2_MOVIE_FILTER=0.
bool pglBeginVideoUpscale(int textureWidth, int textureHeight, float minU, float minV, float maxU, float maxV);
void pglEndVideoUpscale();

#endif // PGL_SHADER_HPP
