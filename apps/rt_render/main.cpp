/// @file main.cpp
/// @brief rt_render: loads a scene, applies CLI overrides, builds our BVH if the backend needs
/// it, renders, writes the image and AOVs, and optionally writes a results file.
///
/// `--mode app` (default) runs one preparation and one frame and records T_app, from the first
/// statement of main() to the image in host memory. `--mode prepared` records T_br and T_frame
/// with the rt_bench harness: one discarded warm-up, then `--runs` runs of each
/// (BENCHMARKING "Timing quantities"). Image and results files are written after timing, so
/// `write` is in no total.
///
/// `--orbit N --frames DIR` prepares once and renders N frames on one turn around the camera
/// target, writing `DIR/frame_NNNN.png` (for a video) and reporting T_frame over the path.
/// `--path FILE --path-frames N --frames DIR` does the same along a camera path through the
/// waypoints in FILE (see camera/camera_path.hpp).
/// `--lights N` replaces the lights with N copies of light 0 for the light-count sweep.
#include <CLI/CLI.hpp>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "backend.hpp"
#include "bench/harness.hpp"
#include "bench/machine_info.hpp"
#include "bench/results.hpp"
#include "bench/timer.hpp"
#include "bvh/bvh.hpp"
#include "camera/camera_io.hpp"
#include "camera/camera_path.hpp"
#include "core/error.hpp"
#include "cpu/cpu_backend.hpp"
#include "image/image_io.hpp"
#include "scene/hash.hpp"
#include "scene/scene_io.hpp"
#ifdef RT_HAVE_CUDA_BACKEND
#include "bench/gpu_timer.hpp"
#include "gpu/cuda_backend.hpp"
#endif

namespace {

/// Creates the backend named by `--backend`.
/// @throws rt::Error for a backend this build doesn't provide.
std::unique_ptr<rt::Backend> make_backend(const std::string& name) {
    if (name == "cpu") return std::make_unique<rt::CpuBackend>();
#ifdef RT_HAVE_CUDA_BACKEND
    if (name == "cuda") return std::make_unique<rt::CudaBackend>();
#else
    if (name == "cuda") {
        throw rt::Error("rt_render: this build has no cuda backend (configured without CUDA)");
    }
#endif
    throw rt::Error("rt_render: the " + name + " backend is not part of this build");
}

/// Parses the comma-separated `--aov` list into AovFlags.
uint32_t parse_aovs(const std::vector<std::string>& names) {
    uint32_t flags = 0;
    for (const std::string& n : names) {
        if (n == "primid") {
            flags |= rt::AOV_PRIM_ID;
        } else if (n == "lightmask") {
            flags |= rt::AOV_LIGHT_MASK;
        } else {
            throw rt::Error("rt_render: unknown AOV '" + n + "' (expected primid or lightmask)");
        }
    }
    return flags;
}

/// Converts a 3-element CLI value to vec3.
rt::vec3 to_vec3(const std::vector<float>& v) {
    return {v[0], v[1], v[2]};
}

std::array<float, 3> to_array(rt::vec3 v) {
    return {v.x, v.y, v.z};
}

/// Rotates @p p by @p angle radians about the vertical axis through @p center.
/// Computed in double so the result does not depend on contraction settings.
rt::vec3 rotate_about_y(rt::vec3 p, rt::vec3 center, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    const double dx = static_cast<double>(p.x) - center.x;
    const double dz = static_cast<double>(p.z) - center.z;
    return {static_cast<float>(center.x + dx * c + dz * s), p.y,
            static_cast<float>(center.z - dx * s + dz * c)};
}

/// Light-count sweep (BENCHMARKING "Sweeps", L = 1, 2, 4): replaces the scene's lights with
/// @p count copies of light 0, spaced evenly about the world Y axis, each with 1/count of its
/// intensity so the total power stays the same. Light 0 is kept unchanged, so `--lights 1` on
/// a one-light scene renders the same bytes as no override. Recomputes the scene hash.
/// @throws rt::Error if the scene has no light.
void replace_lights(rt::SceneHost& scene, uint32_t count) {
    if (scene.lights.empty()) throw rt::Error("rt_render: --lights needs a scene with a light");
    const rt::Light base = scene.lights[0];
    scene.lights.assign(count, base);
    const float share = 1.0f / static_cast<float>(count);
    constexpr double kTwoPi = 6.283185307179586;
    for (uint32_t i = 0; i < count; ++i) {
        rt::Light& light = scene.lights[i];
        if (i != 0)
            light.pos_or_dir = rotate_about_y(base.pos_or_dir, {0, 0, 0}, kTwoPi * i / count);
        if (count != 1) {
            light.intensity = {base.intensity.x * share, base.intensity.y * share,
                               base.intensity.z * share};
        }
    }
    scene.hash = rt::scene_hash(scene.view());
}

/// Camera @p index of @p count on one turn around the camera target, starting at @p cam.
rt::Camera orbit_camera(const rt::Camera& cam, uint32_t index, uint32_t count) {
    rt::Camera out = cam;
    constexpr double kTwoPi = 6.283185307179586;
    if (index != 0)
        out.position = rotate_about_y(cam.position, cam.look_at, kTwoPi * index / count);
    return out;
}

/// The `generator.command` that `rt_gen` recorded in @p path, or empty for a hand-written scene.
/// `SceneHost` doesn't keep it (CONTRACT_NOTES W11), so the JSON is read a second time.
std::string generator_command(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const nlohmann::json doc = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
    if (!doc.is_object()) return {};
    const auto gen = doc.find("generator");
    if (gen == doc.end() || !gen->is_object()) return {};
    const auto cmd = gen->find("command");
    return cmd != gen->end() && cmd->is_string() ? cmd->get<std::string>() : std::string{};
}

/// Prints one run set's summary to stderr.
void report(const char* name, const rt::RunSet& set) {
    std::cerr << "  " << name << ": median " << set.stats.median_ms << " ms (min "
              << set.stats.min_ms << ", max " << set.stats.max_ms << ", spread " << set.stats.spread
              << ", " << set.runs.size() << " runs)\n";
}

}  // namespace

int main(int argc, char** argv) {
    // T_app starts here (BENCHMARKING "Timing quantities").
    const rt::WallTimer total;
    try {
        rt::Timings startup;
        CLI::App app{"Render a scene with one of the ray-tracer backends"};
        std::string scene_path, backend_name = "cpu", bvh_name = "median", shade_name = "lit";
        std::string pipeline = "mega";
        std::string out_png, out_pfm, results_path, mode = "app";
        std::vector<std::string> aov_names;
        int build_threads = 1, render_threads = 1, runs = 5;
        uint32_t width = 0, height = 0, max_leaf_size = 4, num_lights = 0, orbit = 0;
        std::string frames_dir, path_file;
        uint32_t path_frames = 0;
        std::vector<float> cam_pos, cam_look;
        float cam_vfov = 0.0f;
        {
            const rt::ScopedTimer args_timer(startup.args);
            app.add_option("--scene", scene_path, "Version 2 scene JSON file")->required();
            app.add_option("--backend", backend_name, "Renderer")
                ->check(CLI::IsMember({"cpu", "cuda", "embree", "optix"}))
                ->capture_default_str();
            app.add_option("--pipeline", pipeline, "CUDA pipeline (--backend cuda only)")
                ->check(CLI::IsMember({"mega", "wavefront"}))
                ->capture_default_str();
            app.add_option("--bvh", bvh_name, "Our BVH builder; none = brute force (testing only)")
                ->check(CLI::IsMember({"none", "median", "lbvh", "sah"}))
                ->capture_default_str();
            app.add_option("--max-leaf-size", max_leaf_size, "BVH leaf size limit")
                ->check(CLI::PositiveNumber)
                ->capture_default_str();
            app.add_option("--build-threads", build_threads, "Preparation threads (B)")
                ->check(CLI::PositiveNumber)
                ->capture_default_str();
            app.add_option("--render-threads", render_threads, "Render threads (R)")
                ->check(CLI::PositiveNumber)
                ->capture_default_str();
            app.add_option("--width", width, "Override the camera width")
                ->check(CLI::PositiveNumber);
            app.add_option("--height", height, "Override the camera height")
                ->check(CLI::PositiveNumber);
            app.add_option("--cam-pos", cam_pos, "Override the camera position (x y z)")
                ->expected(3);
            app.add_option("--cam-look", cam_look, "Override the camera target (x y z)")
                ->expected(3);
            app.add_option("--cam-vfov", cam_vfov, "Override the vertical field of view (degrees)");
            app.add_option("--shade", shade_name, "Shading policy")
                ->check(CLI::IsMember({"lit", "normal"}))
                ->capture_default_str();
            app.add_option("--mode", mode,
                           "app: one cold pass, records T_app; prepared: records T_br and T_frame")
                ->check(CLI::IsMember({"app", "prepared"}))
                ->capture_default_str();
            app.add_option("--runs", runs, "Measured runs of T_br and T_frame (--mode prepared)")
                ->check(CLI::PositiveNumber)
                ->capture_default_str();
            app.add_option("--lights", num_lights,
                           "Replace the lights with N copies of light 0 on a ring about the Y "
                           "axis, each with 1/N of its intensity (light-count sweep)")
                ->check(CLI::Range(1u, 32u));
            auto* frames_opt = app.add_option("--frames", frames_dir,
                                              "Directory for the --orbit or --path frame PNGs");
            app.add_option("--orbit", orbit,
                           "Prepare once, then render N frames on one turn around the camera "
                           "target; reports T_frame over the path")
                ->check(CLI::Range(1u, 100000u))
                ->needs(frames_opt);
            auto* path_opt = app.add_option(
                "--path", path_file,
                "Camera path JSON (waypoints with position, look_at, optional vfov_deg); "
                "renders --path-frames frames along it, from the first waypoint to the last");
            path_opt->needs(frames_opt);
            app.add_option("--path-frames", path_frames, "Number of frames along --path")
                ->check(CLI::Range(2u, 100000u))
                ->needs(path_opt);
            auto* pfm_opt = app.add_option("--pfm", out_pfm, "Write linear RGB PFM");
            app.add_option("--aov", aov_names, "AOVs written next to the PFM: primid,lightmask")
                ->delimiter(',')
                ->needs(pfm_opt);
            app.add_option("--out", out_png, "Write an sRGB PNG");
            app.add_option("--results", results_path, "Write a results file (INTERFACES §8)");
            CLI11_PARSE(app, argc, argv);
            if (mode == "app" && app.count("--runs") != 0) {
                throw rt::Error("rt_render: --runs applies only to --mode prepared");
            }
            if (backend_name != "cuda" && app.count("--pipeline") != 0) {
                throw rt::Error("rt_render: --pipeline applies only to --backend cuda");
            }
            if (orbit != 0 && app.count("--path") != 0) {
                throw rt::Error("rt_render: --orbit and --path are separate camera modes");
            }
            if (app.count("--path") != 0 && app.count("--path-frames") == 0) {
                throw rt::Error("rt_render: --path requires --path-frames");
            }
            const bool frame_mode = orbit != 0 || app.count("--path") != 0;
            if (frame_mode && (app.count("--mode") != 0 || app.count("--runs") != 0 ||
                               app.count("--results") != 0 || app.count("--pfm") != 0 ||
                               app.count("--out") != 0)) {
                throw rt::Error(
                    "rt_render: --orbit and --path write only frame PNGs; they do not combine "
                    "with --mode, --runs, --results, --pfm or --out");
            }
            if (!frame_mode && app.count("--frames") != 0) {
                throw rt::Error("rt_render: --frames applies only to --orbit and --path");
            }
            if (pipeline == "wavefront") {
                throw rt::Error("rt_render: --pipeline wavefront is Extension E5, not implemented");
            }
        }

        rt::SceneHost scene;
        {
            const rt::ScopedTimer load_timer(startup.load);
            scene = rt::load_scene(scene_path);
        }

        // Effective camera and settings: JSON values, then CLI overrides, then validation.
        rt::Camera& cam = scene.camera;
        std::vector<std::string> overridden;
        if (width != 0) {
            cam.width = width;
            overridden.push_back("width");
        }
        if (height != 0) {
            cam.height = height;
            overridden.push_back("height");
        }
        if (!cam_pos.empty()) {
            cam.position = to_vec3(cam_pos);
            overridden.push_back("position");
        }
        if (!cam_look.empty()) {
            cam.look_at = to_vec3(cam_look);
            overridden.push_back("look_at");
        }
        if (app.count("--cam-vfov") != 0) {
            cam.vfov_deg = cam_vfov;
            overridden.push_back("vfov_deg");
        }
        if (num_lights != 0) replace_lights(scene, num_lights);
        const uint32_t aovs = parse_aovs(aov_names);
        // load_scene() validated everything else; overrides change only the camera, and the
        // AOV choice only the light limit. A full second validate_scene() pass cost ~0.4 s
        // of T_app at 1M primitives (#67).
        rt::validate_camera(cam);
        // A camera path replaces position, look-at point and field of view each frame; it takes
        // `up` and the resolution from the camera above. Every frame is checked now, before the
        // expensive preparation, so a bad waypoint fails at once.
        std::vector<rt::Camera> path_cameras;
        if (!path_file.empty()) {
            const rt::CameraPath path = rt::load_camera_path(path_file, cam.vfov_deg);
            for (uint32_t i = 0; i < path_frames; ++i) {
                path_cameras.push_back(path.at(cam, static_cast<double>(i) / (path_frames - 1)));
            }
        }
        if ((aovs & rt::AOV_LIGHT_MASK) != 0) rt::validate_light_mask_limit(scene);
        const rt::RenderSettings settings{
            cam.width, cam.height, aovs,
            shade_name == "normal" ? rt::ShadeMode::Normal : rt::ShadeMode::Lit};

        std::unique_ptr<rt::Backend> backend = make_backend(backend_name);
        const bool cuda = backend_name == "cuda";
#ifdef RT_HAVE_CUDA_BACKEND
        // Context creation lands in `cuda_init` (T_app only), not in the first alloc or launch.
        if (cuda) {
            try {
                startup.cuda_init = rt::cuda_init_ms();
            } catch (const rt::Error&) {
                // Name a missing GPU or a missing driver the same way, so callers (and the
                // ctest probe) can tell "no device" from a broken setup (#73). A driver that
                // is too old still throws from cuda_device_available().
                if (!rt::cuda_device_available())
                    throw rt::Error(
                        "rt_render: --backend cuda: no CUDA-capable device is detected (no GPU, "
                        "no NVIDIA driver, or CUDA_VISIBLE_DEVICES is empty)");
                throw;
            }
        }
#endif
        const bool use_bvh = backend->needs_bvh() && bvh_name != "none";
        rt::BvhParams params;
        params.method = bvh_name == "lbvh"  ? rt::BvhMethod::LBVH
                        : bvh_name == "sah" ? rt::BvhMethod::SAH
                                            : rt::BvhMethod::Median;
        params.max_leaf_size = max_leaf_size;
        params.threads = build_threads;

        rt::Bvh bvh;
        rt::Image image;
        // One preparation and one frame: build the BVH, prepare, render. T_br starts here.
        const auto build_and_render = [&](const rt::Camera& camera, rt::Timings& t) {
            if (use_bvh) bvh = rt::build_bvh(scene.view(), params, t);
            const rt::PrepareInput input{&scene,        use_bvh ? &bvh : nullptr, settings,
                                         build_threads, render_threads,           rt::MemConfig{}};
            backend->prepare(input, t);
            backend->render(camera, image, t);
        };
        // Share the endpoint of T_br and T_app, before writing any image files.
        const auto first_pass = [&](const rt::Camera& camera, rt::Timings& t) {
            const double start_ms = total.elapsed_ms();
            build_and_render(camera, t);
            const double app_ms = total.elapsed_ms();
            return std::pair{app_ms - start_ms, app_ms};
        };

        if (orbit != 0 || !path_cameras.empty()) {
            const uint32_t frame_count = orbit != 0 ? orbit : path_frames;
            rt::Timings prep;
            const rt::Camera first_camera =
                orbit != 0 ? orbit_camera(cam, 0, orbit) : path_cameras.front();
            // Warm up with frame 0. The path statistics still measure all frames after warm-up.
            const auto [br_ms, app_ms] = first_pass(first_camera, prep);
            std::filesystem::create_directories(frames_dir);
            std::vector<double> totals;
            for (uint32_t i = 0; i < frame_count; ++i) {
                const rt::Camera frame_cam =
                    orbit != 0 ? orbit_camera(cam, i, orbit) : path_cameras[i];
                const rt::RunSet one = rt::measure_frame(
                    rt::HarnessOptions{0, 1},
                    [&](rt::Timings& t) { backend->render(frame_cam, image, t); });
                totals.push_back(one.runs[0].total_ms);
                char name[32];
                std::snprintf(name, sizeof name, "frame_%04u.png", i);
                rt::write_png((std::filesystem::path(frames_dir) / name).string(), image);
            }
            const rt::RunStats stats = rt::summarize(totals);
            backend->release();
            std::cerr << "rt_render: " << backend->name() << ", bvh " << bvh_name << ", "
                      << cam.width << 'x' << cam.height << ", " << shade_name << ", lights "
                      << scene.lights.size() << ", B=" << build_threads << " R=" << render_threads
                      << (orbit != 0 ? ", orbit " : ", path ") << frame_count << " frames -> "
                      << frames_dir << '\n';
            std::cerr << "  T_br " << br_ms << " ms\n"
                      << "  T_app " << app_ms << " ms\n"
                      << "  args " << startup.args << " ms, load " << startup.load << " ms\n";
            if (cuda) std::cerr << "  cuda_init " << startup.cuda_init << " ms\n";
            std::cerr << "  preparation: bounds " << prep.bounds << " ms, build " << prep.build
                      << " ms, layout " << prep.layout << " ms, convert " << prep.convert
                      << " ms, alloc " << prep.alloc << " ms, upload " << prep.upload << " ms\n";
            std::cerr << "  T_frame over the path: median " << stats.median_ms << " ms (min "
                      << stats.min_ms << ", max " << stats.max_ms << ", spread " << stats.spread
                      << ", " << totals.size() << " frames, total "
                      << std::accumulate(totals.begin(), totals.end(), 0.0) << " ms)\n";
            return 0;
        }

        rt::ResultsDoc doc;
        double first_br_ms = 0;
        if (mode == "app") {
            rt::Timings t = startup;
            const auto [br_ms, app_ms] = first_pass(cam, t);
            first_br_ms = br_ms;
            doc.app = rt::make_app_record(app_ms, t);
        } else {
            rt::HarnessOptions options;
            options.runs = runs;
            // The reset is untimed: release() and dropping the BVH would otherwise land in
            // T_br as unattributed time, because prepare() releases first.
            doc.build_and_render = rt::measure_build_and_render(
                options,
                [&] {
                    backend->release();
                    bvh = rt::Bvh{};
                },
                [&](rt::Timings& t) { build_and_render(cam, t); });
            // The last T_br run left the backend prepared; T_frame reuses that preparation.
            doc.frame =
                rt::measure_frame(options, [&](rt::Timings& t) { backend->render(cam, image, t); });
        }
        // Components to print: the T_app run, or the T_br run whose total is the median.
        const rt::Timings& shown =
            doc.app ? doc.app->components
                    : doc.build_and_render->runs[doc.build_and_render->stats.median_run_index]
                          .components;

        // PFM and AOVs first, so an image with non-finite pixels still leaves the files that
        // diagnose it before write_png rejects it (INTERFACES §2 "Image").
        if (!out_pfm.empty()) {
            rt::write_pfm(out_pfm, image);
            rt::write_aovs(out_pfm, image);
        }
        if (!out_png.empty()) rt::write_png(out_png, image);
        if (out_pfm.empty() && out_png.empty()) {
            std::cerr << "warning: no --out or --pfm given; the image was not saved\n";
        }

        if (!results_path.empty()) {
            doc.machine = rt::collect_machine_info();
#ifdef RT_HAVE_CUDA_BACKEND
            if (cuda) rt::fill_gpu_machine_info(doc.machine);
#endif
            doc.build = rt::collect_build_info();
            doc.scene.json = scene_path;
            doc.scene.hash = scene.hash;
            doc.scene.generator_command = generator_command(scene_path);
            doc.scene.num_spheres = static_cast<uint32_t>(scene.spheres.size());
            doc.scene.num_triangles = static_cast<uint32_t>(scene.triangles.size());
            doc.scene.num_primitives = doc.scene.num_spheres + doc.scene.num_triangles;
            doc.scene.num_lights = static_cast<uint32_t>(scene.lights.size());
            rt::ConfigInfo& c = doc.config;
            c.backend = backend->name();
            c.pipeline = cuda ? pipeline : "none";  // only CUDA has mega / wavefront (C10, E5)
            c.bvh = bvh_name;
            c.max_leaf_size = max_leaf_size;
            c.build_threads = build_threads;
            c.render_threads = render_threads;
            c.width = cam.width;
            c.height = cam.height;
            if (aovs & rt::AOV_PRIM_ID) c.aovs.push_back("primid");
            if (aovs & rt::AOV_LIGHT_MASK) c.aovs.push_back("lightmask");
            c.camera = {to_array(cam.position), to_array(cam.look_at), to_array(cam.up),
                        cam.vfov_deg, overridden};
            c.query = use_bvh ? "bvh" : "brute";
            c.shade = shade_name;
            if (use_bvh) {
                doc.bvh_stats = rt::BvhStatsInfo{bvh.stats.nodes, bvh.stats.leaves, bvh.stats.depth,
                                                 bvh.stats.fallbacks, bvh.stats.sah_cost};
            }
            doc.image.path = !out_png.empty() ? out_png : out_pfm;
            doc.image.rgb_hash = rt::hash_rgb(image.rgb.data(), image.rgb.size());
            rt::write_results(results_path, doc);
        }
        backend->release();

        std::cerr << "rt_render: " << backend->name() << ", bvh " << bvh_name << ", " << cam.width
                  << 'x' << cam.height << ", " << shade_name << ", lights " << scene.lights.size()
                  << ", B=" << build_threads << " R=" << render_threads << ", mode " << mode
                  << '\n';
        if (use_bvh) {
            std::cerr << "  bvh: " << bvh.stats.nodes << " nodes, " << bvh.stats.leaves
                      << " leaves, depth " << bvh.stats.depth << '\n';
        }
        if (doc.app) {
            std::cerr << "  T_app " << doc.app->total_ms << " ms (unattributed "
                      << doc.app->unattributed_ms << " ms)\n";
            std::cerr << "  T_br " << first_br_ms << " ms\n";
        } else {
            report("T_br", *doc.build_and_render);
            report("T_frame", *doc.frame);
        }
        std::cerr << "  args " << startup.args << " ms, load " << startup.load << " ms, bounds "
                  << shown.bounds << " ms, build " << shown.build << " ms, layout " << shown.layout
                  << " ms, render " << shown.render << " ms\n";
        if (cuda) {
            std::cerr << "  cuda_init " << startup.cuda_init << " ms, alloc " << shown.alloc
                      << " ms, upload " << shown.upload << " ms, render_kernel "
                      << shown.render_kernel << " ms, download " << shown.download << " ms\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
