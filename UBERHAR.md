<!-- FableAi: Reduced to the design that is in the source today. Dated status
     snapshots and per-version notes that used to follow were removed; git has them. -->
# Uberhar technical overview

## Rendering contract

Native keeps guest vertex execution on the CPU and uses Vulkan for rasterization
and fragment shading. Combo may select GPU vertex work for eligible draws when its
pipeline is ready. Both prepare specialized fragment shaders in the background while
a complete generic shader keeps every draw on screen. First-use CPU translation, new
generic families and driver pipeline creation can still stall. The disk shader cache
stays enabled; the cold-playthrough goal is about behaving well without one.

The [preset policy](src/common/uberhar_test_profile.h) defines the effective settings
of each mode. A game restart is required after changing modes or worker settings.

## CPU work and ordering

Eligible vertex batches reuse CPU JIT bindings, input plans and worker pools.
Independent packets run concurrently; ordered reconciliation and GPU consumers keep
their dependencies. The ordered-prefix path lets the owner thread assemble finished
vertices while later CPU shading completes, then joins before the remaining
submission. No speculative GPU draw is issued.

Success is measured in complete, correct frames at stable pacing. Thread count, CPU
occupancy and GPU draw share are not goals in themselves.

## Where things are

| Path | Contents |
| --- | --- |
| `src/core`, `src/audio_core`, `src/network`, `src/input_common` | 3DS system emulation (kernel, services, loaders, audio, networking, input). |
| `src/video_core/pica` | PICA200 command processing, vertex shader execution and the CPU draw queue. |
| `src/video_core/renderer_vulkan` | The Vulkan renderer: pipeline and shader caches, render passes, streaming buffers. |
| `src/video_core/renderer_software`, `renderer_opengl` | Reference rasterizer and the OpenGL ES presenter it uses. |
| `src/common` | Shared utilities, settings, logging and the parallel work pool. |
| `src/android` | The Android app (Kotlin) and its JNI layer. |
| `src/tests`, `tools/uberhar` | C++ unit tests and host-side checks of renderer logic. |

## Diagnostics

Logging is asynchronous: emulation threads format a message and queue it; a single
logger thread writes the file and flushes at most once a second (errors flush at
once). Renderer measurements are counters that are reported every few seconds, never
per draw. GPU pass timing (`uberhar_gpu_observer`) and the frame workload census are
off unless enabled. Formats are described in
[UBERHAR_DIAGNOSTICS.md](docs/UBERHAR_DIAGNOSTICS.md),
[UBERHAR_FRAME_TELEMETRY.md](docs/UBERHAR_FRAME_TELEMETRY.md) and
[UBERHAR_RENDER_PASS_DIAGNOSTICS.md](docs/UBERHAR_RENDER_PASS_DIAGNOSTICS.md).
