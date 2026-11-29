#!/usr/bin/env python3
"""CodexAstraLocal: Adapt the existing command-order gate to deferred coherent upload.

Actual ring/lease, scheduler submit/dispatch, render-pass and rasterizer setup/draw
seams execute with recording driver/packet/selection endpoints. All original ordinary cases remain; only non-sampled
deferred draws are added because permanent compute rejection cannot reserve a query.
CodexAstraLocal: Shared stream ownership remains covered after renderer retirement.
No Vulkan execution, pixels, executor behavior, diagnostic packet behavior or full
cached-UBO/LUT proof follows.
"""
import argparse
import hashlib
import importlib.util
import json
import re
from pathlib import Path
import subprocess
import tempfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def need(b,why):
    if not b:raise RuntimeError(why)
def replace(source,old,new):
    need(source.count(old)==1,'Changed adaptation anchor: '+old[:100]);return source.replace(old,new,1)
def section(source,start,end):
    need(source.count(start)==1,'Changed section start: '+start)
    i=source.index(start);return source[i:source.index(end,i)]

def main():
    global ROOT
    # CodexAstraLocal: A source shadow supports finite defects/private review;
    # normal CI extracts actual repository sources and writes a new proof folder.
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo',type=Path,default=ROOT)
    parser.add_argument('--source-root',type=Path,default=ROOT)
    parser.add_argument('--output',type=Path,default=Path('build/uberhar-probe/vulkan-stream-order'))
    args=parser.parse_args()
    ROOT=args.repo.resolve()
    source_root=args.source_root.resolve()
    args.output.mkdir(parents=True,exist_ok=True)
    output=Path(tempfile.mkdtemp(prefix='deferred-order-',dir=args.output.resolve()))
    proof={'author':'CodexAstraLocal','scope':__doc__,'inputs':{},'seams':{},'variants':[]}
    def read(path):
        path=path.resolve();rel=str(path);data=path.read_bytes()
        proof['inputs'][rel]=hashlib.sha256(data).hexdigest()
        target=output/'sources'/('input-'+str(len(proof['inputs']))+'-'+path.name);target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
        return data.decode()
    helper=ROOT/'tools/uberhar/test_ready_cpu_fragments.py';read(helper)
    spec=importlib.util.spec_from_file_location('extractor',helper)
    extractor=importlib.util.module_from_spec(spec);spec.loader.exec_module(extractor)
    def function(source,signature):
        body=extractor.function(source,signature);proof['seams'][signature]=hashlib.sha256(body.encode()).hexdigest();return body
    try:
        read(Path(__file__).resolve())
        read(source_root/'src/video_core/renderer_vulkan/uberhar_pass_union.h')
        # CodexAstraUlt-2: Include real fixed counters in the observer-OFF fixture.
        read(source_root/'src/video_core/renderer_vulkan/uberhar_pass_counters.h')
        read(source_root/'src/video_core/uberhar_owned_vertex_upload.h')
        fixture=read(HERE/'test_vulkan_stream_order.cpp')
        stream=read(source_root/'src/video_core/renderer_vulkan/vk_stream_buffer.cpp')
        header=read(source_root/'src/video_core/renderer_vulkan/vk_stream_buffer.h')
        # CodexAstraLocal: --repo supplies tooling/dependencies only; every
        # extracted production body must come from the candidate source root.
        schedule=read(source_root/'src/video_core/renderer_vulkan/vk_scheduler.cpp')
        read(source_root/'src/video_core/renderer_vulkan/vk_scheduler.h')
        # CodexAstraLocal: Shared scheduler extracts remain complete after packet observer retirement.
        render=read(source_root/'src/video_core/renderer_vulkan/vk_render_manager.cpp')
        render_header=read(source_root/'src/video_core/renderer_vulkan/vk_render_manager.h')
        (output/'pass-counter-hooks.inc').write_text('\n'.join(function(render_header, sig) for sig in [
            '    void RecordPassBegin(', '    void RecordPassEnd(',
            '    void RecordPassDraw(', '    void RecordComputeDispatch(']))
        pipeline=read(source_root/'src/video_core/renderer_vulkan/vk_pipeline_cache.cpp')
        raster=read(source_root/'src/video_core/renderer_vulkan/vk_rasterizer.cpp')
        # CodexAstraLocal: The unchanged Draw setup now checks actual storage
        # texture kinds before pass reuse; adapt its enum, not its decision.
        texture_regs=read(source_root/'src/video_core/pica/regs_texturing.h')
        (output/'texture-types.inc').write_text(function(texture_regs,'enum TextureType : u32')+';\n')
        # CodexAstraLocal: Keep complete production bodies; adapters only provide
        # Vulkan signatures, scheduler endpoints and controlled backing storage.
        parts=[function(stream,'class StreamBuffer::Allocation final')+';']
        for sig in ['bool StreamBuffer::DeferredUpload::Publish(',
            'vk::Buffer StreamBuffer::DeferredUpload::Handle()',
            'std::tuple<u8*, u32, bool> StreamBuffer::Map(', 'void StreamBuffer::Commit(',
            'bool StreamBuffer::CanDeferUpload()',
            'std::optional<StreamBuffer::DeferredMapping> StreamBuffer::MapDeferredUpload(',
            'std::optional<StreamBuffer::DeferredMapping> StreamBuffer::SnapshotDeferredMapping(',
            'std::optional<StreamBuffer::DeferredUpload> StreamBuffer::CommitDeferredUpload(',
            'void StreamBuffer::ReserveWatches(', 'void StreamBuffer::WaitPendingOperations(']:
            parts.append(function(stream,sig))
        for sig in ['void Scheduler::Flush(', 'void Scheduler::Wait(u64 tick)',
            'void Scheduler::DispatchWork(', 'void Scheduler::SubmitExecution(',
            'void Scheduler::AllocateWorkerCommandBuffers()']:parts.append(function(schedule,sig))
        for sig in ['void RenderManager::BeginRendering(const Framebuffer*',
            'void RenderManager::BeginRendering(const RenderPass&',
            'void RenderManager::EndRendering(']:parts.append(function(render,sig))
        (output/'production.inc').write_text('\n\n'.join(parts)+'\n')
        (output/'renderpass.inc').write_text(
            section(render_header,'enum class PassEndReason', ';')+';\n'+
            section(render_header,'struct RenderPass {','\n};')+'\n};\n')
        (output/'bind-commands.inc').write_text(section(pipeline,
            '        if (is_dirty || bound_pipeline != selected) {','        // AstraEH: Invalidate even'))
        draw=function(raster,'bool RasterizerVulkan::Draw(')
        prepare=section(draw,'    // CodexAstraLocal: Map may submit the current tick',
                        '    const auto draw_rect = fb_helper.DrawRect();')
        setup=section(draw,'    PipelineCache::CpuFragmentToken cpu_fragment_use{};',
                      '    // AstraPro: Sample synchronized state')
        # CodexAstraLocal: Brace-balanced extraction includes both branches of
        # the actual CPU tail while excluding the surrounding accelerated branch.
        outer=function(draw,'    if (accelerate) {\n        succeeded = AccelerateDrawBatchInternal')
        i=draw.index(outer)+len(outer)
        need(draw[i:].startswith(' else {'),'CPU else boundary changed')
        cpu=extractor.function('void SelectedCpuTail() '+draw[i+len(' else '):],
                               'void SelectedCpuTail()')
        tail=cpu[cpu.index('{')+1:-1]
        end_sample=section(draw,'    // AstraEH: This sample covers the native draw',
                           '    // AstraPro: No draw occurred')
        for name,body in [('setup.inc',setup),('end-sample.inc',end_sample),
                          ('candidate-prepare.inc',prepare),('candidate-tail.inc',tail)]:
            (output/name).write_text(body+'\n')
        need(prepare.count('MapDeferredUpload(')==1 and
             prepare.count('SnapshotDeferredMapping(')==1 and tail.count('CommitDeferredUpload(')==2,
             'Deferred Map/seal population changed')
        need('MapDeferredUpload(' not in setup+tail and 'CommitDeferredUpload(' not in prepare,
             'Deferred reservation/seal moved out of required scopes')
        need(tail.index('pipeline_cache.BindPipeline(')<tail.index('CommitDeferredUpload(')<
             tail.index('scheduler.Record(')<tail.index('pipeline_cache.CompleteReadyCpuDraw('),
             'Final bind/seal/record/token order changed')
        map_block=prepare[prepare.index('    if (deferred) {'):]
        late_prepare=replace(prepare,map_block,'')
        late_tail=replace(tail,'        // CodexAstraLocal: A pass change',
                          map_block+'\n        // CodexAstraLocal: A pass change')
        early_prepare=prepare+'''\n    // CodexAstraLocal: Intentional defect stamps before final pass/bind.
    std::optional<StreamBuffer::DeferredUpload> early_upload;
    if(deferred) early_upload=stream_buffer.CommitDeferredUpload(*deferred_mapping);
    else { std::memcpy(vertex_data,vertex_batch.data(),vertex_size);stream_buffer.Commit(vertex_size); }
'''
        early_tail=replace(tail,'auto upload = stream_buffer.CommitDeferredUpload(*deferred_mapping);',
                           'auto upload = std::move(early_upload);')
        # CodexAstraLocal: Preserve both newly compiled upload branches while
        # moving only the ordinary copy/commit to the intentionally wrong tick.
        early_tail=replace(early_tail,
            '                std::memcpy(vertex_data, vertex_batch.data(), vertex_size);\n','')
        early_tail=replace(early_tail, '            stream_buffer.Commit(upload.bytes);\n', '')
        for name,body in [('late-prepare.inc',late_prepare),('late-tail.inc',late_tail),
                          ('early-prepare.inc',early_prepare),('early-tail.inc',early_tail)]:
            (output/name).write_text(body+'\n')
        nested='\n'.join(function(header,s)+';' for s in
            ['    class DeferredMapping final {','    class DeferredUpload final {'])
        (output/'stream-deferred-types.inc').write_text(nested+'\n')
        (output/'fixture.cpp').write_text(fixture)
        # CodexAstraLocal: Compile the real sparse timing helper used by the
        # extracted scheduler, without substituting its synchronization bodies.
        argv=['c++','-std=c++20','-O2','-g0','-DNDEBUG','-pthread','-I',str(source_root/'src'),str(output/'fixture.cpp'),'-o',str(output/'test')]
        built=subprocess.run(argv,cwd=ROOT,capture_output=True,timeout=90)
        (output/'compile.stdout').write_bytes(built.stdout);(output/'compile.stderr').write_bytes(built.stderr)
        proof['compile_argv']=argv;proof['compile_exit']=built.returncode
        need(built.returncode==0,'Compile failed: '+str(output))
        for name,number,route,error in [('candidate',0,0,None),
                ('late_map_ordinary',1,1,b'FAIL final owner state ready\n'),
                ('early_seal_ordinary',2,1,b'FAIL geometry watch stamped at final draw tick\n'),
                ('late_map_deferred',1,2,b'FAIL final owner state ready\n'),
                ('early_seal_deferred',2,2,b'FAIL geometry watch stamped at final draw tick\n')]:
            result=subprocess.run([str(output/'test'),str(number),str(route)],cwd=ROOT,capture_output=True,timeout=20)
            (output/(name+'.stdout')).write_bytes(result.stdout);(output/(name+'.stderr')).write_bytes(result.stderr)
            proof['variants'].append({'name':name,'returncode':result.returncode})
            if error:need(result.returncode==1 and result.stderr==error,'Unexpected defect result: '+name)
            # CodexAstraLocal: Each actual CPU draw also checks the new final-tick
            # cached-buffer hook; all original geometry/order cases are retained.
            else:need(result.returncode==0 and re.fullmatch(rb'PASS cases=60 checks=[0-9]+ legacy_checks=1252',result.stdout.splitlines()[-1]),'Candidate population/result')
            print(name+': PASS',flush=True)
        proof['passed']=True
    finally:
        proof['inputs_after']={rel:sha(ROOT/rel) for rel in proof['inputs']}
        proof['unchanged']=proof['inputs']==proof['inputs_after']
        proof['artifacts']={str(p.relative_to(output)):sha(p) for p in output.rglob('*') if p.is_file()}
        (output/'provenance.json').write_text(json.dumps(proof,indent=2)+'\n')
        print('Proof: '+str(output),flush=True)
    need(proof['unchanged'],'Source changed during finite control')

if __name__=='__main__':main()
