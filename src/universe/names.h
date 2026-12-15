#pragma once
#include <string>
#include <cstdint>

std::string makeName(uint64_t seed, int minSyl = 2, int maxSyl = 3);
std::string romanNumeral(int n);
std::string catalogName(const char* prefix, uint64_t id);
