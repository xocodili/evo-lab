#pragma once

#include "app/CliArgs.hpp"

namespace evolab {

int runHeadlessSmoke(const CliArgs& args);
int runHeadlessDebugSession(const CliArgs& args);
// --save-gen0-genome: the gen-0 kite's genome at spawn seed args.seed, written to the path.
int writeGen0Genome(const CliArgs& args);
// --convert-genome IN OUT: a legacy genome file converted to /4 (convertGenomeFile, D183).
int convertGenome(const CliArgs& args);
// --reorder-build IN OUT: a program genome's build section in D203 order (reorderGenomeFile);
// prints the instruction counts and every old instruction index's new one.
int reorderBuild(const CliArgs& args);
// --add-seps IN OUT: a program genome given the SEP conversion rule (addSepsGenomeFile, D238);
// prints the counts.
int addSepsToGenome(const CliArgs& args);

}  // namespace evolab
