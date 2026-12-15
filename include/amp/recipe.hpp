// amp-dsp — first-pass voicings for Twin, Deux and Block 120
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tube stages, tone stacks and power amp are the production structure.
// The numbers are first-pass voicings: they are meant to be tuned against
// reference captures, not treated as circuit values.

#pragma once

#include "amp/tone_stack.hpp"
#include "amp/tube_stage.hpp"

namespace amp {

enum class ToneStackKind {
  Bassman,
  JTM45,
  JCM800,
  AC30,
  Peavey,
  Mesa,
  Soldano,
  Bogner,
  Roland,
  MLead
};

inline ToneStackSpec toneStackSpec(ToneStackKind kind) noexcept {
  switch (kind) {
    case ToneStackKind::Bassman:
      return {250000.0f, 1000000.0f, 25000.0f, 56000.0f, 250.0e-12f,
              20.0e-9f, 20.0e-9f};
    case ToneStackKind::JTM45:
      return {250000.0f, 1000000.0f, 25000.0f, 33000.0f, 270.0e-12f,
              22.0e-9f, 22.0e-9f};
    case ToneStackKind::JCM800:
      return {220000.0f, 1000000.0f, 22000.0f, 33000.0f, 470.0e-12f,
              22.0e-9f, 22.0e-9f};
    case ToneStackKind::AC30:
      return {1000000.0f, 1000000.0f, 10000.0f, 100000.0f, 50.0e-12f,
              22.0e-9f, 22.0e-9f};
    case ToneStackKind::Peavey:
      return {250000.0f, 250000.0f, 20000.0f, 68000.0f, 270.0e-12f,
              22.0e-9f, 22.0e-9f};
    case ToneStackKind::Mesa:
      return {250000.0f, 250000.0f, 25000.0f, 100000.0f, 250.0e-12f,
              100.0e-9f, 47.0e-9f};
    case ToneStackKind::Soldano:
      return {250000.0f, 1000000.0f, 25000.0f, 47000.0f, 470.0e-12f,
              20.0e-9f, 20.0e-9f};
    case ToneStackKind::Bogner:
      return {250000.0f, 1000000.0f, 33000.0f, 51000.0f, 220.0e-12f,
              15.0e-9f, 47.0e-9f};
    case ToneStackKind::Roland:
      return {250000.0f, 250000.0f, 10000.0f, 41000.0f, 240.0e-12f,
              33.0e-9f, 82.0e-9f};
    case ToneStackKind::MLead:
      return {250000.0f, 1000000.0f, 25000.0f, 33000.0f, 500.0e-12f,
              22.0e-9f, 22.0e-9f};
  }
  return {};
}

enum class AmpId {
  Twin = 0,
  Deux = 1,
  Block120 = 2,
  Clean5153 = 3,
  Crunch5153 = 4,
  Lead5153 = 5,
  Count = 6
};

// One amp voicing.  Stage values are the shared Guitarix-derived tube stage;
// the extra fields are the pre/post shaping that gives each model its voice.
struct AmpRecipe {
  const char* name;
  int stages;
  StageSpec stage[6];
  ToneStackKind tone;

  float preGain;
  float powerDrive;
  float powerFeedback;
  float powerSag;
  float outputTrim;
  float makeupDb;
  bool powerTable;
  bool solidState;

  // Gain knob calibration.
  float gainSpan;
  float gainPivot;

  // Pre/post voicing.
  float inputHighPassHz;
  float preFocusHz;
  float preFocusDb;
  float brightDb;
  float postBodyHz;
  float postBodyDb;
  float postFocusHz;
  float postFocusDb;
  float airHz;
  float airDb;

  // Defaults for the front panel.
  float defaultBass;
  float defaultMid;
  float defaultTreble;
  float defaultPresence;
  float defaultResonance;
  float defaultGain;
};

inline StageSpec stageSpec(TubeTable tube, float vplus, float divider,
                           float fck, float rk, float vk0) noexcept {
  StageSpec s;
  s.tube = tube;
  s.vplus = vplus;
  s.divider = divider;
  s.fck = fck;
  s.rk = rk;
  s.vk0 = vk0;
  return s;
}

inline const AmpRecipe& recipeFor(AmpId id) noexcept {
  static const StageSpec s1 =
      stageSpec(TubeTable::k12AX7_68k, 250.0f, 40.0f, 86.0f, 2700.0f,
                1.581656f);
  static const StageSpec s2 =
      stageSpec(TubeTable::k12AX7_250k, 250.0f, 40.0f, 132.0f, 1500.0f,
                1.204285f);
  static const StageSpec s3 =
      stageSpec(TubeTable::k12AX7_68k, 250.0f, 40.0f, 120.0f, 1000.0f,
                1.0f);
  static const StageSpec s4 =
      stageSpec(TubeTable::k12AX7_68k, 250.0f, 40.0f, 100.0f, 820.0f, 0.9f);
  static const StageSpec s5 =
      stageSpec(TubeTable::k12AX7_68k, 250.0f, 40.0f, 100.0f, 1500.0f, 1.2f);
  static const StageSpec s6 =
      stageSpec(TubeTable::k12AX7_250k, 250.0f, 40.0f, 100.0f, 1000.0f,
                1.0f);

  static const AmpRecipe recipes[] = {
      // Twin: blackface clean.  Three low-gain stages, a Bassman stack and a
      // power stage that stays linear until the master is pushed.  The bright
      // cap and the 35 Hz input high-pass keep the sparkle without thinning
      // the low strings.
      {"Twin", 3, {s1, s2, s3}, ToneStackKind::Bassman,
       0.45f, 0.75f, 0.10f, 0.04f, 1.00f, 21.5f, false, false,
       24.0f, 0.50f,
       35.0f, 2600.0f, 0.0f, 2.5f,
       320.0f, 0.0f, 1400.0f, 0.0f, 3000.0f, 1.5f,
       0.50f, 0.55f, 0.60f, 0.55f, 0.45f, 0.48f},
      // Deux: Super Lead voiced toward a Nolly Crunch-style British crunch:
      // JCM800 stack, scooped 350 Hz, 1.4 kHz pick attack and 5.5 kHz air.
      {"Deux", 4, {s1, s2, s3, s4}, ToneStackKind::JCM800,
       1.60f, 3.80f, 0.05f, 0.35f, 0.534f, 7.5f, true, false,
       70.0f, 0.50f,
       45.0f, 1400.0f, 2.5f, 3.5f,
       100.0f, 3.0f, 350.0f, -4.0f, 5500.0f, 8.0f,
       0.50f, 0.50f, 0.55f, 0.55f, 0.50f, 0.55f},
      // Block 120: six-stage high-gain cascade.  The power amp stays
      // comparatively clean at low gain so the Gain knob cleans up; the
      // preamp cascade carries the saturation.
      {"Block 120", 6, {s1, s2, s3, s4, s5, s6}, ToneStackKind::Peavey,
       3.60f, 4.00f, 0.06f, 0.25f, 0.57f, 1.5f, false, false,
       85.0f, 0.50f,
       105.0f, 1200.0f, 4.0f, 3.0f,
       350.0f, 0.0f, 1200.0f, 0.0f, 5000.0f, 6.0f,
       0.55f, 0.45f, 0.55f, 0.60f, 0.50f, 0.65f},
      // Suite 5153: EVH 5150III 50W EL34-style three-channel voicing.
      // These are first-pass recipes; the channel gains and trims are
      // calibrated against amp-only references in the Suite 5153 repo.
      {"5153 Clean", 3, {s1, s2, s3}, ToneStackKind::Bassman,
       0.55f, 0.80f, 0.12f, 0.04f, 1.00f, 22.0f, false, false,
       22.0f, 0.50f,
       50.0f, 2800.0f, 0.0f, 2.5f,
       600.0f, -7.0f, 1600.0f, -1.0f, 5500.0f, -2.0f,
       0.50f, 0.50f, 0.55f, 0.50f, 0.45f, 0.45f},
      {"5153 Crunch", 4, {s1, s2, s3, s4}, ToneStackKind::Peavey,
       1.50f, 2.40f, 0.06f, 0.20f, 0.68f, 8.5f, true, false,
       55.0f, 0.50f,
       65.0f, 1000.0f, -4.0f, 3.0f,
       480.0f, -14.0f, 2400.0f, 2.5f, 6000.0f, 7.0f,
       0.55f, 0.50f, 0.55f, 0.50f, 0.50f, 0.52f},
      {"5153 Lead", 6, {s1, s2, s3, s4, s5, s6}, ToneStackKind::Bogner,
       2.40f, 1.90f, 0.07f, 0.11f, 0.72f, 4.0f, true, false,
       85.0f, 0.50f,
       110.0f, 1300.0f, 3.5f, 3.0f,
       750.0f, -10.0f, 2000.0f, 2.5f, 5200.0f, 9.0f,
       0.55f, 0.42f, 0.55f, 0.50f, 0.50f, 0.60f},
  };

  int index = static_cast<int>(id);
  if (index < 0) index = 0;
  if (index >= static_cast<int>(AmpId::Count)) {
    index = static_cast<int>(AmpId::Count) - 1;
  }
  return recipes[index];
}

inline const char* ampName(AmpId id) noexcept { return recipeFor(id).name; }

} // namespace amp
