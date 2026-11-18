#pragma once

#include "aim/aim.hpp"

// Trillek's own overlap tests, since the Framework has no overlap query: what placing checks a new Part's box against.
namespace trillek::building {

// Whether `a` and `b` overlap by more than a sliver: boxes that only touch, such as Parts on neighboring Cells or a
// Part standing on another, don't.
[[nodiscard]] bool BoxesOverlap(const aim::Box& a, const aim::Box& b);

// Whether `box` and `capsule` overlap by more than a sliver.
[[nodiscard]] bool BoxOverlapsCapsule(const aim::Box& box, const aim::Capsule& capsule);

} // namespace trillek::building
