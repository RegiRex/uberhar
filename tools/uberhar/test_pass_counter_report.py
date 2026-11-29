#!/usr/bin/env python3
"""CodexAstraUlt-2: Execute actual pass-report methods with real pinned fmt.

Production formatting, identity and frame/final lifecycle execute against an
optional logger that can drop or throw. This does not model file durability.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

from test_ready_cpu_fragments import function, replace_once

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, default=ROOT)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/pass-counter-report')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='report-', dir=args.output.resolve()))
    base = args.source_root / 'src/video_core/renderer_vulkan'
    source_path, header_path = base / 'vk_render_manager.cpp', base / 'vk_render_manager.h'
    fixture = Path(__file__).with_suffix('.cpp')
    fmt = ROOT / 'externals/fmt/include'
    inputs = [source_path, header_path, base / 'uberhar_pass_counters.h', fixture,
              Path(__file__).resolve(), Path(__file__).with_name('test_ready_cpu_fragments.py')]
    inputs += sorted(fmt.rglob('*.h'))
    hashes = {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
    source, header = source_path.read_text(), header_path.read_text()
    methods = '\n'.join(function(source, name) for name in [
        'void RenderManager::UpdatePassCounterIdentity(', 'void RenderManager::FinishPassFrame(',
        'void RenderManager::FinalizePassCounters(', 'void RenderManager::ReportPassCounters('])
    hooks = '\n'.join(function(header, name) for name in [
        '    void RecordPassBegin(', '    void RecordPassEnd(',
        '    void RecordPassDraw(', '    void RecordComputeDispatch('])
    reason = re.search(r'enum class PassEndReason[^;]+;', header)
    if not reason:
        raise RuntimeError('Missing actual pass end enum')
    first = header.index('    bool counter_enabled')
    last = header.index('counter_next_report{};', first) + len('counter_next_report{};')
    (output / 'counter-fields.inc').write_text(header[first:last])
    (output / 'counter-reasons.inc').write_text(reason.group())
    (output / 'counter-hooks.inc').write_text(hooks)
    (output / 'fixture.cpp').write_text(fixture.read_text())
    # CodexAstraUlt-2: The exact production constructor must initialize cheap
    # accounting before its timestamp-OFF early return; no query mock hides it.
    if source.index('counter_enabled = uberhar;') > source.index('if (!diagnostics_enabled) return;'):
        raise RuntimeError('Counter initialization moved behind timestamp gate')
    proof = {'scope': __doc__, 'inputs': hashes, 'variants': [], 'passed': False}
    variants = [
        ('candidate', methods, None),
        ('missing-callback-denominator', replace_once(methods,
         'counter_callback_submissions = game_submissions;',
         'counter_callback_submissions = 0;'), 'first callback freezes paired submission identity'),
        ('invent-final-frame', replace_once(methods, 'ReportPassCounters(true);',
         'pass_counters.FinishFrame(); ReportPassCounters(true);'),
         'final report never manufactures a callback'),
        ('ignore-swap-reset', replace_once(methods,
         'game_submissions < counter_submissions', 'false'), 'swap reset is a discontinuity'),
    ]
    try:
        for name, body, failure in variants:
            (output / 'counter-report-methods.inc').write_text(body)
            (output / (name + '.inc')).write_text(body)
            binary = output / name
            command = ['c++', '-std=c++20', '-O1', '-DFMT_HEADER_ONLY',
                       '-I' + str(args.source_root / 'src'), '-I' + str(fmt),
                       str(output / 'fixture.cpp'), '-o', str(binary)]
            built = subprocess.run(command, capture_output=True, timeout=90)
            (output / (name + '.compile.log')).write_bytes(built.stdout + built.stderr)
            row = {'name': name, 'command': command, 'compile_exit': built.returncode}
            proof['variants'].append(row)
            if built.returncode:
                print((built.stdout + built.stderr).decode(errors='replace'))
                raise RuntimeError(f'{name}: compile failed; see {output}')
            result = subprocess.run([str(binary)], capture_output=True, timeout=10)
            (output / (name + '.run.log')).write_bytes(result.stdout + result.stderr)
            row['runtime_exit'] = result.returncode
            row['expected_failure'] = failure
            row['output'] = (result.stdout + result.stderr).decode()
            if failure is None:
                okay = result.returncode == 0 and result.stdout.startswith(b'PASS pass counter report checks=')
            else:
                okay = result.returncode == 1 and result.stderr.decode() == f'FAIL {failure}\n'
            if not okay:
                raise RuntimeError(f'{name}: unexpected runtime outcome; see {output}')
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
