#include "contract.h"
#include "integrate.h"

using namespace std;

float SinIntegral(float A, float B, float e)
{
    return integrate(A, B, e, [](double left, double) {
        return sin(left);
    });
}

float E(int x)
{
    if (x <= 0) {
        return numeric_limits<float>::quiet_NaN();
    }
    return static_cast<float>(exp(x * log1p(1.0 / x)));
}
