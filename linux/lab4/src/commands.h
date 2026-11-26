#ifndef LAB4_COMMANDS_H
#define LAB4_COMMANDS_H

#include "contract.h"

#include <functional>

int run_commands(Functions& functions, const std::function<void()>& switch_library = {});

#endif
