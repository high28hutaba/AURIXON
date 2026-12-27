// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

struct AurixonColorRetuner;
struct AurixonFrequencyShifter;
struct AurixonStarin;
struct AurixonAllpassPhase;
struct AurixonSpectrumDisplay;
struct AurixonSampleBuffers;
struct AurixonSampleLevel {
  const float* play;
  const float* looping;
};
struct AurixonColorSettings {
  float rate;
  float low;
  float high;
  float fine;
  std::int32_t mask;
};

struct AurixonStarinSettings {
  float mix, grain_ms, spray, scatter, reverb, reverse, room_size, stereo;
  float beats_per_second, sample_rate;
  std::int32_t grain_rate, reverse_length, granular;
};

struct AurixonAllpassSettings {
  float frequency, quality, stages, mix, sample_rate;
};

struct AurixonSampleLaneState {
  float index = 0.0f, fraction = 0.0f;
  float grain_phase = 0.0f, grain_old = 0.0f, grain_new = 0.0f;
  float scan_phase = 0.0f, scan_old = 0.0f, scan_new = 0.0f;
  float scan_old_step = 0.0f, scan_new_step = 0.0f, scan_direction = 1.0f, scan_position = 0.0f;
  std::uint32_t bounced = 0;
};

struct AurixonSampleLane {
  const float* buffer;
  std::size_t len;
  float position, reduction, from_step, to_step, from_pan, to_pan, reset_value;
  std::int32_t reset_before;
};

struct AurixonSampleBlock {
  std::size_t frames, lanes;
  float length, native_step, period, rate;
  std::uint32_t flags;
};

enum AurixonSampleFlags : std::uint32_t {
  kAurixonSampleScan = 1u << 0,
  kAurixonSampleFormant = 1u << 1,
  kAurixonSampleLoop = 1u << 2,
  kAurixonSampleBounce = 1u << 3,
  kAurixonSampleWasScanning = 1u << 4,
  kAurixonSampleWasFormant = 1u << 5,
  kAurixonSampleRootKnown = 1u << 6,
};

struct AurixonOscBlock {
  const float* const* from;
  const float* const* to;
  const float* increments;
  const std::int32_t* offsets;
  std::int32_t* phase;
  const float* to_multiplier;
  const float* from_multiplier;
  const std::int32_t* fade_position;
  const std::int32_t* double_mask;
  const std::int32_t* half_mask;
  const std::int32_t* from_distortion_phase;
  const std::int32_t* to_distortion_phase;
  const float* from_distortion;
  const float* to_distortion;
  const float* modulation;
  std::int32_t frames, start, total, fade_samples, mode, warp;
};

enum AurixonOscWarp : std::int32_t {
  kAurixonOscNone, kAurixonOscSync, kAurixonOscFormant, kAurixonOscQuantize,
  kAurixonOscBend, kAurixonOscSqueeze, kAurixonOscPulse,
  kAurixonOscFm, kAurixonOscFmFirst, kAurixonOscFmSecond,
  kAurixonOscRm, kAurixonOscRmFirst, kAurixonOscRmSecond,
};

struct AurixonOscMix {
  const float* center;
  const float* center_delta;
  const float* detuned;
  const float* detuned_delta;
};

struct AurixonSpectralJob {
  const float* amplitudes;
  const float* normalized;
  const float* phases;
  const float* random;
  std::size_t frame_count, frame_stride, frame, lanes, harmonic;
  std::int32_t shape;
  float amount;
};

struct AurixonOscPitchBlock {
  const float* current;
  const float* delta;
  const float* base_pitch;
  const float* base_frequency;
  const float* transpose;
  const float* tune;
  const float* phase;
  const std::int32_t* active;
  const std::int32_t* reset;
  const std::int32_t* trigger;
  const float* snap_table;
  std::size_t frames, lanes;
  float rate_scale;
  std::int32_t snap_mode;
};

struct AurixonMidiExpression {
  std::uint8_t pressure, slide, pressure_fine, slide_fine;
};

struct AurixonMidiZone {
  std::uint8_t rpn_msb, rpn_lsb, data_lsb, members;
};

struct AurixonMidiState {
  AurixonMidiExpression channels[16] {};
  AurixonMidiZone lower { 0, 0, 0, 15 };
  AurixonMidiZone upper {};
};

enum class AurixonMidiAction : std::int32_t {
  Ignore, NoteOn, NoteOff, PolyPressure, Pressure, Slide, Pitch, MemberPitch,
  ModWheel, Sustain, Sostenuto, AllNotesOff, AllSoundsOff, Bank, Folder,
};

struct AurixonMidiEvent {
  AurixonMidiAction action;
  std::int32_t channel, first, last, number;
  float value;
  std::int32_t learn;
};

enum class AurixonParameterKind : std::int32_t {
  Hidden, Reserved, Automatable, WaveDriveShape,
};

struct AurixonEffect {
  std::int32_t kind, instance;
};

struct AurixonHostTransport {
  double tempo, quarter_notes, sample_rate;
  std::int32_t frames, engine_block_size, has_position, is_playing;
};

struct AurixonEditorRect {
  std::int32_t x, y, width, height;
};

struct AurixonEditorFrame {
  AurixonEditorRect viewport, content;
  float scale;
};

struct AurixonEditorMetrics {
  std::int32_t padding, voice_padding, modulation_button_width, knob_section_height;
};

struct AurixonEditorPage {
  std::int32_t overlay;
  bool voice, effects, matrix, advanced, sidebar;
};

struct AurixonEditorPanels {
  AurixonEditorRect header, voice_rack, effects, modulation, voices, portamento;
  AurixonEditorRect wheels, macros, keyboard, browser;
};

struct AurixonEffectsLayout {
  AurixonEditorRect order, viewport, scrollbar;
};

struct AurixonVoiceRackLayout {
  AurixonEditorRect viewport, add_module, scrollbar;
};

extern "C" {
  std::int32_t aurixon_effect_slot(std::int32_t kind, std::int32_t instance) noexcept;
  AurixonEffect aurixon_effect_for_slot(std::int32_t slot) noexcept;
  void aurixon_effect_chain(const float* slots, std::size_t slot_count, void* context,
                            const float* (*process)(void*, std::size_t, const float*, std::int32_t),
                            const float* dry, float* output, std::int32_t frames, std::size_t lanes, float mix) noexcept;
  AurixonMidiEvent aurixon_decode_midi(AurixonMidiState* state, std::uint8_t status,
                                      std::uint8_t key, std::uint8_t data, bool mpe) noexcept;
  void aurixon_host_process_block(double* clock, AurixonHostTransport input, void* context,
                                  void (*begin)(void*, double, std::int32_t),
                                  void (*render)(void*, double, std::int32_t, std::int32_t)) noexcept;
  void aurixon_host_copy_channel(const float* engine_output, float* host_output, std::size_t frames,
                                 std::size_t lanes, std::size_t channel) noexcept;
  AurixonEditorFrame aurixon_editor_fit(std::int32_t width, std::int32_t height, float display_scale,
                                      std::int32_t reference_width, std::int32_t reference_height) noexcept;
  AurixonEditorPage aurixon_editor_page(std::int32_t tab, std::int32_t current,
                                         std::int32_t requested, bool show) noexcept;
  AurixonEditorPanels aurixon_editor_panels(const AurixonEditorFrame* frame, AurixonEditorMetrics metrics) noexcept;
  AurixonEditorRect aurixon_editor_window(std::int32_t available_width, std::int32_t available_height,
                                         float preferred_scale, std::int32_t base_width, std::int32_t base_height) noexcept;
  AurixonEffectsLayout aurixon_editor_effects(std::int32_t width, std::int32_t height, float scale,
                                             std::int32_t gutter, std::int32_t shadow, bool expanded) noexcept;
  std::int32_t aurixon_editor_voice_rows(std::uint32_t mask, std::int32_t oscillator_height,
                                        std::int32_t padding, std::int32_t width, const std::int32_t* knob_heights,
                                        AurixonEditorRect* rows) noexcept;
  AurixonVoiceRackLayout aurixon_editor_voice_rack(std::int32_t width, std::int32_t height,
                                                 std::int32_t padding, std::int32_t gutter,
                                                 std::int32_t shadow_width, std::int32_t oscillator_height) noexcept;
  void aurixon_dsp_accumulate_voice(float* destination, const float* source, std::size_t length,
                                  bool first) noexcept;
  void aurixon_dsp_fold_voices(float* buffer, std::size_t length) noexcept;
  void aurixon_dsp_limit(const float* input, float* output, std::size_t frames, std::size_t lanes,
                        float drive, float ceiling, float release, float* gain_state) noexcept;
  AurixonColorRetuner* aurixon_dsp_color_create() noexcept;
  void aurixon_dsp_color_destroy(AurixonColorRetuner* effect) noexcept;
  void aurixon_dsp_color_reset(AurixonColorRetuner* effect) noexcept;
  void aurixon_dsp_color_process(AurixonColorRetuner* effect, const float* input, float* output,
                                 const float* amount, std::size_t frames, std::size_t lanes,
                                 AurixonColorSettings settings) noexcept;
  std::int32_t aurixon_dsp_color_pitch_classes(std::int32_t root, std::int32_t scale, std::int32_t custom) noexcept;
  float aurixon_dsp_color_target_frequency(float frequency, std::int32_t mask, float fine) noexcept;
  void aurixon_dsp_gain_pan(const float* input, float* output, const float* volume, const float* pan,
                            std::size_t frames, std::size_t lanes) noexcept;
  float aurixon_dsp_wave_drive_shape(std::int32_t mode, float input) noexcept;
  void aurixon_dsp_wave_drive(const float* input, float* output, const float* drive, const float* mix,
                              std::size_t frames, std::size_t lanes, std::int32_t mode, float rate, float* dc) noexcept;
  AurixonFrequencyShifter* aurixon_dsp_frequency_shift_create() noexcept;
  AurixonStarin* aurixon_dsp_starin_create() noexcept;
  void aurixon_dsp_starin_destroy(AurixonStarin* effect) noexcept;
  void aurixon_dsp_starin_reset(AurixonStarin* effect) noexcept;
  void aurixon_dsp_starin_process(AurixonStarin* effect, const float* input, float* output,
                                 std::size_t frames, std::size_t lanes, AurixonStarinSettings settings) noexcept;
  AurixonAllpassPhase* aurixon_dsp_allpass_create() noexcept;
  void aurixon_dsp_allpass_destroy(AurixonAllpassPhase* effect) noexcept;
  void aurixon_dsp_allpass_reset(AurixonAllpassPhase* effect) noexcept;
  void aurixon_dsp_allpass_process(AurixonAllpassPhase* effect, const float* input, float* output,
                                  std::size_t frames, std::size_t lanes, AurixonAllpassSettings settings) noexcept;
  void aurixon_dsp_frequency_shift_destroy(AurixonFrequencyShifter* state) noexcept;
  void aurixon_dsp_frequency_shift_reset(AurixonFrequencyShifter* state) noexcept;
  void aurixon_dsp_frequency_shift(AurixonFrequencyShifter* state, const float* input, float* output,
                                    const float* shift, const float* mix, std::size_t frames,
                                    std::size_t lanes, float rate) noexcept;
  std::int32_t aurixon_dsp_scale_pitch_classes(std::int32_t root, std::int32_t scale) noexcept;
  std::size_t aurixon_dsp_chord_notes(std::int32_t note, std::int32_t mask, std::int32_t scale_root,
                                     std::int32_t scale, std::int32_t* notes) noexcept;
  std::size_t aurixon_dsp_arp_sequence(const std::int32_t* held, std::size_t held_count, std::int32_t mask,
                                      std::int32_t octaves, std::int32_t shape, std::int32_t* output,
                                      std::size_t capacity) noexcept;
  void aurixon_dsp_sample_playback(AurixonSampleLaneState* states, const AurixonSampleLane* lanes,
                                   AurixonSampleBlock block, const float* level, float* raw,
                                   float* output, float* phases) noexcept;
  float aurixon_dsp_sample_detect_root(const float* samples, std::size_t length, std::uint32_t rate) noexcept;
  AurixonSampleBuffers* aurixon_sample_buffers_create(const float* samples, std::size_t length) noexcept;
  const AurixonSampleLevel* aurixon_sample_buffers_levels(const AurixonSampleBuffers* buffers,
                                                        std::size_t* count) noexcept;
  void aurixon_sample_buffers_destroy(AurixonSampleBuffers* buffers) noexcept;
  void aurixon_dsp_oscillator_render(const AurixonOscBlock* block, const AurixonOscMix* mix,
                                     float* output) noexcept;
  void aurixon_osc_prepare_spectral_fft() noexcept;
  void aurixon_osc_render_spectrum(const AurixonSpectralJob* job, float* destination, std::size_t size) noexcept;
  void aurixon_osc_scale_control(float* values, std::size_t groups, std::size_t lanes,
                                std::int32_t kind, bool spectral, bool spread) noexcept;
  void aurixon_osc_prepare_control_track(float* current, float* previous, const float* amount, const float* spread,
                                       std::size_t groups, std::size_t lanes, std::size_t phase_updates,
                                       std::int32_t kind, bool spectral, float ratio) noexcept;
  void aurixon_osc_pitch_buffer(const AurixonOscPitchBlock* block, float* frequency, std::int32_t* phase) noexcept;
  void aurixon_osc_preview_warp(const float* wave, const std::int32_t* offset, float* output,
                               std::size_t frames, std::size_t lanes, std::int32_t kind, float depth) noexcept;
  void aurixon_wave_frame_forward(const float* samples, float* spectrum) noexcept;
  void aurixon_wave_frame_inverse(const float* spectrum, float* samples) noexcept;
  AurixonSpectrumDisplay* aurixon_spectrum_display_create() noexcept;
  void aurixon_spectrum_display_destroy(AurixonSpectrumDisplay* display) noexcept;
  void aurixon_spectrum_display_update(AurixonSpectrumDisplay* display, const float* samples, float* amplitudes,
                                       std::size_t length, float rate, float low, float high) noexcept;
  AurixonParameterKind aurixon_host_parameter_kind(const char* name, std::size_t length, bool has_value) noexcept;
  float aurixon_host_scale_value(float value, std::int32_t scale, bool invert, bool from_text) noexcept;
  float aurixon_host_parameter_normalize(float value, float min, float span, bool wave_drive) noexcept;
  float aurixon_host_parameter_denormalize(float normalized, float min, float span, bool indexed,
                                          bool wave_drive) noexcept;
}
