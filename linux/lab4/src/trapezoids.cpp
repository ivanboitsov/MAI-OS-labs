#include "contract.h"
#include "integrate.h"

using namespace std;

float SinIntegral(float A, float B, float e)
{
    return integrate(A, B, e, [](double left, double right) {
        return (sin(left) + sin(right)) / 2.0;
    });
}

float E(int x)
{
    if (x < 0) {
        return numeric_limits<float>::quiet_NaN();
    }
    double sum = 1;
    double term = 1;
    for (int n = 1; n <= x; ++n) {
        term /= n;
        const double next = sum + term;
        if (next == sum) {
            break;
        }
        sum = next;
    }
    return static_cast<float>(sum);
}
