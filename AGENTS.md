<!-- FableAi: Replaces 850 lines of stacked, mutually superseding session directives
     with the standing rules only. Task-specific instructions belong in the task. -->
# Uberhar development rules

These rules apply to every contributor and coding agent.

## Scope

- Android ARM64 and Vulkan only. The Linux CMake configuration exists to compile
  and run tests. Do not add code for other platforms or frontends.
- This is one codebase. Code inherited from Azahar is ours to change or delete;
  do not keep an upstream path next to a replacement for it.

## Rendering

- Never skip a guest draw to hide work, and never substitute another renderer mode
  silently. Presentation may repeat or drop displayed frames; guest rendering may not.
- One way to do each thing in hot loops. An experiment that did not win is removed,
  not left behind a toggle.
- No allocation, logging, clock read or lock per draw or per vertex unless it is
  the work itself. Measurements are counters reported on a timer.

## Code

- C++20 for the core, Kotlin for the app. Format with `.clang-format` and ktlint.
- Comments say what the code does and why, in the present tense. Version numbers and
  change history belong in the commit message.
- Every comment written by an AI starts with that author's tag, so a later reader can
  tell who wrote which code: `AstraEH:`, `AstraPro:`, `CodexAstraUlt:`,
  `CodexAstraUlt-2:` and `CodexAstraLocal:` for the earlier ChatGPT/Codex work, and
  `FableAi:` for Claude's. Keep existing tags when editing nearby code; never rewrite
  another author's tag as your own.
- Delete what you replace: settings, strings, tests and documents included.

## Tests and builds

- A test executes production code and checks behavior. Tests that search source
  text for strings or comments are not accepted.
- Report host tests, CI results and device results separately. A green build or a
  passing host test does not show that a game runs correctly or faster.
- Release builds come only from `uberhar/hybrid-shaders` through
  `uberhar-alpha.yml`. Working branches build through `uberhar-branch.yml` as a
  separately named, separately signed app.
- Never commit signing keys or passwords.

## Licensing

Inherited files keep their Citra/Azahar copyright headers. New files use the same
GPL-2.0-or-later header with the Uberhar Project named as author.
