/*
 * src/runtime/playback.c
 *
 * The composition timer. See include/playback.h.
 */
#include "playback.h"

#include <math.h>

void playback_init(Playback *playback, double duration, bool loop)
{
    playback->duration    = duration > 0 ? duration : 0;
    playback->loop        = loop;
    playback->state       = PLAYBACK_PLAYING;
    playback->time        = 0.0;
    playback->completions = 0;
}

void playback_advance(Playback *playback, double dt)
{
    /* `!(dt > 0)` is also true for NaN, which must never reach the clock. */
    if (playback->state != PLAYBACK_PLAYING || !(dt > 0) || !isfinite(dt)) {
        return;
    }

    playback->time += dt;
    if (playback->time < playback->duration) {
        return;
    }

    playback->completions++;
    if (playback->loop && playback->duration > 0) {
        playback->time = fmod(playback->time, playback->duration);
    } else {
        playback->time  = playback->duration;
        playback->state = PLAYBACK_FINISHED;
    }
}

void playback_restart(Playback *playback)
{
    playback->time  = 0.0;
    playback->state = PLAYBACK_PLAYING;
}

void playback_toggle_pause(Playback *playback)
{
    switch (playback->state) {
    case PLAYBACK_PLAYING:  playback->state = PLAYBACK_PAUSED;  break;
    case PLAYBACK_PAUSED:   playback->state = PLAYBACK_PLAYING; break;
    case PLAYBACK_FINISHED: playback_restart(playback);         break;
    }
}
