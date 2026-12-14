// Founder sets (2026-12-11, `evo-lab --founders`): gen 0 drawn member by member from a set of
// genome files, on a pick stream forked from the world seed.

#include "harness/FounderSet.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
const std::string kTop13 =
    std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/founders/breedfeed1-top13.json";

// A genome as JSON with its lineage cleared (every body spawned from a file carries a new plan
// id; the rest is the file's).
std::string withoutLineage(evolab::Genome genome) {
  genome.lineage = {};
  return evolab::genomeToJson(genome);
}

}  // namespace

TEST_CASE("Founder set: seeding is deterministic and every organism is a member's",
          "[part][gate1][founders]") {
  evolab::harness::FounderSet set;
  std::string error;
  REQUIRE(evolab::harness::loadFounderSetFile(kTop13, set, &error));
  INFO(error);
  REQUIRE(set.members.size() == 13);
  CHECK(set.name == "breedfeed1-top13");

  const auto seedOnce = [&](evolab::CellPopulation& cells) {
    evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
    return evolab::harness::seedFounders(cells, world, kCell, evolab::kTerrainHeightScale, 60, set);
  };
  evolab::CellPopulation a;
  evolab::CellPopulation b;
  const evolab::harness::FounderSeeding first = seedOnce(a);
  const evolab::harness::FounderSeeding second = seedOnce(b);

  // Every position seeded, each from a member, and the counts add up.
  REQUIRE(first.memberOf.size() == a.organisms().size());
  REQUIRE(a.organisms().size() == 60);
  int total = 0;
  for (const int n : first.perMember) {
    total += n;
  }
  CHECK(total == 60);
  for (std::size_t k = 0; k < a.organisms().size(); ++k) {
    const std::size_t m = first.memberOf[k];
    REQUIRE(m < set.members.size());
    CHECK(withoutLineage(evolab::carriedGenome(a.organisms()[k])) ==
          withoutLineage(set.members[m]));
  }

  // The same seed and set: the same member at every position, at the same place.
  CHECK(second.memberOf == first.memberOf);
  REQUIRE(b.organisms().size() == a.organisms().size());
  for (std::size_t k = 0; k < a.organisms().size(); ++k) {
    CHECK(b.organisms()[k].rootWorldX() == a.organisms()[k].rootWorldX());
    CHECK(b.organisms()[k].rootWorldZ() == a.organisms()[k].rootWorldZ());
  }

  // 60 positions from 13 members: more than one member appears (no distribution pinned).
  const std::set<std::size_t> distinct(first.memberOf.begin(), first.memberOf.end());
  CHECK(distinct.size() >= 2);
}

TEST_CASE("Founder set: a missing member file fails cleanly, naming it", "[part][gate1][founders]") {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "evo-lab-founder-set-test";
  std::filesystem::create_directories(dir);
  const std::filesystem::path file = dir / "missing-member.json";
  {
    std::ofstream out(file);
    out << "{ \"name\": \"broken\", \"note\": \"test\", \"members\": [\""
        << (std::filesystem::path(EVOLAB_SOURCE_DIR) / "data/genomes/gen0-kite.json")
               .generic_string()
        << "\", \"no-such-genome.json\"] }\n";
  }
  evolab::harness::FounderSet set;
  set.name = "untouched";
  std::string error;
  CHECK_FALSE(evolab::harness::loadFounderSetFile(file.string(), set, &error));
  CHECK(error.find("no-such-genome.json") != std::string::npos);
  CHECK(error.find("member 1") != std::string::npos);
  CHECK(set.name == "untouched");  // nothing half-loaded
  CHECK(set.members.empty());

  // A set file that is not there fails the same way.
  CHECK_FALSE(evolab::harness::loadFounderSetFile((dir / "absent.json").string(), set, &error));
  CHECK(error.find("absent.json") != std::string::npos);
  std::filesystem::remove_all(dir);
}
