// Retired 2026-12-04 (agent "wirein"; D180, Paul 2026-12-04: "structural change comes from the
// program mutating"). These tests measured the copy's old direct structural errors of the plan,
// which copyGenomeWithEntropy no longer makes: locus duplication and insertion (grow 8, grow 9,
// hand 5, socket 4) and the reversed-axon insertion (budding 7). Kept as text for the record; not
// built (tests/retired is not in the build). Their helpers stay in the files they came from.
// The invariant that replaces them: "copy 1" in tests/unit/test_program_world.cpp (the copy never
// changes the loci or axon counts; structure comes only through the program).

// From tests/unit/test_axon_growth.cpp
TEST_CASE("grow 8: 2,000 gen-0 bud copies: duplicates are seated by the cell alone, and the axons "
          "their original blocks end at it",
          "[growth][axon-growth][genome][part][gate1]") {
  // D67 stands for the cell (D99): a duplicate needs a socket with room for itself and its seat
  // bone; its other axons grow by ray cast. Until 2026-11-28 a duplicate of a kite cell had a
  // straight bone across the diamond from every socket, so none was seated (0 of 800 copies).
  const evolab::Genome germ = evolab::gen0KiteGenome();
  // The placenta where gestation puts it: off the computer's bud site (read off the genome).
  const evolab::SocketTypes& computer = evolab::genomeLocusGenes(germ, C)->socketTypes;
  const auto site = std::find(computer.begin(), computer.end(), SocketType::BudSite);
  REQUIRE(site != computer.end());
  const evolab::PlacentaPlan placenta{true, static_cast<std::uint8_t>(site - computer.begin())};
  constexpr int kCopies = 2000;
  int copiesWithDuplicate = 0;
  std::map<AxonGrowthOutcome, int> outcomes;
  int blockedByOriginal = 0;
  int duplicateAxons = 0;
  int copiesUnseated = 0;  // a new cell with no socket with room: the bud dies (grow 9)
  for (int k = 0; k < kCopies; ++k) {
    evolab::Rng rng(static_cast<std::uint64_t>(30000 + k));
    evolab::GenomeCopyReport report;
    const evolab::Genome c = evolab::copyGenomeWithEntropy(
        germ, rng, evolab::worldCopyRates(evolab::kEntropyRate), placenta, &report);
    copiesUnseated += report.lociUnseated > 0 ? 1 : 0;
    // A duplicate: a new locus whose wiring copies a kite cell's (more than one axon).
    for (const evolab::StemLocusSpec& locus : c.morphology.loci) {
      if (locus.nodeId <= 4) {
        continue;
      }
      int wires = 0;
      for (const evolab::AxonGenes& a : c.axons) {
        wires += a.srcLocusId == locus.nodeId || a.dstLocusId == locus.nodeId ? 1 : 0;
      }
      if (wires <= 1) {
        continue;  // an insertion (one bone)
      }
      ++copiesWithDuplicate;
      // Its original: the kite cell of its type.
      std::uint32_t original = 0;
      for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
        original = l.type == locus.type ? l.nodeId : original;
      }
      std::vector<evolab::AxonGrowthResult> growth;
      evolab::growGenomeAtPlan(c, &growth);
      for (std::size_t i = 0; i < c.axons.size(); ++i) {
        const evolab::AxonGenes& a = c.axons[i];
        if (a.srcLocusId != locus.nodeId && a.dstLocusId != locus.nodeId) {
          continue;
        }
        if (!growth[i].grown) {
          continue;
        }
        ++duplicateAxons;
        ++outcomes[growth[i].outcome];
        if (growth[i].outcome != AxonGrowthOutcome::Target &&
            growth[i].outcome != AxonGrowthOutcome::Nothing && growth[i].hitNodeId == original) {
          ++blockedByOriginal;
        }
      }
    }
  }
  std::cout << "[grow 8] " << kCopies << " copies: " << copiesWithDuplicate
            << " with a seated duplicate; its " << duplicateAxons << " axons: target "
            << outcomes[AxonGrowthOutcome::Target] << ", bonded into another cell "
            << outcomes[AxonGrowthOutcome::OtherCell] << ", loose at a surface "
            << outcomes[AxonGrowthOutcome::Surface] << ", loose at full reach "
            << outcomes[AxonGrowthOutcome::Nothing] << "; stopped by the original "
            << blockedByOriginal << "; copies with a new cell without room (bud dies) "
            << copiesUnseated << '\n';
  // Duplications are about 0.35 x 3% of 4 loci per copy: expect ~84; at least a few dozen seated.
  CHECK(copiesWithDuplicate >= 30);
  CHECK(outcomes[AxonGrowthOutcome::Surface] + outcomes[AxonGrowthOutcome::OtherCell] > 0);
  CHECK(blockedByOriginal > 0);
  // Some duplications still find no socket with room for the cell itself (D67).
  CHECK(copiesUnseated > 0);
}

// From tests/unit/test_axon_growth.cpp
TEST_CASE("grow 9: a copy that cannot seat a new cell (no socket with room, D67) dooms its bud: "
          "the bud dies in the next reproduction pass, its placenta recycled, the ledger exact",
          "[growth][axon-growth][budding][genome][part][gate1]") {
  // D99 (Q24, Paul 2026-11-28): "D67 stands for the cell itself (no socket with room: the
  // duplication fails and the bud dies)". The first forced start, at the world's rates, whose copy
  // reports a new cell without room; then one reproduction pass.
  Room room;
  const evolab::Organism parent = *room.camper();
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  const evolab::Genome germ = evolab::extractGenome(parent);
  const evolab::PlacentaPlan placenta{
      true, evolab::testsupport::budSiteSocket(parent, parent.computerNodeId)};
  int seed = 0;
  evolab::Organism mother;
  for (int s = 1; s <= 2000 && seed == 0; ++s) {
    evolab::GenomeCopyReport report;
    {
      evolab::Rng same(static_cast<std::uint64_t>(s));  // the copy is the start's first draw
      evolab::copyGenomeWithEntropy(germ, same, evolab::worldCopyRates(evolab::kEntropyRate),
                                    placenta, &report);
    }
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(s));
    REQUIRE(evolab::initiateBud(m, C, kCell, 0, evolab::kEntropyRate, rng, options));
    // The flag follows the copy's report exactly.
    REQUIRE(m.buds.front().unseatedCell == (report.lociUnseated > 0));
    if (report.lociUnseated > 0) {
      seed = s;
      mother = m;
    }
  }
  REQUIRE(seed != 0);
  CAPTURE(seed);
  const std::uint32_t placentaId = mother.buds.front().placentaNodeId;
  const std::size_t hubStoreBefore = mother.findNode(C)->store.size();
  const std::int64_t driftBefore = evolab::stem::organismLedgerDrift(mother);
  std::vector<evolab::Organism> population{mother};
  std::uint32_t nextId = 900;
  evolab::ParthenogenesisPassOptions passOptions;  // no forced start: only the bud is in play
  const evolab::ReproductionPassReport report = evolab::tickParthenogenesisPass(
      population, room.energon, room.world, kCell, kHeight, 1, nextId, passOptions);
  const evolab::Organism& after = population.front();
  CHECK(report.budsReleased == 1);
  CHECK(report.buildSteps == 0);  // it builds nothing
  CHECK(report.births == 0);
  CHECK(after.buds.empty());
  CHECK(after.findNode(placentaId) == nullptr);
  for (const evolab::NeuralAxon& a : after.neuralAxons) {
    CHECK_FALSE(a.cord);
  }
  // The placenta's store went back up its cord to the hub (D35: a dying cell's last act).
  CHECK(after.findNode(C)->store.size() >= hubStoreBefore);
  CHECK(report.energyDrift == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);
  CHECK(evolab::stem::organismLedgerDrift(after) == driftBefore);
  // The same start with the copy exact builds its first step instead.
  {
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::ParthenogenesisPassOptions exact = options;
    exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    REQUIRE(evolab::initiateBud(m, C, kCell, 0, evolab::kEntropyRate, rng, exact));
    CHECK_FALSE(m.buds.front().unseatedCell);
  }
}

// From tests/unit/test_budding.cpp
TEST_CASE("budding 7: a reversed-axon insertion can create a twin, a wire of its own",
          "[budding][twins][part][gate1]") {
  CleanRoom room;
  const evolab::Genome germline = evolab::extractGenome(*room.camper());
  const auto edgeCount = [](const evolab::Genome& g, std::uint32_t s, std::uint32_t d) {
    return std::count_if(g.axons.begin(), g.axons.end(), [&](const evolab::AxonGenes& a) {
      return a.srcLocusId == s && a.dstLocusId == d;
    });
  };
  // Find a copy whose only structural change is one reversed insertion: one extra record, on an
  // edge whose reverse is in the genome, carrying the reverse edge's genes (a duplication would
  // carry its own edge's genes; every gen-0 axon's genes differ).
  std::optional<evolab::Genome> found;
  evolab::AxonGenes inserted;
  for (int i = 0; i < 20000 && !found; ++i) {
    evolab::Rng rng(static_cast<std::uint64_t>(i) + 70000);
    const evolab::Genome c = evolab::copyGenomeWithEntropy(
        germline, rng,
        evolab::GenomeCopyRates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)});
    if (c.morphology.loci.size() != germline.morphology.loci.size() ||
        c.axons.size() != germline.axons.size() + 1) {
      continue;
    }
    const evolab::AxonGenes& extra = c.axons.back();
    const evolab::AxonGenes* reverseSource = nullptr;
    for (const evolab::AxonGenes& a : germline.axons) {
      if (a.srcLocusId == extra.dstLocusId && a.dstLocusId == extra.srcLocusId) {
        reverseSource = &a;
      }
    }
    // The reverse edge's genes, its bone run the other way (bones are axons, 2026-11-26).
    evolab::AxonGenes reversed;
    if (reverseSource != nullptr) {
      reversed = *reverseSource;
      // Held to 6 decimals, as the copy holds every real gene (D121).
      reversed.boneAngle = evolab::geneDecimal(engine::core::kinematics::normalizeAngle(
          reversed.boneAngle + engine::core::kinematics::kPi));
    }
    if (reverseSource != nullptr && axonGenesEqual(reversed, extra) &&
        edgeCount(c, extra.srcLocusId, extra.dstLocusId) == 2) {
      found = c;
      inserted = extra;
    }
  }
  REQUIRE(found.has_value());
  const std::uint32_t s = inserted.srcLocusId;
  const std::uint32_t d = inserted.dstLocusId;
  CHECK(edgeCount(germline, s, d) == 1);

  // Built: two wires on (s, d), two ids, and both carry energy.
  evolab::Organism body = evolab::buildBodyFromGenome(*found);
  std::vector<std::uint32_t> twinIds;
  for (const evolab::NeuralAxon& a : body.neuralAxons) {
    if (a.srcNodeId == s && a.dstNodeId == d) {
      twinIds.push_back(a.id);
    }
  }
  REQUIRE(twinIds.size() == 2);
  CHECK(twinIds[0] != twinIds[1]);
  for (evolab::SkeletonNode& n : body.nodes) {  // every cell full (booked as a birth credit)
    const std::size_t cap = evolab::capacity::storeCapacity(body, n);
    n.store.assign(cap, evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn += cap;
  }
  evolab::SkeletonNode* receiver = body.findNode(d);
  evolab::stem::spendFromCell(body, *receiver, static_cast<std::uint32_t>(receiver->store.size()));
  REQUIRE(body.findNode(s)->store.size() > 0);
  // The twins share one socket at the sender; it drives it (a mutant gene value, push v2).
  const std::uint8_t socket = body.findNeuralAxonById(twinIds[0])->srcSocket;
  CHECK(body.findNeuralAxonById(twinIds[1])->srcSocket == socket);
  for (evolab::RegisterTemplate& t : body.findNode(s)->energyRegister.templates) {
    t.drive[socket] = evolab::valveLevel(1.0f);
  }
  evolab::Rng rng(3);
  evolab::stem::push(body, 1, evolab::kEntropyRate, rng);
  for (std::uint32_t id : twinIds) {
    INFO("twin id " << id);
    CHECK(body.findNeuralAxonById(id)->lastCarriedBytes > 0);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(body) == 0);
  // The round trip keeps both.
  CHECK(edgeCount(evolab::extractGenome(body), s, d) == 2);
}

// From tests/unit/test_socket_types.cpp
TEST_CASE("socket 4: the seating of a copy uses the child's hand", "[socket-types][handedness][part][gate1]") {
  // Since 2026-11-27 (e) the hand's flip is drawn before the structural errors, so a new locus is
  // seated in the hand the child will have. With no jitter the genome the structural errors work
  // on is the germ with the child's hand, so the seat is what the same structural error gives
  // there. The gen-0 kite (D79, 2026-11-27) is wired every cell to every other with every bone
  // held, and a duplicate of any of its cells has a held bone across another cell from every
  // socket, so every duplication is lost (hand 2); this samples insertions (one bone, seated by the
  // same search). Until then it sampled the torpedo's duplicates.
  //
  // Since D98 each cell counts in its hand and the child of a flip is the mirror body, so the
  // seat is the same socket of the count in either hand, at the mirror place: this asserted that
  // the hand changed the seat (handMatters >= 1), and now asserts it does not, and that the new
  // cell sits at the mirror of where the parent's hand puts it.
  Room room;
  const Genome germ = evolab::extractGenome(*room.camper());
  const evolab::GenomeCopyRates rates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)};
  int checked = 0;
  int handMatters = 0;
  for (int k = 0; k < 40000 && checked < 6; ++k) {
    evolab::Rng rng(static_cast<std::uint64_t>(120000 + k));
    evolab::GenomeCopyReport report;
    const Genome c = evolab::copyGenomeWithEntropy(germ, rng, rates, {}, &report);
    if (c.organism.handedness == germ.organism.handedness ||
        c.morphology.loci.size() != germ.morphology.loci.size() + 1 ||
        report.bondsReseated > 0 || report.bondsFailed > 0 ||
        evolab::testsupport::anySocketListChanged(report)) {
      continue;  // (a re-seat after the type draws, or a socket-count error, D92, could move or
                 // renumber the seat)
    }
    const evolab::StemLocusSpec& added = c.morphology.loci.back();
    // An insertion: one bone, from the locus it was drawn on.
    std::uint32_t attach = 0;
    int wires = 0;
    for (const evolab::AxonGenes& a : c.axons) {
      if (a.srcLocusId == added.nodeId || a.dstLocusId == added.nodeId) {
        ++wires;
        attach = a.srcLocusId == added.nodeId ? a.dstLocusId : a.srcLocusId;
      }
    }
    if (attach == 0 || wires != 1) {
      continue;
    }
    Genome child = withHand(germ, c.organism.handedness);
    Genome parent = germ;
    evolab::Rng r1(1);
    evolab::Rng r2(1);
    REQUIRE(evolab::insertGenomeLocus(child, attach, r1));
    REQUIRE(evolab::insertGenomeLocus(parent, attach, r2));
    const std::uint32_t newId = child.morphology.loci.back().nodeId;
    const std::uint8_t expected = socketAt(child, attach, newId);
    const std::uint8_t seat = socketAt(c, attach, added.nodeId);
    INFO("attach " << attach);
    CHECK(seat == expected);
    handMatters += socketAt(parent, attach, parent.morphology.loci.back().nodeId) != seat ? 1 : 0;
    // The mirror place: the new cell's layout position relative to the first cell, x -> -x.
    evolab::Organism lc;
    evolab::Organism lp;
    REQUIRE(evolab::plannedLayout(child, child.fruiting.buildOrder.front(), lc));
    REQUIRE(evolab::plannedLayout(parent, parent.fruiting.buildOrder.front(), lp));
    REQUIRE(lc.findNode(newId) != nullptr);
    REQUIRE(lp.findNode(newId) != nullptr);
    CHECK(lc.findNode(newId)->worldX == Catch::Approx(-lp.findNode(newId)->worldX).margin(1.0e-4));
    CHECK(lc.findNode(newId)->worldZ == Catch::Approx(lp.findNode(newId)->worldZ).margin(1.0e-4));
    ++checked;
  }
  std::cout << "[socket 4] flipped copies with one insertion checked " << checked
            << ", seat differs from the parent's hand in " << handMatters << '\n';
  CHECK(checked >= 3);
  CHECK(handMatters == 0);
}

// From tests/unit/test_handedness.cpp
TEST_CASE("hand 5: 2,000 gen-0 bud copies: every added locus has room in the child's planned "
          "layout with the placenta in it; nothing is seated on the placenta's spot",
          "[handedness][growth][budding][part][.aspire]") {
  Gen0 room;
  const evolab::Organism& parent = room.camper();
  const Genome germ = evolab::extractGenome(parent);
  std::uint32_t germMax = 0;
  for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
    germMax = std::max(germMax, l.nodeId);
  }
  int copiesAdding = 0;
  int addedLoci = 0;
  int addedUnclear = 0;
  int blockedPlans = 0;
  int blockedOnAddedLocus = 0;
  int blockedOnPlacenta = 0;
  int blockedDisconnected = 0;
  int flips = 0;
  int typeFlips = 0;
  int bondsReseated = 0;
  int bondsFailed = 0;
  int copiesWithFailedBond = 0;
  // Copies left with no bud site at all.
  int copiesWithoutBudSite = 0;
  // In copies where something removed after the seating changed the layout: a bond that failed
  // (D72), or a locus or axon deletion drawn later in the same copy.
  int addedUnclearAfterFailure = 0;
  int blockedWithFailedBond = 0;
  // Blocked plans with no failed bond, no removal after the seating and a bone to a built cell:
  // nothing the copy did explains the block.
  int blockedUnexplained = 0;
  // Since 2026-11-27 (e) the forced start picks its bud site before the copy, so the copy knows
  // where the placenta will be: the gen-0 computer's bud site (read off the body: its socket in
  // the computer's own count since D98; it was the literal 2).
  const evolab::PlacentaPlan placenta{
      true, evolab::testsupport::budSiteSocket(parent, parent.computerNodeId)};
  for (int seed = 1; seed <= 2000; ++seed) {
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    bool failedBond = false;
    bool swungLimb = false;
    {
      // The same copy as the start makes (the copy is its first draw), with its report.
      evolab::Rng same(static_cast<std::uint64_t>(seed));
      evolab::GenomeCopyReport report;
      evolab::copyGenomeWithEntropy(germ, same, evolab::worldCopyRates(evolab::kEntropyRate),
                                    placenta, &report);
      failedBond = report.bondsFailed > 0;
      // A limb swung by a socket-count change (D100, 2026-11-28) is the same kind of change.
      swungLimb = report.limbsSwung > 0 || report.limbsSwungByCount > 0;
      typeFlips += report.socketTypeFlips;
      bondsReseated += report.bondsReseated;
      bondsFailed += report.bondsFailed;
      copiesWithFailedBond += report.bondsFailed > 0 ? 1 : 0;
    }
    REQUIRE(evolab::initiateBud(m, m.computerNodeId, kCell, 0, evolab::kEntropyRate, rng, options));
    REQUIRE(m.buds.front().hubNodeId == m.computerNodeId);
    REQUIRE(m.findNeuralAxonById(m.buds.front().cordAxonId)->srcSocket == placenta.hubSocket);
    const Genome g = m.buds.front().genome;
    flips += g.organism.handedness != germ.organism.handedness;
    copiesWithoutBudSite +=
        std::none_of(g.loci.begin(), g.loci.end(), [](const evolab::LocusGenes& l) {
          return std::find(l.socketTypes.begin(), l.socketTypes.end(),
                           evolab::SocketType::BudSite) != l.socketTypes.end();
        })
            ? 1
            : 0;

    // The guarantee of the rule: in the child's own planned layout, with the placenta in it,
    // every locus the copy added is a diameter clear of every other cell (the placenta included),
    // and it and its bones overlap nothing. A bond that fails later in the same copy (D72), or a
    // locus or axon deletion drawn after the seating, can change the layout (counted apart).
    std::size_t germAxonsKept = 0;
    bool germLociKept = true;
    for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
      germLociKept = germLociKept && evolab::genomeLocus(g, l.nodeId) != nullptr;
    }
    for (const evolab::AxonGenes& a : g.axons) {
      germAxonsKept += a.srcLocusId <= germMax && a.dstLocusId <= germMax ? 1 : 0;
    }
    // A limb swung by a migrating attachment bond (2026-11-28, Paul) moves cells after the
    // seating too; room for it is judged at placement, where a blocked step waits.
    const bool removedAfter =
        failedBond || swungLimb || !germLociKept || germAxonsKept < germ.axons.size();
    evolab::Organism lay;
    REQUIRE(evolab::plannedLayout(g, g.fruiting.buildOrder.front(), lay, placenta));
    bool adds = false;
    for (const evolab::StemLocusSpec& l : g.morphology.loci) {
      if (l.nodeId <= germMax) {
        continue;
      }
      adds = true;
      ++addedLoci;
      const evolab::SkeletonNode* cell = lay.findNode(l.nodeId);
      // D67 stands for the cell itself (D99, 2026-11-28): the cell and its seat (its bones to the
      // cell it hangs off) must have room; its other axons grow by ray cast at placement, so they
      // are left out of the room test (until 2026-11-28 every bone of the cell was in it).
      Genome seatOnly = g;
      {
        const evolab::GenomeFrames frames = evolab::genomeFrames(g);  // outlives f (QA M-7)
        const evolab::LocusFrame* f = evolab::findLocusFrame(frames, l.nodeId);
        const std::uint32_t attach = f != nullptr ? f->parentId : 0u;
        std::erase_if(seatOnly.axons, [&](const evolab::AxonGenes& a) {
          const bool mine = a.srcLocusId == l.nodeId || a.dstLocusId == l.nodeId;
          const bool seat = (a.srcLocusId == l.nodeId && a.dstLocusId == attach) ||
                            (a.dstLocusId == l.nodeId && a.srcLocusId == attach);
          return mine && !seat;
        });
      }
      evolab::Organism seatLay;
      REQUIRE(evolab::plannedLayout(seatOnly, seatOnly.fruiting.buildOrder.front(), seatLay,
                                    placenta));
      bool clear = cell != nullptr && evolab::newCellClear(seatLay, l.nodeId, kCell);
      for (const evolab::SkeletonNode& n : lay.nodes) {
        if (cell != nullptr && n.id != l.nodeId &&
            std::hypot(n.worldX - cell->worldX, n.worldZ - cell->worldZ) < kDiameter - kTouch) {
          clear = false;
        }
      }
      (removedAfter ? addedUnclearAfterFailure : addedUnclear) += clear ? 0 : 1;
    }
    copiesAdding += adds ? 1 : 0;

    // Gestation, statically (the 2026-11-27 (a) measurement): the parent at rest, the placenta
    // given every step's store, every step tried.
    const std::uint32_t placentaId = m.buds.front().placentaNodeId;
    bool blocked = false;
    while (!evolab::budPlanComplete(m.buds.front())) {
      m.findNode(placentaId)->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
      if (!evolab::testsupport::growNextBudCell(m, 0, evolab::kEntropyRate, rng, &blocked)) {
        break;
      }
    }
    if (!blocked) {
      continue;
    }
    ++blockedPlans;
    blockedWithFailedBond += failedBond ? 1 : 0;
    const evolab::BudState& bud = m.buds.front();
    const std::uint32_t locus = g.fruiting.buildOrder[bud.nextStep];
    blockedOnAddedLocus += locus > germMax ? 1 : 0;
    // Where the step would put the cell (planNextStep's rule, planBuildAttach: off the built cell
    // whose edge, the mean of the plan's bones on the pair, is shortest; along their mean
    // direction, each bone read in its source cell's frame, D98). Until D98 this test summed the
    // bone turns itself, as turns of one body frame.
    const auto builtNode = [&](std::uint32_t nb) -> std::uint32_t {
      for (std::size_t i = 0; i < g.morphology.loci.size(); ++i) {
        if (g.morphology.loci[i].nodeId == nb) {
          const std::uint32_t id = bud.builtNodeIds[i];
          return id != 0 && m.findNode(id) != nullptr && m.findNode(id)->alive ? id : 0u;
        }
      }
      return 0u;
    };
    const evolab::BuildAttach best = evolab::planBuildAttach(g, locus, builtNode);
    if (!best.found) {
      // No plan bone reaches a built cell: the locus hangs off the placenta along the cord,
      // which is the first cell's spot (a plan left in pieces, e.g. by a bond that failed).
      ++blockedDisconnected;
      continue;
    }
    blockedUnexplained += failedBond || removedAfter ? 0 : 1;
    const float length = best.restLength;
    // In the child's frame (D88, 2026-11-27): the parent's turned by the direction of the
    // placenta's planned feed socket + pi (D122, 2026-11-29; was the cord's direction, the same
    // for the seeded feed socket), so the child's north points back to the placenta.
    const evolab::SkeletonNode* attach = m.findNode(best.attachNodeId);
    const evolab::SkeletonNode* placenta = m.findNode(placentaId);
    REQUIRE(attach != nullptr);
    REQUIRE(placenta != nullptr);
    REQUIRE(bud.placentaFeedSocket < evolab::socketCount(*placenta));
    const float childFrame = normalizeAngle(
        evolab::socketLinkTurn(evolab::cellSocketFrame(*placenta), bud.placentaFeedSocket) +
        3.14159265f);
    const float turn = normalizeAngle(best.turn + childFrame);
    const float dir = evolab::frameTurnToWorldDirection(m, best.attachNodeId, turn);
    const float x = attach->worldX + std::sin(dir) * length;
    const float z = attach->worldZ + std::cos(dir) * length;
    blockedOnPlacenta += std::hypot(placenta->worldX - x, placenta->worldZ - z) < kDiameter ? 1 : 0;
  }
  std::cout << "[hand 5] copies adding a locus " << copiesAdding << ", loci added " << addedLoci
            << ", added without room for the cell and its seat " << addedUnclear
            << "; gestation: plans with a "
            << "blocked step " << blockedPlans << " (was 104, then 28), on an added locus "
            << blockedOnAddedLocus << ", spot on the placenta " << blockedOnPlacenta
            << ", locus with no bone to a built cell " << blockedDisconnected << "; hand flips "
            << flips << "; socket-type flips " << typeFlips << ", bonds re-seated "
            << bondsReseated << " (was 78), bonds failed " << bondsFailed << " (in "
            << copiesWithFailedBond << " copies; was 663 in 583)"
            << "; added loci unclear after a later removal or a limb swing " << addedUnclearAfterFailure
            << "; blocked plans with a failed bond " << blockedWithFailedBond << ", without "
            << blockedPlans - blockedWithFailedBond << " (blocked plans were 240 before the "
            << "migration); copies with no bud site " << copiesWithoutBudSite
            << " (76 from (g) to (h), when the vacated socket kept its mutated type)"
            << "; blocked plans not explained by a failed bond, a later removal, a limb swing or a "
            << "disconnected step " << blockedUnexplained << '\n';
  CHECK(addedLoci > 50);
  CHECK(addedUnclear == 0);
  // With the placenta in the planned layout (2026-11-27 (e)), no locus is seated where the
  // placenta sits during gestation (before: all 28 blocked plans were).
  CHECK(blockedOnPlacenta == 0);
  // What the seating left blocked is gone: a plan with no failed bond blocks only where an axon
  // deletion put a tree bone across a cell or left a step with no bone to a built cell (before:
  // 28, every one on the placenta). Until 2026-11-28 this was a ratchet against a past count
  // (blockedPlans - blockedWithFailedBond < 28); it now asserts the explanation itself: every
  // blocked plan has a failed bond, a removal after the seating, or a step with no bone to a
  // built cell (audit 2026-11-27).
  CHECK(blockedUnexplained == 0);
  // Type mutation (D71, D72): before 2026-11-27 (g) a mutated junction re-seated only onto an
  // empty junction, gen-0 cells have none spare, and 663 bonds failed in 583 copies, leaving 240
  // plans with a step the factory could not place (this asserted bondsFailed > 0). Since (g) the
  // bond migrates to the nearest socket with room of any type, and every gen-0 cell has one, so
  // no bond fails and no plan is blocked by a failed bond.
  CHECK(bondsReseated > 0);
  CHECK(bondsFailed == 0);
  CHECK(blockedWithFailedBond == 0);
  // From (g) to (h) this asserted that no migration took a cell's only bud site (budSitesTaken
  // 0). D83 (h) has no bud-site preference, and the types swap, so a migration that takes a bud
  // site moves it to the vacated socket: the unit cases in socket 3 check that.
}
