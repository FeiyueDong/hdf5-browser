#pragma once

#include <hdf5.h>

#include <cstdint>
#include <string>
#include <vector>

namespace h5b::core {

enum class SpaceClass { Scalar, Simple, Null, Unknown };

struct SpaceInfo {
    SpaceClass space_class = SpaceClass::Unknown;
    int rank = 0;
    std::vector<uint64_t> dims;
    // Product of dims for Simple; 1 for Scalar; 0 for Null. For Simple with
    // overflow the value is 0 and count_overflow is true.
    uint64_t element_count = 0;
    bool count_overflow = false;

    bool is_scalar() const { return space_class == SpaceClass::Scalar; }
    bool is_null() const { return space_class == SpaceClass::Null; }
    bool is_simple() const { return space_class == SpaceClass::Simple; }
    bool is_empty() const {
        if (space_class == SpaceClass::Null) return true;
        if (space_class == SpaceClass::Simple && !count_overflow) return element_count == 0;
        return false;
    }
};

SpaceInfo describe_space_id(hid_t space_id);

// Short human readable shape, e.g. "Scalar", "[3, 4]", "Null (无数据空间)".
std::string format_shape_text(const SpaceInfo &space);

} // namespace h5b::core
