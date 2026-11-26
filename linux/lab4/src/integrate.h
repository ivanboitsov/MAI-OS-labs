#ifndef LAB4_INTEGRATE_H
#define LAB4_INTEGRATE_H

#include <algorithm>
#include <cmath>
#include <limits>

template <typename Evaluate>
float integrate(float a, float b, float step, Evaluate evaluate)
{
    const float invalid = std::numeric_limits<float>::quiet_NaN();
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(step) || step <= 0) {
        return invalid;
    }
    if (a == b) {
        return 0;
    }
    const double first = std::min(a, b);
    const double last = std::max(a, b);
    if (last - step == last || first + step == first) {
        return invalid;
    }

    double result = 0;
    for (double left = first; left < last;) {
        const double right = std::min(left + step, last);
        if (right == left) {
            return invalid;
        }
        result += (right - left) * evaluate(left, right);
        left = right;
    }
    return static_cast<float>(a < b ? result : -result);
}

#endif
