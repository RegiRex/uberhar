#!/usr/bin/env python3
"""FableAi: Run the renderer's real SwapBuffers and RenderToWindow bodies on the host.

The two functions are cut out of renderer_vulkan.cpp and compiled against a shell that
only counts what they call: preparing the screens, composing and presenting a window,
a submit without a wait (Flush) and one with a wait (Finish). No Vulkan, no device.

What it pins:
- option off: every VBlank composes and presents, as before;
- option on: a VBlank with no new image prepares, composes and presents nothing, and
  hands the recorded work over with Flush, never with Finish;
- the image is presented again after 6 unchanged VBlanks;
- with two windows both show the same image and the flag is lowered after the second;
- a screenshot asked for at an unchanged VBlank is still prepared and taken;
- the 5 s "eye preparation" line and the end-of-frame calls run at every VBlank.
--mutants proves each of those fails when the code is broken in the matching way.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src/video_core/renderer_vulkan/renderer_vulkan.cpp"
HEADER = ROOT / "src/video_core/renderer_vulkan/renderer_vulkan.h"


def extract_function(source: str, signature: str) -> str:
    start = source.index(signature)
    end = source.index("\n}\n", start) + 3
    return source[start:end]


SHELL = r'''
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
using u32 = std::uint32_t;
using u64 = std::uint64_t;
#define ASSERT(x) do { if (!(x)) { std::puts("FAIL: ASSERT " #x); std::exit(1); } } while (0)
#include <cstdlib>
struct Counters {
    int prepared{}, composed{}, presented{}, flushes{}, finishes{}, submits_with_frame{};
    int screenshots{}, eye_logs{}, start_swap{}, end_swap{}, tick_frame{}, end_frame{};
    int main_presented{}, secondary_presented{};
} n;
#define LOG_INFO(...) (++n.eye_logs)
namespace Core { struct PerfStats { static bool game_frames_updated;
    void StartSwap() { ++n.start_swap; } void EndSwap() { ++n.end_swap; } };
bool PerfStats::game_frames_updated = true; }
namespace Settings {
enum class LayoutOption { Default, SeparateWindows };
template <class T> struct Value { T v{}; T GetValue() const { return v; } };
struct Values { Value<bool> use_skip_duplicate_frames; Value<LayoutOption> layout_option;
    Value<float> bg_red, bg_green, bg_blue; } values;
}
namespace Layout { struct FramebufferLayout { u32 width{400}, height{480}; }; }
namespace Frontend { struct EmuWindow { Layout::FramebufferLayout layout;
    const Layout::FramebufferLayout& GetFramebufferLayout() const { return layout; }
    void PollEvents() {} }; }
namespace Vulkan {
struct Frame { u32 width{400}, height{480}; int render_ready{}; };
struct Instance {};
struct Scheduler {
    void Flush() { ++n.flushes; }
    void Flush(int) { ++n.submits_with_frame; }
    void Finish() { ++n.finishes; }
};
struct PresentWindow {
    bool secondary{};
    Frame frame;
    PresentWindow() = default;
    PresentWindow(Frontend::EmuWindow&, Instance&, Scheduler&, bool) : secondary{true} {}
    Frame* GetRenderFrame() { return &frame; }
    void WaitPresent() {}
    void RecreateFrame(Frame* f, u32 w, u32 h) { f->width = w; f->height = h; }
    void Present(Frame*) { ++n.presented; ++(secondary ? n.secondary_presented : n.main_presented); }
};
struct ClearColor { float float32[4]; };
struct RendererSettings { std::atomic_bool screenshot_requested{false}; };
struct RendererVulkan {
    struct System { std::unique_ptr<Core::PerfStats> perf_stats{new Core::PerfStats}; } system;
    RendererSettings settings;
    Frontend::EmuWindow render_window;
    Frontend::EmuWindow* secondary_window{};
    Instance instance;
    Scheduler scheduler;
    PresentWindow main_present_window;
    std::unique_ptr<PresentWindow> secondary_present_window_ptr;
    struct Rasterizer { void TickFrame() { ++n.tick_frame; } } rasterizer;
    ClearColor clear_color{};
    bool prepare_displayed_eye_only{};
    int prepared_mono_eye{};
    u64 presentation_prepared{}, presentation_omitted{};
    std::chrono::steady_clock::time_point presentation_next_report{};
    bool isSecondaryWindow{}, secondaryWindowEnabled{}, screenRendered{};
    MEMBERS
    bool IsLowRefreshRate() const { return false; }
    void EndFrame() { ++n.end_frame; }
    void PrepareRendertarget(bool = false) { ++n.prepared; }
    void DrawScreens(Frame*, const Layout::FramebufferLayout&, bool) { ++n.composed; }
    // The real one consumes the request the same way.
    void RenderScreenshot() { if (settings.screenshot_requested.exchange(false)) ++n.screenshots; }
    void RenderToWindow(PresentWindow& window, const Layout::FramebufferLayout& layout,
                        bool flipped, bool present_image);
    void SwapBuffers();
};
FUNCTIONS
} // namespace Vulkan

static int checks = 0, failures = 0;
static void Require(bool value, const char* message) {
    ++checks;
    if (!value) { std::printf("FAIL: %s\n", message); ++failures; }
}

int main() {
    using Core::PerfStats;
    // One window. Option off: every VBlank composes and presents, changed or not.
    {
        n = {}; PerfStats::game_frames_updated = true;
        Vulkan::RendererVulkan r;
        Settings::values.use_skip_duplicate_frames.v = false;
        for (int vblank = 0; vblank < 20; ++vblank) {
            if (vblank % 2 == 0) PerfStats::game_frames_updated = true;
            r.SwapBuffers();
        }
        Require(n.prepared == 20 && n.composed == 20 && n.presented == 20, "option off presents all");
        Require(n.flushes == 0 && n.finishes == 0, "option off adds no submit of its own");
        Require(n.end_swap == 20 && n.tick_frame == 20 && n.end_frame == 20, "frame end, option off");
    }
    Settings::values.use_skip_duplicate_frames.v = true;
    // A game at 30 frames a second: half the VBlanks present, the others only flush.
    {
        n = {}; PerfStats::game_frames_updated = true;
        Vulkan::RendererVulkan r;
        for (int vblank = 0; vblank < 20; ++vblank) {
            if (vblank % 2 == 0) PerfStats::game_frames_updated = true;
            r.SwapBuffers();
            Require(!PerfStats::game_frames_updated, "flag lowered after each VBlank");
        }
        Require(n.prepared == 10 && n.composed == 10 && n.presented == 10, "30 fps presents half");
        Require(n.submits_with_frame == 10, "one submit per presented window");
        Require(n.flushes == 10, "an unchanged VBlank flushes");
        Require(n.finishes == 0, "nothing waits for the GPU");
        Require(n.start_swap == 20 && n.end_swap == 20 && n.tick_frame == 20 && n.end_frame == 20,
                "frame end runs at every VBlank");
        Require(n.eye_logs == 1, "the periodic line is written although its VBlank may be unchanged");
    }
    // The periodic line when the VBlank it falls on is an unchanged one.
    {
        n = {}; PerfStats::game_frames_updated = false;
        Vulkan::RendererVulkan r;
        r.SwapBuffers();
        Require(n.presented == 0 && n.eye_logs == 1, "periodic line outside the condition");
    }
    // A game that never swaps: presented once in every 6 VBlanks, never stuck.
    {
        n = {}; PerfStats::game_frames_updated = false;
        Vulkan::RendererVulkan r;
        for (int vblank = 1; vblank <= 60; ++vblank) {
            r.SwapBuffers();
            Require(n.presented == vblank / 6, "forced present at each 6th unchanged VBlank");
        }
        Require(n.prepared == 10 && n.composed == 10 && n.flushes == 50 && n.finishes == 0,
                "forced presents prepare and compose");
        // A new image right after a forced present is shown at once and restarts the count.
        PerfStats::game_frames_updated = true;
        r.SwapBuffers();
        Require(n.presented == 11, "changed frame presents");
        for (int vblank = 0; vblank < 5; ++vblank) r.SwapBuffers();
        Require(n.presented == 11, "5 unchanged VBlanks after a frame do not present");
        r.SwapBuffers();
        Require(n.presented == 12, "the 6th does");
    }
    // A screenshot asked for at an unchanged VBlank: prepared and taken, nothing presented.
    {
        n = {}; PerfStats::game_frames_updated = false;
        Vulkan::RendererVulkan r;
        r.settings.screenshot_requested = true;
        r.SwapBuffers();
        Require(n.screenshots == 1 && n.prepared == 1, "screenshot at an unchanged VBlank");
        Require(n.presented == 0 && n.composed == 0 && n.flushes == 1, "and no present for it");
        Require(!r.settings.screenshot_requested, "request consumed");
        r.SwapBuffers();
        Require(n.screenshots == 1 && n.prepared == 1, "no second screenshot");
        // And at a changed one.
        PerfStats::game_frames_updated = true;
        r.settings.screenshot_requested = true;
        r.SwapBuffers();
        Require(n.screenshots == 2 && n.prepared == 2 && n.presented == 1, "screenshot, changed");
    }
    // Two windows (the Thor's two screens): both present the same image, then the flag falls.
    {
        n = {}; PerfStats::game_frames_updated = true;
        Vulkan::RendererVulkan r;
        Frontend::EmuWindow second;
        r.secondary_window = &second;
        Settings::values.layout_option.v = Settings::LayoutOption::SeparateWindows;
        for (int vblank = 0; vblank < 20; ++vblank) {
            if (vblank % 2 == 0) PerfStats::game_frames_updated = true;
            r.SwapBuffers();
            Require(!PerfStats::game_frames_updated, "flag lowered after the second window");
        }
        Require(n.main_presented == 10 && n.secondary_presented == 10, "both windows, half the VBlanks");
        Require(n.prepared == 10 && n.flushes == 10 && n.finishes == 0, "two windows, one preparation");
        for (int vblank = 0; vblank < 12; ++vblank) r.SwapBuffers();
        Require(n.main_presented == 12 && n.secondary_presented == 12, "forced present, both windows");
        Settings::values.layout_option.v = Settings::LayoutOption::Default;
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
'''

# FableAi: Each mutant breaks one promise; the harness must then fail.
MUTANTS = {
    "finish-at-unchanged-vblank": ("        scheduler.Flush();\n    } else if (!screenRendered) {",
                                   "        scheduler.Finish();\n    } else if (!screenRendered) {"),
    "no-submit-at-unchanged-vblank": ("        scheduler.Flush();\n    } else if (!screenRendered) {",
                                      "    } else if (!screenRendered) {"),
    "no-forced-present": ("unchanged_vblanks >= MAX_UNCHANGED_VBLANKS", "false"),
    "forced-present-late": ("unchanged_vblanks >= MAX_UNCHANGED_VBLANKS",
                            "unchanged_vblanks > MAX_UNCHANGED_VBLANKS"),
    "count-never-restarts": ("Core::PerfStats::game_frames_updated ? 0 : unchanged_vblanks + 1",
                             "unchanged_vblanks + 1"),
    "always-prepare": ("    if (present_image || screenshot) {\n        PrepareRendertarget();\n    }",
                       "    PrepareRendertarget();"),
    "screenshot-not-prepared": ("    if (present_image || screenshot) {\n        PrepareRendertarget();",
                                "    if (present_image) {\n        PrepareRendertarget();"),
    "screenshot-dropped": ("    if (present_image || screenshot) {\n        RenderScreenshot();",
                           "    if (present_image) {\n        RenderScreenshot();"),
    "option-ignored": ("const bool present_image = !skips_duplicates ||", "const bool present_image ="),
    "flag-lowered-after-first-window": (
        "if ((secondaryWindowEnabled && isSecondaryWindow) || (!secondaryWindowEnabled)) {", "{"),
    "flag-never-lowered": ("            Core::PerfStats::game_frames_updated = false;\n", ""),
}


def build_and_run(source: str, header: str, out: Path, name: str,
                  android: bool = False) -> tuple[int, str]:
    functions = "\n".join(extract_function(source, signature) for signature in (
        "void RendererVulkan::RenderToWindow(", "void RendererVulkan::SwapBuffers()"))
    # The real counter and its limit, as declared in the header.
    start = header.index("    static constexpr u32 MAX_UNCHANGED_VBLANKS")
    members = header[start:header.index("\n", header.index("u32 unchanged_vblanks", start)) + 1]
    cpp = out / f"{name}.cpp"
    cpp.write_text(SHELL.replace("MEMBERS", members).replace("FUNCTIONS", functions))
    exe = out / name
    # FableAi: SwapBuffers finds its second window differently on Android; build that too.
    compiled = subprocess.run(["c++", "-std=c++20", "-O1", "-Wall", "-Werror", "-Wno-unused",
                               *(["-DANDROID"] if android else []), str(cpp), "-o", str(exe)],
                              capture_output=True, text=True)
    if compiled.returncode:
        raise RuntimeError(f"{name}: the harness does not compile\n{compiled.stderr}")
    ran = subprocess.run([str(exe)], capture_output=True, text=True)
    return ran.returncode, ran.stdout


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--mutants", action="store_true")
    parser.add_argument("--output", type=Path,
                        default=ROOT / "build/uberhar-probe/present-changed-frames")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix="run-", dir=args.output))
    source, header = SOURCE.read_text(), HEADER.read_text()
    for android in (False, True):
        label = "android" if android else "desktop"
        code, text = build_and_run(source, header, out, f"baseline-{label}", android)
        if code:
            raise SystemExit(f"present-changed-frames baseline ({label}) failed:\n" + text)
        print(f"baseline {label}: PASS (" + text.strip() + ")")
    if args.mutants:
        for name, (old, new) in MUTANTS.items():
            if source.count(old) != 1:
                raise SystemExit(f"mutant {name}: its seam is no longer in the source exactly once")
            for android in (False, True):
                label = "android" if android else "desktop"
                code, text = build_and_run(source.replace(old, new), header, out,
                                           f"{name}-{label}", android)
                if not code:
                    raise SystemExit(f"mutant {name} ({label}) was not caught")
            print(f"{name}: caught")
    print(f"Proof: {out}")


if __name__ == "__main__":
    main()
