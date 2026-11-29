#!/usr/bin/env python3
"""CodexAstraUlt-2: Execute production pass counters and deliberate-defect controls.

The pure helper receives deterministic queued-command events. This proves counting,
frame boundaries and retained cumulative evidence, not Vulkan execution or speed.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError('Changed mutation anchor: ' + old)
    return text.replace(old, new, 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, default=ROOT)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/pass-counters')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='counters-', dir=args.output.resolve()))
    header = args.source_root / 'src/video_core/renderer_vulkan/uberhar_pass_counters.h'
    fixture = Path(__file__).with_suffix('.cpp')
    inputs = [header, fixture, Path(__file__).resolve()]
    hashes = {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
    source = header.read_text()
    proof = {'scope': __doc__, 'inputs': hashes, 'variants': [], 'passed': False}
    variants = [
        ('candidate', source, None),
        ('missing-start', replace_once(source, '++total.starts[index];', '(void)index;'),
         'all four pass classes conserved'),
        ('startup-as-full-frame', replace_once(source, 'if (!callback) {', 'if (false) {'),
         'startup excluded from full callback denominator'),
        ('erase-cumulative-on-report', replace_once(source,
         'void ResetWindow() noexcept { window = {}; }',
         'void ResetWindow() noexcept { window = {}; frames = {}; total = {}; }'),
         'dropped report cannot erase cumulative evidence'),
        ('end-pass-at-frame', replace_once(source,
         'boundary_work_events = total.work_events;',
         'boundary_work_events = total.work_events; active = 0;'),
         'startup starts and active pass survive boundary'),
        ('wrong-histogram-bins', replace_once(source, 'value >>= 1;', 'value >>= 2;'),
         'histogram boundary classification'),
        ('lose-final-tail', replace_once(source,
         'return total.work_events != boundary_work_events;', 'return false;'),
         'unclosed callback work explicitly retained'),
        ('reset-domain-at-frame', replace_once(source,
         'boundary_work_events = total.work_events;',
         'boundary_work_events = total.work_events; last_work = Work::None;'),
         'frame and report boundaries retain prior domain'),
    ]
    try:
        for name, body, failure in variants:
            case = output / name
            include = case / 'include/video_core/renderer_vulkan'
            include.mkdir(parents=True)
            (include / header.name).write_text(body)
            binary = case / 'fixture'
            command = ['c++', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror',
                       '-I' + str(case / 'include'), str(fixture), '-o', str(binary)]
            built = subprocess.run(command, capture_output=True, timeout=60)
            (case / 'compile.log').write_bytes(built.stdout + built.stderr)
            row = {'name': name, 'command': command, 'compile_exit': built.returncode}
            proof['variants'].append(row)
            # CodexAstraUlt-2: Only the named runtime assertion rejects a defect;
            # failed compilation, a timeout or another failure never passes a gate.
            if built.returncode:
                raise RuntimeError(f'{name}: compile failed; see {case}')
            result = subprocess.run([str(binary)], capture_output=True, timeout=10)
            (case / 'run.log').write_bytes(result.stdout + result.stderr)
            row['runtime_exit'] = result.returncode
            row['expected_failure'] = failure
            row['output'] = (result.stdout + result.stderr).decode()
            if failure is None:
                okay = result.returncode == 0 and result.stdout.startswith(b'PASS pass counters checks=')
            else:
                okay = result.returncode == 1 and result.stderr.decode() == f'FAIL {failure}\n'
            if not okay:
                raise RuntimeError(f'{name}: unexpected runtime outcome; see {case}')
            print(name + ': PASS', flush=True)
        proof['passed'] = True
    finally:
        proof['inputs_after'] = {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
        proof['unchanged'] = proof['inputs_after'] == hashes
        (output / 'provenance.json').write_text(json.dumps(proof, indent=2) + '\n')
        print('Proof: ' + str(output), flush=True)
    if not proof['unchanged']:
        raise RuntimeError('Source changed during finite check')


if __name__ == '__main__':
    main()
