// amp-dsp — factory cab library and the two-slot cab section
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tre Suite's cab page has two IR slots, each with its own level, pan and
// phase, and no blend knob: the two levels set the balance.  The library loads
// the generated CC0 factory IRs (or any WAV the engine is pointed at) and
// normalises each impulse to unity at 1 kHz.

#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "amp/cab_convolver.hpp"

namespace amp {

struct CabLibraryEntry {
  std::string name;
  CabIR mic[3];
};

class CabLibrary {
public:
  enum Mic { k57 = 0, k121 = 1, kBlend = 2 };

  bool load(const std::string& dir, float sampleRate) noexcept {
    entries_.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path root(dir);
    if (!fs::is_directory(root, ec)) {
      return false;
    }

    std::vector<fs::path> dirs;
    for (const auto& item : fs::directory_iterator(root, ec)) {
      if (ec) break;
      if (item.is_directory(ec)) {
        dirs.push_back(item.path());
      }
    }
    std::sort(dirs.begin(), dirs.end());

    const int targetRate = static_cast<int>(std::lround(sampleRate));
    const bool prefer96 = sampleRate >= 72000.0f;
    for (const auto& path : dirs) {
      const std::string name = path.filename().string();
      if (name.empty() || name[0] == '.') continue;
      CabLibraryEntry entry;
      entry.name = name;
      bool any = false;
      for (int m = 0; m < 3; ++m) {
        const char* micName = m == k57 ? "57" : (m == k121 ? "121" : "blend");
        std::vector<float> data;
        const std::string base =
            (path / ("cab_" + name + "_" + micName)).string();
        bool ok = false;
        if (prefer96) {
          ok = readWavMono(base + "_96k.wav", data, targetRate);
        }
        if (!ok) {
          ok = readWavMono(base + ".wav", data, targetRate);
        }
        if (ok && !data.empty()) {
          normalizeIrAt1k(data, targetRate);
          entry.mic[m].h = std::move(data);
          any = true;
        }
      }
      if (any) {
        entries_.push_back(std::move(entry));
      }
    }
    return !entries_.empty();
  }

  int size() const noexcept { return static_cast<int>(entries_.size()); }

  const std::string& name(int index) const noexcept {
    static const std::string empty;
    if (index < 0 || index >= size()) return empty;
    return entries_[static_cast<size_t>(index)].name;
  }

  int find(const std::string& name) const noexcept {
    for (int i = 0; i < size(); ++i) {
      if (entries_[static_cast<size_t>(i)].name == name) return i;
    }
    return -1;
  }

  const CabIR* get(int index, int mic) const noexcept {
    if (index < 0 || index >= size()) return nullptr;
    if (mic < 0 || mic > 2) mic = kBlend;
    const CabIR& ir = entries_[static_cast<size_t>(index)].mic[mic];
    return ir.h.empty() ? nullptr : &ir;
  }

private:
  std::vector<CabLibraryEntry> entries_;
};

struct CabSlotConfig {
  int set = -1;       // index into CabLibrary, -1 = empty
  int mic = 0;        // 0 = 57, 1 = 121, 2 = blend
  float levelDb = 0.0f;
  float pan = 0.0f;   // -1 left, 0 centre, +1 right
  bool phase = false; // invert polarity
  bool bypass = false;
};

// Two parallel IR slots.  Level is per slot; pan is a 0 dB-centre equal-power
// law, so a single centred slot keeps its level.  Phase flips polarity.
class CabSection {
public:
  void prepare(int maxTaps = 4096, float sampleRate = 48000.0f) noexcept {
    const float sr = sampleRate > 0.0f ? sampleRate : 48000.0f;
    const float smooth = 1.0f - std::exp(-1.0f / (0.015f * sr));
    for (auto& slot : slots_) {
      slot.conv.prepare(maxTaps);
      slot.ir = nullptr;
      slot.gainL = 1.0f;
      slot.gainR = 1.0f;
      slot.gainLTarget = 1.0f;
      slot.gainRTarget = 1.0f;
      slot.smooth = smooth;
      slot.active = false;
    }
  }

  void reset() noexcept {
    for (auto& slot : slots_) slot.conv.reset();
  }

  void setIR(int index, const CabIR* ir) noexcept {
    if (index < 0 || index > 1) return;
    Slot& slot = slots_[static_cast<size_t>(index)];
    slot.ir = ir;
    slot.conv.setIR(ir);
    slot.active = ir != nullptr;
  }

  void setConfig(int index, const CabSlotConfig& config) noexcept {
    if (index < 0 || index > 1) return;
    Slot& slot = slots_[static_cast<size_t>(index)];
    const float p = std::clamp(config.pan, -1.0f, 1.0f);
    const float level = std::pow(10.0f, std::clamp(config.levelDb, -60.0f,
                                                   12.0f) * 0.05f);
    const float phase = config.phase ? -1.0f : 1.0f;
    slot.gainLTarget = level * std::sqrt(std::max(0.0f, 1.0f - p)) * phase;
    slot.gainRTarget = level * std::sqrt(std::max(0.0f, 1.0f + p)) * phase;
    slot.enabled = !config.bypass;
  }

  bool active() const noexcept {
    for (const auto& slot : slots_) {
      if (slot.active && slot.enabled) return true;
    }
    return false;
  }

  void process(float& l, float& r) noexcept {
    float outL = 0.0f;
    float outR = 0.0f;
    bool any = false;
    for (auto& slot : slots_) {
      if (!slot.active || !slot.enabled) continue;
      slot.gainL += (slot.gainLTarget - slot.gainL) * slot.smooth;
      slot.gainR += (slot.gainRTarget - slot.gainR) * slot.smooth;
      float sl = l;
      float sr = r;
      slot.conv.process(sl, sr);
      outL += sl * slot.gainL;
      outR += sr * slot.gainR;
      any = true;
    }
    if (any) {
      l = outL;
      r = outR;
    }
  }

private:
  struct Slot {
    CabConvolver conv;
    const CabIR* ir = nullptr;
    float gainL = 1.0f;
    float gainR = 1.0f;
    float gainLTarget = 1.0f;
    float gainRTarget = 1.0f;
    float smooth = 1.0f;
    bool active = false;
    bool enabled = true;
  };
  Slot slots_[2];
};

} // namespace amp
