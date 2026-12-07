# Hybrid Ray Tracer
*Final Project Report · ECE 379K · December 6, 2026*

**Team** — Jett Vanbrocklin (JWV493), Mikail Sadic (MFS2447), Arek Plate (AWP688), Po Han Ai (PA22435)\
**Repository** — [Mikail-Sadic-UT/Ray-Tracer](https://github.com/Mikail-Sadic-UT/Ray-Tracer), submitted version tag [`final`](https://github.com/Mikail-Sadic-UT/Ray-Tracer/tree/final) on `main`

## 1. Summary

Our ray tracer uses CPU cores to organize a 3D scene and a GPU to turn it into a shaded image with shadows. A user can load a scene or import a mesh, choose a camera, and save a still or render a camera path. The same renderer can run on the CPU alone.

The proposal set the following target [1].

> On the largest agreed benchmark scene, we target ~10x faster completion using multiple main-processor cores than one, then ~2x faster with the graphics processor than the fastest tested multicore version: a goal of ~20x overall.

**Performance target met.** On a Vista Grace Hopper node, the 1M scene at 1920 × 1080 took 2,312.0 ms on one CPU core, 40.8 ms on the best multicore CPU, and 14.8 ms with CUDA and 72 CPU build threads. That gives **56.7×, 2.76×, and 157×**, respectively (five interleaved rounds, `fd4471f`) [2]. A prepared GPU frame was 7.68× faster than the best CPU frame. The CPU won for a fresh process because CUDA startup cost more than the GPU saved. CPU tree preparation limits the build-and-render gain. Over a 240-frame camera path through a 2.1M-triangle house, which prepares the scene once, CUDA finished 7.0× faster than 72 CPU threads at 1080p and 9.2× faster at 4K (one pass per backend, before kernel tuning, §4.4).

**Quality target met.** Reviewers saw no visible differences in the original CPU and GPU PNGs. The automated checks also found byte-for-byte agreement on the verified scenes.

## 2. What we built

![Grayscale diagram of CPU preparation, CPU tile rendering, CUDA execution, and buffer transfers](figures/architecture.png)

*Architecture. The main thread owns the backend and buffers. OpenMP schedules CPU tiles. The CUDA path uses one default stream and returns the image to host memory.*

The main thread loads the scene and starts an OpenMP build team. Workers compute bounds and Morton keys, sort them, build and refit the linear bounding volume hierarchy (LBVH) [3], and flatten the tree. Rays use this tree to skip groups of objects. Both backends share camera, intersection, traversal and shading code. OpenMP assigns 16 × 16 CPU tiles dynamically. Each CUDA thread handles one pixel, including shading and shadow rays. The main thread uses `cudaMalloc` and synchronous `cudaMemcpy` with ordinary host buffers, launches the kernel, waits, then downloads RGB and optional primitive-ID and light-mask buffers. Transfers and computation run in sequence. Camera changes reuse the prepared scene. [Builder](../../src/bvh/bvh.cpp) · [CPU tiles](../../src/cpu/tile_loop.hpp) · [CUDA backend](../../src/gpu/cuda_backend.cu) · [Synchronization](../../src/bench/gpu_timer.hpp)

| Shared data | Who reaches it | Why concurrent access is safe |
|---|---|---|
| Host and device scene, camera, final BVH | Main thread, build team, CPU render team or CUDA threads | The loader publishes scene data before use. Preparation joins before rendering. Renderers read the prepared scene and tree, and the host releases device buffers after synchronization. |
| Build bounds, Morton keys, histograms, prefixes and permutation | OpenMP build team | Workers own disjoint slots and histogram slices. A critical section merges local centroid bounds. Radix barriers publish the histogram and single-threaded prefix results before scatter into disjoint ranges. |
| LBVH nodes, parent indices, refit counters and layout | OpenMP build team | Hierarchy slots have unique writers. The first child publishes through an acquire-release increment. The second acquires both child results and owns the parent merge. Layout tasks write preassigned, disjoint ranges and join. |
| RGB and optional diagnostic buffers | CPU render workers or CUDA threads, then main thread | Each pixel has one writer. The CPU join or GPU synchronization and completed download precede host reads. |
| Traversal scratch and overflow reporting | Render workers; main thread reads flag | Ray stacks are thread-local. Workers set the shared error flag with an atomic OR. The main thread checks it after rendering. |

We kept a serial median BVH as the builder baseline and chose LBVH for its faster preparation. At 1M, the median tree gave a 2.3 ms CUDA frame versus 6.1 ms for LBVH, but build and render took 337.6 ms versus 16.9 ms (Vista `c642-032`, job 1175084, `94fadfe`, 1080p, 72 build threads, five runs). We used a single CUDA megakernel to keep the full pixel calculation together and explicit copies to measure data movement.

**Changes since the design.** The interface contract froze on Nov 22, and every later change is logged as an IC entry. Fused multiply-add contraction was turned off for all code so CPU and GPU images agree byte for byte (IC1, §3). The traversal overflow flag moved into the shared BVH query so both backends report it the same way (IC2). Directional lights, highlights, mirrors, glass and tinted shadows were added after the core gates passed (IC4–IC7), along with a terrain scene layout for the extra benchmarks (IC8). On Nov 27 we cut the managed and system memory modes, SAH, Embree and the wavefront pipeline so the remaining time went to measurement and tuning (§5). [Interface changes](../INTERFACE_CHANGES.md) · [Results](../RESULTS.md) · [Scope decisions](../PLAN.md#decisions)

## 3. Correctness

**Reference and tolerance.** Analytic tests cover selected hit IDs, Lambert shading, inverse-square falloff, shadow boundaries and self-intersection. The analytic lighting comparison uses relative tolerance 10⁻⁵. A test-only double-precision oracle checks float sphere and triangle hits, with roundoff bands around tangencies, edges and ray endpoints. BVH traversal must match brute force on primitive ID and hit distance. Our image comparator checks finite linear RGB, requires any changed hit ID or light mask to be locally plausible, and caps such mismatches at 0.05% of all pixels. Where hit and mask agree, the per-channel bound is 10⁻⁵ + 10⁻⁴ × |reference|. The allowance covers floating-point differences most likely to flip an edge decision. Pixel work is independent, and both backends accumulate lighting in the same order. Disabling implicit fused multiply-add contraction fixed an observed CPU–GPU discrepancy without changing the tolerance. [Quality protocol](../BENCHMARKING.md#quality-protocol) · [Oracle](../../tests/oracle/test_oracle.cpp) · [Compiler flags](../../cmake/RtCompilerFlags.cmake)

**Tests and CI.** `ctest --test-dir build-vista --output-on-failure` covers geometry, IO, BVH construction, traversal, shading, CPU/CUDA parity, goldens, CLI and benchmark tooling. GitHub Actions runs the GCC 13 Release CPU build, CPU tests, stub-register check and a changed-file format check on pull requests and pushes to `dev` and `main`. The CUDA tests run on GPU machines. On Vista `c642-002`, job 1176636, build `fd4471f`, all 358 CTest cases passed. The verification script rendered each of seven known and three benchmark scenes once on CPU and twice on CUDA. CPU and GPU PFM, primitive-ID and light-mask files matched byte for byte, and the repeated GPU runs matched. Additional Nov 27 Vista checks covered extra scenes and the house walkthrough. At least two team members compared the original CPU and GPU PNGs side by side at native resolution on the same display and saw no visible differences. [CI](../../.github/workflows/ci.yml) · [Verification](../../scripts/tacc/verify.sh) · [Presentation](https://docs.google.com/presentation/d/1Kx233ZYNsSThlj_SB4t3ZtlRQMgjzH7tfdu19dlq7nk/edit)

| Concurrency check | Machine and input | Result |
|---|---|---|
| ThreadSanitizer with Archer | Local i9-13980HX, WSL2, Clang and LLVM OpenMP 18.1.3, `9626598`. One lit CPU LBVH render each of `bench_10k_s1` and `bench_100k_s1` at 640 × 480, with four build and four render threads. | Archer confirmed that it supplied OpenMP synchronization semantics. Both runs completed with no race reports. Process-local ASLR was disabled so TSan could start. We ran both sanitizers locally to avoid waiting for Vista node time. |
| Compute Sanitizer 2026.2.1 memcheck | Local RTX 4070 Laptop GPU, driver 621.40, Release `sm_89`, clean `9626598`. One lit CUDA LBVH render each of `known_showcase` at 640 × 480 and `bench_10k_s1` at 1920 × 1080, with four build threads and both diagnostic buffers. | Zero reported errors on both runs. |
| Compute Sanitizer racecheck | Lit CUDA megakernel | No CUDA shared-memory arrays or cross-thread cooperation. The shared overflow flag is in global memory and updated atomically. |

GCC 13.3 ThreadSanitizer with libgomp initially flagged main-thread stack reuse between the bounds and centroid OpenMP regions on the 10K case. The first region has an implicit join. The warning did not reproduce when Clang ThreadSanitizer used Archer to observe the OpenMP synchronization. [Bounds and centroid regions](https://github.com/Mikail-Sadic-UT/Ray-Tracer/blob/9626598dcd3c1b243c46096f5afebae5c8f13c33/src/bvh/bvh.cpp#L527)

**Limitations.** The main benchmark covers three uniformly distributed scenes from one seed. Clustered geometry and seed sensitivity remain unmeasured. Scene geometry accepts spheres and triangles. The light-mask diagnostic supports up to 32 lights, and traversal has a fixed 64-level stack limit with overflow detection. Appendix B records additional 4K stills and the house walkthrough.

## 4. Performance

### 4.1 Method

| Item | Conditions |
|---|---|
| Machine | TACC Vista, one `gh-dev` node per job. Main final run 1176636 on `c642-002`. Grace, 72 Neoverse-V2 cores, one NVIDIA GH200 120GB (Hopper, `sm_90`), NVLink-C2C, driver 615.71.09. |
| Build | `fd4471f`, CMake Release, GCC 13.2.0 and CUDA 13.3.73, `-O3`, `-mcpu=native` for host C++, `-ffp-contract=off`, CUDA `--fmad=false` and `RT_CUDA_ARCH=90`. |
| Inputs | `scenes-v1`, seed-1 sphere fields plus triangle terrain, 10K, 100K and 1M primitives. Lit LBVH, 1920 × 1080, one point light. Hashes are in Appendix A. |
| Threads | `OMP_PROC_BIND=close OMP_PLACES=cores`. CPU build and render threads are both N. CUDA uses B CPU build threads. Final configurations are picked per scene and timer from the Nov 27 sweep, then remeasured. |
| Repetitions | Five interleaved rounds, reporting median and spread = (max − min) / median across rounds. Each build-and-render or prepared-frame round takes the median of five timed in-process runs after one warm-up. Each cold-process round starts a fresh process with a warm OS file cache. |
| Timing boundaries | **T_br** starts with scene and backend ready and includes bounds, build, layout, allocation, upload, rendering and download. **T_frame** reuses the prepared scene and measures rendering plus download. **T_app** starts at `main()` and also includes parsing, scene loading and CUDA startup. All stop with an image in host memory, before file output. |

### 4.2 Baselines

All three versions use the same optimized renderer, deterministic scene and BVH algorithm. The one-core CPU sets both build and render threads to one. The multicore CPU uses the fastest tested setting, which was 72 threads for every T_br row below. CUDA uses eight CPU build threads at 10K and 72 at 100K and 1M. The timings below are the final-run medians under §4.1. [Final CSV](../data/vista-final-kernel-1176636.csv)

| Primitives | One CPU core (ms) | Best CPU (ms) | CPU + CUDA (ms) | One core / best CPU | Best CPU / CUDA | One core / CUDA | Largest spread |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 10K | 517.0 | 8.3 | 1.2 | 62.6× | 6.90× | 432× | 6% |
| 100K | 1,003.3 | 16.0 | 3.6 | 62.6× | 4.51× | 283× | 3% |
| 1M | 2,312.0 | 40.8 | 14.8 | 56.7× | 2.76× | 157× | 3% |

### 4.3 Results

Figure 1 shows CUDA ahead of the multicore CPU at every input size once the process is running, and behind it in every cold-process comparison. Figure 2 shows prepared frames scaling almost ideally to 72 threads, while build-and-render loses efficiency at high thread counts. Figure 3 shows CPU preparation taking about two thirds of CUDA’s build-and-render time at 1M.

![Elapsed time versus the number of primitives for three timing modes and three implementations](figures/figure-1-input-size.png)

**Figure 1.** Runtime versus input size on Vista `c642-002`, job 1176636, `fd4471f`. The three scenes and hashes are in Appendix A. All panels use 1080p, lit LBVH, one light and the five-round protocol in §4.1. The multicore CPU uses 72 threads. CUDA build threads are 8/72/72 for T_br, 72/72/8 for T_frame and 72/72/72 for T_app. CUDA wins the prepared workload across all sizes, while the multicore CPU wins all three cold-process comparisons.

![CPU speedup over one thread up to 72 threads, with an ideal line](figures/figure-2-cpu-scaling.png)

**Figure 2.** CPU scaling on Vista `c642-032`, job 1175084, `94fadfe`. `bench_1m_s1` (`0x5bfce14a811e3060`), 1080p, lit LBVH, one light. Median of five timed runs per point after warm-up. Build and render use the same thread count. Prepared frames scale close to the ideal line, while build-and-render loses efficiency at the high thread counts.

![Stacked wall-time phase bars for cold process and build and render](figures/figure-3-gpu-phases.png)

**Figure 3.** Vista `c642-002`, job 1176636, `fd4471f`, 1M scene (`0x5bfce14a811e3060`), 1080p, one light, LBVH, B = 72. Components are from the median run and round (§4.1). Copies and computation do not overlap. The render interval includes the host wait, with a 3.915 ms kernel inside 3.928 ms of wall time. CPU preparation dominates T_br, and CUDA startup dominates T_app.

### 4.4 Analysis

**CPU.** Figure 2 reaches 69.6× for prepared frames and 56.2× for build and render on 72 threads. Amdahl’s effective serial fraction, (1/S − 1/72)/(1 − 1/72), is 0.049% and 0.40%, respectively, including overhead. The phase sweep shows where scaling weakens. From 16 to 72 threads, build fell from 6.97 to 2.61 ms, while layout rose from 2.94 to 6.43 ms. Layout includes emission and scratch release. The timing locates the slow stage, but does not resolve its bandwidth, allocation and cache costs. [CPU sweep](../data/vista-core-1175084.csv)

**GPU.** The tuned 1M kernel reached 62% of peak SM throughput, 61% on Nsight’s memory-throughput metric and 1.1% of peak DRAM throughput. Occupancy was 40.4% against a 50% theoretical limit, with 10.2 of 32 active lanes per warp. L1/TEX and L2 hit rates were about 97% and 98%. Nsight also flagged 66% excess theoretical global-access sectors (Appendix C). These counters suggest divergent traversal and cached-access latency, with room to improve coalescing. Each is from one Nsight Compute launch at base clocks, using Figure 3’s setup. [Profile](../data/vista-profile-kernel-1176636.txt)

**End to end.** The kernel uses 26.5% of the 14.757 ms T_br. Preparation takes 9.96 ms and allocation plus transfers 0.83 ms. Even removing the kernel leaves 10.84 ms, above the 7.38 ms needed to halve T_br. With the kernel unchanged, the remaining work must fall to 3.46 ms. Layout alone takes 6.53 ms. The cold-process result is worse for CUDA, at 490.1 ms versus the CPU’s 122.3 ms, including 395.3 ms of CUDA startup. [Final CSV](../data/vista-final-kernel-1176636.csv)

**One build thread with CUDA.** With a single CPU build thread, preparation limits the GPU as scenes grow (job 1175084, `94fadfe`, 1080p, five runs). CUDA’s T_br was 2.09, 13.35 and 129.2 ms at 10K, 100K and 1M, against 8.46, 16.25 and 41.33 ms for the best CPU: 4.0× faster at 10K but 3.1× slower at 1M, where preparation took 122.4 of the 129.2 ms. With 72 build threads, the 1M time fell to 16.9 ms. [CPU sweep](../data/vista-core-1175084.csv)

**Resolution and multiple frames.** CPU preparation costs the same at any resolution, while the GPU’s lead grows with the pixel count. On the 1M scene with the pre-tuning kernel (job 1175084, `94fadfe`, 72 threads, five runs), going from 640 × 480 to 1920 × 1080 raised CUDA’s build-and-render lead over the 72-thread CPU from 1.37× to 2.44×. Its prepared-frame lead rose only from 4.63× to 5.16×, so most of the change comes from spreading fixed preparation over more pixels. A camera path pays for preparation once and renders every frame on the GPU. The 240-frame house walkthrough (2.1M triangles, three lights, jobs 1175084 and 1175169) took 2.18 s with CUDA and 15.30 s on 72 CPU threads at 1080p (7.0×), and 6.03 s versus 55.79 s at 4K (9.2×), excluding image writing, with every frame pair byte-identical. Multi-frame rendering shows the GPU’s advantage more clearly than the single-still benchmark, where preparation dominates. Appendix B also compares PCIe on the laptop with NVLink-C2C on Vista (Figure B2). [Walkthroughs](../data/vista-extra-walks-1175084.csv)

### 4.5 One optimization, start to finish

The first profile showed a 5.91 ms kernel, 128 registers per thread and only 19.5% achieved occupancy. PR #101 capped registers at 64 with `__launch_bounds__(128, 8)` and changed blocks from 16 × 16 to 8 × 16. Figure 4 shows the result. More resident warps hid traversal latency, cutting kernel time by 34%. Spills rose to 39.6 million requests per launch, but L1/TEX still hit 97.1%. Active lanes barely changed, from 9.8 to 10.2 per warp. Build-and-render improved less because CPU preparation still took most of the time. Both builds passed image verification. [PR #101](https://github.com/Mikail-Sadic-UT/Ray-Tracer/pull/101) · [Before profile](../data/vista-profile-dev-1176602.txt) · [After profile](../data/vista-profile-kernel-1176636.txt)

![Kernel tuning before and after, with elapsed times and achieved occupancy](figures/figure-4-kernel-tuning.png)

**Figure 4.** Vista GH200, 1M scene (`0x5bfce14a811e3060`), 1080p, lit LBVH, B = 72. Before is job 1176602, `0d6cf57`, `c642-011`; after is job 1176636, `fd4471f`, `c642-002`. Kernel times are Nsight Systems means over 12 launches. T_br uses five interleaved rounds (§4.1). Occupancy comes from one Nsight Compute launch per build at base clocks. Occupancy doubled, but preparation limited the overall gain.

## 5. Against the proposal

> On the largest agreed benchmark scene, we target ~10x faster completion using multiple main-processor cores than one, then ~2x faster with the graphics processor than the fastest tested multicore version: a goal of ~20x overall.

**Met.** The 1M Vista job 1176636 (`fd4471f`, 1080p, five interleaved rounds) recorded 56.7×, 2.76× and 157× for T_br. The earlier Vista G2 measurement reached 1.46× over the best CPU at 1M because CPU preparation consumed 46.8 of 53.8 ms in GPU T_br. Parallelizing the LBVH stages in PR #75 cut preparation to about 10.0 ms at 72 build threads and brought the ratio to 2.40× in job 1164735. Both historical measurements used five timed runs at 1080p on Vista GH nodes. [Historical results](../RESULTS.md#against-the-proposals-targets-at-g2-t_br)

> Our quality target is no visible differences from the reference in side-by-side review at native resolution on the same display by at least two reviewers, supported by tests of known visibility, lighting, and shadow cases.

**Met.** At least two reviewers saw no visible differences in the original PNGs under the review protocol. Automated CPU–GPU comparisons matched byte for byte on the verified inputs.

| What could go wrong [1] | How we would notice early [1] | What we would do instead [1] | Did it happen? What we did |
|---|---|---|---|
| Vista access or build environment blocks testing | Test CPU/GPU access and code on Vista by Sept. 29 | Seek Lonestar6 GPU access; continue CPU tests during delays. | **Partly.** Vista remained the target. The build uses the intended libgomp, and profiling uses the matching HPC SDK path. |
| Preparation, transfers, or GPU execution limit speedup | Initial timings in October; CPU scaling and component measurements by Nov. 20 | Tune the largest cost; report achieved speedups and explain missed targets without weakening the reference. | **Yes.** Parallelizing preparation took the largest scene over the target. Later register tuning shortened the kernel and increased the remaining layout share. |
| Rendering errors or approximations pass casual inspection | From October integration, run known-case tests and image comparisons; inspect edges and shadows | Fix errors or disable approximations; retain the verified rendering mode. | **Yes.** Automated comparisons exposed contraction differences. Distant sphere self-shadow speckles were fixed by projecting the hit onto the sphere. |
| Coursework, absences, or queue waits overwhelm Thanksgiving catch-up | Weekly review; require a working renderer and initial measurements by Nov. 20 | Adopt reduced scope by Nov. 20; retain preliminary results if later runs are blocked. | **Partly.** Jobs moved to `gh-dev` when the regular queue backed up. Optional work was cut on Nov 27. |
| Unanticipated CUDA cold-start cost | — | — | **Yes.** Fresh-process measurements exposed startup as the dominant GPU phase. Prepared-frame timing shows the gain from reuse. |

The full 1080p benchmark and camera controls were delivered. The Nov 27 decision cut managed and system memory modes, SAH, Embree, wavefront, clustered scenes and seed-2 measurements. The project added specular and directional lighting, mirror and glass materials, OBJ import and motion demos. [Scope decision](../PLAN.md#decisions)

## 6. Team and process

### 6.1 Who owned what

| Team member | Owned | Evidence |
|---|---|---|
| Jett Vanbrocklin (JWV493) | Camera model, serial BVH, initial Morton LBVH and terrain geometry. | PRs #16, #31, #38, #57 |
| Mikail Sadic (MFS2447) | Visibility and traversal, CUDA backend and integration, Vista verification and benchmarks, final build and kernel tuning. | PRs #38, #65, #66, #75, #101 |
| Arek Plate (AWP688) | Math and Lambert/shadow implementation, timing harness, double-precision oracle and golden regression suite. | PRs #1, #30, #49, #51, #60, #61 |
| Po Han Ai (PA22435) | Input and image IO, deterministic scene generator, CPU tile renderer and image comparator. | PRs #9, #36, #55 |

### 6.2 How we worked

Code reached `dev` through pull requests; only setup and small documentation edits were committed directly. Each PR ran the CPU CI job described in §3. GPU verification was a separate step on the laptop or Vista. Formal GitHub reviews were used mainly on the early interface and component PRs (#9–#40), where one member’s code depended on another’s. GitHub issues tracked longer-running work and decisions, per-member notes recorded handoffs, and the G0–G3 gates marked build, CPU correctness, CUDA parity and measurements. The process loosened after G2. Once the interfaces froze, required peer review was relaxed, and the late profiling, benchmarking and release work was concentrated with Mikail, so most later PRs were merged by their author after CI passed. The planned `dev`-to-`main` merges at check-ins did not happen, so `main` receives its first merge with the submission tag. [Workflow](../WORKFLOW.md) · [Roadmap](../ROADMAP.md) · [PR history](https://github.com/Mikail-Sadic-UT/Ray-Tracer/pulls?q=is%3Apr+is%3Amerged)

**Roles.** Each member held all four course roles for the parts they owned.

**Jett Vanbrocklin (JWV493)**

| Role | Contribution and evidence |
|---|---|
| Technical Lead / Architect | Implemented the camera contract and serial median BVH used by both backends (#16, #31). |
| Project Manager | Recorded camera, median and terrain handoffs and tracked the terrain-stub retirement (#57, member log). |
| Concurrency Specialist / Performance Engineer | Built the initial Morton LBVH and implemented recovery limited to over-deep subtrees (#38). |
| Software Engineer / QA Lead | Added camera edge and off-axis checks, builder validation and deep-tree regressions (#16, #38, #40). |

**Mikail Sadic (MFS2447)**

| Role | Contribution and evidence |
|---|---|
| Technical Lead / Architect | Integrated shared traversal and pixel shading with the CPU and CUDA backend interface (#47, #65). |
| Project Manager | Owned CI and integration, documented gates and scope changes, and prepared the report evidence handoff (#95, #100, `WORKFLOW.md`). |
| Concurrency Specialist / Performance Engineer | Completed parallel LBVH refit/layout integration, removed serial work from the builder and tuned the CUDA launch (#38, #75, #101). |
| Software Engineer / QA Lead | Implemented CPU/CUDA verification scripts and found the contraction discrepancy through comparison runs (#65, #66). |

**Arek Plate (AWP688)**

| Role | Contribution and evidence |
|---|---|
| Technical Lead / Architect | Designed shared math and lighting interfaces and supplied the host/device Lambert and hard-shadow code (#1, #24, #49). |
| Project Manager | Tracked timing-schema gaps and the shading handoff in the contract notes, and reviewed the hit interface (#20, #49, #51). |
| Concurrency Specialist / Performance Engineer | Implemented synchronized CUDA component timers, kernel event timing and cold-process aggregation (#51, #54). |
| Software Engineer / QA Lead | Built the double-precision oracle, analytic shading cases and golden regression tests (#49, #60, #61). |

**Po Han Ai (PA22435)**

| Role | Contribution and evidence |
|---|---|
| Technical Lead / Architect | Defined owning scene storage and read-only views, scene file IO, validation and canonical hashes (#9). |
| Project Manager | Reviewed camera IO and tracked CPU tooling integration, remaining handoffs, and stub cleanup (#17, #55, member log). |
| Concurrency Specialist / Performance Engineer | Implemented deterministic OpenMP tiled rendering for the CPU baseline (#36). |
| Software Engineer / QA Lead | Added image-comparison and corruption cases, and checked the CPU integration on macOS (#36, #55). |

### 6.3 Retrospective

The shared contracts and known scenes made separate development possible. Keeping brute-force and analytic checks independent of CPU–GPU parity exposed defects a matching pair alone would miss. The three timing boundaries also made it possible to see a prepared-frame gain even when a fresh launch lost to the CPU.

Several forms of verification depended on the same person and GPU access. On a future project we would assign a primary and backup name to each GPU verification and measurement job, and book a short GPU allocation for both early in the term. We would add an explicit visual sign-off record with scene, device, native resolution and reviewer at the first parity gate. We would run sanitizer smoke cases when the first threaded LBVH and CUDA paths land, and archive their logs with the benchmark data. The cold-start variation also argues for interleaving candidate configurations from the first sweep and collecting per-process startup timings alongside medians.

## 7. Reproducing our results

1. Clone the linked repository and check out the submission tag `final`. The archived Nov 28 final run, profiles and verification record are from `fd4471f`. Later commits change only documentation, the GUI script and the timing summary that `rt_render` prints; the CUDA source differs only in formatting. For an exact historical rerun, check out `fd4471f`, which already contains the archived selection sweep used in step 4.
2. On a Vista Grace Hopper compute node, use `source scripts/tacc/env.sh` and `bash scripts/tacc/build_vista.sh`. The environment script loads `gcc/13.2.0 cuda/13.3 cmake`, and the build uses Release with CUDA architecture 90. Local WSL2 uses the `sm_89` build for the RTX 4070 Laptop GPU. [Build instructions](../BUILD.md)
3. After building, obtain the canonical inputs with `bash scripts/fetch_scenes.sh scenes-v1`, which uses the built `scene_dump` to verify them. The manifest records hashes, the generator recipe and primitive counts. The extra triangle terrain uses `scenes-extra-v1`. Third-party mesh benchmarks require the external assets and preparation steps in the user guide. [Manifest](../../scenes/manifest.json) · [User guide](../USER_GUIDE.md)
4. Create `logs/`. With the project allocation, submit one node and one Slurm task to `gh-dev` for up to two hours. To reproduce the historical final selection, use `sbatch -p gh-dev -t 02:00:00 --export=ALL,PRESET="final profile",FROM="$PWD/docs/data/vista-core-1175084.csv" scripts/tacc/sweep.sbatch`. If using a different allocation, pass its account with `-A`. Use `PRESET="core final profile"` and omit `FROM` to create a new sweep and selection. The batch script runs verification before measurement, and the `profile` preset writes the Nsight Systems and Nsight Compute reports used in §4.4, §4.5 and Appendix C. [Batch script](../../scripts/tacc/sweep.sbatch)
5. Run `python3 docs/report/make_figures.py` with Matplotlib to regenerate the architecture and Figures 1–4 and B1–B2 from the archived CSVs. Run `python3 scripts/tacc/ratios.py docs/data/vista-final-kernel-1176636.csv` for the final ratio table. Use the before and after Nsight text summaries referenced in §4.5 for the optimization evidence.
6. On Dec 6 we rebuilt the `final` tag from a fresh clone on the laptop, following steps 1, 3 and 5 with the laptop build from the build instructions in place of step 2. CTest ran all 358 cases with no failures; one, which only runs on machines without a GPU, was skipped. `verify.sh` reported zero failures on the known and benchmark scenes, and the ratio script reproduced the §4.2 table.

## References

1. Hybrid Ray Tracer team. *Project Proposal, ECE 379K*. September 21, 2026. [Proposal](../Hybrid-Ray-Tracer-Proposal.pdf)
2. Hybrid Ray Tracer team. *Results and archived Vista measurements*. November 27–28, 2026. [Results](../RESULTS.md) · [Raw data](../data/)
3. Tero Karras. “Maximizing Parallelism in the Construction of BVHs, Octrees, and k-d Trees.” *High-Performance Graphics*, 2012. Algorithm reference for the LBVH hierarchy.
4. Sven Woop, Carsten Benthin and Ingo Wald. “Watertight Ray/Triangle Intersection.” *Journal of Computer Graphics Techniques*, 2013. Algorithm reference for the triangle test.
5. Matt Pharr, Wenzel Jakob and Greg Humphreys. *Physically Based Rendering: From Theory to Implementation*, 4th ed., 2023. Chapter 6, intersection and floating-point methods. [Implementation and deviations](../../src/trace/intersect.hpp)
6. NVIDIA. *CUDA C++ Programming Guide*, *Nsight Systems* and *Nsight Compute* documentation. TACC. *Vista User Guide*. Development and profiling references. [Build and profiling setup](../BUILD.md)
7. Melissa O’Neill. “PCG: A Family of Simple Fast Space-Efficient Statistically Good Algorithms for Random Number Generation.” Harvey Mudd College, HMC-CS-2014-0905, 2014. Algorithm reference for the scene generator’s PCG32. [Generator](../../src/scene/pcg32.hpp)
8. Pinned libraries in the build: nlohmann/json (MIT), CLI11 (BSD-3-Clause), stb (MIT or public domain), GoogleTest (BSD-3-Clause). [Dependency versions](../../cmake/RtDependencies.cmake)
9. Third-party models in Appendix B, not redistributed. XYZ RGB Dragon, Stanford 3D Scanning Repository, scanned by XYZ RGB Inc., free for research use with credit, via alecjacobson/common-3d-test-models. *Among Us Map 3D Free* by marcos.driguez, Sketchfab, CC BY 4.0. *interior (20)* by dasy444, Sketchfab Standard license, the house. The crewmate in `map_crew` was a free online download whose source and license were not recorded. [User guide](../USER_GUIDE.md#render-an-obj-mesh)
10. Hybrid Ray Tracer team. *Hybrid Ray Tracer — 15-Minute Presentation* and *Ray tracer check-in*. [Final presentation](https://docs.google.com/presentation/d/1Kx233ZYNsSThlj_SB4t3ZtlRQMgjzH7tfdu19dlq7nk/edit) · [November 12 check-in](https://docs.google.com/presentation/d/1KwEurchauvej9l-7nRoORvEt5uvdNGRytbgvgj-kN2c/edit)

## Appendix A. Benchmark inputs and archived data

The figures and tables in §4 use these canonical scenes.

| Scene | Primitives | Scene hash |
|---|---:|---|
| `bench_10k_s1` | 10,000 | `0x3ca3818aff1c72c3` |
| `bench_100k_s1` | 100,000 | `0xbd57b96b2018047a` |
| `bench_1m_s1` | 1,000,000 | `0x5bfce14a811e3060` |

[Archived CPU sweep](../data/vista-core-1175084.csv) · [Final measurements after launch tuning](../data/vista-final-kernel-1176636.csv) · [Measurements before launch tuning](../data/vista-final-dev-1176602.csv)

## Appendix B. Additional tested workloads

![Prepared-frame times across five 4K scenes and total time for the house walkthrough](figures/figure-b1-extra-workloads.png)

**Figure B1.** Vista GH200, Nov 27, before kernel tuning, `94fadfe`, lit LBVH, B = R = 72 for CPU and B = 72 for CUDA. Stills are medians of five prepared runs. Showcase and green dragon use job 1175611, `c642-072`; the other stills use 1175084, `c642-032`. House totals are one 240-frame pass per backend, 1080p on job 1175084 and 4K on job 1175169 (`4330533`), excluding image writing and video encoding. GPU gains carry over to materials and imported geometry. Third-party models are credited in [9]. The 4K house pass took 55.8 s CPU and 6.0 s CUDA, with all frame pairs byte-identical. [Scene hashes, settings and spreads](../data/vista-extra-1175084.csv) · [Showcase and green dragon](../data/vista-extra-1175611.csv) · [Walkthroughs](../data/vista-extra-walks-1175084.csv)

![Allocation and transfer costs on the laptop and Vista](figures/figure-b2-transfers.png)

**Figure B2.** The same 1M scene (`0x5bfce14a811e3060`), 1080p, lit LBVH, explicit copies, median-run components from five-run Nov 27 sweeps. Laptop is i9-13980HX / RTX 4070 Laptop, WSL2, `f9bdc3a`, B = 8. Vista is Grace / GH200, `94fadfe`, job 1175084, `c642-032`, B = 72. Allocation plus transfers take 11.0 ms on PCIe and 0.76 ms on NVLink-C2C. The laptop T_br point has 14.5% spread, versus 3.3% on Vista. This is a whole-system comparison, since CPU preparation, GPU speed and build-thread counts also differ. [Laptop sweep](../data/laptop-run1-core.csv) · [Vista sweep](../data/vista-core-1175084.csv)

In the laptop’s five-round final run, the best CPU used 24 threads for T_br. CUDA was 2.94× faster for build and render and 7.11× for a prepared frame at 1M. WSL2 and the mix of performance and efficiency cores made the laptop noisier. [Laptop results and repeat run](../RESULTS.md#laptop-run-rtx-4070-laptop-nov-27)

## Appendix C. GPU coalescing counter

The Source Counters section of the archived full `ncu_bench_1m_s1.txt` report for Vista job 1176636 gives 585,680,084 excess theoretical global sectors out of 885,790,205 total (66.1%). This is the single profiled launch of the tuned kernel described in §4.4. The full Nsight Compute and Nsight Systems reports for both builds are archived in the repository. The `profile` preset in §7 step 4 regenerates this diagnostic. [After tuning, job 1176636](../data/vista-profile-full-kernel-1176636/ncu_bench_1m_s1.txt) · [Before tuning, job 1176602](../data/vista-profile-full-dev-1176602/ncu_bench_1m_s1.txt)
