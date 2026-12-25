#pragma once

#include "plan.hpp"

#include <vector>

namespace glyphometry::layout {

// The forms of joining letters, after the features isol, fina, fin2, fin3,
// medi, med2 and init. The ones with a number are for the Syriac alaph.
enum class Form { none, isolated, final, final_unjoined, final_after_dalath, medial, medial_alaph, initial };

std::vector<Form> joining_forms(const std::vector<Item> &items);

// Turns on the feature of each letter's form.
void set_form_masks(const ShapePlan &plan, std::vector<Item> &items);

} // namespace glyphometry::layout
