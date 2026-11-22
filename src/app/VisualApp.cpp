#include "app/VisualApp.hpp"

#include "app/CliArgs.hpp"
#include "app/StartupTrace.hpp"
#include "engine/FixedTimestepClock.hpp"
#include "engine/Viewport.hpp"
#include "engine/Camera.hpp"
#include "engine/gl/GlContext.hpp"
#include "engine/gfx/UiAssets.hpp"
#include "engine/gfx/UiFont.hpp"
#include "game/CellPicker.hpp"
#include "game/GameHud.hpp"
#include "game/GameInspector.hpp"
#include "game/GameRenderer.hpp"
#include "game/OrganismInspector.hpp"
#include "game/TerrainMesh.hpp"
#include "harness/FeedbagHarness.hpp"
#include "platform/InputFrame.hpp"
#include "platform/SdlPlatform.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonRain.hpp"
#include "sim/SessionDebugLog.hpp"
#include "sim/SimConfig.hpp"
#include "sim/SimDiagnostics.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <random>
#include <thread>

namespace evolab {

namespace {

void seedPopulation(CellPopulation& cells, const SimConfig& config, const BarrenWorld& world,
                    float cellSize, float heightScale) {
  switch (config.archetype) {
    case SeedArchetype::StemCell:
      cells.seedStemCells(world, cellSize, heightScale, config.camperCount, config.seed);
      break;
    case SeedArchetype::Actuator:
      cells.seedActuatorOrganisms(world, cellSize, heightScale, config.camperCount, config.seed);
      break;
    case SeedArchetype::Camper:
    default:
      cells.seedCampers(world, cellSize, heightScale, config.camperCount, config.seed);
      break;
  }
}

struct ViewportSize {
  int w = 0;
  int h = 0;
};

ViewportSize resolveViewport(const platform::SdlPlatform& platform, int designW, int designH) {
  ViewportSize out;
  platform.windowSize(out.w, out.h);
  if (out.w <= 0 || out.h <= 0) {
    out.w = designW;
    out.h = designH;
  }
  return out;
}

// Windows marks the process "Not Responding" if SDL events are not pumped during GL init.
class StartupEventPump {
public:
  explicit StartupEventPump(platform::SdlPlatform& platform) : platform_(platform) {
    thread_ = std::thread([this]() {
      while (running_.load(std::memory_order_relaxed)) {
        platform_.pumpEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    });
  }

  ~StartupEventPump() {
    running_.store(false, std::memory_order_relaxed);
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  StartupEventPump(const StartupEventPump&) = delete;
  StartupEventPump& operator=(const StartupEventPump&) = delete;

private:
  platform::SdlPlatform& platform_;
  std::atomic<bool> running_{true};
  std::thread thread_;
};

void presentTerrainFrame(game::GameRenderer& renderer, const game::TerrainMesh& mesh,
                         const BarrenWorld& world, const engine::OrbitCamera& camera, int viewW,
                         int viewH, int viewX = 0, int viewY = 0) {
  const float waterLevel = world.waterLevel();
  renderer.beginFrame(0.53f, 0.75f, 0.92f);
  renderer.drawTerrain(camera, viewW, viewH, viewX, viewY);
  if (std::abs(world.waterLevelDelta()) <= 0.001f) {
    renderer.drawWaterPlane(mesh, world.waterLevel() * kTerrainHeightScale, camera, viewW, viewH, viewX,
                            viewY);
  }
}

void centerCameraOnPopulation(engine::OrbitCamera& camera, const CellPopulation& cells) {
  float sumX = 0.0f;
  float sumZ = 0.0f;
  int count = 0;
  for (const Organism& organism : cells.organisms()) {
    if (!organism.alive || !organism.isCamper()) {
      continue;
    }
    sumX += organism.rootWorldX();
    sumZ += organism.rootWorldZ();
    ++count;
  }
  if (count > 0) {
    camera.targetX = sumX / static_cast<float>(count);
    camera.targetZ = sumZ / static_cast<float>(count);
  }
}

}  // namespace

int runVisualApp(const CliArgs& args) {
  const SimConfig config = simConfigFromCli(args);
  const std::string windowTitle = windowTitleForConfig(config);
  StartupTrace trace;

  trace.step("begin");
  std::cout << "Generating terrain and hydrology (seed=" << config.seed
            << ", resolution=" << config.resolution << ", archetype="
            << seedArchetypeLabel(config.archetype) << ")...\n";
  std::cout.flush();

  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config));
  trace.step("world");
  DayCycle dayCycle(kVisualDayCyclePeriodTicks);
  EnergonConfig energonConfig;
  energonConfig.populationScaledRain = true;
  energonConfig.rainPopulationBaseline = config.camperCount;
  energonConfig.maxBlobs = std::max(4000, config.camperCount * 100);
  EnergonField energon(config.seed, energonConfig);
  CellPopulation cells;
  game::TerrainMesh mesh = game::buildTerrainMesh(world.heightmap(), kWorldCellSize);
  trace.step("mesh");
  seedPopulation(cells, config, world, kWorldCellSize, kTerrainHeightScale);
  harness::FeedbagHarness feedbag;
  if (args.feedbag) {
    feedbag.attachFirstCamper(cells);
  }
  trace.step("seed");

  const CellPopulationStats seedStats = cells.stats();
  std::cout << "World ready (" << cells.organisms().size() << " organisms: "
            << seedStats.camperOrganisms << " CAMP campers, " << seedStats.stemCells
            << " stem, archetype=" << seedArchetypeLabel(config.archetype) << "). Opening window...\n";
  if (config.archetype == SeedArchetype::Camper && seedStats.camperOrganisms == 0) {
    std::cerr << "WARNING: --archetype camper but no CAMP campers were seeded. "
                 "Rebuild evo-lab.exe or check wet spawn sites.\n";
  }
  if (config.archetype == SeedArchetype::StemCell) {
    std::cerr << "NOTE: StemCell dev mode — perceptor/M-P-A wiring is inactive. "
                 "Use --archetype camper to test the CAMP camper.\n";
  }
  std::cout.flush();

  platform::SdlPlatform platform;
  if (!platform.init(config.designWidth, config.designHeight, windowTitle.c_str())) {
    trace.step("platform_init_failed");
    return 1;
  }
  trace.open(platform.basePath() + "startup.trace");
  std::cout << "Startup trace: " << platform.basePath() << "startup.trace\n";
  std::cout.flush();
  trace.step("begin");
  trace.step("world");
  trace.step("mesh");
  trace.step("seed");
  trace.step("window");

  engine::OrbitCamera camera;
  camera.pitch = 0.55f;
  camera.distance = 140.0f;
  centerCameraOnPopulation(camera, cells);

  game::GameRenderer renderer;
  {
    StartupEventPump startupPump(platform);

    if (!engine::gl::loadGlContext()) {
      std::cerr << "Failed to load OpenGL functions\n";
      trace.step("gl_load_failed");
      return 1;
    }
    trace.step("gl_load");

    {
      engine::gl::GlContext& g = engine::gl::gl();
      g.clearColor(0.53f, 0.75f, 0.92f, 1.0f);
      g.clear(engine::gl::GlEnum::kColorBufferBit | engine::gl::GlEnum::kDepthBufferBit);
      platform.swap();
      platform.pumpEvents();
    }
    trace.step("first_clear");

    if (!renderer.init([&]() { platform.pumpEvents(); }, platform.basePath())) {
      trace.step("renderer_init_failed");
      return 1;
    }
    renderer.setRenderDebug(args.renderDebug);
    trace.step("renderer");

    renderer.uploadTerrainGeometry(mesh);
    trace.step("terrain_upload");

    const ViewportSize bootViewport = resolveViewport(platform, config.designWidth, config.designHeight);
    const engine::ViewportLayout bootLayout =
        engine::computeLetterbox(bootViewport.w, bootViewport.h, config.designWidth, config.designHeight);
    const int bootW = bootLayout.contentW > 0 ? bootLayout.contentW : bootViewport.w;
    const int bootH = bootLayout.contentH > 0 ? bootLayout.contentH : bootViewport.h;

    presentTerrainFrame(renderer, mesh, world, camera, bootW, bootH, bootLayout.offsetX,
                        bootLayout.offsetY);
    platform.swap();
    platform.pumpEvents();
    trace.step("terrain_present");
  }

  engine::gfx::UiFont uiFont;
  game::GameHud hud;
  game::GameInspector inspector;
  bool uiReady = false;

  bool pauseSim = false;
  bool showNeuronDiagnostics = false;
  bool mouseDown = false;
  int frameIndex = 0;
  std::uint64_t visualSeed = config.seed;
  std::uint64_t lastTerrainColorTick = world.tickCount();
  float fps = 0.0f;

  engine::FixedTimestepClock simClock(config.fixedSimHz);
  auto lastTime = std::chrono::steady_clock::now();

  std::unique_ptr<SessionDebugLog> debugLogPtr;
  if (args.debugIntervalMs > 0) {
    debugLogPtr = std::make_unique<SessionDebugLog>();
    if (debugLogPtr->open(platform.basePath(), args.debugIntervalMs, config.seed,
                          seedArchetypeLabel(config.archetype))) {
      std::cout << "Debug session log: " << sessionDebugLogPath(platform.basePath()) << " every "
                << args.debugIntervalMs << "ms\n";
      if (!feedbag.empty()) {
        debugLogPtr->setTrackedOrganismId(feedbag.organismIds().front());
      }
    } else {
      std::cerr << "WARNING: could not open debug session log\n";
      debugLogPtr.reset();
    }
  }

  std::cout << "Phase 2.x — " << seedArchetypeLabel(config.archetype) << "\n";
  if (config.visualMaxFps > 0.0f) {
    std::cout << "Visual frame cap: " << config.visualMaxFps << " FPS (sim " << config.fixedSimHz
              << " Hz)\n";
  } else {
    std::cout << "Visual frame cap: off (sim " << config.fixedSimHz << " Hz)\n";
  }
  std::cout << "Controls: drag=orbit, WASD=pan, scroll=zoom, Space=pause, C=recenter, R=regenerate, V=neuron overlays, Esc=quit\n";
  std::cout << "Hover a camper to inspect architecture.\n";
  std::cout.flush();
  trace.step("ready");
  lastTime = std::chrono::steady_clock::now();

  while (!platform.shouldClose()) {
    const auto frameStart = std::chrono::steady_clock::now();
    platform::InputFrame input;
    platform.poll(input, mouseDown);
    mouseDown = input.mouseLeftDown;

    if (!uiReady && frameIndex >= 2) {
      platform.pumpEvents();
      const std::string fontPath =
          engine::gfx::resolveAssetPath(platform.basePath(), engine::gfx::kDefaultUiFontRelPath);
      if (!uiFont.load(fontPath, engine::gfx::kDefaultUiFontPointSize)) {
        std::cerr << "UI font failed to load: " << fontPath << '\n';
      } else if (hud.init(uiFont) && inspector.init(uiFont)) {
        uiReady = true;
        trace.step("ui_ready");
      } else {
        std::cerr << "Diagnostics overlay disabled (HUD init failed).\n";
        uiReady = true;
      }
      platform.pumpEvents();
    }

    if (input.keyR) {
      std::random_device rd;
      visualSeed = static_cast<std::uint64_t>(rd());
      world.regenerate(visualSeed);
      energon.setSeed(visualSeed);
      mesh = game::buildTerrainMesh(world.heightmap(), kWorldCellSize);
      renderer.uploadTerrainGeometry(mesh);
      lastTerrainColorTick = ~0ULL;
      cells.clear();
      SimConfig regenConfig = config;
      regenConfig.seed = visualSeed;
      seedPopulation(cells, regenConfig, world, kWorldCellSize, kTerrainHeightScale);
      feedbag.clear();
      if (args.feedbag) {
        feedbag.attachFirstCamper(cells);
        if (debugLogPtr && !feedbag.empty()) {
          debugLogPtr->setTrackedOrganismId(feedbag.organismIds().front());
        }
      }
      centerCameraOnPopulation(camera, cells);
      std::cout << "Regenerated world seed=" << visualSeed << '\n';
      std::cout.flush();
    }

    if (input.keyC) {
      centerCameraOnPopulation(camera, cells);
    }

    if (input.keySpace) {
      pauseSim = !pauseSim;
      std::cout << (pauseSim ? "Simulation paused\n" : "Simulation running\n");
      std::cout.flush();
    }

    if (input.keyV) {
      showNeuronDiagnostics = !showNeuronDiagnostics;
      renderer.setShowNeuronDiagnostics(showNeuronDiagnostics);
      std::cout << (showNeuronDiagnostics ? "Neuron diagnostics ON (taste/sticky/bite rings, P focus arc)\n"
                                          : "Neuron diagnostics OFF\n");
      std::cout.flush();
    }

    if (mouseDown) {
      camera.orbit(static_cast<float>(input.mouseDeltaX) * 0.005f,
                   static_cast<float>(input.mouseDeltaY) * 0.005f);
    }
    if (input.scrollDelta != 0) {
      camera.zoom(static_cast<float>(-input.scrollDelta) * 6.0f);
    }

    const auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - lastTime).count();
    lastTime = now;
    if (dt <= 0.0f) {
      dt = 1.0f / config.fixedSimHz;
    }
    platform.pollMovementKeys(input);
    if (input.moveForward != 0.0f || input.moveRight != 0.0f) {
      // Pan in world units per second; use real frame dt (cap spikes only) so speed
      // does not scale with render FPS — sim ticks stay on fixedSimHz separately.
      const float panSpeed = 26.0f;
      const float panDt = std::min(dt, 0.05f);
      camera.pan(input.moveRight * panSpeed * panDt, input.moveForward * panSpeed * panDt);
    }
    if (dt > 0.0f) {
      const float instantFps = 1.0f / dt;
      fps = fps <= 0.0f ? instantFps : fps * 0.88f + instantFps * 0.12f;
    }

    if (!pauseSim && dt > 0.0f && frameIndex >= 1) {
      const int steps = std::min(config.maxSimStepsPerFrame, simClock.advance(dt));
      for (int i = 0; i < steps; ++i) {
        world.tick();
        const float sun = dayCycle.sunIntensity(world.tickCount());
        const int rainPopulation = cells.liveCamperCount();
        energon.tick(world, sun, kWorldCellSize, kTerrainHeightScale, rainPopulation);
        feedbag.supply(cells, energon, kWorldCellSize, world.tickCount());
        cells.tick(world, energon, kWorldCellSize, kTerrainHeightScale, sun);
        if (debugLogPtr) {
          debugLogPtr->onSimTick(world.tickCount(), world, energon, cells, sun);
        }
        if (i + 1 < steps) {
          platform.pumpEvents();
        }
      }
    }

    if (world.tickCount() != lastTerrainColorTick) {
      game::updateTerrainColors(mesh, world, kWorldCellSize);
      renderer.uploadTerrainColors(mesh);
      lastTerrainColorTick = world.tickCount();
    }

    const ViewportSize drawable = resolveViewport(platform, config.designWidth, config.designHeight);
    const engine::ViewportLayout viewport =
        engine::computeLetterbox(drawable.w, drawable.h, config.designWidth, config.designHeight);

    int pickMouseX = input.mouseX;
    int pickMouseY = input.mouseY;
    engine::mapScreenToDesign(input.mouseX, input.mouseY, viewport, pickMouseX, pickMouseY);

    float skyR = 0.53f;
    float skyG = 0.75f;
    float skyB = 0.92f;
    dayCycle.skyColor(world.tickCount(), skyR, skyG, skyB);

    const CellPopulationStats cellStats = cells.stats();

    SimDiagnostics diag;
    diag.fps = fps;
    diag.waterLevel = world.waterLevel();
    diag.tideMin = world.tide().minLevel();
    diag.tideMax = world.tide().maxLevel();
    diag.tidePhase =
        tidePhaseLabel(diag.waterLevel, diag.tideMin, diag.tideMax, world.tickCount(),
                       world.tide().config().periodTicks);
    diag.sunIntensity = dayCycle.sunIntensity(world.tickCount());
    dayCycle.clockTime(world.tickCount(), diag.clockHours, diag.clockMinutes);
    diag.dayNight = dayCycle.dayNightLabel(world.tickCount());
    diag.simTick = world.tickCount();
    diag.seed = visualSeed;
    diag.paused = pauseSim;
    diag.energonCap = energonConfig.maxBlobs;
    diag.energon = computeEnergonStats(energon);
    const int rainPop =
        effectiveRainPopulation(cells.liveCamperCount(), energonConfig.rainPopulationBaseline);
    diag.rainFoodQuotaBytes = static_cast<int>(rainCycleFieldBytesForPopulation(rainPop));
    diag.rainGateFullness = energonRainGateFullness(
        diag.energon.wetEdibleBytes, diag.energon.blobCount, energonConfig.maxBlobs, rainPop);
    diag.rainSpawnProbability = energon.lastSunfallTickStats().spawnProbability;
    diag.rainEffectiveSun = energon.lastSunfallTickStats().effectiveSunIntensity;
    diag.rainNightFamine = energon.lastSunfallTickStats().nightFamineRain;
    diag.liveCells = cellStats.liveCells;
    diag.organisms = cellStats.organisms;
    diag.stemCells = cellStats.stemCells;
    diag.camperOrganisms = cellStats.camperOrganisms;
    diag.degradedCamperOrganisms = cellStats.degradedCamperOrganisms;
    diag.mouthOrganisms = cellStats.mouthOrganisms;
    diag.mouthNeurons = cellStats.mouthNeurons;
    diag.archetypeLabel = seedArchetypeLabel(config.archetype);

    const int viewW = viewport.contentW > 0 ? viewport.contentW : drawable.w;
    const int viewH = viewport.contentH > 0 ? viewport.contentH : drawable.h;
    const int viewX = viewport.offsetX;
    const int viewY = viewport.offsetY;

    renderer.beginFrame(skyR, skyG, skyB);
    renderer.drawTerrain(camera, viewW, viewH, viewX, viewY);
    if (std::abs(world.waterLevelDelta()) <= 0.001f) {
      renderer.drawWaterPlane(mesh, diag.waterLevel * kTerrainHeightScale, camera, viewW, viewH, viewX,
                              viewY);
    }

    if (frameIndex >= 1) {
      const int energonCap =
          renderer.renderDebug() ? game::GameRenderer::kRenderDebugEnergonCap : 0;
      renderer.drawEnergon(energon.blobs(), camera, viewW, viewH, viewX, viewY, energonCap);
      renderer.drawOrganisms(cells.organisms(), camera, viewW, viewH, world.tickCount(),
                             config.fixedSimHz, &world, viewX, viewY);

      const std::uint32_t hoveredId =
          game::pickOrganismAtScreen(cells.organisms(), camera, viewW, viewH, pickMouseX, pickMouseY);
      if (hoveredId != 0) {
        if (const Organism* hovered = cells.findById(hoveredId)) {
          const char* harnessTag = feedbag.feeds(hoveredId) ? " [feedbag]" : "";
          diag.hoveredCellSummary = game::formatOrganismHoverSummary(*hovered) + harnessTag;
          if (uiReady) {
            inspector.draw(game::formatOrganismArchitectureLabel(*hovered, world.tickCount()) +
                               harnessTag,
                           viewW, viewH);
          }
        }
      } else {
        diag.hoveredCellSummary.clear();
      }
    }

    if (uiReady) {
      hud.draw(diag, viewW, viewH);
    }

    platform.swap();
    platform.pumpEvents();
    ++frameIndex;

    if (config.visualMaxFps > 0.0f) {
      const float frameElapsed =
          std::chrono::duration<float>(std::chrono::steady_clock::now() - frameStart).count();
      const float minFrameSeconds = 1.0f / config.visualMaxFps;
      if (frameElapsed < minFrameSeconds) {
        std::this_thread::sleep_for(
            std::chrono::duration<float>(minFrameSeconds - frameElapsed));
      }
    }

    if (frameIndex == 1) {
      trace.step("frame1");
    }
  }

  if (debugLogPtr) {
    const SessionDebugSummary summary = debugLogPtr->finalize();
    std::cout << "Debug session summary: max_pop=" << summary.maxPopulation
              << " births=" << summary.birthsDetected
              << " first_birth_tick=" << summary.firstBirthTick
              << " first_child_id=" << summary.firstChildId << '\n';
  }

  if (uiReady) {
    inspector.shutdown();
    hud.shutdown();
  }
  renderer.shutdown();
  platform.shutdown();
  trace.step("shutdown");
  return 0;
}

}  // namespace evolab
