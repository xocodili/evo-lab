#pragma once

namespace evolab {

class EnergonField;

// A single receptor's reading of the energon field: one analog intensity, no target, no bearing.
// Sums blob bytes inside a (shaded) cone of `radius` around `heading`, attenuated linearly with
// distance, and saturates in units of one chomp: intensity = 1 - exp(-weightedBytes / chomp).
// halfAngle >= pi reads omnidirectionally (e.g. the mouth's taste receptor). dissolvedOnly reads
// only energon lying in water (taste is a chemical sense; dry-land energon has nothing dissolved).
float energonReceptorIntensity(const EnergonField& field, float x, float z, float radius,
                               float heading, float halfAngle, bool dissolvedOnly = false);

}  // namespace evolab
