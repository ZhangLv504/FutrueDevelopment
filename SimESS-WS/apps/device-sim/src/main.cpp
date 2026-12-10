#include <iostream>

#include "simess/core/version.h"

int main()
{
    std::cout << "simess-sim v" << simess::core::version() << '\n';
    return 0;
}
