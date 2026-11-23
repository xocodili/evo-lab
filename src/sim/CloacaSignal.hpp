#pragma once



#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"

#include "sim/EnergonInformation.hpp"



#include <cstdint>

#include <random>



namespace evolab {



class Organism;

struct SkeletonNode;

class EnergonField;



enum class CloacaBand : std::uint8_t { None = 0, Distress = 1, Baseline = 2, Mate = 3 };



// Species-default palette slots (spawn baseline before ± jitter).






CloacaBand cloacaBandFromTag(std::uint8_t tag);

std::uint8_t cloacaBandTag(CloacaBand band);

std::uint8_t cloacaBandTag(const Organism& organism, CloacaBand band);


std::uint32_t cloacaVentByteCost(CloacaBand band);

CloacaBand cloacaBandFromBlob(const EnergonBlob& blob);






}  // namespace evolab

