// Stage 2 of the seed search (D158, 2026-12-01): the behaviour harness (food patch, behaviour score,
// search mode).
//   stage2 1  the patch is placed from the room seed alone: the same room places it and lays its
//             strings identically, another room elsewhere; test A straight ahead of the mouth at
//             the distance, test B at the distance on a drawn bearing; strings land in the disk
//   stage2 2  two behaviour scores (Paul 2026-12-02), each in [0, 1]: approach is graded (closing
//             more of the gap scores more, before any bite); a body in the patch eats from it
//             (eatenShare > 0, approach 1); nothing counts as eaten away from the patch
//   stage2 5  a body that reaches the patch and eats scores eatenShare > 0; its twin that cannot
//             bite reaches it too (approach 1) and scores eatenShare 0
//   stage2 3  the bud-off fixture still blocks budding in the behaviour run (and the patch leaves
//             the genes untouched)
//   stage2 4  a stage-2 evaluation's objectives are the worst eaten share, the worst approach and
//             the worst life-2 score over rooms x rates, the same on 1 and 2 threads; the search
//             writes the three objectives, records the stage, the test and the objectives, and a
//             resume with another stage or test, or from a state without the objectives, is
//             refused

#include "harness/CleanRoom.hpp"
#include "harness/FoodPatch.hpp"
#include "harness/GeneCatalog.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "harness/Stage2.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace h = evolab::harness;
namespace fs = std::filesystem;

evolab::Genome loadSeed() {
  evolab::Genome genome;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage1-pass4-ind1349.json", genome,
      &error);
  INFO(error);
  REQUIRE(ok);
  return genome;
}

struct Placed {
  float mouthX = 0.0f, mouthZ = 0.0f, forward = 0.0f;
  h::FoodPatch patch;
  std::vector<std::pair<float, float>> strings;  // the first strings laid, as positions
};

// A room, the body, the patch placed and `n` strings laid into a field of its own.
Placed placeIn(const evolab::Genome& g, std::uint64_t room, h::BehaviourTest test, float distance,
               int n) {
  h::CleanRoom r(room);
  const std::uint32_t id = r.seedGenome(g, room);
  REQUIRE(id != 0);
  const evolab::Organism& body = *r.population.findById(id);
  Placed out;
  const evolab::SkeletonNode* mouth = evolab::findNeuronNode(body, evolab::NeuronType::Mouth, true);
  const evolab::SkeletonNode* act =
      evolab::findNeuronNode(body, evolab::NeuronType::Actuator, true);
  REQUIRE(mouth != nullptr);
  REQUIRE(act != nullptr);
  out.mouthX = mouth->worldX;
  out.mouthZ = mouth->worldZ;
  out.forward = std::atan2(mouth->worldX - act->worldX, mouth->worldZ - act->worldZ);
  h::PatchParams p;
  p.test = test;
  p.distance = distance;
  out.patch.place(body, room, p);
  evolab::EnergonField field(1, evolab::EnergonConfig{});
  for (int i = 0; i < n; ++i) {
    out.patch.supply(field);
  }
  for (const evolab::EnergonBlob& b : field.blobs()) {
    out.strings.emplace_back(b.x, b.z);
  }
  return out;
}

double angleBetween(double a, double b) {
  double d = std::fmod(a - b, 6.283185307179586);
  if (d > 3.141592653589793) d -= 6.283185307179586;
  if (d < -3.141592653589793) d += 6.283185307179586;
  return std::abs(d);
}

}  // namespace

TEST_CASE("stage2 1: the food patch is placed from the room seed alone: test A straight ahead of "
          "the mouth, test B on a drawn bearing, both at the distance; strings in the disk",
          "[part][gate1]") {
  const evolab::Genome g = loadSeed();
  for (const std::uint64_t room : {42ull, 15ull, 77ull}) {
    const Placed a1 = placeIn(g, room, h::BehaviourTest::FirstSteps, 4.0f, 20);
    const Placed a2 = placeIn(g, room, h::BehaviourTest::FirstSteps, 4.0f, 20);
    REQUIRE(a1.patch.placed());
    CHECK(a1.patch.centreX == a2.patch.centreX);
    CHECK(a1.patch.centreZ == a2.patch.centreZ);
    CHECK(a1.strings == a2.strings);
    REQUIRE(a1.strings.size() == 20);
    // Test A: straight ahead, at the distance.
    const double dx = a1.patch.centreX - a1.mouthX;
    const double dz = a1.patch.centreZ - a1.mouthZ;
    CHECK(std::abs(std::hypot(dx, dz) - 4.0) < 1.0e-4);
    CHECK(angleBetween(std::atan2(dx, dz), a1.forward) < 1.0e-4);
    CHECK(a1.patch.bearing == 0.0f);
    for (const auto& [x, z] : a1.strings) {
      CHECK(std::hypot(x - a1.patch.centreX, z - a1.patch.centreZ) <= a1.patch.params.radius + 1e-4);
    }
    // Test B: at the distance, on the drawn bearing (in [-pi, pi)), the same in every placement.
    const Placed b1 = placeIn(g, room, h::BehaviourTest::FindBearing, 8.0f, 5);
    const Placed b2 = placeIn(g, room, h::BehaviourTest::FindBearing, 8.0f, 5);
    CHECK(b1.patch.bearing == b2.patch.bearing);
    CHECK(b1.strings == b2.strings);
    CHECK(b1.patch.bearing >= -3.1415927f);
    CHECK(b1.patch.bearing < 3.1415927f);
    const double bx = b1.patch.centreX - b1.mouthX;
    const double bz = b1.patch.centreZ - b1.mouthZ;
    CHECK(std::abs(std::hypot(bx, bz) - 8.0) < 1.0e-4);
    CHECK(angleBetween(std::atan2(bx, bz), b1.forward + b1.patch.bearing) < 1.0e-4);
  }
  // Another room: another place (the spawn and the draws differ).
  const Placed r42 = placeIn(g, 42, h::BehaviourTest::FindBearing, 4.0f, 3);
  const Placed r15 = placeIn(g, 15, h::BehaviourTest::FindBearing, 4.0f, 3);
  CHECK(r42.patch.bearing != r15.patch.bearing);
  CHECK(r42.strings != r15.strings);
}

TEST_CASE("stage2 2: approach is graded before any bite, both scores bounded in [0, 1]; a body in "
          "the patch eats from it; nothing counts as eaten away from it",
          "[part][gate1]") {
  const evolab::Genome g = loadSeed();
  // Graded: the closer the mouth came, the higher the score (accounts set by hand, no bite).
  {
    h::CleanRoom r(42);
    const std::uint32_t id = r.seedGenome(g, 42);
    h::FoodPatch patch;
    patch.place(*r.population.findById(id), 42, h::PatchParams{});
    REQUIRE(patch.gapStart > 0.0);
    double last = -1.0;
    for (const double closed : {0.0, 0.1, 0.5, 0.9, 1.0}) {
      patch.gapMin = patch.gapStart * (1.0 - closed);
      const h::BehaviourScore s = h::behaviourScore(patch, 0);
      CHECK(s.eatenShare == 0.0);  // nothing laid or eaten: approach alone moves
      CHECK(std::abs(s.approach - closed) < 1.0e-9);  // the share closed
      CHECK(s.approach > last);
      CHECK(s.approach >= 0.0);
      last = s.approach;
    }
  }
  h::Stage1Params p;
  p.stage = 2;
  p.behaviourTicks = 150;
  // In the patch (its centre at the mouth): it eats.
  {
    p.patch.distance = 0.01f;
    const h::BehaviourRun run = h::runBehaviour(g, p, 42, evolab::kEntropyRate);
    INFO("eaten " << run.score.eaten << " of " << run.score.laid);
    CHECK(run.score.approach == 1.0);
    CHECK(run.score.eaten > 0.0);
    CHECK(run.score.eaten <= run.score.intake);
    CHECK(run.score.eatenShare > 0.0);
    CHECK(run.score.eatenShare <= 1.0);
    CHECK(run.score.firstEatTick >= 0);
    CHECK(run.run.auditBadTicks == 0);
    CHECK(run.run.ledgerBadCellTicks == 0);
  }
  // Out of reach (16 units in a horizon too short to swim it at full thrust under D159-D161):
  // whatever it bites (its own pellets), nothing is eaten from the patch.
  {
    p.patch.distance = 16.0f;
    p.behaviourTicks = 20;  // at most about 0.5 units a tick: under 10 units, short of 16
    const h::BehaviourRun run = h::runBehaviour(g, p, 42, evolab::kEntropyRate);
    CHECK(run.score.eaten == 0.0);
    CHECK(run.score.eatenShare == 0.0);
    CHECK(run.score.approach >= 0.0);
    CHECK(run.score.approach < 1.0);  // never reached the patch
    CHECK(run.score.laid > 0.0);
  }
}

TEST_CASE("stage2 3: the bud-off fixture still blocks budding in the behaviour run, and the patch "
          "leaves the genome untouched",
          "[part][gate1]") {
  evolab::Genome mutant = loadSeed();
  int set = 0;
  for (evolab::LocusGenes& cell : mutant.loci) {
    for (std::size_t s = 0; s < cell.socketTypes.size(); ++s) {
      if (cell.socketTypes[s] != evolab::SocketType::BudSite) {
        continue;
      }
      for (evolab::RegisterTemplate& t : cell.energyRegister.templates) {
        t.drive[s] = evolab::valveLevel(1.0f);
        ++set;
      }
    }
  }
  REQUIRE(set > 0);
  const std::string before = evolab::genomeToJson(mutant);
  h::Stage1Params p;
  p.stage = 2;
  p.behaviourTicks = 200;
  p.patch.distance = 0.01f;  // fed in the patch, so a sac would have food to fill from
  p.blockBudding = true;
  const h::BehaviourRun blocked = h::runBehaviour(mutant, p, 42, evolab::kEntropyRate);
  CHECK(blocked.run.sacByteTicks == 0);
  CHECK(blocked.run.budsEver == 0);
  CHECK(blocked.run.budDrivesForced > 0);
  CHECK(evolab::genomeToJson(mutant) == before);
  p.blockBudding = false;  // the control: without the fixture a sac fills
  const h::BehaviourRun open = h::runBehaviour(mutant, p, 42, evolab::kEntropyRate);
  CHECK(open.run.sacByteTicks > 0);
}

TEST_CASE("stage2 4: stage-2 objectives are the worst eaten share, approach and life-2 score over "
          "rooms x rates on any number of threads; the search records stage, test and objectives "
          "and refuses a resume with others",
          "[part][gate1]") {
  const evolab::Genome g = loadSeed();
  h::Stage1Params p;
  p.stage = 2;
  p.behaviourTicks = 60;
  p.life2Ticks = 60;
  p.life2Schedule.onTicks = 15;
  p.life2Schedule.offTicks = 15;
  p.roomSeeds = {42, 15};
  evolab::Genome g2 = g;
  for (std::size_t i = 0; i < g2.loci.size(); ++i) {
    if (g2.morphology.loci[i].type == evolab::NeuronType::Actuator) {
      for (auto& d : g2.loci[i].energyRegister.templates[0].drive) {
        d = 63;
      }
    }
  }
  const std::vector<h::Stage1Evaluation> one = h::evaluateBatch({g, g2}, p, 1);
  const std::vector<h::Stage1Evaluation> two = h::evaluateBatch({g, g2}, p, 2);
  REQUIRE(one.size() == 2);
  for (std::size_t i = 0; i < one.size(); ++i) {
    REQUIRE(one[i].rooms.size() == 4);  // 2 rooms x 2 rates
    double worstE = 2.0;
    double worstA = 2.0;
    double worstL = 2.0;
    for (std::size_t k = 0; k < one[i].rooms.size(); ++k) {
      const h::Stage1Room& r = one[i].rooms[k];
      CHECK(r.behaviour.eatenShare == two[i].rooms[k].behaviour.eatenShare);
      CHECK(r.behaviour.approach == two[i].rooms[k].behaviour.approach);
      CHECK(r.life2.score == two[i].rooms[k].life2.score);
      CHECK(r.behaviour.eatenShare >= 0.0);
      CHECK(r.behaviour.eatenShare <= 1.0);
      CHECK(r.behaviour.approach >= 0.0);
      CHECK(r.behaviour.approach <= 1.0);
      CHECK(r.life1.cells.empty());  // stage 2 runs no life 1
      worstE = std::min(worstE, r.behaviour.eatenShare);
      worstA = std::min(worstA, r.behaviour.approach);
      worstL = std::min(worstL, r.life2.score);
    }
    CHECK(one[i].eatenShare == worstE);
    CHECK(one[i].approach == worstA);
    CHECK(one[i].life2 == worstL);
  }

  // The search: stage and test recorded; a resume with another stage or test is refused (on
  // gen-0 and its gene list, the pair the list was written for).
  evolab::Genome gen0;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 gen0, &error));
  h::SearchSpace space;
  REQUIRE(h::loadSearchSpace(std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage1-genes.json",
                             gen0, space, &error));
  h::SearchOptions o;
  o.population = 2;
  o.generations = 1;
  o.threads = 2;
  o.seed = 5;
  o.stage1 = p;
  o.stage1.roomSeeds = {42};
  o.stage1.entropyRates = {evolab::kEntropyRate};
  const fs::path root = fs::path("stage2_search_test");
  fs::remove_all(root);
  o.outDir = (root / "a").string();
  INFO(error);
  REQUIRE(h::runSeedSearch(gen0, space, o, &error));
  {
    std::ifstream state(root / "a" / "gen-0001" / "state.txt");
    std::string text((std::istreambuf_iterator<char>(state)), std::istreambuf_iterator<char>());
    CHECK(text.find("\nstage 2\n") != std::string::npos);
    CHECK(text.find("\nbehaviour A\n") != std::string::npos);
    CHECK(text.find("\npatch_distance 4\n") != std::string::npos);
    CHECK(text.find("\nobjectives eaten_share,approach,life2\n") != std::string::npos);
  }
  {
    std::ifstream front(root / "a" / "gen-0001" / "front.csv");
    std::string header;
    std::getline(front, header);
    CHECK(header.rfind(
              "gen,id,parent_a,parent_b,born,rank,crowding,flagged,eaten_share,approach,life2,",
              0) == 0);
    std::string row;
    REQUIRE(std::getline(front, row));
    // The leading fields, then the three objectives, each in [0, 1].
    std::vector<std::string> cells;
    std::string cell;
    std::istringstream in(row);
    while (std::getline(in, cell, ',')) {
      cells.push_back(cell);
    }
    REQUIRE(cells.size() > 10);
    for (std::size_t k = 8; k <= 10; ++k) {
      const double v = std::stod(cells[k]);
      CHECK(v >= 0.0);
      CHECK(v <= 1.0);
    }
  }
  const std::string from = (root / "a" / "gen-0001").string();
  h::SearchOptions s1 = o;
  s1.stage1.stage = 1;
  s1.generations = 2;
  s1.resumeDir = from;
  s1.outDir = (root / "a").string();
  CHECK_FALSE(h::runSeedSearch(gen0, space, s1, &error));
  CHECK(error.find("stage") != std::string::npos);
  h::SearchOptions sb = o;
  sb.stage1.patch.test = h::BehaviourTest::FindBearing;
  sb.generations = 2;
  sb.resumeDir = from;
  CHECK_FALSE(h::runSeedSearch(gen0, space, sb, &error));
  CHECK(error.find("behaviour") != std::string::npos);
  // A stage-2 state written before the two behaviour objectives (no "objectives" line) is
  // another search.
  {
    const fs::path old = root / "old";
    fs::create_directories(old);
    fs::copy(from, old, fs::copy_options::recursive);
    std::ifstream in(old / "state.txt");
    std::string text, line;
    while (std::getline(in, line)) {
      if (line.rfind("objectives ", 0) != 0) {
        text += line + "\n";
      }
    }
    in.close();
    std::ofstream(old / "state.txt", std::ios::trunc) << text;
    h::SearchOptions so = o;
    so.generations = 2;
    so.resumeDir = old.string();
    so.outDir = (root / "b").string();
    CHECK_FALSE(h::runSeedSearch(gen0, space, so, &error));
    CHECK(error.find("objectives") != std::string::npos);
  }
  h::SearchOptions same = o;
  same.generations = 2;
  same.resumeDir = from;
  CHECK(h::runSeedSearch(gen0, space, same, &error));
  fs::remove_all(root);
}

TEST_CASE("stage2 5: a body that reaches the patch and eats scores eatenShare > 0; its twin that "
          "cannot bite reaches it too (approach 1) and scores eatenShare 0",
          "[part][gate1]") {
  const evolab::Genome g = loadSeed();
  // The twin: the same genome with the mouth's activation pinned at 0 (a bias far below any
  // input's swing, no self weight), so its bite's Bernoulli (Capacities.cpp, bite) never fires.
  // It swims as the seed does; its mouth still touches and drags strings, it never bites.
  evolab::Genome mute = g;
  int mouths = 0;
  for (std::size_t i = 0; i < mute.loci.size(); ++i) {
    if (mute.morphology.loci[i].type == evolab::NeuronType::Mouth) {
      mute.loci[i].activationBias = -1000.0f;
      mute.loci[i].selfWeight = 0.0f;
      ++mouths;
    }
  }
  REQUIRE(mouths > 0);
  h::Stage1Params p;
  p.stage = 2;
  p.behaviourTicks = 150;  // room 42: the seed reaches the patch at 4 and first eats near tick 20
  p.patch.distance = 4.0f;
  const h::BehaviourRun eats = h::runBehaviour(g, p, 42, evolab::kEntropyRate);
  const h::BehaviourRun swims = h::runBehaviour(mute, p, 42, evolab::kEntropyRate);
  INFO("eater: approach " << eats.score.approach << ", eaten " << eats.score.eaten << " of "
                          << eats.score.laid << "; mute: approach " << swims.score.approach
                          << ", intake " << swims.score.intake);
  REQUIRE(eats.score.gapStart > 0.0);  // both start away from the patch
  CHECK(eats.score.approach == 1.0);
  CHECK(eats.score.eatenShare > 0.0);
  CHECK(eats.score.firstEatTick >= 0);
  CHECK(swims.score.gapStart == eats.score.gapStart);
  CHECK(swims.score.approach == 1.0);  // it reached the patch
  CHECK(swims.score.intake == 0.0);    // and never bit
  CHECK(swims.score.eaten == 0.0);
  CHECK(swims.score.eatenShare == 0.0);
  CHECK(swims.score.firstEatTick == -1);
}
