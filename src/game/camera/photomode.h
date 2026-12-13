//=============================================================================
// File:        photomode.h
//
// Description: Photo mode for the Windows port. F5 during gameplay freezes
//              the world, hides the interface and frees the camera:
//
//                  W A S D          move
//                  Q / E            down / up
//                  arrow keys       look around
//                  Shift / Ctrl     move faster / slower
//                  - / =            narrower / wider field of view
//                  F12              save a screenshot (as always)
//                  F5               back to the game, camera restored
//
//              Opening the pause menu also leaves photo mode.
//=============================================================================

#ifndef PHOTOMODE_H
#define PHOTOMODE_H

namespace PhotoMode
{
    // Call once per gameplay frame, before the paused check.
    void Update( unsigned int elapsedMilliseconds );
    bool IsActive();
}

#endif // PHOTOMODE_H
