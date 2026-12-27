#include "viewer/range_view.hpp"

#include "viewer/format.hpp"

#include <algorithm>
#include <limits>

namespace h5b::viewer {
namespace {

using core::DataSelection;
using core::ReadLimits;
using core::ReadState;
using core::SpaceClass;
using core::SpaceInfo;
using core::TypeInfo;
using core::ValueKind;

bool is_numeric_value_kind(ValueKind kind) {
    return kind == ValueKind::Int64 || kind == ValueKind::UInt64 ||
           kind == ValueKind::Float32 || kind == ValueKind::Float64;
}

ContentPlan failure_plan(ReadState state, std::string note) {
    ContentPlan plan;
    plan.presentation = ContentPresentation::Property;
    plan.pre_state = state;
    plan.note = std::move(note);
    plan.read_allowed = false;
    return plan;
}

ContentPlan invalid_range_plan(const RangeViewState &state, const AppSettings &cfg,
                              std::string message) {
    ContentPlan plan;
    plan.presentation = ContentPresentation::NumericTable;
    plan.range_kind = state.kind;
    plan.pre_state = ReadState::InvalidRange;
    plan.note = "请求范围无效：" + std::move(message);
    plan.read_allowed = false;
    plan.limits.max_elements = cfg.resource.max_read_elements;
    plan.limits.max_bytes = cfg.resource.max_read_bytes;
    return plan;
}

ContentPlan over_budget_plan(const RangeViewState &state, const AppSettings &cfg,
                             std::string message) {
    ContentPlan plan;
    plan.presentation = ContentPresentation::NumericTable;
    plan.range_kind = state.kind;
    plan.pre_state = ReadState::OverBudget;
    plan.note = "请求范围超过读取预算：" + std::move(message);
    plan.read_allowed = false;
    plan.limits.max_elements = cfg.resource.max_read_elements;
    plan.limits.max_bytes = cfg.resource.max_read_bytes;
    return plan;
}

std::string limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_count(limit);
}

bool selection_is_full(const SpaceInfo &space, const DataSelection &selection) {
    if (space.space_class != SpaceClass::Simple) return false;
    if (selection.count != space.dims) return false;
    if (selection.start.size() != space.dims.size()) return false;
    for (uint64_t value : selection.start) {
        if (value != 0) return false;
    }
    return true;
}

uint64_t count_value(uint64_t rows, uint64_t cols, bool &overflow) {
    overflow = false;
    uint64_t product = 0;
    if (!core::checked_mul_u64(rows, cols, product)) {
        overflow = true;
        return 0;
    }
    return product;
}

} // namespace

bool supports_range_view(const core::DatasetInfo &info) {
    if (info.content_read_blocked) return false;
    if (info.type.type_class == core::TypeClass::Compound ||
        info.type.type_class == core::TypeClass::Array)
        return false;
    const auto value_kind = core::supported_value_kind(info.type);
    if (!value_kind || !is_numeric_value_kind(*value_kind)) return false;
    const SpaceInfo &space = info.space;
    if (space.space_class != SpaceClass::Simple || space.count_overflow) return false;
    if (space.element_count == 0 || space.rank < 1) return false;
    const TypeInfo *base_type = core::value_base_type(info.type);
    if (!base_type || !base_type->size_known || base_type->size == 0) return false;
    return true;
}

RangeViewState default_range_state(const core::DatasetInfo &info, const AppSettings &settings) {
    RangeViewState state;
    if (!supports_range_view(info)) return state;
    const auto &disp = settings.display;
    const auto &space = info.space;
    const int rank = space.rank;
    const auto &dims = space.dims;
    if (rank == 1) {
        state.kind = RangeViewKind::Page1D;
        state.page_size = disp.page_1d_default_elements;
        state.start = 0;
    } else if (rank == 2) {
        state.kind = RangeViewKind::Matrix2D;
        state.row_start = 0;
        state.col_start = 0;
        state.row_count = std::min<uint64_t>(disp.matrix_default_rows, dims[0]);
        state.col_count = std::min<uint64_t>(disp.matrix_default_cols, dims[1]);
    } else {
        state.kind = RangeViewKind::SliceND;
        state.rank = rank;
        state.shape = dims;
        state.x_axis = rank - 1;
        state.y_axis = rank - 2;
        state.fixed.assign(static_cast<size_t>(rank), 0);
        state.row_start = 0;
        state.col_start = 0;
        state.row_count = std::min<uint64_t>(disp.matrix_default_rows, dims[state.y_axis]);
        state.col_count = std::min<uint64_t>(disp.matrix_default_cols, dims[state.x_axis]);
    }
    return state;
}

namespace {

ContentPlan plan_dataset_range_impl(const core::DatasetInfo &info,
                                    const RangeViewState &state, const AppSettings &cfg,
                                    bool enforce_budget) {
    const auto &type = info.type;
    const auto &space = info.space;

    if (info.content_read_blocked) {
        return failure_plan(ReadState::Blocked,
                            info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                              : info.content_block_reason);
    }
    if (type.type_class == core::TypeClass::Compound) {
        return failure_plan(ReadState::Unsupported,
                            "Compound 复合数据使用独立 Compound Viewer，不进入普通数值分页/切片视图。");
    }
    if (type.type_class == core::TypeClass::Array) {
        return failure_plan(ReadState::Unsupported,
                            "Array 数组数据类型使用独立 Array Viewer，不进入普通数值分页/切片视图。");
    }
    const auto value_kind = core::supported_value_kind(type);
    if (!value_kind || !is_numeric_value_kind(*value_kind)) {
        return failure_plan(ReadState::Unsupported,
                            "暂不支持该类型的内容查看（数值分页/切片仅支持标准整数与浮点）。");
    }
    if (space.space_class == SpaceClass::Unknown) {
        return failure_plan(ReadState::Error, "数据空间信息无效，无法读取内容。");
    }
    if (space.count_overflow) {
        return failure_plan(ReadState::Unsupported, "数据空间元素数量超出可计算范围。");
    }
    if (space.space_class == SpaceClass::Null) {
        return failure_plan(ReadState::Empty, "Null Dataspace：对象没有任何数据空间。");
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        return failure_plan(ReadState::Empty, "空数组（元素数量为 0）。");
    }
    if (space.space_class != SpaceClass::Simple || space.rank < 1) {
        return failure_plan(ReadState::Unsupported, "该数据空间不支持范围浏览。");
    }
    const TypeInfo *base_type = core::value_base_type(type);
    const size_t element_size = base_type ? base_type->size : type.size;
    const bool element_size_known = base_type ? base_type->size_known : type.size_known;
    if (!element_size_known || element_size == 0) {
        return failure_plan(ReadState::Error, "数据类型元素大小无效。");
    }

    const int rank = space.rank;
    const auto &dims = space.dims;
    const RangeViewKind expected_kind =
        rank == 1 ? RangeViewKind::Page1D
                  : (rank == 2 ? RangeViewKind::Matrix2D : RangeViewKind::SliceND);
    if (state.kind != expected_kind) {
        return invalid_range_plan(state, cfg, "视图模式与数据秩不匹配。");
    }

    ContentPlan plan;
    plan.presentation = ContentPresentation::NumericTable;
    plan.range_kind = state.kind;
    plan.limits.max_elements = cfg.resource.max_read_elements;
    plan.limits.max_bytes = cfg.resource.max_read_bytes;
    plan.limits.max_vlen_alloc_bytes = cfg.resource.max_vlen_alloc_bytes;
    plan.window.rank = rank;
    plan.window.shape = dims;
    plan.window.is_slice = (rank >= 3);

    auto check_budget = [&](uint64_t elements, uint64_t cols, uint64_t &bytes,
                            std::string &reason) -> bool {
        bool overflow = false;
        bytes = count_value(elements, static_cast<uint64_t>(element_size), overflow);
        if (overflow) {
            reason = "读取字节数计算溢出。";
            return false;
        }
        if (!enforce_budget) return true;
        if (budget_exceeded(cols, cfg.resource.max_view_cols)) {
            reason = "列数 " + std::to_string(cols) + " 超过二维视图列数上限 " +
                     limit_text(cfg.resource.max_view_cols) + "。";
            return false;
        }
        if (budget_exceeded(elements, cfg.resource.max_read_elements)) {
            reason = "元素数 " + std::to_string(elements) + " 超过单次读取元素上限 " +
                     limit_text(cfg.resource.max_read_elements) + "。";
            return false;
        }
        if (budget_exceeded(bytes, cfg.resource.max_read_bytes)) {
            reason = "需要 " + format_count(bytes) + " 字节，超过读取字节预算 " +
                     limit_text(cfg.resource.max_read_bytes) + " 字节。";
            return false;
        }
        return true;
    };

    if (rank == 1) {
        const uint64_t total = dims[0];
        const uint64_t page_size = state.page_size;
        const uint64_t start = state.start;
        if (page_size == 0) {
            return invalid_range_plan(state, cfg, "每页元素数必须大于 0。");
        }
        if (start >= total) {
            return invalid_range_plan(state, cfg, "起始索引 " + std::to_string(start) +
                                                 " 超出范围 [0, " + std::to_string(total) +
                                                 ")（数据集大小为 " + std::to_string(total) +
                                                 "，最大有效索引为 " +
                                                 std::to_string(total - 1) + "）。");
        }
        const uint64_t count = std::min(page_size, total - start);
        plan.window.total_rows = total;
        plan.window.total_cols = 1;
        plan.window.row_start = start;
        plan.window.row_count = count;
        plan.window.col_start = 0;
        plan.window.col_count = 1;
        plan.window.x_axis = -1;
        plan.window.y_axis = 0;
        plan.selection.start = {start};
        plan.selection.count = {count};
        plan.expected_elements = count;
        plan.selection_is_partial = !(start == 0 && count == total);
        uint64_t bytes = 0;
        std::string reason;
        if (!check_budget(count, 1, bytes, reason)) {
            ContentPlan failed = over_budget_plan(state, cfg, reason);
            failed.window = plan.window;
            failed.selection = plan.selection;
            failed.expected_elements = plan.expected_elements;
            failed.selection_is_partial = plan.selection_is_partial;
            return failed;
        }
        return plan;
    }

    if (rank == 2) {
        const uint64_t total_rows = dims[0];
        const uint64_t total_cols = dims[1];
        const uint64_t row_start = state.row_start;
        const uint64_t col_start = state.col_start;
        const uint64_t row_count = state.row_count;
        const uint64_t col_count = state.col_count;
        if (row_count == 0) return invalid_range_plan(state, cfg, "读取行数必须大于 0。");
        if (col_count == 0) return invalid_range_plan(state, cfg, "读取列数必须大于 0。");
        if (row_start >= total_rows) {
            return invalid_range_plan(state, cfg, "行起始索引 " + std::to_string(row_start) +
                                                 " 超出范围 [0, " +
                                                 std::to_string(total_rows) + ")。");
        }
        if (col_start >= total_cols) {
            return invalid_range_plan(state, cfg, "列起始索引 " + std::to_string(col_start) +
                                                 " 超出范围 [0, " +
                                                 std::to_string(total_cols) + ")。");
        }
        const uint64_t actual_rows = std::min(row_count, total_rows - row_start);
        const uint64_t actual_cols = std::min(col_count, total_cols - col_start);
        bool overflow = false;
        const uint64_t elements = count_value(actual_rows, actual_cols, overflow);
        plan.window.total_rows = total_rows;
        plan.window.total_cols = total_cols;
        plan.window.row_start = row_start;
        plan.window.row_count = actual_rows;
        plan.window.col_start = col_start;
        plan.window.col_count = actual_cols;
        plan.window.x_axis = 1;
        plan.window.y_axis = 0;
        plan.selection.start = {row_start, col_start};
        plan.selection.count = {actual_rows, actual_cols};
        plan.selection_is_partial =
            !selection_is_full(space, plan.selection);
        if (overflow) {
            ContentPlan failed = over_budget_plan(
                state, cfg, "区域 " + std::to_string(actual_rows) + " × " +
                           std::to_string(actual_cols) + " 元素数计算溢出。");
            failed.window = plan.window;
            failed.selection = plan.selection;
            failed.selection_is_partial = plan.selection_is_partial;
            return failed;
        }
        plan.expected_elements = elements;
        uint64_t bytes = 0;
        std::string reason;
        if (!check_budget(elements, actual_cols, bytes, reason)) {
            ContentPlan failed = over_budget_plan(state, cfg, reason);
            failed.window = plan.window;
            failed.selection = plan.selection;
            failed.expected_elements = elements;
            failed.selection_is_partial = plan.selection_is_partial;
            return failed;
        }
        return plan;
    }

    // Rank >= 3: arbitrary two-axis slice.
    if (state.rank != rank || state.shape.size() != static_cast<size_t>(rank)) {
        return invalid_range_plan(state, cfg, "切片维度状态与 Dataset 形状不一致。");
    }
    for (int i = 0; i < rank; ++i) {
        if (state.shape[static_cast<size_t>(i)] != dims[static_cast<size_t>(i)]) {
            return invalid_range_plan(state, cfg, "切片维度状态与 Dataset 形状不一致。");
        }
    }
    const int x_axis = state.x_axis;
    const int y_axis = state.y_axis;
    if (x_axis < 0 || x_axis >= rank || y_axis < 0 || y_axis >= rank || x_axis == y_axis) {
        return invalid_range_plan(state, cfg, "横轴与纵轴必须是两个不同的有效维度编号。");
    }
    if (state.fixed.size() != static_cast<size_t>(rank)) {
        return invalid_range_plan(state, cfg, "固定索引状态不完整。");
    }
    for (int i = 0; i < rank; ++i) {
        if (static_cast<size_t>(i) == static_cast<size_t>(x_axis) ||
            static_cast<size_t>(i) == static_cast<size_t>(y_axis)) {
            continue;
        }
        if (dims[static_cast<size_t>(i)] == 0) {
            return invalid_range_plan(state, cfg, "维度 " + std::to_string(i) +
                                                 " 长度为 0，无法构造切片读取。");
        }
        if (state.fixed[static_cast<size_t>(i)] >= dims[static_cast<size_t>(i)]) {
            return invalid_range_plan(state, cfg, "维度 " + std::to_string(i) + " 的固定索引 " +
                                                 std::to_string(state.fixed[static_cast<size_t>(i)]) +
                                                 " 超出范围 [0, " +
                                                 std::to_string(dims[static_cast<size_t>(i)]) +
                                                 ")。");
        }
    }
    const uint64_t total_cols = dims[static_cast<size_t>(x_axis)];
    const uint64_t total_rows = dims[static_cast<size_t>(y_axis)];
    if (total_cols == 0 || total_rows == 0) {
        return invalid_range_plan(state, cfg, "切片轴对应维度长度为 0，无法读取。");
    }
    if (state.col_count == 0) return invalid_range_plan(state, cfg, "读取列数必须大于 0。");
    if (state.row_count == 0) return invalid_range_plan(state, cfg, "读取行数必须大于 0。");
    if (state.col_start >= total_cols) {
        return invalid_range_plan(state, cfg, "横轴（Axis " + std::to_string(x_axis) + "）起始索引 " +
                                             std::to_string(state.col_start) + " 超出范围 [0, " +
                                             std::to_string(total_cols) + ")。");
    }
    if (state.row_start >= total_rows) {
        return invalid_range_plan(state, cfg, "纵轴（Axis " + std::to_string(y_axis) + "）起始索引 " +
                                             std::to_string(state.row_start) + " 超出范围 [0, " +
                                             std::to_string(total_rows) + ")。");
    }
    const uint64_t actual_cols = std::min(state.col_count, total_cols - state.col_start);
    const uint64_t actual_rows = std::min(state.row_count, total_rows - state.row_start);
    bool overflow = false;
    const uint64_t elements = count_value(actual_rows, actual_cols, overflow);

    plan.window.total_rows = total_rows;
    plan.window.total_cols = total_cols;
    plan.window.row_start = state.row_start;
    plan.window.row_count = actual_rows;
    plan.window.col_start = state.col_start;
    plan.window.col_count = actual_cols;
    plan.window.x_axis = x_axis;
    plan.window.y_axis = y_axis;
    plan.window.is_slice = true;
    plan.selection.start.assign(static_cast<size_t>(rank), 0);
    plan.selection.count.assign(static_cast<size_t>(rank), 1);
    for (int i = 0; i < rank; ++i) {
        const size_t k = static_cast<size_t>(i);
        if (i == x_axis) {
            plan.selection.start[k] = state.col_start;
            plan.selection.count[k] = actual_cols;
        } else if (i == y_axis) {
            plan.selection.start[k] = state.row_start;
            plan.selection.count[k] = actual_rows;
        } else {
            plan.selection.start[k] = state.fixed[k];
            plan.selection.count[k] = 1;
        }
    }
    plan.selection_is_partial = !selection_is_full(space, plan.selection);
    if (overflow) {
        ContentPlan failed = over_budget_plan(
            state, cfg, "切片 " + std::to_string(actual_rows) + " × " +
                       std::to_string(actual_cols) + " 元素数计算溢出。");
        failed.window = plan.window;
        failed.selection = plan.selection;
        failed.selection_is_partial = plan.selection_is_partial;
        return failed;
    }
    plan.expected_elements = elements;
    uint64_t bytes = 0;
    std::string reason;
    if (!check_budget(elements, actual_cols, bytes, reason)) {
        ContentPlan failed = over_budget_plan(state, cfg, reason);
        failed.window = plan.window;
        failed.selection = plan.selection;
        failed.expected_elements = elements;
        failed.selection_is_partial = plan.selection_is_partial;
        return failed;
    }
    return plan;
}

} // namespace

ContentPlan plan_dataset_range(const core::DatasetInfo &info, const RangeViewState &state,
                               const AppSettings &settings) {
    return plan_dataset_range_impl(info, state, settings, true);
}

ContentPlan plan_heatmap_window(const core::DatasetInfo &info, const RangeViewState &state,
                                const AppSettings &settings) {
    if (info.type.type_class == core::TypeClass::Enum) {
        return failure_plan(ReadState::Unsupported,
                            "Enum 枚举数据为离散类别，暂不支持热图视图。");
    }
    return plan_dataset_range_impl(info, state, settings, false);
}

const std::vector<uint64_t> &page_size_options() {
    static const std::vector<uint64_t> options = {256, 512, 1000, 2048, 4096};
    return options;
}

Paged1DNav paged_1d_nav(const SpaceInfo &space, const RangeViewState &state) {
    Paged1DNav nav;
    if (space.space_class == SpaceClass::Simple && !space.dims.empty()) {
        nav.total = space.dims[0];
    }
    nav.page_size = state.page_size;
    nav.start = state.start;
    if (nav.total == 0 || nav.page_size == 0) return nav;
    nav.page_count = (nav.total - 1) / nav.page_size + 1;
    nav.page_index = nav.start / nav.page_size;
    nav.can_prev = nav.start > 0;
    if (nav.start >= nav.total) {
        nav.count = 0;
        nav.can_next = false;
        return nav;
    }
    nav.count = std::min(nav.page_size, nav.total - nav.start);
    nav.can_next = nav.page_size < nav.total - nav.start;
    return nav;
}

uint64_t paged_prev_start(const Paged1DNav &nav) {
    if (!nav.can_prev || nav.page_size == 0) return nav.start;
    return nav.start > nav.page_size ? nav.start - nav.page_size : 0;
}

uint64_t paged_next_start(const Paged1DNav &nav) {
    if (!nav.can_next) return nav.start;
    return nav.start + nav.page_size;
}

uint64_t paged_last_start(const Paged1DNav &nav) {
    if (nav.total == 0 || nav.page_size == 0) return 0;
    return ((nav.total - 1) / nav.page_size) * nav.page_size;
}

AxisWindowNav axis_window_nav(uint64_t total, uint64_t start, uint64_t step) {
    AxisWindowNav nav;
    nav.total = total;
    nav.start = start;
    nav.step = step;
    if (total == 0 || start >= total || step == 0) {
        nav.prev_start = start;
        nav.next_start = start;
        return nav;
    }
    nav.can_prev = start > 0;
    nav.prev_start = nav.can_prev ? (start > step ? start - step : 0) : start;
    // Safe subtraction: next window exists only if start + step < total.
    nav.can_next = step < total - start;
    nav.next_start = nav.can_next ? start + step : start;
    return nav;
}

bool update_slice_axes(RangeViewState &state, const SpaceInfo &space, int new_x, int new_y,
                       std::string &error, const AppSettings &settings) {
    error.clear();
    if (space.space_class != SpaceClass::Simple || space.rank < 3 ||
        space.dims.size() != static_cast<size_t>(space.rank)) {
        error = "该数据集不支持高维切片轴交换。";
        return false;
    }
    const int rank = space.rank;
    const auto &dims = space.dims;
    if (new_x < 0 || new_x >= rank || new_y < 0 || new_y >= rank) {
        error = "横轴/纵轴维度编号超出范围。";
        return false;
    }
    if (new_x == new_y) {
        error = "横轴与纵轴必须是两个不同的维度。";
        return false;
    }
    for (int i = 0; i < rank; ++i) {
        if (dims[static_cast<size_t>(i)] == 0) {
            error = "维度 " + std::to_string(i) + " 长度为 0，无法构造切片读取。";
            return false;
        }
    }

    const int old_x = state.x_axis;
    const int old_y = state.y_axis;
    const bool old_axes_valid =
        old_x >= 0 && old_x < rank && old_y >= 0 && old_y < rank && old_x != old_y;
    const bool old_fixed_valid =
        state.fixed.size() == static_cast<size_t>(rank);

    std::vector<uint64_t> new_fixed(static_cast<size_t>(rank), 0);
    for (int i = 0; i < rank; ++i) {
        if (i == new_x || i == new_y) continue;
        const size_t k = static_cast<size_t>(i);
        if (old_axes_valid && old_fixed_valid && i != old_x && i != old_y &&
            state.fixed[k] < dims[k]) {
            new_fixed[k] = state.fixed[k];
        } else {
            new_fixed[k] = 0; // valid because every dimension is non-zero here
        }
    }

    const auto &cfg = settings;
    const uint64_t new_x_dim = dims[static_cast<size_t>(new_x)];
    const uint64_t new_y_dim = dims[static_cast<size_t>(new_y)];
    uint64_t col_start = 0;
    uint64_t col_count = 0;
    if (old_axes_valid && old_x == new_x && state.col_count > 0 && state.col_start < new_x_dim) {
        col_start = state.col_start;
        col_count = std::min<uint64_t>(state.col_count, new_x_dim - col_start);
        if (col_count == 0) {
            col_start = 0;
            col_count = std::min<uint64_t>(cfg.display.matrix_default_cols, new_x_dim);
        }
    } else {
        col_start = 0;
        col_count = std::min<uint64_t>(cfg.display.matrix_default_cols, new_x_dim);
    }
    uint64_t row_start = 0;
    uint64_t row_count = 0;
    if (old_axes_valid && old_y == new_y && state.row_count > 0 && state.row_start < new_y_dim) {
        row_start = state.row_start;
        row_count = std::min<uint64_t>(state.row_count, new_y_dim - row_start);
        if (row_count == 0) {
            row_start = 0;
            row_count = std::min<uint64_t>(cfg.display.matrix_default_rows, new_y_dim);
        }
    } else {
        row_start = 0;
        row_count = std::min<uint64_t>(cfg.display.matrix_default_rows, new_y_dim);
    }

    state.kind = RangeViewKind::SliceND;
    state.rank = rank;
    state.shape = dims;
    state.x_axis = new_x;
    state.y_axis = new_y;
    state.fixed = std::move(new_fixed);
    state.col_start = col_start;
    state.col_count = col_count;
    state.row_start = row_start;
    state.row_count = row_count;
    return true;
}

uint64_t range_display_index(const ContentPlan &plan, uint64_t row, uint64_t col) {
    if (plan.range_kind == RangeViewKind::Page1D || plan.window.x_axis < 0 ||
        plan.window.y_axis < 0) {
        return row;
    }
    const auto &counts = plan.selection.count;
    const size_t x_axis = static_cast<size_t>(plan.window.x_axis);
    const size_t y_axis = static_cast<size_t>(plan.window.y_axis);
    if (x_axis >= counts.size() || y_axis >= counts.size()) return 0;
    uint64_t stride_x = 1;
    for (size_t j = x_axis + 1; j < counts.size(); ++j) stride_x *= counts[j];
    uint64_t stride_y = 1;
    for (size_t j = y_axis + 1; j < counts.size(); ++j) stride_y *= counts[j];
    return row * stride_y + col * stride_x;
}

bool range_selection_covers_full(const SpaceInfo &space,
                                 const core::DataSelection &selection) {
    return selection_is_full(space, selection);
}

} // namespace h5b::viewer
