#include "app/CliArgs.hpp"
#include "app/SmokeTest.hpp"
#include "app/VisualApp.hpp"

#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) {
  try {
    const evolab::CliArgs args = evolab::parseCliArgs(argc, argv);

    if (args.showHelp) {
      evolab::printHelp();
      return 0;
    }
    if (args.showVersion) {
      evolab::printVersion();
      return 0;
    }

    if (!args.saveGen0GenomePath.empty()) {
      return evolab::writeGen0Genome(args);
    }
    if (!args.reorderBuildIn.empty()) {
      return evolab::reorderBuild(args);
    }
    if (!args.addSepsIn.empty()) {
      return evolab::addSepsToGenome(args);
    }
    if (!args.convertGenomeIn.empty()) {
      return evolab::convertGenome(args);
    }
    if (!args.headless && !args.saveGenomesDir.empty()) {
      throw std::runtime_error("--save-genomes needs --headless");
    }
    if (args.headless) {
      if (args.debugIntervalMs > 0 || !args.genomePath.empty() || !args.foundersPath.empty() ||
          !args.saveGenomesDir.empty()) {
        return evolab::runHeadlessDebugSession(args);
      }
      return evolab::runHeadlessSmoke(args);
    }

    return evolab::runVisualApp(args);
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << '\n';
    return 2;
  }
}
