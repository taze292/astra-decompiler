#pragma once

#include "Astra/Decompiler.hpp"

namespace Astra
{
// Serves until the process ends. Notice, if any, is printed after the listening line.
int ServeWebSocket(unsigned Port, const Options &Settings, std::string_view Notice = {});
}
