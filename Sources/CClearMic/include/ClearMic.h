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
    float input_peak_db;
    uint64_t input_clipped_samples;
} CMStats;
typedef enum {
    CMCalibrationIdle = 0,
    CMCalibrationCollecting = 1,
    CMCalibrationReady = 2,
    CMCalibrationSpeech = 3,
    CMCalibrationClipping = 4,
    CMCalibrationUnstable = 5,
    CMCalibrationTooLoud = 6,
    CMCalibrationInterrupted = 7
} CMCalibrationState;
typedef struct {
    CMCalibrationState state;
    uint32_t frames;
    float noise_db;
    float suggested_gate_db;
} CMCalibration;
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
void cm_engine_set_high_pass(CMEngine *engine, int enabled);
// Five seconds of existing live processing; only level statistics are collected.
// Callers mute the output and require an explicit Apply before changing the gate.
int cm_engine_begin_calibration(CMEngine *engine);
void cm_engine_cancel_calibration(CMEngine *engine);
CMCalibration cm_engine_calibration(CMEngine *engine);
CMStats cm_engine_stats(CMEngine *engine);
#ifdef __cplusplus
}
#endif
