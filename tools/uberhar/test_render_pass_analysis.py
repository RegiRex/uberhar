#!/usr/bin/env python3
"""CodexAstraUlt-2: Exercise real formatter compatibility and reject misleading pass ratios."""

import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

import analyze_render_passes as analysis


ROOT = Path(__file__).resolve().parents[2]
SOURCE_ROOT = ROOT
OUTPUT = None


def compile_formatter(source_root, output):
    """CodexAstraUlt-2: Compile the production formatter/fields with real counters and fmt."""
    cpp_path = source_root / "src/video_core/renderer_vulkan/vk_render_manager.cpp"
    header_path = source_root / "src/video_core/renderer_vulkan/vk_render_manager.h"
    helper_path = source_root / "src/video_core/renderer_vulkan/uberhar_pass_counters.h"
    cpp, header = cpp_path.read_text(), header_path.read_text()
    signature = "void RenderManager::ReportPassCounters(bool final) noexcept {"
    start = cpp.index(signature)
    method = cpp[start:cpp.index("\n}\n", start) + 3]
    first = header.index("    bool counter_enabled{}")
    fields = header[first:header.index("    // CodexAstraLocal TEST-ONLY LOG: Fixed residency", first)]
    scaffold = r'''
// CodexAstraUlt-2: Only the logging sink is replaced; production formatting runs unchanged.
#define FMT_HEADER_ONLY
#include <chrono>
#include <iostream>
#include <fmt/ranges.h>
#include "video_core/renderer_vulkan/uberhar_pass_counters.h"
#define LOG_INFO_DIAGNOSTIC(category, ...) std::cout << fmt::format(__VA_ARGS__) << "\n"
namespace Vulkan {
using u64 = std::uint64_t;
class RenderManager { public:
FIELDS
void ReportPassCounters(bool final) noexcept;
};
METHOD
}
int main() {
    using namespace Vulkan;
    RenderManager manager;
    manager.counter_stream = 1;
    manager.counter_session = 9;
    manager.counter_title = 0x0004000000055F00ULL;
    const auto pass = [&](PassCounters::Kind kind) {
        manager.pass_counters.Begin(kind, 64);
        manager.pass_counters.Draw(kind);
        manager.pass_counters.End(kind, 0);
    };
    const auto frame = [&](unsigned swaps) {
        manager.counter_submissions = manager.counter_callback_submissions = swaps;
        manager.counter_command_lists = manager.counter_callback_command_lists = swaps * 2;
        manager.pass_counters.FinishFrame();
    };
    pass(PassCounters::Kind::Framebuffer);
    pass(PassCounters::Kind::Framebuffer);
    frame(1);
    manager.ReportPassCounters(false);
    pass(PassCounters::Kind::Framebuffer);
    pass(PassCounters::Kind::Utility);
    pass(PassCounters::Kind::Presentation);
    frame(2);
    manager.pass_counters.Compute(PassCounters::ComputeKind::Rectangle);
    pass(PassCounters::Kind::Framebuffer);
    pass(PassCounters::Kind::Framebuffer);
    pass(PassCounters::Kind::Utility);
    pass(PassCounters::Kind::Utility);
    pass(PassCounters::Kind::Clear);
    frame(3);
    manager.ReportPassCounters(false);
    pass(PassCounters::Kind::Clear);
    manager.counter_submissions = 4;
    manager.counter_command_lists = 8;
    manager.ReportPassCounters(true);
}
'''.replace("FIELDS", fields).replace("METHOD", method)
    output.mkdir(parents=True, exist_ok=True)
    source = output / "formatter.cpp"
    source.write_text(scaffold)
    executable = output / "formatter"
    command = [os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
               "-I" + str(source_root / "src"), "-I" + str(source_root / "externals/fmt/include"),
               str(source), "-o", str(executable)]
    proof = {"scope": "production formatter and counters with host logging sink; not Vulkan/device execution",
             "command": command,
             "source_sha256": {str(path.relative_to(source_root)): hashlib.sha256(path.read_bytes()).hexdigest()
                               for path in (cpp_path, header_path, helper_path,
                                            source_root / "tools/uberhar/analyze_render_passes.py",
                                            source_root / "tools/uberhar/test_render_pass_analysis.py")}}
    for phase, arguments in (("compile", command), ("run", [str(executable)])):
        completed = subprocess.run(arguments, capture_output=True, text=True, timeout=90)
        (output / (phase + ".stdout")).write_text(completed.stdout)
        (output / (phase + ".stderr")).write_text(completed.stderr)
        proof[phase + "_exit"] = completed.returncode
        (output / "provenance.json").write_text(json.dumps(proof, indent=2) + "\n")
        if completed.returncode:
            raise RuntimeError(f"{phase} failed; see {output}: {completed.stderr}")
    path = output / "records.log"
    path.write_text(completed.stdout)
    return analysis.read_records([path])


def serialize(data):
    """CodexAstraUlt-2: Build synthetic wire defects after validating the real formatter."""
    return "[1.23] Render_Vulkan <Info>: " + analysis.PREFIX + " ".join(
        f"{key}=[{','.join(map(str, value))}]" if isinstance(value, list) else f"{key}={value}"
        for key, value in data.items())


def sample(seq=1, values=(), window=None, *, final=0, tail=0, title="0004000000055F00", source="capture.log"):
    """CodexAstraUlt-2: Explicit synthetic pass-per-callback workloads supply independent oracles."""
    if window is None:
        window = values
    data = {field: 0 for field in analysis.INTEGER_FIELDS}
    data.update({key: [0] * size for key, size in analysis.ARRAY_LENGTHS.items()})
    data.update(analysis.LITERAL_FIELDS)
    data.update(schema=1, stream=1, session=9, title=title, seq=seq, final=final,
                callback=len(values) + 1, complete_callbacks=len(values),
                window_callbacks=len(window), window_min=min(window, default=0),
                window_max=max(window, default=0), wall_ns=seq * 5000000000,
                top_swaps=len(values) + 1, callback_top_swaps=len(values) + 1,
                command_lists=2 * (len(values) + 1), callback_command_lists=2 * (len(values) + 1),
                tail_work=int(bool(tail)))
    data["starts"] = [2 + sum(values) + tail, 0, 0, 0]
    data["ends"] = list(data["starts"])
    data["startup_starts"] = [2, 0, 0, 0]
    data["tail_starts"] = [tail, 0, 0, 0]
    for count in values:
        data["histogram"][min(count.bit_length(), 15)] += 1
    for count in window:
        data["window_hist"][min(count.bit_length(), 15)] += 1
    return analysis.parse_line(serialize(data), source, seq)


class RenderPassAnalysisTests(unittest.TestCase):
    """CodexAstraUlt-2: Ratios, loss recovery and context boundaries are behavioral contracts."""

    @classmethod
    def setUpClass(cls):
        cls.temporary = None
        output = OUTPUT
        if output is None:
            cls.temporary = tempfile.TemporaryDirectory(prefix="uberhar-pass-analysis-")
            output = Path(cls.temporary.name)
        cls.actual = compile_formatter(SOURCE_ROOT, output)

    @classmethod
    def tearDownClass(cls):
        if cls.temporary is not None:
            cls.temporary.cleanup()

    def one(self, records, **kwargs):
        return analysis.analyze(records, **kwargs)["segments"][0]

    def test_production_formatter_and_tail_denominator(self):
        report = self.one(self.actual)
        self.assertEqual(report["queued_pass_starts_at_callback_boundaries"],
                         dict(framebuffer=3, utility=3, presentation=1, clear=1))
        self.assertEqual(report["complete_callbacks"], 2)
        self.assertEqual(report["top_screen_swaps"], 2)
        self.assertEqual(report["current_top_screen_swaps_including_tail"], 3)
        self.assertEqual(report["passes_per_callback"], 4)
        self.assertEqual(report["passes_per_top_screen_swap"], 4)
        self.assertEqual(report["distribution"]["minimum"], 3)
        self.assertEqual(report["distribution"]["maximum"], 5)
        self.assertEqual(report["final_tail_starts_excluded"]["clear"], 1)
        self.assertEqual(report["counter_deltas"]["compute"]["rectangle"], 1)
        self.assertTrue(report["final_tail_work"])

    def test_complete_window_and_zero_work_callback(self):
        report = self.one([sample(), sample(2, (0, 2, 5))])
        self.assertEqual(report["passes_per_callback"], 7 / 3)
        self.assertEqual(report["distribution"]["minimum"], 0)
        self.assertEqual(report["distribution"]["maximum"], 5)
        self.assertEqual(sum(x["count"] for x in report["distribution"]["histogram"]), 3)

    def test_gap_recovers_histogram_but_not_extrema(self):
        report = self.one([sample(), sample(3, (0, 2, 5, 1), window=(1,))])
        self.assertEqual(report["missing_report_records"], 1)
        self.assertEqual(report["passes_per_callback"], 2)
        self.assertEqual([x["count"] for x in report["distribution"]["histogram"]][:4], [1, 1, 1, 1])
        self.assertIsNone(report["distribution"]["minimum"])
        self.assertIsNone(report["distribution"]["maximum"])
        self.assertFalse(report["distribution"]["extrema_available"])

    def test_scene_selection_uses_named_endpoints(self):
        report = self.one([sample(), sample(2, (0, 2, 5)), sample(3, (0, 2, 5, 1), window=(1,))],
                          from_sequence=2, to_sequence=3)
        self.assertEqual(report["complete_callbacks"], 1)
        self.assertEqual(report["passes_per_callback"], 1)
        self.assertEqual(report["distribution"]["minimum"], 1)

    def test_missing_requested_endpoint_is_rejected(self):
        with self.assertRaisesRegex(analysis.AnalysisError, "baseline sequence 2 is missing"):
            self.one([sample(), sample(3, (0, 2, 5, 1), window=(1,))], from_sequence=2)
        with self.assertRaisesRegex(analysis.AnalysisError, "end sequence 2 is missing"):
            self.one([sample(), sample(3, (0, 2, 5, 1), window=(1,))], to_sequence=2)

    def test_tail_only_interval_creates_no_frame(self):
        report = self.one([sample(), sample(2, (), window=(), final=1, tail=100)])
        self.assertIsNone(report["passes_per_callback"])
        self.assertIsNone(report["passes_per_top_screen_swap"])
        self.assertEqual(sum(report["queued_pass_starts_at_callback_boundaries"].values()), 0)
        self.assertEqual(report["counter_deltas"]["starts"]["framebuffer"], 100)

    def test_no_swaps_is_not_a_zero_pass_rate(self):
        current = sample(2, (4,))
        current.data["top_swaps"] = current.data["callback_top_swaps"] = 1
        report = self.one([sample(), current])
        self.assertEqual(report["passes_per_callback"], 4)
        self.assertIsNone(report["passes_per_top_screen_swap"])

    def test_files_and_lifetimes_stay_separate(self):
        reports = analysis.analyze([sample(source="a.log"), sample(2, (3,), source="a.log"),
                                    sample(source="b.log"), sample(2, (7,), source="b.log")])["segments"]
        self.assertEqual([r["passes_per_callback"] for r in reports], [3, 7])
        changed = sample(title="0004000000009999")
        reports = analysis.analyze([sample(), changed])["segments"]
        self.assertEqual(len(reports), 2)
        self.assertTrue(all(r["passes_per_callback"] is None for r in reports))

    def test_reset_and_discontinuity_never_make_negative_ratios(self):
        reset = analysis.analyze([sample(), sample(2, (5,)), sample(), sample(2, (2,))])["segments"]
        self.assertEqual([r["passes_per_callback"] for r in reset], [5, 2])
        changed = sample(3, (5, 7), window=(7,))
        changed.data["discontinuities"] = 1
        reports = analysis.analyze([sample(), sample(2, (5,)), changed])["segments"]
        self.assertEqual(len(reports), 2)
        self.assertIsNone(reports[-1]["passes_per_callback"])

    def test_duplicate_and_conflicting_duplicate(self):
        report = self.one([sample(), sample(), sample(2, (3,))])
        self.assertEqual(report["records"], 2)
        changed = sample()
        changed.data["wall_ns"] += 1
        with self.assertRaisesRegex(analysis.AnalysisError, "conflicting duplicate"):
            self.one([sample(), changed])

    def test_unknown_title_and_missing_initial_record_are_explicit(self):
        report = self.one([sample(2, (3,), title="0000000000000000")])
        self.assertFalse(report["title_known"])
        self.assertIsNone(report["passes_per_callback"])
        self.assertTrue(any("initial report" in warning for warning in report["warnings"]))
        self.assertTrue(any("title is unknown" in warning for warning in report["warnings"]))

    def test_accounting_anomalies_remain_visible_with_unqualified_ratios(self):
        baseline, current = sample(), sample(2, (3,))
        baseline.data["anomalies"] = [1, 0, 0]
        current.data["anomalies"] = [1, 0, 2]
        report = analysis.analyze([baseline, current])
        segment = report["segments"][0]
        self.assertEqual(segment["passes_per_callback"], 3)
        self.assertEqual(segment["counter_integrity"], "investigate_anomalies")
        self.assertEqual(segment["baseline_anomalies"]["begin_while_active"], 1)
        self.assertEqual(segment["counter_deltas"]["anomalies"]["draw_without_active_pass"], 2)
        self.assertEqual(sum("accounting anomalies" in warning for warning in segment["warnings"]), 2)
        self.assertIn('"draw_without_active_pass": 2', analysis.render_text(report))

    def test_final_snapshot_is_not_successful_shutdown_proof(self):
        segment = self.one(self.actual)
        self.assertTrue(segment["final_counter_snapshot"])
        self.assertIn("not established", segment["teardown_status"])
        self.assertTrue(any("does not establish successful app shutdown" in warning for warning in segment["warnings"]))

    def test_large_bucket_is_open_ended(self):
        report = self.one([sample(), sample(2, (20000,))])
        self.assertEqual(report["distribution"]["histogram"][-1], dict(lower=16384, upper=None, count=1))
        self.assertEqual(report["distribution"]["minimum"], 20000)

    def test_wrong_schema_missing_fields_and_invalid_numbers(self):
        data = sample().data
        defects = []
        wrong_schema = copy.deepcopy(data)
        wrong_schema["schema"] = 2
        defects.append(wrong_schema)
        missing = copy.deepcopy(data)
        del missing["callback_top_swaps"]
        defects.append(missing)
        for value in (-1, "1.0", "true", 1 << 64):
            bad = copy.deepcopy(data)
            bad["seq"] = value
            defects.append(bad)
        for bad in defects:
            with self.subTest(defect=bad):
                with self.assertRaises(analysis.AnalysisError):
                    analysis.parse_line(serialize(bad), "defect.log", 1)
        with self.assertRaises(analysis.AnalysisError):
            analysis.parse_line(serialize(data) + " seq=1", "defect.log", 1)
        with self.assertRaises(analysis.AnalysisError):
            analysis.parse_line(serialize(data)[:-7], "defect.log", 1)

    def test_inconsistent_histogram_extrema_and_denominator_rejected(self):
        original = sample(2, (3,)).data
        for key, value in (("complete_callbacks", 2), ("histogram", [0] * 16),
                           ("window_min", 4), ("window_max", 1),
                           ("starts", [100, 0, 0, 0]), ("callback_top_swaps", 999),
                           ("tail_starts", [1, 0, 0, 0]), ("active", 5)):
            bad = copy.deepcopy(original)
            bad[key] = value
            with self.subTest(field=key):
                with self.assertRaises(analysis.AnalysisError):
                    analysis.parse_line(serialize(bad), "defect.log", 1)

    def test_other_log_families_and_no_match(self):
        self.assertIsNone(analysis.parse_line("Uberhar GPU passes progress: passes=123", "old.log", 1))
        with self.assertRaisesRegex(analysis.AnalysisError, "no matching"):
            analysis.analyze([sample()], stream=999)

    def test_text_and_json_are_readable(self):
        report = analysis.analyze(self.actual)
        text = analysis.render_text(report)
        self.assertIn("guest top-screen swap", text)
        self.assertIn("Classified pass-change requests", text)
        self.assertEqual(json.loads(json.dumps(report)), report)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, default=ROOT)
    parser.add_argument("--output", type=Path)
    arguments = parser.parse_args()
    SOURCE_ROOT, OUTPUT = arguments.source_root.resolve(), arguments.output
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(RenderPassAnalysisTests)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    raise SystemExit(0 if result.wasSuccessful() else 1)
