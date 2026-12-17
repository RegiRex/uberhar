#include "static_tev_cache_fixture.h"

GraphicsPipeline* QualifyAndBuild(PipelineCache& p, PipelineInfo info, const FSConfig& config) {
    if (!p.curr_disk_cache->ready_fragments.contains(config.Hash())) SeedModule(p, config);
    for (unsigned frame = 0; frame < 4; ++frame) {
        for (unsigned draw = 0; draw < 16; ++draw) DrawCpu(p, info, config);
        Advance(p);
    }
    Require(p.ready_vertex_worker->tasks.size() == 1, "one qualified CPU build queued");
    p.ready_vertex_worker->WaitForRequests();
    Advance(p);
    auto token = DrawCpu(p, info, config);
    Require(bool(token), "ready CPU selection yields draw-local token");
    auto* owner = p.ready_cpu_bank->AllSlots()[token.slot].owner.get();
    Require(owner && owner->IsDone() && !owner->HasFailed(), "selected owner usable");
    return owner;
}

void RealSelectionAndTransport() {
    PipelineCache p;
    auto info = Info();
    auto config = Config();
    auto* special = QualifyAndBuild(p, info, config);
    Advance(p);
    auto* generic = p.GetTevFallback(info, true);
    p.scheduler.completed.clear();
    p.tev_constants.buffer_mask = 11;
    p.offsets = {1, 2, 3};
    auto layout = SoftwareLayout();
    p.Fresh(config);
    // No token means no optional owner may be borrowed by an unknown caller.
    Require(p.BindPipeline(info, true, nullptr, true, nullptr, &layout, nullptr), "no-token generic binds");
    p.tev_constants.buffer_mask = 22;
    p.offsets = {4, 5, 6};
    p.scheduler.MakeDirty(StateFlags::FragmentConstants);
    auto token = DrawCpu(p, info, config);
    Require(bool(token), "specialized middle draw");
    p.tev_constants.buffer_mask = 11;
    p.offsets = {7, 8, 9};
    p.Fresh(config);
    Require(p.BindPipeline(info, true, nullptr, true, nullptr, &layout, nullptr), "same-A generic binds");
    Advance(p);
    const auto& rows = p.scheduler.completed;
    Require(rows.size() == 4, "three binds plus actual draw snapshots");
    Require(rows[0].pipeline == generic->Handle() && rows[1].pipeline == special->Handle() &&
            rows[2].pipeline == special->Handle() && rows[3].pipeline == generic->Handle(),
            "actual G/S/G pipeline identity");
    Require(rows[0].offsets == std::array<u32,3>{1,2,3} &&
            rows[1].offsets == std::array<u32,3>{4,5,6} &&
            rows[3].offsets == std::array<u32,3>{7,8,9}, "queued offsets immutable");
    Require(rows[1].pushes == rows[0].pushes && rows[3].pushes == rows[0].pushes + 1,
            "specialized dirty state invalidates same-A generic constants");
    Require(Probe::optional_waits == 0, "selection adds no optional wait");

    // Existing ready selections survive an exhausted creation budget.
    // CodexAstraLocal: Exhaust actual renewable credit; cumulative attempts are telemetry.
    while (p.ready_cpu_bank->SpendWork()) {}
    const auto builds = Probe::pipeline_builds;
    auto retained = DrawCpu(p, info, config);
    Require(bool(retained) && Probe::pipeline_builds == builds,
            "exhausted creation budget retains ready hit");
    const auto observations = p.ready_cpu_bank->stats.observations;
    const auto retirements = p.ready_cpu_bank->stats.retirements;
    for (unsigned n = 0; n < 20; ++n) { DrawCpu(p, info, Config(1)); Advance(p); }
    Require(p.ready_cpu_bank->stats.retirements == retirements,
            "no destruction without replacement creation token");
    Require(p.ready_cpu_bank->stats.observations - observations <= 1,
            "throttled demand retains only sparse renewal observations");
}

void ActualBankReuse() {
    PipelineCache p;
    auto info = Info();
    std::array<FSConfig, 8> configs{Config(0),Config(1),Config(2),Config(3),
                                   Config(4),Config(5),Config(6),Config(7)};
    for (auto& c : configs) SeedModule(p,c);
    for (unsigned k = 0; k < 8; ++k) {
        for (unsigned frame = 0; frame < 4; ++frame) {
            for (unsigned old = 0; old < k; ++old) DrawCpu(p, info, configs[old]);
            for (unsigned d = 0; d < 16; ++d) DrawCpu(p, info, configs[k]);
            Advance(p);
        }
        p.ready_vertex_worker->WaitForRequests(); Advance(p);
    }
    Require(p.ReadyCpuOwned() == 8 && p.ready_optional_attempts == 8, "eight accounted owners");
    auto token = DrawCpu(p, info, configs[7], true);
    Require(bool(token), "actual populated bank selected");
    auto& slot = p.ready_cpu_bank->AllSlots()[token.slot];
    Require(slot.last_use_tick == p.scheduler.tick, "actual after-Map draw tick retained");
    const auto later_tick = p.scheduler.tick;
    p.scheduler.known = later_tick - 1;
    // Refresh seven residents; the eighth becomes the only stale replacement.
    for (unsigned f = 0; f < 14; ++f) {
        for (unsigned k=0;k<7;++k) DrawCpu(p, info, configs[k]);
        for (unsigned d=0;d<16;++d) DrawCpu(p, info, Config(8));
        Advance(p, false);
    }
    Require(slot.state == Vulkan::AdaptiveCpu::State::Retired && slot.owner &&
            p.ready_vertex_worker->tasks.empty(), "GPU-incomplete actual draw keeps retired owner");
    Require(p.ReadyCpuOwned() == 8, "retired capacity included");
    Advance(p);
    Require(slot.state == Vulkan::AdaptiveCpu::State::DestroyQueued && p.ReadyCpuOwned() == 8,
            "actual frame queues deletion without freeing capacity");
    auto stages = p.current_shaders;
    p.Fresh(Config(8));
    SeedModule(p, Config(8));
    const auto scheduled = p.ready_vertex_worker->scheduled;
    for (unsigned d=0;d<32;++d) DrawCpu(p, info, Config(8));
    Require(p.ready_vertex_worker->scheduled == scheduled && p.ReadyCpuOwned() == 8,
            "no new creation behind pending destruction");
    p.virtual_fs_config.reset();
    p.current_shaders={&p.other_shader,&p.generic_shader,nullptr};
    p.shader_hashes={99,88,0};
    // FableAi: A GPU-vertex build used to wait here for the CPU destruction, because
    // both ran on the one optional lane. It has its own lane now and is admitted.
    Require(!p.PrepareReadyGpuVertex(info) && p.ready_vertex_pipelines.size()==1 &&
            p.ready_vertex_worker->scheduled==scheduled &&
            p.ready_gpu_build_workers->scheduled==1,
            "GPU build does not wait for CPU destruction");
    p.ready_gpu_build_workers->WaitForRequests();
    p.ready_vertex_worker->WaitForRequests();
    Advance(p);
    Require(p.ReadyCpuOwned() == 7, "actual destruction completion releases exactly one slot");
    for (unsigned d=0;d<32;++d) DrawCpu(p,info,Config(8));
    Require(p.ready_vertex_worker->tasks.size() == 1 && p.ReadyCpuOwned() == 8,
            "new observed family replaces only completed owner");
    p.ready_vertex_worker->WaitForRequests(); Advance(p);
    Require(bool(DrawCpu(p,info,Config(8))), "new family eventually selected automatically");
    // FableAi: Nine CPU-bank creations and the one GPU-vertex build admitted above.
    Require(p.ready_cpu_bank->stats.max_owned == 8 && p.ready_optional_attempts == 10,
            "fixed physical cap plus cumulative creation accounting");
}

void FailuresProfilesAndModes() {
    for (unsigned failure=1; failure<=4; ++failure) {
        PipelineCache p; auto info=Info(); auto config=Config(); SeedModule(p,config);
        Probe::build_failure = failure;
        for (unsigned f=0;f<4;++f) {
            for(unsigned d=0;d<16;++d) DrawCpu(p,info,config);
            Advance(p);
        }
        p.ready_vertex_worker->WaitForRequests(); Advance(p);
        Probe::build_failure = 0;
        const auto attempts=p.ready_optional_attempts;
        for(unsigned d=0;d<64;++d) Require(!DrawCpu(p,info,config), "failed key renders full generic");
        Require(p.ready_optional_attempts==attempts && attempts==1, "failed hot key no retries");
    }
    {
        PipelineCache p; auto info=Info(); auto config=Config();
        auto* owner=QualifyAndBuild(p,info,config); Advance(p);
        auto changed=info; changed.state.vertex_layout.bindings[0].byte_count.Assign(96);
        Require(!DrawCpu(p,changed,config), "wrong software ABI rejects promotion");
        const auto saved=owner->info;
        owner->forged_key=owner->ActualKey();
        owner->info.state.vertex_layout.attributes[0].offset.Assign(4);
        Require(!DrawCpu(p,info,config), "hash collision cannot replace actual execution equality");
        owner->info=saved; owner->forged_key.reset();
        const auto attempts=p.ready_optional_attempts;
        p.profile.enable_accurate_mul=1;
        Require(!DrawCpu(p,info,config), "live profile mismatch stays generic");
        Require(p.ready_optional_attempts==attempts,"profile mismatch cannot alias old owner");
    }
    for (unsigned mode=0;mode<2;++mode) {
        PipelineCache p; auto info=Info(); auto config=Config();
        p.ready_cpu_bank.reset();
        if(mode==0) p.ready_vertex_worker.reset();
        // CodexAstraLocal: This control disables the CPU-layout tier directly;
        // GPU specialization no longer controls Native CPU fragment eligibility.
        else p.allow_full_cpu_fragments=false;
        for(unsigned n=0;n<20;++n) { DrawCpu(p,info,config); Advance(p); }
        Require(p.ready_cpu_requests==0 && p.ready_optional_attempts==0,
                "control modes have no adaptive metadata work");
    }
}

// CodexAstraLocal: Execute actual GPU admission against CPU physical ownership
// and renewable budgets, preserving ready hits and reciprocal pending behavior.
// FableAi: The two banks no longer share a ceiling or a build allowance. These cases
// run the real admission bodies and check that each bank is bounded by its own figures
// only, that the one worker lane is still shared, and when a GPU-vertex pipeline retires.
void SharedLimitsAndAllocation() {
    using namespace Vulkan::ReadyVertexPolicy;
    const auto gpu_state=[](PipelineCache& p) {
        p.virtual_fs_config.reset();
        p.current_shaders={&p.other_shader,&p.generic_shader,nullptr};
        p.shader_hashes={99,88,0};
    };
    {
        PipelineCache p; auto info=Info(); auto config=Config();
        auto* cpu=QualifyAndBuild(p,info,config); Advance(p);
        for(unsigned n=0;n<MaxPipelines-1;++n)
            p.ready_vertex_pipelines.emplace(10000+n,std::make_unique<GraphicsPipeline>(
                p.instance,p.renderpass_cache,info,*p.driver_pipeline_cache,*p.pipeline_layout,
                p.current_shaders,p.ready_vertex_worker.get()));
        gpu_state(p);
        const auto before=p.ready_gpu_build_workers->scheduled;
        // One CPU owner plus 255 GPU-vertex pipelines used to be the shared ceiling.
        Require(!p.PrepareReadyGpuVertex(info) && p.ready_vertex_pipelines.size()==MaxPipelines &&
                p.ready_gpu_build_workers->scheduled==before+1 && !p.ready_gpu_pressure,
                "GPU ceiling does not count CPU owners");
        p.ready_gpu_build_workers->WaitForRequests();
        auto changed=info;changed.state.blending.color_write_mask=7;
        Require(!p.PrepareReadyGpuVertex(changed) &&
                p.ready_vertex_pipelines.size()==MaxPipelines &&
                p.ready_gpu_build_workers->scheduled==before+1 && p.ready_vertex_capped_ceiling==1 &&
                p.ready_vertex_capped_credit==0 && p.ready_gpu_pressure,
                "full GPU bank refuses and asks for a retirement");
        auto token=DrawCpu(p,info,config);
        Require(bool(token) && p.ready_cpu_bank->AllSlots()[token.slot].owner.get()==cpu,
                "full GPU bank preserves CPU ready hit");
        // Nothing in the GPU bank is 150 frames idle, so these frames retire nothing.
        QualifyAndBuild(p,info,Config(1));
        Require(p.ReadyCpuOwned()==2 && p.ready_vertex_pipelines.size()==MaxPipelines,
                "full GPU bank leaves CPU bank admission alone");
    }
    {
        PipelineCache p; auto info=Info();
        gpu_state(p);
        Require(!p.PrepareReadyGpuVertex(info) && p.ready_optional_attempts==1,
                "GPU attempt charged before worker admission");
        Require(p.ready_gpu_credit.Credits()==InitialWorkCredit-1 &&
                p.ready_cpu_bank->WorkCredits()==ReadyCpuBank::InitialWorkCredit,
                "GPU build spends only the GPU allowance");
        // A second state while the first is still building: the lane is busy, the bank
        // is not full, so nothing is asked to retire.
        auto changed=info;changed.state.blending.color_write_mask=7;
        Require(!p.PrepareReadyGpuVertex(changed) && p.ready_vertex_pipelines.size()==1 &&
                p.ready_vertex_capped==0 && !p.ready_gpu_pressure,
                "busy lane is not capacity pressure");
        Require(p.ready_vertex_worker->scheduled==0 && p.ready_gpu_build_workers->scheduled==1,
                "GPU build runs on its own lane, not the shared optional one");
        p.ready_gpu_build_workers->WaitForRequests();
        auto* ready=p.PrepareReadyGpuVertex(info);
        Require(ready!=nullptr,"GPU control ready hit");
        // CodexAstraLocal: Creation spends renewable credit, not lifetime telemetry.
        while (p.ready_gpu_credit.Spend()) {}
        Require(p.PrepareReadyGpuVertex(info)==ready,"GPU ready hit survives credit exhaustion");
        Require(!p.PrepareReadyGpuVertex(changed) && p.ready_vertex_pipelines.size()==1 &&
                p.ready_vertex_capped_credit==1 && p.ready_vertex_capped_ceiling==0,
                "GPU creation respects its own nonrefundable budget");
        Require(!p.ready_gpu_pressure,"empty GPU allowance is not capacity pressure");
    }
    {
        // The CPU fragment bank's allowance is empty; a GPU-vertex build is still admitted.
        PipelineCache p; auto info=Info();
        gpu_state(p);
        while (p.ready_cpu_bank->SpendWork()) {}
        Require(!p.PrepareReadyGpuVertex(info) && p.ready_vertex_pipelines.size()==1 &&
                p.ready_gpu_build_workers->scheduled==1,
                "empty CPU allowance leaves GPU builds alone");
    }
    {
        // Three lanes: three different states build at once, a fourth waits for a lane
        // without counting as capacity pressure, and is admitted once one has finished.
        PipelineCache p; auto info=Info();
        gpu_state(p);
        p.ready_gpu_lanes=3;
        for(u32 mask=0;mask<3;++mask) {
            auto state=info;state.state.blending.color_write_mask=1+mask;
            Require(!p.PrepareReadyGpuVertex(state),"lane build queued, not ready");
        }
        Require(p.ready_vertex_pipelines.size()==3 && p.ready_gpu_build_workers->scheduled==3,
                "three GPU builds in flight on three lanes");
        auto fourth=info;fourth.state.blending.color_write_mask=8;
        Require(!p.PrepareReadyGpuVertex(fourth) && p.ready_vertex_pipelines.size()==3 &&
                p.ready_vertex_capped==0 && !p.ready_gpu_pressure,
                "fourth build waits while every lane is busy");
        p.ready_gpu_build_workers->WaitForRequests();
        Require(!p.PrepareReadyGpuVertex(fourth) && p.ready_vertex_pipelines.size()==4 &&
                p.ready_gpu_build_workers->scheduled==4,
                "finished builds free their lanes");
    }
    {
        // FableAi: Retirement for the bank's own ceiling. A pipeline goes only after
        // IdleFramesBeforeRetire frames without a request, and it needs no GPU-vertex
        // credit at that point (the ceiling request is raised only with credit in hand).
        PipelineCache p; auto info=Info();
        gpu_state(p);
        Require(!p.PrepareReadyGpuVertex(info),"GPU retirement control queued");
        p.ready_gpu_build_workers->WaitForRequests();
        Require(p.PrepareReadyGpuVertex(info)!=nullptr,"GPU retirement control ready");
        while (p.ready_gpu_credit.Spend()) {}
        for(u64 frame=1;frame<IdleFramesBeforeRetire;++frame) {
            p.ready_gpu_pressure=true;
            Advance(p);
        }
        Require(p.ready_vertex_pipelines.size()==1 && p.ready_gpu_retirements==0,
                "recently requested GPU pipeline survives pressure");
        p.ready_gpu_pressure=true;
        Advance(p);
        Require(p.ready_vertex_pipelines.empty() && p.ready_gpu_retirements==1 &&
                p.retiring_ready_gpu_active && !p.ready_gpu_pressure &&
                p.ready_gpu_module_retirements==0,
                "idle GPU pipeline retires on ceiling pressure");
        // The build finished without another lane check, so its slot still named it.
        // Retirement must empty the slot before the worker destroys the pipeline.
        Require(p.ready_gpu_building[0]==nullptr, "retired GPU pipeline leaves its lane");
        p.ready_vertex_worker->WaitForRequests();
        Advance(p);
        Require(!p.retiring_ready_gpu_active && !p.retiring_ready_gpu,
                "retired GPU pipeline is destroyed on the worker");
    }
    // The exact helper must charge a failed real operator-new allocation before
    // constructing an owner, then retain no-retry metadata and the generic draw.
    {
        PipelineCache p;auto info=Info();auto config=Config();SeedModule(p,config);
        for(unsigned frame=0;frame<3;++frame) {
            for(unsigned d=0;d<16;++d)DrawCpu(p,info,config);
            Advance(p);
        }
        p.Fresh(config);auto* generic=p.GetTevFallback(info,true);auto layout=SoftwareLayout();
        PipelineCache::CpuFragmentToken token{};
        AllocationProbe::Start(1);
        const auto* result=p.PrepareReadyCpuFragment(info,generic,layout,&token);
        const auto allocations=AllocationProbe::Stop();
        Require(!result && !token && allocations==1 && p.ready_optional_attempts==1 &&
                p.ReadyCpuOwned()==1,"failed real allocation consumes bounded attempt and slot");
        for(unsigned d=0;d<64;++d)Require(!DrawCpu(p,info,config),"allocation failure retains generic");
        Require(p.ready_optional_attempts==1 && p.ready_vertex_worker->tasks.empty(),
                "allocation failure cannot retry or queue");
    }
}


// FableAi: Returns the seeded specialized module for config, released by its compiler
// as a finished build would be, so that the module census can count it.
Shader* ReleasedModule(PipelineCache& p, const FSConfig& config) {
    if (!p.curr_disk_cache->ready_fragments.contains(config.Hash())) SeedModule(p, config);
    auto& entry = *p.curr_disk_cache->ready_fragments.at(config.Hash());
    entry.compiler_released.store(true);
    return &entry.shader;
}
// FableAi: Adds a finished, released GPU-vertex pipeline that uses fragment and was last
// requested in frame last_request, as PrepareReadyGpuVertex leaves one.
GraphicsPipeline* AddGpuPipeline(PipelineCache& p, u64 key, Shader* fragment, u64 last_request) {
    auto owner = std::make_unique<GraphicsPipeline>(p.instance, p.renderpass_cache, Info(),
        *p.driver_pipeline_cache, *p.pipeline_layout,
        std::array<Shader*, 3>{&p.other_shader, fragment, nullptr},
        p.ready_gpu_build_workers.get());
    owner->handle = true;
    owner->MarkDone();
    owner->OptionalCompilerReleased();
    owner->OptionalRequested(last_request);
    auto* raw = owner.get();
    p.ready_vertex_pipelines.emplace(key, std::move(owner));
    return raw;
}
// FableAi: Runs frames until optional_frame reaches frame, with no retirement asked for.
void AdvanceTo(PipelineCache& p, u64 frame) {
    while (p.optional_frame < frame) Advance(p);
}
// FableAi: Asks for a module-pressure retirement as the reclaim does: only while the
// full-module map still asks for a module.
void RaiseModulePressure(PipelineCache& p) {
    p.curr_disk_cache->full_module_pressure = true;
    p.ready_gpu_module_pressure = true;
}
// FableAi: Runs one frame end with the production reclaim after the retirement, as
// RetireReadyCpuAfterWorkerDrain orders them. A retired pipeline's worker job runs before
// the reclaim, so the module it held is not freed while the pipeline still exists.
void AdvanceWithReclaim(PipelineCache& p) {
    Advance(p);
    p.ready_vertex_worker->WaitForRequests();
    p.curr_disk_cache->ProductionReclaimOptionalAfterDrain(p.optional_frame);
}

// FableAi: A retirement made for module pressure must free a module. These cases run the
// real retirement, module census and reclaim bodies. The checks are ordered so that each
// control in the script fails at its own named check first.
void ModulePressureRetirement() {
    // FableAi: Every candidate shares its module with another GPU-vertex pipeline: nothing is
    // retired, the request is dropped and the refusal counted.
    {
        PipelineCache p;
        auto* shared = ReleasedModule(p, Config(2));
        AddGpuPipeline(p, 1, shared, 1);
        AddGpuPipeline(p, 2, shared, 2);
        AdvanceTo(p, 11);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_vertex_pipelines.size() == 2 && p.ready_gpu_retirements == 0 &&
                p.ready_gpu_module_retirements == 0 && p.ready_gpu_module_refusals == 1 &&
                !p.ready_gpu_module_pressure,
                "no module retirement when every candidate shares its module");
    }
    // FableAi: The only other user is a CPU fragment bank pipeline.
    {
        PipelineCache p;
        auto info = Info();
        const auto config = Config(3);
        auto* module = ReleasedModule(p, config);
        auto* cpu = QualifyAndBuild(p, info, config);
        Require(cpu && cpu->ReferencesShader(module), "CPU owner holds the module");
        p.current_shaders = {&p.trivial_vertex_shader, nullptr, nullptr};
        AddGpuPipeline(p, 1, module, p.optional_frame);
        AdvanceTo(p, p.optional_frame + 9);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_vertex_pipelines.size() == 1 && p.ready_gpu_retirements == 0 &&
                p.ready_gpu_module_refusals == 1,
                "pipeline sharing its module with a CPU owner is kept");
    }
    // FableAi: The pipeline is its module's only user, but the module was requested a frame ago
    // (by a CPU draw's lookup, say), so the reclaim could not evict it yet.
    {
        PipelineCache p;
        auto* module = ReleasedModule(p, Config(4));
        AddGpuPipeline(p, 1, module, 0);
        AdvanceTo(p, 9);
        p.curr_disk_cache->ready_fragments.at(Config(4).Hash())->last_requested = p.optional_frame;
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_vertex_pipelines.size() == 1 && p.ready_gpu_retirements == 0 &&
                p.ready_gpu_module_refusals == 1,
                "sole user of a recently requested module is kept");
    }
    // FableAi: A sole user is chosen over older pipelines that share a module, and the reclaim
    // then evicts the module it held, while a module that only a mandatory pipeline uses
    // is kept although it is the least recently requested.
    {
        PipelineCache p;
        auto* sole = ReleasedModule(p, Config(1));
        auto* shared = ReleasedModule(p, Config(2));
        auto* mandatory = ReleasedModule(p, Config(6));
        p.curr_disk_cache->ready_fragments.at(Config(6).Hash())->last_requested = 0;
        p.curr_disk_cache->ready_fragments.at(Config(1).Hash())->last_requested = 1;
        p.curr_disk_cache->ready_fragments.at(Config(2).Hash())->last_requested = 2;
        p.mandatory_pipelines.emplace(99, std::make_unique<GraphicsPipeline>(p.instance,
            p.renderpass_cache, Info(), *p.driver_pipeline_cache, *p.pipeline_layout,
            std::array<Shader*, 3>{&p.trivial_vertex_shader, mandatory, nullptr},
            &p.pipeline_workers));
        AddGpuPipeline(p, 1, shared, 1);
        AddGpuPipeline(p, 2, shared, 2);
        auto* chosen = AddGpuPipeline(p, 3, sole, 3);
        AdvanceTo(p, 11);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_vertex_pipelines.size() == 2 && !p.ready_vertex_pipelines.contains(3) &&
                p.retiring_ready_gpu.get() == chosen,
                "module retirement takes the sole user, not an older shared pipeline");
        Require(p.ready_gpu_retirements == 1 && p.ready_gpu_module_retirements == 1 &&
                p.ready_gpu_module_refusals == 0 && !p.ready_gpu_module_pressure,
                "module retirement is counted and clears the request");
        // FableAi: The worker destroys the pipeline before the module goes, as it would have by
        // the time the module's address could be reused.
        p.ready_vertex_worker->WaitForRequests();
        p.curr_disk_cache->full_module_pressure = true;
        p.curr_disk_cache->ProductionReclaimOptionalAfterDrain(p.optional_frame);
        auto& modules = p.curr_disk_cache->ready_fragments;
        Require(modules.contains(Config(6).Hash()), "module used by a mandatory pipeline is kept");
        Require(!modules.contains(Config(1).Hash()) && modules.contains(Config(2).Hash()) &&
                p.curr_disk_cache->optional_full_evictions == 1 &&
                !p.curr_disk_cache->full_module_pressure,
                "the module its retired pipeline held is evicted");
        // FableAi: With every remaining module in use, the reclaim asks for a GPU retirement.
        p.curr_disk_cache->full_module_pressure = true;
        p.curr_disk_cache->ProductionReclaimOptionalAfterDrain(p.optional_frame);
        Require(modules.size() == 2 && p.ready_gpu_module_pressure &&
                p.curr_disk_cache->optional_full_evictions == 1,
                "pinned modules stay and ask for a GPU retirement");
    }
    // FableAi: After a refusal, the reclaim's request (raised again every frame) is not looked at
    // for IdleFramesBeforeModuleRetire frames.
    {
        using Vulkan::ReadyVertexPolicy::IdleFramesBeforeModuleRetire;
        PipelineCache p;
        auto* shared = ReleasedModule(p, Config(2));
        AddGpuPipeline(p, 1, shared, 1);
        AddGpuPipeline(p, 2, shared, 2);
        AdvanceTo(p, 11);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_gpu_module_refusals == 1, "first module round refused");
        for (u64 frame = 1; frame < IdleFramesBeforeModuleRetire; ++frame) {
            RaiseModulePressure(p);
            Advance(p);
        }
        Require(p.ready_gpu_module_refusals == 1 && p.ready_gpu_module_pressure,
                "refused module round pauses before the next");
        Advance(p);
        Require(p.ready_gpu_module_refusals == 2 && !p.ready_gpu_module_pressure,
                "module round resumes after the pause");
    }
    // FableAi: A refused module round leaves the bank's own ceiling rule in force.
    {
        using Vulkan::ReadyVertexPolicy::IdleFramesBeforeRetire;
        PipelineCache p;
        auto* shared = ReleasedModule(p, Config(2));
        AddGpuPipeline(p, 1, shared, 1);
        AddGpuPipeline(p, 2, shared, 2);
        AdvanceTo(p, IdleFramesBeforeRetire + 1);
        RaiseModulePressure(p);
        p.ready_gpu_pressure = true;
        Advance(p);
        Require(p.ready_vertex_pipelines.size() == 1 && p.ready_vertex_pipelines.contains(2) &&
                p.ready_gpu_retirements == 1 && p.ready_gpu_module_retirements == 0 &&
                p.ready_gpu_module_refusals == 1 && !p.ready_gpu_pressure,
                "ceiling retirement keeps its rule after a module refusal");
    }
    // FableAi: A module that the current shaders name is in use: its pipeline is not its
    // last user, and the reclaim keeps it once the pipeline is gone.
    {
        PipelineCache p;
        auto* module = ReleasedModule(p, Config(7));
        AddGpuPipeline(p, 1, module, 1);
        p.current_shaders = {&p.trivial_vertex_shader, module, nullptr};
        AdvanceTo(p, 11);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_vertex_pipelines.size() == 1 && p.ready_gpu_retirements == 0 &&
                p.ready_gpu_module_refusals == 1,
                "pipeline sharing its module with the current shaders is kept");
        p.ready_vertex_pipelines.clear();
        p.curr_disk_cache->full_module_pressure = true;
        p.curr_disk_cache->ProductionReclaimOptionalAfterDrain(p.optional_frame);
        Require(p.curr_disk_cache->ready_fragments.contains(Config(7).Hash()) &&
                p.curr_disk_cache->optional_full_evictions == 0,
                "module named by the current shaders is not evicted");
    }
    // FableAi: A module no one uses that ages into eviction in the same frame goes
    // instead of a pipeline: the retirement drops the request without a refusal, and the
    // reclaim that follows evicts that module.
    {
        PipelineCache p;
        auto* held = ReleasedModule(p, Config(1));
        ReleasedModule(p, Config(5));
        AdvanceTo(p, 19);
        auto& modules = p.curr_disk_cache->ready_fragments;
        modules.at(Config(1).Hash())->last_requested = 1;
        modules.at(Config(5).Hash())->last_requested = 13;
        AddGpuPipeline(p, 1, held, 1);
        p.curr_disk_cache->full_module_pressure = true;
        AdvanceWithReclaim(p);
        Require(p.optional_frame == 20 && p.ready_gpu_module_pressure &&
                p.curr_disk_cache->optional_full_evictions == 0,
                "module still in use asks for a GPU retirement");
        AdvanceWithReclaim(p);
        Require(p.ready_vertex_pipelines.size() == 1 && p.ready_gpu_retirements == 0 &&
                p.ready_gpu_module_refusals == 0 && !p.ready_gpu_module_pressure,
                "a module no one uses goes before a pipeline");
        Require(!modules.contains(Config(5).Hash()) && modules.contains(Config(1).Hash()) &&
                p.curr_disk_cache->optional_full_evictions == 1,
                "the reclaim evicts the module no one uses");
    }
    // FableAi: A request raised before the reclaim evicted a module on its own, while the
    // retirement was paused after a refusal, no longer stands: once the pause ends it is
    // dropped, and the pipeline whose module the map no longer needs is kept.
    {
        PipelineCache p;
        auto* held = ReleasedModule(p, Config(1));
        ReleasedModule(p, Config(2));
        AdvanceTo(p, 19);
        auto& modules = p.curr_disk_cache->ready_fragments;
        modules.at(Config(1).Hash())->last_requested = 19;
        modules.at(Config(2).Hash())->last_requested = 19;
        AddGpuPipeline(p, 1, held, 19);
        p.curr_disk_cache->full_module_pressure = true;
        AdvanceWithReclaim(p);
        AdvanceWithReclaim(p);
        Require(p.optional_frame == 21 && p.ready_gpu_module_refusals == 1 &&
                p.ready_gpu_module_pressure,
                "module round refused while no module is old enough");
        while (p.optional_frame < 27) AdvanceWithReclaim(p);
        Require(!modules.contains(Config(2).Hash()) &&
                p.curr_disk_cache->optional_full_evictions == 1 &&
                !p.curr_disk_cache->full_module_pressure && p.ready_gpu_module_pressure,
                "the reclaim evicts a module during the pause");
        while (p.optional_frame < 29) AdvanceWithReclaim(p);
        Require(p.ready_vertex_pipelines.size() == 1 && p.ready_gpu_retirements == 0 &&
                p.ready_gpu_module_retirements == 0 && p.ready_gpu_module_refusals == 1 &&
                !p.ready_gpu_module_pressure && modules.contains(Config(1).Hash()),
                "module request is dropped once the map needs no module");
    }
    // FableAi: Clearing the caches restarts optional_frame at 0, and with it the pause
    // that follows a refusal.
    {
        PipelineCache p;
        auto* shared = ReleasedModule(p, Config(2));
        AddGpuPipeline(p, 1, shared, 1);
        AddGpuPipeline(p, 2, shared, 2);
        AdvanceTo(p, 200);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_gpu_module_refusals == 1, "module round refused before a cache clear");
        p.ClearTevFallbacks();
        AddGpuPipeline(p, 1, shared, 1);
        AddGpuPipeline(p, 2, shared, 2);
        AdvanceTo(p, 11);
        RaiseModulePressure(p);
        Advance(p);
        Require(p.ready_gpu_module_refusals == 2 && !p.ready_gpu_module_pressure,
                "a cache clear ends the pause after a refusal");
    }
}

// FableAi: The module map holds one module per full CPU-bank pipeline and one per
// GPU-vertex pipeline. Runs the real admission body against a map holding as many
// modules as the CPU bank has full owners, then against a full map.
void ModuleMapRoom() {
    using Vulkan::ReadyFragmentPolicy::CpuFullOwners;
    using Vulkan::ReadyFragmentPolicy::MaxModules;
    PipelineCache p;
    const auto config = [](unsigned n) {
        auto c = Config();
        c.texture.tev_stages[0].sources_raw = 1000 + n;
        return c;
    };
    for (unsigned n = 0; n < CpuFullOwners; ++n) SeedModule(p, config(n));
    auto& cache = *p.curr_disk_cache;
    for (unsigned draw = 0; draw < 16; ++draw)
        cache.UseReadyFragmentShader(config(CpuFullOwners), {}, true);
    Require(cache.ready_fragments.size() == CpuFullOwners + 1 &&
            p.ready_vertex_worker->tasks.size() == 1 && !cache.full_module_pressure,
            "full CPU bank leaves the module map room");
    p.ready_vertex_worker->WaitForRequests();
    for (unsigned n = CpuFullOwners + 1; cache.ready_fragments.size() < MaxModules; ++n)
        SeedModule(p, config(n));
    for (unsigned draw = 0; draw < 16; ++draw) cache.UseReadyFragmentShader(config(9999), {}, true);
    Require(cache.ready_fragments.size() == MaxModules && p.ready_vertex_worker->tasks.empty() &&
            cache.full_module_pressure, "full module map refuses and asks for a reclaim");
}

// CodexAstraLocal: Retain the previous binding/state regression population while
// respecting adaptive probation; no compatibility shim bypasses admission.
GraphicsPipeline* WarmPipeline(PipelineCache& p, PipelineInfo& info,const FSConfig& config) {
    auto layout=SoftwareLayout(); PipelineCache::CpuFragmentToken token{};
    if(!p.curr_disk_cache->ready_fragments.contains(config.Hash())) SeedModule(p,config);
    for(unsigned frame=0;frame<8 && p.ready_vertex_worker->tasks.empty();++frame) {
        for(unsigned draw=0;draw<16;++draw) {
            p.Fresh(config);
            Require(!p.PrepareReadyCpuFragment(info,p.GetTevFallback(info,true),layout,&token),
                    "warm-up remains generic until worker completion");
        }
        if(p.ready_vertex_worker->tasks.empty()) Advance(p);
    }
    Require(p.ready_vertex_worker->tasks.size()==1,"one probated warm-up build");
    p.ready_vertex_worker->WaitForRequests();
    p.Fresh(config);
    auto* result=p.PrepareReadyCpuFragment(info,p.GetTevFallback(info,true),layout,&token);
    Require(result && bool(token),"completed warm-up selects exact owner");
    return result;
}


void BindTransportAndModes() {
  PipelineCache::CpuFragmentToken token{};
  auto layout = SoftwareLayout();
  auto c = Config();
  // CodexAstraLocal: Exercise only live Native/Custom controls here. The retired
  // Compute/ComboGeneric persisted values are covered by real profile migration.
  for (auto mode : {Settings::UberharTestMode::Native, Settings::UberharTestMode::Custom}) {
    PipelineCache p;
    Settings::values.uberhar_test_mode.value = mode;
    p.allow_specialized_fragments = false;
    p.allow_static_cpu_tev = mode==Settings::UberharTestMode::Native;
    // CodexAstraLocal: Full CPU fragments now belong to Native independently
    // of GPU capabilities; the Custom control still makes no optional demand.
    p.allow_full_cpu_fragments = mode==Settings::UberharTestMode::Native;
    p.Fresh(c);
    auto i = Info();
    Require(p.BindPipeline(i, true, nullptr, true, nullptr, &layout, &token),
            "control mode draws");
    p.scheduler.Finish();
    Require(p.ready_cpu_requests == (mode==Settings::UberharTestMode::Native ? 1U : 0U) &&
                p.curr_disk_cache->ready_fragment_requests ==
                    (mode==Settings::UberharTestMode::Native ? 1U : 0U),
            "only Native control has independent full CPU demand");
  }
  Settings::values.uberhar_test_mode.value =
      Settings::UberharTestMode::Automatic;
  {
    PipelineCache p;
    auto i = Info();
    p.Fresh(c);
    Require(p.BindPipeline(i, true), "null ABI token draws generic");
    p.scheduler.Finish();
    Require(p.ready_cpu_requests == 0, "null token no optional request");
  }
  for (bool dynamic : {false, true}) {
    PipelineCache p;
    p.instance.dynamic = dynamic;
    auto info = Info();
    auto *special = WarmPipeline(p, info, c);
    p.scheduler.completed.clear();
    auto *generic = p.GetTevFallback(info, true);
    auto call = [&](unsigned n, bool ready, bool dirty) {
      auto x = Info();
      p.Fresh(c);
      // CodexAstraLocal: Switch the independent CPU tier for the G/S/G sequence.
      p.allow_full_cpu_fragments = ready;
      p.tev_constants = {};
      p.tev_constants.framebuffer = n;
      p.offsets = {n, n + 1, n + 2};
      for (unsigned k = 0; k < 3; ++k)
        p.bound_descriptor_sets[k] =
            vk::DescriptorSet{reinterpret_cast<VkDescriptorSet>(
                static_cast<std::uintptr_t>(n + k + 100))};
      x.dynamic_info.viewport.left = n;
      x.dynamic_info.viewport.right = n + 800;
      x.dynamic_info.scissor.left = n;
      x.dynamic_info.scissor.right = n + 800;
      if (dirty)
        p.scheduler.MakeDirty(StateFlags::FragmentConstants);
      Require(p.BindPipeline(x, true, nullptr, true, nullptr, &layout, &token),
              "actual bind records one complete route");
      return x;
    };
    call(10, false, false);
    call(20, true, false);
    call(30, false, false);
    p.tev_constants.framebuffer = 999;
    p.offsets = {999, 999, 999};
    p.bound_descriptor_sets = {};
    p.scheduler.Finish();
    Require(p.scheduler.completed.size() == 3,
            "three immutable queued commands");
    const auto &a = p.scheduler.completed[0];
    const auto &b = p.scheduler.completed[1];
    const auto &z = p.scheduler.completed[2];
    // CodexAstraLocal: Unique modeled handles catch wrong selection even when
    // counters say specialized.
    Require(a.pipeline == generic->Handle() &&
                b.pipeline == special->Handle() &&
                z.pipeline == generic->Handle() && b.pipeline != a.pipeline,
            "actual G/S/G pipeline identity recorded");
    Require(a.offsets[0] == 10 && b.offsets[0] == 20 && z.offsets[0] == 30,
            "per-draw UBO offset snapshots");
    Require(a.descriptors[0] != b.descriptors[0] &&
                b.descriptors[0] != z.descriptors[0],
            "per-draw descriptor snapshots");
    Require(a.pushes == 1 && b.pushes == 1 && z.pushes == 2,
            "only generic draws push constants");
    Require(a.viewport.x == 10 && b.viewport.x == 20 && z.viewport.x == 30,
            "per-draw viewport snapshots");
    Require(p.ready_cpu_selected == 1 && p.virtual_generic_draws == 2 &&
                p.virtual_specialized_gpu_draws == 0,
            "exclusive CPU-specialized counters");
    Require(p.pipeline_waits == 0 && Probe::optional_waits == 0,
            "selected CPU pipeline no optional wait");
    auto at = p.scheduler.completed.size();
    call(30, false, false);
    call(40, true, true);
    call(30, false, false);
    p.scheduler.Finish();
    Require(p.scheduler.completed[at].pushes == 2 &&
                p.scheduler.completed[at + 1].pushes == 2 &&
                p.scheduler.completed[at + 2].pushes == 3,
            "specialization dirty invalidates same generic constants");
    // CodexAstraLocal: Source-level reset is executed, not merely assumed by
    // Fresh.
    Pica::RegsInternal regs{};
    regs.lighting.disable.Assign(1);
    regs.framebuffer.output_merger.alphablend_enable.Assign(1);
    p.UseFragmentShader(regs, {}, false);
    Require(p.virtual_fs_config.has_value() &&
                p.current_shaders[1] == nullptr && p.shader_hashes[1] == 0,
            "real UseFragmentShader clears prior specialized FS identity");
    auto changed = Info();
    changed.state.depth_stencil.depth_compare_op.Assign(
        Pica::FramebufferRegs::CompareFunc::GreaterThan);
    p.Fresh(c);
    p.allow_specialized_fragments = true;
    // CodexAstraLocal: Restore the CPU-layout tier before the dynamic-key check.
    p.allow_full_cpu_fragments = true;
    auto *g = p.GetTevFallback(changed, true);
    auto *same = p.PrepareReadyCpuFragment(changed, g, layout, &token);
    Require((same == special) == dynamic,
            "dynamic key normalized, static key distinct");
  }
  for (int failure : {2, 3}) {
    PipelineCache p;
    auto i = Info();
    p.Fresh(c);
    p.generic_mode = failure;
    Require(p.BindPipeline(i, true, nullptr, true, nullptr, &layout, &token),
            "required generic failure accurate recovery");
    p.scheduler.Finish();
    Require(p.virtual_recovery_draws == 1 && p.ready_cpu_requests == 0 &&
                p.skipped_draws == 0,
            "no optional admission or skipped recovery draw");
  }
  {
    PipelineCache p;
    auto i = Info();
    p.Fresh(c);
    p.profile.has_fragment_shader_barycentric = true;
    Require(p.BindPipeline(i, true, nullptr, true, nullptr, &layout, &token),
            "untested barycentric CPU ABI remains generic");
    p.scheduler.Finish();
    Require(p.curr_disk_cache->ready_fragment_requests == 0,
            "no unproved barycentric module demand");
  }
  {
    PipelineCache p;
    auto i = Info();
    p.Fresh(c);
    p.generic_mode = 1;
    auto n = Probe::required_waits;
    Require(p.BindPipeline(i, true, nullptr, true, nullptr, &layout, &token),
            "required cold generic completes");
    p.scheduler.Finish();
    Require(Probe::required_waits == n + 1 && p.ready_cpu_requests == 1,
            "only required generic waited before optional demand");
  }
}

void KeyAndDynamicState() {
  PipelineCache::CpuFragmentToken token{};
  // CodexAstraLocal: Distinguish admitted bank occupancy from successful draw
  // weighting.
  {
    PipelineCache p;
    auto unlit = Config();
    auto lit = Config(1);
    lit.lighting.enable.Assign(1);
    auto info = Info();
    auto layout = SoftwareLayout();
    WarmPipeline(p, info, unlit);
    WarmPipeline(p, info, lit);
    // CodexAstraLocal: The production report snapshots this same fixed metadata;
    // no test or reporter inspects a destruction-queued unique owner.
    std::array<u64,2> owned_lighting{};
    for(const auto& slot:p.ready_cpu_bank->AllSlots())
      if(slot.state!=Vulkan::AdaptiveCpu::State::Empty)++owned_lighting[slot.lit];
    Require(owned_lighting == std::array<u64, 2>{1, 1},
            "bank occupancy records lit and unlit admissions");
    for (const auto &c : {unlit, lit, lit}) {
      p.Fresh(c);
      Require(p.BindPipeline(info, true, nullptr, true, nullptr, &layout, &token),
              "lit/unlit ready draw");
    }
    p.scheduler.Finish();
    Require(p.ready_cpu_selected_lighting == std::array<u64, 2>{1, 2},
            "selection weights lit/unlit draws separately");
    p.ClearTevFallbacks();
    Require(p.ready_cpu_bank_lighting == std::array<u64, 2>{0, 0},
            "drained bank occupancy resets");
  }
  auto layout = SoftwareLayout();
  auto config = Config();
  for (bool dynamic : {false, true})
    for (unsigned changed = 0; changed < 8; ++changed) {
      PipelineCache p;
      p.instance.dynamic = dynamic;
      auto info = Info();
      auto *base = WarmPipeline(p, info, config);
      auto x = info;
      switch (changed) {
      case 0:
        x.state.attachments.color = VideoCore::PixelFormat::RGB8;
        break;
      case 1:
        x.state.attachments.depth = VideoCore::PixelFormat::D16;
        break;
      case 2:
        x.state.blending.color_write_mask = 7;
        break;
      case 3:
        x.state.blending.blend_enable = 0;
        break;
      case 4:
        x.state.depth_stencil.depth_compare_op.Assign(
            Pica::FramebufferRegs::CompareFunc::GreaterThan);
        break;
      case 5:
        x.state.depth_stencil.depth_write_enable.Assign(1);
        break;
      case 6:
        x.state.rasterization.cull_mode.Assign(
            Pica::RasterizerRegs::CullMode::KeepClockWise);
        break;
      case 7:
        x.state.rasterization.flip_viewport.Assign(1);
        break;
      }
      p.Fresh(config);
      auto *actual =
          p.PrepareReadyCpuFragment(x, p.GetTevFallback(x, true), layout, &token);
      Require((actual == base) == (dynamic && changed >= 4),
              "exact state key separates static and normalized dynamic fields");
      if (!actual) {
        Require(p.ReadyCpuOwned()==1 && p.ready_vertex_worker->tasks.empty(),
                "static miss cannot bypass probation");
        auto* distinct=WarmPipeline(p,x,config);
        Require(distinct!=base && p.ReadyCpuOwned()==2,
                "probated static state admits distinct stable PSO");
      }
    }
  {
    PipelineCache p;
    p.instance.dynamic = true;
    auto info = Info();
    WarmPipeline(p, info, config);
    for (unsigned n = 1; n <= 3; ++n) {
      auto x = Info();
      p.Fresh(config);
      x.dynamic_info.stencil_compare_mask = 11 * n;
      x.dynamic_info.stencil_write_mask = 13 * n;
      x.dynamic_info.stencil_reference = 17 * n;
      x.dynamic_info.blend_color = 0x01010101u * n;
      x.state.depth_stencil.depth_compare_op.Assign(
          static_cast<Pica::FramebufferRegs::CompareFunc>(n + 2));
      x.state.depth_stencil.depth_write_enable.Assign(n & 1);
      x.state.depth_stencil.depth_test_enable.Assign((n + 1) & 1);
      x.state.depth_stencil.stencil_test_enable.Assign(n & 1);
      x.state.depth_stencil.stencil_fail_op.Assign(
          static_cast<Pica::FramebufferRegs::StencilAction>(n));
      x.state.depth_stencil.stencil_pass_op.Assign(
          static_cast<Pica::FramebufferRegs::StencilAction>(n + 1));
      x.state.depth_stencil.stencil_depth_fail_op.Assign(
          static_cast<Pica::FramebufferRegs::StencilAction>(n + 2));
      x.state.depth_stencil.stencil_compare_op.Assign(
          static_cast<Pica::FramebufferRegs::CompareFunc>(n + 1));
      x.state.rasterization.cull_mode.Assign(
          static_cast<Pica::RasterizerRegs::CullMode>(n - 1));
      x.state.rasterization.flip_viewport.Assign(n & 1);
      x.dynamic_info.viewport = {n, n + 4, n + 804, n + 484};
      x.dynamic_info.scissor = {n + 1, n + 5, n + 800, n + 480};
      Require(p.BindPipeline(x, true, nullptr, true, nullptr, &layout, &token),
              "dynamic state specialized complete draw");
    }
    p.current_info = {};
    p.tev_constants = {};
    p.scheduler.Finish();
    Require(p.scheduler.completed.size() == 3 &&
                p.ReadyCpuOwned() == 1,
            "dynamic normalized PSO reused for three draws");
    for (unsigned n = 1; n <= 3; ++n) {
      const auto &x = p.scheduler.completed[n - 1];
      Require(x.stencil_compare == 11 * n && x.stencil_write == 13 * n &&
                  x.stencil_reference == 17 * n,
              "queued stencil masks/reference immutable");
      Require(std::equal(x.blend.begin(), x.blend.end(),
                         PicaToVK::ColorRGBA8(0x01010101u * n).AsArray()),
              "queued blend constants immutable");
      Require(
          x.depth ==
                  PicaToVK::CompareFunc(
                      static_cast<Pica::FramebufferRegs::CompareFunc>(n + 2)) &&
              x.depth_write == bool(n & 1) && x.depth_test == bool((n + 1) & 1),
          "queued depth state immutable");
      Require(
          x.stencil_test == bool(n & 1) &&
              x.stencil_fail ==
                  PicaToVK::StencilOp(
                      static_cast<Pica::FramebufferRegs::StencilAction>(n)) &&
              x.stencil_pass ==
                  PicaToVK::StencilOp(
                      static_cast<Pica::FramebufferRegs::StencilAction>(n +
                                                                        1)) &&
              x.stencil_depth_fail ==
                  PicaToVK::StencilOp(
                      static_cast<Pica::FramebufferRegs::StencilAction>(n +
                                                                        2)) &&
              x.stencil_func ==
                  PicaToVK::CompareFunc(
                      static_cast<Pica::FramebufferRegs::CompareFunc>(n + 1)),
          "queued stencil operations immutable");
      Require(x.cull == PicaToVK::CullMode(
                            static_cast<Pica::RasterizerRegs::CullMode>(n - 1),
                            n & 1) &&
                  x.front ==
                      PicaToVK::FrontFace(
                          static_cast<Pica::RasterizerRegs::CullMode>(n - 1)),
              "queued raster orientation immutable");
      Require(x.viewport.x == n && x.scissor.offset.x == n + 1 && x.pushes == 0,
              "CPU specialization preserves dynamic rectangles without generic "
              "push");
    }
  }
}

// CodexAstraLocal: A completed direct full module must feed the existing CPU
// vertex pipeline/transport without an optional wait or GLSL frontend call.
void DirectFullModuleRouting() {
    PipelineCache p;
    p.profile.vk_use_spirv_generator = true;
    const auto config = Config();
    const auto before = Probe::direct_spirv_calls;
    const auto frontend = Probe::compiler_calls;
    for (unsigned draw = 0; draw < 16; ++draw)
        p.curr_disk_cache->UseReadyFragmentShader(config, {}, true);
    Require(Probe::direct_spirv_calls == before, "direct full generation stays queued");
    p.ready_vertex_worker->WaitForRequests();
    Require(Probe::direct_spirv_calls == before + 1 && Probe::compiler_calls == frontend,
            "direct full module bypasses GLSL frontend");
    Require(p.curr_disk_cache->ready_fragment_spirv_builds == 1 &&
            p.curr_disk_cache->ready_fragment_glsl_builds == 0,
            "direct full route reports effective generator");
    auto* owner = QualifyAndBuild(p, Info(), config);
    Require(owner != nullptr, "direct full module admits existing CPU vertex pipeline");
}

// CodexAstraLocal: Exercise real binding and fallback stage selection with ordinary HW
// input. Driver allocation remains a boundary; translated VS/GS must survive without a ready token.
void OrdinaryHardwareVertexFallback() {
    PipelineCache p;
    p.instance.geometry_shaders = true;
    const auto config = Config();
    auto info = Info();
    p.Fresh(config);
    p.current_shaders = {&p.other_shader, nullptr, &p.generic_shader};
    auto* hardware = p.GetTevFallback(info, false);
    Require(hardware && hardware->stages[0] == &p.other_shader &&
            hardware->stages[2] == &p.generic_shader, "HW fallback retains translated VS and GS");
    Require(p.BindPipeline(info, true), "ordinary hardware generic draw binds");
    Advance(p);
    Require(p.scheduler.completed.back().pipeline == hardware->Handle(),
            "ordinary hardware bind selects hardware-layout generic pipeline");
    p.Fresh(config);
    auto layout = SoftwareLayout();
    auto* cpu = p.GetTevFallback(info, true);
    Require(cpu && cpu->stages[0] == &p.trivial_vertex_shader && !cpu->stages[2],
            "CPU fallback keeps trivial VS and no GS");
    Require(p.BindPipeline(info, true, nullptr, true, nullptr, &layout), "CPU generic draw binds");
    Advance(p);
    Require(p.scheduler.completed.back().pipeline == cpu->Handle(),
            "CPU bind selects CPU-layout generic pipeline");
}

int main() {
    try {
        OrdinaryHardwareVertexFallback();
        RealSelectionAndTransport(); ActualBankReuse(); FailuresProfilesAndModes();
        SharedLimitsAndAllocation();
        ModulePressureRetirement(); ModuleMapRoom();
        BindTransportAndModes(); KeyAndDynamicState();
        DirectFullModuleRouting();
        Require(Probe::optional_waits==0 && Probe::lifetime_errors==0,
                "no optional waits or borrowed shader destruction");
        std::cout << "PASS checks=" << Probe::checks << " builds=" << Probe::pipeline_builds
                  << " optional_waits=" << Probe::optional_waits << '\n';
        return 0;
    } catch(const std::exception& e) {
        std::cerr << "FAIL " << e.what() << " checks=" << Probe::checks << '\n'; return 1;
    }
}
