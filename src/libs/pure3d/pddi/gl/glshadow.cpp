//=============================================================================
// File:        glshadow.cpp
//
// Description: See glshadow.hpp.
//=============================================================================

#include <pddi/gl/gl.hpp>
#include <pddi/gl/glshader.hpp>
#include <pddi/gl/glshadow.hpp>
#include <SDL2/SDL.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace
{
//-----------------------------------------------------------------------------
// Settings
//-----------------------------------------------------------------------------
const int kShadowMapSize = 2048;

// The texture unit the shadow map stays bound to. The engine's materials
// use the first units only.
const int kShadowTextureUnit = 7;

// The shadow map covers a square region around the part of the view near
// the camera: centred this far ahead of the camera, this wide either side.
// About 2.3 cm per shadow map texel.
const float kRegionAhead = 18.0f;
const float kRegionRadius = 24.0f;

// Shadows fade out between these distances from the camera.
const float kFadeStart = kRegionAhead + kRegionRadius * 0.55f;
const float kFadeEnd = kRegionAhead + kRegionRadius * 0.85f;

// How far towards the sun casters are still caught, in metres.
const float kSunDistance = 120.0f;

// The sun's height in the sky (sine of its angle above the horizon) is
// kept in this range: high enough that shadows do not stretch across
// streets, low enough that they reach out from under characters' feet and
// read as shadows. The game's own key light is often nearly overhead.
const float kMinSunHeight = 0.55f;
const float kMaxSunHeight = 0.75f;

// Colour a pixel is multiplied by in full shadow: a cool tint, as in a
// cartoon, rather than grey.
const float kShadowColour[3] = { 0.60f, 0.62f, 0.74f };

// A frame's casters rarely pass 200,000 vertices; this keeps a runaway
// scene from using unbounded memory.
const size_t kMaxBatchVertices = 2000000;

//-----------------------------------------------------------------------------
// Matrices: OpenGL column-major, column vectors.
//-----------------------------------------------------------------------------
struct Vec3
{
    float x, y, z;
};

Vec3 operator+(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
Vec3 operator-(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
Vec3 operator*(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
Vec3 Normalize(Vec3 a)
{
    const float length = sqrtf(Dot(a, a));
    return length > 1e-6f ? a * (1.0f / length) : Vec3{ 0.0f, -1.0f, 0.0f };
}

void Multiply(const float* a, const float* b, float* out)
{
    float result[16];
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a[k * 4 + row] * b[column * 4 + k];
            result[column * 4 + row] = sum;
        }
    memcpy(out, result, sizeof(result));
}

Vec3 TransformPoint(const float* m, Vec3 p)
{
    const float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    const float scale = fabsf(w) > 1e-12f ? 1.0f / w : 1.0f;
    return { (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) * scale,
             (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) * scale,
             (m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]) * scale };
}

Vec3 TransformDirection(const float* m, Vec3 d)
{
    return { m[0] * d.x + m[4] * d.y + m[8] * d.z,
             m[1] * d.x + m[5] * d.y + m[9] * d.z,
             m[2] * d.x + m[6] * d.y + m[10] * d.z };
}

bool Invert(const float* m, float* out)
{
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const float determinant = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (fabsf(determinant) < 1e-20f)
        return false;
    const float scale = 1.0f / determinant;
    for (int i = 0; i < 16; ++i)
        out[i] = inv[i] * scale;
    return true;
}

//-----------------------------------------------------------------------------
// Caster program: positions arrive in eye space.
//-----------------------------------------------------------------------------
const char* const s_depthVertexSource = R"GLSL(
#version 120
uniform mat4 uEyeToLight;

void main()
{
    gl_Position = uEyeToLight * vec4(gl_Vertex.xyz, 1.0);
}
)GLSL";

const char* const s_depthFragmentSource = R"GLSL(
#version 120
void main()
{
    gl_FragColor = vec4(1.0);
}
)GLSL";

GLuint CompileStage(GLenum stage, const char* source)
{
    GLuint shader = glCreateShader(stage);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE)
    {
        char log[2048] = "";
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        SDL_Log("Shadows: %s shader failed to compile: %s",
                stage == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

struct DepthProgram
{
    bool tried = false;
    GLuint id = 0;
    GLint eyeToLight = -1;
};

DepthProgram s_depthProgram;

//-----------------------------------------------------------------------------
// State
//-----------------------------------------------------------------------------
struct ShadowState
{
    bool failed = false;

    // The view now being drawn.
    bool viewValid = false;
    float view[16];
    float viewInverse[16];
    unsigned viewGeneration = 0;

    // The sun's view fitted to that camera, for this frame's casters.
    bool ready = false;
    unsigned readyGeneration = ~0u;
    float eyeToLightClip[16];
    float worldToShadow[16];

    // The sun direction, eased between frames so a change of light does not
    // make shadows jump.
    bool haveSun = false;
    Vec3 sun;

    // This frame's casters: eye-space positions and triangle indices,
    // copied as each is drawn because skinned meshes reuse their vertex
    // buffers for every character that shares the model. Buffers come from
    // malloc, not the game's fixed heaps.
    float* positions = nullptr;
    size_t positionCount = 0, positionCapacity = 0;   // vertices
    GLuint* indices = nullptr;
    size_t indexCount = 0, indexCapacity = 0;
    float casterMin[2] = { 1.0f, 1.0f };               // shadow map area covered
    float casterMax[2] = { 0.0f, 0.0f };
    float batchEyeToLightClip[16];

    GLuint batchBuffer = 0, batchIndexBuffer = 0;
    GLuint shadowTexture = 0, shadowFramebuffer = 0;

    // The shadow map receivers read: last frame's casters.
    bool mapReady = false;
    float mapWorldToShadow[16];
    float mapBounds[4];

    // What receivers are given, rebuilt when the map or the view changes.
    pglShadowReceiver receiver;
    unsigned receiverMapGeneration = ~0u, receiverViewGeneration = ~0u;
    unsigned mapGeneration = 0;
};

ShadowState s_shadow;

bool& EnabledState()
{
    static bool enabled = [] {
        const char* setting = SDL_getenv("SRR2_SHADOWS");
        return setting == NULL || (SDL_strcmp(setting, "0") != 0 && SDL_strcasecmp(setting, "off") != 0);
    }();
    return enabled;
}

// SRR2_SHADOWS=debug tints the region the shadow map covers green and
// shadows red, to check the fit.
bool DebugView()
{
    static const bool debug = [] {
        const char* setting = SDL_getenv("SRR2_SHADOWS");
        return setting != NULL && SDL_strcasecmp(setting, "debug") == 0;
    }();
    return debug;
}

bool Active()
{
    return EnabledState() && pglModernRendering() && !s_shadow.failed;
}

bool Supported()
{
    if (s_shadow.failed)
        return false;
    if (glGenFramebuffers == NULL || glCreateShader == NULL)
    {
        SDL_Log("Shadows: framebuffer objects not available; turning them off");
        s_shadow.failed = true;
        return false;
    }
    return true;
}

void ResetBatch()
{
    s_shadow.positionCount = 0;
    s_shadow.indexCount = 0;
    s_shadow.casterMin[0] = s_shadow.casterMin[1] = 1.0f;
    s_shadow.casterMax[0] = s_shadow.casterMax[1] = 0.0f;
}

template <typename T>
bool Reserve(T*& data, size_t& capacity, size_t needed)
{
    if (needed <= capacity)
        return true;
    size_t grown = capacity ? capacity * 2 : 65536;
    while (grown < needed)
        grown *= 2;
    T* larger = static_cast<T*>(realloc(data, grown * sizeof(T)));
    if (!larger)
        return false;
    data = larger;
    capacity = grown;
    return true;
}

const DepthProgram& GetDepthProgram()
{
    if (s_depthProgram.tried)
        return s_depthProgram;
    s_depthProgram.tried = true;

    GLuint vertex = CompileStage(GL_VERTEX_SHADER, s_depthVertexSource);
    GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, s_depthFragmentSource);
    if (vertex == 0 || fragment == 0)
    {
        s_shadow.failed = true;
        return s_depthProgram;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE)
    {
        char log[2048] = "";
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        SDL_Log("Shadows: program failed to link: %s", log);
        glDeleteProgram(program);
        s_shadow.failed = true;
        return s_depthProgram;
    }
    s_depthProgram.id = program;
    s_depthProgram.eyeToLight = glGetUniformLocation(program, "uEyeToLight");
    return s_depthProgram;
}

// The sun's depth map, bound to its own texture unit for good. The caller
// has saved the texture and framebuffer state.
bool CreateShadowMap()
{
    if (s_shadow.shadowFramebuffer)
        return true;

    glActiveTexture(GL_TEXTURE0 + kShadowTextureUnit);
    glGenTextures(1, &s_shadow.shadowTexture);
    glBindTexture(GL_TEXTURE_2D, s_shadow.shadowTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowMapSize, kShadowMapSize, 0,
                 GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glActiveTexture(GL_TEXTURE0);

    glGenFramebuffers(1, &s_shadow.shadowFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, s_shadow.shadowFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s_shadow.shadowTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        SDL_Log("Shadows: shadow map framebuffer incomplete (0x%x); turning them off", status);
        s_shadow.failed = true;
        return false;
    }
    SDL_Log("Shadows: enabled (%dx%d shadow map)", kShadowMapSize, kShadowMapSize);
    return true;
}

// Fits the sun's view to the camera now drawing. Returns false if the
// current projection is not a perspective camera.
bool SetupForView(const float* sunDirection)
{
    float projection[16];
    glGetFloatv(GL_PROJECTION_MATRIX, projection);
    if (fabsf(projection[15]) > 1e-5f || fabsf(projection[11] + 1.0f) > 1e-3f)
        return false;

    // Sun direction: SRR2_SHADOW_SUN=x,y,z (the world direction sunlight
    // travels) overrides the scene's light, to look at shadows from a set
    // angle. The height limits still apply.
    static Vec3 overrideSun = { 0.0f, -1.0f, 0.0f };
    static const bool haveOverride = [] {
        const char* setting = SDL_getenv("SRR2_SHADOW_SUN");
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (setting == NULL || SDL_sscanf(setting, "%f,%f,%f", &x, &y, &z) != 3)
            return false;
        overrideSun = Normalize({ x, y, z });
        return true;
    }();
    if (haveOverride)
        sunDirection = &overrideSun.x;

    Vec3 sun = sunDirection ? Normalize({ sunDirection[0], sunDirection[1], sunDirection[2] })
                            : Normalize({ 0.35f, -1.0f, 0.45f });
    const float height = -sun.y < kMinSunHeight ? kMinSunHeight :
                         -sun.y > kMaxSunHeight ? kMaxSunHeight : -sun.y;
    if (height != -sun.y)
    {
        Vec3 horizontal = { sun.x, 0.0f, sun.z };
        const float length = sqrtf(Dot(horizontal, horizontal));
        horizontal = length > 1e-4f ? horizontal * (1.0f / length) : Vec3{ 0.6f, 0.0f, 0.8f };
        sun = Normalize(horizontal * sqrtf(1.0f - height * height) + Vec3{ 0.0f, -height, 0.0f });
    }
    if (s_shadow.haveSun)
        sun = Normalize(s_shadow.sun * 0.9f + sun * 0.1f);
    static bool loggedSceneSun = false;
    if (sunDirection && !loggedSceneSun)
    {
        loggedSceneSun = true;
        SDL_Log("Shadows: sun direction %.2f %.2f %.2f", sun.x, sun.y, sun.z);
    }
    s_shadow.sun = sun;
    s_shadow.haveSun = true;

    // The region the shadow map covers.
    const Vec3 cameraPosition = TransformPoint(s_shadow.viewInverse, { 0.0f, 0.0f, 0.0f });
    const Vec3 forward = Normalize(TransformDirection(s_shadow.viewInverse, { 0.0f, 0.0f, -1.0f }));
    const Vec3 centre = cameraPosition + forward * kRegionAhead;

    // The sun's view: z points back towards the sun.
    const Vec3 axisZ = sun * -1.0f;
    const Vec3 up = fabsf(axisZ.y) > 0.99f ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f };
    const Vec3 axisX = Normalize(Cross(up, axisZ));
    const Vec3 axisY = Cross(axisZ, axisX);

    // Move the region in whole shadow map texels, so shadow edges do not
    // crawl as the camera moves.
    const float texel = 2.0f * kRegionRadius / kShadowMapSize;
    const float centreX = floorf(Dot(centre, axisX) / texel) * texel;
    const float centreY = floorf(Dot(centre, axisY) / texel) * texel;
    const float centreZ = Dot(centre, axisZ) + kSunDistance;

    const float lightView[16] = {
        axisX.x, axisY.x, axisZ.x, 0.0f,
        axisX.y, axisY.y, axisZ.y, 0.0f,
        axisX.z, axisY.z, axisZ.z, 0.0f,
        -centreX, -centreY, -centreZ, 1.0f,
    };

    const float nearPlane = 1.0f;
    const float farPlane = kSunDistance + 2.0f * kRegionRadius;
    const float r = kRegionRadius;
    const float lightProjection[16] = {
        1.0f / r, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f / r, 0.0f, 0.0f,
        0.0f, 0.0f, -2.0f / (farPlane - nearPlane), 0.0f,
        0.0f, 0.0f, -(farPlane + nearPlane) / (farPlane - nearPlane), 1.0f,
    };
    static const float bias[16] = {
        0.5f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.5f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.5f, 0.0f,
        0.5f, 0.5f, 0.5f, 1.0f,
    };

    float worldToLightClip[16];
    Multiply(lightProjection, lightView, worldToLightClip);
    Multiply(worldToLightClip, s_shadow.viewInverse, s_shadow.eyeToLightClip);
    Multiply(bias, worldToLightClip, s_shadow.worldToShadow);
    return true;
}

// Draws the finished frame's casters into the shadow map in one pass and
// makes it the map receivers read.
void DrawShadowBatch()
{
    if (s_shadow.indexCount == 0)
    {
        s_shadow.mapReady = false;
        return;
    }

    const DepthProgram& program = GetDepthProgram();
    if (program.id == 0)
        return;

    GLint savedProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &savedProgram);
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);

    if (!CreateShadowMap())
    {
        glPopClientAttrib();
        glPopAttrib();
        return;
    }

    if (!s_shadow.batchBuffer)
        glGenBuffers(1, &s_shadow.batchBuffer);
    if (!s_shadow.batchIndexBuffer)
        glGenBuffers(1, &s_shadow.batchIndexBuffer);

    glBindFramebuffer(GL_FRAMEBUFFER, s_shadow.shadowFramebuffer);
    glViewport(0, 0, kShadowMapSize, kShadowMapSize);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);

    glUseProgram(program.id);
    glUniformMatrix4fv(program.eyeToLight, 1, GL_FALSE, s_shadow.batchEyeToLightClip);

    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, s_shadow.batchBuffer);
    glBufferData(GL_ARRAY_BUFFER, s_shadow.positionCount * 3 * sizeof(float), s_shadow.positions, GL_STREAM_DRAW);
    glVertexPointer(3, GL_FLOAT, 0, (void*)0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_shadow.batchIndexBuffer);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, s_shadow.indexCount * sizeof(GLuint), s_shadow.indices, GL_STREAM_DRAW);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(s_shadow.indexCount), GL_UNSIGNED_INT, (void*)0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glUseProgram(savedProgram);
    glPopClientAttrib();
    glPopAttrib();

    // Keep the map on its unit for the lighting program to read.
    glActiveTexture(GL_TEXTURE0 + kShadowTextureUnit);
    glBindTexture(GL_TEXTURE_2D, s_shadow.shadowTexture);
    glActiveTexture(GL_TEXTURE0);

    // Widened by a few texels for the filter.
    const float margin = 3.0f / kShadowMapSize;
    s_shadow.mapBounds[0] = s_shadow.casterMin[0] - margin;
    s_shadow.mapBounds[1] = s_shadow.casterMin[1] - margin;
    s_shadow.mapBounds[2] = s_shadow.casterMax[0] + margin;
    s_shadow.mapBounds[3] = s_shadow.casterMax[1] + margin;
    s_shadow.mapReady = true;
    ++s_shadow.mapGeneration;
}
}

bool pglShadowsEnabled()
{
    return EnabledState();
}

float pglRealtimeShadowDistance()
{
    return Active() ? kFadeStart : 0.0f;
}

void pglSetShadowsEnabled(bool enabled)
{
    EnabledState() = enabled;
}

void pglToggleShadows()
{
    EnabledState() = !EnabledState();
    SDL_Log("Shadows: %s", EnabledState() ? "on" : "off");
}

void pglShadowSetView(const float worldToEye[16])
{
    // The world is drawn in several passes that each begin the same view;
    // only a different camera starts a new batch.
    if (s_shadow.viewValid && memcmp(s_shadow.view, worldToEye, sizeof(s_shadow.view)) == 0)
        return;
    memcpy(s_shadow.view, worldToEye, sizeof(s_shadow.view));
    s_shadow.viewValid = Invert(s_shadow.view, s_shadow.viewInverse);
    ++s_shadow.viewGeneration;
}

void pglShadowBeginFrame()
{
    // Last frame's casters become the map this frame's surfaces read.
    if (Active() && Supported())
    {
        memcpy(s_shadow.mapWorldToShadow, s_shadow.worldToShadow, sizeof(s_shadow.mapWorldToShadow));
        DrawShadowBatch();
    }
    else
    {
        s_shadow.mapReady = false;
    }
    ResetBatch();
    s_shadow.ready = false;
    s_shadow.readyGeneration = ~0u;
}

bool pglBeginShadowCaster(const float* sunDirection)
{
    if (!Active() || !s_shadow.viewValid || !Supported())
        return false;

    // The first camera to draw casters in a frame owns the batch: the world
    // is drawn first. Casters seen by any later camera that frame (effects
    // and overlays drawn after the world) are left out rather than starting
    // over, which would throw away the world's casters.
    if (s_shadow.readyGeneration == ~0u)
    {
        s_shadow.readyGeneration = s_shadow.viewGeneration;
        s_shadow.ready = SetupForView(sunDirection);
        ResetBatch();
        memcpy(s_shadow.batchEyeToLightClip, s_shadow.eyeToLightClip, sizeof(s_shadow.batchEyeToLightClip));
    }
    return s_shadow.ready && s_shadow.readyGeneration == s_shadow.viewGeneration;
}

void pglAddShadowCaster(const float* modelView, const float* coord, int vertexCount,
                        const unsigned short* indices, int indexCount, bool strip)
{
    if (!s_shadow.ready || !coord || vertexCount <= 0)
        return;
    if (s_shadow.positionCount + vertexCount > kMaxBatchVertices)
        return;

    const int elementCount = indexCount > 0 ? indexCount : vertexCount;
    const size_t triangleIndices = strip ? (elementCount >= 3 ? size_t(elementCount - 2) * 3 : 0)
                                         : size_t(elementCount);
    if (!Reserve(s_shadow.positions, s_shadow.positionCapacity, (s_shadow.positionCount + vertexCount) * 3) ||
        !Reserve(s_shadow.indices, s_shadow.indexCapacity, s_shadow.indexCount + triangleIndices))
        return;

    // Positions into eye space, tracking their bounds.
    const GLuint base = static_cast<GLuint>(s_shadow.positionCount);
    float* out = s_shadow.positions + s_shadow.positionCount * 3;
    const float* m = modelView;
    float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
    for (int i = 0; i < vertexCount; ++i, coord += 3, out += 3)
    {
        const float x = coord[0], y = coord[1], z = coord[2];
        out[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
        out[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
        out[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
        for (int axis = 0; axis < 3; ++axis)
        {
            low[axis] = out[axis] < low[axis] ? out[axis] : low[axis];
            high[axis] = out[axis] > high[axis] ? out[axis] : high[axis];
        }
    }
    s_shadow.positionCount += vertexCount;

    // The mesh's box, in shadow map coordinates: only points under a caster
    // can be in shadow, which lets most surfaces skip the shadow lookup.
    float eyeToShadow[16];
    Multiply(s_shadow.worldToShadow, s_shadow.viewInverse, eyeToShadow);
    for (int corner = 0; corner < 8; ++corner)
    {
        const float x = (corner & 1) ? high[0] : low[0];
        const float y = (corner & 2) ? high[1] : low[1];
        const float z = (corner & 4) ? high[2] : low[2];
        const float u = eyeToShadow[0] * x + eyeToShadow[4] * y + eyeToShadow[8] * z + eyeToShadow[12];
        const float v = eyeToShadow[1] * x + eyeToShadow[5] * y + eyeToShadow[9] * z + eyeToShadow[13];
        s_shadow.casterMin[0] = u < s_shadow.casterMin[0] ? u : s_shadow.casterMin[0];
        s_shadow.casterMin[1] = v < s_shadow.casterMin[1] ? v : s_shadow.casterMin[1];
        s_shadow.casterMax[0] = u > s_shadow.casterMax[0] ? u : s_shadow.casterMax[0];
        s_shadow.casterMax[1] = v > s_shadow.casterMax[1] ? v : s_shadow.casterMax[1];
    }

    // Triangle list indices; strips are unrolled, skipping the degenerate
    // triangles that join them. Winding does not matter: casters are drawn
    // two-sided.
    GLuint* index = s_shadow.indices + s_shadow.indexCount;
    const auto element = [&](int i) -> GLuint {
        return base + (indexCount > 0 ? indices[i] : static_cast<GLuint>(i));
    };
    if (strip)
    {
        for (int i = 2; i < elementCount; ++i)
        {
            const GLuint a = element(i - 2), b = element(i - 1), c = element(i);
            if (a == b || b == c || a == c)
                continue;
            *index++ = a;
            *index++ = b;
            *index++ = c;
        }
    }
    else
    {
        for (int i = 0; i + 2 < elementCount; i += 3)
        {
            *index++ = element(i);
            *index++ = element(i + 1);
            *index++ = element(i + 2);
        }
    }
    s_shadow.indexCount = index - s_shadow.indices;
}

const pglShadowReceiver* pglGetShadowReceiver()
{
    if (!Active() || !s_shadow.mapReady || !s_shadow.viewValid)
        return NULL;

    if (s_shadow.receiverMapGeneration != s_shadow.mapGeneration ||
        s_shadow.receiverViewGeneration != s_shadow.viewGeneration)
    {
        s_shadow.receiverMapGeneration = s_shadow.mapGeneration;
        s_shadow.receiverViewGeneration = s_shadow.viewGeneration;

        pglShadowReceiver& receiver = s_shadow.receiver;
        Multiply(s_shadow.mapWorldToShadow, s_shadow.viewInverse, receiver.eyeToShadow);
        memcpy(receiver.bounds, s_shadow.mapBounds, sizeof(receiver.bounds));
        memcpy(receiver.colour, kShadowColour, sizeof(receiver.colour));
        receiver.fadeStart = kFadeStart;
        receiver.fadeEnd = kFadeEnd;
        receiver.texel = 1.0f / kShadowMapSize;
        receiver.textureUnit = kShadowTextureUnit;
        receiver.debug = DebugView();
        ++receiver.generation;
    }
    return &s_shadow.receiver;
}
