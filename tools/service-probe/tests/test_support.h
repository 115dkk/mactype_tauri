#pragma once

#include <cstdlib>
#include <iostream>

inline void Require(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}
