//=============================================================================
// File:        controllerprompts.cpp
//
// Description: See controllerprompts.h.
//=============================================================================

#include <input/controllerprompts.h>
#include <input/inputmanager.h>
#include <input/usercontrollerWin32.h>

#include <text.h>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
    // A change this strong counts as the player using the device. Smaller
    // changes are stick drift and controller noise.
    const float PRESS_THRESHOLD = 0.5f;

    bool s_gamepadActive = false;
    bool s_fixed = false; // set from SRR2_PROMPTS

    // The gamepad input names, matching the layout gamepads present (see
    // radControllerSDLGamepad). Returns NULL for inputs without a short name.
    const char* GamepadInputName( int dxKey, eDirectionType dir )
    {
        switch( dxKey )
        {
            case DIJOFS_BUTTON0: return "A";
            case DIJOFS_BUTTON1: return "B";
            case DIJOFS_BUTTON2: return "X";
            case DIJOFS_BUTTON3: return "Y";
            case DIJOFS_BUTTON4: return "LB";
            case DIJOFS_BUTTON5: return "RB";
            case DIJOFS_BUTTON6: return "BACK";
            case DIJOFS_BUTTON7: return "START";
            case DIJOFS_BUTTON8: return "LS";
            case DIJOFS_BUTTON9: return "RS";
            case DIJOFS_X:
            case DIJOFS_Y:       return "LEFT STICK";
            case DIJOFS_RX:
            case DIJOFS_RY:      return "RIGHT STICK";
            case DIJOFS_Z:       return dir == DIR_UP ? "LT" : "RT";
            case DIJOFS_POV(0):  return "D-PAD";
            default:             return NULL;
        }
    }

    // How a token is relabelled: either with the gamepad input bound to a
    // game action, or with a fixed menu button.
    struct PromptRule
    {
        const char* pattern;      // text to match, starting with the bracketed token
        int         tokenLength;  // characters replaced; 0 means the whole pattern
        int         virtualKey;   // InputManager action, or -1 for a fixed label
        const char* fixedLabel;   // menu button when virtualKey is -1
    };

    // Longer phrases come first so they win over the plain tokens. The menu
    // buttons are fixed in UserController::LoadFEMappings.
    const PromptRule s_rules[] =
    {
        { "[W,S,A,D] KEYS",             0,  InputManager::MoveUp,     NULL },
        { "[W,S,A,D]",                  0,  InputManager::MoveUp,     NULL },
        { "[A] OR [D]",                 0,  InputManager::SteerLeft,  NULL },
        { "[W] TO ACCELERATE",          3,  InputManager::Accelerate, NULL },
        { "[S] TO BRAKE",               3,  InputManager::Reverse,    NULL },
        { "[RIGHT-CLICK] TO HANDBRAKE", 13, InputManager::HandBrake,  NULL },
        { "[RIGHT-CLICK]",              0,  InputManager::Attack,     NULL },
        { "[LEFT-CLICK]",               0,  InputManager::DoAction,   NULL },
        { "[SPACEBAR]",                 0,  InputManager::Jump,       NULL },
        { "[LEFT SHIFT]",               0,  InputManager::Sprint,     NULL },
        { "[ENTER]",                    0,  -1,                       "A" },
        { "[ESC]",                      0,  -1,                       "B" },
        { "[F1]",                       0,  -1,                       "Y" },
    };

    const char* LabelFor( const PromptRule& rule )
    {
        if( rule.virtualKey < 0 )
        {
            return rule.fixedLabel;
        }

        InputManager* inputManager = InputManager::GetInstance();
        UserController* controller = inputManager != NULL ? inputManager->GetController( 0 ) : NULL;
        int dxKey = 0;
        eDirectionType dir = DIR_UP;
        if( controller != NULL && controller->GetGamepadBinding( rule.virtualKey, dxKey, dir ) )
        {
            return GamepadInputName( dxKey, dir );
        }
        return NULL; // unbound on the gamepad: leave the keyboard text
    }

    bool MatchesAt( const unsigned short* text, const char* pattern )
    {
        for( int i = 0; pattern[ i ] != '\0'; i++ )
        {
            if( text[ i ] != static_cast<unsigned char>( pattern[ i ] ) )
            {
                return false;
            }
        }
        return true;
    }

    void Append( std::vector<unsigned short>& out, const char* text, size_t length )
    {
        for( size_t i = 0; i < length; i++ )
        {
            out.push_back( static_cast<unsigned char>( text[ i ] ) );
        }
    }
}

void ControllerPrompts::Install()
{
    Scrooby::SetTextFilter( &ControllerPrompts::Filter );

    // SRR2_PROMPTS=gamepad or keyboard fixes the prompt style, for players
    // whose controller reaches the game as keyboard input (Steam Input, for
    // example). Unset, prompts follow the last device used.
    if( const char* setting = getenv( "SRR2_PROMPTS" ) )
    {
        if( _stricmp( setting, "gamepad" ) == 0 )
        {
            s_gamepadActive = true;
            s_fixed = true;
        }
        else if( _stricmp( setting, "keyboard" ) == 0 )
        {
            s_gamepadActive = false;
            s_fixed = true;
        }
    }
}

void ControllerPrompts::NoteInput( eControllerType controller, float strength )
{
    if( s_fixed || strength < PRESS_THRESHOLD )
    {
        return;
    }

    if( controller == GAMEPAD )
    {
        s_gamepadActive = true;
    }
    else if( controller == KEYBOARD || controller == MOUSE )
    {
        s_gamepadActive = false;
    }
    // Steering wheels have no button names to show; leave prompts as they are.
}

bool ControllerPrompts::IsGamepadActive()
{
    return s_gamepadActive;
}

const unsigned short* ControllerPrompts::Filter( const unsigned short* source )
{
    if( !s_gamepadActive || source == NULL )
    {
        return source;
    }

    bool hasToken = false;
    for( const unsigned short* c = source; *c != 0; c++ )
    {
        if( *c == '[' )
        {
            hasToken = true;
            break;
        }
    }
    if( !hasToken )
    {
        return source;
    }

    static std::vector<unsigned short> s_output;
    s_output.clear();
    bool changed = false;

    for( const unsigned short* c = source; *c != 0; )
    {
        bool replaced = false;
        if( *c == '[' )
        {
            for( const PromptRule& rule : s_rules )
            {
                if( !MatchesAt( c, rule.pattern ) )
                {
                    continue;
                }

                const char* label = LabelFor( rule );
                if( label == NULL )
                {
                    break;
                }

                const size_t patternLength = strlen( rule.pattern );
                const size_t tokenLength = rule.tokenLength > 0 ? rule.tokenLength : patternLength;

                s_output.push_back( '[' );
                Append( s_output, label, strlen( label ) );
                s_output.push_back( ']' );
                Append( s_output, rule.pattern + tokenLength, patternLength - tokenLength );

                c += patternLength;
                replaced = true;
                changed = true;
                break;
            }
        }

        if( !replaced )
        {
            s_output.push_back( *c );
            c++;
        }
    }

    if( !changed )
    {
        return source;
    }

    s_output.push_back( 0 );
    return s_output.data();
}
