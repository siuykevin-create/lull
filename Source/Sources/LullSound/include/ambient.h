#ifndef LULL_AMBIENT_H
#define LULL_AMBIENT_H

#include <stdbool.h>
#include <stdint.h>

// Eight ambient sounds, synthesised live. Nothing is sampled, so nothing loops.

enum {
    AMBIENT_RAIN,
    AMBIENT_THUNDER,
    AMBIENT_WIND,
    AMBIENT_WAVES,
    AMBIENT_STREAM,
    AMBIENT_FIRE,
    AMBIENT_BIRDS,
    AMBIENT_CRICKETS,
    AMBIENT_VOICES
};

typedef struct Ambient Ambient;

Ambient *ambient_create(float sampleRate, uint32_t seed);
void ambient_destroy(Ambient *a);

// These may be called from any thread while audio is running.
void ambient_set_level(Ambient *a, int voice, float level);   // dial position, 0…1
void ambient_set_playing(Ambient *a, bool playing);           // fades everything in or out
void ambient_set_volume(Ambient *a, float volume);            // the whole app, 0…1; glides rather than jumps
void ambient_strike(Ambient *a, float seconds);               // thunder, this long from now
float ambient_motion(const Ambient *a, int voice);            // how loud the sound is right now, 0…1
bool ambient_is_idle(const Ambient *a);                       // true once every tail has died away

// Audio thread only. Writes `frames` samples to each channel.
void ambient_render(Ambient *a, float *left, float *right, int frames);

#endif
