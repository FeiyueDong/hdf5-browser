#include "viewer/heatmap_view.hpp"

#include "viewer/format.hpp"
#include "viewer/plot_view.hpp"
#include "viewer/range_view.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace h5b::viewer {
namespace {

using core::DataBuffer;
using core::ReadState;
using core::SpaceClass;
using core::ValueKind;

constexpr double kHeatmapNaN = std::numeric_limits<double>::quiet_NaN();

bool is_numeric_value_kind(ValueKind kind) {
    return kind == ValueKind::Int64 || kind == ValueKind::UInt64 ||
           kind == ValueKind::Float32 || kind == ValueKind::Float64;
}

template <typename T>
bool value_is_nan(T value) {
    if constexpr (std::is_floating_point_v<T>) return std::isnan(value);
    return false;
}

template <typename T>
bool value_is_pos_inf(T value) {
    if constexpr (std::is_floating_point_v<T>) return std::isinf(value) && value > 0;
    return false;
}

template <typename T>
bool value_is_neg_inf(T value) {
    if constexpr (std::is_floating_point_v<T>) return std::isinf(value) && value < 0;
    return false;
}

template <typename T>
double value_to_double(T value) {
    return static_cast<double>(value);
}

uint64_t bucket_base(uint64_t total, uint64_t buckets) { return total / buckets; }
uint64_t bucket_rem(uint64_t total, uint64_t buckets) { return total % buckets; }

uint64_t bucket_index(uint64_t index, uint64_t total, uint64_t buckets) {
    if (buckets == 0) return 0;
    const uint64_t base = bucket_base(total, buckets);
    const uint64_t rem = bucket_rem(total, buckets);
    const uint64_t first_count = rem;
    const uint64_t first_size = base + 1;
    // Safe: rem*(base+1) <= total for buckets <= total.
    const uint64_t first_total = first_count * first_size;
    if (index < first_total) return index / first_size;
    return first_count + (index - first_total) / base;
}

uint64_t bucket_boundary(uint64_t bucket, uint64_t total, uint64_t buckets) {
    const uint64_t base = bucket_base(total, buckets);
    const uint64_t rem = bucket_rem(total, buckets);
    return bucket * base + std::min(bucket, rem);
}

struct CellAccum {
    double sum = 0.0;
    uint64_t finite = 0;
    uint64_t nan = 0;
    uint64_t pos_inf = 0;
    uint64_t neg_inf = 0;
};

HeatmapPlan heatmap_plan_error(ReadState state, std::string message, const RangeViewState &range,
                               const core::DatasetInfo &info) {
    HeatmapPlan plan;
    plan.state = state;
    plan.message = std::move(message);
    plan.rank = info.space.rank;
    plan.shape = info.space.dims;
    plan.fixed = range.fixed;
    plan.x_axis = range.x_axis;
    plan.y_axis = range.y_axis;
    return plan;
}

} // namespace

HeatmapViewState default_heatmap_state() { return HeatmapViewState{}; }

bool is_valid_heatmap_colormap(int colormap) {
    return colormap == 4 || colormap == 5 || colormap == 6 || colormap == 7 ||
           colormap == 9 || colormap == 11;
}

bool supports_heatmap_view(const core::DatasetInfo &info) {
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
    if (space.rank < 2 || space.dims.size() != static_cast<size_t>(space.rank)) return false;
    if (space.element_count == 0) return false;
    if (!info.type.size_known || info.type.size == 0) return false;
    return true;
}

std::string heatmap_range_signature(const RangeViewState &range) {
    std::string key = "hm|";
    key += std::to_string(static_cast<int>(range.kind));
    key += '|' + std::to_string(range.start);
    key += '|' + std::to_string(range.page_size);
    key += '|' + std::to_string(range.row_start) + '|' + std::to_string(range.row_count);
    key += '|' + std::to_string(range.col_start) + '|' + std::to_string(range.col_count);
    key += '|' + std::to_string(range.rank);
    key += '|' + std::to_string(range.x_axis) + '|' + std::to_string(range.y_axis);
    key += '|';
    for (uint64_t v : range.shape) {
        key += std::to_string(v);
        key += ',';
    }
    key += '|';
    for (uint64_t v : range.fixed) {
        key += std::to_string(v);
        key += ',';
    }
    return key;
}

HeatmapPlan plan_heatmap_data(const core::DatasetInfo &info, const RangeViewState &range,
                              const AppSettings &settings) {
    if (info.content_read_blocked) {
        return heatmap_plan_error(ReadState::Blocked,
                                  info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                                    : info.content_block_reason,
                                  range, info);
    }
    if (info.type.type_class == core::TypeClass::Enum) {
        return heatmap_plan_error(ReadState::Unsupported,
                                  "Enum 枚举数据为离散类别，暂不支持热图视图。", range, info);
    }
    if (info.type.type_class == core::TypeClass::Compound) {
        return heatmap_plan_error(ReadState::Unsupported,
                                  "Compound 复合数据暂不支持热图视图（请使用独立 Compound 记录表格）。",
                                  range, info);
    }
    if (info.type.type_class == core::TypeClass::Array) {
        return heatmap_plan_error(ReadState::Unsupported,
                                  "Array 数组数据类型暂不支持热图视图（请使用独立 Array Viewer）。",
                                  range, info);
    }
    const auto kind = core::supported_value_kind(info.type);
    if (!kind || !is_numeric_value_kind(*kind)) {
        return heatmap_plan_error(ReadState::Unsupported,
                                  "热图仅支持标准整数与 Float32/Float64 数值数据集。", range,
                                  info);
    }
    const auto &space = info.space;
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        return heatmap_plan_error(ReadState::Empty, "空数组（元素数量为 0）。", range, info);
    }
    if (space.space_class != SpaceClass::Simple || space.rank < 2 ||
        space.dims.size() != static_cast<size_t>(space.rank)) {
        return heatmap_plan_error(ReadState::Unsupported,
                                  "热图仅支持 Rank >= 2 的数值数组。", range, info);
    }
    if (!info.type.size_known || info.type.size == 0) {
        return heatmap_plan_error(ReadState::Error, "数据类型元素大小无效。", range, info);
    }

    // Reuse the H03 matrix/slice window validation without single-read limits.
    AppSettings relaxed = settings;
    relaxed.resource.max_read_elements = 0;
    relaxed.resource.max_read_bytes = 0;
    relaxed.resource.max_view_cols = 0;
    const ContentPlan window = plan_dataset_range(info, range, relaxed);
    if (window.pre_state != ReadState::Success) {
        HeatmapPlan plan = heatmap_plan_error(window.pre_state, window.note, range, info);
        if (!window.window.shape.empty()) {
            plan.row_start = window.window.row_start;
            plan.row_count = window.window.row_count;
            plan.total_rows = window.window.total_rows;
            plan.col_start = window.window.col_start;
            plan.col_count = window.window.col_count;
            plan.total_cols = window.window.total_cols;
            plan.x_axis = window.window.x_axis;
            plan.y_axis = window.window.y_axis;
        }
        return plan;
    }

    HeatmapPlan plan;
    plan.kind = *kind;
    plan.rank = space.rank;
    plan.shape = space.dims;
    plan.fixed = range.fixed;
    if (plan.fixed.size() != static_cast<size_t>(plan.rank)) {
        plan.fixed.assign(static_cast<size_t>(plan.rank), 0);
    }
    plan.x_axis = window.window.x_axis;
    plan.y_axis = window.window.y_axis;
    plan.row_start = window.window.row_start;
    plan.row_count = window.window.row_count;
    plan.total_rows = window.window.total_rows;
    plan.col_start = window.window.col_start;
    plan.col_count = window.window.col_count;
    plan.total_cols = window.window.total_cols;
    if (plan.row_count == 0 || plan.col_count == 0) {
        plan.state = ReadState::InvalidRange;
        plan.message = "热图窗口行列数必须大于 0。";
        return plan;
    }
    if (!core::checked_mul_u64(plan.row_count, plan.col_count, plan.source_cells)) {
        plan.state = ReadState::OverBudget;
        plan.message = "热图窗口元素数量计算溢出。";
        return plan;
    }

    const auto &res = settings.resource;
    const auto &plot = settings.plot;
    if (res.max_read_bytes != 0 && info.type.size > res.max_read_bytes) {
        plan.state = ReadState::OverBudget;
        plan.message = "单个元素大小 " + std::to_string(info.type.size) +
                       " 字节，超过单次读取字节上限 " +
                       format_count(res.max_read_bytes) + " 字节。";
        return plan;
    }

    const uint64_t max_rows = plot.heatmap_max_rows;
    const uint64_t max_cols = plot.heatmap_max_cols;
    plan.display_rows = max_rows == 0 ? plan.row_count
                                      : std::min<uint64_t>(plan.row_count, max_rows);
    plan.display_cols = max_cols == 0 ? plan.col_count
                                      : std::min<uint64_t>(plan.col_count, max_cols);
    if (plan.display_rows == 0) plan.display_rows = 1;
    if (plan.display_cols == 0) plan.display_cols = 1;
    uint64_t display_cells = 0;
    if (!core::checked_mul_u64(plan.display_rows, plan.display_cols, display_cells) ||
        display_cells > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        plan.state = ReadState::OverBudget;
        plan.message = "热图显示网格尺寸超出平台可分配范围。";
        return plan;
    }

    const uint64_t by_elems = res.max_read_elements;
    const uint64_t by_bytes = res.max_read_bytes == 0
                                  ? 0
                                  : res.max_read_bytes / std::max<size_t>(1, info.type.size);
    uint64_t max_cells = 0;
    if (by_elems != 0 && by_bytes != 0) {
        max_cells = std::min(by_elems, by_bytes);
    } else {
        max_cells = std::max(by_elems, by_bytes);
    }
    if (max_cells == 0) {
        plan.tile_rows = plan.row_count;
        plan.tile_cols = plan.col_count;
    } else {
        plan.tile_cols = std::min<uint64_t>(plan.col_count, max_cells);
        if (plan.tile_cols == 0) plan.tile_cols = 1;
        plan.tile_rows = std::min<uint64_t>(
            plan.row_count, std::max<uint64_t>(1, max_cells / plan.tile_cols));
        if (plan.tile_rows == 0) plan.tile_rows = 1;
    }
    return plan;
}

uint64_t HeatmapData::approximate_bytes() const {
    uint64_t bytes = sizeof(*this);
    bytes += static_cast<uint64_t>(shape.capacity()) * sizeof(uint64_t);
    bytes += static_cast<uint64_t>(fixed.capacity()) * sizeof(uint64_t);
    bytes += static_cast<uint64_t>(values.capacity()) * sizeof(double);
    bytes += static_cast<uint64_t>(flags.capacity()) * sizeof(uint8_t);
    return bytes;
}

struct HeatmapDataBuilder::Impl {
    HeatmapPlan plan;
    ValueKind kind = ValueKind::Float64;
    HeatmapData out;
    std::vector<CellAccum> accum;
    uint64_t cells_received = 0;
    bool have_finite = false;
    double finite_min = 0.0;
    double finite_max = 0.0;

    template <typename T>
    bool feed_typed(const std::vector<T> &values, uint64_t chunk_row_offset,
                    uint64_t chunk_col_offset, uint64_t chunk_rows, uint64_t chunk_cols,
                    uint64_t stride_y, uint64_t stride_x, std::string &error) {
        for (uint64_t r = 0; r < chunk_rows; ++r) {
            const uint64_t row_global = chunk_row_offset + r;
            const uint64_t display_row =
                bucket_index(row_global, plan.row_count, plan.display_rows);
            for (uint64_t c = 0; c < chunk_cols; ++c) {
                const uint64_t col_global = chunk_col_offset + c;
                const uint64_t display_col =
                    bucket_index(col_global, plan.col_count, plan.display_cols);
                const uint64_t src = r * stride_y + c * stride_x;
                if (src >= values.size()) {
                    error = "读取数据块尺寸与热图提取布局不一致。";
                    return false;
                }
                const T value = values[static_cast<size_t>(src)];
                CellAccum &cell =
                    accum[static_cast<size_t>(display_row * plan.display_cols + display_col)];
                if (value_is_nan(value)) {
                    ++cell.nan;
                    ++out.nan_count;
                } else if (value_is_pos_inf(value)) {
                    ++cell.pos_inf;
                    ++out.pos_inf_count;
                } else if (value_is_neg_inf(value)) {
                    ++cell.neg_inf;
                    ++out.neg_inf_count;
                } else {
                    const double v = value_to_double(value);
                    ++cell.finite;
                    cell.sum += v;
                    ++out.finite_count;
                    if (!have_finite) {
                        finite_min = v;
                        finite_max = v;
                        have_finite = true;
                    } else {
                        finite_min = std::min(finite_min, v);
                        finite_max = std::max(finite_max, v);
                    }
                }
                ++cells_received;
            }
        }
        return true;
    }
};

HeatmapDataBuilder::HeatmapDataBuilder(const HeatmapPlan &plan, core::ValueKind kind)
    : impl_(std::make_unique<Impl>()) {
    impl_->plan = plan;
    impl_->kind = kind;
    HeatmapData &out = impl_->out;
    out.state = plan.state;
    out.message = plan.message;
    out.kind = kind;
    out.rank = plan.rank;
    out.x_axis = plan.x_axis;
    out.y_axis = plan.y_axis;
    out.shape = plan.shape;
    out.fixed = plan.fixed;
    out.row_start = plan.row_start;
    out.row_count = plan.row_count;
    out.total_rows = plan.total_rows;
    out.col_start = plan.col_start;
    out.col_count = plan.col_count;
    out.total_cols = plan.total_cols;
    out.display_rows = plan.display_rows;
    out.display_cols = plan.display_cols;
    out.source_cells = plan.source_cells;
    if (plan.state != ReadState::Success) return;
    const uint64_t display_cells = plan.display_rows * plan.display_cols;
    impl_->accum.assign(static_cast<size_t>(display_cells), CellAccum{});
    out.values.assign(static_cast<size_t>(display_cells), kHeatmapNaN);
    out.flags.assign(static_cast<size_t>(display_cells),
                     static_cast<uint8_t>(HeatmapCellFlag::Finite));
}

HeatmapDataBuilder::~HeatmapDataBuilder() = default;
HeatmapDataBuilder::HeatmapDataBuilder(HeatmapDataBuilder &&) noexcept = default;
HeatmapDataBuilder &HeatmapDataBuilder::operator=(HeatmapDataBuilder &&) noexcept = default;

bool HeatmapDataBuilder::feed_chunk(const core::DataBuffer &chunk, uint64_t chunk_row_offset,
                                    uint64_t chunk_col_offset, uint64_t chunk_rows,
                                    uint64_t chunk_cols, std::string &error) {
    error.clear();
    if (!impl_) {
        error = "热图数据构建器无效。";
        return false;
    }
    Impl &impl = *impl_;
    const HeatmapPlan &plan = impl.plan;
    if (plan.state != ReadState::Success) {
        error = plan.message.empty() ? "热图请求无效。" : plan.message;
        return false;
    }
    if (chunk.kind != impl.kind) {
        error = "读取数据块类型与热图数据类型不一致。";
        return false;
    }
    if (chunk_rows == 0 || chunk_cols == 0) return true;
    if (chunk_row_offset > plan.row_count || chunk_rows > plan.row_count - chunk_row_offset ||
        chunk_col_offset > plan.col_count || chunk_cols > plan.col_count - chunk_col_offset) {
        error = "热图读取块超出请求窗口边界。";
        return false;
    }
    uint64_t expected = 0;
    if (!core::checked_mul_u64(chunk_rows, chunk_cols, expected)) {
        error = "热图读取块元素数量溢出。";
        return false;
    }
    size_t value_count = 0;
    switch (impl.kind) {
        case core::ValueKind::Int64: value_count = chunk.i64.size(); break;
        case core::ValueKind::UInt64: value_count = chunk.u64.size(); break;
        case core::ValueKind::Float32: value_count = chunk.f32.size(); break;
        case core::ValueKind::Float64: value_count = chunk.f64.size(); break;
        case core::ValueKind::String:
            error = "字符串数据不支持热图。";
            return false;
    }
    if (expected != value_count) {
        error = "读取数据块尺寸与热图分块布局不一致。";
        return false;
    }
    uint64_t stride_x = 0;
    uint64_t stride_y = 0;
    {
        const size_t rank = static_cast<size_t>(plan.rank);
        const size_t x_axis = static_cast<size_t>(plan.x_axis);
        const size_t y_axis = static_cast<size_t>(plan.y_axis);
        std::vector<uint64_t> counts(rank, 1);
        counts[x_axis] = chunk_cols;
        counts[y_axis] = chunk_rows;
        auto stride_after = [&](size_t axis) {
            uint64_t stride = 1;
            for (size_t k = axis + 1; k < rank; ++k) stride *= counts[k];
            return stride;
        };
        stride_x = stride_after(x_axis);
        stride_y = stride_after(y_axis);
    }
    bool ok = false;
    switch (impl.kind) {
        case core::ValueKind::Int64:
            ok = impl.feed_typed(chunk.i64, chunk_row_offset, chunk_col_offset, chunk_rows,
                                 chunk_cols, stride_y, stride_x, error);
            break;
        case core::ValueKind::UInt64:
            ok = impl.feed_typed(chunk.u64, chunk_row_offset, chunk_col_offset, chunk_rows,
                                 chunk_cols, stride_y, stride_x, error);
            break;
        case core::ValueKind::Float32:
            ok = impl.feed_typed(chunk.f32, chunk_row_offset, chunk_col_offset, chunk_rows,
                                 chunk_cols, stride_y, stride_x, error);
            break;
        case core::ValueKind::Float64:
            ok = impl.feed_typed(chunk.f64, chunk_row_offset, chunk_col_offset, chunk_rows,
                                 chunk_cols, stride_y, stride_x, error);
            break;
        case core::ValueKind::String:
            error = "字符串数据不支持热图。";
            return false;
    }
    return ok;
}

HeatmapData HeatmapDataBuilder::finish() {
    if (!impl_) return HeatmapData{};
    Impl &impl = *impl_;
    HeatmapData out = std::move(impl.out);
    if (impl.plan.state != ReadState::Success) return out;
    if (impl.cells_received != impl.plan.source_cells) {
        out.state = ReadState::Error;
        out.message = "热图扫描未完成：已扫描 " + std::to_string(impl.cells_received) + " / " +
                      std::to_string(impl.plan.source_cells) + " 个元素。";
        out.values.clear();
        out.flags.clear();
        return out;
    }
    const uint64_t cells = impl.plan.display_rows * impl.plan.display_cols;
    for (uint64_t i = 0; i < cells; ++i) {
        const CellAccum &acc = impl.accum[static_cast<size_t>(i)];
        const size_t k = static_cast<size_t>(i);
        if (acc.finite > 0) {
            out.values[k] = acc.sum / static_cast<double>(acc.finite);
            if (acc.nan > 0 || acc.pos_inf > 0 || acc.neg_inf > 0) {
                out.flags[k] = static_cast<uint8_t>(HeatmapCellFlag::MixedNonFinite);
            } else {
                out.flags[k] = static_cast<uint8_t>(HeatmapCellFlag::Finite);
            }
        } else if (acc.nan > 0) {
            out.flags[k] = static_cast<uint8_t>(HeatmapCellFlag::NaN);
            out.values[k] = kHeatmapNaN;
        } else if (acc.pos_inf > 0) {
            out.flags[k] = static_cast<uint8_t>(HeatmapCellFlag::PosInf);
            out.values[k] = kHeatmapNaN;
        } else if (acc.neg_inf > 0) {
            out.flags[k] = static_cast<uint8_t>(HeatmapCellFlag::NegInf);
            out.values[k] = kHeatmapNaN;
        } else {
            out.flags[k] = static_cast<uint8_t>(HeatmapCellFlag::NaN);
            out.values[k] = kHeatmapNaN;
        }
    }
    if (impl.have_finite) {
        out.auto_min = impl.finite_min;
        out.auto_max = impl.finite_max;
    } else {
        out.auto_min = 0.0;
        out.auto_max = 1.0;
    }
    return out;
}

HeatmapAxisSplit heatmap_axis_split(uint64_t source_count, uint64_t display_count) {
    if (!display_count || display_count > source_count) return {};
    const uint64_t split = bucket_rem(source_count, display_count);
    return {bucket_boundary(split, source_count, display_count), split};
}

bool heatmap_sample_at(const HeatmapData &data, double col_coordinate, double row_coordinate,
                       HeatmapCellSample &out) {
    out = HeatmapCellSample{};
    if (data.state != ReadState::Success || !std::isfinite(col_coordinate) ||
        !std::isfinite(row_coordinate)) {
        return false;
    }
    if (data.display_cols > data.col_count || data.display_rows > data.row_count || data.display_cols == 0 ||
        data.display_rows == 0) {
        return false;
    }
    const double local_col_f = col_coordinate - static_cast<double>(data.col_start);
    const double local_row_f = row_coordinate - static_cast<double>(data.row_start);
    if (local_col_f < 0.0 || local_row_f < 0.0 ||
        local_col_f >= static_cast<double>(data.col_count) ||
        local_row_f >= static_cast<double>(data.row_count)) {
        return false;
    }
    const uint64_t local_col = static_cast<uint64_t>(std::floor(local_col_f));
    const uint64_t local_row = static_cast<uint64_t>(std::floor(local_row_f));
    const uint64_t dcol = bucket_index(local_col, data.col_count, data.display_cols);
    const uint64_t drow = bucket_index(local_row, data.row_count, data.display_rows);
    const uint64_t idx = drow * data.display_cols + dcol;
    if (idx >= data.values.size() || idx >= data.flags.size()) return false;
    out.valid = true;
    out.source_col = data.col_start + local_col;
    out.source_row = data.row_start + local_row;
    out.display_col = dcol;
    out.display_row = drow;
    out.source_col_begin = data.col_start + bucket_boundary(dcol, data.col_count,
                                                             data.display_cols);
    out.source_col_end =
        data.col_start + bucket_boundary(dcol + 1, data.col_count, data.display_cols);
    out.source_row_begin = data.row_start + bucket_boundary(drow, data.row_count,
                                                             data.display_rows);
    out.source_row_end =
        data.row_start + bucket_boundary(drow + 1, data.row_count, data.display_rows);
    out.value = data.values[static_cast<size_t>(idx)];
    out.flag = data.flags[static_cast<size_t>(idx)];
    return true;
}

bool resolve_heatmap_color_range(const HeatmapData &data, const HeatmapViewState &state,
                                 double &out_min, double &out_max, std::string &error) {
    error.clear();
    if (state.auto_color_range) {
        if (data.finite_count == 0) {
            out_min = 0.0;
            out_max = 1.0;
            return true;
        }
        out_min = data.auto_min;
        out_max = data.auto_max;
        if (out_max <= out_min) {
            const double delta = std::max(0.5, std::fabs(out_min) * 0.05);
            out_min -= delta;
            out_max += delta;
        }
        return true;
    }
    if (!std::isfinite(state.color_min) || !std::isfinite(state.color_max)) {
        error = "手动颜色范围必须为有限数值。";
        return false;
    }
    if (state.color_min >= state.color_max) {
        error = "手动颜色范围最小值必须小于最大值。";
        return false;
    }
    out_min = state.color_min;
    out_max = state.color_max;
    return true;
}

const char *heatmap_cell_flag_label(uint8_t flag) {
    switch (static_cast<HeatmapCellFlag>(flag)) {
        case HeatmapCellFlag::Finite: return "有限值";
        case HeatmapCellFlag::NaN: return "NaN";
        case HeatmapCellFlag::PosInf: return "+Inf";
        case HeatmapCellFlag::NegInf: return "-Inf";
        case HeatmapCellFlag::MixedNonFinite: return "有限值与非有限值混合";
    }
    return "未知";
}

std::string format_heatmap_duration(double milliseconds) {
    return format_plot_duration(milliseconds);
}

} // namespace h5b::viewer
