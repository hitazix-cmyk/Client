// Client Mod for LeviLauncher (Android, arm64).
// Everything here uses only the public preloader API plus system EGL symbols,
// so it does not depend on Minecraft-version-specific offsets.
//
// Modules (all appear in LeviLauncher's in-game Mod Menu):
//   Watermark, FPS Counter, CPS Counter (screen taps), Clock,
//   Custom Crosshair, Uncap FPS (vsync off)

#include <EGL/egl.h>
#include <android/log.h>
#include <dlfcn.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <pl/Input.hpp>
#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using pl::modmenu::ConfigType;
using pl::modmenu::DrawCommand;
using pl::modmenu::DrawCommandType;

constexpr const char *kTag = "ClientMod";

void logi(const char *msg) { __android_log_print(ANDROID_LOG_INFO, kTag, "%s", msg); }

// ---------------------------------------------------------------- modules
enum ModuleIndex { Watermark, Fps, Cps, ClockMod, Crosshair, UncapFps, ModuleCount };

struct ModuleDef {
  const char *id;
  const char *name;
  const char *description;
  bool hud;        // text HUD module with x/y/color settings
  int defaultX;
  int defaultY;
  bool defaultOn;
};

constexpr ModuleDef kDefs[ModuleCount] = {
    {"client.watermark", "Watermark", "Shows the client name on screen.", true, 10, 10, true},
    {"client.fps", "FPS Counter", "Shows frames per second.", true, 10, 36, false},
    {"client.cps", "CPS Counter", "Shows screen taps per second.", true, 10, 62, false},
    {"client.clock", "Clock", "Shows the local time.", true, 10, 88, false},
    {"client.crosshair", "Custom Crosshair", "Draws a configurable crosshair.", false, 0, 0, false},
    {"client.uncapfps", "Uncap FPS", "Turns vsync off so the game can render above the refresh rate.", false, 0, 0, false},
};

struct ModuleState {
  std::atomic<bool> on{false};
  std::atomic<int> x{10};
  std::atomic<int> y{10};
  std::atomic<std::uint32_t> color{0xFFFFFFFFu};
};

ModuleState g_state[ModuleCount];

// crosshair settings
std::atomic<int> g_chSize{10};
std::atomic<int> g_chThick{2};
std::atomic<int> g_chGap{4};

int indexOf(std::string_view id) {
  for (int i = 0; i < ModuleCount; ++i)
    if (id == kDefs[i].id) return i;
  return -1;
}

std::uint32_t parseColor(std::string_view v, std::uint32_t fallback) {
  if (v.size() != 7 && v.size() != 9) return fallback;
  if (v.front() != '#') return fallback;
  const std::string hex(v.substr(1));
  char *end = nullptr;
  const unsigned long n = std::strtoul(hex.c_str(), &end, 16);
  if (end == hex.c_str() || *end != '\0') return fallback;
  return hex.size() == 6 ? (0xFF000000u | static_cast<std::uint32_t>(n))
                         : static_cast<std::uint32_t>(n);
}

// ---------------------------------------------------------------- game hooks (system EGL)
std::atomic<std::uint64_t> g_frames{0};
std::atomic<bool> g_applyInterval{false};

using SwapBuffersFn = EGLBoolean (*)(EGLDisplay, EGLSurface);
using SwapIntervalFn = EGLBoolean (*)(EGLDisplay, EGLint);
using GetDisplayFn = EGLDisplay (*)();

SwapBuffersFn g_origSwapBuffers = nullptr;
SwapIntervalFn g_origSwapInterval = nullptr;
GetDisplayFn g_getCurrentDisplay = nullptr;

EGLBoolean hookSwapBuffers(EGLDisplay display, EGLSurface surface) {
  g_frames.fetch_add(1, std::memory_order_relaxed);
  if (g_applyInterval.exchange(false) && g_origSwapInterval && g_getCurrentDisplay) {
    g_origSwapInterval(g_getCurrentDisplay(), g_state[UncapFps].on.load() ? 0 : 1);
  }
  return g_origSwapBuffers ? g_origSwapBuffers(display, surface) : EGL_FALSE;
}

EGLBoolean hookSwapInterval(EGLDisplay display, EGLint interval) {
  if (g_state[UncapFps].on.load()) interval = 0;
  return g_origSwapInterval ? g_origSwapInterval(display, interval) : EGL_FALSE;
}

void installHooks() {
  g_getCurrentDisplay = reinterpret_cast<GetDisplayFn>(dlsym(RTLD_DEFAULT, "eglGetCurrentDisplay"));
  void *swapBuffers = dlsym(RTLD_DEFAULT, "eglSwapBuffers");
  void *swapInterval = dlsym(RTLD_DEFAULT, "eglSwapInterval");
  if (swapBuffers) {
    const int r = pl::memory::hook(swapBuffers, reinterpret_cast<void *>(&hookSwapBuffers),
                                   reinterpret_cast<void **>(&g_origSwapBuffers));
    logi(r == 0 ? "hooked eglSwapBuffers" : "failed to hook eglSwapBuffers");
  } else {
    logi("eglSwapBuffers not found");
  }
  if (swapInterval) {
    const int r = pl::memory::hook(swapInterval, reinterpret_cast<void *>(&hookSwapInterval),
                                   reinterpret_cast<void **>(&g_origSwapInterval));
    logi(r == 0 ? "hooked eglSwapInterval" : "failed to hook eglSwapInterval");
  } else {
    logi("eglSwapInterval not found");
  }
}

// ---------------------------------------------------------------- CPS (taps)
std::mutex g_tapMutex;
std::deque<Clock::time_point> g_taps;

bool onTouch(const pl::input::TouchEvent &e) {
  // Android MotionEvent: 0 = ACTION_DOWN, 5 = ACTION_POINTER_DOWN
  if (e.action == 0 || e.action == 5) {
    std::lock_guard<std::mutex> lock(g_tapMutex);
    g_taps.push_back(Clock::now());
  }
  return false;  // never consume input
}

int currentCps() {
  std::lock_guard<std::mutex> lock(g_tapMutex);
  const auto cutoff = Clock::now() - 1s;
  while (!g_taps.empty() && g_taps.front() < cutoff) g_taps.pop_front();
  return static_cast<int>(g_taps.size());
}

// ---------------------------------------------------------------- HUD drawing
void addTextBox(std::vector<DrawCommand> &out, float x, float y, const std::string &text,
                std::uint32_t color) {
  const float width = static_cast<float>(text.size()) * 9.5f + 12.0f;
  DrawCommand bg;
  bg.type = DrawCommandType::RectFilled;
  bg.x = x;
  bg.y = y;
  bg.w = width;
  bg.h = 22.0f;
  bg.color = 0x90000000u;
  out.push_back(bg);

  DrawCommand t;
  t.type = DrawCommandType::Text;
  t.x = x + 6.0f;
  t.y = y + 3.0f;
  t.color = color;
  t.size = 16.0f;
  t.text = text;
  out.push_back(t);
}

void addRect(std::vector<DrawCommand> &out, float x, float y, float w, float h, std::uint32_t color) {
  DrawCommand r;
  r.type = DrawCommandType::RectFilled;
  r.x = x;
  r.y = y;
  r.w = w;
  r.h = h;
  r.color = color;
  out.push_back(r);
}

std::string clockText() {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
  localtime_r(&now, &tm);
  char buf[16];
  std::strftime(buf, sizeof(buf), "%H:%M", &tm);
  return buf;
}

std::atomic<bool> g_running{false};
std::thread g_thread;
bool g_wasShown[ModuleCount] = {};

void submit(int index, const std::vector<DrawCommand> &cmds) {
  pl::modmenu::submitDrawCommands(kDefs[index].id, std::span<const DrawCommand>(cmds));
}

void hudLoop() {
  std::uint64_t lastFrames = g_frames.load();
  auto lastTime = Clock::now();
  float fps = 0.0f;
  while (g_running.load()) {
    std::this_thread::sleep_for(250ms);

    const auto now = Clock::now();
    const std::uint64_t frames = g_frames.load();
    const float dt = std::chrono::duration<float>(now - lastTime).count();
    if (dt > 0.0f) fps = static_cast<float>(frames - lastFrames) / dt;
    lastFrames = frames;
    lastTime = now;

    for (int i = 0; i < ModuleCount; ++i) {
      const bool on = g_state[i].on.load();
      if (!on) {
        if (g_wasShown[i]) {
          submit(i, {});  // clear
          g_wasShown[i] = false;
        }
        continue;
      }
      std::vector<DrawCommand> cmds;
      const float x = static_cast<float>(g_state[i].x.load());
      const float y = static_cast<float>(g_state[i].y.load());
      const std::uint32_t color = g_state[i].color.load();
      switch (i) {
        case Watermark: addTextBox(cmds, x, y, "Client", color); break;
        case Fps: addTextBox(cmds, x, y, std::to_string(static_cast<int>(fps + 0.5f)) + " FPS", color); break;
        case Cps: addTextBox(cmds, x, y, std::to_string(currentCps()) + " CPS", color); break;
        case ClockMod: addTextBox(cmds, x, y, clockText(), color); break;
        case Crosshair: {
          const auto size = pl::modmenu::getHudSurfaceSize();
          const float cx = size.width * 0.5f;
          const float cy = size.height * 0.5f;
          const float len = static_cast<float>(g_chSize.load());
          const float th = static_cast<float>(g_chThick.load());
          const float gap = static_cast<float>(g_chGap.load());
          addRect(cmds, cx - gap - len, cy - th * 0.5f, len, th, color);  // left
          addRect(cmds, cx + gap, cy - th * 0.5f, len, th, color);        // right
          addRect(cmds, cx - th * 0.5f, cy - gap - len, th, len, color);  // top
          addRect(cmds, cx - th * 0.5f, cy + gap, th, len, color);        // bottom
          break;
        }
        default: break;  // UncapFps has no HUD
      }
      if (!cmds.empty()) {
        submit(i, cmds);
        g_wasShown[i] = true;
      }
    }
  }
}

// ---------------------------------------------------------------- menu callbacks
void onToggle(std::string_view moduleId, bool enabled) {
  const int i = indexOf(moduleId);
  if (i < 0) return;
  g_state[i].on.store(enabled);
  if (i == UncapFps) g_applyInterval.store(true);
}

void onConfig(std::string_view moduleId, std::string_view key, std::string_view value) {
  const int i = indexOf(moduleId);
  if (i < 0) return;
  const std::string v(value);
  if (key == "x") g_state[i].x.store(std::atoi(v.c_str()));
  else if (key == "y") g_state[i].y.store(std::atoi(v.c_str()));
  else if (key == "color") g_state[i].color.store(parseColor(value, 0xFFFFFFFFu));
  else if (i == Crosshair && key == "size") g_chSize.store(std::atoi(v.c_str()));
  else if (i == Crosshair && key == "thickness") g_chThick.store(std::atoi(v.c_str()));
  else if (i == Crosshair && key == "gap") g_chGap.store(std::atoi(v.c_str()));
}

bool registerAll() {
  bool ok = true;
  for (int i = 0; i < ModuleCount; ++i) {
    const ModuleDef &d = kDefs[i];
    g_state[i].on.store(d.defaultOn);
    g_state[i].x.store(d.defaultX);
    g_state[i].y.store(d.defaultY);

    pl::modmenu::ModuleBuilder b(d.id, d.name);
    b.description(d.description).defaultEnabled(d.defaultOn).onToggle(onToggle).onConfigChanged(onConfig);
    if (d.hud) {
      b.config("x", "Position X", ConfigType::SliderInt, std::to_string(d.defaultX), "0", "3000");
      b.config("y", "Position Y", ConfigType::SliderInt, std::to_string(d.defaultY), "0", "1500");
      b.config("color", "Color", ConfigType::Color, "#FFFFFF");
    }
    if (i == Crosshair) {
      b.config("size", "Arm length", ConfigType::SliderInt, "10", "2", "60");
      b.config("thickness", "Thickness", ConfigType::SliderInt, "2", "1", "10");
      b.config("gap", "Center gap", ConfigType::SliderInt, "4", "0", "30");
      b.config("color", "Color", ConfigType::Color, "#FFFFFF");
    }
    ok = b.registerModule() && ok;
  }
  return ok;
}

// ---------------------------------------------------------------- lifecycle
class ClientMod {
 public:
  bool load(pl::mod::ModContext &) {
    logi("load");
    installHooks();
    pl::input::registerTouchCallback(onTouch);
    return registerAll();
  }

  bool enable(pl::mod::ModContext &) {
    logi("enable");
    if (!g_running.exchange(true)) g_thread = std::thread(hudLoop);
    return true;
  }

  bool disable(pl::mod::ModContext &) {
    logi("disable");
    if (g_running.exchange(false) && g_thread.joinable()) g_thread.join();
    return true;
  }

  bool unload(pl::mod::ModContext &) {
    logi("unload");
    for (int i = 0; i < ModuleCount; ++i) pl::modmenu::unregisterModule(kDefs[i].id);
    return true;
  }
};

ClientMod g_mod;

}  // namespace

PL_REGISTER_MOD(ClientMod, g_mod)
