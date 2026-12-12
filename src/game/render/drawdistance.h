//=============================================================================
// File:        drawdistance.h
//
// Description: How much farther than the original game the world is drawn.
//
//              The game was tuned for 2003 consoles: the world is culled at
//              200 m (less where level designers lowered it), small objects
//              such as mailboxes and hydrants vanish beyond about 63 m, and
//              characters switch to simpler models at 30 m and 80 m. There
//              is no fog to hide the cut-off, so it shows as pop-in.
//
//              SRR2_DRAW_DISTANCE scales all of those distances. The default
//              is 1.5; 1 restores the original game, and values from 0.5 to
//              4 are accepted.
//=============================================================================

#ifndef DRAWDISTANCE_H
#define DRAWDISTANCE_H

#include <SDL2/SDL.h>

inline float GetDrawDistanceScale()
{
    static const float scale = [] {
        const char* setting = SDL_getenv( "SRR2_DRAW_DISTANCE" );
        if( setting == NULL || *setting == '\0' )
        {
            return 1.5f;
        }
        const float value = static_cast<float>( SDL_atof( setting ) );
        if( value < 0.5f )
        {
            return value > 0.0f ? 0.5f : 1.5f;
        }
        return value > 4.0f ? 4.0f : value;
    }();
    return scale;
}

#endif // DRAWDISTANCE_H
