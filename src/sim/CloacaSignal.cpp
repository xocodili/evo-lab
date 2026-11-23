#include "sim/CloacaSignal.hpp"




#include "sim/CellConstants.hpp"

#include "sim/Chaos.hpp"


#include "sim/NeuronSignal.hpp"

#include "sim/NeuronStem.hpp"

#include "sim/EnergonString.hpp"

#include "sim/Organism.hpp"



namespace evolab {



namespace {





}  // namespace



CloacaBand cloacaBandFromTag(std::uint8_t tag) {

  if (tag == 0) {

    return CloacaBand::None;

  }

  if (tag < kCloacaPaletteDistressCeiling) {

    return CloacaBand::Distress;

  }

  if (tag >= kCloacaPaletteMateFloor) {

    return CloacaBand::Mate;

  }

  if (tag >= kSignalTagReservedMin) {

    return CloacaBand::Baseline;

  }

  return CloacaBand::Baseline;

}











CloacaBand cloacaBandFromBlob(const EnergonBlob& blob) {

  if (blob.origin == EnergonOrigin::Cloaca) {

    return cloacaBandFromTag(blob.bytes[0]);

  }

  if (blob.origin == EnergonOrigin::Signal) {

    return CloacaBand::Baseline;

  }

  return CloacaBand::None;

}











}  // namespace evolab

