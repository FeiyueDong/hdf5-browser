#include "viewer/plot_view.hpp"

#include "viewer/format.hpp"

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
    static bool integer_lossy(uint64_t value) { return value > kExactDoubleIntegerLimit; }
    static constexpr bool is_integer = true;
};

template <>
struct ValueOps<float> {
    static bool is_nan(float value) { return std::isnan(value); }
    static bool is_pos_inf(float value) { return std::isinf(value) && value > 0.0f; }
    static bool is_neg_inf(float value) { return std::isinf(value) && value < 0.0f; }
    static double to_double(float value) { return static_cast<double>(value); }
    static bool integer_lossy(float) { return false; }
    static constexpr bool is_integer = false;
};

template <>
struct ValueOps<double> {
    static bool is_nan(double value) { return std::isnan(value); }
    static bool is_pos_inf(double value) { return std::isinf(value) && value > 0.0; }
    static bool is_neg_inf(double value) { return std::isinf(value) && value < 0.0; }
    static double to_double(double value) { return value; }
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

std::string make_series_label(int rank, int series_axis, uint64_t axis_index) {
    if (rank == 1) return "曲线";
    if (rank == 2) {
        return std::string(series_axis == 0 ? "行 " : "列 ") + std::to_string(axis_index);
    }
    return "Axis " + std::to_string(series_axis) + " = " + std::to_string(axis_index);
}

PlotPlan plan_error(ReadState state, std::string message) {
    PlotPlan plan;
    plan.state = state;
    plan.message = std::move(message);
    return plan;
}

} // namespace

bool supports_plot_view(const core::DatasetInfo &info) {
    if (info.content_read_blocked) return false;
    if (info.type.type_class == core::TypeClass::Enum ||
        info.type.type_class == core::TypeClass::Compound ||
        info.type.type_class == core::TypeClass::Array) {
        return false;
    }
    const auto kind = core::supported_value_kind(info.type);
    if (!kind || !is_numeric_value_kind(*kind)) return false;
    const auto &space = info.space;
    if (space.space_class != SpaceClass::Simple || space.count_overflow) return false;
    if (space.rank < 1 || space.dims.size() != static_cast<size_t>(space.rank)) return false;
    if (space.element_count == 0) return false;
    if (!info.type.size_known || info.type.size == 0) return false;
    return true;
}

PlotViewState default_plot_state(const core::DatasetInfo &info) {
    PlotViewState state;
    if (!supports_plot_view(info)) return state;
    const auto &space = info.space;
    const int rank = space.rank;
    const auto &dims = space.dims;
    state.range = PlotRangeRequest{};
    state.rank = rank;
    state.shape = dims;
    state.fixed.assign(static_cast<size_t>(rank), 0);
    state.series_start = 0;
    state.series_count = 1;
    if (rank == 1) {
        state.x_axis = -1;
        state.series_axis = -1;
    } else if (rank == 2) {
        // Default: draw rows (each row is one curve; x = column index).
        state.x_axis = 1;
        state.series_axis = 0;
    } else {
        state.x_axis = rank - 1;
        state.series_axis = rank - 2;
    }
    return state;
}

PlotDirection plot_direction_for(const PlotViewState &state, int rank) {
    if (rank == 2 && state.series_axis == 0 && state.x_axis == 1) return PlotDirection::ByRow;
    return PlotDirection::ByColumn;
}

void set_plot_direction(PlotViewState &state, int rank, PlotDirection direction) {
    if (rank != 2) return;
    state.rank = 2;
    if (state.fixed.size() != 2) state.fixed.assign(2, 0);
    if (direction == PlotDirection::ByRow) {
        state.x_axis = 1;
        state.series_axis = 0;
    } else {
        state.x_axis = 0;
        state.series_axis = 1;
    }
}

bool update_plot_axes(PlotViewState &state, const core::SpaceInfo &space, int new_x,
                      int new_series, std::string &error, const AppSettings &settings) {
    (void)settings;
    error.clear();
    if (space.space_class != SpaceClass::Simple || space.rank < 2 ||
        space.dims.size() != static_cast<size_t>(space.rank)) {
        error = "该数据集不支持二维/高维曲线轴选择。";
        return false;
    }
    const int rank = space.rank;
    const auto &dims = space.dims;
    if (new_x < 0 || new_x >= rank || new_series < 0 || new_series >= rank) {
        error = "横坐标轴/曲线轴维度编号超出范围。";
        return false;
    }
    if (new_x == new_series) {
        error = "横坐标轴与曲线轴必须是两个不同的维度。";
        return false;
    }
    for (int i = 0; i < rank; ++i) {
        if (dims[static_cast<size_t>(i)] == 0) {
            error = "维度 " + std::to_string(i) + " 长度为 0，无法构造曲线读取。";
            return false;
        }
    }
    const int old_x = state.x_axis;
    const int old_series = state.series_axis;
    const bool old_axes_valid = old_x >= 0 && old_x < rank && old_series >= 0 &&
                                old_series < rank && old_x != old_series;
    const bool old_fixed_valid = state.fixed.size() == static_cast<size_t>(rank);
    std::vector<uint64_t> new_fixed(static_cast<size_t>(rank), 0);
    for (int i = 0; i < rank; ++i) {
        if (i == new_x || i == new_series) continue;
        const size_t k = static_cast<size_t>(i);
        if (old_axes_valid && old_fixed_valid && i != old_x && i != old_series &&
            state.fixed[k] < dims[k]) {
            new_fixed[k] = state.fixed[k];
        } else {
            new_fixed[k] = 0;
        }
    }
    PlotRangeRequest range = state.range;
    if (!(old_axes_valid && old_x == new_x)) {
        range = PlotRangeRequest{}; // reset to full x range on x-axis change
    }
    uint64_t series_start = 0;
    uint64_t series_count = 1;
    if (old_axes_valid && old_series == new_series && state.series_count > 0 &&
        state.series_start < dims[static_cast<size_t>(new_series)]) {
        series_start = state.series_start;
        series_count = state.series_count;
    }
    state.rank = rank;
    state.shape = dims;
    state.x_axis = new_x;
    state.series_axis = new_series;
    state.fixed = std::move(new_fixed);
    state.range = range;
    state.series_start = series_start;
    state.series_count = series_count;
    return true;
}

PlotPlan plan_plot_data(const core::DatasetInfo &info, const PlotViewState &state,
                        const AppSettings &settings) {
    if (info.content_read_blocked) {
        return plan_error(ReadState::Blocked,
                          info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                            : info.content_block_reason);
    }
    if (info.type.type_class == core::TypeClass::Enum) {
        return plan_error(ReadState::Unsupported,
                          "Enum 枚举数据为离散类别，暂不支持曲线视图。");
    }
    if (info.type.type_class == core::TypeClass::Compound) {
        return plan_error(ReadState::Unsupported,
                          "Compound 复合数据暂不支持曲线视图（请使用独立 Compound 记录表格）。");
    }
    if (info.type.type_class == core::TypeClass::Array) {
        return plan_error(ReadState::Unsupported,
                          "Array 数组数据类型暂不支持曲线视图（请使用独立 Array Viewer）。");
    }
    const auto value_kind = core::supported_value_kind(info.type);
    if (!value_kind || !is_numeric_value_kind(*value_kind)) {
        return plan_error(ReadState::Unsupported,
                          "曲线视图仅支持标准整数与 Float32/Float64 数值数据集。");
    }
    const auto &space = info.space;
    if (space.space_class == SpaceClass::Unknown) {
        return plan_error(ReadState::Error, "数据空间信息无效，无法准备曲线数据。");
    }
    if (space.count_overflow) {
        return plan_error(ReadState::Unsupported, "数据空间元素数量超出可计算范围。");
    }
    if (space.space_class == SpaceClass::Null) {
        return plan_error(ReadState::Empty, "Null Dataspace：对象没有任何数据空间。");
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        return plan_error(ReadState::Empty, "空数组（元素数量为 0）。");
    }
    if (space.space_class != SpaceClass::Simple || space.rank < 1 ||
        space.dims.size() != static_cast<size_t>(space.rank)) {
        return plan_error(ReadState::Unsupported, "曲线视图仅支持 Rank >= 1 的简单数组。");
    }
    if (!info.type.size_known || info.type.size == 0) {
        return plan_error(ReadState::Error, "数据类型元素大小无效。");
    }

    PlotViewState effective = state;
    const int rank = space.rank;
    const auto &dims = space.dims;
    if (rank == 1) {
        effective.rank = 1;
        effective.shape = dims;
        effective.x_axis = -1;
        effective.series_axis = -1;
        effective.fixed.assign(1, 0);
        effective.series_start = 0;
        effective.series_count = 1;
    } else if (effective.rank == 0 && effective.shape.empty()) {
        // Allow default orientation for convenience when a default state is used.
        const PlotViewState def = default_plot_state(info);
        PlotRangeRequest range = effective.range;
        PlotOptions options = effective.options;
        uint64_t series_start = effective.series_start;
        uint64_t series_count = effective.series_count == 0 ? 1 : effective.series_count;
        effective = def;
        effective.range = range;
        effective.options = options;
        effective.series_start = series_start;
        effective.series_count = series_count;
    } else if (effective.rank != rank || effective.shape != dims) {
        return plan_error(ReadState::InvalidRange, "绘图维度状态与 Dataset 形状不一致。");
    }

    const int x_axis = effective.x_axis;
    const int series_axis = effective.series_axis;
    if (rank >= 2) {
        if (x_axis < 0 || x_axis >= rank || series_axis < 0 || series_axis >= rank ||
            x_axis == series_axis) {
            return plan_error(ReadState::InvalidRange,
                              "横坐标轴与曲线轴必须是两个不同的有效维度编号。");
        }
        if (effective.fixed.size() != static_cast<size_t>(rank)) {
            if (rank == 2 && effective.fixed.empty()) {
                effective.fixed.assign(2, 0);
            } else {
                return plan_error(ReadState::InvalidRange, "固定索引状态不完整。");
            }
        }
        for (int i = 0; i < rank; ++i) {
            if (i == x_axis || i == series_axis) continue;
            const size_t k = static_cast<size_t>(i);
            if (dims[k] == 0) {
                return plan_error(ReadState::InvalidRange,
                                  "维度 " + std::to_string(i) + " 长度为 0，无法构造曲线读取。");
            }
            if (effective.fixed[k] >= dims[k]) {
                return plan_error(ReadState::InvalidRange,
                                  "维度 " + std::to_string(i) + " 的固定索引 " +
                                      std::to_string(effective.fixed[k]) + " 超出范围 [0, " +
                                      std::to_string(dims[k]) + ")。");
            }
        }
    }

    PlotPlan plan;
    plan.kind = *value_kind;
    plan.minmax = effective.options.minmax_enabled;
    plan.rank = rank;
    plan.x_axis = x_axis;
    plan.series_axis = series_axis;
    plan.shape = dims;
    plan.fixed = effective.fixed;
    plan.dataset_total = space.element_count;

    // Horizontal-axis range.
    const uint64_t x_total = rank == 1 ? dims[0] : dims[static_cast<size_t>(x_axis)];
    if (x_total == 0) {
        return plan_error(ReadState::Empty, "横坐标轴维度长度为 0。");
    }
    if (effective.range.full) {
        plan.source_start = 0;
        plan.source_count = x_total;
        plan.requested_count = x_total;
        plan.range_full = true;
    } else {
        plan.requested_count = effective.range.count;
        if (plan.requested_count == 0) {
            return plan_error(ReadState::InvalidRange, "局部范围元素数量必须大于 0。");
        }
        if (effective.range.start >= x_total) {
            return plan_error(ReadState::InvalidRange,
                              "局部范围起始索引 " + std::to_string(effective.range.start) +
                                  " 超出范围 [0, " + std::to_string(x_total) +
                                  ")（该轴大小为 " + std::to_string(x_total) +
                                  "，最大有效索引为 " + std::to_string(x_total - 1) + "）。");
        }
        plan.source_start = effective.range.start;
        plan.source_count = std::min(plan.requested_count, x_total - effective.range.start);
        plan.range_full = (plan.source_start == 0 && plan.source_count == x_total);
    }

    // Curve selection range.
    if (rank == 1) {
        plan.series_total = 1;
        plan.series_start = 0;
        plan.series_count = 1;
    } else {
        const uint64_t total_series = dims[static_cast<size_t>(series_axis)];
        plan.series_total = total_series;
        if (effective.series_start >= total_series) {
            return plan_error(ReadState::InvalidRange,
                              "曲线起始索引 " + std::to_string(effective.series_start) +
                                  " 超出范围 [0, " + std::to_string(total_series) + ")。");
        }
        if (effective.series_count == 0) {
            return plan_error(ReadState::InvalidRange, "曲线数量必须大于 0。");
        }
        plan.series_start = effective.series_start;
        plan.series_count =
            std::min(effective.series_count, total_series - effective.series_start);
    }
    if (!core::checked_mul_u64(plan.source_count, plan.series_count,
                               plan.total_source_elements)) {
        return plan_error(ReadState::OverBudget, "曲线总读取元素数量计算溢出。");
    }

    const auto &res = settings.resource;
    const auto &ps = settings.plot;
    if (res.max_read_bytes != 0 && info.type.size > res.max_read_bytes) {
        return plan_error(ReadState::OverBudget,
                          "单个元素大小 " + std::to_string(info.type.size) +
                              " 字节，超过单次读取字节上限 " +
                              format_count(res.max_read_bytes) + " 字节。");
    }
    uint64_t max_cells = 0;
    const uint64_t by_elems = res.max_read_elements;
    const uint64_t by_bytes = res.max_read_bytes == 0
                                  ? 0
                                  : res.max_read_bytes / std::max<size_t>(1, info.type.size);
    if (by_elems != 0 && by_bytes != 0) {
        max_cells = std::min(by_elems, by_bytes);
    } else {
        max_cells = std::max(by_elems, by_bytes);
    }
    if (max_cells != 0 && plan.series_count > max_cells) {
        return plan_error(ReadState::OverBudget,
                          "所选曲线数量 " + std::to_string(plan.series_count) +
                              " 超过单次读取可容纳的元素数量 " + std::to_string(max_cells) +
                              "；请减少曲线数量或提高单次读取预算。");
    }
    plan.chunk_elements = max_cells == 0 ? 0 : max_cells / plan.series_count;

    if (budget_exceeded(plan.series_count, ps.max_curves)) {
        return plan_error(ReadState::OverBudget,
                          "曲线数量 " + std::to_string(plan.series_count) +
                              " 超过最大曲线数量上限 " + std::to_string(ps.max_curves) +
                              "；请减少曲线数量或调整绘图设置。");
    }

    if (plan.minmax) {
        if (ps.minmax_target_points == 1) {
            return plan_error(ReadState::InvalidRange, "Min-Max 目标点数不能为 1。");
        }
        uint64_t target = 0;
        if (ps.minmax_target_points != 0 && ps.max_total_points != 0) {
            target = std::min(ps.minmax_target_points, ps.max_total_points);
        } else {
            target = std::max(ps.minmax_target_points, ps.max_total_points);
        }
        if (target == 0) {
            for (uint64_t i = 0; i < plan.series_count; ++i) {
                PlotSeriesPlan sp;
                sp.axis_index = plan.series_start + i;
                sp.label = make_series_label(rank, series_axis, sp.axis_index);
                sp.bucket_count = plan.source_count; // unlimited: one bucket per value
                plan.series_plans.push_back(std::move(sp));
            }
            plan.plot_budget = 0;
        } else {
            const uint64_t min_points_per_series =
                std::min<uint64_t>(2, plan.source_count);
            uint64_t min_required = 0;
            if (!core::checked_mul_u64(plan.series_count, min_points_per_series,
                                       min_required) ||
                target < min_required) {
                return plan_error(
                    ReadState::OverBudget,
                    "Min-Max 总目标点数 " + std::to_string(target) +
                        " 不足以给 " + std::to_string(plan.series_count) +
                        " 条曲线各分配至少 " + std::to_string(min_points_per_series) +
                        " 个点；请提高 Min-Max 目标点数或减少曲线数量。");
            }
            const uint64_t base = target / plan.series_count;
            const uint64_t rem = target % plan.series_count;
            for (uint64_t i = 0; i < plan.series_count; ++i) {
                const uint64_t points_for_series = base + (i < rem ? 1 : 0);
                PlotSeriesPlan sp;
                sp.axis_index = plan.series_start + i;
                sp.label = make_series_label(rank, series_axis, sp.axis_index);
                uint64_t buckets = std::max<uint64_t>(1, points_for_series / 2);
                sp.bucket_count = std::min<uint64_t>(plan.source_count, buckets);
                plan.series_plans.push_back(std::move(sp));
            }
            plan.plot_budget = target;
        }
    } else {
        if (budget_exceeded(plan.source_count, ps.max_raw_points)) {
            return plan_error(
                ReadState::OverBudget,
                "原始数据直接绘制每条曲线需要 " + std::to_string(plan.source_count) +
                    " 个数据点，超过原始曲线点数上限 " +
                    std::to_string(ps.max_raw_points) +
                    " 个点；未进行静默截断。请缩小横坐标范围、启用 Min-Max Envelope "
                    "降采样或提高上限。");
        }
        if (budget_exceeded(plan.total_source_elements, ps.max_total_points)) {
            return plan_error(
                ReadState::OverBudget,
                "原始数据直接绘制共需 " + std::to_string(plan.total_source_elements) +
                    " 个数据点，超过总绘图点数预算 " +
                    std::to_string(ps.max_total_points) +
                    "；未进行静默截断。请减少曲线数量/范围、启用 Min-Max 降采样或提高预算。");
        }
        uint64_t effective_budget = ps.max_total_points;
        if (effective_budget == 0 && ps.max_raw_points != 0) {
            if (!core::checked_mul_u64(ps.max_raw_points, plan.series_count,
                                       effective_budget)) {
                effective_budget = 0;
            }
        }
        plan.plot_budget = effective_budget;
        for (uint64_t i = 0; i < plan.series_count; ++i) {
            PlotSeriesPlan sp;
            sp.axis_index = plan.series_start + i;
            sp.label = make_series_label(rank, series_axis, sp.axis_index);
            sp.bucket_count = 0;
            plan.series_plans.push_back(std::move(sp));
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
    key += '|' + std::to_string(state.rank);
    key += '|';
    for (uint64_t d : state.shape) {
        key += std::to_string(d);
        key += ',';
    }
    key += '|' + std::to_string(state.x_axis) + '|' + std::to_string(state.series_axis) + '|';
    for (uint64_t f : state.fixed) {
        key += std::to_string(f);
        key += ',';
    }
    key += '|' + std::to_string(state.series_start) + '|' + std::to_string(state.series_count);
    return key;
}

uint64_t PlotSeries::approximate_bytes() const {
    uint64_t bytes = sizeof(*this);
    bytes += static_cast<uint64_t>(x.capacity()) * sizeof(double);
    bytes += static_cast<uint64_t>(y.capacity()) * sizeof(double);
    bytes += static_cast<uint64_t>(source_indices.capacity()) * sizeof(uint64_t);
    bytes += static_cast<uint64_t>(point_flags.capacity()) * sizeof(uint8_t);
    bytes += static_cast<uint64_t>(label.capacity());
    return bytes;
}

size_t PlotData::point_count() const {
    size_t total = 0;
    for (const auto &s : series) total += s.point_count();
    return total;
}

uint64_t PlotData::approximate_bytes() const {
    uint64_t bytes = sizeof(*this);
    bytes += static_cast<uint64_t>(shape.capacity()) * sizeof(uint64_t);
    bytes += static_cast<uint64_t>(fixed.capacity()) * sizeof(uint64_t);
    bytes += static_cast<uint64_t>(series.capacity()) * sizeof(PlotSeries);
    for (const auto &s : series) bytes += s.approximate_bytes();
    return bytes;
}

struct PlotDataBuilder::Impl {
    struct SeriesState {
        PlotSeries data;
        BucketAccum acc;
        uint64_t buckets = 0;
        uint64_t base_bucket_size = 0;
        uint64_t extra_buckets = 0;
        uint64_t current_bucket = 0;
        uint64_t bucket_remaining = 0;
        uint64_t processed = 0;
    };

    PlotPlan plan;
    ValueKind kind = ValueKind::Float64;
    PlotData out;
    std::vector<SeriesState> series;
    uint64_t x_processed = 0;

    uint64_t bucket_size(const SeriesState &ss, uint64_t index) const {
        return ss.base_bucket_size + (index < ss.extra_buckets ? 1 : 0);
    }

    template <typename T>
    void note_value(SeriesState &ss, T value) {
        if (ValueOps<T>::is_nan(value)) {
            ++ss.data.nan_count;
        } else if (ValueOps<T>::is_pos_inf(value)) {
            ++ss.data.pos_inf_count;
        } else if (ValueOps<T>::is_neg_inf(value)) {
            ++ss.data.neg_inf_count;
        } else {
            ++ss.data.finite_count;
        }
        if constexpr (ValueOps<T>::is_integer) {
            if (ValueOps<T>::integer_lossy(value)) ss.data.y_precision_lossy = true;
        }
    }

    template <typename T>
    void append_point(SeriesState &ss, T value, uint64_t global_index) {
        const uint8_t flag = point_flag_for(value);
        ss.data.x.push_back(static_cast<double>(global_index));
        ss.data.source_indices.push_back(global_index);
        ss.data.point_flags.push_back(flag);
        if (flag == static_cast<uint8_t>(PlotPointFlag::Finite)) {
            ss.data.y.push_back(ValueOps<T>::to_double(value));
        } else {
            ss.data.y.push_back(kPlotNaN);
        }
    }

    void append_nan_point(SeriesState &ss, uint64_t global_index) {
        ss.data.x.push_back(static_cast<double>(global_index));
        ss.data.source_indices.push_back(global_index);
        ss.data.point_flags.push_back(static_cast<uint8_t>(PlotPointFlag::NaN));
        ss.data.y.push_back(kPlotNaN);
    }

    template <typename T>
    void update_bucket(SeriesState &ss, T value, uint64_t global_index) {
        BucketAccum &acc = ss.acc;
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
    void emit_bucket(SeriesState &ss) {
        BucketAccum &acc = ss.acc;
        if (!acc.has_value) {
            if (acc.nan_index_set) append_nan_point(ss, acc.first_nan_idx);
        } else {
            const T min_value = bucket_min<T>(acc);
            const T max_value = bucket_max<T>(acc);
            if (acc.min_idx == acc.max_idx) {
                append_point(ss, min_value, acc.min_idx);
            } else if (acc.min_idx < acc.max_idx) {
                append_point(ss, min_value, acc.min_idx);
                append_point(ss, max_value, acc.max_idx);
            } else {
                append_point(ss, max_value, acc.max_idx);
                append_point(ss, min_value, acc.min_idx);
            }
        }
        acc.reset();
    }

    template <typename T>
    bool feed_typed(const std::vector<T> &values, uint64_t chunk_x_count,
                    uint64_t stride_series, uint64_t stride_x, std::string &error) {
        for (uint64_t s = 0; s < plan.series_count; ++s) {
            SeriesState &ss = series[static_cast<size_t>(s)];
            for (uint64_t j = 0; j < chunk_x_count; ++j) {
                const uint64_t source_index =
                    plan.rank == 1 ? j : s * stride_series + j * stride_x;
                if (source_index >= values.size()) {
                    error = "读取数据块尺寸与曲线提取布局不一致。";
                    return false;
                }
                const T value = values[static_cast<size_t>(source_index)];
                const uint64_t global_index = plan.source_start + x_processed + j;
                note_value(ss, value);
                if (plan.minmax) {
                    update_bucket(ss, value, global_index);
                    if (ss.bucket_remaining > 0) --ss.bucket_remaining;
                    if (ss.bucket_remaining == 0) {
                        emit_bucket<T>(ss);
                        ++ss.current_bucket;
                        if (ss.current_bucket < ss.buckets) {
                            ss.bucket_remaining = bucket_size(ss, ss.current_bucket);
                        }
                    }
                } else {
                    append_point(ss, value, global_index);
                }
                ++ss.processed;
            }
        }
        x_processed += chunk_x_count;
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
    out.rank = plan.rank;
    out.x_axis = plan.x_axis;
    out.series_axis = plan.series_axis;
    out.shape = plan.shape;
    out.fixed = plan.fixed;
    out.source_start = plan.source_start;
    out.source_count = plan.source_count;
    out.range_full = plan.range_full;
    out.series_total = plan.series_total;
    out.series_start = plan.series_start;
    out.series_count = plan.series_count;
    out.plot_budget = plan.plot_budget;
    if (plan.state != ReadState::Success) return;

    impl_->series.resize(static_cast<size_t>(plan.series_count));
    for (uint64_t s = 0; s < plan.series_count; ++s) {
        Impl::SeriesState &ss = impl_->series[static_cast<size_t>(s)];
        const PlotSeriesPlan &sp = plan.series_plans[static_cast<size_t>(s)];
        ss.data.label = sp.label;
        ss.data.axis_index = sp.axis_index;
        if (plan.source_count > 0) {
            const uint64_t last_index = plan.source_start + (plan.source_count - 1);
            ss.data.x_precision_lossy = last_index > kExactDoubleIntegerLimit;
        }
        if (plan.minmax) {
            ss.buckets = sp.bucket_count;
            if (ss.buckets > 0) {
                ss.base_bucket_size = plan.source_count / ss.buckets;
                ss.extra_buckets = plan.source_count % ss.buckets;
                ss.bucket_remaining = impl_->bucket_size(ss, 0);
                uint64_t max_points = 0;
                if (core::checked_mul_u64(ss.buckets, 2, max_points)) {
                    max_points = std::min<uint64_t>(plan.source_count, max_points);
                    ss.data.x.reserve(static_cast<size_t>(max_points));
                    ss.data.y.reserve(static_cast<size_t>(max_points));
                    ss.data.source_indices.reserve(static_cast<size_t>(max_points));
                    ss.data.point_flags.reserve(static_cast<size_t>(max_points));
                }
            }
        } else {
            const size_t reserve_count = static_cast<size_t>(plan.source_count);
            ss.data.x.reserve(reserve_count);
            ss.data.y.reserve(reserve_count);
            ss.data.source_indices.reserve(reserve_count);
            ss.data.point_flags.reserve(reserve_count);
        }
    }
}

PlotDataBuilder::~PlotDataBuilder() = default;
PlotDataBuilder::PlotDataBuilder(PlotDataBuilder &&) noexcept = default;
PlotDataBuilder &PlotDataBuilder::operator=(PlotDataBuilder &&) noexcept = default;

bool PlotDataBuilder::feed_chunk(const core::DataBuffer &chunk, uint64_t chunk_x_count,
                                 std::string &error) {
    error.clear();
    if (!impl_) {
        error = "绘图数据构建器无效。";
        return false;
    }
    Impl &impl = *impl_;
    const PlotPlan &plan = impl.plan;
    if (plan.state != ReadState::Success) {
        error = plan.message.empty() ? "绘图请求无效。" : plan.message;
        return false;
    }
    if (chunk_x_count == 0) return true;
    if (chunk_x_count > plan.source_count - impl.x_processed) {
        error = "读取数据块超出曲线横坐标请求范围。";
        return false;
    }
    if (chunk.kind != impl.kind) {
        error = "读取数据块类型与绘图数据类型不一致。";
        return false;
    }
    size_t value_count = 0;
    switch (impl.kind) {
        case core::ValueKind::Int64: value_count = chunk.i64.size(); break;
        case core::ValueKind::UInt64: value_count = chunk.u64.size(); break;
        case core::ValueKind::Float32: value_count = chunk.f32.size(); break;
        case core::ValueKind::Float64: value_count = chunk.f64.size(); break;
        case core::ValueKind::String:
            error = "字符串数据不支持曲线绘制。";
            return false;
    }
    uint64_t expected_count = 0;
    if (!core::checked_mul_u64(chunk_x_count, plan.series_count, expected_count) ||
        expected_count != value_count) {
        error = "读取数据块尺寸与所选矩形曲线区域不一致。";
        return false;
    }

    uint64_t stride_series = 0;
    uint64_t stride_x = 0;
    if (plan.rank >= 2) {
        const size_t rank = static_cast<size_t>(plan.rank);
        const size_t x_axis = static_cast<size_t>(plan.x_axis);
        const size_t s_axis = static_cast<size_t>(plan.series_axis);
        std::vector<uint64_t> counts(rank, 1);
        counts[x_axis] = chunk_x_count;
        counts[s_axis] = plan.series_count;
        auto stride_after = [&](size_t axis) {
            uint64_t stride = 1;
            for (size_t k = axis + 1; k < rank; ++k) stride *= counts[k];
            return stride;
        };
        stride_x = stride_after(x_axis);
        stride_series = stride_after(s_axis);
    }

    switch (impl.kind) {
        case core::ValueKind::Int64:
            return impl.feed_typed(chunk.i64, chunk_x_count, stride_series, stride_x, error);
        case core::ValueKind::UInt64:
            return impl.feed_typed(chunk.u64, chunk_x_count, stride_series, stride_x, error);
        case core::ValueKind::Float32:
            return impl.feed_typed(chunk.f32, chunk_x_count, stride_series, stride_x, error);
        case core::ValueKind::Float64:
            return impl.feed_typed(chunk.f64, chunk_x_count, stride_series, stride_x, error);
        case core::ValueKind::String:
            break;
    }
    error = "不支持的绘图数据类型。";
    return false;
}

PlotData PlotDataBuilder::finish() {
    if (!impl_) return PlotData{};
    Impl &impl = *impl_;
    PlotData out = std::move(impl.out);
    if (impl.plan.state != ReadState::Success) return out;
    bool complete = impl.x_processed == impl.plan.source_count;
    for (const auto &ss : impl.series) {
        if (ss.processed != impl.plan.source_count) complete = false;
    }
    if (!complete) {
        out.state = ReadState::Error;
        out.message = "曲线扫描未完成：横坐标已扫描 " + std::to_string(impl.x_processed) + " / " +
                      std::to_string(impl.plan.source_count) + " 个位置。";
        out.series.clear();
        return out;
    }
    size_t total_points = 0;
    for (auto &ss : impl.series) {
        ss.data.elements_scanned = ss.processed;
        total_points += ss.data.point_count();
        out.x_precision_lossy = out.x_precision_lossy || ss.data.x_precision_lossy;
        out.y_precision_lossy = out.y_precision_lossy || ss.data.y_precision_lossy;
        out.finite_count += ss.data.finite_count;
        out.nan_count += ss.data.nan_count;
        out.pos_inf_count += ss.data.pos_inf_count;
        out.neg_inf_count += ss.data.neg_inf_count;
        out.elements_scanned += ss.data.elements_scanned;
        out.series.push_back(std::move(ss.data));
    }
    if (impl.plan.minmax && impl.plan.plot_budget != 0 &&
        total_points > impl.plan.plot_budget) {
        out.state = ReadState::OverBudget;
        out.message = "Min-Max 总输出点数超过绘图预算。";
        out.series.clear();
        return out;
    }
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
    for (const auto &series : data.series) {
        const size_t n = std::min(series.x.size(), series.y.size());
        for (size_t i = 0; i < n; ++i) {
            const double x = series.x[i];
            if (!std::isfinite(x)) continue;
            if (!have_x) {
                x_min = x;
                x_max = x;
                have_x = true;
            } else {
                x_min = std::min(x_min, x);
                x_max = std::max(x_max, x);
            }
            const double y = series.y[i];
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
