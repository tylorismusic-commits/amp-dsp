// amp-dsp — factory cab library and the two-slot cab section
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tre Suite's cab page has two IR slots, each with its own level, pan and
// phase, and no blend knob: the two levels set the balance.  The library loads
// the generated CC0 factory IRs (or any WAV the engine is pointed at) and
// normalises each impulse to unity at 1 kHz.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "amp/cab_convolver.hpp"

namespace amp {

struct CabLibraryEntry {
  std::string name;
  std::string path;
  bool user = false;
  CabIR mic[3];
};

class CabLibrary {
public:
  enum Mic { k57 = 0, k121 = 1, kBlend = 2 };
  static constexpr int kMaxUserIrs = 128;

  bool load(const std::string& dir, float sampleRate) noexcept {
    factory_.clear();
    factory_.reserve(64);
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
      entry.path = path.string();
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
        factory_.push_back(std::move(entry));
      }
    }
    return !factory_.empty();
  }

  // Appends a decoded user IR.  User entries live in a fixed array so that
  // existing CabIR pointers stay valid when another IR is imported.
  int addUserIr(CabLibraryEntry entry) noexcept {
    const int slot = userCount_.load(std::memory_order_relaxed);
    if (slot >= kMaxUserIrs) return -1;
    entry.user = true;
    user_[static_cast<size_t>(slot)] = std::move(entry);
    userCount_.store(slot + 1, std::memory_order_release);
    return static_cast<int>(factory_.size()) + slot;
  }

  // Only safe while the engine is not processing.  Used on activation to
  // rebuild the user bank at the current sample rate.
  void resetUserIrs() noexcept {
    userCount_.store(0, std::memory_order_release);
  }

  int size() const noexcept {
    return static_cast<int>(factory_.size()) +
           userCount_.load(std::memory_order_acquire);
  }

  int factorySize() const noexcept {
    return static_cast<int>(factory_.size());
  }

  bool isUser(int index) const noexcept {
    return index >= static_cast<int>(factory_.size());
  }

  const std::string& name(int index) const noexcept {
    static const std::string empty;
    const CabLibraryEntry* entry = entryAt(index);
    return entry ? entry->name : empty;
  }

  const std::string& path(int index) const noexcept {
    static const std::string empty;
    const CabLibraryEntry* entry = entryAt(index);
    return entry ? entry->path : empty;
  }

  // Finds a factory entry by name.  User IRs are addressed by index.
  int find(const std::string& name) const noexcept {
    for (size_t i = 0; i < factory_.size(); ++i) {
      if (factory_[i].name == name) return static_cast<int>(i);
    }
    return -1;
  }

  const CabIR* get(int index, int mic) const noexcept {
    const CabLibraryEntry* entry = entryAt(index);
    if (!entry) return nullptr;
    if (mic < 0 || mic > 2) mic = kBlend;
    const CabIR& ir = entry->mic[mic];
    if (!ir.h.empty()) return &ir;
    // A user WAV is a single impulse; the mic buttons still work but all
    // three positions use that same impulse.
    if (entry->user && !entry->mic[k57].h.empty()) return &entry->mic[k57];
    return nullptr;
  }

private:
  const CabLibraryEntry* entryAt(int index) const noexcept {
    if (index < 0) return nullptr;
    if (index < static_cast<int>(factory_.size())) {
      return &factory_[static_cast<size_t>(index)];
    }
    const int slot = index - static_cast<int>(factory_.size());
    const int count = userCount_.load(std::memory_order_acquire);
    if (slot < 0 || slot >= count) return nullptr;
    return &user_[static_cast<size_t>(slot)];
  }

  std::vector<CabLibraryEntry> factory_;
  std::array<CabLibraryEntry, kMaxUserIrs> user_;
  std::atomic<int> userCount_{0};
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
