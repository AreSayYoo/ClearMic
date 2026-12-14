#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct CMEngine CMEngine;
typedef struct {
    uint32_t id;
    char uid[256];
    char name[256];
    uint32_t input_channels;
    uint32_t output_channels;
    double sample_rate;
    int hardware_input;
    int blackhole_output;
} CMDevice;
typedef struct {
    float input_db;
    float output_db;
    float speech_probability;
    uint64_t input_frames;
    uint64_t output_frames;
    uint64_t processed_frames;
    uint64_t input_dropped;
    uint64_t output_dropped;
    uint64_t output_underruns;
    uint32_t output_queued;
    int32_t callback_error;
} CMStats;
// Main/control thread only, except cm_engine_set_controls and cm_engine_stats.
int cm_devices(CMDevice *devices, int capacity);
int cm_device_unchanged(uint32_t id, double sample_rate);
CMEngine *cm_engine_create(void);
void cm_engine_destroy(CMEngine *engine);
// Channel is zero-based. Output is restricted to BlackHole; no default-device writes.
int cm_engine_start(CMEngine *engine, uint32_t input, uint32_t channel, uint32_t output,
                    char *error, size_t error_capacity);
void cm_engine_stop(CMEngine *engine);
void cm_engine_set_controls(CMEngine *engine, int mute, int bypass, int gate_enabled, float gate_db);
CMStats cm_engine_stats(CMEngine *engine);
#ifdef __cplusplus
}
#endif
