//=============================================================================
// File:        controllerprompts.h
//
// Description: Shows gamepad buttons in on-screen prompts while the player
//              is using a gamepad.
//
//              The PC text only names keyboard keys and mouse buttons, in
//              brackets: "USE [SPACEBAR] TO JUMP", "[ENTER] Continue". While
//              a gamepad is the last device used, those tokens are rewritten
//              to the gamepad input bound to the same action, so remapped
//              controls are labelled correctly. Pressing a key or mouse
//              button switches the prompts back.
//=============================================================================

#ifndef CONTROLLERPROMPTS_H
#define CONTROLLERPROMPTS_H

#include <input/RealController.h>

namespace ControllerPrompts
{
    // Registers the text filter with Scrooby. Call once at start-up.
    void Install();

    // Called for every input change. strength is the largest directional
    // value of the change, 0 to 1.
    void NoteInput( eControllerType controller, float strength );

    bool IsGamepadActive();

    // Rewrites keyboard tokens for the gamepad when it is active. Returns
    // the source when nothing changes, otherwise a buffer that stays valid
    // until the next call.
    const unsigned short* Filter( const unsigned short* source );
}

#endif // CONTROLLERPROMPTS_H
