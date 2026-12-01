// What Ask answers without the encyclopedia: sums, unit conversions, and a few words about itself.
#pragma once
#include "ask.h"
#include <string>

namespace skills {
bool answer(const std::string &q, ask::Answer &a);   // true: answered
bool calc(const std::string &expr, double &out);    // "2*(3+4)^2", "sqrt 2", "15% of 80"
}
