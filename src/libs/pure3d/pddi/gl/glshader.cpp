//=============================================================================
// File:        glshader.cpp
//
// Description: See glshader.hpp.
//=============================================================================

#include <pddi/gl/gl.hpp>
#include <pddi/gl/glshader.hpp>
#include <pddi/gl/glshadow.hpp>
#include <SDL2/SDL.h>

namespace
{
const char* const s_versionSource = "#version 120\n";

// Lighting follows the fixed-function equations the engine relied on, so
// lit materials keep their colours: scene colour (emission plus ambient),
// then per light ambient, diffuse and spot terms with attenuation. Both
// stages include it: per-vertex lighting runs it in the vertex shader, as
// fixed function did, and per-pixel lighting in the fragment shader.
const char* const s_lightingSource = R"GLSL(
uniform int uLit;
uniform int uLightMask;
uniform int uCel;
uniform int uPerVertex;   // 0 per pixel, 1 per vertex, 2 split screen
uniform float uSplitX;    // split mode: per vertex left of this pixel column

// N keeps the length the engine gave it: GL_NORMALIZE was never enabled, so
// fixed-function lighting used each normal at its transformed length and
// the art is tuned for that.
vec3 LightSurface(vec3 eyePosition, vec3 N, out vec3 specular)
{
    vec3 lit = gl_FrontLightModelProduct.sceneColor.rgb;
    float normalLength = length(N);
    int mask = uLightMask;
    specular = vec3(0.0);

    for (int i = 0; i < 8; i++)
    {
        // GLSL 1.20 has no bit operators.
        bool enabled = mod(float(mask), 2.0) >= 1.0;
        mask /= 2;
        if (!enabled)
            continue;

        vec3 L;
        float attenuation = 1.0;
        if (gl_LightSource[i].position.w == 0.0)
        {
            L = normalize(gl_LightSource[i].position.xyz);
        }
        else
        {
            vec3 toLight = gl_LightSource[i].position.xyz - eyePosition;
            float distance = length(toLight);
            L = toLight / max(distance, 0.0001);
            attenuation = 1.0 / max(gl_LightSource[i].constantAttenuation +
                                    gl_LightSource[i].linearAttenuation * distance +
                                    gl_LightSource[i].quadraticAttenuation * distance * distance, 0.0001);

            if (gl_LightSource[i].spotCutoff <= 90.0)
            {
                float spot = dot(-L, normalize(gl_LightSource[i].spotDirection));
                attenuation *= spot >= gl_LightSource[i].spotCosCutoff
                    ? pow(max(spot, 0.0), gl_LightSource[i].spotExponent) : 0.0;
            }
        }

        float NdotL = max(dot(N, L), 0.0);
        if (uCel != 0)
        {
            // Cel shading: the angle to the light picks one of two flat
            // tones with a narrow soft edge between them, like the shadow
            // band on a cartoon cel. The normal length scales the tone, as
            // it scales NdotL on the smooth path.
            float cosine = NdotL / max(normalLength, 0.0001);
            float tone = mix(0.5, 0.92, smoothstep(0.2, 0.28, cosine));
            NdotL = tone * normalLength;
        }
        lit += attenuation * (gl_FrontLightProduct[i].ambient.rgb +
                              gl_FrontLightProduct[i].diffuse.rgb * NdotL);

        if (NdotL > 0.0)
        {
            vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
            float shininess = gl_FrontMaterial.shininess;
            float highlight = shininess > 0.0 ? pow(max(dot(N, H), 0.0), shininess) : 1.0;
            specular += attenuation * gl_FrontLightProduct[i].specular.rgb * highlight;
        }
    }
    specular = clamp(specular, 0.0, 1.0);
    return clamp(lit, 0.0, 1.0);
}
)GLSL";

const char* const s_vertexSource = R"GLSL(
varying vec3 vEyePosition;
varying vec3 vNormal;
varying vec2 vUV;
varying vec4 vColour;
varying float vNormalLength;
varying vec3 vLit;
varying vec3 vSpecular;

void main()
{
    vec4 eye = gl_ModelViewMatrix * gl_Vertex;
    vEyePosition = eye.xyz;
    vNormal = gl_NormalMatrix * gl_Normal;
    vNormalLength = length(vNormal);
    vUV = (gl_TextureMatrix[0] * gl_MultiTexCoord0).xy;
    vColour = gl_Color;
    vLit = vec3(0.0);
    vSpecular = vec3(0.0);
    if (uLit != 0 && uPerVertex != 0)
        vLit = LightSurface(eye.xyz, vNormal, vSpecular);
    gl_FogFragCoord = abs(eye.z);
    // ftransform() keeps depth identical to fixed-function draws (debug
    // lines, any pass the classic path still renders).
    gl_Position = ftransform();
}
)GLSL";

// Specular is added after texturing, as GL_SEPARATE_SPECULAR_COLOR does.
// Real-time shadows (glshadow.cpp) darken the surface before fog.
const char* const s_fragmentSource = R"GLSL(
uniform sampler2D uTexture;
uniform int uTextured;
uniform int uFog;
uniform float uAlphaCutoff;        // >= 0: alpha-tested, drawn with alpha to coverage
uniform float uRim;                // rim light strength for characters and cars

uniform int uShadow;               // receive real-time shadows
uniform int uShadowDebug;
uniform sampler2DShadow uShadowMap;
uniform mat4 uEyeToShadow;
uniform vec4 uShadowBounds;        // shadow map area under casters
uniform vec3 uShadowColour;
uniform vec2 uShadowFade;          // eye distance where shadows fade out
uniform float uShadowTexel;

// How much of the sun this point is shadowed from, 0 to 1.
float Shade(vec3 eyePosition, out bool covered)
{
    vec3 coord = (uEyeToShadow * vec4(eyePosition, 1.0)).xyz;
    vec2 fromCentre = abs(coord.xy - 0.5);
    float edge = max(fromCentre.x, fromCentre.y);
    covered = edge < 0.5 && coord.z < 1.0;
    if (!covered ||
        any(lessThan(coord.xy, uShadowBounds.xy)) || any(greaterThan(coord.xy, uShadowBounds.zw)))
        return 0.0;

    // Four taps half a texel apart, each a 2x2 hardware comparison: a soft
    // edge about two centimetres wide.
    float depth = coord.z - 0.0002;
    float lit = shadow2D(uShadowMap, vec3(coord.xy + vec2(-0.5, -0.5) * uShadowTexel, depth)).r +
                shadow2D(uShadowMap, vec3(coord.xy + vec2(0.5, -0.5) * uShadowTexel, depth)).r +
                shadow2D(uShadowMap, vec3(coord.xy + vec2(-0.5, 0.5) * uShadowTexel, depth)).r +
                shadow2D(uShadowMap, vec3(coord.xy + vec2(0.5, 0.5) * uShadowTexel, depth)).r;
    float shade = 1.0 - lit * 0.25;

    // Fade out towards the edge of the shadow map and with distance, so the
    // shadowed region has no visible border.
    shade *= 1.0 - smoothstep(0.40, 0.49, edge);
    shade *= 1.0 - smoothstep(uShadowFade.x, uShadowFade.y, -eyePosition.z);
    return shade;
}

varying vec3 vEyePosition;
varying vec3 vNormal;
varying vec2 vUV;
varying vec4 vColour;
varying float vNormalLength;
varying vec3 vLit;
varying vec3 vSpecular;

void main()
{
    vec4 colour;
    vec3 specular = vec3(0.0);

    if (uLit != 0)
    {
        vec3 lit;
        if (uPerVertex == 1 || (uPerVertex == 2 && gl_FragCoord.x < uSplitX))
        {
            lit = vLit;
            specular = vSpecular;
        }
        else
        {
            // Direction per pixel, length as the vertices gave it, so
            // brightness stays close to the per-vertex result.
            lit = LightSurface(vEyePosition, normalize(vNormal) * vNormalLength, specular);
        }
        colour = vec4(lit, gl_FrontMaterial.diffuse.a);
    }
    else
    {
        colour = vColour;
    }

    if (uTextured != 0)
        colour *= texture2D(uTexture, vUV);

    // Alpha to coverage: rescale alpha around the cut-off so it goes from 0
    // to 1 across about one pixel. Inside the shape stays solid and the edge
    // is smoothed by multisampling instead of being cut on or off.
    if (uAlphaCutoff >= 0.0)
        colour.a = clamp((colour.a - uAlphaCutoff) / max(fwidth(colour.a), 0.0001) + 0.5, 0.0, 1.0);

    colour.rgb = clamp(colour.rgb + specular, 0.0, 1.0);

    // Rim light: surfaces turning away from the camera brighten a little, in
    // proportion to their own lit colour, so silhouettes stand out from the
    // background without glowing in the dark.
    if (uRim > 0.0 && uLit != 0)
    {
        float facing = clamp(dot(normalize(vNormal), normalize(-vEyePosition)), 0.0, 1.0);
        float rim = 1.0 - facing;
        colour.rgb = clamp(colour.rgb * (1.0 + uRim * rim * rim * rim), 0.0, 1.0);
    }

    if (uShadow != 0)
    {
        bool covered;
        float shade = Shade(vEyePosition, covered);
        if (uShadowDebug != 0)
        {
            if (covered)
                colour.rgb *= mix(vec3(0.75, 1.0, 0.75), vec3(1.0, 0.1, 0.1), shade);
        }
        else
        {
            colour.rgb *= mix(vec3(1.0), uShadowColour, shade);
        }
    }

    if (uFog != 0)
    {
        float visibility = clamp((gl_Fog.end - gl_FogFragCoord) * gl_Fog.scale, 0.0, 1.0);
        colour.rgb = mix(gl_Fog.color.rgb, colour.rgb, visibility);
    }

    gl_FragColor = colour;
}
)GLSL";

struct Program
{
    bool tried = false;
    GLuint id = 0;
    GLint textured = -1, lit = -1, lightMask = -1, fog = -1, cel = -1, perVertex = -1, splitX = -1;
    GLint alphaCutoff = -1, rim = -1;
    bool rimOn = false;
    GLint shadow = -1, shadowDebug = -1, shadowMap = -1, eyeToShadow = -1, shadowBounds = -1,
          shadowColour = -1, shadowFade = -1, shadowTexel = -1;
    unsigned shadowGeneration = ~0u;   // receiver parameters last uploaded
    bool shadowOn = false;
};

Program s_program;

// Lights the engine has enabled, one bit per GL light, and whether the draw
// currently bound to the lighting program is lit. Lights are set up apart
// from materials, sometimes after one is bound, so the mask is pushed to the
// program whenever it changes.
bool s_videoProgramActive = false;
int s_enabledLights = 0;
float s_alphaCutoff = -1.0f;
bool s_boundLit = false;
bool s_programBound = false;

GLuint CompileStage(GLenum stage, const char* const* parts, GLsizei count)
{
    GLuint shader = glCreateShader(stage);
    glShaderSource(shader, count, parts, NULL);
    glCompileShader(shader);

    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE)
    {
        char log[2048] = "";
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        SDL_Log("Modern renderer: %s shader failed to compile: %s",
                stage == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

// Built on first use, once the GL context and loader are ready. If it fails
// the game keeps drawing on the classic path.
const Program& GetProgram()
{
    if (s_program.tried)
        return s_program;
    s_program.tried = true;

    if (glCreateShader == NULL)
    {
        SDL_Log("Modern renderer: GLSL not available; using the classic renderer");
        return s_program;
    }

    const char* const vertexParts[] = { s_versionSource, s_lightingSource, s_vertexSource };
    const char* const fragmentParts[] = { s_versionSource, s_lightingSource, s_fragmentSource };
    GLuint vertex = CompileStage(GL_VERTEX_SHADER, vertexParts, 3);
    GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, fragmentParts, 3);
    if (vertex == 0 || fragment == 0)
        return s_program;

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
        SDL_Log("Modern renderer: program failed to link: %s", log);
        glDeleteProgram(program);
        return s_program;
    }

    s_program.id = program;
    s_program.textured = glGetUniformLocation(program, "uTextured");
    s_program.lit = glGetUniformLocation(program, "uLit");
    s_program.lightMask = glGetUniformLocation(program, "uLightMask");
    s_program.fog = glGetUniformLocation(program, "uFog");
    s_program.cel = glGetUniformLocation(program, "uCel");
    s_program.perVertex = glGetUniformLocation(program, "uPerVertex");
    s_program.splitX = glGetUniformLocation(program, "uSplitX");
    s_program.shadow = glGetUniformLocation(program, "uShadow");
    s_program.shadowDebug = glGetUniformLocation(program, "uShadowDebug");
    s_program.shadowMap = glGetUniformLocation(program, "uShadowMap");
    s_program.eyeToShadow = glGetUniformLocation(program, "uEyeToShadow");
    s_program.shadowBounds = glGetUniformLocation(program, "uShadowBounds");
    s_program.shadowColour = glGetUniformLocation(program, "uShadowColour");
    s_program.shadowFade = glGetUniformLocation(program, "uShadowFade");
    s_program.shadowTexel = glGetUniformLocation(program, "uShadowTexel");
    s_program.alphaCutoff = glGetUniformLocation(program, "uAlphaCutoff");
    s_program.rim = glGetUniformLocation(program, "uRim");

    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "uTexture"), 0);
    // Samplers of different types may not share a unit, even unused.
    glUniform1i(s_program.shadowMap, 7);

    SDL_Log("Modern renderer: per-pixel lighting enabled");
    return s_program;
}
}

namespace
{
bool& ModernState()
{
    static bool modern = [] {
        const char* setting = SDL_getenv("SRR2_RENDERER");
        return setting == NULL || SDL_strcasecmp(setting, "classic") != 0;
    }();
    return modern;
}
}

bool pglModernRendering()
{
    return ModernState();
}

void pglToggleModernRendering()
{
    ModernState() = !ModernState();
    SDL_Log("Renderer: %s", ModernState() ? "modern" : "classic");
}

namespace
{
bool& CelState()
{
    static bool enabled = [] {
        const char* setting = SDL_getenv("SRR2_CEL");
        return setting == NULL || SDL_strcmp(setting, "0") != 0;
    }();
    return enabled;
}
}

// 0 per pixel, 1 per vertex, 2 split screen (per vertex on the left half,
// per pixel on the right), 3 split screen (classic fixed function on the
// left, per pixel on the right). The splits compare modes in one frame.
static int& LightingModeState()
{
    static int mode = [] {
        const char* setting = SDL_getenv("SRR2_LIGHTING");
        if (setting != NULL && SDL_strcasecmp(setting, "vertex") == 0)
            return 1;
        if (setting != NULL && SDL_strcasecmp(setting, "split") == 0)
            return 2;
        if (setting != NULL && SDL_strcasecmp(setting, "classicsplit") == 0)
            return 3;
        return 0;
    }();
    return mode;
}

void pglTogglePerVertexLighting()
{
    static const char* const names[] = { "per pixel", "per vertex", "split (vertex | pixel)",
                                         "split (classic | pixel)" };
    LightingModeState() = (LightingModeState() + 1) % 4;
    SDL_Log("Lighting: %s", names[LightingModeState()]);
}

bool pglClassicSplit()
{
    return pglModernRendering() && LightingModeState() == 3;
}

void pglToggleCelShading()
{
    CelState() = !CelState();
    SDL_Log("Cel shading: %s", CelState() ? "on" : "off");
}

void pglApplyShader(bool textured, bool lit)
{
    if (!pglModernRendering())
    {
        // Switched to classic at run time: back to fixed function.
        if (s_program.id != 0)
            glUseProgram(0);
        s_programBound = false;
        return;
    }

    if (s_videoProgramActive)
    {
        // A movie frame is being drawn with the video upscaling program.
        s_programBound = false;
        return;
    }

    const Program& program = GetProgram();
    if (program.id == 0)
        return;

    glUseProgram(program.id);
    s_programBound = true;
    s_boundLit = lit;
    glUniform1i(program.textured, textured ? 1 : 0);
    glUniform1i(program.lit, lit ? 1 : 0);
    glUniform1i(program.lightMask, lit ? s_enabledLights : 0);
    glUniform1i(program.fog, glIsEnabled(GL_FOG) ? 1 : 0);
    glUniform1i(program.cel, CelState() ? 1 : 0);
    glUniform1i(program.perVertex, LightingModeState() == 3 ? 0 : LightingModeState());
    glUniform1f(program.alphaCutoff, s_alphaCutoff);
    if (s_program.rimOn)
    {
        // Off until a draw asks for it; see pglSetRimLight.
        glUniform1f(program.rim, 0.0f);
        s_program.rimOn = false;
    }
    if (s_program.shadowOn)
    {
        // Off until a draw asks for it; see pglSetShadowReceiving.
        glUniform1i(program.shadow, 0);
        s_program.shadowOn = false;
    }
    if (LightingModeState() == 2)
    {
        GLint viewport[4] = { 0, 0, 0, 0 };
        glGetIntegerv(GL_VIEWPORT, viewport);
        glUniform1f(program.splitX, viewport[0] + viewport[2] * 0.5f);
    }
}

bool pglSetAlphaTest(bool enabled, float cutoff)
{
    // Needs the modern shader and a multisampled back buffer.
    static const bool multisampled = [] {
        GLint buffers = 0;
        glGetIntegerv(GL_SAMPLE_BUFFERS, &buffers);
        const char* setting = SDL_getenv("SRR2_ALPHA_COVERAGE");
        const bool allowed = setting == NULL || (SDL_strcmp(setting, "0") != 0 && SDL_strcasecmp(setting, "off") != 0);
        if (buffers > 0 && allowed)
            SDL_Log("Alpha to coverage: enabled for cut-out textures");
        return buffers > 0 && allowed;
    }();

    const bool coverage = enabled && multisampled && pglModernRendering() && GetProgram().id != 0;
    if (coverage)
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    else
        glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);

    const float value = coverage ? cutoff : -1.0f;
    if (value != s_alphaCutoff)
    {
        s_alphaCutoff = value;
        if (s_programBound && s_program.id != 0)
            glUniform1f(s_program.alphaCutoff, value);
    }
    return coverage;
}

void pglSetRimLight(bool enabled)
{
    static const float strength = [] {
        const char* setting = SDL_getenv("SRR2_RIM");
        if (setting == NULL || *setting == '\0')
            return 0.35f;
        if (SDL_strcmp(setting, "0") == 0 || SDL_strcasecmp(setting, "off") == 0)
            return 0.0f;
        const float value = static_cast<float>(SDL_atof(setting));
        return value < 0.0f ? 0.0f : (value > 2.0f ? 2.0f : value);
    }();
    if (!s_programBound || s_program.id == 0)
        return;
    const bool on = enabled && strength > 0.0f;
    if (on != s_program.rimOn)
    {
        glUniform1f(s_program.rim, on ? strength : 0.0f);
        s_program.rimOn = on;
    }
}

void pglSetShadowReceiving(bool receive)
{
    if (!s_programBound || s_program.id == 0)
        return;

    const pglShadowReceiver* receiver = receive ? pglGetShadowReceiver() : NULL;
    if (receiver != NULL && s_program.shadowGeneration != receiver->generation)
    {
        s_program.shadowGeneration = receiver->generation;
        glUniform1i(s_program.shadowMap, receiver->textureUnit);
        glUniform1i(s_program.shadowDebug, receiver->debug ? 1 : 0);
        glUniformMatrix4fv(s_program.eyeToShadow, 1, GL_FALSE, receiver->eyeToShadow);
        glUniform4fv(s_program.shadowBounds, 1, receiver->bounds);
        glUniform3fv(s_program.shadowColour, 1, receiver->colour);
        glUniform2f(s_program.shadowFade, receiver->fadeStart, receiver->fadeEnd);
        glUniform1f(s_program.shadowTexel, receiver->texel);
    }

    const bool on = receiver != NULL;
    if (on != s_program.shadowOn)
    {
        glUniform1i(s_program.shadow, on ? 1 : 0);
        s_program.shadowOn = on;
    }
}

void pglSetLightEnabled(int index, bool enabled)
{
    if (index < 0 || index >= 8)
        return;

    const int mask = enabled ? (s_enabledLights | (1 << index)) : (s_enabledLights & ~(1 << index));
    if (mask == s_enabledLights)
        return;
    s_enabledLights = mask;

    if (s_programBound && s_boundLit && s_program.id != 0)
    {
        // glUniform writes to whichever program is current.
        GLint current = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &current);
        if (GLuint(current) == s_program.id)
            glUniform1i(s_program.lightMask, s_enabledLights);
    }
}

//=============================================================================
// Cartoon outlines
//=============================================================================
// After a lit, opaque mesh is drawn, it is drawn again with its back faces
// only, pushed outwards along the normals by a fixed number of pixels and
// coloured dark. The front of the mesh hides everything except a rim at the
// silhouette, which reads as an ink outline. Distant outlines take on the fog
// colour like the surfaces around them.
namespace
{
const char* const s_outlineVertexSource = R"GLSL(
#version 120
uniform vec2 uPixelsToClip;   // 2 / viewport size
uniform float uThickness;     // outline width in pixels

void main()
{
    vec4 clip = ftransform();
    vec3 eyeNormal = gl_NormalMatrix * gl_Normal;
    vec2 direction = (gl_ProjectionMatrix * vec4(eyeNormal, 0.0)).xy;
    float length2 = dot(direction, direction);
    if (length2 > 1e-8)
        clip.xy += direction * inversesqrt(length2) * uThickness * uPixelsToClip * clip.w;
    gl_FogFragCoord = abs((gl_ModelViewMatrix * gl_Vertex).z);
    gl_Position = clip;
}
)GLSL";

const char* const s_outlineFragmentSource = R"GLSL(
#version 120
uniform vec3 uColour;
uniform int uFog;

void main()
{
    vec3 colour = uColour;
    if (uFog != 0)
    {
        float visibility = clamp((gl_Fog.end - gl_FogFragCoord) * gl_Fog.scale, 0.0, 1.0);
        colour = mix(gl_Fog.color.rgb, colour, visibility);
    }
    gl_FragColor = vec4(colour, 1.0);
}
)GLSL";

struct OutlineProgram
{
    bool tried = false;
    GLuint id = 0;
    GLint pixelsToClip = -1, thickness = -1, colour = -1, fog = -1;
};

OutlineProgram s_outline;
GLint s_savedCullFace = GL_FRONT;
bool s_savedCullEnabled = true;
bool s_savedOffsetEnabled = false;
GLfloat s_savedOffsetFactor = 0.0f, s_savedOffsetUnits = 0.0f;
GLint s_savedProgram = 0;

bool& OutlineState()
{
    static bool enabled = [] {
        const char* setting = SDL_getenv("SRR2_OUTLINES");
        return setting == NULL || SDL_strcmp(setting, "0") != 0;
    }();
    return enabled;
}

const OutlineProgram& GetOutlineProgram()
{
    if (s_outline.tried)
        return s_outline;
    s_outline.tried = true;

    if (glCreateShader == NULL)
        return s_outline;

    GLuint vertex = CompileStage(GL_VERTEX_SHADER, &s_outlineVertexSource, 1);
    GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, &s_outlineFragmentSource, 1);
    if (vertex == 0 || fragment == 0)
        return s_outline;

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
        SDL_Log("Outlines: program failed to link: %s", log);
        glDeleteProgram(program);
        return s_outline;
    }

    s_outline.id = program;
    s_outline.pixelsToClip = glGetUniformLocation(program, "uPixelsToClip");
    s_outline.thickness = glGetUniformLocation(program, "uThickness");
    s_outline.colour = glGetUniformLocation(program, "uColour");
    s_outline.fog = glGetUniformLocation(program, "uFog");
    return s_outline;
}
}

bool pglOutlinesEnabled()
{
    return OutlineState() && pglModernRendering();
}

void pglToggleOutlines()
{
    OutlineState() = !OutlineState();
    SDL_Log("Outlines: %s", OutlineState() ? "on" : "off");
}

bool pglBeginOutline()
{
    if (!pglOutlinesEnabled())
        return false;

    const OutlineProgram& program = GetOutlineProgram();
    if (program.id == 0)
        return false;

    GLint viewport[4] = { 0, 0, 1, 1 };
    glGetIntegerv(GL_VIEWPORT, viewport);
    if (viewport[2] <= 0 || viewport[3] <= 0)
        return false;

    s_savedCullEnabled = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    glGetIntegerv(GL_CULL_FACE_MODE, &s_savedCullFace);
    glGetIntegerv(GL_CURRENT_PROGRAM, &s_savedProgram);
    s_savedOffsetEnabled = glIsEnabled(GL_POLYGON_OFFSET_FILL) == GL_TRUE;
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &s_savedOffsetFactor);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &s_savedOffsetUnits);

    // About 1.5 pixels at 1080 lines, scaled with the resolution.
    const float thickness = 1.5f * viewport[3] / 1080.0f;

    glUseProgram(program.id);
    glUniform2f(program.pixelsToClip, 2.0f / viewport[2], 2.0f / viewport[3]);
    glUniform1f(program.thickness, thickness < 1.0f ? 1.0f : thickness);
    glUniform3f(program.colour, 0.08f, 0.07f, 0.09f);
    glUniform1i(program.fog, glIsEnabled(GL_FOG) ? 1 : 0);

    // The hull sits slightly behind the mesh in depth, so wherever it
    // overlaps the real surface it loses the depth test and only the rim
    // that sticks out past the silhouette shows.
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 8.0f);

    // Keep the faces that point away from the camera: the opposite of what
    // the mesh culls. Characters are drawn with culling off; their usual
    // winding culls GL_FRONT. A few parts are mirrored and wound the other
    // way, so their hull keeps the camera-facing faces instead; the depth
    // offset hides those behind the mesh, leaving just the rim.
    const GLenum visibleCull = s_savedCullEnabled ? s_savedCullFace : GL_FRONT;
    glEnable(GL_CULL_FACE);
    glCullFace(visibleCull == GL_FRONT ? GL_BACK : GL_FRONT);
    return true;
}

void pglEndOutline()
{
    glCullFace(s_savedCullFace);
    if (!s_savedCullEnabled)
        glDisable(GL_CULL_FACE);
    glPolygonOffset(s_savedOffsetFactor, s_savedOffsetUnits);
    if (!s_savedOffsetEnabled)
        glDisable(GL_POLYGON_OFFSET_FILL);
    glUseProgram(s_savedProgram);
}

float pglMaxAnisotropy()
{
    if (!pglModernRendering())
        return 0.0f;

    static const float maxAnisotropy = [] {
        if (!SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic") &&
            !SDL_GL_ExtensionSupported("GL_ARB_texture_filter_anisotropic"))
            return 0.0f;
        float value = 0.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &value);
        return value > 16.0f ? 16.0f : value;
    }();
    return maxAnisotropy;
}

//=============================================================================
// Screen effects
//=============================================================================
// Once the 3D world is drawn, the multisampled back buffer is resolved into a
// texture with mipmaps and drawn back over the screen through one shader:
//
//  - contrast-adaptive sharpening, which restores detail the 2003-era
//    textures lose when magnified, without halos at strong edges;
//  - a soft glow around bright areas, taken from the blurrier mipmap levels;
//  - vibrance, which lifts dull colours more than already vivid ones, and a
//    slight S-curve for contrast;
//  - a light vignette that draws the eye to the middle of the screen.
//
// The interface is drawn afterwards, so text and menus stay as they were.
namespace
{
const char* const s_postVertexSource = R"GLSL(
#version 120
varying vec2 vUV;

void main()
{
    vUV = gl_Vertex.xy * 0.5 + 0.5;
    gl_Position = vec4(gl_Vertex.xy, 0.0, 1.0);
}
)GLSL";

// Ambient occlusion, drawn at half resolution from the depth buffer: corners,
// creases and the ground under things get darker the more nearby surfaces
// hide them (after McGuire et al., "Scalable Ambient Obscurance", 2012).
// Writes the occlusion (1 = open) and the eye-space depth over the far plane.
const char* const s_aoFragmentSource = R"GLSL(
#version 120
uniform sampler2D uDepth;
uniform vec4 uLens;       // near, far, tan(half fov x), tan(half fov y)
uniform vec2 uDepthTexel; // 1 / full screen size
varying vec2 vUV;

const int kSamples = 12;
const float kRadius = 0.7;    // metres
const float kIntensity = 0.8;

float EyeDepth(vec2 uv)
{
    float z = texture2D(uDepth, uv).r * 2.0 - 1.0;
    return 2.0 * uLens.x * uLens.y / (uLens.y + uLens.x - z * (uLens.y - uLens.x));
}

vec3 EyePosition(vec2 uv)
{
    float depth = EyeDepth(uv);
    return vec3((uv * 2.0 - 1.0) * uLens.zw * depth, depth);
}

void main()
{
    if (texture2D(uDepth, vUV).r >= 0.99999)
    {
        gl_FragColor = vec4(1.0, 1.0, 0.0, 1.0);
        return;
    }
    vec3 position = EyePosition(vUV);

    // Surface direction from the neighbours on whichever side is closer in
    // depth, so edges of objects do not get a normal half way to the background.
    vec2 stepX = vec2(uDepthTexel.x * 2.0, 0.0);
    vec2 stepY = vec2(0.0, uDepthTexel.y * 2.0);
    vec3 right = EyePosition(vUV + stepX) - position;
    vec3 left = position - EyePosition(vUV - stepX);
    vec3 up = EyePosition(vUV + stepY) - position;
    vec3 down = position - EyePosition(vUV - stepY);
    vec3 dx = abs(right.z) < abs(left.z) ? right : left;
    vec3 dy = abs(up.z) < abs(down.z) ? up : down;
    vec3 normal = normalize(cross(dx, dy));
    if (dot(normal, position) > 0.0)
        normal = -normal;

    // Sample a disc a fixed size in the world, turned by one of 16 angles in
    // a 4x4 pattern; the 4x4 blur in the final pass averages them all.
    vec2 discRadius = min(vec2(kRadius) / (2.0 * uLens.zw * position.z), vec2(0.08));
    vec2 cell = mod(floor(gl_FragCoord.xy), 4.0);
    float turn = 6.2831853 * (mod(cell.x * 5.0 + cell.y * 3.0, 4.0) * 4.0 + cell.y) / 16.0;
    // Farther surfaces need more bias: their reconstructed normals are rougher.
    float bias = 0.02 + 0.006 * position.z;
    float sum = 0.0;
    for (int i = 0; i < kSamples; ++i)
    {
        float t = (float(i) + 0.5) / float(kSamples);
        float angle = float(i) * 2.3999632 + turn;
        vec3 v = EyePosition(vUV + vec2(cos(angle), sin(angle)) * discRadius * sqrt(t)) - position;
        float vv = dot(v, v);
        float f = max(kRadius * kRadius - vv, 0.0);
        sum += f * f * f * max((dot(v, normal) - bias) / (0.01 + vv), 0.0);
    }
    float r2 = kRadius * kRadius;
    float occlusion = max(0.0, 1.0 - sum * kIntensity * 5.0 / (r2 * r2 * r2 * float(kSamples)));
    gl_FragColor = vec4(occlusion, position.z / uLens.y, 0.0, 1.0);
}
)GLSL";

const char* const s_postFragmentSource = R"GLSL(
#version 120
uniform sampler2D uScene;
uniform sampler2D uOcclusion;
uniform sampler2D uDepth;
uniform vec4 uLens;         // as for the occlusion pass
uniform vec2 uTexel;        // 1 / screen size
uniform vec2 uOcclusionTexel;
uniform float uOcclusionStrength; // 0 turns it off; below 0 shows it alone
uniform float uSplitX;      // fragments left of this x are left untouched
varying vec2 vUV;

const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);

vec3 Fetch(vec2 offset)
{
    return texture2D(uScene, vUV + offset * uTexel).rgb;
}

// Averages the half resolution occlusion over 4x4 texels, leaving out texels
// at a different depth, so it stays inside the object it belongs to.
float Occlusion()
{
    float depth = texture2D(uDepth, vUV).r;
    if (depth >= 0.99999)
        return 1.0;
    float z = depth * 2.0 - 1.0;
    float eyeDepth = 2.0 * uLens.x * uLens.y / (uLens.y + uLens.x - z * (uLens.y - uLens.x)) / uLens.y;
    float total = 0.0;
    float weights = 0.0;
    for (int y = 0; y < 4; ++y)
    {
        for (int x = 0; x < 4; ++x)
        {
            vec2 sample = texture2D(uOcclusion, vUV + (vec2(x, y) - 1.5) * uOcclusionTexel).rg;
            float weight = max(0.0, 1.0 - abs(sample.g - eyeDepth) * 40.0 / max(eyeDepth, 1e-4));
            total += sample.r * weight;
            weights += weight;
        }
    }
    return weights > 0.0 ? total / weights : 1.0;
}

void main()
{
    vec3 centre = Fetch(vec2(0.0));
    if (gl_FragCoord.x < uSplitX)
    {
        gl_FragColor = vec4(centre, 1.0);
        return;
    }
    if (uOcclusionStrength < 0.0)
    {
        gl_FragColor = vec4(vec3(Occlusion()), 1.0);
        return;
    }

    // Contrast-adaptive sharpening: the neighbours' range sets how much to
    // sharpen, so flat areas gain detail and hard edges do not ring.
    vec3 north = Fetch(vec2(0.0, 1.0));
    vec3 south = Fetch(vec2(0.0, -1.0));
    vec3 east = Fetch(vec2(1.0, 0.0));
    vec3 west = Fetch(vec2(-1.0, 0.0));
    vec3 lowest = min(centre, min(min(north, south), min(east, west)));
    vec3 highest = max(centre, max(max(north, south), max(east, west)));
    vec3 amount = sqrt(clamp(min(lowest, 1.0 - highest) / max(highest, vec3(1e-4)), 0.0, 1.0));
    vec3 weight = amount * -0.14;
    vec3 colour = clamp((centre + (north + south + east + west) * weight) / (1.0 + 4.0 * weight), 0.0, 1.0);

    if (uOcclusionStrength > 0.0)
        colour *= mix(1.0, Occlusion(), uOcclusionStrength);

    // Glow: blurred copies of the frame from three mipmap levels, keeping
    // only what is bright.
    vec3 blurred = texture2D(uScene, vUV, 3.0).rgb * 0.30 +
                   texture2D(uScene, vUV, 4.5).rgb * 0.40 +
                   texture2D(uScene, vUV, 6.0).rgb * 0.30;
    float glow = smoothstep(0.62, 1.0, dot(blurred, kLuma));
    colour += blurred * glow * 0.22;

    // Vibrance and a gentle S-curve.
    float luma = dot(colour, kLuma);
    float saturation = max(colour.r, max(colour.g, colour.b)) - min(colour.r, min(colour.g, colour.b));
    colour = mix(vec3(luma), colour, 1.0 + 0.28 * (1.0 - saturation));
    colour = clamp(colour, 0.0, 1.0);
    colour = mix(colour, colour * colour * (3.0 - 2.0 * colour), 0.18);

    // Vignette, about 12% darker in the corners.
    vec2 fromCentre = vUV - 0.5;
    colour *= 1.0 - dot(fromCentre, fromCentre) * 0.24;

    gl_FragColor = vec4(colour, 1.0);
}
)GLSL";

struct PostProgram
{
    bool tried = false;
    GLuint id = 0;
    GLint texel = -1, splitX = -1;
    GLint lens = -1, occlusionTexel = -1, occlusionStrength = -1;
};

struct AOProgram
{
    bool tried = false;
    GLuint id = 0;
    GLint lens = -1, depthTexel = -1;
};

struct PostTarget
{
    GLuint framebuffer = 0, texture = 0;
    GLenum format = GL_RGBA8;
    int width = 0, height = 0;
    bool failed = false;
};

// The depth buffer copied out of the (multisampled) back buffer, and the
// half resolution occlusion drawn from it.
struct AOTarget
{
    GLuint depthFramebuffer = 0, depthTexture = 0;
    GLuint framebuffer = 0, texture = 0;
    int width = 0, height = 0;
    bool failed = false;
};

// The lens of the last full screen perspective camera this frame.
struct SceneLens
{
    float nearPlane = 0.0f, farPlane = 0.0f, tanX = 0.0f, tanY = 0.0f;
    bool valid = false;
};

PostProgram s_post;
PostTarget s_postTarget;
AOProgram s_ao;
AOTarget s_aoTarget;
SceneLens s_lens;

float& OcclusionStrengthState()
{
    static float strength = [] {
        const char* setting = SDL_getenv("SRR2_AO");
        if (setting == NULL || *setting == '\0')
            return 0.85f;
        if (SDL_strcmp(setting, "0") == 0 || SDL_strcasecmp(setting, "off") == 0)
            return 0.0f;
        if (SDL_strcasecmp(setting, "on") == 0)
            return 0.85f;
        if (SDL_strcasecmp(setting, "debug") == 0)
            return -1.0f;
        const float value = static_cast<float>(SDL_atof(setting));
        return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    }();
    return strength;
}

GLuint LinkProgram(const char* const* vertexSource, const char* const* fragmentSource, const char* what)
{
    GLuint vertex = CompileStage(GL_VERTEX_SHADER, vertexSource, 1);
    GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, fragmentSource, 1);
    if (vertex == 0 || fragment == 0)
        return 0;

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
        SDL_Log("%s: program failed to link: %s", what, log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

const AOProgram& GetAOProgram()
{
    if (s_ao.tried)
        return s_ao;
    s_ao.tried = true;

    GLuint program = LinkProgram(&s_postVertexSource, &s_aoFragmentSource, "Ambient occlusion");
    if (program == 0)
        return s_ao;

    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "uDepth"), 0);
    glUseProgram(previous);

    s_ao.id = program;
    s_ao.lens = glGetUniformLocation(program, "uLens");
    s_ao.depthTexel = glGetUniformLocation(program, "uDepthTexel");
    SDL_Log("Ambient occlusion: enabled (strength %.2f)", OcclusionStrengthState());
    return s_ao;
}

void ReleaseAOTarget()
{
    if (s_aoTarget.depthFramebuffer)
        glDeleteFramebuffers(1, &s_aoTarget.depthFramebuffer);
    if (s_aoTarget.framebuffer)
        glDeleteFramebuffers(1, &s_aoTarget.framebuffer);
    if (s_aoTarget.depthTexture)
        glDeleteTextures(1, &s_aoTarget.depthTexture);
    if (s_aoTarget.texture)
        glDeleteTextures(1, &s_aoTarget.texture);
    s_aoTarget.depthFramebuffer = s_aoTarget.framebuffer = 0;
    s_aoTarget.depthTexture = s_aoTarget.texture = 0;
    s_aoTarget.width = s_aoTarget.height = 0;
}

void SetPlainTextureParameters(GLint filter)
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

bool PrepareAOTarget(int width, int height)
{
    if (s_aoTarget.depthTexture && s_aoTarget.width == width && s_aoTarget.height == height)
        return true;
    ReleaseAOTarget();

    // Same format as the back buffer's depth (24 bit depth, 8 bit stencil),
    // which lets the driver copy it without converting.
    glGenTextures(1, &s_aoTarget.depthTexture);
    glBindTexture(GL_TEXTURE_2D, s_aoTarget.depthTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0,
                 GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
    SetPlainTextureParameters(GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);

    glGenFramebuffers(1, &s_aoTarget.depthFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, s_aoTarget.depthFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_aoTarget.depthTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    const int halfWidth = (width + 1) / 2;
    const int halfHeight = (height + 1) / 2;
    glGenTextures(1, &s_aoTarget.texture);
    glBindTexture(GL_TEXTURE_2D, s_aoTarget.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, halfWidth, halfHeight, 0, GL_RG, GL_FLOAT, NULL);
    SetPlainTextureParameters(GL_NEAREST);

    glGenFramebuffers(1, &s_aoTarget.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, s_aoTarget.framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_aoTarget.texture, 0);
    if (status == GL_FRAMEBUFFER_COMPLETE)
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        SDL_Log("Ambient occlusion: framebuffer incomplete (0x%x); turning it off", status);
        ReleaseAOTarget();
        return false;
    }
    s_aoTarget.width = width;
    s_aoTarget.height = height;
    return true;
}

// Copies the depth buffer and draws the half resolution occlusion. Leaves
// the depth texture on unit 2 and the occlusion on unit 1 for the final pass.
// Called with the attributes and the program already saved by the caller.
bool DrawOcclusion(int width, int height)
{
    if (s_aoTarget.failed || OcclusionStrengthState() == 0.0f || !s_lens.valid)
        return false;
    const AOProgram& program = GetAOProgram();
    if (program.id == 0 || !PrepareAOTarget(width, height))
    {
        s_aoTarget.failed = true;
        return false;
    }

    while (glGetError() != GL_NO_ERROR)
    {
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_aoTarget.depthFramebuffer);
    glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    if (glGetError() != GL_NO_ERROR)
    {
        SDL_Log("Ambient occlusion: could not copy the depth buffer; turning it off");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        s_aoTarget.failed = true;
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, s_aoTarget.framebuffer);
    glViewport(0, 0, (width + 1) / 2, (height + 1) / 2);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_aoTarget.depthTexture);
    glUseProgram(program.id);
    glUniform4f(program.lens, s_lens.nearPlane, s_lens.farPlane, s_lens.tanX, s_lens.tanY);
    glUniform2f(program.depthTexel, 1.0f / width, 1.0f / height);
    glBegin(GL_TRIANGLE_STRIP);
    glVertex2f(-1.0f, -1.0f);
    glVertex2f(1.0f, -1.0f);
    glVertex2f(-1.0f, 1.0f);
    glVertex2f(1.0f, 1.0f);
    glEnd();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_aoTarget.texture);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, s_aoTarget.depthTexture);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

// 0 off, 1 on, 2 split screen (untouched on the left half).
int& PostModeState()
{
    static int mode = [] {
        const char* setting = SDL_getenv("SRR2_POST");
        if (setting == NULL)
            return 1;
        if (SDL_strcmp(setting, "0") == 0 || SDL_strcasecmp(setting, "off") == 0)
            return 0;
        if (SDL_strcasecmp(setting, "split") == 0)
            return 2;
        return 1;
    }();
    return mode;
}

const PostProgram& GetPostProgram()
{
    if (s_post.tried)
        return s_post;
    s_post.tried = true;

    if (glCreateShader == NULL)
        return s_post;

    GLuint program = LinkProgram(&s_postVertexSource, &s_postFragmentSource, "Screen effects");
    if (program == 0)
        return s_post;

    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "uScene"), 0);
    glUniform1i(glGetUniformLocation(program, "uOcclusion"), 1);
    glUniform1i(glGetUniformLocation(program, "uDepth"), 2);
    glUseProgram(previous);

    s_post.id = program;
    s_post.texel = glGetUniformLocation(program, "uTexel");
    s_post.splitX = glGetUniformLocation(program, "uSplitX");
    s_post.lens = glGetUniformLocation(program, "uLens");
    s_post.occlusionTexel = glGetUniformLocation(program, "uOcclusionTexel");
    s_post.occlusionStrength = glGetUniformLocation(program, "uOcclusionStrength");
    SDL_Log("Screen effects: enabled");
    return s_post;
}

void ReleasePostTarget()
{
    if (s_postTarget.framebuffer)
        glDeleteFramebuffers(1, &s_postTarget.framebuffer);
    if (s_postTarget.texture)
        glDeleteTextures(1, &s_postTarget.texture);
    s_postTarget.framebuffer = 0;
    s_postTarget.texture = 0;
    s_postTarget.width = s_postTarget.height = 0;
}

// Sizes the resolve texture to the screen. Called with the texture unit and
// framebuffer bindings already saved by the caller.
bool PreparePostTarget(int width, int height)
{
    if (s_postTarget.texture && s_postTarget.width == width && s_postTarget.height == height)
        return true;

    ReleasePostTarget();

    glGenTextures(1, &s_postTarget.texture);
    glBindTexture(GL_TEXTURE_2D, s_postTarget.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, s_postTarget.format, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenerateMipmap(GL_TEXTURE_2D);

    glGenFramebuffers(1, &s_postTarget.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, s_postTarget.framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_postTarget.texture, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        SDL_Log("Screen effects: framebuffer incomplete (0x%x); turning them off", status);
        ReleasePostTarget();
        return false;
    }

    s_postTarget.width = width;
    s_postTarget.height = height;
    return true;
}

// Copies the back buffer into the resolve texture, resolving multisampling.
// Some drivers only resolve between identical formats, so if RGBA8 is
// refused the texture is remade as RGB8 and tried once more.
bool ResolveBackBuffer(int width, int height)
{
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (!PreparePostTarget(width, height))
            return false;

        while (glGetError() != GL_NO_ERROR)
        {
        }

        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_postTarget.framebuffer);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        if (glGetError() == GL_NO_ERROR)
            return true;

        if (s_postTarget.format == GL_RGB8)
            break;
        s_postTarget.format = GL_RGB8;
        ReleasePostTarget();
    }

    SDL_Log("Screen effects: could not copy the frame; turning them off");
    return false;
}
}

void pglTogglePostProcessing()
{
    int& mode = PostModeState();
    mode = (mode + 1) % 3;
    static const char* const names[] = { "off", "on", "split (untouched on the left)" };
    SDL_Log("Screen effects: %s", names[mode]);
}

void pglPostProcessScene(int width, int height)
{
    if (!pglModernRendering() || PostModeState() == 0 || s_postTarget.failed)
        return;
    if (width <= 0 || height <= 0)
        return;
    if (glBlitFramebuffer == NULL || glGenFramebuffers == NULL || glGenerateMipmap == NULL)
    {
        SDL_Log("Screen effects: framebuffer objects not available; turning them off");
        s_postTarget.failed = true;
        return;
    }

    const PostProgram& program = GetPostProgram();
    if (program.id == 0)
    {
        s_postTarget.failed = true;
        return;
    }

    GLint savedProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &savedProgram);
    glPushAttrib(GL_ALL_ATTRIB_BITS);

    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_SCISSOR_TEST);

    if (!ResolveBackBuffer(width, height))
    {
        s_postTarget.failed = true;
        glPopAttrib();
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_FOG);
    glDisable(GL_LIGHTING);
    glDisable(GL_POLYGON_OFFSET_FILL);
    const bool occlusion = DrawOcclusion(width, height);
    s_lens.valid = false;

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_postTarget.texture);
    glGenerateMipmap(GL_TEXTURE_2D);

    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_FOG);
    glDisable(GL_LIGHTING);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    glUseProgram(program.id);
    glUniform2f(program.texel, 1.0f / width, 1.0f / height);
    glUniform1f(program.splitX, PostModeState() == 2 ? width * 0.5f : -1.0f);
    glUniform1f(program.occlusionStrength, occlusion ? OcclusionStrengthState() : 0.0f);
    glUniform4f(program.lens, s_lens.nearPlane, s_lens.farPlane, s_lens.tanX, s_lens.tanY);
    glUniform2f(program.occlusionTexel, 1.0f / ((width + 1) / 2), 1.0f / ((height + 1) / 2));

    glBegin(GL_TRIANGLE_STRIP);
    glVertex2f(-1.0f, -1.0f);
    glVertex2f(1.0f, -1.0f);
    glVertex2f(-1.0f, 1.0f);
    glVertex2f(1.0f, 1.0f);
    glEnd();

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(savedProgram);
    glPopAttrib();
}

void pglSetSceneLens(float nearPlane, float farPlane, float tanHalfX, float tanHalfY)
{
    s_lens.nearPlane = nearPlane;
    s_lens.farPlane = farPlane;
    s_lens.tanX = tanHalfX;
    s_lens.tanY = tanHalfY;
    s_lens.valid = nearPlane > 0.0f && farPlane > nearPlane && tanHalfX > 0.0f && tanHalfY > 0.0f;
}

pglGraphicsSettings pglGetGraphicsSettings()
{
    pglGraphicsSettings settings;
    settings.modern = ModernState();
    settings.outlines = OutlineState();
    settings.cel = CelState();
    settings.screenEffects = PostModeState() != 0;
    settings.shadows = pglShadowsEnabled();
    settings.occlusion = OcclusionStrengthState() < 0.0f ? 1.0f : OcclusionStrengthState();
    return settings;
}

void pglSetGraphicsSettings(const pglGraphicsSettings& settings)
{
    ModernState() = settings.modern;
    OutlineState() = settings.outlines;
    CelState() = settings.cel;
    // Keep split screen comparisons if they are already on.
    if (!settings.screenEffects)
        PostModeState() = 0;
    else if (PostModeState() == 0)
        PostModeState() = 1;
    pglSetShadowsEnabled(settings.shadows);
    OcclusionStrengthState() = settings.occlusion < 0.0f ? 0.0f : (settings.occlusion > 1.0f ? 1.0f : settings.occlusion);
    SDL_Log("Graphics: renderer %s, outlines %s, cel %s, screen effects %s, shadows %s, occlusion %.2f",
            settings.modern ? "modern" : "classic", settings.outlines ? "on" : "off", settings.cel ? "on" : "off",
            settings.screenEffects ? "on" : "off", settings.shadows ? "on" : "off", OcclusionStrengthState());
}

//-----------------------------------------------------------------------------
// Movie upscaling
//-----------------------------------------------------------------------------
// The game's movies are 640x480 and were stretched to the screen with
// bilinear filtering, which blurs their outlines. Movie frames are instead
// drawn with Catmull-Rom (bicubic) filtering, which keeps edges crisp, using
// nine bilinear taps (after Jorge Jimenez's optimisation). Samples are kept
// inside the part of the texture the frame fills.
namespace
{
const char* const s_videoVertexSource = R"GLSL(
#version 120
varying vec2 vUV;

void main()
{
    vUV = gl_MultiTexCoord0.xy;
    gl_Position = ftransform();
}
)GLSL";

const char* const s_videoFragmentSource = R"GLSL(
#version 120
uniform sampler2D uTexture;
uniform vec2 uTextureSize;
uniform vec4 uFrameUV;     // min u, min v, max u, max v of texel centres in the frame
varying vec2 vUV;

vec3 Fetch(vec2 uv)
{
    return texture2D(uTexture, clamp(uv, uFrameUV.xy, uFrameUV.zw)).rgb;
}

void main()
{
    vec2 position = vUV * uTextureSize;
    vec2 centre1 = floor(position - 0.5) + 0.5;
    vec2 f = position - centre1;

    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;

    vec2 uv0 = (centre1 - 1.0) / uTextureSize;
    vec2 uv12 = (centre1 + w2 / w12) / uTextureSize;
    vec2 uv3 = (centre1 + 2.0) / uTextureSize;

    vec3 colour = Fetch(vec2(uv0.x, uv0.y)) * w0.x * w0.y +
                  Fetch(vec2(uv12.x, uv0.y)) * w12.x * w0.y +
                  Fetch(vec2(uv3.x, uv0.y)) * w3.x * w0.y +
                  Fetch(vec2(uv0.x, uv12.y)) * w0.x * w12.y +
                  Fetch(vec2(uv12.x, uv12.y)) * w12.x * w12.y +
                  Fetch(vec2(uv3.x, uv12.y)) * w3.x * w12.y +
                  Fetch(vec2(uv0.x, uv3.y)) * w0.x * w3.y +
                  Fetch(vec2(uv12.x, uv3.y)) * w12.x * w3.y +
                  Fetch(vec2(uv3.x, uv3.y)) * w3.x * w3.y;
    gl_FragColor = vec4(clamp(colour, 0.0, 1.0), 1.0);
}
)GLSL";

struct VideoProgram
{
    bool tried = false;
    GLuint id = 0;
    GLint textureSize = -1, frameUV = -1;
};

VideoProgram s_video;

bool VideoUpscalingEnabled()
{
    static const bool enabled = [] {
        const char* setting = SDL_getenv("SRR2_MOVIE_FILTER");
        return setting == NULL || (SDL_strcmp(setting, "0") != 0 && SDL_strcasecmp(setting, "bilinear") != 0);
    }();
    return enabled;
}

const VideoProgram& GetVideoProgram()
{
    if (s_video.tried)
        return s_video;
    s_video.tried = true;
    if (glCreateShader == NULL)
        return s_video;

    GLuint program = LinkProgram(&s_videoVertexSource, &s_videoFragmentSource, "Movie upscaling");
    if (program == 0)
        return s_video;

    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "uTexture"), 0);
    glUseProgram(previous);

    s_video.id = program;
    s_video.textureSize = glGetUniformLocation(program, "uTextureSize");
    s_video.frameUV = glGetUniformLocation(program, "uFrameUV");
    SDL_Log("Movie upscaling: bicubic");
    return s_video;
}
}

bool pglBeginVideoUpscale(int textureWidth, int textureHeight, float minU, float minV, float maxU, float maxV)
{
    if (!VideoUpscalingEnabled() || textureWidth <= 0 || textureHeight <= 0)
        return false;
    const VideoProgram& program = GetVideoProgram();
    if (program.id == 0)
        return false;

    // Keep samples half a texel inside the frame.
    const float halfU = 0.5f / textureWidth;
    const float halfV = 0.5f / textureHeight;
    glUseProgram(program.id);
    glUniform2f(program.textureSize, static_cast<float>(textureWidth), static_cast<float>(textureHeight));
    glUniform4f(program.frameUV, minU + halfU, minV + halfV, maxU - halfU, maxV - halfV);
    s_videoProgramActive = true;
    return true;
}

void pglEndVideoUpscale()
{
    if (!s_videoProgramActive)
        return;
    s_videoProgramActive = false;
    glUseProgram(0);
    s_programBound = false;
}
