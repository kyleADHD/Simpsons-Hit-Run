//=============================================================================
// File:        framepacer.cpp
//
// Description: See framepacer.h.
//=============================================================================

#include <main/framepacer.h>

#include <algorithm>
#include <cstdlib>
#include <thread>

#ifdef RAD_WIN32
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace
{
    // Frame rates outside this range are treated as a typo and ignored.
    constexpr double MinFrameRateLimit = 10.0;
    constexpr double MaxFrameRateLimit = 1000.0;

    // Sleep in the timer until this close to the deadline, then spin. Even a
    // high-resolution waitable timer can wake up to about half a
    // millisecond late.
    constexpr radTime64 SpinMicroseconds = 1000;
}

FramePacer::FramePacer()
    : mLastFrameMicroseconds( 0 ),
      mRemainderMicroseconds( 0 ),
      mElapsedMilliseconds( 0 ),
      mElapsedSeconds( 0.0f ),
      mFrameRateLimit( 0.0 ),
      mFramePeriodMicroseconds( 0 ),
      mNextFrameMicroseconds( 0 ),
      mWaitTimer( nullptr )
{
}

FramePacer::~FramePacer()
{
#ifdef RAD_WIN32
    if( mWaitTimer != nullptr )
    {
        ::CloseHandle( static_cast<HANDLE>( mWaitTimer ) );
    }
#endif
}

void FramePacer::Start()
{
    mLastFrameMicroseconds = radTimeGetMicroseconds64();
    mRemainderMicroseconds = 0;
    mElapsedMilliseconds = 0;
    mElapsedSeconds = 0.0f;

#ifdef RAD_WIN32
    if( const char* limit = std::getenv( "SRR2_FPS_LIMIT" ) )
    {
        SetFrameRateLimit( std::atof( limit ) );
    }
#endif
}

unsigned int FramePacer::BeginFrame()
{
    const radTime64 now = radTimeGetMicroseconds64();
    radTime64 elapsed = now - mLastFrameMicroseconds;
    mLastFrameMicroseconds = now;

    elapsed = std::min<radTime64>( elapsed, MaxFrameMilliseconds * 1000 );

    // Carry the sub-millisecond part into the next frame so the whole
    // milliseconds handed out add up to the measured time.
    const radTime64 total = elapsed + mRemainderMicroseconds;
    mElapsedMilliseconds = static_cast<unsigned int>( total / 1000 );
    mRemainderMicroseconds = total % 1000;
    mElapsedSeconds = static_cast<float>( elapsed ) * 1.0e-6f;

    return mElapsedMilliseconds;
}

float FramePacer::SecondsFor( unsigned int elapsedMilliseconds ) const
{
    if( elapsedMilliseconds != 0 && elapsedMilliseconds == mElapsedMilliseconds )
    {
        return mElapsedSeconds;
    }
    return static_cast<float>( elapsedMilliseconds ) * 0.001f;
}

void FramePacer::SetFrameRateLimit( double framesPerSecond )
{
    if( framesPerSecond < MinFrameRateLimit || framesPerSecond > MaxFrameRateLimit )
    {
        mFrameRateLimit = 0.0;
        mFramePeriodMicroseconds = 0;
        return;
    }

    mFrameRateLimit = framesPerSecond;
    mFramePeriodMicroseconds = static_cast<radTime64>( 1.0e6 / framesPerSecond + 0.5 );
    mNextFrameMicroseconds = radTimeGetMicroseconds64() + mFramePeriodMicroseconds;

#ifdef RAD_WIN32
    if( mWaitTimer == nullptr )
    {
        // Windows 10 1803 and later. Older systems fall back to spinning.
        mWaitTimer = ::CreateWaitableTimerExW( nullptr, nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS );
    }
#endif
}

void FramePacer::LimitFrameRate()
{
    if( mFramePeriodMicroseconds == 0 )
    {
        return;
    }

    WaitUntil( mNextFrameMicroseconds );

    // Schedule from the previous deadline to hold the average rate. After a
    // long frame, restart from now instead of rushing to catch up.
    const radTime64 now = radTimeGetMicroseconds64();
    mNextFrameMicroseconds += mFramePeriodMicroseconds;
    if( mNextFrameMicroseconds + mFramePeriodMicroseconds < now )
    {
        mNextFrameMicroseconds = now + mFramePeriodMicroseconds;
    }
}

void FramePacer::WaitUntil( radTime64 deadlineMicroseconds )
{
    radTime64 now = radTimeGetMicroseconds64();

#ifdef RAD_WIN32
    if( mWaitTimer != nullptr && deadlineMicroseconds > now + SpinMicroseconds )
    {
        // Relative due time in 100 ns units.
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>( ( deadlineMicroseconds - now - SpinMicroseconds ) * 10 );
        HANDLE timer = static_cast<HANDLE>( mWaitTimer );
        if( ::SetWaitableTimerEx( timer, &due, 0, nullptr, nullptr, nullptr, 0 ) )
        {
            ::WaitForSingleObject( timer, INFINITE );
        }
        now = radTimeGetMicroseconds64();
    }
#endif

    while( now < deadlineMicroseconds )
    {
        std::this_thread::yield();
        now = radTimeGetMicroseconds64();
    }
}
