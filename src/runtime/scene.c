/*
 * src/runtime/scene.c
 *
 * A Scene: IR + the evaluated state of every shape. See include/scene.h.
 */
#include "scene.h"

#include <stdlib.h>

Scene *scene_create(const IrProgram *program)
{
    if (program == NULL) {
        return NULL;
    }

    Scene *scene = malloc(sizeof *scene);
    if (scene == NULL) {
        return NULL;
    }
    scene->program = program;
    scene->count   = program->shape_count;

    /* malloc(0) may return NULL, so always ask for at least one element. */
    size_t slots  = scene->count > 0 ? scene->count : 1;
    scene->states = malloc(slots * sizeof *scene->states);
    if (scene->states == NULL) {
        free(scene);
        return NULL;
    }

    for (size_t i = 0; i < scene->count; i++) {
        scene->states[i] = shape_state_initial(&program->shapes[i]);
    }
    return scene;
}

void scene_evaluate(Scene *scene, double time)
{
    for (size_t i = 0; i < scene->count; i++) {
        scene->states[i] = shape_state_at(&scene->program->shapes[i], time);
    }
}

void scene_destroy(Scene *scene)
{
    if (scene == NULL) {
        return;
    }
    free(scene->states);
    free(scene);
}
