/*
 * include/playback.h
 *
 * The composition timer: "what time is it inside the animation, and is it
 * playing, paused or finished?"
 *
 * Playback never reads a clock. The caller measures how much REAL time has
 * passed since the last update (dt, in seconds) and passes it to
 * playback_advance(). That keeps this module free of SDL, so it is shared by
 * the live preview and testable with exact numbers:
 *
 *     preview loop:   dt = real seconds since the previous frame
 *                     playback_advance(&pb, dt);
 *                     scene_evaluate(scene, pb.time);   <- same call export uses
 *                     draw the scene
 *
 * Because the animation is evaluated at pb.time (seconds) and never at a
 * "frame number", the animation looks the same at 30 or 60 frames per second;
 * a slow computer only shows fewer frames.
 *
 * Like the rest of the runtime, this header has no SDL and no renderer.
 */
#ifndef MOTIONC_PLAYBACK_H
#define MOTIONC_PLAYBACK_H

#include <stdbool.h>

typedef enum {
    PLAYBACK_PLAYING,    /* time advances                                  */
    PLAYBACK_PAUSED,     /* time is frozen until playback_toggle_pause()   */
    PLAYBACK_FINISHED    /* reached the end; time stays at the duration    */
} PlaybackState;

typedef struct {
    double        duration;      /* composition length in seconds          */
    bool          loop;          /* wrap back to 0 at the end instead of stopping */
    PlaybackState state;
    double        time;          /* current composition time, 0 .. duration */
    unsigned      completions;   /* how many times the end has been reached */
} Playback;

/* Start playing at time 0. */
void playback_init(Playback *playback, double duration, bool loop);

/* Move the clock forward by `dt` real seconds. Does nothing unless the state
 * is PLAYING, and ignores dt that is negative or not a number.
 *   - Reaching the duration: if looping, time wraps around (the leftover time
 *     carries over, so the loop does not stutter); otherwise time stops at
 *     exactly `duration` and the state becomes FINISHED.
 *   - Either way `completions` goes up by one. */
void playback_advance(Playback *playback, double dt);

/* PLAYING <-> PAUSED. On a FINISHED composition it restarts instead. */
void playback_toggle_pause(Playback *playback);

/* Go back to time 0 and play. */
void playback_restart(Playback *playback);

#endif /* MOTIONC_PLAYBACK_H */
