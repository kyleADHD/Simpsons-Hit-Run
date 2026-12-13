//=============================================================================
// File:        settingsfile.cpp
//
// Description: See settingsfile.h.
//
//              This runs before the game's memory system is set up, so it
//              uses fixed buffers and the C runtime only: nothing here
//              allocates with new.
//=============================================================================

#include <main/settingsfile.h>

#include <SDL2/SDL.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace
{
const char* const kFileName = "srr2.ini";

// The settings the port reads, in the order the template lists them.
struct Setting
{
    const char* name;      // without the SRR2_ prefix
    const char* example;   // the value shown in the template
    const char* help;
};

const Setting kSettings[] =
{
    // Display and timing
    { "FPS_LIMIT",          "144",     "Frame rate cap, 10 to 1000. Unset means no cap." },
    { "MSAA",               "4",       "Anti-aliasing samples: 0, 2, 4 (default) or 8." },
    { "FONT_UPSCALE",       "2",       "Font sharpening: 1 (original), 2 or 4. Unset picks by resolution." },
    { "FRAME_REPORT",       "frames.csv", "Write per-frame work times to this CSV file." },
    { "LOG_FILE",           "srr2.log", "Also append the game's log to this file." },

    // Input
    { "GAMEPAD_BACKEND",    "dinput",  "dinput reads gamepads through DirectInput instead of SDL." },
    { "PROMPTS",            "gamepad", "gamepad or keyboard fixes the on-screen prompt style." },

    // Renderer
    { "RENDERER",           "classic", "classic uses the original fixed-function renderer (F11)." },
    { "OUTLINES",           "0",       "0 turns off cartoon outlines (F10)." },
    { "CEL",                "0",       "0 turns off cel shading (F9)." },
    { "LIGHTING",           "vertex",  "vertex, split or classicsplit lighting modes (F8)." },
    { "POST",               "0",       "0 turns off screen effects; split compares them (F7)." },
    { "AO",                 "0.85",    "Ambient occlusion strength from 0 (off) to 1; debug shows it alone." },
    { "ALPHA_COVERAGE",     "0",       "0 keeps hard edges on leaves, fences and other cut-outs." },
    { "MOVIE_FILTER",       "0",       "0 stretches movies with plain bilinear filtering." },
    { "RIM",                "0",       "Rim light on characters and cars, 0 (off) to 2. Default 0.35." },
    { "SHADOWS",            "0",       "0 turns off real-time shadows; debug shows the shadow map area (F6)." },
    { "SHADOW_SUN",         "1,-0.8,0", "Sun direction for shadows (the way sunlight travels)." },
    { "COIN_MAGNET",        "1",       "On-foot coin pick-up range, 1 (original) to 3. Default 1.9." },
    { "DRAW_DISTANCE",      "1.5",     "Draw distance scale, 0.5 to 4. 1 is the original game." },
    { "WIDESCREEN_FOV",     "0",       "0 keeps the original cropped widescreen framing." },
    { "FOV",                "1.0",     "Field of view scale, 0.5 to 2." },
    { "LEAN",               "0",       "0 turns off characters leaning into turns." },

    // Textures
    { "TEXTURE_PACK",       "texturepack", "Folder of replacement textures (see README)." },
    { "TEXTURE_DUMP",       "1",       "1 saves every texture the game loads to texturedump\\." },
    { "TEXTURE_UPSCALE",    "2",       "2 smooths small world textures to twice their size." },
};

struct Result
{
    bool found = false;
    bool created = false;
    int applied = 0;
    int overridden = 0;
    char unknown[256] = "";
    char path[1024] = "";
};

Result s_result;

const Setting* FindSetting(const char* name)
{
    for (const Setting& setting : kSettings)
    {
        if (SDL_strcasecmp(setting.name, name) == 0)
            return &setting;
    }
    return NULL;
}

char* Trim(char* text)
{
    while (*text && isspace(static_cast<unsigned char>(*text)))
        ++text;
    char* end = text + strlen(text);
    while (end > text && isspace(static_cast<unsigned char>(end[-1])))
        --end;
    *end = '\0';
    return text;
}

void WriteTemplate(const char* path)
{
    FILE* file = NULL;
    if (fopen_s(&file, path, "w") != 0 || file == NULL)
        return;

    fputs("; SRR2 settings for the Windows port.\n"
          ";\n"
          "; Remove the ; in front of a line to use it. Each line is name = value.\n"
          "; The same settings can be given as environment variables (SRR2_SHADOWS\n"
          "; and so on), which win over this file. The game's own options stay in\n"
          "; simpsons.ini. README.md describes every setting in full.\n", file);

    for (const Setting& setting : kSettings)
        fprintf(file, "\n; %s\n; %s = %s\n", setting.help, setting.name, setting.example);

    fclose(file);
    s_result.created = true;
}

void AppendUnknown(const char* name)
{
    if (strlen(s_result.unknown) + strlen(name) + 3 >= sizeof(s_result.unknown))
        return;
    if (s_result.unknown[0])
        strcat_s(s_result.unknown, ", ");
    strcat_s(s_result.unknown, name);
}
}

void LoadSettingsFile()
{
    // Next to the game, wherever it was started from.
    char* basePath = SDL_GetBasePath();
    SDL_snprintf(s_result.path, sizeof(s_result.path), "%s%s", basePath ? basePath : "", kFileName);
    SDL_free(basePath);

    FILE* file = NULL;
    if (fopen_s(&file, s_result.path, "r") != 0 || file == NULL)
    {
        WriteTemplate(s_result.path);
        return;
    }
    s_result.found = true;

    char line[1024];
    while (fgets(line, sizeof(line), file))
    {
        // Comments start with ; or #, and [sections] are allowed but ignored.
        char* text = Trim(line);
        if (*text == '\0' || *text == ';' || *text == '#' || *text == '[')
            continue;

        char* equals = strchr(text, '=');
        if (equals == NULL)
            continue;
        *equals = '\0';
        char* name = Trim(text);
        char* value = Trim(equals + 1);

        // A comment after the value.
        if (char* comment = strpbrk(value, ";#"))
        {
            *comment = '\0';
            value = Trim(value);
        }

        if (SDL_strncasecmp(name, "SRR2_", 5) == 0)
            name += 5;
        const Setting* setting = FindSetting(name);
        if (setting == NULL)
        {
            AppendUnknown(name);
            continue;
        }

        char variable[64];
        SDL_snprintf(variable, sizeof(variable), "SRR2_%s", setting->name);

        // The environment wins, so a launch can still override the file.
        size_t existingLength = 0;
        if (getenv_s(&existingLength, NULL, 0, variable) == 0 && existingLength > 0)
        {
            ++s_result.overridden;
            continue;
        }

        // _putenv_s updates both the C runtime's copy of the environment and
        // the process's, so getenv and SDL_getenv both see it.
        if (*value && _putenv_s(variable, value) == 0)
            ++s_result.applied;
    }
    fclose(file);
}

namespace
{
// Whether a line sets the given setting, as "name = value" or, when
// commented is true, as the template's "; name = value".
bool LineSets(const char* line, const char* name, bool commented)
{
    while (*line == ' ' || *line == '\t')
        ++line;
    if (commented)
    {
        if (*line != ';' && *line != '#')
            return false;
        ++line;
        while (*line == ' ' || *line == '\t')
            ++line;
    }
    if (SDL_strncasecmp(line, "SRR2_", 5) == 0)
        line += 5;
    const size_t length = strlen(name);
    if (SDL_strncasecmp(line, name, length) != 0)
        return false;
    line += length;
    while (*line == ' ' || *line == '\t')
        ++line;
    return *line == '=';
}
}

bool SaveSetting(const char* name, const char* value)
{
    if (!FindSetting(name) || !s_result.path[0])
        return false;

    // Read the whole file, so the other lines and comments stay as they are.
    char* contents = NULL;
    size_t size = 0;
    FILE* file = NULL;
    if (fopen_s(&file, s_result.path, "rb") == 0 && file != NULL)
    {
        fseek(file, 0, SEEK_END);
        const long length = ftell(file);
        fseek(file, 0, SEEK_SET);
        if (length > 0)
        {
            contents = static_cast<char*>(malloc(static_cast<size_t>(length) + 1));
            if (contents)
                size = fread(contents, 1, static_cast<size_t>(length), file);
        }
        fclose(file);
    }
    if (contents)
        contents[size] = '\0';

    // The line to replace: one that sets it, or else its commented example.
    const char* replaceStart = NULL;
    const char* replaceEnd = NULL;
    for (int pass = 0; pass < 2 && replaceStart == NULL && contents; ++pass)
    {
        for (const char* line = contents; *line; )
        {
            const char* end = strchr(line, '\n');
            end = end ? end + 1 : line + strlen(line);
            if (LineSets(line, name, pass == 1))
            {
                replaceStart = line;
                replaceEnd = end;
                break;
            }
            line = end;
        }
    }

    if (fopen_s(&file, s_result.path, "wb") != 0 || file == NULL)
    {
        free(contents);
        return false;
    }
    if (replaceStart)
    {
        fwrite(contents, 1, static_cast<size_t>(replaceStart - contents), file);
        fprintf(file, "%s = %s\n", name, value);
        fputs(replaceEnd, file);
    }
    else
    {
        if (contents)
        {
            fputs(contents, file);
            if (size > 0 && contents[size - 1] != '\n')
                fputs("\n", file);
        }
        fprintf(file, "%s = %s\n", name, value);
    }
    fclose(file);
    free(contents);
    return true;
}

void LogSettingsFile()
{
    if (s_result.created)
    {
        SDL_Log("Settings: created %s with every setting commented out", s_result.path);
        return;
    }
    if (!s_result.found)
        return;

    SDL_Log("Settings: %d from %s%s", s_result.applied, s_result.path,
            s_result.overridden ? " (some overridden by the environment)" : "");
    if (s_result.unknown[0])
        SDL_Log("Settings: unknown names in %s: %s", kFileName, s_result.unknown);
}
