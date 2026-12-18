/*
 * include/scene.h
 *
 * A Scene is the runtime's view of a compiled program: the IR plus one
 * ShapeState per shape, holding the result of the most recent evaluation.
 *
 *   IrProgram --scene_create()--> Scene
 *   every frame:   scene_evaluate(scene, t)   then draw scene->states[i]
 *
 * Preview and export both do exactly that; they differ only in how they
 * choose t. The Scene stores no time of its own, so evaluating at any t, in
 * any order, always gives the same states.
 */
#ifndef MOTIONC_SCENE_H
#define MOTIONC_SCENE_H

#include <stddef.h>

#include "animation.h"
#include "ir.h"

typedef struct {
    const IrProgram *program;   /* NOT owned: must outlive the Scene          */
    ShapeState      *states;    /* owned; states[i] belongs to program->shapes[i] */
    size_t           count;     /* same as program->shape_count               */
} Scene;

/* Create a scene for `program`. The states start at the static values (time
 * 0 with no animation). Returns NULL if memory runs out. */
Scene *scene_create(const IrProgram *program);

/* Compute the state of every shape at `time` seconds into scene->states.
 * Time is not limited to the composition duration: finished animations hold
 * their final state and looping ones keep looping. */
void scene_evaluate(Scene *scene, double time);

/* Free the scene (not the IR). NULL is allowed. */
void scene_destroy(Scene *scene);

#endif /* MOTIONC_SCENE_H */
