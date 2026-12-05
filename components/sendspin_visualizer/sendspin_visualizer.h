#pragma once

#include "esphome/core/defines.h"

#ifdef USE_SENDSPIN_VISUALIZER

#include "esphome/components/light/addressable_light.h"
#include "esphome/components/sendspin/sendspin_hub.h"
#include "esphome/core/color.h"
#include "esphome/core/component.h"
#include "esphome/core/version.h"

#include <sendspin/visualizer_role.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

// ESPHome 2026.12 has SendspinHub::set_visualizer() (esphome/esphome#19276) and sendspin-cpp 0.10, whose
// listener takes the spectrum as a span and the stream start as flags. On 2026.11 the component adds the
// role to the hub's client itself, from setup(), and overrides the callbacks sendspin-cpp 0.9 has. Remove
// this macro and every #else it guards once no node is built with 2026.11.
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2026, 12, 0)
#define SENDSPIN_VISUALIZER_HUB_ROLE
#include <span>
#endif

namespace esphome::sendspin_visualizer {

/// Most spectrum bands kept; matches MAX_SPECTRUM_BINS in __init__.py.
static constexpr uint8_t MAX_SPECTRUM_BINS = 64;
/// Most LEDs the effects draw; LEDs past this stay dark. Matches MAX_LEDS in __init__.py.
static constexpr uint16_t MAX_LEDS = 256;

/// Receives Sendspin visualizer data and draws it on an addressable light.
///
/// THREAD CONTEXT: the library calls the data callbacks (on_loudness, on_beat, on_peak and the
/// spectrum's) on its drain thread, display_offset ahead of each value's playback time; they only
/// store atomics. Stream start/end/clear, the getters and the render functions run on the main
/// loop.
///
/// Music Assistant sends loudness and the spectrum A-weighted, 0 to 1 linear in dB from -60 dB to
/// full scale, measured before the node's own volume, and already smoothed (an average of each
/// frame with the one before). The effects follow the practice of WLED's sound-reactive effects and
/// scottlawsonbc's audio-reactive-led-strip: one gain shared by all bands (so the spectrum keeps
/// its shape), a fixed tilt per band, a gate against noise, a fast attack and a slower release;
/// brightness and the current limit are applied after gamma, by the light (power_estimation).
class SendspinVisualizer : public sendspin_::SendspinChild, public sendspin::VisualizerRoleListener {
 public:
  void setup() override;
  void dump_config() override;

  void set_rate_max(uint16_t rate_max) { this->config_.stream.rate_max = rate_max; }
  void set_spectrum(uint8_t bins, uint16_t f_min, uint16_t f_max, sendspin::VisualizerSpectrumScale scale);
  /// dB added to each band before the shared gain, low band first; bands past the list get none.
  /// Evens out the bands' usual levels (Music Assistant's A-weighting leaves the bass far down).
  void set_band_tilt(const std::vector<float> &tilt_db);
  /// Lays the effects out on a grid of width x height LEDs instead of along a line. flip_x and flip_y:
  /// the first LED is at the right, or at the bottom. columns: the second LED is above or below the
  /// first, not beside it. serpentine: each row (or column) runs the other way from the one before.
  void set_matrix(uint8_t width, uint8_t height, bool flip_x, bool flip_y, bool columns, bool serpentine);
  void set_display_offset_ms(int32_t ms) { this->config_.display_offset_ms = ms; }
  void set_buffer_capacity(size_t bytes) { this->config_.support.buffer_capacity = bytes; }
  /// Completes the role's config and, on ESPHome 2026.12, hands it and this listener to the hub.
  /// Called from codegen after the setters: the hub registers the role in its setup().
  void register_role();

  /// True between the server's visualizer stream start and its end.
  bool is_streaming() const { return this->streaming_; }
  /// True when the stream carries beats. Music Assistant sends them only with its Smart Fades
  /// provider installed, and only for tracks it has analysed.
  bool has_beats() const { return this->has_beats_; }

  float loudness() const;
  /// Milliseconds since the last beat. While the stream has no beats: since the last kick (the
  /// lowest spectrum band jumping), or without a spectrum, since the last onset.
  uint32_t ms_since_beat() const;
  bool last_beat_was_downbeat() const { return this->has_beats_ && this->downbeat_.load(std::memory_order_relaxed); }
  /// Milliseconds since the last onset (a jump in energy, independent of the beat), and its strength.
  uint32_t ms_since_onset() const { return elapsed_ms_(this->onset_ms_.load(std::memory_order_relaxed)); }
  float onset_strength() const { return this->onset_strength_.load(std::memory_order_relaxed) / 255.0f; }
  /// Spectrum bands, low to high frequency, as the server sends them.
  uint8_t spectrum_size() const { return this->spectrum_size_.load(std::memory_order_relaxed); }
  float spectrum(uint8_t band) const;

  /// A bar per band, bass red on the left to treble blue, with a peak dot that falls a row every
  /// 250 ms; on a strip, one LED per band.
  void render_spectrum(light::AddressableLight &it);
  /// The music's colour (bass red, mids green, treble blue) at its loudness, appearing in the
  /// middle and moving out to the edges, fading as it goes (scottlawsonbc's Scroll).
  void render_ripple(light::AddressableLight &it);
  /// Red, green and blue reaching out from the middle as far as the bass, mids and treble are loud
  /// (scottlawsonbc's Energy).
  void render_energy(light::AddressableLight &it);
  /// A flash from the middle outwards on each beat, kick or onset, in the music's colour at that
  /// moment, over a glow that follows the loudness.
  void render_beat(light::AddressableLight &it);
  /// Red, green, blue and white, one per row from the top (on a strip, one per quarter from the first
  /// LED), with a dark dot that moves a quarter of a second per LED. On a matrix the dot reads along
  /// each row, top row first, if the matrix settings match the wiring.
  void render_matrix_test(light::AddressableLight &it);
  /// The LEDs in the order the data reaches them, whatever the matrix settings: the first LED red,
  /// the second green, the last blue, and a white dot stepping along the chain every 300 ms.
  void render_wiring_test(light::AddressableLight &it);

  // VisualizerRoleListener, drain thread
  void on_loudness(int64_t client_timestamp, uint16_t loudness) override;
  void on_beat(int64_t client_timestamp, bool downbeat) override;
  void on_peak(int64_t client_timestamp, uint8_t strength) override;
#ifdef SENDSPIN_VISUALIZER_HUB_ROLE
  void on_spectrum_bins(int64_t client_timestamp, std::span<const uint16_t> bins,
                        const sendspin::VisualizerSpectrumConfig &config) override;
#else
  void on_spectrum(int64_t client_timestamp, const std::vector<uint16_t> &bins) override;
#endif
  // VisualizerRoleListener, main loop
#ifdef SENDSPIN_VISUALIZER_HUB_ROLE
  void on_visualizer_stream_started(const sendspin::VisualizerStream &stream) override;
#else
  void on_visualizer_stream_start(const sendspin::ServerVisualizerStreamObject &stream) override;
#endif
  void on_visualizer_stream_end() override;
  void on_visualizer_stream_clear() override;

 protected:
  /// Linear red, green and blue, 0 to 1 each.
  struct Rgb {
    float r{0.0f};
    float g{0.0f};
    float b{0.0f};
  };

  /// What a stream start says, in a form both versions of the library's callback can fill.
  struct StreamStart {
    bool loudness{false};
    bool beat{false};
    bool f_peak{false};
    bool spectrum{false};
    bool peak{false};
    bool downbeats{false};
    uint16_t rate_max{0};
    /// Bands the spectrum starts with; each spectrum frame then says how many it has.
    uint8_t spectrum_bins{0};
  };
  /// Main loop: takes a stream start (a new stream, or a change to the running one).
  void stream_started_(const StreamStart &start);
  /// Drain thread: keeps a spectrum frame's bands and looks for a kick in the lowest.
  void store_spectrum_(int64_t client_timestamp, const uint16_t *bins, size_t count);

  /// Milliseconds since a stored millis() stamp; UINT32_MAX when nothing has been stored.
  static uint32_t elapsed_ms_(uint32_t stamp);
  /// Seconds since the previous render, capped so a stall does not jump the decays.
  float frame_seconds_();
  /// Moves the shared ceiling and each band's shown level on by dt; called once per frame.
  void update_levels_(float dt);
  /// The bass, mids and treble, 0 to 1, from the shown levels; with no spectrum, the loudness.
  Rgb band_groups_() const;
  /// The bass, mids and treble as red, green and blue, scaled so the strongest is at `level`.
  static Rgb music_color_(const Rgb &groups, float level);
  /// Each LED's distance from the middle, 0 for the innermost LEDs to 1 for the outermost.
  float distance_(int32_t i) const { return i < MAX_LEDS ? this->distance_table_[i] : 1.0f; }
  void build_distances_(int32_t size);
  /// Starts a flash on a new beat, kick or onset.
  void update_beat_(const Rgb &groups);
  /// The millis() stamp of the last beat, or of what stands in for beats (see ms_since_beat()).
  uint32_t beat_stamp_() const;
  /// Finds kicks in the lowest spectrum band.
  void detect_kick_(int64_t client_timestamp, float bass);
  /// LED index of grid cell (x, y), x counted from the left and y from the top.
  int32_t matrix_index_(uint8_t x, uint8_t y) const;
  /// A cell's distance from the grid's centre, 0 to 1 in the corners.
  float matrix_radius_(uint8_t x, uint8_t y) const;
  void log_stats_();
  /// Notes the brightest byte and the pixels with all three colours lit in a frame just drawn, for
  /// the stats log line.
  void note_frame_(light::AddressableLight &it);

  sendspin::VisualizerRoleConfig config_{};
  bool streaming_{false};
  bool has_beats_{false};
  // Grid layout; a width of 0 means a strip.
  uint8_t matrix_width_{0};
  uint8_t matrix_height_{0};
  bool flip_x_{false};
  bool flip_y_{false};
  bool columns_{false};
  bool serpentine_{false};
  std::array<float, MAX_SPECTRUM_BINS> tilt_db_{};

  // Written on the drain thread, read on the main loop.
  /// Bands in the spectrum: set at a stream start, then by each frame (the server may send fewer
  /// than asked for, and may change the number in a running stream).
  std::atomic<uint8_t> spectrum_size_{0};
  std::atomic<uint16_t> loudness_{0};
  std::atomic<uint32_t> beat_ms_{0};
  std::atomic<bool> downbeat_{false};
  std::atomic<uint32_t> onset_ms_{0};
  std::atomic<uint8_t> onset_strength_{0};
  std::array<std::atomic<uint16_t>, MAX_SPECTRUM_BINS> spectrum_{};
  std::atomic<uint32_t> loudness_count_{0};
  std::atomic<uint32_t> spectrum_count_{0};
  std::atomic<uint32_t> beat_count_{0};
  std::atomic<uint32_t> onset_count_{0};
  std::atomic<uint32_t> kick_ms_{0};
  std::atomic<uint32_t> kick_count_{0};

  // Kick detection, drain thread only.
  int64_t last_spectrum_us_{0};
  int64_t last_kick_us_{0};
  float bass_average_{0.0f};

  // Frame stats for the log, main loop only.
  uint32_t frames_{0};
  uint8_t brightest_byte_{0};
  uint32_t white_pixels_{0};
  uint32_t white_frames_{0};

  // Render state, main loop only.
  uint32_t last_render_ms_{0};
  /// The loudest band's level, tilted, in dB; the top of the window every band is shown in.
  float ceiling_db_{-40.0f};
  /// Each band 0 to 1 within the window, with the release applied.
  std::array<float, MAX_SPECTRUM_BINS> shown_{};
  /// The spectrum's peak dot per column (or band), 0 to 1, and when it was last pushed up.
  std::array<float, MAX_SPECTRUM_BINS> peak_dot_{};
  std::array<uint32_t, MAX_SPECTRUM_BINS> peak_dot_ms_{};
  std::array<float, MAX_LEDS> distance_table_{};
  int32_t distance_size_{-1};
  /// The music's colour over the last three quarters of a second, for the ripple.
  struct Sample {
    uint32_t ms{0};
    Rgb color;
  };
  std::array<Sample, 48> history_{};
  uint8_t history_head_{0};
  /// A flash: when it started, how bright, and in what colour.
  struct Flash {
    uint32_t start_ms{0};
    float peak{0.0f};
    Rgb color;
    /// Brightness delay_ms after the start, fading with a 180 ms time constant.
    float at(uint32_t now, float delay_ms) const;
  };
  Flash flash_{};
  Flash previous_flash_{};
  uint32_t last_beat_seen_{0};
  uint32_t last_kick_seen_{0};
  uint32_t last_onset_seen_{0};
};

}  // namespace esphome::sendspin_visualizer

#endif  // USE_SENDSPIN_VISUALIZER
