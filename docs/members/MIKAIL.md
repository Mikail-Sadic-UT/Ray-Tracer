# Mikail Sadic (Member 2)

## Start here

**You build:** the build system and CI, ray-primitive intersection and BVH traversal (GPU visibility), the backend interface, and the CUDA renderer (`DeviceScene` + megakernel). You also handle Vista: verification, batch scripts, and the node-hour log. You also track milestones and update the [status table](../ROADMAP.md#status) weekly.

**Read first, in order:**
1. [INTERFACES §5 Intersection and traversal](../INTERFACES.md#5-intersection-and-traversal) (your contract)
2. [INTERFACES §7 Backend interface](../INTERFACES.md#7-backend-interface) and [owning storage vs views](../INTERFACES.md#owning-storage-vs-views) (`DeviceScene` is yours)
3. [INTERFACES §6 tracing queries and pixel result](../INTERFACES.md#tracing-queries) (what your kernel calls)
4. [INTERFACES §3 node layout](../INTERFACES.md#node-layout-frozen) (what you traverse)
5. [BUILD.md](../BUILD.md) and [REPO_SKELETON.md](../REPO_SKELETON.md) (you create these files)

**First three tasks:**
1. Repo skeleton files: root CMake with a CPU-only fallback, CI, PR template, `hello_cuda` running on the laptop and a Vista GH node. Record the working GCC + CUDA pair (by Oct 30).
2. Intersection (watertight triangle, stable sphere) + `brute_closest` / `brute_any` (by Oct 30).
3. GPU smoke image: `render_pixel<BruteQuery, NormalShading>` in a CUDA kernel (~Nov 3).

**You hand off:**

| What | To | When | Contract |
|---|---|---|---|
| Building repo + CI | Everyone | Oct 30 | [BUILD.md](../BUILD.md) |
| `intersect_*`, `brute_*`, `Hit`, `BruteQuery` | Po (first CPU image), Arek (shadow tests) | Oct 30 (landed: `Hit` #20; intersection, `brute_*`, and `BruteQuery` #21) | §5, §6 |
| `render_pixel` ([ROADMAP blocker 3](../ROADMAP.md#start-now-check-and-cross-owner-blockers-oct-28)) | Po (CPU loop), megakernel | Landed (#33: `shade/render_pixel.hpp`) | §6 |
| `traverse_closest` / `traverse_any`, `BvhQuery` | Po (CPU backend), Arek | Nov 6 (landed: `trace/traverse.hpp`, #46) | §5, §6 |
| `Backend` interface, `rt_render` CLI | Everyone | Nov 6 (landed, #47: `backend.hpp`, `CpuBackend`, `rt_render --backend cpu`; S4 removed, #55) | §7 |
| CUDA megakernel backend | Everyone (GPU results) | Nov 13 (landed: `gpu/`, `rt_render --backend cuda`; verified on the laptop and Vista, Nov 13) | §7 |
| sbatch sweep scripts | Everyone (measurements) | Nov 13 (landed and run on Vista: `scripts/tacc/`) | [BENCHMARKING](../BENCHMARKING.md#sweeps) |

**You depend on:**

| What | From | Until it lands, use |
|---|---|---|
| `vec3`, `Ray`, `AABB`, slab test | Arek (landed) | Nothing |
| `Scene` view | Po (landed, `scene/scene.hpp`) | Nothing |
| `Timings` | Arek (struct landed, #22) | Nothing: `DeviceScene::upload` and `Backend::prepare` take `Timings&` |
| `Bvh` | Jett (median builder landed, #31) | Nothing |
| `shade_hit` | Arek (Nov 6) | `NormalShading` |

**Done means:** BVH traversal gives identical hits to brute force (same `prim`, bit-identical `t`) on random rays. GPU vs CPU passes `rt_compare` on the known scenes and `bench_100k`, on both machines. Repeated GPU runs are bit-identical.

### Agent brief

Paste this into your coding agent along with `docs/INTERFACES.md`:

```text
You are implementing intersection, traversal, the backend interface, and the CUDA backend for a
C++17/CUDA ray tracer.
Read docs/members/MIKAIL.md and docs/INTERFACES.md sections 5 and 7, plus "Owning storage vs
views", "Tracing queries", and "Pixel result". The contract is authoritative; follow it exactly.
Layout: docs/REPO_SKELETON.md. Build and toolchain: docs/BUILD.md.

Scope (only edit these): CMakeLists.txt, cmake/, .github/, src/trace/, src/backend.hpp, src/gpu/
(not wavefront/), apps/rt_render/, apps/hello_cuda/, scripts/tacc/, and tests for these.
Build: see docs/BUILD.md for the pinned GCC + CUDA pair. A CPU-only build must always work.

Standing rules:
- Conventions: INTERFACES section 0 (names, includes, errors, Doxygen comments, CMake targets).
- Device-callable code is header-inline (RT_HOSTDEV / RT_INLINE), with no -rdc. float only, no
  fast-math (see "General rules" at the top of INTERFACES.md for the one double exception).
- Workflow: docs/WORKFLOW.md. Check open issues first. If you have no issue, nothing to review,
  and are blocked, tell the user to notify the group chat (WORKFLOW.md "When you're out of
  work"). Commits are kernel style and signed off (`git commit -s`).
- Before you start: `git fetch origin`, make sure `dev` is current (`git switch dev && git pull
  --ff-only`), and branch from `origin/dev`. Merge `dev` again before opening the PR.
- Assign yourself to the PR when you open it and to an existing tracking issue, if any.
- Create issues only when useful for bugs, larger/high-risk work, coordination, or durable
  tracking. Small self-contained PRs do not need an issue. Open ready for review by default;
  use draft for unfinished work and explain what remains.
- Make the docs update the last commit of the PR: your member file (docs/members/<you>.md) with
  the Deliverables and hand-off rows that changed, the "You depend on" rows that landed, and this
  week's contribution log row, plus any ROADMAP status, stub register, or CONTRACT_NOTES rows the
  PR changes.
- At the start of a session, run the environment check in WORKFLOW.md "Development environment".
  If the machine doesn't match, warn the user once (never block) and add the `Developed-on:` /
  `Needs-check:` trailers to your commits.
- Stubs and local workarounds: mark each with `// STUB(S<n>, <owner>): remove when <x> lands (#<issue>)`
  and add a row to the ROADMAP.md stub register in the same PR (WORKFLOW.md "Stubs and local
  workarounds").
- If the interface looks wrong or incomplete, do not change it locally. Stop and write a short
  note proposing the change.

Before you finish, double-check against:
- INTERFACES section 5 "Frozen rules" (hit acceptance, tie-breaks, triangle and sphere tests,
  traversal stack and overflow).
- INTERFACES section 7 (prepare/render split, what is timed where).
- docs/BENCHMARKING.md "Quality protocol" for the identical-hits and bit-identical checks.

Work in the order of "First three tasks" and the Deliverables table in docs/members/MIKAIL.md.
```

## Deliverables

| When | Deliverable | Size |
|---|---|---|
| Oct 27 | Review INTERFACES §5, §7 and sign off | S |
| Oct 30 | Repo skeleton files, CMake, CI, `hello_cuda` on laptop + GH node; toolchain pair recorded in BUILD.md | M |
| Oct 30 | Intersection + brute force | M |
| Oct 30 | `render_pixel` in `shade/render_pixel.hpp`, with host and device tests (landed, #33) | S |
| ~Nov 3 | GPU smoke image (CUDA test kernel #33; production path with C10) | S |
| Nov 6 | Traversal (`BvhQuery`) (landed, #46: byte-identical to brute force on host and device) | M |
| Nov 6 | `Backend` interface (`backend.hpp`), CPU/CUDA dispatch in `rt_render` (CPU landed, #47; CUDA landed with C10) | M |
| Nov 13 | `DeviceScene` (explicit) + megakernel (landed, Vista verified); sweep sbatch scripts and node-hour helper (landed, run on Vista); node-hour log (rows still to add) | M |
| Nov 18 | GPU profiling (`-Xptxas -v`, Nsight) (`scripts/tacc/profile.sh` landed, laptop profile done; Vista run next; #70 and [PLAN.md](../PLAN.md)) | M |
| Weekly | Status table in [ROADMAP](../ROADMAP.md#status), weekly meeting | S |
| Later | E1 memory modes (after G2); E5 trace kernels (after G3); OptiX (stretch) | |

## Risks

| Risk | Mitigation |
|---|---|
| Front-loaded first week | Keep the CMake minimal; intersection is small and fully specified |
| Traversal is on the critical path | `brute_*` ships first with the same rules, so others aren't blocked |
| CUDA/GCC pair unsupported on Vista | Check NVIDIA's host-compiler table for the exact CUDA version; try module pairs early |
| Wrong OpenMP runtime on Vista | `ldd` check in [BUILD.md](../BUILD.md#vista-setup) |

## References

PBRT v4 Ch. 6 (watertight test); Woop et al. 2013; Aila & Laine 2009 (GPU traversal); CUDA Programming Guide (local memory, unified memory); TACC Vista user guide.

## Contribution log

| Week | Work done | PRs / issues | Hours |
|---|---|---|---|
| Oct 24–30 | | | |
| Nov 1–7 | Clarified INTERFACES §8: `render_kernel` is reported in a per-run `diagnostics` object, outside `components` and the totals (resolves W5). Reviewed and merged Arek's `NormalShading` and robust `normalize()` PRs | #24, #28, #29 | |
| Nov 8–14 | Reviewed and finished #30 (subnormal slab test; found a GCC 13 range-analysis miscompile, replaced the double fallback with float division, coordinate bound) and #31 (median BVH: validator signature, outward sphere bounds, tests). Fixed GCC 13 warnings and scene IO error messages and float output for Po's #11, #12. Wrote `render_pixel` with host tests and a CUDA test that matches the CPU image. Wrote BVH traversal and `BvhQuery`, sharing the per-primitive step with brute force. Tested them against brute force (byte-identical hits, including ties across leaves), on the host and in a CUDA kernel, plus a stack-overflow test. Recorded the overflow-flag gap as CONTRACT_NOTES W8. Wrote `backend.hpp`, a `CpuBackend` around Po's tile loop (Po to review), and `rt_render --backend cpu`. Its output is byte-identical to `scene_dump --render-normal`, and BVH output is byte-identical to brute force at any thread count. Made the CUDA device tests skip instead of fail when no GPU is visible. Reviewed, fixed up and merged #36, #40, #49 and #51, running the GPU checks their authors couldn't. `CpuBackend` renders `--shade lit` through `LitShading`. Wired `rt_render --mode app\|prepared`, `--runs` and `--results` to `rt_bench`. Generated the canonical benchmark scenes on the laptop (two byte-identical runs), published them as release `scenes-v1`, and wrote `scenes/manifest.json`, closing the last G1 item. Added the README CPU build/render quick start and a linked user guide covering current tools, options, timing, CUDA tests, and troubleshooting. Updated the schedule after the team decision: no check-in 3 or automatic Nov 13 scope cut; scope reviews account for progress and break availability. Clarified optional issue tracking and ready-for-review PR defaults. Finished #38 review: parallel Karras hierarchy, acq_rel refit, deterministic parallel layout, scattered-slot recovery, and CPU/CUDA/CLI regressions; validated 1M scenes at 1/8/72 threads. Wrote C10: `DeviceScene` and the CUDA megakernel backend (`rt_gpu`), `rt_render --backend cuda --pipeline mega`, `test_gpu` and a CUDA CLI test. Traced the CPU/GPU `rt_compare` failures on `bench_100k`/`bench_1m` to FMA contraction differing between GCC and nvcc, and turned contraction off project-wide; CPU and GPU images are now byte-identical on all benchmark scenes, with the tolerances unchanged. Wrote C12: `scripts/tacc/sweep.py` presets and merged CSV, `verify.sh` for the G2 checks, `sweep.sbatch`, Vista env/build helpers, and `node_hours.sh`; ran `g2` and `verify.sh` on the laptop. Ran `verify.sh`, the `g2` and `core` sweeps on Vista (G2 met): CPU and GPU byte-identical on all benchmark scenes, first Vista ratios and the build-scaling finding in `docs/RESULTS.md`, `ratios.py` to summarize a sweep | #38, #37, #64, #30, #31, #11, #12, #27, #33, #26, #46, #42, #47, #34, #48, #36, #40, #49, #51, #53, #56, #35 | — |
| Nov 15–23 | Merged #65 (`DeviceScene`, CUDA megakernel backend, `rt_render --backend cuda`, contraction off project-wide so CPU and GPU images are byte-identical) and #66 (Vista sweep, verification and node-hour scripts, first Vista results in RESULTS.md). Re-ran both on the laptop before merging: CUDA build with no warnings, ctest 305/305, CPU vs CUDA byte-identical on `bench_10k/100k/1m` with median and LBVH, `verify.sh`, `sweep_py`. Froze INTERFACES.md at v1.0 and added INTERFACE_CHANGES.md; added a post-G2 note relaxing the workflow rules and a living PLAN.md Added per-stage LBVH timing and parallelized the serial LBVH stages (centroids, Morton codes, radix sort, scratch first touch, leading-zero count), with output bytes unchanged; on the laptop 1M preparation at B = 24 went from 111 to 29 ms and CUDA T_br from 137 to 63 ms. Confirmed the T_app unattributed time was `validate_scene` and removed it (450 to 0.04 ms). Made device tests skip without an NVIDIA driver. Landed IC2 (overflow flag in `BvhQuery`, closes W8) and IC3 (`AABB::empty()`). Thread sweeps now run at every size. Reran `verify.sh` and the 46-point `core` sweep on Vista (job 1164735, commit 13321a5): ctest 307/307, CPU and CUDA byte-identical, GPU T_br at 1M 53.8 → 16.4 ms and CPU*/GPU* 1.46× → 2.40×, so all three target ratios are met at 1M. Added `rt_render --lights N` and the `lights` sweep preset for the light-count sweep (CPU and CUDA byte-identical with 4 lights at 1M; `ratios.py` keeps light variants out of CPU\*/GPU\*), and `rt_render --orbit N --frames DIR` plus `scripts/make_video.sh` for camera-path T_frame and presentation videos (#76). Landed E2: Blinn-Phong highlights and directional lights with a deterministic `spec_pow` so CPU and GPU stay byte-identical, directional lights in scene JSON (IC4, closes W3), the `known_specular` scene and golden, and an independent oracle case (#77). Added mirror reflections (`MAT_MIRROR`, up to 4 bounces, IC5) with CPU and GPU still byte-identical, the `known_mirror` scene and golden, and an oracle case (#78). Added colored glass (`MAT_GLASS`: Fresnel reflection and refraction, color absorption, IC6) on a shared bounce stack with mirrors, still byte-identical between CPU and GPU, with the `known_glass` scene and golden and an independent recursive oracle (#79). Added tinted shadows through glass (IC7), fixed absorption to measure between surface points, and the `known_showcase` scene with every material and its orbit video (#80). Let `sweep.sbatch` run several presets in one allocation (#81). Fixed self-shadow speckles on distant sphere tops in the lit benchmark renders: sphere hit points are now projected onto the sphere, so shadow rays clear it (63 false-shadow pixels at 10K, none left; goldens regenerated) (#82). Found and fixed a CPU/GPU mismatch for fields of view other than 45 degrees: `tanf` rounds differently in glibc and CUDA, so `camera_ray` now uses a deterministic `tan_det`, with a device test that compares host and GPU bit for bit. Added `scripts/bake_glb.py`, a texture baker for glb models, and `glb2obj.py --group-by material`. Added camera paths (`rt_render --path`, a waypoint spline for walkthrough videos). Added E6 `obj2bin`: an OBJ reader and mesh placement in `rt_scene`, a template stage scene, and a gold Stanford-dragon orbit video for the slides; CPU and CUDA byte-identical on the 250K-triangle mesh | #65, #66, #67–#73, #4, #75, #70, #76, #77, #78, #79, #80, #81, #82 | — |
| Nov 24–30 | Added `scripts/gui.py`, a Tk front end for `rt_render`: scene picker, resolution, FOV and camera fields, renderer options, stills, orbit and camera-path videos with a frame slider, and a panel with the last run's timings; dark theme with its own title bar under WSLg. Added per-monitor scaling on X11 and WSLg. The timing panel leads with T_br, shows T_app below it, and marks one-time stages and stages shared by CPU and CUDA runs. | — | — |
