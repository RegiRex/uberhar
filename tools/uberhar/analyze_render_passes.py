#!/usr/bin/env python3
"""CodexAstraUlt-2: Analyze matched queued-pass endpoints without inventing frames."""

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import re
import sys


# CodexAstraUlt-2: These names and bucket bounds are the schema-1 wire contract.
PREFIX = "Uberhar render passes: "
KINDS = ("framebuffer", "utility", "presentation", "clear")
ARRAY_NAMES = {
    "starts": KINDS,
    "ends": KINDS,
    "draws": KINDS,
    "pixels": KINDS,
    "compute": ("rectangle", "utility"),
    "end_reasons": ("explicit", "pass_change", "submission", "feedback", "transfer",
                    "compute", "compute_probe", "presentation", "clear", "shutdown"),
    "changes": ("policy_submission", "framebuffer", "renderpass", "clear_state",
                "area_only_eligible", "area_only_guarded", "other"),
    "reuse": ("exact", "contained"),
    "transitions": ("graphics_to_compute", "compute_to_graphics"),
    "anomalies": ("begin_while_active", "end_mismatch", "draw_without_active_pass"),
}
ARRAY_LENGTHS = {key: len(names) for key, names in ARRAY_NAMES.items()}
ARRAY_LENGTHS.update(histogram=16, window_hist=16, startup_starts=4, tail_starts=4)
INTEGER_FIELDS = {
    "schema", "stream", "session", "seq", "final", "callback", "command_lists",
    "top_swaps", "callback_top_swaps", "callback_command_lists", "wall_ns", "complete_callbacks", "window_callbacks", "window_min",
    "window_max", "active", "discontinuities", "tail_work",
}
LITERAL_FIELDS = {"scope": "queued_commands", "frame_scope": "rasterizer_callback"}
REQUIRED_FIELDS = INTEGER_FIELDS | ARRAY_LENGTHS.keys() | LITERAL_FIELDS.keys() | {"title"}
TOKEN = re.compile(r"([a-z_]+)=(\[[^\]]*\]|[^\s]+)")
BOUNDS = [(0, 0)] + [(1 << (i - 1), (1 << i) - 1) for i in range(1, 15)] + [(16384, None)]
UINT64_MAX = (1 << 64) - 1


class AnalysisError(ValueError):
    """CodexAstraUlt-2: Reject evidence whose schema or identity is ambiguous."""


@dataclass
class Record:
    """CodexAstraUlt-2: Retain source locations with each validated endpoint."""

    source: str
    line: int
    data: dict

    @property
    def where(self):
        return f"{self.source}:{self.line}"


def unsigned(value, field):
    """CodexAstraUlt-2: Do not accept floats, signs or boolean-like counter text."""
    if not re.fullmatch(r"[0-9]+", value):
        raise AnalysisError(f"{field}: expected an unsigned decimal integer")
    number = int(value)
    if number > UINT64_MAX:
        raise AnalysisError(f"{field}: exceeds uint64")
    return number


def histogram_contains(index, value):
    lower, upper = BOUNDS[index]
    return lower <= value and (upper is None or value <= upper)


def validate_record(data):
    """CodexAstraUlt-2: Validate conservation and partial-window semantics before ratios."""
    if data["schema"] != 1:
        raise AnalysisError(f"unsupported schema {data['schema']}")
    if data["seq"] == 0 or data["stream"] == 0:
        raise AnalysisError("stream and seq must be positive")
    if data["final"] not in (0, 1) or data["tail_work"] not in (0, 1):
        raise AnalysisError("final and tail_work must be 0 or 1")
    if data["active"] > len(KINDS):
        raise AnalysisError("active kind is outside schema 1")
    if not data["discontinuities"] and (data["callback_top_swaps"] > data["top_swaps"] or
                                       data["callback_command_lists"] > data["command_lists"]):
        raise AnalysisError("callback identity exceeds current guest endpoint")
    if not data["final"] and (data["callback_top_swaps"] != data["top_swaps"] or
                              data["callback_command_lists"] != data["command_lists"]):
        raise AnalysisError("ordinary report identities do not share the callback endpoint")
    if data["complete_callbacks"] != max(data["callback"] - 1, 0):
        raise AnalysisError("callback identity does not match complete_callbacks")
    if sum(data["histogram"]) != data["complete_callbacks"]:
        raise AnalysisError("cumulative histogram does not cover complete callbacks")
    if sum(data["window_hist"]) != data["window_callbacks"]:
        raise AnalysisError("window histogram does not cover window callbacks")
    if data["window_callbacks"] > data["complete_callbacks"]:
        raise AnalysisError("window exceeds cumulative complete callbacks")
    if any(a > b for a, b in zip(data["window_hist"], data["histogram"])):
        raise AnalysisError("window histogram exceeds cumulative histogram")
    if not data["window_callbacks"]:
        if data["window_min"] or data["window_max"]:
            raise AnalysisError("empty window has nonzero extrema")
    else:
        occupied = [i for i, count in enumerate(data["window_hist"]) if count]
        if (data["window_min"] > data["window_max"] or
                not histogram_contains(occupied[0], data["window_min"]) or
                not histogram_contains(occupied[-1], data["window_max"])):
            raise AnalysisError("window extrema disagree with histogram bounds")
    if not data["final"] and (data["tail_work"] or any(data["tail_starts"])):
        raise AnalysisError("ordinary callback report contains incomplete tail work")
    if any(data["tail_starts"]) and not data["tail_work"]:
        raise AnalysisError("tail starts lack tail_work marker")
    counts = complete_starts(data)
    if any(x < 0 for x in counts):
        raise AnalysisError("startup and tail starts exceed cumulative starts")
    minimum = sum(count * BOUNDS[i][0] for i, count in enumerate(data["histogram"]))
    maximum = sum(count * (BOUNDS[i][1] or 0) for i, count in enumerate(data["histogram"]))
    if sum(counts) < minimum or (not data["histogram"][-1] and sum(counts) > maximum):
        raise AnalysisError("complete pass starts disagree with histogram bounds")


def parse_line(line, source, line_number):
    """CodexAstraUlt-2: Ignore other log families but fail on malformed matching records."""
    if PREFIX not in line:
        return None
    payload = line.split(PREFIX, 1)[1].strip()
    tokens = {}
    position = 0
    for match in TOKEN.finditer(payload):
        if payload[position:match.start()].strip():
            raise AnalysisError(f"{source}:{line_number}: malformed field syntax")
        key, value = match.groups()
        if key in tokens:
            raise AnalysisError(f"{source}:{line_number}: duplicate field {key}")
        tokens[key] = value
        position = match.end()
    if payload[position:].strip():
        raise AnalysisError(f"{source}:{line_number}: truncated or malformed record")
    missing, unknown = REQUIRED_FIELDS - tokens.keys(), tokens.keys() - REQUIRED_FIELDS
    if missing or unknown:
        raise AnalysisError(f"{source}:{line_number}: missing={sorted(missing)} unknown={sorted(unknown)}")
    try:
        data = {key: unsigned(tokens[key], key) for key in INTEGER_FIELDS}
        for key, length in ARRAY_LENGTHS.items():
            value = tokens[key]
            if not value.startswith("[") or not value.endswith("]"):
                raise AnalysisError(f"{key}: expected bracketed array")
            values = value[1:-1].split(",")
            if len(values) != length:
                raise AnalysisError(f"{key}: expected {length} counters, received {len(values)}")
            data[key] = [unsigned(value.strip(), key) for value in values]
        if not re.fullmatch(r"[0-9a-fA-F]{16}", tokens["title"]):
            raise AnalysisError("title: expected exactly 16 hexadecimal digits")
        data["title"] = tokens["title"].upper()
        for key, expected in LITERAL_FIELDS.items():
            if tokens[key] != expected:
                raise AnalysisError(f"{key}: expected {expected}")
            data[key] = expected
        validate_record(data)
    except AnalysisError as error:
        raise AnalysisError(f"{source}:{line_number}: {error}") from error
    return Record(str(source), line_number, data)


def complete_starts(data):
    """CodexAstraUlt-2: Startup and post-callback tail never enter complete-frame rates."""
    return [a - b - c for a, b, c in
            zip(data["starts"], data["startup_starts"], data["tail_starts"])]


def read_records(paths):
    records = []
    for path in paths:
        with Path(path).open(encoding="utf-8", errors="strict") as source:
            for number, line in enumerate(source, 1):
                record = parse_line(line, str(path), number)
                if record is not None:
                    records.append(record)
    return records


def decreased(previous, current):
    """CodexAstraUlt-2: A reset/reorder creates a new segment, never a negative delta."""
    scalar = ("seq", "callback", "command_lists", "top_swaps", "callback_command_lists",
              "callback_top_swaps", "wall_ns", "complete_callbacks",
              "discontinuities")
    arrays = tuple(ARRAY_NAMES) + ("histogram",)
    return (any(current[key] < previous[key] for key in scalar) or
            any(b < a for key in arrays for a, b in zip(previous[key], current[key])) or
            current["startup_starts"] != previous["startup_starts"])


def segment_records(records):
    """CodexAstraUlt-2: Never join files, renderer lifetimes, title changes or reset epochs."""
    segments, active = [], {}
    for record in records:
        data = record.data
        key = (record.source, data["stream"])
        segment = active.get(key)
        reason = None
        if segment is not None:
            previous = segment["records"][-1].data
            if data == previous:
                segment["warnings"].append(f"duplicate record ignored at {record.where}")
                continue
            if (data["session"], data["title"]) != (previous["session"], previous["title"]):
                reason = "identity changed; no ratio crosses the boundary"
            elif data["seq"] == previous["seq"]:
                raise AnalysisError(f"{record.where}: conflicting duplicate sequence")
            elif data["discontinuities"] != previous["discontinuities"]:
                reason = "producer reported a discontinuity; no ratio crosses the boundary"
            elif decreased(previous, data):
                reason = "counter reset or reordered record; no ratio crosses the boundary"
            elif previous["final"]:
                reason = "record after final; new evidence segment"
        if segment is None or reason is not None:
            segment = {"records": [], "warnings": [reason] if reason else []}
            segments.append(segment)
            active[key] = segment
        segment["records"].append(record)
    return segments


def named(values, names):
    return dict(zip(names, values))


def interval(previous, current):
    """CodexAstraUlt-2: Compare exact endpoints; cumulative histograms recover gaps safely."""
    before, after = previous.data, current.data
    callbacks = after["complete_callbacks"] - before["complete_callbacks"]
    starts = [b - a for a, b in zip(complete_starts(before), complete_starts(after))]
    histogram = [b - a for a, b in zip(before["histogram"], after["histogram"])]
    if any(x < 0 for x in starts) or sum(histogram) != callbacks:
        raise AnalysisError(f"{current.where}: incompatible complete-callback endpoints")
    exact_extrema = after["window_callbacks"] == callbacks and after["window_hist"] == histogram
    return {
        "from_sequence": before["seq"], "to_sequence": after["seq"],
        "from_callback": before["callback"], "to_callback": after["callback"],
        "missing_report_records": after["seq"] - before["seq"] - 1,
        "complete_callbacks": callbacks,
        "top_screen_swaps": after["callback_top_swaps"] - before["callback_top_swaps"],
        "wall_ns": after["wall_ns"] - before["wall_ns"],
        "complete_pass_starts": named(starts, KINDS),
        "histogram": histogram,
        "minimum": after["window_min"] if callbacks and exact_extrema else None,
        "maximum": after["window_max"] if callbacks and exact_extrema else None,
        "extrema_available": bool(not callbacks or exact_extrema),
        "final_tail_work": bool(after["tail_work"]),
    }


def analyze(records, *, stream=None, session=None, title=None, from_sequence=None, to_sequence=None):
    """CodexAstraUlt-2: Sequence selectors name baseline/end endpoints, not guessed scene times."""
    if from_sequence is not None and to_sequence is not None and from_sequence > to_sequence:
        raise AnalysisError("from-sequence must not exceed to-sequence")
    selected = [r for r in records if
                (stream is None or r.data["stream"] == stream) and
                (session is None or r.data["session"] == session) and
                (title is None or r.data["title"] == title.upper())]
    reports = []
    for segment in segment_records(selected):
        available = segment["records"]
        chosen = [r for r in available if
                  (from_sequence is None or r.data["seq"] >= from_sequence) and
                  (to_sequence is None or r.data["seq"] <= to_sequence)]
        if not chosen:
            continue
        if from_sequence is not None and chosen[0].data["seq"] != from_sequence:
            raise AnalysisError(f"{chosen[0].where}: requested baseline sequence {from_sequence} is missing")
        if to_sequence is not None and chosen[-1].data["seq"] != to_sequence:
            raise AnalysisError(f"{chosen[-1].where}: requested end sequence {to_sequence} is missing")
        first, last = chosen[0].data, chosen[-1].data
        intervals = [interval(a, b) for a, b in zip(chosen, chosen[1:])]
        callbacks = last["complete_callbacks"] - first["complete_callbacks"]
        swaps = last["callback_top_swaps"] - first["callback_top_swaps"]
        starts = [b - a for a, b in zip(complete_starts(first), complete_starts(last))]
        histogram = [b - a for a, b in zip(first["histogram"], last["histogram"])]
        counter_delta = {key: named([b - a for a, b in zip(first[key], last[key])], names)
                         for key, names in ARRAY_NAMES.items()}
        extrema_known = all(item["extrema_available"] for item in intervals)
        minima = [item["minimum"] for item in intervals if item["minimum"] is not None]
        maxima = [item["maximum"] for item in intervals if item["maximum"] is not None]
        warnings = list(segment["warnings"])
        if first["seq"] != 1:
            warnings.append("initial report unavailable or excluded; analysis begins at selected baseline")
        if first["title"] == "0000000000000000":
            warnings.append("title is unknown; do not assign this evidence to a game")
        if first["session"] == 0:
            warnings.append("session identity is unknown; input-file and stream boundaries remain separate")
        if not last["final"]:
            warnings.append("final counter snapshot unavailable; teardown status must be established separately")
        else:
            warnings.append("final counter snapshot reached; this does not establish successful app shutdown")
        if len(chosen) < 2:
            warnings.append("only one endpoint; no interval average can be calculated")
        gaps = sum(item["missing_report_records"] for item in intervals)
        if gaps:
            warnings.append("report gaps: cumulative counters/histograms recover totals, not omitted window extrema")
        if last["tail_work"]:
            warnings.append("final incomplete tail excluded from pass/frame rates; other counter deltas include it")
        # CodexAstraUlt-2: Keep anomalous evidence inspectable without presenting its ratios as qualified.
        if any(first["anomalies"]):
            warnings.append("accounting anomalies already existed at baseline; investigate counter integrity before qualifying ratios")
        if any(counter_delta["anomalies"].values()):
            warnings.append("accounting anomalies occurred in this interval; investigate counter integrity before qualifying ratios")
        reports.append({
            "source": chosen[0].source, "source_lines": [chosen[0].line, chosen[-1].line],
            "stream": first["stream"], "session": first["session"], "title_id": first["title"],
            "title_known": first["title"] != "0000000000000000",
            "from_sequence": first["seq"], "to_sequence": last["seq"], "records": len(chosen),
            "from_callback": first["callback"], "to_callback": last["callback"],
            "complete_callbacks": callbacks, "top_screen_swaps": swaps,
            "current_top_screen_swaps_including_tail": last["top_swaps"] - first["top_swaps"],
            "queued_pass_starts_at_callback_boundaries": named(starts, KINDS),
            "passes_per_callback": sum(starts) / callbacks if callbacks else None,
            "passes_per_top_screen_swap": sum(starts) / swaps if swaps else None,
            "counter_deltas": counter_delta,
            "baseline_anomalies": named(first["anomalies"], ARRAY_NAMES["anomalies"]),
            "counter_integrity": "investigate_anomalies" if any(last["anomalies"]) else "no_anomalies_reported",
            "startup_starts_excluded": named(last["startup_starts"], KINDS),
            "final_tail_starts_excluded": named(last["tail_starts"], KINDS),
            "final_tail_work": bool(last["tail_work"]), "active_kind_at_end": last["active"],
            "final_counter_snapshot": bool(last["final"]),
            "teardown_status": "not established by the counter snapshot",
            "missing_report_records": gaps,
            "distribution": {
                "scope": "queued pass starts per complete rasterizer callback",
                "histogram": [{"lower": low, "upper": high, "count": count}
                              for (low, high), count in zip(BOUNDS, histogram)],
                "minimum": min(minima) if minima and extrema_known else None,
                "maximum": max(maxima) if maxima and extrema_known else None,
                "extrema_available": extrema_known and bool(callbacks),
            },
            "settings_context": "external: preserve launch logs and restart between settings comparisons",
            "intervals": intervals, "warnings": warnings,
        })
    if not reports:
        raise AnalysisError("no matching render-pass records")
    return {"analysis_schema": 1, "measurement_scope": "queued_commands", "segments": reports}


def render_text(report):
    """CodexAstraUlt-2: Label denominators and missing evidence in the default human report."""
    output = ["Queued Vulkan render-pass analysis (not measured GPU execution)"]
    for item in report["segments"]:
        output.extend(["", f"{item['source']} | stream {item['stream']} | session {item['session']} | "
                       f"title {item['title_id']}" if item["title_known"] else
                       f"{item['source']} | stream {item['stream']} | title UNKNOWN",
                       f"Endpoints: seq {item['from_sequence']} -> {item['to_sequence']}; "
                       f"callbacks {item['from_callback']} -> {item['to_callback']}"])
        for label, key in (("Passes / renderer callback", "passes_per_callback"),
                           ("Passes / guest top-screen swap", "passes_per_top_screen_swap")):
            value = item[key]
            output.append(f"{label}: {value:.3f}" if value is not None else f"{label}: unavailable")
        output.append("Complete pass starts: " + json.dumps(item["queued_pass_starts_at_callback_boundaries"]))
        output.append("End reasons: " + json.dumps(item["counter_deltas"]["end_reasons"]))
        output.append("Classified pass-change requests: " + json.dumps(item["counter_deltas"]["changes"]))
        output.append("Compute dispatches: " + json.dumps(item["counter_deltas"]["compute"]))
        output.append("Accounting anomalies (interval): " + json.dumps(item["counter_deltas"]["anomalies"]))
        output.append("Accounting anomalies (baseline): " + json.dumps(item["baseline_anomalies"]))
        distribution = item["distribution"]
        output.append(f"Complete-callback min/max: {distribution['minimum']} / {distribution['maximum']}")
        output.append("Histogram (inclusive lower..upper, open upper=null): " +
                      json.dumps([x for x in distribution["histogram"] if x["count"]]))
        output.extend("Note: " + warning for warning in item["warnings"])
    return "\n".join(output) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--stream", type=int)
    parser.add_argument("--session", type=int)
    parser.add_argument("--title-id", dest="title")
    parser.add_argument("--from-sequence", type=int, help="existing baseline endpoint (its preceding window is excluded)")
    parser.add_argument("--to-sequence", type=int, help="existing final endpoint, inclusive")
    parser.add_argument("--json", action="store_true", help="emit structured analysis including every selected interval")
    args = parser.parse_args(argv)
    try:
        report = analyze(read_records(args.logs), stream=args.stream, session=args.session, title=args.title,
                         from_sequence=args.from_sequence, to_sequence=args.to_sequence)
    except (AnalysisError, OSError, UnicodeError) as error:
        parser.exit(2, f"render-pass analysis failed: {error}\n")
    sys.stdout.write(json.dumps(report, indent=2) + "\n" if args.json else render_text(report))


if __name__ == "__main__":
    main()
