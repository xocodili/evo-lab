// Free energon strings clump by contact: ligation (D75, 2026-11-27, approved by Paul).
//
// When the head (last byte) of one free string touches the tail (byte 0) of another, within one
// byte pitch (cellSize * kEnergonSegmentUnitFactor), the two join end to end into one string:
// the first's bytes then the second's, tail at the first's tail, head at the second's head.
// Passive physics (D12): no cost, the field's byte value is exactly conserved. Joined strings
// never exceed kEnergonMaxBytesPerBlob. Mouth-anchored, falling and cornucopia strings do not
// join. Joins resolve in id order, each string joins at most once per tick, and the survivor
// keeps the lower id.
//
// D75a (2026-11-27, settled by Paul): ligation is head to tail only, and origin does not matter
// (energon is energon): mixed strings join. The joined string takes the origin, and with it the
// mouth stickiness, of the part with more bytes (on a tie, the lower id's, the survivor's). (No
// decay rate follows origin since D108, and there is no time-to-live since D139, 2026-11-30.)

#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonSpatialIndex.hpp"
#include "sim/EnergonString.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <tuple>
#include <vector>

namespace {

using evolab::EnergonBlob;
using evolab::EnergonField;
using evolab::EnergonOrigin;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kPitch = kCell * evolab::kEnergonSegmentUnitFactor;

// A grounded wet string from (tailX, tailZ) along heading (dx, dz), one byte pitch per byte.
EnergonBlob makeString(std::uint32_t id, float tailX, float tailZ, float dx, float dz,
                       const std::vector<std::uint8_t>& bytes,
                       EnergonOrigin origin = EnergonOrigin::Fragment) {
  EnergonBlob blob;
  blob.id = id;
  evolab::energonBlobAssignBytes(blob, bytes.data(), static_cast<int>(bytes.size()));
  blob.initialBytes = static_cast<std::uint8_t>(bytes.size());
  blob.origin = origin;
  const float length = kPitch * static_cast<float>(bytes.size());
  blob.tailX = tailX;
  blob.tailZ = tailZ;
  blob.headX = tailX + dx * length;
  blob.headZ = tailZ + dz * length;
  evolab::energonBlobSyncCenter(blob);
  blob.grounded = true;
  blob.onWet = true;
  return blob;
}

std::vector<std::uint8_t> run(std::uint8_t first, int count) {
  std::vector<std::uint8_t> bytes;
  for (int i = 0; i < count; ++i) {
    bytes.push_back(static_cast<std::uint8_t>(first + i));
  }
  return bytes;
}

std::vector<std::uint8_t> bytesOf(const EnergonBlob& blob) {
  return std::vector<std::uint8_t>(blob.bytes, blob.bytes + blob.remaining);
}

std::uint64_t fieldValue(const EnergonField& field) {
  std::uint64_t sum = 0;
  for (const EnergonBlob& blob : field.blobs()) {
    for (int i = 0; i < blob.remaining; ++i) {
      sum += blob.bytes[i];
    }
  }
  return sum;
}

const EnergonBlob* byId(const EnergonField& field, std::uint32_t id) {
  for (const EnergonBlob& blob : field.blobs()) {
    if (blob.id == id) {
      return &blob;
    }
  }
  return nullptr;
}

using BlobKey = std::tuple<std::uint32_t, std::vector<std::uint8_t>, float, float, float, float,
                           EnergonOrigin>;

constexpr EnergonOrigin kOrigins[] = {EnergonOrigin::Vent, EnergonOrigin::Signal,
                                      EnergonOrigin::Fragment, EnergonOrigin::Waste,
                                      EnergonOrigin::Cloaca, EnergonOrigin::Feed};

std::vector<BlobKey> snapshot(const EnergonField& field) {
  std::vector<BlobKey> keys;
  for (const EnergonBlob& blob : field.blobs()) {
    keys.emplace_back(blob.id, bytesOf(blob), blob.tailX, blob.tailZ, blob.headX, blob.headZ,
                      blob.origin);
  }
  // Ids are unique: order by id alone.
  std::sort(keys.begin(), keys.end(),
            [](const BlobKey& l, const BlobKey& r) { return std::get<0>(l) < std::get<0>(r); });
  return keys;
}

// A dense random scatter of short strings (random bytes, headings, lengths, origins).
// Origins come from their own stream, so the geometry is the same as before D75a.
std::vector<EnergonBlob> randomScatter(int count, std::uint32_t seed) {
  std::mt19937 rng(seed);
  std::mt19937 originRng(seed ^ 0x9E3779B9u);
  std::uniform_int_distribution<int> originDist(0, static_cast<int>(std::size(kOrigins)) - 1);
  std::uniform_real_distribution<float> pos(-3.0f * kCell, 3.0f * kCell);
  std::uniform_real_distribution<float> angle(0.0f, 6.2831853f);
  std::uniform_int_distribution<int> length(1, 12);
  std::uniform_int_distribution<int> byteDist(1, 255);
  std::vector<EnergonBlob> blobs;
  for (int i = 0; i < count; ++i) {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length(rng)));
    for (std::uint8_t& b : bytes) {
      b = static_cast<std::uint8_t>(byteDist(rng));
    }
    const float a = angle(rng);
    blobs.push_back(makeString(static_cast<std::uint32_t>(i + 1), pos(rng), pos(rng), std::cos(a),
                               std::sin(a), bytes, kOrigins[originDist(originRng)]));
  }
  return blobs;
}

}  // namespace

TEST_CASE("ligation 1: a head touching a tail joins, first string's bytes then the other's",
          "[energon][ligation][part][gate1]") {
  EnergonField field(1);
  // A (id 5) tail at 0, head at 4 pitches; B (id 2) starts half a pitch beyond A's head.
  const EnergonBlob a = makeString(5, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4));
  const EnergonBlob b = makeString(2, a.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4));
  field.injectBlob(a);
  field.injectBlob(b);

  REQUIRE(field.ligateTouchingStrings(kCell) == 1);
  REQUIRE(field.activeCount() == 1);
  const EnergonBlob& joined = field.blobs().front();
  CHECK(joined.id == 2);  // survivor keeps the lower id
  CHECK(bytesOf(joined) == std::vector<std::uint8_t>{1, 2, 3, 4, 11, 12, 13, 14});
  CHECK(joined.tailX == a.tailX);  // byte 0 stays at the first string's tail
  CHECK(joined.headX == b.headX);  // last byte at the second string's head
  CHECK(joined.x == (joined.tailX + joined.headX) * 0.5f);
  CHECK(joined.initialBytes == 8);
  CHECK(field.lastLigationCount() == 1);
  CHECK(field.cumulativeLigations() == 1);

  SECTION("the reverse geometry (B's head at A's tail) puts B's bytes first") {
    EnergonField f2(1);
    const EnergonBlob b2 = makeString(2, -10.0f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4));
    const EnergonBlob a2 = makeString(5, b2.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(1, 4));
    f2.injectBlob(a2);
    f2.injectBlob(b2);
    REQUIRE(f2.ligateTouchingStrings(kCell) == 1);
    CHECK(bytesOf(f2.blobs().front()) == std::vector<std::uint8_t>{11, 12, 13, 14, 1, 2, 3, 4});
  }
}

TEST_CASE("ligation 2: strings that are not touching end to end do not join",
          "[energon][ligation][part][gate1]") {
  SECTION("gap wider than one byte pitch") {
    EnergonField field(1);
    const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4));
    field.injectBlob(a);
    field.injectBlob(makeString(2, a.headX + 1.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4)));
    CHECK(field.ligateTouchingStrings(kCell) == 0);
    CHECK(field.activeCount() == 2);
  }
  SECTION("head to head and tail to tail are not compatible ends") {
    EnergonField field(1);
    const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4));
    // B points the other way: its head sits next to A's head.
    field.injectBlob(a);
    field.injectBlob(
        makeString(2, a.headX + 4.5f * kPitch, 0.0f, -1.0f, 0.0f, run(11, 4)));
    // C's tail sits next to A's tail.
    field.injectBlob(makeString(3, a.tailX - 0.5f * kPitch, 0.0f, -1.0f, 0.0f, run(21, 4)));
    CHECK(field.ligateTouchingStrings(kCell) == 0);
    CHECK(field.activeCount() == 3);
  }
}

TEST_CASE("ligation 3: a pair longer than kEnergonMaxBytesPerBlob together does not join",
          "[energon][ligation][part][gate1]") {
  EnergonField field(1);
  const int max = evolab::kEnergonMaxBytesPerBlob;
  const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, max / 2 + 1));
  field.injectBlob(a);
  field.injectBlob(makeString(2, a.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(100, max / 2)));
  CHECK(field.ligateTouchingStrings(kCell) == 0);
  CHECK(field.activeCount() == 2);

  SECTION("exactly the limit joins") {
    EnergonField f2(1);
    const EnergonBlob a2 = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, max / 2));
    f2.injectBlob(a2);
    f2.injectBlob(makeString(2, a2.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(100, max / 2)));
    REQUIRE(f2.ligateTouchingStrings(kCell) == 1);
    CHECK(f2.blobs().front().remaining == max);
  }
}

TEST_CASE("ligation 4: a mouth-anchored string does not join", "[energon][ligation][part][gate1]") {
  EnergonField field(1);
  const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4));
  field.injectBlob(a);
  field.injectBlob(makeString(2, a.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4)));
  field.setMouthAnchor(2, 77, 3, a.headX + kPitch, 0.0f);
  REQUIRE(field.blobHasMouthAnchor(2));
  CHECK(field.ligateTouchingStrings(kCell) == 0);
  CHECK(field.activeCount() == 2);
}

TEST_CASE("ligation 5: a falling string does not join until it lands", "[energon][ligation][part][gate1]") {
  EnergonField field(1);
  const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4));
  EnergonBlob falling = makeString(2, a.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4));
  falling.grounded = false;
  falling.onWet = false;
  falling.y = 30.0f;
  field.injectBlob(a);
  field.injectBlob(falling);
  CHECK(field.ligateTouchingStrings(kCell) == 0);
  CHECK(field.activeCount() == 2);

  SECTION("cornucopia strings do not join either") {
    EnergonField f2(1);
    EnergonBlob feed = makeString(3, a.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4));
    feed.cornucopia = true;
    f2.injectBlob(a);
    f2.injectBlob(feed);
    CHECK(f2.ligateTouchingStrings(kCell) == 0);
  }
}

TEST_CASE("ligation 6: the field's byte value is conserved exactly", "[energon][ligation][law][gate1]") {
  EnergonField field(1);
  for (const EnergonBlob& blob : randomScatter(400, 2026)) {
    field.injectBlob(blob);
  }
  const std::uint64_t value0 = fieldValue(field);
  std::uint64_t bytes0 = 0;
  for (const EnergonBlob& blob : field.blobs()) {
    bytes0 += blob.remaining;
  }

  int totalJoins = 0;
  for (int tick = 0; tick < 8; ++tick) {
    const int countBefore = field.activeCount();
    const int joins = field.ligateTouchingStrings(kCell);
    CHECK(field.activeCount() == countBefore - joins);  // one fewer string per join
    totalJoins += joins;
    CHECK(fieldValue(field) == value0);
  }
  std::uint64_t bytes1 = 0;
  for (const EnergonBlob& blob : field.blobs()) {
    bytes1 += blob.remaining;
    CHECK(blob.remaining <= evolab::kEnergonMaxBytesPerBlob);
  }
  CHECK(totalJoins > 0);
  CHECK(bytes1 == bytes0);
  CHECK(field.cumulativeLigations() == static_cast<std::uint64_t>(totalJoins));
}

TEST_CASE("ligation 7: the outcome does not depend on the order of the blob vector",
          "[energon][ligation][law][gate1]") {
  const std::vector<EnergonBlob> scatter = randomScatter(300, 7);
  EnergonField forward(1);
  EnergonField reversed(1);
  for (const EnergonBlob& blob : scatter) {
    forward.injectBlob(blob);
  }
  for (auto it = scatter.rbegin(); it != scatter.rend(); ++it) {
    reversed.injectBlob(*it);
  }
  for (int tick = 0; tick < 6; ++tick) {
    const int jf = forward.ligateTouchingStrings(kCell);
    const int jr = reversed.ligateTouchingStrings(kCell);
    CHECK(jf == jr);
    CHECK(snapshot(forward) == snapshot(reversed));
  }
  CHECK(forward.cumulativeLigations() > 0);
}

TEST_CASE("ligation 8: a line of fragments clumps into a few long strings over a few ticks",
          "[energon][ligation][part][gate1]") {
  EnergonField field(1);
  constexpr int kFragments = 32;
  constexpr int kBytes = 4;
  float x = -20.0f * kCell;
  std::vector<std::uint8_t> expected;
  for (int i = 0; i < kFragments; ++i) {
    const std::vector<std::uint8_t> bytes = run(static_cast<std::uint8_t>(1 + i * kBytes), kBytes);
    expected.insert(expected.end(), bytes.begin(), bytes.end());
    const EnergonBlob blob = makeString(static_cast<std::uint32_t>(i + 1), x, 0.0f, 1.0f, 0.0f,
                                        bytes);
    field.injectBlob(blob);
    x = blob.headX + 0.5f * kPitch;
  }
  const std::uint64_t value0 = fieldValue(field);

  // Each string joins at most once per tick, so pairs double until every string is at the cap:
  // 32 -> 16 -> 8 -> 4 -> 2 at kEnergonMaxBytesPerBlob 64 (was 32 -> 16 -> 8 -> 4 at 32; the cap
  // rose to the axon channel's 64 on 2026-11-29, so the fixture's 128 bytes end as 128 / cap
  // strings, derived from the cap).
  int count = kFragments;
  while (count * evolab::kEnergonMaxBytesPerBlob > kFragments * kBytes) {
    CHECK(field.ligateTouchingStrings(kCell) == count / 2);
    count /= 2;
    CHECK(field.activeCount() == count);
  }
  CHECK(count == kFragments * kBytes / evolab::kEnergonMaxBytesPerBlob);
  CHECK(field.ligateTouchingStrings(kCell) == 0);  // all at kEnergonMaxBytesPerBlob

  std::vector<EnergonBlob> strings(field.blobs().begin(), field.blobs().end());
  std::sort(strings.begin(), strings.end(),
            [](const EnergonBlob& l, const EnergonBlob& r) { return l.tailX < r.tailX; });
  std::vector<std::uint8_t> joined;
  for (const EnergonBlob& s : strings) {
    CHECK(s.remaining == evolab::kEnergonMaxBytesPerBlob);
    const std::vector<std::uint8_t> b = bytesOf(s);
    joined.insert(joined.end(), b.begin(), b.end());
  }
  CHECK(joined == expected);  // byte order along the line survives every join
  CHECK(fieldValue(field) == value0);
  CHECK(byId(field, 1) != nullptr);
}

TEST_CASE("ligation 9: head to tail only, even when a head-head or tail-tail contact is closer",
          "[energon][ligation][D75a][part][gate1]") {
  EnergonField field(1);
  // A runs +x. B points back at A: B's head is a tenth of a pitch from A's head. C's tail is
  // half a pitch from A's head (and under half a pitch from B's head, but A resolves first by
  // id). D runs -x from just behind A's tail: tail-tail at 0.1 pitch.
  const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4));
  const EnergonBlob b = makeString(2, a.headX + 4.1f * kPitch, 0.0f, -1.0f, 0.0f, run(11, 4));
  const EnergonBlob c = makeString(3, a.headX + 0.3f * kPitch, 0.4f * kPitch, 0.0f, 1.0f,
                                   run(21, 4));
  const EnergonBlob d = makeString(4, a.tailX - 0.1f * kPitch, 0.0f, -1.0f, 0.0f, run(31, 4));
  for (const EnergonBlob& blob : {a, b, c, d}) {
    field.injectBlob(blob);
  }
  REQUIRE(field.ligateTouchingStrings(kCell) == 1);
  REQUIRE(field.activeCount() == 3);
  const EnergonBlob* joined = byId(field, 1);
  REQUIRE(joined != nullptr);
  CHECK(bytesOf(*joined) == std::vector<std::uint8_t>{1, 2, 3, 4, 21, 22, 23, 24});  // A then C
  CHECK(byId(field, 2) != nullptr);
  CHECK(byId(field, 3) == nullptr);
  CHECK(byId(field, 4) != nullptr);
  // B and D only ever offer head-head or tail-tail contacts: nothing more joins.
  CHECK(field.ligateTouchingStrings(kCell) == 0);
}

TEST_CASE("ligation 10: strings of any two origins join (energon is energon)",
          "[energon][ligation][D75a][part][gate1]") {
  for (const EnergonOrigin tailOrigin : kOrigins) {
    for (const EnergonOrigin headOrigin : kOrigins) {
      EnergonField field(1);
      const EnergonBlob a = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4), tailOrigin);
      field.injectBlob(a);
      field.injectBlob(
          makeString(2, a.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 4), headOrigin));
      CHECK(field.ligateTouchingStrings(kCell) == 1);
      CHECK(field.activeCount() == 1);
    }
  }
}

TEST_CASE("ligation 11: the joined string takes origin from the part with more bytes",
          "[energon][ligation][D75a][part][gate1]") {
  // The two geometries x the two id assignments: the larger part is the tail or head part, and
  // the lower or higher id. The larger part's origin always wins.
  struct Case {
    bool largerFirst;     // the larger part supplies the tail (bytes come first)
    bool largerLowerId;   // the larger part has the lower id
  };
  for (const Case c : {Case{true, true}, Case{true, false}, Case{false, true}, Case{false, false}}) {
    EnergonField field(1);
    const std::uint32_t largeId = c.largerLowerId ? 3 : 8;
    const std::uint32_t smallId = c.largerLowerId ? 8 : 3;
    const std::vector<std::uint8_t> largeBytes = run(1, 6);
    const std::vector<std::uint8_t> smallBytes = run(101, 2);
    EnergonBlob firstPart;
    EnergonBlob secondPart;
    if (c.largerFirst) {
      firstPart = makeString(largeId, 0.0f, 0.0f, 1.0f, 0.0f, largeBytes,
                             EnergonOrigin::Waste);
      secondPart = makeString(smallId, firstPart.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f,
                              smallBytes, EnergonOrigin::Vent);
    } else {
      firstPart = makeString(smallId, 0.0f, 0.0f, 1.0f, 0.0f, smallBytes,
                             EnergonOrigin::Vent);
      secondPart = makeString(largeId, firstPart.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f,
                              largeBytes, EnergonOrigin::Waste);
    }
    field.injectBlob(firstPart);
    field.injectBlob(secondPart);
    REQUIRE(field.ligateTouchingStrings(kCell) == 1);
    REQUIRE(field.activeCount() == 1);
    const EnergonBlob& joined = field.blobs().front();
    CHECK(joined.id == 3);
    CHECK(joined.remaining == 8);
    CHECK(joined.origin == EnergonOrigin::Waste);  // the 6-byte part
    // (Until 2026-11-29 the decay rate followed origin, checked here; since D108 every string
    // decays at one rate, so there is no rate to inherit.)
  }

  SECTION("a tie takes the lower id's origin, whichever end it supplies") {
    for (const bool lowerFirst : {true, false}) {
      EnergonField field(1);
      const std::uint32_t firstId = lowerFirst ? 4 : 9;
      const std::uint32_t secondId = lowerFirst ? 9 : 4;
      const EnergonOrigin firstOrigin =
          lowerFirst ? EnergonOrigin::Fragment : EnergonOrigin::Vent;
      const EnergonOrigin secondOrigin =
          lowerFirst ? EnergonOrigin::Vent : EnergonOrigin::Fragment;
      const EnergonBlob f =
          makeString(firstId, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 4), firstOrigin);
      const EnergonBlob s = makeString(secondId, f.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f,
                                       run(11, 4), secondOrigin);
      field.injectBlob(s);
      field.injectBlob(f);
      REQUIRE(field.ligateTouchingStrings(kCell) == 1);
      const EnergonBlob& joined = field.blobs().front();
      CHECK(joined.id == 4);
      CHECK(joined.origin == EnergonOrigin::Fragment);  // id 4's origin in both geometries
    }
  }

  SECTION("a sticky larger part makes a sticky string: Vent 5 B + Waste 3 B is Vent") {
    EnergonField field(1);
    const EnergonBlob w = makeString(1, 0.0f, 0.0f, 1.0f, 0.0f, run(1, 3),
                                     EnergonOrigin::Waste);
    field.injectBlob(w);
    field.injectBlob(makeString(2, w.headX + 0.5f * kPitch, 0.0f, 1.0f, 0.0f, run(11, 5),
                                EnergonOrigin::Vent));
    REQUIRE(field.ligateTouchingStrings(kCell) == 1);
    CHECK(field.blobs().front().id == 1);
    CHECK(field.blobs().front().origin == EnergonOrigin::Vent);
  }
}

TEST_CASE("ligation 12: shuffled input order gives the same strings, origins included",
          "[energon][ligation][D75a][law][gate1]") {
  const std::vector<EnergonBlob> scatter = randomScatter(300, 11);
  EnergonField reference(1);
  for (const EnergonBlob& blob : scatter) {
    reference.injectBlob(blob);
  }
  std::vector<std::vector<BlobKey>> expected;
  std::vector<int> expectedJoins;
  for (int tick = 0; tick < 6; ++tick) {
    expectedJoins.push_back(reference.ligateTouchingStrings(kCell));
    expected.push_back(snapshot(reference));
  }
  REQUIRE(reference.cumulativeLigations() > 0);
  // Mixed-origin joins happened: at least one survivor's origin differs from its input origin.
  bool originChanged = false;
  for (const EnergonBlob& blob : reference.blobs()) {
    originChanged = originChanged || blob.origin != scatter[blob.id - 1].origin;
  }
  CHECK(originChanged);

  for (std::uint32_t seed : {1u, 2u, 3u, 4u}) {
    std::vector<EnergonBlob> shuffled = scatter;
    std::mt19937 rng(seed);
    std::shuffle(shuffled.begin(), shuffled.end(), rng);
    EnergonField field(1);
    for (const EnergonBlob& blob : shuffled) {
      field.injectBlob(blob);
    }
    for (int tick = 0; tick < 6; ++tick) {
      CHECK(field.ligateTouchingStrings(kCell) == expectedJoins[static_cast<std::size_t>(tick)]);
      CHECK(snapshot(field) == expected[static_cast<std::size_t>(tick)]);
    }
  }
}

// QA 2026-12-02: the spatial index keeps its buckets between rebuilds (emptied, not erased), so
// "nothing indexed -> scan every string" must not read the bucket count: after a rebuild that
// indexed nothing, a query still finds a grounded wet string by the full scan.
TEST_CASE("energon spatial index with nothing indexed scans every string",
          "[energon][part][gate1]") {
  evolab::EnergonBlob blob;
  blob.grounded = true;
  blob.onWet = true;
  blob.x = blob.headX = blob.tailX = 1.0f;
  blob.z = blob.headZ = blob.tailZ = 1.0f;
  std::vector<evolab::EnergonBlob> blobs{blob};

  evolab::EnergonSpatialIndex index;
  index.rebuild(blobs, 1.2f, 50.0f);  // indexed: its buckets now exist
  int found = 0;
  index.forEachNear(1.0f, 1.0f, 0.5f, blobs, [&](const evolab::EnergonBlob&) { ++found; });
  REQUIRE(found == 1);

  std::vector<evolab::EnergonBlob> none;
  index.rebuild(none, 1.2f, 50.0f);  // nothing indexed; the emptied buckets remain
  blobs[0].x = blobs[0].headX = blobs[0].tailX = -20.0f;  // a string that arrived since
  found = 0;
  index.forEachNear(-20.0f, 1.0f, 0.5f, blobs, [&](const evolab::EnergonBlob&) { ++found; });
  REQUIRE(found == 1);
}
