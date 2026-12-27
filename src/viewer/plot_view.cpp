#include "viewer/plot_view.hpp"

#include "viewer/format.hpp"
#include "viewer/range_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <type_traits>

namespace h5b::viewer {
namespace {

using core::DataBuffer;
using core::ReadState;
using core::SpaceClass;
using core::TypeInfo;
using core::ValueKind;

constexpr uint64_t kExactDoubleIntegerLimit = uint64_t{1} << 53;
constexpr double kPlotNaN = std::numeric_limits<double>::quiet_NaN();

bool is_numeric_value_kind(ValueKind kind) {
    return kind == ValueKind::Int64 || kind == ValueKind::UInt64 ||
           kind == ValueKind::Float32 || kind == ValueKind::Float64;
}

template <typename T>
struct ValueOps;

template <>
struct ValueOps<int64_t> {
    static bool is_nan(int64_t) { return false; }
    static bool is_pos_inf(int64_t) { return false; }
    static bool is_neg_inf(int64_t) { return false; }
    static double to_double(int64_t value) { return static_cast<double>(value); }
    static bool exceeds_exact(double) { return false; }
    static bool integer_lossy(int64_t value) {
        return value > static_cast<int64_t>(kExactDoubleIntegerLimit) ||
               value < -static_cast<int64_t>(kExactDoubleIntegerLimit);
    }
    static constexpr bool is_integer = true;
};

template <>
struct ValueOps<uint64_t> {
    static bool is_nan(uint64_t) { return false; }
    static bool is_pos_inf(uint64_t) { return false; }
    static bool is_neg_inf(uint64_t) { return false; }
    static double to_double(uint64_t value) { return static_cast<double>(value); }
    static bool exceeds_exact(double) { return false; }
    static bool integer_lossy(uint64_t value) { return value > kExactDoubleIntegerLimit; }
    static constexpr bool is_integer = true;
};

template <>
struct ValueOps<float> {
    static bool is_nan(float value) { return std::isnan(value); }
    static bool is_pos_inf(float value) { return std::isinf(value) && value > 0.0f; }
    static bool is_neg_inf(float value) { return std::isinf(value) && value < 0.0f; }
    static double to_double(float value) { return static_cast<double>(value); }
    static bool exceeds_exact(float value) { return std::isfinite(value) && std::fabs(value) > 1.0e15f; }
    static bool integer_lossy(float) { return false; }
    static constexpr bool is_integer = false;
};

template <>
struct ValueOps<double> {
    static bool is_nan(double value) { return std::isnan(value); }
    static bool is_pos_inf(double value) { return std::isinf(value) && value > 0.0; }
    static bool is_neg_inf(double value) { return std::isinf(value) && value < 0.0; }
    static double to_double(double value) { return value; }
    static bool exceeds_exact(double) { return false; }
    static bool integer_lossy(double) { return false; }
    static constexpr bool is_integer = false;
};

template <typename T>
uint8_t point_flag_for(T value) {
    if (ValueOps<T>::is_nan(value)) return static_cast<uint8_t>(PlotPointFlag::NaN);
    if (ValueOps<T>::is_pos_inf(value)) return static_cast<uint8_t>(PlotPointFlag::PosInf);
    if (ValueOps<T>::is_neg_inf(value)) return static_cast<uint8_t>(PlotPointFlag::NegInf);
    return static_cast<uint8_t>(PlotPointFlag::Finite);
}

struct BucketAccum {
    bool has_value = false;
    bool has_nan = false;
    bool nan_index_set = false;
    int64_t i64_min = 0;
    int64_t i64_max = 0;
    uint64_t u64_min = 0;
    uint64_t u64_max = 0;
    double f_min = 0.0;
    double f_max = 0.0;
    uint64_t min_idx = 0;
    uint64_t max_idx = 0;
    uint64_t first_nan_idx = 0;

    void reset() { *this = BucketAccum{}; }
};

template <typename T>
T bucket_min(const BucketAccum &acc) {
    if constexpr (std::is_same_v<T, int64_t>) return acc.i64_min;
    if constexpr (std::is_same_v<T, uint64_t>) return acc.u64_min;
    return static_cast<T>(acc.f_min);
}

template <typename T>
T bucket_max(const BucketAccum &acc) {
    if constexpr (std::is_same_v<T, int64_t>) return acc.i64_max;
    if constexpr (std::is_same_v<T, uint64_t>) return acc.u64_max;
    return static_cast<T>(acc.f_max);
}

template <typename T>
void bucket_set_min(BucketAccum &acc, T value) {
    if constexpr (std::is_same_v<T, int64_t>) acc.i64_min = value;
    else if constexpr (std::is_same_v<T, uint64_t>) acc.u64_min = value;
    else acc.f_min = static_cast<double>(value);
}

template <typename T>
void bucket_set_max(BucketAccum &acc, T value) {
    if constexpr (std::is_same_v<T, int64_t>) acc.i64_max = value;
    else if constexpr (std::is_same_v<T, uint64_t>) acc.u64_max = value;
    else acc.f_max = static_cast<double>(value);
}

} // namespace

bool supports_plot_view(const core::DatasetInfo &info) {
    if (info.content_read_blocked) return false;
    const auto kind = core::supported_value_kind(info.type);
    if (!kind || !is_numeric_value_kind(*kind)) return false;
    const auto &space = info.space;
    if (space.space_class != SpaceClass::Simple || space.count_overflow) return false;
    if (space.rank != 1 || space.dims.size() != 1 || space.element_count == 0) return false;
    if (!info.type.size_known || info.type.size == 0) return false;
    return true;
}

PlotPlan plan_plot_data(const core::DatasetInfo &info, const PlotViewState &state) {
    PlotPlan plan;
    if (info.content_read_blocked) {
        plan.state = ReadState::Blocked;
        plan.message = info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                         : info.content_block_reason;
        return plan;
    }
    const auto value_kind = core::supported_value_kind(info.type);
    if (!value_kind || !is_numeric_value_kind(*value_kind)) {
        plan.state = ReadState::Unsupported;
        plan.message = "曲线视图仅支持标准整数与 Float32/Float64 数值数据集。";
        return plan;
    }
    plan.kind = *value_kind;
    const auto &space = info.space;
    if (space.space_class == SpaceClass::Unknown) {
        plan.state = ReadState::Error;
        plan.message = "数据空间信息无效，无法准备曲线数据。";
        return plan;
    }
    if (space.count_overflow) {
        plan.state = ReadState::Unsupported;
        plan.message = "数据空间元素数量超出可计算范围。";
        return plan;
    }
    if (space.space_class == SpaceClass::Null) {
        plan.state = ReadState::Empty;
        plan.message = "Null Dataspace：对象没有任何数据空间。";
        return plan;
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        plan.state = ReadState::Empty;
        plan.message = "空数组（元素数量为 0）。";
        return plan;
    }
    if (space.space_class != SpaceClass::Simple || space.rank != 1 ||
        space.dims.size() != 1) {
        plan.state = ReadState::Unsupported;
        plan.message = "曲线视图仅支持 Rank = 1 的一维数组。";
        return plan;
    }
    if (!info.type.size_known || info.type.size == 0) {
        plan.state = ReadState::Error;
        plan.message = "数据类型元素大小无效。";
        return plan;
    }

    const uint64_t total = space.dims[0];
    plan.dataset_total = total;
    plan.minmax = state.options.minmax_enabled;
    if (total == 0) {
        plan.state = ReadState::Empty;
        plan.message = "空数组（元素数量为 0）。";
        return plan;
    }

    if (state.range.full) {
        plan.source_start = 0;
        plan.source_count = total;
        plan.requested_count = total;
        plan.range_full = true;
    } else {
        plan.requested_count = state.range.count;
        if (plan.requested_count == 0) {
            plan.state = ReadState::InvalidRange;
            plan.message = "局部范围元素数量必须大于 0。";
            return plan;
        }
        if (state.range.start >= total) {
            plan.state = ReadState::InvalidRange;
            plan.message = "局部范围起始索引 " + std::to_string(state.range.start) +
                           " 超出范围 [0, " + std::to_string(total) + ")（数据集大小为 " +
                           std::to_string(total) + "，最大有效索引为 " +
                           std::to_string(total - 1) + "）。";
            return plan;
        }
        plan.source_start = state.range.start;
        plan.source_count = std::min(plan.requested_count, total - state.range.start);
        plan.range_full = (plan.source_start == 0 && plan.source_count == total);
    }

    const auto &cfg = budgets();
    uint64_t chunk_by_bytes = cfg.main_read_bytes / std::max<size_t>(1, info.type.size);
    if (chunk_by_bytes == 0) chunk_by_bytes = 1;
    const uint64_t auto_chunk = std::max<uint64_t>(
        1, std::min<uint64_t>(cfg.range_max_elements, chunk_by_bytes));
    if (state.options.scan_chunk_elements == 0) {
        plan.chunk_elements = auto_chunk;
    } else {
        plan.chunk_elements =
            std::max<uint64_t>(1, std::min<uint64_t>(state.options.scan_chunk_elements, auto_chunk));
    }

    if (plan.minmax) {
        if (state.options.max_plot_points < 2) {
            plan.state = ReadState::InvalidRange;
            plan.message = "Min-Max 绘图点数预算必须至少为 2（当前为 " +
                           std::to_string(state.options.max_plot_points) + "）。";
            return plan;
        }
        // Each bucket emits at most two points, so this guarantees the output
        // never exceeds max_plot_points.
        plan.bucket_count =
            std::min<uint64_t>(state.options.max_plot_points / 2, plan.source_count);
        plan.plot_budget = state.options.max_plot_points;
    } else {
        plan.plot_budget = state.options.max_raw_points;
        if (plan.source_count > state.options.max_raw_points) {
            plan.state = ReadState::OverBudget;
            plan.message =
                "原始数据直接绘制需要 " + std::to_string(plan.source_count) +
                " 个数据点，超过原始绘图预算 " +
                std::to_string(state.options.max_raw_points) +
                " 个点；未进行静默截断。请缩小局部范围，或启用 Min-Max Envelope 降采样。";
            return plan;
        }
    }
    return plan;
}

std::string plot_state_signature(const PlotViewState &state) {
    std::string key = "plot|";
    key += state.range.full ? "full" : "local";
    key += '|' + std::to_string(state.range.start);
    key += '|' + std::to_string(state.range.count);
    key += state.options.minmax_enabled ? "|mm1" : "|mm0";
    key += '|' + std::to_string(state.options.max_plot_points);
    key += '|' + std::to_string(state.options.max_raw_points);
    key += '|' + std::to_string(state.options.scan_chunk_elements);
    return key;
}

uint64_t PlotData::approximate_bytes() const {
    uint64_t bytes = sizeof(*this);
    bytes += static_cast<uint64_t>(x.capacity()) * sizeof(double);
    bytes += static_cast<uint64_t>(y.capacity()) * sizeof(double);
    bytes += static_cast<uint64_t>(source_indices.capacity()) * sizeof(uint64_t);
    bytes += static_cast<uint64_t>(point_flags.capacity()) * sizeof(uint8_t);
    return bytes;
}

struct PlotDataBuilder::Impl {
    PlotPlan plan;
    core::ValueKind kind = core::ValueKind::Float64;
    PlotData out;
    uint64_t processed = 0;
    uint64_t buckets = 0;
    uint64_t base_bucket_size = 0;
    uint64_t extra_buckets = 0;
    uint64_t current_bucket = 0;
    uint64_t bucket_remaining = 0;
    BucketAccum acc;

    uint64_t bucket_size(uint64_t index) const {
        return base_bucket_size + (index < extra_buckets ? 1 : 0);
    }

    template <typename T>
    void note_value(T value) {
        if (ValueOps<T>::is_nan(value)) {
            ++out.nan_count;
        } else if (ValueOps<T>::is_pos_inf(value)) {
            ++out.pos_inf_count;
        } else if (ValueOps<T>::is_neg_inf(value)) {
            ++out.neg_inf_count;
        } else {
            ++out.finite_count;
        }
        if constexpr (ValueOps<T>::is_integer) {
            if (ValueOps<T>::integer_lossy(value)) out.y_precision_lossy = true;
        }
    }

    template <typename T>
    void append_point(T value, uint64_t global_index) {
        const uint8_t flag = point_flag_for(value);
        out.x.push_back(static_cast<double>(global_index));
        out.source_indices.push_back(global_index);
        out.point_flags.push_back(flag);
        if (flag == static_cast<uint8_t>(PlotPointFlag::Finite)) {
            out.y.push_back(ValueOps<T>::to_double(value));
        } else {
            out.y.push_back(kPlotNaN);
        }
    }

    void append_nan_point(uint64_t global_index) {
        out.x.push_back(static_cast<double>(global_index));
        out.source_indices.push_back(global_index);
        out.point_flags.push_back(static_cast<uint8_t>(PlotPointFlag::NaN));
        out.y.push_back(kPlotNaN);
    }

    template <typename T>
    void update_bucket(T value, uint64_t global_index) {
        if (ValueOps<T>::is_nan(value)) {
            acc.has_nan = true;
            if (!acc.nan_index_set) {
                acc.first_nan_idx = global_index;
                acc.nan_index_set = true;
            }
        } else if (!acc.has_value) {
            acc.has_value = true;
            bucket_set_min(acc, value);
            bucket_set_max(acc, value);
            acc.min_idx = global_index;
            acc.max_idx = global_index;
        } else {
            const T min_value = bucket_min<T>(acc);
            const T max_value = bucket_max<T>(acc);
            if (value < min_value) {
                bucket_set_min(acc, value);
                acc.min_idx = global_index;
            } else if (value > max_value) {
                bucket_set_max(acc, value);
                acc.max_idx = global_index;
            }
        }
    }

    template <typename T>
    void emit_bucket() {
        if (!acc.has_value) {
            // All values in this bucket are NaN: emit one NaN point at the
            // first NaN index so the gap is preserved without extra points.
            if (acc.nan_index_set) append_nan_point(acc.first_nan_idx);
        } else {
            const T min_value = bucket_min<T>(acc);
            const T max_value = bucket_max<T>(acc);
            if (acc.min_idx == acc.max_idx) {
                append_point(min_value, acc.min_idx);
            } else if (acc.min_idx < acc.max_idx) {
                append_point(min_value, acc.min_idx);
                append_point(max_value, acc.max_idx);
            } else {
                append_point(max_value, acc.max_idx);
                append_point(min_value, acc.min_idx);
            }
        }
        acc.reset();
    }

    template <typename T>
    bool feed_values(const std::vector<T> &values, std::string &error) {
        for (size_t i = 0; i < values.size(); ++i) {
            if (processed >= plan.source_count) {
                error = "绘图数据块元素数量超过请求范围。";
                return false;
            }
            const T value = values[i];
            const uint64_t global_index = plan.source_start + processed;
            note_value(value);
            if (plan.minmax) {
                update_bucket(value, global_index);
                if (bucket_remaining > 0) --bucket_remaining;
                if (bucket_remaining == 0) {
                    emit_bucket<T>();
                    ++current_bucket;
                    if (current_bucket < buckets) bucket_remaining = bucket_size(current_bucket);
                }
            } else {
                append_point(value, global_index);
            }
            ++processed;
        }
        return true;
    }
};

PlotDataBuilder::PlotDataBuilder(const PlotPlan &plan, core::ValueKind kind)
    : impl_(std::make_unique<Impl>()) {
    impl_->plan = plan;
    impl_->kind = kind;
    PlotData &out = impl_->out;
    out.state = plan.state;
    out.message = plan.message;
    out.minmax = plan.minmax;
    out.kind = kind;
    out.source_start = plan.source_start;
    out.source_count = plan.source_count;
    out.range_full = plan.range_full;
    out.plot_budget = plan.plot_budget;
    if (plan.state != ReadState::Success) return;

    if (plan.source_count > 0) {
        const uint64_t last_index = plan.source_start + (plan.source_count - 1);
        out.x_precision_lossy = last_index > kExactDoubleIntegerLimit;
    }
    if (plan.minmax) {
        impl_->buckets = plan.bucket_count;
        if (impl_->buckets > 0) {
            impl_->base_bucket_size = plan.source_count / impl_->buckets;
            impl_->extra_buckets = plan.source_count % impl_->buckets;
            impl_->bucket_remaining = impl_->bucket_size(0);
            const uint64_t max_points =
                std::min<uint64_t>(plan.source_count, impl_->buckets * 2);
            out.x.reserve(static_cast<size_t>(max_points));
            out.y.reserve(static_cast<size_t>(max_points));
            out.source_indices.reserve(static_cast<size_t>(max_points));
            out.point_flags.reserve(static_cast<size_t>(max_points));
        }
    } else {
        const size_t reserve_count = static_cast<size_t>(plan.source_count);
        out.x.reserve(reserve_count);
        out.y.reserve(reserve_count);
        out.source_indices.reserve(reserve_count);
        out.point_flags.reserve(reserve_count);
    }
}

PlotDataBuilder::~PlotDataBuilder() = default;
PlotDataBuilder::PlotDataBuilder(PlotDataBuilder &&) noexcept = default;
PlotDataBuilder &PlotDataBuilder::operator=(PlotDataBuilder &&) noexcept = default;

bool PlotDataBuilder::feed(const core::DataBuffer &chunk, std::string &error) {
    error.clear();
    if (!impl_) {
        error = "绘图数据构建器无效。";
        return false;
    }
    Impl &impl = *impl_;
    if (impl.plan.state != ReadState::Success) {
        error = impl.plan.message.empty() ? "绘图请求无效。" : impl.plan.message;
        return false;
    }
    if (chunk.kind != impl.kind) {
        error = "读取数据块类型与绘图数据类型不一致。";
        return false;
    }
    size_t count = 0;
    switch (impl.kind) {
        case core::ValueKind::Int64: count = chunk.i64.size(); break;
        case core::ValueKind::UInt64: count = chunk.u64.size(); break;
        case core::ValueKind::Float32: count = chunk.f32.size(); break;
        case core::ValueKind::Float64: count = chunk.f64.size(); break;
        case core::ValueKind::String:
            error = "字符串数据不支持曲线绘制。";
            return false;
    }
    if (count == 0) return true;
    if (static_cast<uint64_t>(count) > impl.plan.source_count - impl.processed) {
        error = "读取数据块超出请求范围。";
        return false;
    }
    impl.out.elements_scanned = impl.processed + static_cast<uint64_t>(count);
    switch (impl.kind) {
        case core::ValueKind::Int64: return impl.feed_values(chunk.i64, error);
        case core::ValueKind::UInt64: return impl.feed_values(chunk.u64, error);
        case core::ValueKind::Float32: return impl.feed_values(chunk.f32, error);
        case core::ValueKind::Float64: return impl.feed_values(chunk.f64, error);
        case core::ValueKind::String:
            error = "字符串数据不支持曲线绘制。";
            return false;
    }
    error = "不支持的绘图数据类型。";
    return false;
}

PlotData PlotDataBuilder::finish() {
    if (!impl_) return PlotData{};
    Impl &impl = *impl_;
    PlotData out = std::move(impl.out);
    if (impl.plan.state != ReadState::Success) return out;
    if (impl.processed != impl.plan.source_count) {
        out.state = ReadState::Error;
        out.message = "绘图扫描未完成：已扫描 " + std::to_string(impl.processed) + " / " +
                      std::to_string(impl.plan.source_count) + " 个元素。";
        out.x.clear();
        out.y.clear();
        out.source_indices.clear();
        out.point_flags.clear();
        return out;
    }
    if (impl.plan.minmax && impl.plan.bucket_count > 0 && out.x.size() > impl.plan.plot_budget) {
        out.state = ReadState::OverBudget;
        out.message = "Min-Max 输出点数超过绘图预算。";
        out.x.clear();
        out.y.clear();
        out.source_indices.clear();
        out.point_flags.clear();
        return out;
    }
    out.elements_scanned = impl.processed;
    return out;
}

PlotBounds plot_bounds(const PlotData &data) {
    PlotBounds bounds;
    bool have_x = false;
    double x_min = 0.0;
    double x_max = 0.0;
    double y_min = 0.0;
    double y_max = 0.0;
    bool have_y = false;
    for (size_t i = 0; i < data.x.size() && i < data.y.size(); ++i) {
        const double x = data.x[i];
        if (!std::isfinite(x)) continue;
        if (!have_x) {
            x_min = x;
            x_max = x;
            have_x = true;
        } else {
            x_min = std::min(x_min, x);
            x_max = std::max(x_max, x);
        }
        const double y = data.y[i];
        if (!std::isfinite(y)) continue;
        if (!have_y) {
            y_min = y;
            y_max = y;
            have_y = true;
        } else {
            y_min = std::min(y_min, y);
            y_max = std::max(y_max, y);
        }
    }
    if (!have_x) {
        if (data.source_count > 0) {
            x_min = static_cast<double>(data.source_start);
            x_max = static_cast<double>(data.source_start + data.source_count - 1);
        } else {
            x_min = 0.0;
            x_max = 1.0;
        }
    }
    if (x_max <= x_min) {
        x_min -= 0.5;
        x_max += 0.5;
    }
    if (!have_y) {
        y_min = -1.0;
        y_max = 1.0;
    } else if (y_max <= y_min) {
        const double delta = std::max(0.5, std::fabs(y_min) * 0.05);
        y_min -= delta;
        y_max += delta;
    }
    bounds.x_min = x_min;
    bounds.x_max = x_max;
    bounds.y_min = y_min;
    bounds.y_max = y_max;
    bounds.has_finite_y = have_y;
    return bounds;
}

const char *plot_point_flag_label(uint8_t flag) {
    switch (static_cast<PlotPointFlag>(flag)) {
        case PlotPointFlag::Finite: return "有限值";
        case PlotPointFlag::NaN: return "NaN";
        case PlotPointFlag::PosInf: return "+Inf";
        case PlotPointFlag::NegInf: return "-Inf";
    }
    return "未知";
}

std::string format_plot_duration(double milliseconds) {
    char buffer[64];
    if (!std::isfinite(milliseconds) || milliseconds < 0.0) {
        return "—";
    }
    if (milliseconds >= 1000.0) {
        std::snprintf(buffer, sizeof(buffer), "%.2f s", milliseconds / 1000.0);
    } else if (milliseconds < 0.01) {
        std::snprintf(buffer, sizeof(buffer), "<0.01 ms");
    } else {
        std::snprintf(buffer, sizeof(buffer), "%.2f ms", milliseconds);
    }
    return buffer;
}

} // namespace h5b::viewer
