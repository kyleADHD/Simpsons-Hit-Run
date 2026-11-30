//=============================================================================
// File:        framepacer.h
//
// Description: Measures the time between frames for the main game loop and,
//              when asked, holds frames to a fixed rate.
//
//              The game's update functions take whole milliseconds. Frame
//              times are measured in microseconds and handed out as whole
//              milliseconds that add up to the real elapsed time, so the
//              rounding never drifts. Systems that convert to float seconds
//              can ask for the unrounded value of the same frame.
//=============================================================================

#ifndef FRAMEPACER_H
#define FRAMEPACER_H

#include <radtime.hpp>

// Blocks the calling thread until radTimeGetMicroseconds64() reaches the
// deadline. Sleeps in a high-resolution timer where the system has one and
// spins only for the last millisecond, so it is accurate without holding a
// CPU core busy.
void PreciseSleepUntil( radTime64 deadlineMicroseconds );

class FramePacer
{
public:
    // The physics update splits a frame into substeps of up to 35 ms and
    // stops at 10. Longer frames (a window drag, a blocking load, a
    // debugger break) are clamped to that so physics never takes oversized
    // steps.
    static constexpr unsigned int MaxFrameMilliseconds = 350;

    FramePacer();

    FramePacer( const FramePacer& ) = delete;
    FramePacer& operator=( const FramePacer& ) = delete;

    // Reads SRR2_FPS_LIMIT and starts timing. Call once before the loop.
    void Start();

    // Measures the frame that just ended and returns its length in whole
    // milliseconds for the game's update functions.
    unsigned int BeginFrame();

    unsigned int ElapsedMilliseconds() const { return mElapsedMilliseconds; }
    float ElapsedSeconds() const { return mElapsedSeconds; }

    // Converts a millisecond delta to seconds. When the delta is this frame's
    // delta, it returns the unrounded value. Callers that scale or replace
    // the delta (slow motion, pauses) get the plain conversion.
    float SecondsFor( unsigned int elapsedMilliseconds ) const;

    // Waits until the next frame is due when a frame rate limit is set.
    void LimitFrameRate();

    // Frames per second. 0 removes the limit.
    void SetFrameRateLimit( double framesPerSecond );
    double GetFrameRateLimit() const { return mFrameRateLimit; }

private:
    radTime64    mLastFrameMicroseconds;
    radTime64    mRemainderMicroseconds;
    unsigned int mElapsedMilliseconds;
    float        mElapsedSeconds;

    double       mFrameRateLimit;
    radTime64    mFramePeriodMicroseconds;
    radTime64    mNextFrameMicroseconds;
};

#endif // FRAMEPACER_H
