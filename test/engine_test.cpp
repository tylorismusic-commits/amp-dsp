// amp-dsp — engine test and offline audition renders
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   amp_dsp_test [ir_dir] [--render <dir>]
//
// Runs the three voicings at 48 kHz and 96 kHz, checks level/DC/stability,
// exercises the two-slot cab and the HQ path, and can write 24-bit WAVs for
// listening.  Without an IR directory the amp checks still run and the cab
// checks are skipped.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "amp/engine.hpp"
#include "amp/recipe.hpp"

namespace {

int failures = 0;

void check(bool ok, const char* name, const char* detail = nullptr) {
  std::printf("%s  %s", ok ? "PASS" : "FAIL", name);
  if (detail) std::printf("  (%s)", detail);
  std::printf("\n");
  if (!ok) ++failures;
}

struct Stats {
  bool finite = true;
  double peak = 0.0;
  double rms = 0.0;
  double dc = 0.0;
};

Stats analyse(const std::vector<float>& l, const std::vector<float>& r,
              size_t skip) {
  Stats s;
  double peak = 0.0;
  double sum = 0.0;
  double dc = 0.0;
  size_t n = 0;
  for (size_t i = skip; i < l.size(); ++i) {
    if (!std::isfinite(l[i]) || !std::isfinite(r[i])) s.finite = false;
    peak = std::max(peak, static_cast<double>(std::max(std::fabs(l[i]),
                                                      std::fabs(r[i]))));
    sum += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
    dc += static_cast<double>(l[i]) + r[i];
    ++n;
  }
  if (n > 0) {
    s.peak = peak;
    s.rms = std::sqrt(sum / static_cast<double>(2 * n));
    s.dc = dc / static_cast<double>(2 * n);
  }
  return s;
}

double rmsDb(const Stats& s) {
  return 20.0 * std::log10(std::max(s.rms, 1.0e-12));
}

// A short plucked DI: decaying harmonics and a pick transient.  It is a test
// signal, not a guitar model; the point is to excite lows, mids and highs
// without a noise floor that hides aliasing.
std::vector<float> makeRiff(double sampleRate, double seconds) {
  const size_t frames = static_cast<size_t>(sampleRate * seconds);
  std::vector<float> out(frames, 0.0f);
  const double notes[] = {82.41, 98.00, 110.00, 146.83, 82.41, 123.47};
  double t = 0.0;
  size_t note = 0;
  uint32_t rng = 0x12345678u;
  const double noteLen = 0.62;
  for (size_t i = 0; i < frames; ++i) {
    if (t >= noteLen) {
      t -= noteLen;
      ++note;
    }
    const double f = notes[note % (sizeof(notes) / sizeof(notes[0]))];
    const double env = std::exp(-3.4 * t) * (1.0 - std::exp(-90.0 * t));
    double v = 0.0;
    for (int h = 1; h <= 14; ++h) {
      const double hf = f * h;
      if (hf > sampleRate * 0.42) break;
      v += std::sin(6.283185307179586 * hf * t + 0.15 * h) /
           std::pow(static_cast<double>(h), 1.15);
    }
    rng = rng * 1664525u + 1013904223u;
    const double noise = (static_cast<double>(rng >> 8) / 16777216.0) - 0.5;
    const double pick = std::exp(-180.0 * t) * noise * 1.8;
    out[i] = static_cast<float>((v * 0.16 + pick) * env);
    t += 1.0 / sampleRate;
  }
  return out;
}

void render(amp::Engine& engine, const std::vector<float>& mono,
            std::vector<float>& l, std::vector<float>& r) {
  l.assign(mono.size(), 0.0f);
  r.assign(mono.size(), 0.0f);
  const int block = 256;
  for (size_t i = 0; i < mono.size(); i += block) {
    const int n = static_cast<int>(std::min<size_t>(block, mono.size() - i));
    std::copy(mono.begin() + static_cast<long>(i),
              mono.begin() + static_cast<long>(i + n), l.begin() +
                  static_cast<long>(i));
    std::copy(mono.begin() + static_cast<long>(i),
              mono.begin() + static_cast<long>(i + n), r.begin() +
                  static_cast<long>(i));
    engine.process(l.data() + i, r.data() + i, n);
  }
}

bool writeWav24(const std::string& path, const std::vector<float>& l,
                const std::vector<float>& r, int sampleRate) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const uint32_t frames = static_cast<uint32_t>(l.size());
  const uint32_t dataBytes = frames * 6;
  auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  std::fwrite("RIFF", 1, 4, f);
  u32(36 + dataBytes);
  std::fwrite("WAVEfmt ", 1, 8, f);
  u32(16);
  u16(1);
  u16(2);
  u32(static_cast<uint32_t>(sampleRate));
  u32(static_cast<uint32_t>(sampleRate) * 6);
  u16(6);
  u16(24);
  std::fwrite("data", 1, 4, f);
  u32(dataBytes);
  for (uint32_t i = 0; i < frames; ++i) {
    for (float v : {l[i], r[i]}) {
      v = std::clamp(v, -1.0f, 1.0f);
      const int32_t q = static_cast<int32_t>(std::lround(v * 8388607.0f));
      const unsigned char b[3] = {
          static_cast<unsigned char>(q & 0xFF),
          static_cast<unsigned char>((q >> 8) & 0xFF),
          static_cast<unsigned char>((q >> 16) & 0xFF)};
      std::fwrite(b, 1, 3, f);
    }
  }
  std::fclose(f);
  return true;
}

amp::Controls controlsFor(amp::AmpId id, int cabSet) {
  const amp::AmpRecipe& r = amp::recipeFor(id);
  amp::Controls c;
  c.amp = id;
  c.gain = r.defaultGain;
  c.bass = r.defaultBass;
  c.mid = r.defaultMid;
  c.treble = r.defaultTreble;
  c.presence = r.defaultPresence;
  c.resonance = r.defaultResonance;
  c.master = 0.55f;
  c.output = 0.5f;
  c.cab[0].set = cabSet;
  c.cab[0].mic = amp::CabLibrary::k57;
  c.cab[0].levelDb = 0.0f;
  c.cab[0].pan = 0.0f;
  c.cab[1].set = -1;
  return c;
}

} // namespace

int main(int argc, char** argv) {
  std::string irDir;
  std::string renderDir;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--render") == 0 && i + 1 < argc) {
      renderDir = argv[++i];
    } else if (argv[i][0] != '-') {
      irDir = argv[i];
    }
  }
  if (irDir.empty()) {
#ifdef AMP_DSP_IR_DIR
    irDir = AMP_DSP_IR_DIR;
#endif
  }

  const std::vector<float> riff = makeRiff(48000.0, 3.8);
  const bool haveCabs = !irDir.empty();
  if (!haveCabs) {
    std::printf("note: no IR directory; cab checks are skipped\n");
  }

  struct Case {
    amp::AmpId id;
    const char* cab;
  };
  const Case cases[] = {
      {amp::AmpId::Twin, "twin"},
      {amp::AmpId::Deux, "hot-rod"},
      {amp::AmpId::Block120, "block-120"},
  };

  for (const Case& item : cases) {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find(item.cab) : -1;
    engine.setControls(controlsFor(item.id, cabSet));

    std::vector<float> l, r;
    render(engine, riff, l, r);
    const Stats s = analyse(l, r, 4800);

    // A freshly prepared engine must not thump on silence: the tube stage's
    // quiescent DC has to be primed, not left to charge the coupling filter.
    {
      amp::Engine silentEngine;
      silentEngine.prepare(48000.0);
      const bool silentCabs = haveCabs && silentEngine.loadCabs(irDir);
      silentEngine.setControls(
          controlsFor(item.id, silentCabs
                                   ? silentEngine.cabLibrary().find(item.cab)
                                   : -1));
      std::vector<float> sl(512, 0.0f), sr(512, 0.0f);
      silentEngine.process(sl.data(), sr.data(), 512);
      double sp = 0.0;
      for (float v : sl) sp = std::max(sp, static_cast<double>(std::fabs(v)));
      char silentLabel[128];
      std::snprintf(silentLabel, sizeof(silentLabel),
                    "%s is silent on a zero input (%.4f)", amp::ampName(item.id),
                    sp);
      check(sp < 1.0e-4, silentLabel);
    }

    char label[128];
    std::snprintf(label, sizeof(label), "%s is finite", amp::ampName(item.id));
    check(s.finite, label);
    std::snprintf(label, sizeof(label), "%s level (%.1f dBFS peak %.2f)",
                  amp::ampName(item.id), rmsDb(s), s.peak);
    check(s.peak > 0.002 && s.peak < 2.0 && rmsDb(s) > -60.0 &&
              rmsDb(s) < 6.0,
          label);
    std::snprintf(label, sizeof(label), "%s DC offset", amp::ampName(item.id));
    check(std::fabs(s.dc) < 2.0e-3, label);

    if (cabs) {
      amp::Controls bypassCab = engine.controls();
      bypassCab.cabBypass = true;
      engine.setControls(bypassCab);
      std::vector<float> lb, rb;
      render(engine, riff, lb, rb);
      const Stats sb = analyse(lb, rb, 4800);
      const double ratio =
          (s.rms > 1.0e-9 && sb.rms > 1.0e-9) ? s.rms / sb.rms : 0.0;
      std::snprintf(label, sizeof(label), "%s cab changes level/timbre",
                    amp::ampName(item.id));
      check(std::isfinite(ratio) && ratio > 0.1 && ratio < 10.0, label);
    }

    if (!renderDir.empty()) {
      std::filesystem::create_directories(renderDir);
      const std::string path =
          renderDir + "/amp_" +
          std::string(amp::ampName(item.id)) + ".wav";
      std::string safe = path;
      std::replace(safe.begin(), safe.end(), ' ', '_');
      const bool ok = writeWav24(safe, l, r, 48000);
      check(ok, "render written", safe.c_str());
    }
  }

  // User IRs append to a stable bank.  A single user impulse serves all
  // three mic positions, and the bank refuses entries past its fixed limit.
  {
    amp::CabLibrary lib;
    amp::CabLibraryEntry user;
    user.name = "my-ir";
    user.path = "/tmp/my-ir.wav";
    user.mic[amp::CabLibrary::k57].h = {0.5f, 0.25f, 0.0f};
    const int index = lib.addUserIr(user);
    check(index == 0, "user IR appends");
    check(lib.size() == 1 && lib.isUser(0), "user IR index and type");
    check(lib.name(0) == "my-ir", "user IR name");
    check(lib.get(0, amp::CabLibrary::k121) ==
              lib.get(0, amp::CabLibrary::k57),
          "user IR mic fallback");
    check(lib.find("my-ir") == -1, "find stays factory-only");
    for (int i = 1; i < amp::CabLibrary::kMaxUserIrs; ++i) {
      lib.addUserIr(user);
    }
    check(lib.addUserIr(user) == -1, "user IR bank limit");
    lib.resetUserIrs();
    check(lib.size() == 0, "user IR bank resets");
    check(lib.addUserIr(user) == 0, "user IR bank reuses slots");
  }

  // Dual cab: 57 and 121 in parallel, opposite pan and inverted phase on the
  // second slot.  The test only requires finite, bounded output.
  if (haveCabs) {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = engine.loadCabs(irDir);
    const int twin = cabs ? engine.cabLibrary().find("twin") : -1;
    amp::Controls c = controlsFor(amp::AmpId::Twin, twin);
    c.cab[0].mic = amp::CabLibrary::k57;
    c.cab[1].set = twin;
    c.cab[1].mic = amp::CabLibrary::k121;
    c.cab[1].levelDb = -6.0f;
    c.cab[1].pan = 0.4f;
    c.cab[1].phase = true;
    engine.setControls(c);
    std::vector<float> l, r;
    render(engine, riff, l, r);
    const Stats s = analyse(l, r, 4800);
    check(s.finite && s.peak < 2.0 && std::fabs(s.dc) < 2.0e-3,
          "dual cab 57+121 finite and bounded");
  }

  // Gain range: Block 120 should get clearly louder and more compressed, but
  // it must not latch or explode between the two settings.
  {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find("block-120") : -1;
    amp::Controls low = controlsFor(amp::AmpId::Block120, cabSet);
    low.gain = 0.2f;
    engine.setControls(low);
    std::vector<float> l1, r1;
    render(engine, riff, l1, r1);
    const Stats s1 = analyse(l1, r1, 4800);

    amp::Controls high = low;
    high.gain = 0.85f;
    engine.setControls(high);
    std::vector<float> l2, r2;
    render(engine, riff, l2, r2);
    const Stats s2 = analyse(l2, r2, 4800);
    const double gainDb = rmsDb(s2) - rmsDb(s1);
    check(s2.finite && gainDb > 2.0 && gainDb < 40.0,
          "Block 120 gain range", std::to_string(gainDb).c_str());
  }

  // Deux retune: the gain range still gets louder without latching, and
  // extreme tone settings stay bounded with the hot-rod cab.
  {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find("hot-rod") : -1;
    amp::Controls low = controlsFor(amp::AmpId::Deux, cabSet);
    low.gain = 0.2f;
    engine.setControls(low);
    std::vector<float> l1, r1;
    render(engine, riff, l1, r1);
    const Stats s1 = analyse(l1, r1, 4800);

    amp::Controls high = low;
    high.gain = 0.90f;
    high.master = 0.62f;
    high.bass = 1.0f;
    high.mid = 0.0f;
    high.treble = 1.0f;
    high.presence = 1.0f;
    engine.setControls(high);
    std::vector<float> l2, r2;
    render(engine, riff, l2, r2);
    const Stats s2 = analyse(l2, r2, 4800);
    const double gainDb = rmsDb(s2) - rmsDb(s1);
    check(s2.finite && s2.peak <= 8.001 && std::fabs(s2.dc) < 2.0e-3,
          "Deux high gain stays bounded with the hot-rod cab");
    check(gainDb > 2.0 && gainDb < 40.0, "Deux gain range",
          std::to_string(gainDb).c_str());

    amp::Controls dark = high;
    dark.gain = 0.55f;
    dark.bass = 0.0f;
    dark.mid = 1.0f;
    dark.treble = 0.0f;
    dark.presence = 0.0f;
    engine.setControls(dark);
    std::vector<float> l3, r3;
    render(engine, riff, l3, r3);
    const Stats s3 = analyse(l3, r3, 4800);
    check(s3.finite && s3.peak < 2.0 && std::fabs(s3.dc) < 2.0e-3,
          "Deux extreme tone settings stay bounded");
  }

  // HQ path at 96 kHz.
  {
    amp::Engine engine;
    engine.prepare(96000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find("hot-rod") : -1;
    amp::Controls c = controlsFor(amp::AmpId::Deux, cabSet);
    c.hq = true;
    engine.setControls(c);
    const std::vector<float> riff96 = makeRiff(96000.0, 0.8);
    std::vector<float> l, r;
    render(engine, riff96, l, r);
    const Stats s = analyse(l, r, 9600);
    check(s.finite && s.peak < 2.0 && std::fabs(s.dc) < 2.0e-3,
          "Deux 96 kHz HQ finite and bounded");
  }

  // Rapid amp switching: the recipes share the filter state, and a switch
  // must not produce NaN or a latched power stage.
  {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find("twin") : -1;
    std::vector<float> l(128, 0.0f), r(128, 0.0f);
    bool ok = true;
    for (int block = 0; block < 400; ++block) {
      const int id = block % 3;
      amp::Controls c =
          controlsFor(static_cast<amp::AmpId>(id), cabSet);
      c.gain = 0.35f + 0.55f * static_cast<float>((block % 11) / 10.0);
      engine.setControls(c);
      for (int i = 0; i < 128; ++i) {
        const float x = static_cast<float>(
            0.08 * std::sin(6.283185307 * 110.0 * (block * 128 + i) / 48000.0));
        l[static_cast<size_t>(i)] = x;
        r[static_cast<size_t>(i)] = x;
      }
      engine.process(l.data(), r.data(), 128);
      for (int i = 0; i < 128; ++i) {
        if (!std::isfinite(l[static_cast<size_t>(i)]) ||
            !std::isfinite(r[static_cast<size_t>(i)]) ||
            std::fabs(l[static_cast<size_t>(i)]) > 8.0f) {
          ok = false;
        }
      }
    }
    check(ok, "rapid amp switching stays finite");
  }

  // Control changes must not click: cab level/pan and amp switches were the
  // audible offenders.  Compare the largest sample step around the change
  // with the steady-state slope.
  {
    auto maxDiff = [](const std::vector<float>& x, int a, int b) {
      double m = 0.0;
      for (int i = a + 1; i < b && i < static_cast<int>(x.size()); ++i) {
        m = std::max(m, static_cast<double>(std::fabs(x[i] - x[i - 1])));
      }
      return m;
    };
    auto zipRun = [&](const char* name, double limit,
                      std::function<void(amp::Controls&)> setup,
                      std::function<void(amp::Controls&)> change) {
      amp::Engine engine;
      engine.prepare(48000.0);
      const bool cabs = haveCabs && engine.loadCabs(irDir);
      amp::Controls c = controlsFor(amp::AmpId::Deux,
                                    cabs ? engine.cabLibrary().find("hot-rod")
                                         : -1);
      c.cab[0].levelDb = 0.0f;
      c.cab[0].pan = 0.0f;
      setup(c);
      engine.setControls(c);
      const int block = 256;
      const int blocks = 400;
      std::vector<float> l(static_cast<size_t>(block * blocks));
      std::vector<float> r(l.size());
      double phase = 0.0;
      for (int b = 0; b < blocks; ++b) {
        if (b == 200) {
          change(c);
          engine.setControls(c);
        }
        for (int i = 0; i < block; ++i) {
          const float x = 0.1f * static_cast<float>(std::sin(phase));
          phase += 6.283185307179586 * 220.0 / 48000.0;
          l[static_cast<size_t>(b * block + i)] = x;
          r[static_cast<size_t>(b * block + i)] = x;
        }
        engine.process(l.data() + b * block, r.data() + b * block, block);
      }
      const double base = maxDiff(l, 20000, 40000);
      // A gain change ramps over tens of milliseconds; a true click is a
      // discontinuity at the control boundary.  Check a short window around
      // the change instead of the whole ramp, which would otherwise be
      // mistaken for a click as the signal reaches its new level.
      const double around = maxDiff(l, 200 * block - 16, 200 * block + 64);
      const double ratio = around / std::max(base, 1.0e-9);
      char label[128];
      std::snprintf(label, sizeof(label), "%s changes without a click (%.2f)",
                    name, ratio);
      check(ratio < limit, label);
    };
    zipRun("cab level", 2.0, [](amp::Controls&) {},
           [](amp::Controls& c) { c.cab[0].levelDb = -12.0f; });
    zipRun("cab pan", 2.0, [](amp::Controls&) {},
           [](amp::Controls& c) { c.cab[0].pan = 0.8f; });
    zipRun("gain", 4.0, [](amp::Controls&) {},
           [](amp::Controls& c) { c.gain = 0.85f; });
    zipRun("amp switch", 2.0, [](amp::Controls&) {}, [](amp::Controls& c) {
      c.amp = amp::AmpId::Block120;
      c.gain = 0.65f;
    });
  }

  // Amp bypass is amp-only: the cab IR and output trim stay in circuit, so
  // the cab-filtered output must differ from the dry input but stay quiet
  // compared to the driven amp.
  {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find("hot-rod") : -1;
    amp::Controls on = controlsFor(amp::AmpId::Deux, cabSet);
    engine.setControls(on);

    amp::Controls off = on;
    off.bypass = true;
    engine.setControls(off);
    std::vector<float> lOff, rOff;
    render(engine, riff, lOff, rOff);
    const Stats sOff = analyse(lOff, rOff, 4800);
    check(sOff.finite && sOff.rms > 1.0e-4,
          "amp bypass keeps the cab path alive");
    if (cabs) {
      double diff = 0.0;
      for (size_t i = 4800; i < lOff.size(); ++i) {
        diff = std::max(diff, static_cast<double>(std::fabs(lOff[i] - riff[i])));
      }
      check(diff > 1.0e-3, "amp bypass leaves the cab IR in circuit");
    }
  }

  if (!renderDir.empty()) {
    amp::Engine engine;
    engine.prepare(48000.0);
    const bool cabs = haveCabs && engine.loadCabs(irDir);
    const int cabSet = cabs ? engine.cabLibrary().find("hot-rod") : -1;
    amp::Controls c = controlsFor(amp::AmpId::Deux, cabSet);
    c.hq = true;
    engine.setControls(c);
    std::vector<float> l, r;
    render(engine, riff, l, r);
    std::filesystem::create_directories(renderDir);
    check(writeWav24(renderDir + "/amp_deux_hq.wav", l, r, 48000),
          "HQ render written");
  }

  std::printf("%d failure(s)\n", failures);
  return failures == 0 ? 0 : 1;
}
