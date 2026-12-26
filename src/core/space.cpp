#include "core/space.hpp"

#include "core/error.hpp"
#include "core/types.hpp"

#include <limits>

namespace h5b::core {

SpaceInfo describe_space_id(hid_t space_id) {
    ensure_hdf5_initialized();
    SpaceInfo info;
    if (space_id < 0) return info;

    const H5S_class_t cls = H5Sget_simple_extent_type(space_id);
    switch (cls) {
        case H5S_SCALAR:
            info.space_class = SpaceClass::Scalar;
            info.rank = 0;
            info.element_count = 1;
            break;
        case H5S_NULL:
            info.space_class = SpaceClass::Null;
            info.rank = 0;
            info.element_count = 0;
            break;
        case H5S_SIMPLE: {
            info.space_class = SpaceClass::Simple;
            const int rank = H5Sget_simple_extent_ndims(space_id);
            if (rank < 0 || rank > H5S_MAX_RANK) {
                info.space_class = SpaceClass::Unknown;
                break;
            }
            info.rank = rank;
            std::vector<hsize_t> dims(static_cast<size_t>(rank), 0);
            if (rank > 0 && H5Sget_simple_extent_dims(space_id, dims.data(), nullptr) < 0) {
                info.space_class = SpaceClass::Unknown;
                info.rank = 0;
                break;
            }
            info.dims.reserve(dims.size());
            uint64_t count = 1;
            bool overflow = false;
            for (hsize_t dim : dims) {
                const uint64_t value = static_cast<uint64_t>(dim);
                info.dims.push_back(value);
                uint64_t product = 0;
                if (!checked_mul_u64(count, value, product)) {
                    overflow = true;
                } else if (!overflow) {
                    count = product;
                }
            }
            if (overflow) {
                info.count_overflow = true;
                info.element_count = 0;
            } else {
                info.element_count = count;
            }
            break;
        }
        default:
            info.space_class = SpaceClass::Unknown;
            break;
    }
    return info;
}

std::string format_shape_text(const SpaceInfo &space) {
    switch (space.space_class) {
        case SpaceClass::Scalar: return "Scalar";
        case SpaceClass::Null: return "Null (无数据空间)";
        case SpaceClass::Simple: {
            std::string text = "[";
            for (size_t i = 0; i < space.dims.size(); ++i) {
                if (i) text += ", ";
                text += std::to_string(space.dims[i]);
            }
            text += "]";
            return text;
        }
        default: return "未知";
    }
}

} // namespace h5b::core
