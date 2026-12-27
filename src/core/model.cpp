#include "core/model.hpp"

#include "core/types.hpp"

namespace h5b::core {

DataSelection full_selection(const SpaceInfo &space) {
    DataSelection selection;
    if (space.space_class == SpaceClass::Simple && !space.count_overflow) {
        selection.start.assign(space.dims.size(), 0);
        selection.count = space.dims;
    }
    return selection;
}

bool selection_element_count(const DataSelection &selection, uint64_t &count) {
    if (selection.start.size() != selection.count.size()) return false;
    uint64_t total = 1;
    for (uint64_t value : selection.count) {
        uint64_t product = 0;
        if (!checked_mul_u64(total, value, product)) return false;
        total = product;
    }
    count = total;
    return true;
}

size_t DataBuffer::size() const {
    switch (kind) {
        case ValueKind::Int64: return i64.size();
        case ValueKind::UInt64: return u64.size();
        case ValueKind::Float32: return f32.size();
        case ValueKind::Float64: return f64.size();
        case ValueKind::String: return strings.size();
    }
    return 0;
}

void DataBuffer::clear() {
    i64.clear();
    u64.clear();
    f32.clear();
    f64.clear();
    strings.clear();
    selection_dims.clear();
    scalar = false;
}

uint64_t DataBuffer::approximate_bytes() const {
    switch (kind) {
        case ValueKind::Int64: return static_cast<uint64_t>(i64.capacity()) * sizeof(int64_t);
        case ValueKind::UInt64: return static_cast<uint64_t>(u64.capacity()) * sizeof(uint64_t);
        case ValueKind::Float32: return static_cast<uint64_t>(f32.capacity()) * sizeof(float);
        case ValueKind::Float64: return static_cast<uint64_t>(f64.capacity()) * sizeof(double);
        case ValueKind::String: {
            uint64_t bytes = static_cast<uint64_t>(strings.capacity()) * sizeof(std::string);
            for (const auto &text : strings) bytes += text.capacity();
            return bytes;
        }
    }
    return 0;
}

DataRead DataRead::failure(ReadState state, std::string message) {
    DataRead result;
    result.state = state;
    result.message = std::move(message);
    return result;
}

CompoundRead CompoundRead::failure(ReadState state, std::string message) {
    CompoundRead result;
    result.state = state;
    result.message = std::move(message);
    return result;
}

} // namespace h5b::core
