// amp-dsp — three-amp engine
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signal path: input trim → pre high-pass → pre focus → bright cap → gain →
// tube stages → tone stack → makeup → DC block → power amp (2x or 4x
// oversampled) → post body/focus → presence/resonance → master → air → DC
// block → two-slot cab.  The post body/focus filters sit after the power amp
// so they shape the final voice instead of being re-saturated by it.  The
// engine is deliberately one block of stereo processing: the surrounding
// suite adds the pitch, gate, boost, wah and time effects.

#pragma once

#include <algorithm>
#include <cmath>

#include "amp/biquad.hpp"
#include "amp/cab_section.hpp"
#include "amp/common.hpp"
#include "amp/oversample.hpp"
#include "amp/power_amp.hpp"
#include "amp/recipe.hpp"
#include "amp/tone_stack.hpp"
#include "amp/tube_stage.hpp"

namespace amp {

struct Controls {
  AmpId amp = AmpId::Twin;
  bool bypass = false;
  bool cabBypass = false;
  bool bright = false;
  bool hq = false;

  float inputDb = 0.0f;
  float gain = 0.5f;
  float bass = 0.5f;
  float mid = 0.5f;
  float treble = 0.5f;
  float presence = 0.5f;
  float resonance = 0.5f;
  float master = 0.55f;
  float output = 0.5f;

  CabSlotConfig cab[2];
};

struct Meters {
  float inPeak = 0.0f;
  float outPeak = 0.0f;
};

class Engine {
public:
  void prepare(double sampleRate) noexcept {
    sr_ = sampleRate > 0.0 ? static_cast<float>(sampleRate) : 48000.0f;
    for (auto& stage : stages_) stage.prepare(StageSpec{}, sr_);
    for (auto& f : preTight_) f.highPass(30.0f, 0.707f, sr_);
    for (auto& f : preFocus_) f.peak(1200.0f, 0.0f, 0.8f, sr_);
    for (auto& f : preBright_) f.highShelf(2500.0f, 0.0f, 0.7f, sr_);
    for (auto& f : postBody_) f.peak(320.0f, 0.0f, 0.9f, sr_);
    for (auto& f : postFocus_) f.peak(1400.0f, 0.0f, 0.8f, sr_);
    for (auto& f : presence_) f.highShelf(2600.0f, 0.0f, 0.7f, sr_);
    for (auto& f : presenceHi_) f.highShelf(7000.0f, 0.0f, 0.7f, sr_);
    for (auto& f : resonance_) f.lowShelf(120.0f, 0.0f, 0.7f, sr_);
    for (auto& f : air_) f.highShelf(5000.0f, 0.0f, 0.7f, sr_);
    for (auto& f : dcPre_) f.highPass(12.0f, 0.707f, sr_);
    for (auto& f : dcPost_) f.highPass(18.0f, 0.707f, sr_);
    for (auto& t : tone_) t.set(toneStackSpec(ToneStackKind::Bassman), 0.5f,
                                0.5f, 0.5f, sr_);
    cab_.prepare(maxTaps_, sr_);
    cabReady_ = false;
    switchOutStep_ = 1.0f / std::max(1.0f, 0.015f * sr_);
    switchInStep_ = 1.0f / std::max(1.0f, 0.040f * sr_);
    switchHoldSamples_ = std::max(1, static_cast<int>(0.020f * sr_));
    switchGain_ = 1.0f;
    switchHold_ = 0;
    fadeDir_ = 0;
    pendingAmp_ = -1;

    powerOs_ = 2;
    preparePower();
    applyAmp(AmpId::Twin, true);
    applyControls(true);
    reset();
  }

  void reset() noexcept {
    for (auto& stage : stages_) stage.reset();
    for (auto& t : tone_) t.reset();
    for (auto& f : preTight_) f.reset();
    for (auto& f : preFocus_) f.reset();
    for (auto& f : preBright_) f.reset();
    for (auto& f : postBody_) f.reset();
    for (auto& f : postFocus_) f.reset();
    for (auto& f : presence_) f.reset();
    for (auto& f : presenceHi_) f.reset();
    for (auto& f : resonance_) f.reset();
    for (auto& f : air_) f.reset();
    for (auto& f : dcPre_) f.reset();
    for (auto& f : dcPost_) f.reset();
    os1_[0].reset();
    os1_[1].reset();
    os2_[0].reset();
    os2_[1].reset();
    power_[0].reset();
    power_[1].reset();
    cab_.reset();
    inputSmooth_.reset(controls_.inputDb);
    masterSmooth_.reset(controls_.master);
    outputSmooth_.reset(controls_.output);
    preGainSmooth_.snap();
    switchGain_ = 1.0f;
    switchHold_ = 0;
    fadeDir_ = 0;
    pendingAmp_ = -1;
  }

  bool loadCabs(const std::string& dir) noexcept {
    cabReady_ = cabLib_.load(dir, sr_);
    for (int i = 0; i < 2; ++i) lastCabSet_[i] = -2;
    refreshCabIRs();
    return cabReady_;
  }

  bool cabReady() const noexcept { return cabReady_; }
  CabLibrary& cabLibrary() noexcept { return cabLib_; }
  const CabLibrary& cabLibrary() const noexcept { return cabLib_; }

  void setControls(const Controls& c) noexcept {
    const bool cabChanged =
        c.cab[0].set != controls_.cab[0].set ||
        c.cab[0].mic != controls_.cab[0].mic ||
        c.cab[0].phase != controls_.cab[0].phase ||
        c.cab[0].bypass != controls_.cab[0].bypass ||
        c.cab[1].set != controls_.cab[1].set ||
        c.cab[1].mic != controls_.cab[1].mic ||
        c.cab[1].phase != controls_.cab[1].phase ||
        c.cab[1].bypass != controls_.cab[1].bypass ||
        c.cabBypass != controls_.cabBypass;
    const bool ampChanged = c.amp != currentAmp_;
    const bool hqChanged = c.hq != controls_.hq;
    if (c.bypass) {
      // The amp is silent, so changes can be applied immediately without the
      // switch crossfade.  That keeps amp-only bypass bit-clean for the cab
      // path and never mutes the input while the amp is off.
      const bool needAmp = ampChanged;
      controls_ = c;
      if (needAmp) {
        applyAmp(c.amp, true);
      } else {
        applyControls(true);
      }
      if (hqChanged) {
        powerOs_ = c.hq ? 4 : 2;
        preparePower();
      }
      pendingAmp_ = -1;
      fadeDir_ = 0;
      switchHold_ = 0;
      switchGain_ = 1.0f;
      return;
    }
    if (ampChanged || cabChanged) {
      pendingAmp_ = static_cast<int>(c.amp);
      pendingControls_ = c;
      if (fadeDir_ == 0 && switchHold_ == 0) {
        fadeDir_ = -1;
        switchGain_ = 1.0f;
      }
      return;
    }
    controls_ = c;
    if (hqChanged) {
      powerOs_ = c.hq ? 4 : 2;
      preparePower();
    }
    applyControls(false);
  }

  const Controls& controls() const noexcept { return controls_; }

  void setCabSlot(int index, const CabSlotConfig& config) noexcept {
    if (index < 0 || index > 1) return;
    controls_.cab[index] = config;
    refreshCabIRs();
  }

  uint32_t latencySamples() const noexcept { return 0; }

  void process(float* left, float* right, int frames, Meters* meters = nullptr)
      noexcept {
    if (!left || !right || frames <= 0) return;
    const float makeup = makeup_;
    const bool cabOn = !controls_.cabBypass && cab_.active();
    // Amp bypass is amp-only: the input trim, cab IRs and output trim stay in
    // circuit, so the pedals in front and the delay/reverb after it keep
    // running.  Only the preamp/power amp/tone stages are skipped.
    const bool ampOff = controls_.bypass;
    float inPeak = 0.0f;
    float outPeak = 0.0f;

    for (int i = 0; i < frames; ++i) {
      const float inputL = left[i];
      const float inputR = right[i];
      inPeak = std::max(inPeak,
                        std::max(std::fabs(inputL), std::fabs(inputR)));
      const bool holding = !ampOff && switchHold_ > 0;
      const float dryL = holding ? 0.0f : inputL;
      const float dryR = holding ? 0.0f : inputR;

      const float trim = dbToGain(inputSmooth_.next());
      float l = dryL * trim;
      float r = dryR * trim;

      if (!ampOff) {
      l = preTight_[0].process(l);
      r = preTight_[1].process(r);
      l = preFocus_[0].process(l);
      r = preFocus_[1].process(r);
      l = preBright_[0].process(l);
      r = preBright_[1].process(r);
      const float preGain = preGainSmooth_.next();
      l *= preGain;
      r *= preGain;
      for (int s = 0; s < recipe_.stages; ++s) {
        l = stages_[s].process(l);
        r = stages_[s].process(r);
      }
      l = tone_[0].process(l);
      r = tone_[1].process(r);
      l *= makeup;
      r *= makeup;
      l = dcPre_[0].process(l);
      r = dcPre_[1].process(r);

      if (powerOs_ == 4) {
        float a0 = 0.0f, a1 = 0.0f;
        os1_[0].up(l, a0, a1);
        float p0 = power_[0].process(a0);
        float p1 = power_[0].process(a1);
        float q0 = 0.0f, q1 = 0.0f, q2 = 0.0f, q3 = 0.0f;
        os2_[0].up(p0, q0, q1);
        os2_[0].up(p1, q2, q3);
        q0 = power_[0].process(q0);
        q1 = power_[0].process(q1);
        q2 = power_[0].process(q2);
        q3 = power_[0].process(q3);
        l = os1_[0].down(os2_[0].down(q0, q1), os2_[0].down(q2, q3));

        os1_[1].up(r, a0, a1);
        p0 = power_[1].process(a0);
        p1 = power_[1].process(a1);
        os2_[1].up(p0, q0, q1);
        os2_[1].up(p1, q2, q3);
        q0 = power_[1].process(q0);
        q1 = power_[1].process(q1);
        q2 = power_[1].process(q2);
        q3 = power_[1].process(q3);
        r = os1_[1].down(os2_[1].down(q0, q1), os2_[1].down(q2, q3));
      } else {
        float a0 = 0.0f, a1 = 0.0f;
        os1_[0].up(l, a0, a1);
        a0 = power_[0].process(a0);
        a1 = power_[0].process(a1);
        l = os1_[0].down(a0, a1);
        os1_[1].up(r, a0, a1);
        a0 = power_[1].process(a0);
        a1 = power_[1].process(a1);
        r = os1_[1].down(a0, a1);
      }

      l = postBody_[0].process(l);
      r = postBody_[1].process(r);
      l = postFocus_[0].process(l);
      r = postFocus_[1].process(r);
      l = presence_[0].process(l);
      r = presence_[1].process(r);
      l = presenceHi_[0].process(l);
      r = presenceHi_[1].process(r);
      l = resonance_[0].process(l);
      r = resonance_[1].process(r);

      const float master = dbToGain(-18.0f + masterSmooth_.next() * 18.0f);
      l *= master;
      r *= master;
      l = air_[0].process(l);
      r = air_[1].process(r);
      l = dcPost_[0].process(l);
      r = dcPost_[1].process(r);
      }

      if (cabOn) {
        cab_.process(l, r);
      }

      const float outGain = dbToGain((outputSmooth_.next() - 0.5f) * 24.0f);
      l *= outGain;
      r *= outGain;

      // Safety only: the host sees the amp's own level.  A musical limiter
      // belongs in the suite's output stage, not in the voicing.
      if (ampOff) {
        // No switch machinery while the amp is bypassed.
      } else if (fadeDir_ < 0) {
        switchGain_ -= switchOutStep_;
        if (switchGain_ <= 0.0f) {
          switchGain_ = 0.0f;
          applyPendingAmp();
        }
      } else if (switchHold_ > 0) {
        if (--switchHold_ == 0) fadeDir_ = 1;
      } else if (fadeDir_ > 0) {
        switchGain_ += switchInStep_;
        if (switchGain_ >= 1.0f) {
          switchGain_ = 1.0f;
          fadeDir_ = 0;
          if (pendingAmp_ >= 0) fadeDir_ = -1;
        }
      }
      if (!ampOff) {
        l *= switchGain_;
        r *= switchGain_;
      }
      l = std::clamp(l, -8.0f, 8.0f);
      r = std::clamp(r, -8.0f, 8.0f);

      left[i] = l;
      right[i] = r;
      outPeak = std::max(outPeak, std::max(std::fabs(l), std::fabs(r)));
    }

    if (meters) {
      meters->inPeak = inPeak;
      meters->outPeak = outPeak;
    }
  }

private:
  void preparePower() noexcept {
    PowerAmpSpec ps;
    ps.drive = recipe_.powerDrive;
    ps.feedback = recipe_.powerFeedback;
    ps.sag = recipe_.powerSag;
    ps.output = recipe_.outputTrim;
    ps.useTable = recipe_.powerTable;
    power_[0].prepare(sr_ * static_cast<float>(powerOs_), ps);
    power_[1].prepare(sr_ * static_cast<float>(powerOs_), ps);
    os1_[0].prepare();
    os1_[1].prepare();
    os2_[0].prepare();
    os2_[1].prepare();
  }

  void applyPendingAmp() noexcept {
    if (pendingAmp_ < 0) return;
    const AmpId id = static_cast<AmpId>(pendingAmp_);
    controls_ = pendingControls_;
    if (id != currentAmp_) {
      applyAmp(id, true);
    } else {
      applyControls(true);
    }
    pendingAmp_ = -1;
    switchGain_ = 0.0f;
    switchHold_ = switchHoldSamples_;
    fadeDir_ = 0;
  }

  void applyAmp(AmpId id, bool force) noexcept {
    if (!force && id == currentAmp_) return;
    currentAmp_ = id;
    recipe_ = recipeFor(id);
    for (int i = 0; i < 6; ++i) {
      stages_[i].prepare(recipe_.stage[i], sr_);
    }
    preparePower();
    applyControls(true);
  }

  void applyControls(bool force) noexcept {
    const Controls& c = controls_;
    const AmpRecipe& r = recipe_;

    const float gain = std::clamp(c.gain, 0.0f, 1.0f);
    preGain_ = r.preGain * dbToGain((gain - r.gainPivot) * r.gainSpan);
    makeup_ = dbToGain(r.makeupDb);
    // The dirtier amps get a little more power-amp drive as the gain knob
    // moves forward.  That keeps the back of the range cleaner and makes the
    // top-end hairier without changing the tone stack.
    const float driveScale =
        c.amp == AmpId::Twin ? 1.0f : (0.15f + 1.3f * gain);
    power_[0].setDrive(r.powerDrive * driveScale);
    power_[1].setDrive(r.powerDrive * driveScale);

    tone_[0].set(toneStackSpec(r.tone), c.bass, c.mid, c.treble, sr_);
    tone_[1].set(toneStackSpec(r.tone), c.bass, c.mid, c.treble, sr_);

    preTight_[0].highPass(r.inputHighPassHz, 0.707f, sr_);
    preTight_[1].highPass(r.inputHighPassHz, 0.707f, sr_);
    preFocus_[0].peak(r.preFocusHz, r.preFocusDb, 0.8f, sr_);
    preFocus_[1].peak(r.preFocusHz, r.preFocusDb, 0.8f, sr_);
    const float brightDb =
        r.brightDb + ((c.amp == AmpId::Twin && c.bright) ? 2.5f : 0.0f);
    const float brightHz = c.amp == AmpId::Twin ? 2500.0f : 1600.0f;
    preBright_[0].highShelf(brightHz, brightDb, 0.7f, sr_);
    preBright_[1].highShelf(brightHz, brightDb, 0.7f, sr_);

    postBody_[0].peak(r.postBodyHz, r.postBodyDb, 0.9f, sr_);
    postBody_[1].peak(r.postBodyHz, r.postBodyDb, 0.9f, sr_);
    postFocus_[0].peak(r.postFocusHz, r.postFocusDb, 0.8f, sr_);
    postFocus_[1].peak(r.postFocusHz, r.postFocusDb, 0.8f, sr_);
    air_[0].highShelf(r.airHz, r.airDb, 0.7f, sr_);
    air_[1].highShelf(r.airHz, r.airDb, 0.7f, sr_);

    const float presenceDb = (std::clamp(c.presence, 0.0f, 1.0f) - 0.5f) *
                             30.0f;
    const float resonanceDb =
        (std::clamp(c.resonance, 0.0f, 1.0f) - 0.5f) * 12.0f;
    presence_[0].highShelf(2600.0f, presenceDb, 0.7f, sr_);
    presence_[1].highShelf(2600.0f, presenceDb, 0.7f, sr_);
    presenceHi_[0].highShelf(7000.0f, presenceDb * 0.5f, 0.7f, sr_);
    presenceHi_[1].highShelf(7000.0f, presenceDb * 0.5f, 0.7f, sr_);
    resonance_[0].lowShelf(120.0f, resonanceDb, 0.7f, sr_);
    resonance_[1].lowShelf(120.0f, resonanceDb, 0.7f, sr_);

    inputSmooth_.setTime(20.0f, sr_);
    masterSmooth_.setTime(20.0f, sr_);
    outputSmooth_.setTime(20.0f, sr_);
    preGainSmooth_.setTime(30.0f, sr_);
    inputSmooth_.setTarget(c.inputDb);
    masterSmooth_.setTarget(std::clamp(c.master, 0.0f, 1.0f));
    outputSmooth_.setTarget(std::clamp(c.output, 0.0f, 1.0f));
    preGainSmooth_.setTarget(preGain_);
    if (force) {
      inputSmooth_.snap();
      masterSmooth_.snap();
      outputSmooth_.snap();
      preGainSmooth_.snap();
    }

    refreshCabIRs();
  }

  void refreshCabIRs() noexcept {
    for (int i = 0; i < 2; ++i) {
      const CabSlotConfig& cfg = controls_.cab[i];
      if (cfg.set != lastCabSet_[i] || cfg.mic != lastCabMic_[i]) {
        cab_.setIR(i, cabLib_.get(cfg.set, cfg.mic));
        lastCabSet_[i] = cfg.set;
        lastCabMic_[i] = cfg.mic;
      }
      cab_.setConfig(i, cfg);
    }
  }

  float sr_ = 48000.0f;
  int maxTaps_ = 4096;
  int powerOs_ = 2;
  float preGain_ = 1.0f;
  float makeup_ = 1.0f;

  AmpId currentAmp_ = AmpId::Twin;
  AmpRecipe recipe_ = recipeFor(AmpId::Twin);
  TubeStage stages_[6];
  ToneStack tone_[2];
  Biquad preTight_[2];
  Biquad preFocus_[2];
  Biquad preBright_[2];
  Biquad postBody_[2];
  Biquad postFocus_[2];
  Biquad presence_[2];
  Biquad presenceHi_[2];
  Biquad resonance_[2];
  Biquad air_[2];
  Biquad dcPre_[2];
  Biquad dcPost_[2];
  PowerAmp power_[2];
  Oversampler2x os1_[2];
  Oversampler2x os2_[2];
  Smoothed inputSmooth_;
  Smoothed masterSmooth_;
  Smoothed outputSmooth_;
  Smoothed preGainSmooth_;
  int pendingAmp_ = -1;
  Controls pendingControls_{};
  int fadeDir_ = 0;
  int switchHold_ = 0;
  int switchHoldSamples_ = 960;
  float switchGain_ = 1.0f;
  float switchOutStep_ = 0.0f;
  float switchInStep_ = 0.0f;

  Controls controls_;
  CabLibrary cabLib_;
  CabSection cab_;
  bool cabReady_ = false;
  int lastCabSet_[2] = {-2, -2};
  int lastCabMic_[2] = {-2, -2};
};

} // namespace amp
