#include <iostream>
#include "simecg/core/version.h"

int main()
{
    std::cout << "simecg-sim v" << simecg::core::version() << '\n';
    return 0;
}