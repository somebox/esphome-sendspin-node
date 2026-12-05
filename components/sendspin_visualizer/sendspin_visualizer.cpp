#include "sendspin_visualizer.h"

#ifdef USE_SENDSPIN_VISUALIZER

#include "esphome/core/color.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <memory>

namespace esphome::sendspin_visualizer {

static const char *const TAG = "sendspin_visualizer";

namespace {

#ifndef SENDSPIN_VISUALIZER_HUB_ROLE
// ESPHome 2026.11's hub keeps its SendspinClient protected and never adds the visualizer role
// (2026.12 does: SendspinHub::set_visualizer(), esphome/esphome#19276).
// An explicit template instantiation may name a protected member, so this reaches the hub's
// client_ without changing the hub.
using ClientMember = std::unique_ptr<sendspin::SendspinClient> sendspin_::SendspinHub::*;
ClientMember hub_client_member();
template<ClientMember M> struct HubClientAccess {
  friend ClientMember hub_client_member() { return M; }
};
template struct HubClientAccess<&sendspin_::SendspinHub::client_>;
#endif

constexpr float U16_SCALE = 1.0f / 65535.0f;
// One dB on the 0-1 scale (60 dB across it).
constexpr float DB = 1.0f / 60.0f;

Color hsv(int hue, float value) {
  float r, g, b;
  hsv_to_rgb(hue % 360, 1.0f, clamp(value, 0.0f, 1.0f), r, g, b);
  return Color(static_cast<uint8_t>(r * 255.0f), static_cast<uint8_t>(g * 255.0f), static_cast<uint8_t>(b * 255.0f));
}

uint32_t stamp_now() { return std::max<uint32_t>(millis(), 1); }

}  // namespace

// --- Setup ----------------------------------------------------------------------------------

void SendspinVisualizer::set_spectrum(uint8_t bins, uint16_t f_min, uint16_t f_max,
                                      sendspin::VisualizerSpectrumScale scale) {
  this->config_.stream.spectrum = sendspin::VisualizerSpectrumConfig{
      .n_disp_bins = bins,
      .scale = scale,
      .f_min = f_min,
      .f_max = f_max,
  };
}

void SendspinVisualizer::set_band_tilt(const std::vector<float> &tilt_db) {
  for (size_t i = 0; i < tilt_db.size() && i < MAX_SPECTRUM_BINS; i++) {
    this->tilt_db_[i] = tilt_db[i];
  }
}

// THREAD CONTEXT: Main loop, from codegen: after the setters and before any component's setup()
void SendspinVisualizer::register_role() {
  auto &types = this->config_.stream.types;
  types = {sendspin::VisualizerDataType::LOUDNESS, sendspin::VisualizerDataType::BEAT,
           sendspin::VisualizerDataType::PEAK};
  if (this->config_.stream.spectrum.has_value()) {
    types.push_back(sendspin::VisualizerDataType::SPECTRUM);
  }
#ifdef SENDSPIN_VISUALIZER_HUB_ROLE
  // The hub keeps both pointers and adds the role to its client in its own setup().
  this->parent_->set_visualizer(this, &this->config_);
#endif
}

// THREAD CONTEXT: Main loop, after the hub's setup() made the client and before its loop() starts it
void SendspinVisualizer::setup() {
#ifndef SENDSPIN_VISUALIZER_HUB_ROLE
  auto &client = this->parent_->*hub_client_member();
  if (client == nullptr || client->is_started()) {
    ESP_LOGE(TAG, "The Sendspin client is missing or already started; the visualizer role must be added first");
    this->mark_failed();
    return;
  }
  client->add_visualizer(this->config_).set_listener(this);
#endif
  this->set_interval("stats", 10000, [this]() { this->log_stats_(); });
}

void SendspinVisualizer::dump_config() {
  const auto &spectrum = this->config_.stream.spectrum;
  ESP_LOGCONFIG(TAG,
                "Sendspin Visualizer:\n"
                "  Rate: %u frames/s\n"
                "  Spectrum: %u bands, %u-%u Hz\n"
                "  Display offset: %d ms\n"
                "  Buffer: %u bytes\n"
                "  Layout: %s",
                this->config_.stream.rate_max, spectrum.has_value() ? spectrum->n_disp_bins : 0,
                spectrum.has_value() ? spectrum->f_min : 0, spectrum.has_value() ? spectrum->f_max : 0,
                static_cast<int>(this->config_.display_offset_ms),
                static_cast<unsigned>(this->config_.support.buffer_capacity),
                this->matrix_width_ > 0 ? "matrix" : "strip");
  if (spectrum.has_value()) {
    std::string tilt;
    for (uint8_t b = 0; b < spectrum->n_disp_bins && b < MAX_SPECTRUM_BINS; b++) {
      char db[8];
      snprintf(db, sizeof(db), " %+.0f", this->tilt_db_[b]);
      tilt += db;
    }
    ESP_LOGCONFIG(TAG, "  Band tilt (dB):%s", tilt.c_str());
  }
  if (this->matrix_width_ > 0) {
    ESP_LOGCONFIG(TAG, "  Matrix: %ux%u, first LED %s %s, along the %s%s", this->matrix_width_, this->matrix_height_,
                  this->flip_y_ ? "bottom" : "top", this->flip_x_ ? "right" : "left",
                  this->columns_ ? "columns" : "rows", this->serpentine_ ? ", serpentine" : "");
  }
}

// --- Data from the library --------------------------------------------------------------------

// THREAD CONTEXT: drain thread
void SendspinVisualizer::on_loudness(int64_t /*client_timestamp*/, uint16_t loudness) {
  this->loudness_.store(loudness, std::memory_order_relaxed);
  this->loudness_count_.fetch_add(1, std::memory_order_relaxed);
}

// THREAD CONTEXT: drain thread
void SendspinVisualizer::on_beat(int64_t /*client_timestamp*/, bool downbeat) {
  this->downbeat_.store(downbeat, std::memory_order_relaxed);
  this->beat_ms_.store(stamp_now(), std::memory_order_relaxed);
  this->beat_count_.fetch_add(1, std::memory_order_relaxed);
}

// THREAD CONTEXT: drain thread
#ifdef SENDSPIN_VISUALIZER_HUB_ROLE
void SendspinVisualizer::on_spectrum_bins(int64_t client_timestamp, std::span<const uint16_t> bins,
                                          const sendspin::VisualizerSpectrumConfig & /*config*/) {
  this->store_spectrum_(client_timestamp, bins.data(), bins.size());
}
#else
void SendspinVisualizer::on_spectrum(int64_t client_timestamp, const std::vector<uint16_t> &bins) {
  this->store_spectrum_(client_timestamp, bins.data(), bins.size());
}
#endif

// THREAD CONTEXT: drain thread
void SendspinVisualizer::store_spectrum_(int64_t client_timestamp, const uint16_t *bins, size_t count) {
  const size_t n = std::min<size_t>(count, MAX_SPECTRUM_BINS);
  for (size_t i = 0; i < n; i++) {
    this->spectrum_[i].store(bins[i], std::memory_order_relaxed);
  }
  // A frame has as many bands as its stream has now, which a stream start doesn't always say.
  this->spectrum_size_.store(n, std::memory_order_relaxed);
  this->spectrum_count_.fetch_add(1, std::memory_order_relaxed);
  if (n > 0) {
    this->detect_kick_(client_timestamp, bins[0] * U16_SCALE);
  }
}

// THREAD CONTEXT: drain thread (from store_spectrum_)
void SendspinVisualizer::detect_kick_(int64_t client_timestamp, float bass) {
  // A kick is the lowest band jumping 4 dB above its average of the last 0.4 s, at least 250 ms
  // after the last one (up to 240 a minute), and above -50 dB so silence doesn't trigger it. The
  // spectrum is A-weighted, which puts a kick drum's 50-100 Hz 20-30 dB down, hence the low floor.
  constexpr float RISE = 4.0f * DB;
  constexpr float FLOOR = 10.0f * DB;
  constexpr int64_t MIN_GAP_US = 250000;
  const float dt = this->last_spectrum_us_ == 0 ? 0.033f : (client_timestamp - this->last_spectrum_us_) / 1e6f;
  this->last_spectrum_us_ = client_timestamp;
  if (bass > FLOOR && bass - this->bass_average_ > RISE && client_timestamp - this->last_kick_us_ >= MIN_GAP_US) {
    this->last_kick_us_ = client_timestamp;
    this->kick_ms_.store(stamp_now(), std::memory_order_relaxed);
    this->kick_count_.fetch_add(1, std::memory_order_relaxed);
  }
  this->bass_average_ += (1.0f - std::exp(-clamp(dt, 0.0f, 0.5f) / 0.4f)) * (bass - this->bass_average_);
}

// THREAD CONTEXT: drain thread
void SendspinVisualizer::on_peak(int64_t /*client_timestamp*/, uint8_t strength) {
  this->onset_strength_.store(strength, std::memory_order_relaxed);
  this->onset_ms_.store(stamp_now(), std::memory_order_relaxed);
  this->onset_count_.fetch_add(1, std::memory_order_relaxed);
}

// THREAD CONTEXT: main loop
#ifdef SENDSPIN_VISUALIZER_HUB_ROLE
void SendspinVisualizer::on_visualizer_stream_started(const sendspin::VisualizerStream &stream) {
  // The start names the types only. The spectrum starts with the bands asked for; its frames say
  // how many the server sends.
  const auto &asked = this->config_.stream.spectrum;
  this->stream_started_(StreamStart{
      .loudness = stream.loudness,
      .beat = stream.beat,
      .f_peak = stream.f_peak,
      .spectrum = stream.spectrum,
      .peak = stream.peak,
      .downbeats = stream.tracks_downbeats,
      .rate_max = stream.rate_max,
      .spectrum_bins = stream.spectrum && asked.has_value() ? asked->n_disp_bins : uint8_t{0},
  });
}
#else
void SendspinVisualizer::on_visualizer_stream_start(const sendspin::ServerVisualizerStreamObject &stream) {
  StreamStart start{
      .downbeats = stream.tracks_downbeats,
      .rate_max = stream.rate_max,
      .spectrum_bins = stream.spectrum.has_value() ? stream.spectrum->n_disp_bins : uint8_t{0},
  };
  for (auto type : stream.types) {
    switch (type) {
      case sendspin::VisualizerDataType::LOUDNESS:
        start.loudness = true;
        break;
      case sendspin::VisualizerDataType::BEAT:
        start.beat = true;
        break;
      case sendspin::VisualizerDataType::F_PEAK:
        start.f_peak = true;
        break;
      case sendspin::VisualizerDataType::SPECTRUM:
        start.spectrum = true;
        break;
      case sendspin::VisualizerDataType::PEAK:
        start.peak = true;
        break;
    }
  }
  this->stream_started_(start);
}
#endif

// THREAD CONTEXT: main loop
void SendspinVisualizer::stream_started_(const StreamStart &start) {
  const uint8_t bands = start.spectrum ? std::min<uint8_t>(start.spectrum_bins, MAX_SPECTRUM_BINS) : 0;
  this->has_beats_ = start.beat;
  this->spectrum_size_.store(bands, std::memory_order_relaxed);
  this->streaming_ = true;
  ESP_LOGI(TAG, "Stream started:%s%s%s%s%s; %u frames/s, %u spectrum bands, downbeats %s",
           start.loudness ? " loudness" : "", start.beat ? " beat" : "", start.f_peak ? " f_peak" : "",
           start.spectrum ? " spectrum" : "", start.peak ? " peak" : "", start.rate_max, bands,
           YESNO(start.downbeats));
}

// THREAD CONTEXT: main loop
void SendspinVisualizer::on_visualizer_stream_end() {
  ESP_LOGI(TAG, "Stream ended");
  this->on_visualizer_stream_clear();
  this->streaming_ = false;
}

// THREAD CONTEXT: main loop
void SendspinVisualizer::on_visualizer_stream_clear() {
  this->loudness_.store(0, std::memory_order_relaxed);
  for (auto &bin : this->spectrum_) {
    bin.store(0, std::memory_order_relaxed);
  }
}

void SendspinVisualizer::log_stats_() {
  const uint32_t loudness = this->loudness_count_.exchange(0, std::memory_order_relaxed);
  const uint32_t spectrum = this->spectrum_count_.exchange(0, std::memory_order_relaxed);
  const uint32_t beats = this->beat_count_.exchange(0, std::memory_order_relaxed);
  const uint32_t onsets = this->onset_count_.exchange(0, std::memory_order_relaxed);
  const uint32_t kicks = this->kick_count_.exchange(0, std::memory_order_relaxed);
  if (!this->streaming_ && loudness == 0 && spectrum == 0) {
    return;
  }
  if (this->frames_ > 0) {
    ESP_LOGD(TAG,
             "Last 10 s drawn: %" PRIu32 " frames, brightest byte %u, %" PRIu32 " frames with a pixel in all three "
             "colours (%" PRIu32 " pixels)",
             this->frames_, this->brightest_byte_, this->white_frames_, this->white_pixels_);
    this->frames_ = 0;
    this->brightest_byte_ = 0;
    this->white_pixels_ = 0;
    this->white_frames_ = 0;
  }
  ESP_LOGD(TAG,
           "Last 10 s: %" PRIu32 " loudness, %" PRIu32 " spectrum, %" PRIu32 " beats, %" PRIu32 " onsets, %" PRIu32
           " kicks; loudness now %.0f dB",
           loudness, spectrum, beats, onsets, kicks, this->loudness() * 60.0f - 60.0f);
}

void SendspinVisualizer::note_frame_(light::AddressableLight &it) {
  uint32_t white = 0;
  for (int32_t i = 0; i < it.size(); i++) {
    const auto led = it[i];
    const uint8_t r = led.get_red_raw();
    const uint8_t g = led.get_green_raw();
    const uint8_t b = led.get_blue_raw();
    this->brightest_byte_ = std::max({this->brightest_byte_, r, g, b});
    if (r > 0 && g > 0 && b > 0) {
      white++;
    }
  }
  this->frames_++;
  this->white_pixels_ += white;
  if (white > 0) {
    this->white_frames_++;
  }
}

// --- Getters --------------------------------------------------------------------------------

uint32_t SendspinVisualizer::elapsed_ms_(uint32_t stamp) { return stamp == 0 ? UINT32_MAX : millis() - stamp; }

float SendspinVisualizer::loudness() const { return this->loudness_.load(std::memory_order_relaxed) * U16_SCALE; }

uint32_t SendspinVisualizer::ms_since_beat() const { return elapsed_ms_(this->beat_stamp_()); }

uint32_t SendspinVisualizer::beat_stamp_() const {
  if (this->has_beats_) {
    return this->beat_ms_.load(std::memory_order_relaxed);
  }
  if (this->spectrum_size() > 0) {
    return this->kick_ms_.load(std::memory_order_relaxed);
  }
  return this->onset_ms_.load(std::memory_order_relaxed);
}

float SendspinVisualizer::spectrum(uint8_t band) const {
  if (band >= this->spectrum_size()) {
    return 0.0f;
  }
  return this->spectrum_[band].load(std::memory_order_relaxed) * U16_SCALE;
}

// --- Layout -------------------------------------------------------------------------------

void SendspinVisualizer::set_matrix(uint8_t width, uint8_t height, bool flip_x, bool flip_y, bool columns,
                                    bool serpentine) {
  this->matrix_width_ = width;
  this->matrix_height_ = height;
  this->flip_x_ = flip_x;
  this->flip_y_ = flip_y;
  this->columns_ = columns;
  this->serpentine_ = serpentine;
}

int32_t SendspinVisualizer::matrix_index_(uint8_t x, uint8_t y) const {
  const uint8_t w = this->matrix_width_;
  const uint8_t h = this->matrix_height_;
  // Count from the corner the first LED is in.
  const uint8_t across = this->flip_x_ ? w - 1 - x : x;
  const uint8_t down = this->flip_y_ ? h - 1 - y : y;
  if (this->columns_) {
    const uint8_t along = this->serpentine_ && (across % 2) ? h - 1 - down : down;
    return across * h + along;
  }
  const uint8_t along = this->serpentine_ && (down % 2) ? w - 1 - across : across;
  return down * w + along;
}

float SendspinVisualizer::matrix_radius_(uint8_t x, uint8_t y) const {
  const float cx = (this->matrix_width_ - 1) / 2.0f;
  const float cy = (this->matrix_height_ - 1) / 2.0f;
  const float corner = std::hypot(cx, cy);
  return corner > 0.0f ? std::hypot(x - cx, y - cy) / corner : 0.0f;
}

void SendspinVisualizer::build_distances_(int32_t size) {
  this->distance_size_ = size;
  const int32_t leds = std::min<int32_t>(size, MAX_LEDS);
  std::fill(this->distance_table_.begin(), this->distance_table_.end(), 1.0f);
  if (this->matrix_width_ > 0) {
    for (uint8_t y = 0; y < this->matrix_height_; y++) {
      for (uint8_t x = 0; x < this->matrix_width_; x++) {
        const int32_t i = this->matrix_index_(x, y);
        if (i < leds) {
          this->distance_table_[i] = this->matrix_radius_(x, y);
        }
      }
    }
  } else {
    const float half = (leds - 1) / 2.0f;
    for (int32_t i = 0; i < leds; i++) {
      this->distance_table_[i] = half > 0.0f ? std::fabs(i - half) / half : 0.0f;
    }
  }
  // Stretch so the innermost LEDs (the middle four of a 4x4) are at 0 and the outermost at 1.
  float lo = 1.0f;
  float hi = 0.0f;
  for (int32_t i = 0; i < leds; i++) {
    lo = std::min(lo, this->distance_table_[i]);
    hi = std::max(hi, this->distance_table_[i]);
  }
  for (int32_t i = 0; i < leds; i++) {
    this->distance_table_[i] = hi > lo ? (this->distance_table_[i] - lo) / (hi - lo) : 0.0f;
  }
}

// --- Levels -------------------------------------------------------------------------------

float SendspinVisualizer::frame_seconds_() {
  const uint32_t now = millis();
  const float dt = this->last_render_ms_ == 0 ? 0.016f : (now - this->last_render_ms_) / 1000.0f;
  this->last_render_ms_ = now;
  return clamp(dt, 0.0f, 0.1f);
}

void SendspinVisualizer::update_levels_(float dt) {
  // One gain for every band, as in WLED's and scottlawsonbc's effects, so the spectrum keeps its
  // shape: each band, after its tilt, is shown within a 24 dB window whose top follows the loudest
  // band, rising at once and falling 2.5 dB a second, and never below -40 dB, so a quiet passage
  // doesn't fill the LEDs with noise. Bands under -50 dB (before the tilt) are gated off. Music
  // Assistant already smooths each band over about 65 ms on the way up; the shown level falls with
  // a 120 ms time constant. With the tilt the 4x4's columns used their full height on recorded
  // music: the bass column 0 to 4 rows in 14/26/29/23/8% of frames.
  constexpr float WINDOW_DB = 24.0f;
  constexpr float FALL_DB_PER_S = 2.5f;
  constexpr float MIN_CEILING_DB = -40.0f;
  constexpr float GATE_DB = -50.0f;
  constexpr float GATED = -1000.0f;
  constexpr float RELEASE_S = 0.12f;
  const uint8_t bands = this->streaming_ ? this->spectrum_size() : 0;
  std::array<float, MAX_SPECTRUM_BINS> tilted{};
  float loudest = MIN_CEILING_DB;
  for (uint8_t b = 0; b < bands; b++) {
    const float db = this->spectrum(b) * 60.0f - 60.0f;
    tilted[b] = db < GATE_DB ? GATED : db + this->tilt_db_[b];
    loudest = std::max(loudest, tilted[b]);
  }
  this->ceiling_db_ = std::max(loudest, this->ceiling_db_ - FALL_DB_PER_S * dt);
  const float floor_db = this->ceiling_db_ - WINDOW_DB;
  const float release = std::exp(-dt / RELEASE_S);
  for (uint8_t b = 0; b < MAX_SPECTRUM_BINS; b++) {
    const float target = b < bands ? clamp((tilted[b] - floor_db) / WINDOW_DB, 0.0f, 1.0f) : 0.0f;
    this->shown_[b] = std::max(target, this->shown_[b] * release);
  }
}

SendspinVisualizer::Rgb SendspinVisualizer::band_groups_() const {
  const uint8_t n = this->streaming_ ? this->spectrum_size() : 0;
  if (n == 0) {
    // No spectrum: the loudness in the same 24 dB window below -26 dB, on all three.
    const float v = this->streaming_ ? clamp((this->loudness() - 10.0f * DB) / (24.0f * DB), 0.0f, 1.0f) : 0.0f;
    return Rgb{v, v, v};
  }
  // The lowest quarter of the bands is the bass, the top quarter the treble, the rest the mids; with
  // 4 bands, one, two and one.
  const uint8_t quarter = std::max<uint8_t>(1, n / 4);
  const uint8_t treble_start = std::max<uint8_t>(quarter, n - quarter);
  Rgb groups;
  bool has_mids = false;
  for (uint8_t b = 0; b < n; b++) {
    const float v = this->shown_[b];
    if (b < quarter) {
      groups.r = std::max(groups.r, v);
    } else if (b >= treble_start) {
      groups.b = std::max(groups.b, v);
    } else {
      groups.g = std::max(groups.g, v);
      has_mids = true;
    }
  }
  if (treble_start >= n) {
    groups.b = groups.r;
  }
  if (!has_mids) {
    groups.g = std::max(groups.r, groups.b);
  }
  return groups;
}

SendspinVisualizer::Rgb SendspinVisualizer::music_color_(const Rgb &groups, float level) {
  // No squaring for contrast as scottlawsonbc does: the light's gamma (2.8) already pulls the weaker
  // colours down, and the mix keeps a hue between them (bass and mids give yellow).
  const float strongest = std::max({groups.r, groups.g, groups.b});
  if (strongest < 0.001f) {
    return Rgb{};
  }
  const float scale = level / strongest;
  return Rgb{groups.r * scale, groups.g * scale, groups.b * scale};
}

// --- Effects --------------------------------------------------------------------------------

namespace {

Color to_color(float r, float g, float b) {
  return Color(static_cast<uint8_t>(clamp(r, 0.0f, 1.0f) * 255.0f + 0.5f),
               static_cast<uint8_t>(clamp(g, 0.0f, 1.0f) * 255.0f + 0.5f),
               static_cast<uint8_t>(clamp(b, 0.0f, 1.0f) * 255.0f + 0.5f));
}

/// Red for the bass, through yellow and green, to blue for the treble.
int band_hue(int32_t index, int32_t count) { return count > 1 ? 220 * index / (count - 1) : 0; }

}  // namespace

void SendspinVisualizer::render_spectrum(light::AddressableLight &it) {
  const float dt = this->frame_seconds_();
  this->update_levels_(dt);
  const uint8_t bands = this->streaming_ ? this->spectrum_size() : 0;
  const int32_t size = it.size();
  it.all() = Color::BLACK;

  if (this->matrix_width_ > 0) {
    // A bar per band rising from the bottom row, bass on the left; the top LED of a bar is lit as
    // far as the level reaches into it. The peak dot holds 300 ms, then falls a row every 250 ms.
    const uint8_t w = this->matrix_width_;
    const uint8_t h = this->matrix_height_;
    const uint32_t now = millis();
    const Color marker(180, 180, 180);
    for (uint8_t x = 0; x < w; x++) {
      const float level = bands > 0 ? this->shown_[x * bands / w] : 0.0f;
      float &dot = this->peak_dot_[x];
      if (level >= dot) {
        dot = level;
        this->peak_dot_ms_[x] = now;
      } else if (now - this->peak_dot_ms_[x] > 300) {
        dot = std::max(0.0f, dot - dt * 4.0f / h);
      }
      const int hue = band_hue(x, w);
      const float lit = level * h;
      for (uint8_t row = 0; row < h; row++) {
        const int32_t i = this->matrix_index_(x, h - 1 - row);
        if (i < size) {
          it[i] = hsv(hue, clamp(lit - row, 0.0f, 1.0f));
        }
      }
      const int dot_row = static_cast<int>(dot * h - 0.001f);
      if (dot > 0.1f && dot_row < h && lit < dot_row + 0.5f) {
        const int32_t i = this->matrix_index_(x, h - 1 - dot_row);
        if (i < size) {
          it[i] = marker;
        }
      }
    }
    this->note_frame_(it);
    return;
  }

  // One LED per band, stretched or squeezed to the strip.
  const int32_t leds = std::min<int32_t>(size, MAX_LEDS);
  for (int32_t i = 0; i < leds; i++) {
    const float level = bands > 0 ? this->shown_[i * bands / leds] : 0.0f;
    it[i] = hsv(band_hue(i, leds), level);
  }
  this->note_frame_(it);
}

void SendspinVisualizer::render_ripple(light::AddressableLight &it) {
  // scottlawsonbc's Scroll: the newest colour in the middle, older ones further out. It takes 240 ms
  // to reach the outermost LEDs, fading to half on the way.
  constexpr float SPAN_MS = 240.0f;
  constexpr float FADE_MS = 350.0f;
  this->update_levels_(this->frame_seconds_());
  const uint32_t now = millis();
  const Rgb groups = this->band_groups_();
  this->history_head_ = (this->history_head_ + 1) % this->history_.size();
  this->history_[this->history_head_] =
      Sample{now, music_color_(groups, std::max({groups.r, groups.g, groups.b}))};

  const int32_t size = it.size();
  if (size != this->distance_size_) {
    this->build_distances_(size);
  }
  it.all() = Color::BLACK;
  const int32_t leds = std::min<int32_t>(size, MAX_LEDS);
  for (int32_t i = 0; i < leds; i++) {
    const float delay_ms = this->distance_(i) * SPAN_MS;
    // The newest colour at least delay_ms old.
    for (size_t k = 0; k < this->history_.size(); k++) {
      const Sample &sample = this->history_[(this->history_head_ + this->history_.size() - k) % this->history_.size()];
      if (sample.ms == 0) {
        break;
      }
      if (now - sample.ms >= delay_ms) {
        const float fade = std::exp(-delay_ms / FADE_MS);
        it[i] = to_color(sample.color.r * fade, sample.color.g * fade, sample.color.b * fade);
        break;
      }
    }
  }
  this->note_frame_(it);
}

void SendspinVisualizer::render_energy(light::AddressableLight &it) {
  // scottlawsonbc's Energy: each of bass (red), mids (green) and treble (blue) reaches from the
  // middle outwards as far as it is loud, brighter the louder it is; a full band reaches the corners.
  this->update_levels_(this->frame_seconds_());
  const Rgb groups = this->band_groups_();
  const int32_t size = it.size();
  if (size != this->distance_size_) {
    this->build_distances_(size);
  }
  auto reach = [](float level, float distance) { return clamp((1.25f * level - distance) / 0.25f, 0.0f, 1.0f); };
  it.all() = Color::BLACK;
  const int32_t leds = std::min<int32_t>(size, MAX_LEDS);
  for (int32_t i = 0; i < leds; i++) {
    const float d = this->distance_(i);
    it[i] = to_color(groups.r * reach(groups.r, d), groups.g * reach(groups.g, d), groups.b * reach(groups.b, d));
  }
  this->note_frame_(it);
}

void SendspinVisualizer::update_beat_(const Rgb &groups) {
  // Flashes on Music Assistant's beats when it sends them, on kicks in the bass band, and on its
  // onsets (scaled by their strength), at most one every 100 ms.
  if (!this->streaming_) {
    return;
  }
  float peak = 0.0f;
  if (this->has_beats_) {
    const uint32_t stamp = this->beat_ms_.load(std::memory_order_relaxed);
    if (stamp != 0 && stamp != this->last_beat_seen_) {
      this->last_beat_seen_ = stamp;
      peak = this->last_beat_was_downbeat() ? 1.0f : 0.8f;
    }
  }
  const uint32_t kick = this->kick_ms_.load(std::memory_order_relaxed);
  if (this->spectrum_size() > 0 && kick != 0 && kick != this->last_kick_seen_) {
    this->last_kick_seen_ = kick;
    peak = std::max(peak, this->has_beats_ ? 0.6f : 1.0f);
  }
  const uint32_t onset = this->onset_ms_.load(std::memory_order_relaxed);
  if (onset != 0 && onset != this->last_onset_seen_) {
    this->last_onset_seen_ = onset;
    peak = std::max(peak, 0.35f + 0.65f * this->onset_strength());
  }
  const uint32_t now = millis();
  if (peak <= 0.0f || (this->flash_.start_ms != 0 && now - this->flash_.start_ms < 100)) {
    return;
  }
  Rgb color = music_color_(groups, 1.0f);
  if (std::max({color.r, color.g, color.b}) < 0.001f) {
    color = Rgb{1.0f, 0.4f, 0.0f};
  }
  this->previous_flash_ = this->flash_;
  this->flash_ = Flash{now, peak, color};
}

float SendspinVisualizer::Flash::at(uint32_t now, float delay_ms) const {
  if (this->start_ms == 0) {
    return 0.0f;
  }
  const float age_ms = static_cast<int32_t>(now - this->start_ms) - delay_ms;
  return age_ms < 0.0f ? 0.0f : this->peak * std::exp(-age_ms / 180.0f);
}

void SendspinVisualizer::render_beat(light::AddressableLight &it) {
  // Each flash spreads from the middle and reaches the outermost LEDs 120 ms later, over a glow in
  // the music's colour at 15% of its level.
  constexpr float SPREAD_MS = 120.0f;
  this->update_levels_(this->frame_seconds_());
  const Rgb groups = this->band_groups_();
  this->update_beat_(groups);
  const Rgb glow = music_color_(groups, 0.15f * std::max({groups.r, groups.g, groups.b}));
  const uint32_t now = millis();
  const int32_t size = it.size();
  if (size != this->distance_size_) {
    this->build_distances_(size);
  }
  it.all() = Color::BLACK;
  const int32_t leds = std::min<int32_t>(size, MAX_LEDS);
  for (int32_t i = 0; i < leds; i++) {
    const float delay_ms = this->distance_(i) * SPREAD_MS;
    const float current = this->flash_.at(now, delay_ms);
    const float previous = this->previous_flash_.at(now, delay_ms);
    // The wave of a new flash replaces the old one's tail as it passes.
    const Flash &flash = current >= previous ? this->flash_ : this->previous_flash_;
    const float v = std::max(current, previous);
    it[i] = to_color(glow.r + flash.color.r * v, glow.g + flash.color.g * v, glow.b + flash.color.b * v);
  }
  this->note_frame_(it);
}

void SendspinVisualizer::render_matrix_test(light::AddressableLight &it) {
  // Red, green, blue and white, one per row (or per quarter of a strip) from the top; a dark dot
  // moves a quarter of a second per LED.
  static const Color COLORS[] = {Color(255, 0, 0), Color(0, 255, 0), Color(0, 0, 255), Color(255, 255, 255)};
  const uint32_t step = millis() / 250;
  const int32_t size = it.size();
  it.all() = Color::BLACK;

  if (this->matrix_width_ > 0) {
    // The dot reads along each row, top row first.
    const uint8_t w = this->matrix_width_;
    const uint8_t h = this->matrix_height_;
    const uint32_t dot = step % (w * h);
    for (uint8_t y = 0; y < h; y++) {
      for (uint8_t x = 0; x < w; x++) {
        const int32_t i = this->matrix_index_(x, y);
        if (i < size && y * w + x != dot) {
          it[i] = COLORS[y * 4 / h];
        }
      }
    }
    this->note_frame_(it);
    return;
  }

  // The dot runs along the strip from the first LED.
  for (int32_t i = 0; i < size; i++) {
    if (i != static_cast<int32_t>(step % size)) {
      it[i] = COLORS[i * 4 / size];
    }
  }
  this->note_frame_(it);
}

void SendspinVisualizer::render_wiring_test(light::AddressableLight &it) {
  const int32_t size = it.size();
  it.all() = Color::BLACK;
  if (size == 0) {
    return;
  }
  it[0] = Color(255, 0, 0);
  if (size > 1) {
    it[1] = Color(0, 255, 0);
  }
  if (size > 2) {
    it[size - 1] = Color(0, 0, 255);
  }
  it[(millis() / 300) % size] = Color(255, 255, 255);
  this->note_frame_(it);
}

}  // namespace esphome::sendspin_visualizer

#endif  // USE_SENDSPIN_VISUALIZER
