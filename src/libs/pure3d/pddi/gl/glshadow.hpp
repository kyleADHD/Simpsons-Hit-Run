//=============================================================================
// File:        glshadow.hpp
//
// Description: Real-time sun shadows for the modern rendering path.
//
//              Lit, opaque meshes (characters, cars, props) are copied into a
//              batch as they are drawn. At the start of the next frame the
//              batch is drawn into a shadow map seen from the sun, in one
//              pass, and the lighting program reads that map as it draws
//              everything else, darkening what the casters block. Shadows
//              lag their casters by one frame, which keeps them cheap: no
//              copy of the depth buffer and no extra full-screen pass. The
//              prelit world keeps its baked shading and only receives.
//
//              On by default on the modern path; SRR2_SHADOWS=0 turns them
//              off and F6 switches them in game. Needs OpenGL 3.0.
//=============================================================================

#ifndef PGL_SHADOW_HPP
#define PGL_SHADOW_HPP

bool pglShadowsEnabled();
void pglToggleShadows();
void pglSetShadowsEnabled(bool enabled);

// Distance from the camera within which shadows are drawn at full
// strength, or 0 when they are off or unavailable.
float pglRealtimeShadowDistance();

// The world-to-eye matrix of the view now being drawn, OpenGL
// column-major, as the view begins.
void pglShadowSetView(const float worldToEye[16]);

// Call at the start of each frame: draws last frame's casters into the
// shadow map and starts a new batch.
void pglShadowBeginFrame();

// Call before drawing a shadow caster. sunDirection is the world-space
// direction sunlight travels, or null to use a default. Returns false when
// shadows are not being cast; then skip pglAddShadowCaster.
bool pglBeginShadowCaster(const float* sunDirection);

// Adds the caster just drawn to the frame's batch: its positions, the
// OpenGL model-view matrix they were drawn with, and its triangles (indexed
// or not, list or strip).
void pglAddShadowCaster(const float* modelView, const float* coord, int vertexCount,
                        const unsigned short* indices, int indexCount, bool strip);

// What the lighting program needs to receive shadows in the current view.
struct pglShadowReceiver
{
    float eyeToShadow[16];   // eye space to shadow map coordinates
    float bounds[4];         // shadow map area under casters: min u, v, max u, v
    float colour[3];         // multiplier in full shadow
    float fadeStart, fadeEnd; // eye distance where shadows fade out
    float texel;             // 1 / shadow map size
    int textureUnit;         // unit the shadow map is bound to
    bool debug;              // tint the covered region, see SRR2_SHADOWS=debug
    unsigned generation;     // changes whenever any of the above does
};

// The receiver parameters for this frame and view, or null when there is no
// shadow map to read.
const pglShadowReceiver* pglGetShadowReceiver();

#endif // PGL_SHADOW_HPP
