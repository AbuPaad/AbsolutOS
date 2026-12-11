#pragma once

#include <cmath>

//std::clamp is in c++17, but not c++11
int clamp (int val, int lo, int hi);

float clamp (float val, float lo, float hi);

#if !defined(__cpp_lib_interpolate)
float lerp (float a, float b, float t);
#else
using std::lerp;
#endif

