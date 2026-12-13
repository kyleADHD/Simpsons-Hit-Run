//=============================================================================
// File:        photomode.cpp
//
// Description: See photomode.h.
//
//              The world is frozen with GameplayContext's pause, which also
//              stops the cameras (they update with world physics), so the
//              render camera can be moved directly without being overwritten.
//=============================================================================

#include <camera/photomode.h>

#include <camera/supercamcentral.h>
#include <camera/supercammanager.h>
#include <contexts/contextenum.h>
#include <contexts/gameplay/gameplaycontext.h>
#include <gameflow/gameflow.h>
#include <main/win32platform.h>
#include <p3d/pointcamera.hpp>
#include <radmath/radmath.hpp>
#include <render/RenderManager/RenderManager.h>

#include <SDL2/SDL.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace
{
bool s_active = false;
rmt::Vector s_savedPosition;
rmt::Vector s_savedTarget;
float s_savedFov = 1.0f;
float s_savedAspect = 1.0f;

rmt::Vector s_position;
float s_yaw = 0.0f;
float s_pitch = 0.0f;
float s_fov = 1.0f;

bool s_toggleWasDown = false;

bool KeyDown( int virtualKey )
{
    return ( ::GetAsyncKeyState( virtualKey ) & 0x8000 ) != 0;
}

bool WindowFocused()
{
    SDL_Window* window = Win32Platform::GetInstance()->GetWindow();
    return window != NULL && ( SDL_GetWindowFlags( window ) & SDL_WINDOW_INPUT_FOCUS ) != 0;
}

tPointCamera* RenderCamera()
{
    SuperCamCentral* central = GetSuperCamManager()->GetSCC( 0 );
    return central != NULL ? central->GetCamera() : NULL;
}

rmt::Vector Forward()
{
    const float flat = rmt::Cos( s_pitch );
    return rmt::Vector( rmt::Sin( s_yaw ) * flat, rmt::Sin( s_pitch ), rmt::Cos( s_yaw ) * flat );
}

void ApplyCamera( tPointCamera* camera )
{
    rmt::Vector target = s_position;
    target.Add( Forward() );
    camera->SetPosition( s_position );
    camera->SetTarget( target );
    camera->SetFOV( s_fov, s_savedAspect );
}

void Enter()
{
    tPointCamera* camera = RenderCamera();
    GameplayContext* gameplay = GameplayContext::GetInstance();
    if( camera == NULL || gameplay == NULL || gameplay->IsPaused() )
    {
        return;
    }

    camera->GetPosition( &s_savedPosition );
    camera->GetTarget( &s_savedTarget );
    camera->GetFOV( &s_savedFov, &s_savedAspect );

    rmt::Vector look = s_savedTarget;
    look.Sub( s_savedPosition );
    if( look.NormalizeSafe() == 0.0f )
    {
        look.Set( 0.0f, 0.0f, 1.0f );
    }
    s_position = s_savedPosition;
    s_yaw = rmt::ATan2( look.x, look.z );
    s_pitch = rmt::ASin( rmt::Clamp( look.y, -1.0f, 1.0f ) );
    s_fov = s_savedFov;

    gameplay->PauseAllButPresentation( true );
    GetRenderManager()->SetInterfaceHidden( true );
    s_active = true;
    SDL_Log( "Photo mode: on (WASD move, Q/E down/up, arrows look, -/= field of view, F12 screenshot, F5 back)" );
}

// restoreCamera is false when the game has already taken the camera back
// (the pause menu was opened, for instance).
void Exit( bool restoreCamera )
{
    if( restoreCamera )
    {
        if( tPointCamera* camera = RenderCamera() )
        {
            camera->SetPosition( s_savedPosition );
            camera->SetTarget( s_savedTarget );
            camera->SetFOV( s_savedFov, s_savedAspect );
        }
        if( GameplayContext* gameplay = GameplayContext::GetInstance() )
        {
            gameplay->PauseAllButPresentation( false );
        }
    }
    GetRenderManager()->SetInterfaceHidden( false );
    s_active = false;
    SDL_Log( "Photo mode: off" );
}

void Fly( float seconds )
{
    tPointCamera* camera = RenderCamera();
    if( camera == NULL )
    {
        return;
    }

    const float lookRate = 1.6f;                // radians per second
    const float fovRate = 0.6f;                 // radians per second
    float speed = 6.0f;                         // metres per second
    if( KeyDown( VK_SHIFT ) )
    {
        speed *= 4.0f;
    }
    if( KeyDown( VK_CONTROL ) )
    {
        speed *= 0.25f;
    }

    if( KeyDown( VK_LEFT ) )  s_yaw -= lookRate * seconds;
    if( KeyDown( VK_RIGHT ) ) s_yaw += lookRate * seconds;
    if( KeyDown( VK_UP ) )    s_pitch += lookRate * seconds;
    if( KeyDown( VK_DOWN ) )  s_pitch -= lookRate * seconds;
    s_pitch = rmt::Clamp( s_pitch, -1.5f, 1.5f );

    if( KeyDown( VK_OEM_MINUS ) ) s_fov -= fovRate * seconds;
    if( KeyDown( VK_OEM_PLUS ) )  s_fov += fovRate * seconds;
    s_fov = rmt::Clamp( s_fov, 0.2f, 2.6f );

    const rmt::Vector forward = Forward();
    const rmt::Vector right( rmt::Cos( s_yaw ), 0.0f, -rmt::Sin( s_yaw ) );
    rmt::Vector move( 0.0f, 0.0f, 0.0f );
    if( KeyDown( 'W' ) ) move.Add( forward );
    if( KeyDown( 'S' ) ) move.Sub( forward );
    if( KeyDown( 'D' ) ) move.Add( right );
    if( KeyDown( 'A' ) ) move.Sub( right );
    if( KeyDown( 'E' ) ) move.y += 1.0f;
    if( KeyDown( 'Q' ) ) move.y -= 1.0f;
    if( move.NormalizeSafe() > 0.0f )
    {
        move.Scale( speed * seconds );
        s_position.Add( move );
    }

    ApplyCamera( camera );
}
}

void PhotoMode::Update( unsigned int elapsedMilliseconds )
{
    const bool toggleDown = KeyDown( VK_F5 ) && WindowFocused();
    const bool pressed = toggleDown && !s_toggleWasDown;
    s_toggleWasDown = toggleDown;

    if( s_active )
    {
        GameplayContext* gameplay = GameplayContext::GetInstance();
        if( GetGameFlow()->GetCurrentContext() != CONTEXT_GAMEPLAY || gameplay == NULL || !gameplay->IsPaused() )
        {
            // Something else (the pause menu) took over.
            Exit( false );
            return;
        }
        if( pressed )
        {
            Exit( true );
            return;
        }
        Fly( rmt::Min( elapsedMilliseconds, 100u ) * 0.001f );
        return;
    }

    if( pressed && GetGameFlow()->GetCurrentContext() == CONTEXT_GAMEPLAY )
    {
        Enter();
    }
}

bool PhotoMode::IsActive()
{
    return s_active;
}
