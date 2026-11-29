#pragma once

// Contraction (2026-11-28; Paul's D77, which supersedes D60's signal drive, with D60's kept parts,
// D52 and D90). World physics: no gene, threshold or special case beyond the three constants.
//
// - Every axon is a fibre of its bone. Its drive is the bytes that flowed through it in the push
//   (NeuralAxon::lastCarriedBytes) as a fraction of the bandwidth it had in that push
//   (NeuralAxon::lastBandwidthBytes): energy flow, not signal. Signals stay information.
// - Its contraction is kContractionMax x S(drive), where S is the logistic of centre
//   kContractionSigmoidCentre and steepness kContractionSigmoidSteepness, normalised over the
//   drive's range: S(d) = (L(d) - L(0)) / (L(1) - L(0)). So zero flow gives exactly zero (no tonic
//   contraction), full bandwidth exactly the maximum, and the centre half the maximum (the logistic
//   is point-symmetric about its centre, and the centre 0.5 is the middle of [0, 1]). No snapping.
// - A fibre whose bone is no muscle (boneMuscle, a heritable gene; D90: every kite bone is) never
//   contracts. Contraction itself is free: its price is the hop loss already paid on the flow.
// - A bundle (the bone pair, D52) averages its fibres: the pair's target length is its rest
//   length less the mean of its fibres' shortening (each fibre's rest length x its contraction),
//   so equal fibres give rest x (1 - mean contraction). Twins and the reverse axon each count.
// - The target is the full shortening (no floor; D109, 2026-11-29). Two cells joined by a bone
//   are still solid (D47): where the target would press them into each other, the body solve's
//   excluded volume wins (engine BodyCollision.hpp: the solve holds a bone at no less than its
//   own two cells' contact), and the bone ends strained against its cells. On the kite a side
//   (1.23-1.27) is 2-6% longer than a cell diameter, so a side asking for more than that is
//   stopped at its cells' contact (the held frame keeps it a little above); a diagonal
//   (1.74-1.78) has room for all of a third.
// - The target is applied 1:1 every tick (no lag): the body's bone solve (tree edges by FK, loop
//   bones by the held projection) pulls the bone toward it. Length-tension is not modelled.
//   The push runs after the body step in the tick (CellPopulation::tick), so the next body step
//   holds the target the last push set.

#include <cstdint>

namespace evolab {

class Organism;
struct NeuralAxon;

// kContractionMax x the normalised sigmoid of `drive` (clamped to [0, 1]).
float contractionOfDrive(float drive);
// The fibre's drive: bytes carried / bandwidth in the last push (0 if it carried nothing).
float fibreDrive(const NeuralAxon& axon);
// Its contraction: 0 if its bone is no muscle.
float fibreContraction(const NeuralAxon& axon);
// The target length of the bone pair joining cells a and b whose bundle's mean rest length is
// `restLength` (SkeletonLink::restLength): restLength less the mean shortening of the pair's
// seated fibres (the axons buildBoneGraph averages); it may be shorter than its two cells'
// contact (the body solve's excluded volume then wins). Exactly restLength when nothing contracts.
float bondTargetLength(const Organism& organism, std::uint32_t a, std::uint32_t b,
                       float restLength);

}  // namespace evolab
