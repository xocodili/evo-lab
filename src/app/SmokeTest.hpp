#pragma once

#include "app/CliArgs.hpp"

namespace evolab {

int runHeadlessSmoke(const CliArgs& args);
int runHeadlessDebugSession(const CliArgs& args);
// --save-gen0-genome: the gen-0 kite's genome at spawn seed args.seed, written to the path.
int writeGen0Genome(const CliArgs& args);

}  // namespace evolab
