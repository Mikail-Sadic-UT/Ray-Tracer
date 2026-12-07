# Hybrid Ray Tracer

ECE 379K project by Jett Vanbrocklin, Mikail Sadic, Arek Plate and Po Han Ai.

A ray tracer for spheres and triangles that splits work between CPU and GPU. The CPU builds the acceleration structure (an LBVH) in parallel with OpenMP. The GPU renders visibility, lighting and hard shadows in a CUDA megakernel. The same renderer also runs on the CPU alone, and the CPU and CUDA images are byte-identical on every benchmark and extra scene.

**Final report:** [docs/report/final-report.pdf](docs/report/final-report.pdf). The submitted version is the `final` tag.

## Results

On a TACC Vista Grace Hopper node, rendering the 1M-primitive benchmark scene at 1920×1080 (build and render, median of five interleaved rounds):

| Comparison | Proposal target | Measured |
|---|---|---|
| Best multicore CPU vs one core | ~10× | 56.7× |
| GPU vs best multicore CPU | ~2× | 2.76× |
| GPU vs one core | ~20× | 157× |

Over a 240-frame camera path through a 2.1M-triangle house, the GPU finished 7.0× faster than 72 CPU threads at 1080p and 9.2× faster at 4K. Reviewers saw no visible differences between CPU and GPU images. Full numbers and methods are in [RESULTS.md](docs/RESULTS.md) and the report.

## Features

- Spheres and triangles, Lambert lighting with point and directional lights, Blinn-Phong highlights and hard shadows.
- Mirror reflections and colored glass with tinted shadows ([`known_showcase`](scenes/known/known_showcase.json) uses all of them).
- Serial median BVH and a parallel LBVH builder.
- CPU rendering on one or many cores, and a CUDA megakernel.
- OBJ mesh import with `obj2bin` ([user guide](docs/USER_GUIDE.md#render-an-obj-mesh)), camera orbits and paths, and video output.
- Validation through analytic tests, a double-precision oracle, BVH against brute force, and image comparison.

## Platforms

| Machine | CPU | GPU |
|---|---|---|
| TACC Vista GH node | Grace, 72 Neoverse-V2 cores | NVIDIA GH200 120GB (Hopper, sm_90), NVLink-C2C |
| Laptop, WSL2 Ubuntu 24.04 | i9-13980HX, 8P + 16E | RTX 4070 Laptop (sm_89), PCIe |

Offline CLI renderer. No native Windows build.

## Quick start

For a full walkthrough of rendering options, scene generation, image comparison and timing, see the **[User guide](docs/USER_GUIDE.md)**.

On WSL2 Ubuntu 24.04, install `g++-13`, CMake 3.28+ and `ninja-build`. Run the commands below from the repository root. Full setup, including CUDA and Vista: [BUILD.md](docs/BUILD.md).

### Compile the CPU renderer

Configure the build, then compile. The first configure downloads the pinned dependencies, so it needs internet access. No GPU or CUDA toolkit is needed for this build.

```bash
cmake -S . -B build-cpu -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-13 \
  -DRT_ENABLE_CUDA=OFF
cmake --build build-cpu -j 8
```

To run the tests:

```bash
ctest --test-dir build-cpu --output-on-failure
```

### Render the two-sphere scene

This uses the CPU renderer, median BVH, lighting and hard shadows, with four render threads:

```bash
mkdir -p out
./build-cpu/apps/rt_render/rt_render \
  --scene scenes/known/known_two_spheres.json \
  --backend cpu --bvh median --shade lit \
  --render-threads 4 \
  --out out/two_spheres.png
```

Open `out/two_spheres.png` to see the red and blue spheres on a floor with shadows. The camera and resolution come from the scene JSON.

Use `--shade normal` to visualize surface directions, or `--width 1920 --height 1080` to override the resolution. `--orbit N --frames DIR` renders N frames around the scene, and `scripts/make_video.sh` turns them into an MP4 ([user guide](docs/USER_GUIDE.md#camera-orbit-and-video)). For a point-and-click version, `python3 scripts/gui.py` opens a window that sets these options, renders, and shows the image and timings ([user guide](docs/USER_GUIDE.md#render-from-a-gui)). See all options with:

```bash
./build-cpu/apps/rt_render/rt_render --help
```

## Documentation

| File | Contents |
|---|---|
| [Final report](docs/report/final-report.pdf) | What we built, correctness, performance analysis, and how to reproduce the results |
| [USER_GUIDE.md](docs/USER_GUIDE.md) | Compile, render, generate scenes, compare images, collect timings, troubleshoot |
| [BUILD.md](docs/BUILD.md) | WSL2 and Vista setup, toolchains, CMake options, flags |
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | Data flow, backend lifecycle, GPU pipeline, CLI |
| [BENCHMARKING.md](docs/BENCHMARKING.md) | Timing definitions, thread settings, sweeps, quality protocol |
| [RESULTS.md](docs/RESULTS.md) | Vista and laptop measurements, profiles, extra benchmarks |
| [INTERFACES.md](docs/INTERFACES.md) | Shared types, numeric rules, file formats and results schema |
