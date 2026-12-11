#include "app/CliArgs.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace evolab {

namespace {

int parsePositiveInt(std::string_view value, const char* name) {
  try {
    const int n = std::stoi(std::string(value));
    if (n <= 0) {
      throw std::invalid_argument("non-positive");
    }
    return n;
  } catch (...) {
    throw std::runtime_error(std::string("Invalid value for ") + name + ": " + std::string(value));
  }
}

int parseDebugIntervalMs(std::string_view value) {
  std::string text(value);
  if (text.size() >= 2 && (text.back() == 's' || text.back() == 'S') && text[text.size() - 2] == 'm' &&
      (text[text.size() - 3] == 'm' || text[text.size() - 3] == 'M')) {
    text = text.substr(0, text.size() - 2);
  }
  try {
    const int ms = std::stoi(text);
    if (ms <= 0) {
      throw std::invalid_argument("non-positive");
    }
    return ms;
  } catch (...) {
    throw std::runtime_error("Invalid value for --debug: " + std::string(value));
  }
}

float parsePositiveFloat(std::string_view value, const char* name) {
  try {
    const float n = std::stof(std::string(value));
    if (n <= 0.0f) {
      throw std::invalid_argument("non-positive");
    }
    return n;
  } catch (...) {
    throw std::runtime_error(std::string("Invalid value for ") + name + ": " + std::string(value));
  }
}

float parseNonNegativeFloat(std::string_view value, const char* name) {
  try {
    const float n = std::stof(std::string(value));
    if (!(n >= 0.0f)) {
      throw std::invalid_argument("negative");
    }
    return n;
  } catch (...) {
    throw std::runtime_error(std::string("Invalid value for ") + name + ": " + std::string(value));
  }
}

std::uint64_t parseSeed(std::string_view value) {
  try {
    return std::stoull(std::string(value));
  } catch (...) {
    throw std::runtime_error("Invalid value for --seed: " + std::string(value));
  }
}

}  // namespace

SimConfig simConfigFromCli(const CliArgs& args) {
  SimConfig config;
  config.seed = args.seed;
  config.resolution = args.resolution;
  config.archetype = args.archetype;
  config.camperCount = args.camperCount;
  config.supply = args.supply;
  config.tidePeriodTicks = args.tidePeriodTicks;
  config.designWidth = args.designWidth;
  config.designHeight = args.designHeight;
  config.fixedSimHz = args.fixedSimHz;
  config.visualMaxFps = args.visualMaxFps;
  config.entropyRate = args.entropyRate;
  return config;
}

CliArgs parseCliArgs(int argc, char** argv) {
  CliArgs args;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      args.showHelp = true;
    } else if (arg == "--version") {
      args.showVersion = true;
    } else if (arg == "--headless") {
      args.headless = true;
    } else if (arg == "--exit") {
      args.exitAfterRun = true;
    } else if (arg == "--frames") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --frames");
      }
      args.frames = parsePositiveInt(argv[++i], "--frames");
    } else if (arg == "--seed") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --seed");
      }
      args.seed = parseSeed(argv[++i]);
    } else if (arg == "--resolution") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --resolution");
      }
      args.resolution = parsePositiveInt(argv[++i], "--resolution");
    } else if (arg == "--archetype") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --archetype");
      }
      args.archetype = parseSeedArchetype(argv[++i]);
    } else if (arg == "--camper-count") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --camper-count");
      }
      args.camperCount = parsePositiveInt(argv[++i], "--camper-count");
    } else if (arg == "--supply") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --supply");
      }
      args.supply = parseNonNegativeFloat(argv[++i], "--supply");
    } else if (arg == "--tide-period") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --tide-period");
      }
      args.tidePeriodTicks = parsePositiveFloat(argv[++i], "--tide-period");
    } else if (arg == "--design-width") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --design-width");
      }
      args.designWidth = parsePositiveInt(argv[++i], "--design-width");
    } else if (arg == "--design-height") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --design-height");
      }
      args.designHeight = parsePositiveInt(argv[++i], "--design-height");
    } else if (arg == "--sim-hz") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --sim-hz");
      }
      args.fixedSimHz = parsePositiveFloat(argv[++i], "--sim-hz");
    } else if (arg == "--max-fps") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --max-fps");
      }
      args.visualMaxFps = parsePositiveFloat(argv[++i], "--max-fps");
    } else if (arg == "--entropy-rate") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --entropy-rate");
      }
      args.entropyRate = parseEntropyRate(argv[++i]);
    } else if (arg == "--debug") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --debug");
      }
      args.debugIntervalMs = parseDebugIntervalMs(argv[++i]);
    } else if (arg == "--feedbag" || arg == "--feedbag-oracle") {
      args.feedbag = true;
    } else if (arg == "--genome") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --genome");
      }
      args.genomePath = argv[++i];
    } else if (arg == "--hash-at") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --hash-at");
      }
      args.hashAtTick = static_cast<std::uint64_t>(parsePositiveInt(argv[++i], "--hash-at"));
    } else if (arg == "--founders") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --founders");
      }
      args.foundersPath = argv[++i];
    } else if (arg == "--save-genomes") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --save-genomes");
      }
      args.saveGenomesDir = argv[++i];
    } else if (arg == "--save-gen0-genome") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --save-gen0-genome");
      }
      args.saveGen0GenomePath = argv[++i];
    } else if (arg == "--convert-genome") {
      if (i + 2 >= argc) {
        throw std::runtime_error("--convert-genome needs IN and OUT");
      }
      args.convertGenomeIn = argv[++i];
      args.convertGenomeOut = argv[++i];
    } else if (arg == "--reorder-build") {
      if (i + 2 >= argc) {
        throw std::runtime_error("--reorder-build needs IN and OUT");
      }
      args.reorderBuildIn = argv[++i];
      args.reorderBuildOut = argv[++i];
    } else if (arg == "--add-seps") {
      if (i + 2 >= argc) {
        throw std::runtime_error("--add-seps needs IN and OUT");
      }
      args.addSepsIn = argv[++i];
      args.addSepsOut = argv[++i];
    } else if (arg == "--mouth-ceiling") {
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing value for --mouth-ceiling");
      }
      const long v = std::stol(argv[++i]);
      if (v < 1) {
        throw std::runtime_error("--mouth-ceiling must be at least 1");
      }
      args.mouthCeiling = static_cast<std::uint32_t>(v);
    } else if (arg == "--render-debug") {
      args.renderDebug = true;
    } else {
      throw std::runtime_error("Unknown argument: " + std::string(arg));
    }
  }
  if (!args.genomePath.empty() && !args.foundersPath.empty()) {
    throw std::runtime_error("--genome and --founders are alternatives: give one");
  }
  return args;
}

void printHelp() {
  std::cout << "evo-lab — Phase 2.x tidal world simulator\n\n"
            << "Usage:\n"
            << "  evo-lab [options]\n\n"
            << "Options:\n"
            << "  --headless           Run without opening a window\n"
            << "  --frames N           Simulation ticks to run (default: 120)\n"
            << "  --seed N             World seed (default: 42)\n"
            << "  --resolution N       Heightmap resolution (default: 128)\n"
            << "  --archetype NAME     camper | stem | actuator (default: camper)\n"
            << "  --camper-count N     Organisms to seed (default: 60)\n"
            << "  --supply X           Sunfall supply: energon value a tick at full sun\n"
            << "                       (default: " << kSunfallSupplySeed << "; 0 = no sunfall)\n"
            << "  --tide-period N      Tide period in ticks (default: engine default)\n"
            << "  --design-width N     Design resolution width (default: 1280)\n"
            << "  --design-height N    Design resolution height (default: 720)\n"
            << "  --sim-hz N           Fixed simulation rate (default: 60)\n"
            << "  --max-fps N          Cap visual frame rate (default: 60; 0 = uncapped)\n"
            << "  --entropy-rate X     The world's entropy rate, in (0, 1) (default: 0.03, D138)\n"
            << "  --debug MS           Session debug log interval (evo-lab.session.log)\n"
            << "  --feedbag            Feedbag harness: keep food at the first camper's mouth\n"
            << "  --render-debug       Billboards-only campers; cap energon draw for clarity\n"
            << "  --genome PATH        Seed every organism from this genome file\n"
            << "  --hash-at N          Visual: print the world state hash after tick N and exit\n"
            << "  --founders PATH      Seed from a founder set file (JSON: name, note, members):\n"
            << "                       each spawn position takes one member drawn at random on a\n"
            << "                       stream from --seed (deterministic). Member paths are\n"
            << "                       relative to the founder set file's folder (or absolute).\n"
            << "                       Not with --genome. e.g. data/genomes/founders/breedfeed1-top13.json\n"
            << "  --save-genomes DIR   Headless: at the end, save every live organism's genome\n"
            << "  --save-gen0-genome P Write the gen-0 kite's genome (spawn seed --seed) and exit\n"
            << "  --convert-genome IN OUT  Convert a legacy /2, /3, /4 or /5 genome file, or a /6\n"
            << "                       file from before D196, to /6 (the general rule, D183; a\n"
            << "                       /4, /5 or /6 file keeps its program and its adult values\n"
            << "                       and gains the gestation seeds: store ceilings, the mouth's\n"
            << "                       too, only the mouth pushing, no bud site, vent or flagellum\n"
            << "                       driving; D194, D195, D196) and exit\n"
            << "  --reorder-build IN OUT  D203: rewrite a program genome's build section (before\n"
            << "                       its first LABEL) as each GROW then the WIREs between its\n"
            << "                       cell and the cells before it; print the index map; exit\n"
            << "  --add-seps IN OUT    D238: add SEPs to a program genome by the general rule (a\n"
            << "                       SEP before each GROW and before the first LABEL), write\n"
            << "                       OUT, print the counts; exit\n"
            << "  --mouth-ceiling N    With --convert-genome: seed the mouth's adult SET ceiling\n"
            << "                       at N bytes (a measured value, D195)\n"
            << "  --exit               Exit after headless run (for smoke tests)\n"
            << "  --version            Print version and exit\n"
            << "  --help               Show this help\n\n"
            << "Interactive controls:\n"
            << "  drag left mouse      orbit camera\n"
            << "  WASD                 pan camera\n"
            << "  scroll               zoom\n"
            << "  Space                pause/resume sim\n"
            << "  C                    recenter camera on population\n"
            << "  R                    regenerate world\n";
}

void printVersion() { std::cout << "evo-lab 0.2.0 (Phase 2.x — campers)\n"; }

}  // namespace evolab
