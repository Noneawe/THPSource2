// The cover map of the level the game has loaded (weather.hpp): the static collision faces are read out of the game's memory, which is never written.
#pragma once

#include "retail_memory.hpp"
#include "weather.hpp"

#include <cstdint>

namespace opentony::runtime::weather {

// The head of the level's environment object list (0x0056db28): what a level load replaces, so a change of it is a new level
[[nodiscard]] std::uint32_t environment_head(RetailMemory& memory);

// Reads every static collision face of the environment list into `cover` (begin ... finish). A face is a triangle or the two triangles of a quad, in world units
// (a model's vertices in whole units about the object's position). False when the list is empty.
bool collect_cover(RetailMemory& memory, Cover& cover);

}  // namespace opentony::runtime::weather
