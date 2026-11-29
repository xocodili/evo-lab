#pragma once

namespace evolab {

class EnergonField;

// A single receptor's reading of the energon field: one analog intensity, no target, no bearing.
// Sums blob bytes inside a (shaded) cone of `radius` around `heading`, each weighted by its value
// (D127: byte value / kSunfallMeanByteValue, so the mean sunfall byte counts 1 and a value-1 waste
// byte about 1/127), attenuated linearly with distance, and saturates in units of one chomp:
// intensity = 1 - exp(-weightedBytes / chomp). It senses the food's worth, not its byte count.
// halfAngle >= pi reads omnidirectionally (e.g. the mouth's taste receptor). dissolvedOnly reads
// only energon lying in water (taste is a chemical sense; dry-land energon has nothing dissolved).
float energonReceptorIntensity(const EnergonField& field, float x, float z, float radius,
                               float heading, float halfAngle, bool dissolvedOnly = false);

}  // namespace evolab
