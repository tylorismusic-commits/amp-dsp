// amp-dsp — biquad.hpp
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace amp {

// RBJ cookbook biquad, used by side-chain shaping where the exact phase
// response does not matter but the magnitude does.  Coefficients are only
// recomputed when a control changes, never per sample.
struct Biquad {
  float b0 = 1.0f;
  float b1 = 0.0f;
  float b2 = 0.0f;
  float a1 = 0.0f;
  float a2 = 0.0f;

  float x1 = 0.0f;
  float x2 = 0.0f;
  float y1 = 0.0f;
  float y2 = 0.0f;

  void reset() noexcept {
    x1 = x2 = y1 = y2 = 0.0f;
    primed_ = false;
  }

  // Jump straight to the last requested coefficients (used when an amp or
  // preset switch already crossfades/clears the path).
  void snap() noexcept {
    b0 = tb0_;
    b1 = tb1_;
    b2 = tb2_;
    a1 = ta1_;
    a2 = ta2_;
  }

  inline float process(float x) noexcept {
    // Glide filter coefficients so a moving pot never steps the state
    // variables and produces zipper/scratch noise.
    if (primed_) {
      b0 += (tb0_ - b0) * smooth_;
      b1 += (tb1_ - b1) * smooth_;
      b2 += (tb2_ - b2) * smooth_;
      a1 += (ta1_ - a1) * smooth_;
      a2 += (ta2_ - a2) * smooth_;
    }
    const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    return y;
  }

  void lowShelf(float freq, float gainDb, float q, float sampleRate) noexcept {
    const float a = std::pow(10.0f, gainDb / 40.0f);
    const float w = omega(freq, sampleRate);
    const float cw = std::cos(w);
    const float alpha = std::sin(w) / (2.0f * std::max(q, 0.05f));
    const float twoSqrtAAlpha = 2.0f * std::sqrt(a) * alpha;

    const float b0n = a * ((a + 1.0f) - (a - 1.0f) * cw + twoSqrtAAlpha);
    const float b1n = 2.0f * a * ((a - 1.0f) - (a + 1.0f) * cw);
    const float b2n = a * ((a + 1.0f) - (a - 1.0f) * cw - twoSqrtAAlpha);
    const float a0n = (a + 1.0f) + (a - 1.0f) * cw + twoSqrtAAlpha;
    const float a1n = -2.0f * ((a - 1.0f) + (a + 1.0f) * cw);
    const float a2n = (a + 1.0f) + (a - 1.0f) * cw - twoSqrtAAlpha;
    set(b0n, b1n, b2n, a0n, a1n, a2n, sampleRate);
  }

  void highShelf(float freq, float gainDb, float q, float sampleRate) noexcept {
    const float a = std::pow(10.0f, gainDb / 40.0f);
    const float w = omega(freq, sampleRate);
    const float cw = std::cos(w);
    const float alpha = std::sin(w) / (2.0f * std::max(q, 0.05f));
    const float twoSqrtAAlpha = 2.0f * std::sqrt(a) * alpha;

    const float b0n = a * ((a + 1.0f) + (a - 1.0f) * cw + twoSqrtAAlpha);
    const float b1n = -2.0f * a * ((a - 1.0f) + (a + 1.0f) * cw);
    const float b2n = a * ((a + 1.0f) + (a - 1.0f) * cw - twoSqrtAAlpha);
    const float a0n = (a + 1.0f) - (a - 1.0f) * cw + twoSqrtAAlpha;
    const float a1n = 2.0f * ((a - 1.0f) - (a + 1.0f) * cw);
    const float a2n = (a + 1.0f) - (a - 1.0f) * cw - twoSqrtAAlpha;
    set(b0n, b1n, b2n, a0n, a1n, a2n, sampleRate);
  }

  void peak(float freq, float gainDb, float q, float sampleRate) noexcept {
    const float a = std::pow(10.0f, gainDb / 40.0f);
    const float w = omega(freq, sampleRate);
    const float cw = std::cos(w);
    const float alpha = std::sin(w) / (2.0f * std::max(q, 0.05f));

    const float b0n = 1.0f + alpha * a;
    const float b1n = -2.0f * cw;
    const float b2n = 1.0f - alpha * a;
    const float a0n = 1.0f + alpha / a;
    const float a1n = -2.0f * cw;
    const float a2n = 1.0f - alpha / a;
    set(b0n, b1n, b2n, a0n, a1n, a2n, sampleRate);
  }

  // Plain second-order low-pass and high-pass, for the Molot port's detector
  // and side-chain shaping.
  void lowPass(float freq, float q, float sampleRate) noexcept {
    const float w = omega(freq, sampleRate);
    const float cw = std::cos(w);
    const float alpha = std::sin(w) / (2.0f * std::max(q, 0.05f));
    const float b0n = (1.0f - cw) * 0.5f;
    const float b1n = 1.0f - cw;
    const float b2n = (1.0f - cw) * 0.5f;
    const float a0n = 1.0f + alpha;
    const float a1n = -2.0f * cw;
    const float a2n = 1.0f - alpha;
    set(b0n, b1n, b2n, a0n, a1n, a2n, sampleRate);
  }

  void highPass(float freq, float q, float sampleRate) noexcept {
    const float w = omega(freq, sampleRate);
    const float cw = std::cos(w);
    const float alpha = std::sin(w) / (2.0f * std::max(q, 0.05f));
    const float b0n = (1.0f + cw) * 0.5f;
    const float b1n = -(1.0f + cw);
    const float b2n = (1.0f + cw) * 0.5f;
    const float a0n = 1.0f + alpha;
    const float a1n = -2.0f * cw;
    const float a2n = 1.0f - alpha;
    set(b0n, b1n, b2n, a0n, a1n, a2n, sampleRate);
  }

private:
  static float omega(float freq, float sampleRate) noexcept {
    const float nyquist = 0.5f * sampleRate;
    freq = std::min(std::max(freq, 1.0f), nyquist * 0.98f);
    return 2.0f * 3.14159265358979f * freq / sampleRate;
  }

  void set(float b0n, float b1n, float b2n, float a0n, float a1n,
           float a2n, float sampleRate) noexcept {
    const float inv = 1.0f / a0n;
    tb0_ = b0n * inv;
    tb1_ = b1n * inv;
    tb2_ = b2n * inv;
    ta1_ = a1n * inv;
    ta2_ = a2n * inv;
    smooth_ = sampleRate > 0.0f
                  ? 1.0f - std::exp(-1.0f / (0.012f * sampleRate))
                  : 0.0f;
    if (!primed_) {
      b0 = tb0_;
      b1 = tb1_;
      b2 = tb2_;
      a1 = ta1_;
      a2 = ta2_;
      primed_ = true;
    }
  }

  float tb0_ = 1.0f, tb1_ = 0.0f, tb2_ = 0.0f, ta1_ = 0.0f, ta2_ = 0.0f;
  float smooth_ = 0.0f;
  bool primed_ = false;
};

// One-pole with the "settles to 95% in t" convention used by the reference
// implementation.  Returned directly usable as s += (target - s) * k.
inline float settleK(double ms, double sampleRate) noexcept {
  if (ms <= 0.0) {
    return 1.0f;  // instantaneous
  }
  const double k = 1.0 - std::pow(0.05, 1.0 / (sampleRate * ms * 0.001));
  return static_cast<float>(std::min(std::max(k, 0.0), 1.0));
}

} // namespace amp
