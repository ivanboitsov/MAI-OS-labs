#ifndef LAB4_CONTRACT_H
#define LAB4_CONTRACT_H

extern "C" float SinIntegral(float A, float B, float e);
extern "C" float E(int x);

struct Functions {
    decltype(&SinIntegral) integral;
    decltype(&E) approximate_e;
};

#endif
