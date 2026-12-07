// Private to ramms_rtps_native: the per-type random sampler, declared without its
// definition. The generated types table (CMakeLists.txt: types_table.cpp) calls it through
// this declaration only, so it instantiates nothing itself: each type's own translation
// unit (msg_<Type>.cpp) instantiates it, as MSVC crashes with every type's cdr reflection in
// one unit.

#pragma once

#include <cstdint>
#include <vector>

#include "ramms_rtps/cdr_stream.hpp"

namespace ramms_rtps::detail {

template <class Msg> std::vector<uint8_t> random_sample(uint32_t seed, CdrVersion version);

} // namespace ramms_rtps::detail
