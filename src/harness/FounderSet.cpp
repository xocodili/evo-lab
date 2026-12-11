#include "harness/FounderSet.hpp"

#include "harness/MiniJson.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/GenomeIO.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace evolab::harness {

bool loadFounderSetFile(const std::string& path, FounderSet& out, std::string* error) {
  const auto fail = [&](const std::string& why) {
    if (error != nullptr) *error = why;
    return false;
  };
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return fail("founder set " + path + ": cannot open");
  }
  std::ostringstream text;
  text << file.rdbuf();
  json::Value doc;
  std::string why;
  if (!json::parse(text.str(), doc, &why)) {
    return fail("founder set " + path + ": " + why);
  }
  if (doc.type != json::Value::Type::Object) {
    return fail("founder set " + path + ": not a JSON object");
  }
  FounderSet set;
  set.path = path;
  if (const json::Value* name = doc.find("name"); name != nullptr) {
    if (name->type != json::Value::Type::String) {
      return fail("founder set " + path + ": \"name\" is not a string");
    }
    set.name = name->text;
  }
  if (const json::Value* note = doc.find("note"); note != nullptr) {
    if (note->type != json::Value::Type::String) {
      return fail("founder set " + path + ": \"note\" is not a string");
    }
    set.note = note->text;
  }
  const json::Value* members = doc.find("members");
  if (members == nullptr || members->type != json::Value::Type::Array) {
    return fail("founder set " + path + ": no \"members\" array");
  }
  if (members->items.empty()) {
    return fail("founder set " + path + ": \"members\" is empty");
  }
  const std::filesystem::path folder = std::filesystem::path(path).parent_path();
  for (std::size_t i = 0; i < members->items.size(); ++i) {
    const json::Value& item = members->items[i];
    if (item.type != json::Value::Type::String || item.text.empty()) {
      return fail("founder set " + path + ": member " + std::to_string(i) +
                  " is not a file path");
    }
    std::filesystem::path member(item.text);
    if (member.is_relative()) {
      member = folder / member;
    }
    const std::string memberPath = member.lexically_normal().string();
    Genome genome;
    std::string genomeError;
    if (!loadGenomeFile(memberPath, genome, &genomeError)) {
      return fail("founder set " + path + ": member " + std::to_string(i) + " (" + memberPath +
                  "): " + genomeError);
    }
    set.memberPaths.push_back(memberPath);
    set.members.push_back(std::move(genome));
  }
  out = std::move(set);
  return true;
}

FounderSeeding seedFounders(CellPopulation& cells, const BarrenWorld& world, float cellSize,
                            float heightScale, int count, const FounderSet& set) {
  FounderSeeding seeding;
  cells.seedGenomePool(world, cellSize, heightScale, count, set.members, &seeding.memberOf);
  seeding.perMember.assign(set.members.size(), 0);
  for (const std::size_t m : seeding.memberOf) {
    ++seeding.perMember[m];
  }
  return seeding;
}

}  // namespace evolab::harness
