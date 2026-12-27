#include "core/error.hpp"
#include "core/file.hpp"
#include "core/path.hpp"
#include "core/space.hpp"
#include "core/types.hpp"
#include "document/session.hpp"
#include "platform/path.hpp"
#include "platform/settings_file.hpp"
#include "viewer/array_view.hpp"
#include "viewer/compound_view.hpp"
#include "viewer/content.hpp"
#include "viewer/format.hpp"
#include "viewer/plot_view.hpp"
#include "viewer/range_view.hpp"
#include "viewer/text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace core = h5b::core;
namespace viewer = h5b::viewer;
namespace doc = h5b::doc;
namespace platform = h5b::platform;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string &expression, const char *file, int line) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL " << file << ":" << line << ": " << expression << "\n";
    }
}

#define CHECK(cond) check((cond), #cond, __FILE__, __LINE__)
#define CHECK_MSG(cond, msg) check((cond), (msg), __FILE__, __LINE__)

void check_text(const std::string &actual, const std::string &expected, const std::string &what,
                const char *file, int line) {
    ++g_checks;
    if (actual != expected) {
        ++g_failures;
        std::cerr << "FAIL " << file << ":" << line << ": " << what << "\n  expected: ["
                  << expected << "]\n  actual:   [" << actual << "]\n";
    }
}

void check_i64(int64_t actual, int64_t expected, const std::string &what, const char *file,
               int line) {
    ++g_checks;
    if (actual != expected) {
        ++g_failures;
        std::cerr << "FAIL " << file << ":" << line << ": " << what << " expected " << expected
                  << " actual " << actual << "\n";
    }
}

void check_u64(uint64_t actual, uint64_t expected, const std::string &what, const char *file,
               int line) {
    ++g_checks;
    if (actual != expected) {
        ++g_failures;
        std::cerr << "FAIL " << file << ":" << line << ": " << what << " expected " << expected
                  << " actual " << actual << "\n";
    }
}

void check_double(double actual, double expected, const std::string &what, const char *file,
                  int line) {
    ++g_checks;
    if (!(actual == expected) && !(std::isnan(actual) && std::isnan(expected))) {
        ++g_failures;
        std::cerr << "FAIL " << file << ":" << line << ": " << what << " expected " << expected
                  << " actual " << actual << "\n";
    }
}

#define CHECK_TEXT(actual, expected) check_text((actual), (expected), #actual, __FILE__, __LINE__)
#define CHECK_I64(actual, expected) check_i64((actual), (expected), #actual, __FILE__, __LINE__)
#define CHECK_U64(actual, expected) check_u64((actual), (expected), #actual, __FILE__, __LINE__)
#define CHECK_DOUBLE(actual, expected) \
    check_double((actual), (expected), #actual, __FILE__, __LINE__)

std::string sample_path(const std::string &name) { return "tests/samples/" + name; }

core::File open_sample(const std::string &name) {
    auto result = core::File::open_readonly(sample_path(name));
    CHECK_MSG(result.ok(), "cannot open sample " + name + ": " + result.error());
    if (!result.ok()) std::abort();
    return result.take();
}

std::unique_ptr<doc::FileSession> open_session_sample(const std::string &name) {
    auto result = doc::FileSession::open(sample_path(name));
    CHECK_MSG(result.ok(), "cannot open session " + name + ": " + result.error());
    if (!result.ok()) std::abort();
    return result.take();
}

const core::ObjectEntry *find_entry(const core::GroupListing &listing, const std::string &name) {
    for (const auto &entry : listing.entries) {
        if (entry.name == name) return &entry;
    }
    return nullptr;
}

core::DataRead read_dataset(const core::File &file, const std::string &path,
                            const core::DataSelection &selection, const core::ReadLimits &limits) {
    auto result = file.read_dataset(path, selection, limits);
    CHECK_MSG(result.ok(), "read_dataset " + path + " failed: " + result.error());
    if (!result.ok()) return {};
    return result.take();
}

std::string read_whole_file(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void test_files_remain_readonly(
    const std::vector<std::pair<std::string, std::string>> &snapshots) {
    for (const auto &item : snapshots) {
        const std::string after = read_whole_file(item.first);
        CHECK_MSG(!after.empty(), "sample became empty or unreadable: " + item.first);
        CHECK_MSG(after == item.second,
                  "sample file bytes changed during read-only browsing: " + item.first);
    }
}

void test_paths() {
    using namespace h5b::core;
    CHECK(is_hdf5_absolute_path("/"));
    CHECK(!is_hdf5_absolute_path("a/b"));
    CHECK(!is_hdf5_absolute_path(""));
    CHECK_TEXT(normalize_hdf5_path("/"), "/");
    CHECK_TEXT(normalize_hdf5_path("//a//b/"), "/a/b");
    CHECK_TEXT(normalize_hdf5_path("/a/./b"), "/a/b");
    CHECK_TEXT(normalize_hdf5_path("a/b"), "");
    CHECK_TEXT(hdf5_parent_path("/a/b/c"), "/a/b");
    CHECK_TEXT(hdf5_parent_path("/a"), "/");
    CHECK_TEXT(hdf5_parent_path("/"), "");
    CHECK_TEXT(hdf5_basename("/a/b"), "b");
    CHECK_TEXT(hdf5_basename("/"), "/");
    CHECK_TEXT(join_hdf5_path("/", "a"), "/a");
    CHECK_TEXT(join_hdf5_path("/a/", "b"), "/a/b");
    CHECK_TEXT(resolve_soft_target_path("/a/b", "c"), "/a/b/c");
    CHECK_TEXT(resolve_soft_target_path("/a/b", "/x/y"), "/x/y");
    CHECK_TEXT(resolve_soft_target_path("/", "root_child"), "/root_child");
}

void test_text_and_format() {
    using namespace h5b::viewer;
    CHECK(utf8_is_valid("中文 abc"));
    CHECK(!utf8_is_valid("\xFF\xFE"));
    CHECK(!utf8_is_valid("\xC0\xAF")); // overlong
    CHECK(!utf8_is_valid("\xED\xA0\x80")); // surrogate
    CHECK(utf8_codepoint_count("中文ab") == 4);
    {
        const auto truncated = utf8_truncate_codepoints("中文测试", 3);
        CHECK_TEXT(truncated.text, "中文测");
        CHECK(truncated.truncated);
        CHECK(utf8_is_valid(truncated.text));
    }
    {
        bool invalid = false;
        const std::string display = sanitize_display_text(std::string("a\0b\xFF", 4), &invalid);
        CHECK(invalid);
        CHECK(display.find("\\0") != std::string::npos);
        CHECK(display.find("\\xFF") != std::string::npos);
        CHECK(utf8_is_valid(display));
    }
    {
        const auto json = format_json("{\"a\":1.50,\"b\":[true,null,\"x\\u4e2d\"],\"n\":1234567890123456789}");
        CHECK(json.ok);
        CHECK(json.formatted.find("1.50") != std::string::npos);
        CHECK(json.formatted.find("1234567890123456789") != std::string::npos);
        CHECK(json.formatted.find("\"x\\u4e2d\"") != std::string::npos);
        CHECK(json.formatted.find('\n') != std::string::npos);
        CHECK(format_json("{\"a\":}").ok == false);
        CHECK(format_json("[1, 2,]").ok == false);
        CHECK(format_json("01").ok == false);
        CHECK(format_json("\"bad\x01\"").ok == false);
        CHECK(format_json("true").ok);
        CHECK(format_json(" [ ] ").ok);
    }

    CHECK_TEXT(format_int64(std::numeric_limits<int64_t>::min()), "-9223372036854775808");
    CHECK_TEXT(format_uint64(std::numeric_limits<uint64_t>::max()), "18446744073709551615");
    CHECK_TEXT(format_float64_roundtrip(0.1), "0.1");
    CHECK_TEXT(format_float64_roundtrip(std::numeric_limits<double>::quiet_NaN()), "NaN");
    CHECK_TEXT(format_float64_roundtrip(std::numeric_limits<double>::infinity()), "Inf");
    CHECK_TEXT(format_float64_roundtrip(-std::numeric_limits<double>::infinity()), "-Inf");
    CHECK_TEXT(format_float64_roundtrip(-0.0), "-0");
    CHECK_TEXT(format_float32_roundtrip(1.5f), "1.5");
    CHECK_TEXT(format_float64_compact(123.456789), "123.457");
    CHECK_TEXT(format_count(1234567), "1,234,567");
    CHECK_TEXT(format_count(1234), "1,234");
    CHECK_TEXT(format_byte_size(512), "512 B");
    CHECK_TEXT(format_byte_size(16960), "16.6 KiB");
}

void test_open_errors() {
    {
        auto r = core::File::open_readonly(sample_path("does_not_exist.h5"));
        CHECK(!r.ok());
        CHECK(r.error().find("不存在") != std::string::npos);
    }
    const std::string non_hdf5 = "/tmp/h5b_test_not_hdf5.txt";
    {
        std::ofstream out(non_hdf5, std::ios::binary);
        out << "this is not an hdf5 file";
    }
    {
        auto r = core::File::open_readonly(non_hdf5);
        CHECK(!r.ok());
        CHECK(!r.error().empty());
    }
    {
        auto r = core::File::open_readonly("/tmp");
        CHECK(!r.ok());
    }
    // Any extension is accepted as long as the container is HDF5.
    const std::string custom = "/tmp/h5b_test_custom.rest";
    std::filesystem::copy_file(sample_path("basic.h5"), custom,
                               std::filesystem::copy_options::overwrite_existing);
    {
        auto r = core::File::open_readonly(custom);
        CHECK(r.ok());
        if (r.ok()) {
            core::File file = r.take();
            auto listing = file.list_group("/");
            CHECK(listing.ok());
        }
    }
    std::error_code ec;
    std::filesystem::remove(custom, ec);
}

void test_basic_file() {
    using namespace h5b::core;
    File file = open_sample("basic.h5");
    CHECK(file.file_size_known());
    CHECK(file.file_size() > 0);
    CHECK(file.path().find("basic.h5") != std::string::npos);

    auto listing_result = file.list_group("/");
    CHECK(listing_result.ok());
    if (!listing_result.ok()) return;
    const GroupListing root = listing_result.take();
    CHECK_TEXT(root.path, "/");
    CHECK_U64(root.num_attrs, 4);
    CHECK_U64(root.entries.size(), 6);
    CHECK(find_entry(root, "metadata") != nullptr);
    CHECK(find_entry(root, "metadata")->kind == ObjectKind::Group);

    auto attrs_result = file.list_attributes("/");
    CHECK(attrs_result.ok());
    if (attrs_result.ok()) {
        const AttributeList &attrs = attrs_result.value();
        CHECK_U64(attrs.attributes.size(), 4);
        const auto &version = attrs.attributes[0];
        CHECK_TEXT(version.name, "scale");
        CHECK(version.type.type_class == TypeClass::Float);
        CHECK(version.space.is_scalar());
        CHECK(version.logical_size_known);
        CHECK_U64(version.logical_size_bytes, 8);
    }

    // Attribute value reads.
    {
        ReadLimits limits;
        limits.max_elements = 1;
        auto r = file.read_attribute("/", "version", limits);
        CHECK(r.ok());
        if (r.ok()) {
            CHECK(r.value().state == ReadState::Success);
            CHECK(r.value().data.kind == ValueKind::Int64);
            CHECK_I64(r.value().data.i64[0], 2);
        }
    }
    {
        ReadLimits preview_limits;
        preview_limits.max_elements = 8;
        preview_limits.max_bytes = 64 * 1024;
        auto r = file.read_attribute("/", "title", preview_limits);
        CHECK(r.ok());
        if (r.ok()) CHECK(r.value().state == ReadState::NeedsExplicit);
        preview_limits.allow_unbounded_vlen = true;
        auto r2 = file.read_attribute("/", "title", preview_limits);
        CHECK(r2.ok());
        if (r2.ok()) {
            CHECK(r2.value().state == ReadState::Success);
            CHECK_TEXT(r2.value().data.strings[0], "HDF5 示例数据");
        }
    }
    {
        ReadLimits limits;
        limits.max_elements = 8;
        limits.max_bytes = 64 * 1024;
        limits.allow_unbounded_vlen = true;
        auto r = file.read_attribute("/", "tags", limits);
        CHECK(r.ok());
        if (r.ok()) {
            CHECK(r.value().state == ReadState::Success);
            CHECK_U64(r.value().data.strings.size(), 3);
            CHECK_TEXT(r.value().data.strings[1], "测试");
        }
    }

    // Scalar string dataset.
    {
        const DataRead read = read_dataset(file, "/metadata/name", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK(read.scalar_space);
        CHECK(read.data.kind == ValueKind::String);
        CHECK_TEXT(read.data.strings[0], "示例工程");
    }
    // Scalar float and parents.
    {
        const DataRead read = read_dataset(file, "/metadata/rate", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK_DOUBLE(read.data.f64[0], 50.0);
    }
    {
        auto deep = file.describe("/nested/deep/value");
        CHECK(deep.ok());
        if (deep.ok()) {
            CHECK(deep.value().kind == ObjectKind::Dataset);
            CHECK(deep.value().dataset->space.is_scalar());
            CHECK(deep.value().dataset->type.type_class == TypeClass::Integer);
        }
        const DataRead read = read_dataset(file, "/nested/deep/value", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK_I64(read.data.i64[0], -42);
    }
    // Same name in different paths keeps independent values.
    {
        const DataRead a = read_dataset(file, "/same_a/x", {}, ReadLimits{});
        const DataRead b = read_dataset(file, "/same_b/x", {}, ReadLimits{});
        CHECK_I64(a.data.i64[0], 11);
        CHECK_I64(b.data.i64[0], 22);
    }
    // String array dataset.
    {
        auto desc = file.describe("/data/channels");
        CHECK(desc.ok());
        if (desc.ok()) {
            DataSelection selection = full_selection(desc.value().dataset->space);
            const DataRead read = read_dataset(file, "/data/channels", selection, ReadLimits{});
            CHECK(read.state == ReadState::Success);
            CHECK_U64(read.data.strings.size(), 3);
            CHECK_TEXT(read.data.strings[0], "A");
            CHECK_TEXT(read.data.strings[1], "中文");
            CHECK_TEXT(read.data.strings[2], "");
        }
    }
    // Empty group exists and lists empty.
    {
        auto empty = file.list_group("/empty_group");
        CHECK(empty.ok());
        if (empty.ok()) CHECK(empty.value().entries.empty());
        auto elem_empty = file.list_group("/empty_group/missing");
        CHECK(!elem_empty.ok());
    }
    // describe a missing path fails with a readable error.
    {
        auto r = file.describe("/metadata/missing");
        CHECK(!r.ok());
        CHECK(!r.error().empty());
    }
}

void test_types_file() {
    using namespace h5b::core;
    File file = open_sample("types.h5");
    auto listing_result = file.list_group("/");
    CHECK(listing_result.ok());
    if (!listing_result.ok()) return;
    const GroupListing &listing = listing_result.value();

    auto scalar_i64 = [&](const std::string &path, int64_t expected) {
        const DataRead read = read_dataset(file, path, {}, ReadLimits{});
        CHECK_MSG(read.state == ReadState::Success, path + ": " + read.message);
        CHECK(read.data.kind == ValueKind::Int64);
        if (!read.data.i64.empty()) CHECK_I64(read.data.i64[0], expected);
    };
    auto scalar_u64 = [&](const std::string &path, uint64_t expected) {
        const DataRead read = read_dataset(file, path, {}, ReadLimits{});
        CHECK_MSG(read.state == ReadState::Success, path + ": " + read.message);
        CHECK(read.data.kind == ValueKind::UInt64);
        if (!read.data.u64.empty()) CHECK_U64(read.data.u64[0], expected);
    };

    scalar_i64("/int8_scalar", -128);
    scalar_u64("/uint8_scalar", 255);
    scalar_i64("/int16_scalar", -32768);
    scalar_u64("/uint16_scalar", 65535);
    scalar_i64("/int32_scalar", -2147483648LL);
    scalar_u64("/uint32_scalar", 4294967295ULL);
    scalar_i64("/int64_min", std::numeric_limits<int64_t>::min());
    scalar_i64("/int64_max", std::numeric_limits<int64_t>::max());
    scalar_u64("/uint64_max", std::numeric_limits<uint64_t>::max());
    scalar_i64("/int64_negative", -9007199254740993LL);

    {
        const DataRead read = read_dataset(file, "/float32_scalar", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK(read.data.kind == ValueKind::Float32);
        CHECK_DOUBLE(read.data.f32[0], 1.5);
        CHECK_TEXT(viewer::format_float32_roundtrip(read.data.f32[0]), "1.5");
    }
    {
        const DataRead read = read_dataset(file, "/float64_scalar", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK(read.data.kind == ValueKind::Float64);
        CHECK_DOUBLE(read.data.f64[0], -0.1);
        CHECK_TEXT(viewer::format_float64_roundtrip(read.data.f64[0]), "-0.1");
    }
    {
        const DataRead nan = read_dataset(file, "/float64_nan", {}, ReadLimits{});
        CHECK(std::isnan(nan.data.f64[0]));
        CHECK_TEXT(viewer::format_float64_roundtrip(nan.data.f64[0]), "NaN");
        const DataRead pinf = read_dataset(file, "/float64_posinf", {}, ReadLimits{});
        CHECK(std::isinf(pinf.data.f64[0]) && pinf.data.f64[0] > 0);
        CHECK_TEXT(viewer::format_float64_roundtrip(pinf.data.f64[0]), "Inf");
        const DataRead ninf = read_dataset(file, "/float64_neginf", {}, ReadLimits{});
        CHECK(std::isinf(ninf.data.f64[0]) && ninf.data.f64[0] < 0);
        CHECK_TEXT(viewer::format_float64_roundtrip(ninf.data.f64[0]), "-Inf");
        const DataRead fninf = read_dataset(file, "/float32_neginf", {}, ReadLimits{});
        CHECK(std::isinf(fninf.data.f32[0]) && fninf.data.f32[0] < 0);
        const DataRead negzero = read_dataset(file, "/float64_negzero", {}, ReadLimits{});
        CHECK(negzero.data.f64[0] == 0.0 && std::signbit(negzero.data.f64[0]));
        CHECK_TEXT(viewer::format_float64_roundtrip(negzero.data.f64[0]), "-0");
    }

    // Big-endian storage converted by HDF5 to native values.
    {
        auto desc = file.describe("/be_int32");
        const DataRead read = read_dataset(file, "/be_int32", full_selection(desc.value().dataset->space),
                                           ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK_U64(read.data.i64.size(), 3);
        CHECK_I64(read.data.i64[0], 1);
        CHECK_I64(read.data.i64[1], -2);
        CHECK_I64(read.data.i64[2], 300000);
        CHECK(desc.value().dataset->type.order == ByteOrder::Big);
    }
    {
        auto desc = file.describe("/be_uint64");
        const DataRead read = read_dataset(file, "/be_uint64", full_selection(desc.value().dataset->space),
                                           ReadLimits{});
        CHECK_U64(read.data.u64[0], 1);
        CHECK_U64(read.data.u64[1], (uint64_t{1} << 63) + 5);
    }
    {
        auto desc = file.describe("/be_float32");
        const DataRead read = read_dataset(file, "/be_float32", full_selection(desc.value().dataset->space),
                                           ReadLimits{});
        CHECK_DOUBLE(read.data.f32[0], 1.25);
        CHECK_DOUBLE(read.data.f32[1], -2.5);
    }
    {
        auto desc = file.describe("/be_float64");
        const DataRead read = read_dataset(file, "/be_float64", full_selection(desc.value().dataset->space),
                                           ReadLimits{});
        CHECK_DOUBLE(read.data.f64[0], 0.1);
        CHECK_DOUBLE(read.data.f64[1], 1e300);
    }

    // Shape semantics.
    {
        const ObjectEntry *array_len1 = find_entry(listing, "array_len1");
        CHECK(array_len1 && array_len1->dataset);
        CHECK(array_len1->dataset->space.space_class == SpaceClass::Simple);
        CHECK_U64(array_len1->dataset->space.rank, 1);
        CHECK_U64(array_len1->dataset->space.element_count, 1);
        CHECK_TEXT(format_shape_text(array_len1->dataset->space), "[1]");
        const DataRead read = read_dataset(file, "/array_len1",
                                           full_selection(array_len1->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK(!read.scalar_space);
        CHECK_U64(read.data.f64.size(), 1);
        CHECK_DOUBLE(read.data.f64[0], 3.5);
    }
    {
        const ObjectEntry *zero = find_entry(listing, "zero_len_2d");
        CHECK(zero && zero->dataset);
        CHECK(zero->dataset->space.space_class == SpaceClass::Simple);
        CHECK_TEXT(format_shape_text(zero->dataset->space), "[0, 3]");
        CHECK_U64(zero->dataset->space.element_count, 0);
        CHECK(zero->dataset->space.is_empty());
        const DataRead read = read_dataset(file, "/zero_len_2d", full_selection(zero->dataset->space),
                                           ReadLimits{});
        CHECK(read.state == ReadState::Empty);
        CHECK(read.data.size() == 0);
    }
    {
        const ObjectEntry *null_entry = find_entry(listing, "null_dataspace");
        CHECK(null_entry && null_entry->dataset);
        CHECK(null_entry->dataset->space.space_class == SpaceClass::Null);
        CHECK_U64(null_entry->dataset->space.element_count, 0);
        const DataRead read = read_dataset(file, "/null_dataspace", {}, ReadLimits{});
        CHECK(read.state == ReadState::Empty);
    }
    // Scalar vs Simple [1] distinction in Type/Space metadata.
    {
        auto scalar_desc = file.describe("/int32_scalar");
        CHECK(scalar_desc.ok() && scalar_desc.value().dataset);
        CHECK(scalar_desc.value().dataset->space.space_class == SpaceClass::Scalar);
        CHECK(scalar_desc.value().dataset->space.is_scalar());
    }

    // Matrix and partial hyperslab selection.
    {
        auto matrix = file.describe("/matrix_3x4");
        CHECK(matrix.ok());
        const auto &space = matrix.value().dataset->space;
        CHECK_U64(space.rank, 2);
        CHECK_U64(space.dims[0], 3);
        CHECK_U64(space.dims[1], 4);
        CHECK_U64(space.element_count, 12);
        const DataRead full = read_dataset(file, "/matrix_3x4", full_selection(space), ReadLimits{});
        CHECK_U64(full.data.i64.size(), 12);
        CHECK_I64(full.data.i64[11], 11);
        CHECK(full.selection_is_full);
        const DataRead part = read_dataset(file, "/matrix_3x4", {{1, 2}, {2, 2}}, ReadLimits{});
        CHECK(part.state == ReadState::Success);
        CHECK(!part.selection_is_full);
        CHECK_U64(part.data.i64.size(), 4);
        CHECK_I64(part.data.i64[0], 6);
        CHECK_I64(part.data.i64[1], 7);
        CHECK_I64(part.data.i64[2], 10);
        CHECK_I64(part.data.i64[3], 11);
        const DataRead outside = read_dataset(file, "/matrix_3x4", {{2, 0}, {2, 4}}, ReadLimits{});
        CHECK(outside.state == ReadState::Error);
        CHECK(!outside.message.empty());
        const DataRead wrong_rank = read_dataset(file, "/matrix_3x4", {{0}, {1}}, ReadLimits{});
        CHECK(wrong_rank.state == ReadState::Error);
    }
    // Large 1D / high-dimensional metadata and budget limit.
    {
        auto big = file.describe("/array_1d_5000");
        CHECK(big.ok());
        CHECK_U64(big.value().dataset->space.element_count, 5000);
        const DataRead whole = read_dataset(file, "/array_1d_5000",
                                            full_selection(big.value().dataset->space), ReadLimits{});
        CHECK(whole.state == ReadState::OverBudget);
        const DataRead prefix = read_dataset(file, "/array_1d_5000", {{0}, {1024}}, ReadLimits{});
        CHECK(prefix.state == ReadState::Success);
        CHECK_U64(prefix.data.i64.size(), 1024);
        CHECK_I64(prefix.data.i64[0], 0);
        CHECK_I64(prefix.data.i64[1023], 1023);
    }
    {
        auto high = file.describe("/highdim_3x4x5");
        CHECK(high.ok());
        CHECK_U64(high.value().dataset->space.rank, 3);
        CHECK_U64(high.value().dataset->space.element_count, 60);
        const viewer::ContentPlan plan = viewer::plan_dataset_content(*high.value().dataset);
        CHECK(plan.presentation == viewer::ContentPresentation::NumericTable);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == viewer::RangeViewKind::SliceND);
        CHECK(plan.window.is_slice);
        CHECK(plan.window.rank == 3);
        CHECK(plan.window.x_axis == 2);
        CHECK(plan.window.y_axis == 1);
        CHECK_U64(plan.window.total_rows, 4);
        CHECK_U64(plan.window.total_cols, 5);
        CHECK_U64(plan.window.row_count, 4);
        CHECK_U64(plan.window.col_count, 5);
        CHECK(plan.selection.count.size() == 3 && plan.selection.count[0] == 1 &&
              plan.selection.count[1] == 4 && plan.selection.count[2] == 5);
        CHECK(plan.expected_elements == 20);
        CHECK(plan.selection_is_partial);
        const viewer::ContentPlan preview_plan = viewer::plan_dataset_preview(*high.value().dataset);
        CHECK(preview_plan.pre_state == ReadState::Success);
        CHECK(preview_plan.expected_elements == 5);
    }

    // Strings.
    {
        const DataRead read = read_dataset(file, "/utf8_scalar", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK_TEXT(read.data.strings[0], "中文 UTF-8 字符串");
        auto desc = file.describe("/utf8_scalar");
        const auto decoded = viewer::decode_string(read.data.strings[0], desc.value().dataset->type);
        CHECK_TEXT(decoded.display, "中文 UTF-8 字符串");
        CHECK(!decoded.invalid_utf8);
        CHECK(decoded_string_diagnostics(decoded).empty());
    }
    {
        const DataRead empty = read_dataset(file, "/empty_string", {}, ReadLimits{});
        CHECK(empty.state == ReadState::Success);
        CHECK(empty.data.strings.size() == 1 && empty.data.strings[0].empty());
        const DataRead preview = read_dataset(file, "/empty_string", {}, ReadLimits{});
        auto desc = file.describe("/empty_string");
        const viewer::ObjectPreview p = viewer::make_value_preview(
            desc.value().dataset->type, desc.value().dataset->space, preview);
        CHECK_TEXT(p.text, "（空字符串）");
        CHECK(p.has_full_value && p.full_value.empty());
    }
    {
        auto desc = file.describe("/string_array_1d");
        const DataRead read = read_dataset(file, "/string_array_1d",
                                           full_selection(desc.value().dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK_U64(read.data.strings.size(), 4);
        CHECK_TEXT(read.data.strings[1], "中文");
        CHECK_TEXT(read.data.strings[2], "");
    }
    {
        auto desc = file.describe("/fixed_string_array");
        CHECK(desc.value().dataset->type.variable_length == false);
        CHECK_U64(desc.value().dataset->type.size, 6);
        const DataRead read = read_dataset(file, "/fixed_string_array",
                                           full_selection(desc.value().dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Success);
        const auto decoded = viewer::decode_string(read.data.strings[1], desc.value().dataset->type);
        CHECK_TEXT(decoded.logical, "def");
    }
    {
        const viewer::JsonFormatResult valid_json =
            viewer::format_json("{\"name\":\"示例\",\"count\":3,\"ratio\":1.50,\"items\":[true,null,\"x\"],\"big\":1234567890123456789}");
        CHECK(valid_json.ok);
        CHECK(valid_json.formatted.find("1234567890123456789") != std::string::npos);
    }
    // VLEN allocation budget enforced via custom allocator.
    {
        ReadLimits tiny;
        tiny.max_elements = 8;
        tiny.max_bytes = 64 * 1024;
        tiny.max_vlen_alloc_bytes = 4;
        auto desc = file.describe("/long_string_300");
        auto r = file.read_dataset("/long_string_300", full_selection(desc.value().dataset->space), tiny);
        CHECK(r.ok());
        if (r.ok()) {
            CHECK(r.value().state == ReadState::OverBudget);
            CHECK(r.value().message.find("预算") != std::string::npos ||
                  r.value().message.find("上限") != std::string::npos);
        }
    }
    // Fixed-size budget check before reading.
    {
        ReadLimits tiny;
        tiny.max_elements = 100;
        tiny.max_bytes = 8;
        auto r = file.read_dataset("/fixed_string_array", {{0}, {3}}, tiny);
        CHECK(r.ok());
        if (r.ok()) CHECK(r.value().state == ReadState::OverBudget);
    }
}

void test_containers_file() {
    using namespace h5b::core;
    File file = open_sample("containers.h5");
    auto listing_result = file.list_group("/");
    CHECK(listing_result.ok());
    if (!listing_result.ok()) return;
    const GroupListing &listing = listing_result.value();

    // Enum.
    {
        const ObjectEntry *entry = find_entry(listing, "enum_scalar");
        CHECK(entry && entry->dataset);
        const TypeInfo &type = entry->dataset->type;
        CHECK(type.type_class == TypeClass::Enum);
        CHECK_U64(type.enum_members.size(), 4);
        CHECK(type.super && type.super->type_class == TypeClass::Integer);
        bool found_red = false, found_unknown = false;
        for (const auto &member : type.enum_members) {
            if (member.name == "Red") {
                CHECK_TEXT(viewer::enum_member_value_text(member, *type.super), "0");
                found_red = true;
            }
            if (member.name == "Unknown") {
                CHECK_TEXT(viewer::enum_member_value_text(member, *type.super), "3");
                found_unknown = true;
            }
        }
        CHECK(found_red && found_unknown);
        CHECK(viewer::type_name_short(type).find("Enum") != std::string::npos);
        const DataRead read = read_dataset(file, "/enum_scalar", {}, ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK(read.data.kind == ValueKind::Int64);
        if (!read.data.i64.empty()) CHECK_I64(read.data.i64[0], 1);
        CHECK_TEXT(viewer::format_value(type, read.data, 0), "Green (1)");
        CHECK(core::supported_value_kind(type) == ValueKind::Int64);
    }
    // Compound.
    {
        const ObjectEntry *entry = find_entry(listing, "compound_points");
        CHECK(entry && entry->dataset);
        const TypeInfo &type = entry->dataset->type;
        CHECK(type.type_class == TypeClass::Compound);
        CHECK_U64(type.members.size(), 4);
        CHECK_TEXT(type.members[0].name, "x");
        CHECK_TEXT(type.members[1].name, "y");
        CHECK_TEXT(type.members[2].name, "id");
        CHECK_TEXT(type.members[3].name, "flag");
        CHECK(type.members[0].type->type_class == TypeClass::Float);
        CHECK(type.members[0].type->size == 4);
        CHECK(type.members[1].offset == 4);
        CHECK(type.members[2].offset == 12);
        CHECK_U64(type.members[3].offset, 16);
        CHECK_U64(entry->num_attrs, 1);
        const DataRead read = read_dataset(file, "/compound_points",
                                           full_selection(entry->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Unsupported);
        const ObjectEntry *nested = find_entry(listing, "compound_nested");
        CHECK(nested && nested->dataset);
        CHECK(nested->dataset->type.type_class == TypeClass::Compound);
        CHECK(nested->dataset->type.members[0].type->type_class == TypeClass::Compound);
        CHECK_U64(nested->dataset->type.members[0].type->members.size(), 4);
    }
    // H5T_ARRAY and named datatypes.
    {
        const ObjectEntry *entry = find_entry(listing, "array_dtype_ds");
        CHECK(entry && entry->dataset);
        CHECK(entry->dataset->type.type_class == TypeClass::Array);
        CHECK_U64(entry->dataset->type.array_dims.size(), 2);
        CHECK_U64(entry->dataset->type.array_dims[0], 2);
        CHECK_U64(entry->dataset->type.array_dims[1], 3);
        CHECK(entry->dataset->type.super && entry->dataset->type.super->type_class == TypeClass::Float);
        CHECK_U64(entry->dataset->space.element_count, 2); // Dataset shape is (2,), not [2,3]
        const DataRead read = read_dataset(file, "/array_dtype_ds",
                                           full_selection(entry->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK(read.data.kind == ValueKind::Float32);
        CHECK_U64(read.data.f32.size(), 12); // 2 external elements x 2x3 internal Array

        const ObjectEntry *named = find_entry(listing, "named_compound");
        CHECK(named && named->kind == ObjectKind::NamedDatatype && named->named_type);
        CHECK(named->named_type->type_class == TypeClass::Compound);
        CHECK(named->named_type->members.size() == 4);
        const ObjectEntry *named_array = find_entry(listing, "named_array_type");
        CHECK(named_array && named_array->kind == ObjectKind::NamedDatatype && named_array->named_type);
        CHECK(named_array->named_type->type_class == TypeClass::Array);
        const ObjectEntry *named_int = find_entry(listing, "named_int32");
        CHECK(named_int && named_int->kind == ObjectKind::NamedDatatype && named_int->named_type);
        CHECK(named_int->named_type->type_class == TypeClass::Integer);
    }
    // Vlen sequence and references.
    {
        const ObjectEntry *vlen = find_entry(listing, "vlen_sequence");
        CHECK(vlen && vlen->dataset);
        CHECK(vlen->dataset->type.type_class == TypeClass::Vlen);
        CHECK(vlen->dataset->type.super &&
              vlen->dataset->type.super->type_class == TypeClass::Integer);
        const DataRead read = read_dataset(file, "/vlen_sequence",
                                           full_selection(vlen->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Unsupported);
        const ObjectEntry *refs = find_entry(listing, "references");
        CHECK(refs && refs->dataset);
        CHECK(refs->dataset->type.type_class == TypeClass::Reference);
    }
    {
        const ObjectEntry *complex_entry = find_entry(listing, "complex64_array");
        CHECK(complex_entry && complex_entry->dataset);
        CHECK(complex_entry->dataset->type.type_class == TypeClass::Compound ||
              complex_entry->dataset->type.type_class == TypeClass::Complex);
    }
    // Virtual dataset blocked before reading.
    {
        const ObjectEntry *vds = find_entry(listing, "vds_blocked");
        CHECK(vds && vds->dataset);
        CHECK(vds->dataset->layout == DatasetLayout::Virtual);
        CHECK(vds->dataset->is_virtual);
        CHECK(vds->dataset->content_read_blocked);
        CHECK(vds->dataset->virtual_source_count == 2);
        const DataRead read = read_dataset(file, "/vds_blocked",
                                           full_selection(vds->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Blocked);
        CHECK(!read.message.empty());
    }
    // Dataset attributes.
    {
        auto attrs = file.list_attributes("/annotated_scalar");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            CHECK_U64(attrs.value().attributes.size(), 6);
        }
        ReadLimits limits;
        limits.max_elements = 8;
        limits.max_bytes = 64 * 1024;
        auto unit = file.read_attribute("/annotated_scalar", "unit", limits);
        CHECK(unit.ok() && unit.value().state == ReadState::Success);
        if (unit.ok()) CHECK_TEXT(unit.value().data.strings[0], "m/s");
        auto valid = file.read_attribute("/annotated_scalar", "valid", limits);
        CHECK(valid.ok() && valid.value().state == ReadState::Success);
        if (valid.ok()) CHECK_I64(valid.value().data.i64[0], 1);
        auto limits_attr = file.read_attribute("/annotated_scalar", "limits", limits);
        CHECK(limits_attr.ok() && limits_attr.value().state == ReadState::Success);
        if (limits_attr.ok()) {
            CHECK_U64(limits_attr.value().data.f64.size(), 2);
            CHECK_DOUBLE(limits_attr.value().data.f64[1], 10.0);
        }
        auto long_name = file.read_attribute("/annotated_scalar", "long_name", limits);
        CHECK(long_name.ok() && long_name.value().state == ReadState::NeedsExplicit);
        limits.allow_unbounded_vlen = true;
        auto long_name2 = file.read_attribute("/annotated_scalar", "long_name", limits);
        CHECK(long_name2.ok() && long_name2.value().state == ReadState::Success);
        if (long_name2.ok()) CHECK_TEXT(long_name2.value().data.strings[0], "速度");
        auto empty_text = file.read_attribute("/annotated_scalar", "empty_text", limits);
        CHECK(empty_text.ok() && empty_text.value().state == ReadState::Success);
        if (empty_text.ok()) CHECK(empty_text.value().data.strings[0].empty());
    }
    // Attribute content planning: preview vs explicit.
    {
        auto attrs = file.list_attributes("/annotated_scalar");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            for (const auto &attr : attrs.value().attributes) {
                if (attr.name == "unit") {
                    const auto preview_plan = viewer::plan_attribute_content(attr, false);
                    CHECK(preview_plan.pre_state == ReadState::Success);
                    const auto detail_plan = viewer::plan_attribute_content(attr, true);
                    CHECK(detail_plan.pre_state == ReadState::Success);
                    CHECK(detail_plan.presentation == viewer::ContentPresentation::Text);
                }
                if (attr.name == "limits") {
                    const auto preview_plan = viewer::plan_attribute_content(attr, false);
                    CHECK(preview_plan.pre_state == ReadState::Success);
                    const auto detail_plan = viewer::plan_attribute_content(attr, true);
                    CHECK(detail_plan.presentation == viewer::ContentPresentation::NumericTable);
                }
                if (attr.name == "long_name") {
                    const auto preview_plan = viewer::plan_attribute_content(attr, false);
                    CHECK(preview_plan.pre_state == ReadState::NeedsExplicit);
                    const auto detail_plan = viewer::plan_attribute_content(attr, true);
                    CHECK(detail_plan.pre_state == ReadState::NeedsExplicit);
                    const auto granted = viewer::plan_attribute_content(attr, true, true);
                    CHECK(granted.pre_state == ReadState::Success);
                    CHECK(granted.limits.allow_unbounded_vlen);
                }
            }
        }
    }
}

void test_special_file() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    File file = open_sample("special.h5");
    auto listing_result = file.list_group("/");
    CHECK(listing_result.ok());
    if (!listing_result.ok()) return;
    const GroupListing &listing = listing_result.value();

    auto read_string_scalar = [&](const std::string &path) -> std::pair<DataRead, TypeInfo> {
        auto desc = file.describe(path);
        CHECK_MSG(desc.ok(), path + ": " + desc.error());
        if (!desc.ok()) return {{}, {}};
        const DataRead read = read_dataset(file, path, {}, ReadLimits{});
        return {read, desc.value().dataset->type};
    };

    {
        auto [read, type] = read_string_scalar("/fixed_nullterm");
        CHECK(read.state == ReadState::Success);
        CHECK_U64(type.size, 8);
        CHECK(type.str_pad == StringPad::NullTerm);
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_TEXT(decoded.logical, "abc");
        CHECK(decoded.trailing_nonzero_after_nul);
        CHECK(!decoded.invalid_utf8);
        CHECK_TEXT(decoded.display, "abc");
        CHECK(!decoded_string_diagnostics(decoded).empty());
        CHECK_TEXT(hex_dump(std::string("AB", 2)).substr(0, 8), "00000000");
    }
    {
        auto [read, type] = read_string_scalar("/fixed_nullpad");
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_TEXT(decoded.logical, "abc");
        CHECK(!decoded.trailing_nonzero_after_nul);
        CHECK(!decoded.invalid_utf8);
    }
    {
        auto [read, type] = read_string_scalar("/fixed_spacepad");
        CHECK(type.str_pad == StringPad::SpacePad);
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_TEXT(decoded.logical, "abc");
        CHECK(decoded.padded_trimmed);
        CHECK_TEXT(decoded.storage_raw, "abc     ");
    }
    {
        auto [read, type] = read_string_scalar("/fixed_utf8_chinese");
        CHECK(type.cset == StringCset::Utf8);
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_TEXT(decoded.logical, "中文");
        CHECK(!decoded.invalid_utf8);
        CHECK(!decoded.cset_mismatch);
    }
    {
        auto [read, type] = read_string_scalar("/fixed_ascii_mismatch");
        CHECK(type.cset == StringCset::Ascii);
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK(decoded.cset_mismatch);
        CHECK_TEXT(decoded.logical, "中文");
        CHECK(!decoded.invalid_utf8);
        CHECK(decoded_string_diagnostics(decoded).find("ASCII") != std::string::npos);
    }
    {
        auto [read, type] = read_string_scalar("/fixed_invalid_utf8");
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK(decoded.invalid_utf8);
        CHECK_TEXT(decoded.display, "\\xFF\\xFEAB");
        CHECK(decoded.logical.size() == 4);
        CHECK_TEXT(decoded.logical.substr(2, 2), "AB");
        // Raw bytes are preserved in storage_raw.
        CHECK(static_cast<unsigned char>(decoded.storage_raw[0]) == 0xFF);
        CHECK(static_cast<unsigned char>(decoded.storage_raw[1]) == 0xFE);
    }
    {
        auto [read, type] = read_string_scalar("/fixed_embedded_nul_spacepad");
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK(decoded.embedded_nul);
        CHECK(decoded.padded_trimmed);
        CHECK(decoded.logical == std::string("ab\0cd", 5));
        CHECK(decoded.display.find("\\0") != std::string::npos);
    }
    {
        auto [read, type] = read_string_scalar("/fixed_full_no_terminator");
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_TEXT(decoded.logical, "abcd");
        CHECK(!decoded.trailing_nonzero_after_nul);
    }
    {
        auto [read, type] = read_string_scalar("/fixed_long_200");
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_U64(decoded.logical.size(), 200);
        auto desc = file.describe("/fixed_long_200");
        const ObjectPreview preview = make_value_preview(type, desc.value().dataset->space, read);
        CHECK(preview.kind == PreviewKind::Text);
        CHECK(preview.truncated);
        CHECK(utf8_is_valid(preview.text));
        CHECK(preview.has_full_value);
        CHECK_U64(preview.full_value.size(), 200);
        CHECK(utf8_codepoint_count(preview.text) <= 129);
    }
    // Vlen strings & JSON.
    {
        auto [read, type] = read_string_scalar("/vlen_scalar");
        CHECK(read.state == ReadState::Success);
        CHECK(type.variable_length);
        const auto decoded = decode_string(read.data.strings[0], type);
        CHECK_TEXT(decoded.logical, "可变长度字符串 hello");
        auto [json_read, json_type] = read_string_scalar("/json_scalar");
        CHECK(json_read.state == ReadState::Success);
        const auto formatted = format_json(json_read.data.strings[0]);
        CHECK(formatted.ok);
        CHECK(formatted.formatted.find("\"value\": 1.5") != std::string::npos);
        CHECK(formatted.formatted.find("\"flags\"") != std::string::npos);
    }
    {
        auto desc = file.describe("/vlen_array");
        const DataRead read = read_dataset(file, "/vlen_array",
                                           full_selection(desc.value().dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Success);
        CHECK_U64(read.data.strings.size(), 3);
        CHECK_TEXT(read.data.strings[0], "");
        CHECK_TEXT(read.data.strings[1], "short");
        CHECK_TEXT(read.data.strings[2], "中文 UTF-8");
    }
    {
        auto desc = file.describe("/fixed_string_array");
        const ObjectPreview preview = make_value_preview(
            desc.value().dataset->type, desc.value().dataset->space,
            read_dataset(file, "/fixed_string_array",
                         full_selection(desc.value().dataset->space), ReadLimits{}));
        CHECK(preview.kind == PreviewKind::StringArray);
        CHECK(preview.text.find("a") != std::string::npos);
        CHECK(preview.text.find("b") != std::string::npos);
        CHECK(preview.text.find("c") != std::string::npos);
    }
    // Attributes.
    {
        ReadLimits limits;
        limits.max_elements = 8;
        limits.max_bytes = 64 * 1024;
        auto fixed_attr = file.read_attribute("/", "fixed_attr", limits);
        CHECK(fixed_attr.ok() && fixed_attr.value().state == ReadState::Success);
        if (fixed_attr.ok())
            CHECK(fixed_attr.value().data.strings[0] == std::string("attr\0\0\0\0", 8));
        auto vlen_attr = file.read_attribute("/", "vlen_attr", limits);
        CHECK(vlen_attr.ok() && vlen_attr.value().state == ReadState::NeedsExplicit);
        limits.allow_unbounded_vlen = true;
        auto vlen_attr2 = file.read_attribute("/", "vlen_attr", limits);
        CHECK(vlen_attr2.ok() && vlen_attr2.value().state == ReadState::Success);
        if (vlen_attr2.ok()) CHECK_TEXT(vlen_attr2.value().data.strings[0], "可变属性文本");
        auto note = file.read_attribute("/fixed_nullpad", "note", limits);
        CHECK(note.ok() && note.value().state == ReadState::Success);
        auto attrs = file.list_attributes("/fixed_nullpad");
        CHECK(attrs.ok() && attrs.value().attributes.size() == 1);
        if (attrs.ok()) {
            const auto preview = make_value_preview(attrs.value().attributes[0].type,
                                                    attrs.value().attributes[0].space,
                                                    note.value());
            CHECK(preview.kind == PreviewKind::Text);
            CHECK_TEXT(preview.full_value, "note pad");
        }
    }
    // Opaque / bitfield metadata and unsupported content.
    {
        const ObjectEntry *opaque = find_entry(listing, "opaque_ds");
        CHECK(opaque && opaque->dataset);
        CHECK(opaque->dataset->type.type_class == TypeClass::Opaque);
        CHECK_TEXT(opaque->dataset->type.opaque_tag, "test_opaque");
        const DataRead read = read_dataset(file, "/opaque_ds",
                                           full_selection(opaque->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Unsupported);
        const ObjectEntry *bitfield = find_entry(listing, "bitfield_ds");
        CHECK(bitfield && bitfield->dataset);
        CHECK(bitfield->dataset->type.type_class == TypeClass::Bitfield);
        CHECK_U64(bitfield->dataset->type.precision, 16);
    }
    // External raw storage blocked.
    {
        const ObjectEntry *ext_raw = find_entry(listing, "external_raw");
        CHECK(ext_raw && ext_raw->dataset);
        CHECK(ext_raw->dataset->has_external_storage);
        CHECK(ext_raw->dataset->external_file_count == 1);
        CHECK(ext_raw->dataset->content_read_blocked);
        const DataRead read = read_dataset(file, "/external_raw",
                                           full_selection(ext_raw->dataset->space), ReadLimits{});
        CHECK(read.state == ReadState::Blocked);
    }
    // Links.
    {
        const ObjectEntry *ext_link = find_entry(listing, "ext_link");
        CHECK(ext_link && !ext_link->resolved);
        CHECK(ext_link->link_kind == LinkKind::External);
        CHECK_TEXT(ext_link->link_target, "other_file.h5::/target");
        CHECK(ext_link->link_error.find("外部链接") != std::string::npos);
        auto desc = file.describe("/ext_link");
        CHECK(!desc.ok());
        CHECK(desc.error().find("外部链接") != std::string::npos);

        const ObjectEntry *soft = find_entry(listing, "soft_to_fixed");
        CHECK(soft && soft->resolved);
        CHECK(soft->link_kind == LinkKind::Soft);
        CHECK_TEXT(soft->link_target, "/fixed_nullpad");
        CHECK(soft->kind == ObjectKind::Dataset);
        CHECK(soft->dataset != nullptr);
        {
            const DataRead read = read_dataset(file, "/soft_to_fixed", {}, ReadLimits{});
            CHECK(read.state == ReadState::Success);
        }
        auto soft_desc = file.describe("/soft_to_fixed");
        CHECK(soft_desc.ok());
        if (soft_desc.ok()) {
            CHECK(soft_desc.value().incoming_link_kind == LinkKind::Soft);
            CHECK_TEXT(soft_desc.value().incoming_link_target, "/fixed_nullpad");
        }

        const ObjectEntry *dangling = find_entry(listing, "soft_dangling");
        CHECK(dangling && !dangling->resolved);
        CHECK(dangling->link_kind == LinkKind::Soft);
        CHECK(!dangling->link_error.empty());
        auto dangling_desc = file.describe("/soft_dangling");
        CHECK(!dangling_desc.ok());

        const ObjectEntry *cycle_a = find_entry(listing, "soft_cycle_a");
        CHECK(cycle_a && !cycle_a->resolved);
        CHECK(cycle_a->link_error.find("循环") != std::string::npos);
        const ObjectEntry *to_ext = find_entry(listing, "soft_to_ext");
        CHECK(to_ext && !to_ext->resolved);
        CHECK(to_ext->link_error.find("外部链接") != std::string::npos);
        const ObjectEntry *alias = find_entry(listing, "hard_alias");
        CHECK(alias && alias->resolved && alias->link_kind == LinkKind::Hard);
        CHECK(alias->kind == ObjectKind::Dataset);
        {
            const DataRead read = read_dataset(file, "/hard_alias", {}, ReadLimits{});
            CHECK(read.state == ReadState::Success);
        }
    }
    // Group cycles.
    {
        const ObjectEntry *loop = find_entry(listing, "loop");
        CHECK(loop && loop->resolved && loop->kind == ObjectKind::Group && !loop->cycle);
        auto loop_listing = file.list_group("/loop");
        CHECK(loop_listing.ok());
        if (loop_listing.ok()) {
            const ObjectEntry *self = find_entry(loop_listing.value(), "self");
            CHECK(self && self->cycle && self->kind == ObjectKind::Group);
            const ObjectEntry *sub = find_entry(loop_listing.value(), "sub");
            CHECK(sub && !sub->cycle && sub->kind == ObjectKind::Group);
        }
        auto sub_listing = file.list_group("/loop/sub");
        CHECK(sub_listing.ok());
        if (sub_listing.ok()) {
            const ObjectEntry *back = find_entry(sub_listing.value(), "back");
            CHECK(back && back->cycle && back->kind == ObjectKind::Group);
            const ObjectEntry *value = find_entry(sub_listing.value(), "value");
            CHECK(value && !value->cycle && value->kind == ObjectKind::Dataset);
            const DataRead read = read_dataset(file, "/loop/sub/value", {}, ReadLimits{});
            CHECK(read.state == ReadState::Success);
            CHECK_I64(read.data.i64[0], 7);
        }
        auto cycle_desc = file.describe("/loop/self");
        CHECK(!cycle_desc.ok());
        CHECK(cycle_desc.error().find("循环") != std::string::npos);
        auto cycle_list = file.list_group("/loop/sub/back");
        CHECK(!cycle_list.ok());
        CHECK(cycle_list.error().find("循环") != std::string::npos);
        // A soft link to /loop in a different branch is a valid, non-cyclic path.
        auto alt_listing = file.list_group("/alt");
        CHECK(alt_listing.ok());
        if (alt_listing.ok()) {
            const ObjectEntry *linked = find_entry(alt_listing.value(), "linked_loop");
            CHECK(linked && linked->resolved && linked->kind == ObjectKind::Group);
            CHECK(!linked->cycle);
        }
        auto alt_linked = file.list_group("/alt/linked_loop");
        CHECK(alt_linked.ok());
        if (alt_linked.ok()) {
            const ObjectEntry *self = find_entry(alt_linked.value(), "self");
            CHECK(self && self->cycle);
            const ObjectEntry *sub = find_entry(alt_linked.value(), "sub");
            CHECK(sub && !sub->cycle);
        }
    }
}

void test_session() {
    using namespace h5b::doc;
    using namespace h5b::viewer;
    auto opened = FileSession::open(sample_path("basic.h5"));
    CHECK(opened.ok());
    if (!opened.ok()) return;
    auto session = opened.take();

    CHECK(session->location().path == "/");
    CHECK(session->location().kind == core::ObjectKind::Group);
    CHECK(session->history().size() == 1);
    CHECK(!session->can_go_back());
    CHECK(!session->can_go_forward());
    CHECK(!session->can_go_up());
    CHECK(session->current_listing() != nullptr);
    if (session->current_listing()) {
        const auto &listing = *session->current_listing();
        auto sorted = filter_and_sort_entries(listing, "", GroupSortMode::KindThenName);
        CHECK_U64(sorted.size(), 6);
        // Group-first ordering: groups before other kinds, alphabetical inside.
        CHECK_TEXT(sorted[0]->name, "data");
        auto filtered = filter_and_sort_entries(listing, "META", GroupSortMode::KindThenName);
        CHECK_U64(filtered.size(), 1);
        CHECK_TEXT(filtered[0]->name, "metadata");
        auto desc = filter_and_sort_entries(listing, "", GroupSortMode::NameDescending);
        CHECK_TEXT(desc[0]->name, "same_b");
    }

    // Select only updates selection/preview, not history.
    std::string error;
    CHECK(session->select_entry("/metadata", error));
    CHECK(session->selection_path() == "/metadata");
    CHECK(session->history().size() == 1);
    CHECK(session->history()[0].selection_path == "/metadata");
    {
        const auto *entry = session->selected_entry();
        CHECK(entry != nullptr);
        if (entry) {
            session->begin_ui_frame();
            const auto preview = session->preview_for_entry(*entry, true);
            CHECK(preview.kind == PreviewKind::Group);
        }
    }
    CHECK(!session->select_entry("/does_not_exist", error));
    CHECK(!error.empty());

    // Enter group: filter resets, selection clears, history grows.
    session->set_filter("meta");
    CHECK(session->navigate_to_path("/data", error));
    CHECK(session->location().path == "/data");
    CHECK(session->history().size() == 2);
    CHECK(session->history_index() == 1);
    CHECK(session->selection_path().empty());
    CHECK(session->filter().empty());
    CHECK(session->can_go_back());
    CHECK(session->can_go_up());
    CHECK(session->history()[0].selection_path == "/metadata");
    CHECK(session->history()[0].filter == "meta");

    // Select a dataset: preview reads bounded content.
    CHECK(session->select_entry("/data/response", error));
    CHECK(session->history().size() == 2);
    {
        const auto *entry = session->selected_entry();
        CHECK(entry && entry->dataset);
        if (entry) {
            session->begin_ui_frame();
            const auto preview = session->preview_for_entry(*entry, true);
            CHECK(preview.kind == PreviewKind::NumericArray);
            CHECK(preview.text.find("1") != std::string::npos);
            CHECK(preview.text.find("4.125") != std::string::npos);
            CHECK(!preview.is_error);
        }
    }

    // Open dataset location: main view plan and bounded read.
    CHECK(session->navigate_to_path("/metadata/rate", error));
    CHECK(session->location().path == "/metadata/rate");
    CHECK(session->location().kind == core::ObjectKind::Dataset);
    CHECK(session->dataset_view() != nullptr);
    if (session->dataset_view()) {
        const auto &view = *session->dataset_view();
        CHECK(view.plan.presentation == ContentPresentation::Scalar);
        CHECK(view.read_attempted);
        CHECK(view.error.empty());
        CHECK(view.read.state == core::ReadState::Success);
        if (!view.read.data.f64.empty()) CHECK_DOUBLE(view.read.data.f64[0], 50.0);
    }
    CHECK(session->history().size() == 3);
    CHECK(session->can_go_up());

    // Up goes to the parent group, then back restores dataset and selection.
    CHECK(session->go_up(error));
    CHECK(session->location().path == "/metadata");
    CHECK(session->location().kind == core::ObjectKind::Group);
    CHECK(session->history().size() == 4);

    CHECK(session->go_back(error));
    CHECK(session->location().path == "/metadata/rate");
    CHECK(session->history_index() == 2);
    CHECK(session->go_back(error));
    CHECK(session->location().path == "/data");
    CHECK(session->selection_path() == "/data/response");
    CHECK(session->filter().empty());
    CHECK(session->history_index() == 1);
    CHECK(session->go_back(error));
    CHECK(session->location().path == "/");
    CHECK(session->selection_path() == "/metadata");
    CHECK(session->filter() == "meta");
    CHECK(session->history_index() == 0);
    CHECK(!session->go_back(error));

    // Forward restores entries without adding history.
    CHECK(session->go_forward(error));
    CHECK(session->location().path == "/data");
    CHECK(session->selection_path() == "/data/response");
    CHECK(session->history_index() == 1);

    // Navigating after going back clears the forward branch.
    CHECK(session->navigate_to_path("/nested/deep", error));
    CHECK(session->history().size() == 3);
    CHECK(!session->can_go_forward());
    CHECK(session->location().path == "/nested/deep");
    CHECK(session->tree_nodes().count("/nested") == 1);
    CHECK(session->tree_nodes().at("/").expanded);
    CHECK(session->tree_nodes().at("/nested").expanded);

    // Invalid paths keep location.
    CHECK(!session->navigate_to_path("/missing/path", error));
    CHECK(!error.empty());
    CHECK(session->location().path == "/nested/deep");
    CHECK(!session->navigate_to_path("relative/path", error));
    CHECK(session->location().path == "/nested/deep");

    // Tree toggle loads children lazily.
    session->toggle_tree_node("/nested/deep");
    auto *node = session->find_tree_node("/nested/deep");
    CHECK(node && node->expanded && node->loaded && node->listing);
    if (node && node->listing) CHECK(find_entry(*node->listing, "value") != nullptr);

    // Attribute preview on selected entry: root group attrs.
    CHECK(session->navigate_to_path("/", error));
    const AttributeState &root_attrs = session->ensure_attributes("/");
    CHECK(root_attrs.loaded && !root_attrs.failed);
    CHECK_U64(root_attrs.list.attributes.size(), 4);
    session->begin_ui_frame();
    int needs_explicit = 0;
    for (const auto &attr : root_attrs.list.attributes) {
        const auto preview = session->attribute_preview("/", attr, true);
        if (attr.name == "title") {
            CHECK(preview.kind == PreviewKind::NeedsExplicit);
            ++needs_explicit;
        }
        if (attr.name == "version") {
            CHECK(preview.kind == PreviewKind::Scalar);
            CHECK_TEXT(preview.text, "2");
            CHECK_TEXT(preview.full_value, "2");
        }
        if (attr.name == "scale") {
            CHECK(preview.kind == PreviewKind::Scalar);
            CHECK_TEXT(preview.text, "0.5");
        }
    }
    CHECK(needs_explicit == 1);

    // Dataset attribute previews via session.
    const AttributeState &dataset_attrs = session->ensure_attributes("/data/response");
    CHECK(dataset_attrs.loaded);
    CHECK(dataset_attrs.list.attributes.empty());

    // Close path: open failure keeps nothing weird, custom extension is accepted.
    auto bad = FileSession::open("/tmp/h5b_test_not_hdf5.txt");
    CHECK(!bad.ok());
}

void test_session_cycles_and_autopreview() {
    using namespace h5b::doc;
    using namespace h5b::viewer;
    {
        auto opened = FileSession::open(sample_path("special.h5"));
        CHECK(opened.ok());
        if (!opened.ok()) return;
        auto session = opened.take();
        std::string error;
        CHECK(session->navigate_to_path("/loop/sub", error));
        CHECK(session->location().path == "/loop/sub");
        const auto *back = [&]() -> const core::ObjectEntry * {
            if (!session->current_listing()) return nullptr;
            return find_entry(*session->current_listing(), "back");
        }();
        CHECK(back && back->cycle);
        // Selecting a cyclic branch is allowed for preview, entering is not.
        CHECK(session->select_entry("/loop/sub/back", error));
        const auto *selected = session->selected_entry();
        CHECK(selected && selected->cycle);
        if (selected) {
            session->begin_ui_frame();
            const auto preview = session->preview_for_entry(*selected, true);
            CHECK(preview.is_error);
            CHECK(preview.text.find("循环") != std::string::npos);
        }
        CHECK(!session->navigate_to_path("/loop/sub/back", error));
        CHECK(error.find("循环") != std::string::npos);
        CHECK(session->location().path == "/loop/sub");

        // Direct address of a soft link cycle is rejected and keeps location.
        CHECK(!session->navigate_to_path("/soft_cycle_a", error));
        CHECK(session->location().path == "/loop/sub");

        CHECK(session->navigate_to_path("/alt/linked_loop", error));
        CHECK(session->location().path == "/alt/linked_loop");
        CHECK(session->current_listing() != nullptr);
        if (session->current_listing()) {
            const auto *self = find_entry(*session->current_listing(), "self");
            CHECK(self && self->cycle);
            const auto *sub = find_entry(*session->current_listing(), "sub");
            CHECK(sub && !sub->cycle);
        }
    }
    {
        auto opened = FileSession::open(sample_path("types.h5"));
        CHECK(opened.ok());
        if (!opened.ok()) return;
        auto session = opened.take();
        const auto &listing = *session->current_listing();
        int computed_first_frame = 0;
        int pending_first_frame = 0;
        session->begin_ui_frame();
        for (const auto &entry : listing.entries) {
            const auto preview = session->preview_for_entry(entry, false);
            if (preview.kind == PreviewKind::Pending) {
                ++pending_first_frame;
            } else if (!preview.is_error && preview.kind != PreviewKind::Empty &&
                       preview.kind != PreviewKind::Unsupported) {
                ++computed_first_frame;
            }
        }
        CHECK(static_cast<uint64_t>(computed_first_frame) <=
              viewer::default_settings().resource.auto_preview_objects_per_frame);
        CHECK(pending_first_frame > 0);

        // Subsequent frames finish all previews without exceeding per-frame limits.
        int total_pending = 0;
        for (int frame = 0; frame < 30; ++frame) {
            session->begin_ui_frame();
            int pending = 0;
            for (const auto &entry : listing.entries) {
                const auto preview = session->preview_for_entry(entry, false);
                if (preview.kind == PreviewKind::Pending) ++pending;
            }
            total_pending = pending;
            if (pending == 0) break;
        }
        CHECK(total_pending == 0);

        // Spot-check specific previews.
        auto find_preview = [&](const std::string &name) {
            const auto *entry = find_entry(listing, name);
            CHECK(entry != nullptr);
            return entry ? session->preview_for_entry(*entry, true) : ObjectPreview{};
        };
        CHECK_TEXT(find_preview("int64_negative").full_value, "-9007199254740993");
        CHECK(find_preview("float64_nan").text == "NaN");
        CHECK(find_preview("null_dataspace").kind == PreviewKind::Empty);
        CHECK(find_preview("zero_len_2d").kind == PreviewKind::Empty);
        const auto highdim_preview = find_preview("highdim_3x4x5");
        CHECK(highdim_preview.kind == PreviewKind::NumericArray);
        CHECK(highdim_preview.truncated);
        const auto long_preview = find_preview("long_string_300");
        CHECK(long_preview.kind == PreviewKind::Text);
        CHECK(long_preview.truncated);
        CHECK(long_preview.has_full_value);
        const auto json_preview = find_preview("json_valid");
        CHECK(json_preview.kind == PreviewKind::Text);
        CHECK(!json_preview.is_error);
        const auto big_preview = find_preview("matrix_70x40");
        CHECK(big_preview.kind == PreviewKind::NumericArray);
        CHECK(big_preview.truncated);
    }
}

core::TypeInfo make_int_type(size_t size, bool is_signed) {
    core::TypeInfo type;
    type.type_class = core::TypeClass::Integer;
    type.size = size;
    type.size_known = true;
    type.bit_offset = 0;
    type.precision = size * 8;
    type.order = core::ByteOrder::Little;
    type.sign = is_signed ? core::IntSign::Signed : core::IntSign::Unsigned;
    return type;
}

core::TypeInfo make_float_type(size_t size) {
    core::TypeInfo type;
    type.type_class = core::TypeClass::Float;
    type.size = size;
    type.size_known = true;
    type.bit_offset = 0;
    type.precision = size * 8;
    type.order = core::ByteOrder::Little;
    return type;
}

core::TypeInfo make_string_type(size_t size, bool vlen, core::StringCset cset = core::StringCset::Utf8,
                                core::StringPad pad = core::StringPad::NullPad) {
    core::TypeInfo type;
    type.type_class = core::TypeClass::String;
    type.size = size;
    type.size_known = true;
    type.variable_length = vlen;
    type.cset = cset;
    type.str_pad = pad;
    return type;
}

core::SpaceInfo make_scalar_space() {
    core::SpaceInfo space;
    space.space_class = core::SpaceClass::Scalar;
    space.element_count = 1;
    return space;
}

core::SpaceInfo make_simple_space(std::vector<uint64_t> dims) {
    core::SpaceInfo space;
    space.space_class = core::SpaceClass::Simple;
    space.rank = static_cast<int>(dims.size());
    space.dims = std::move(dims);
    uint64_t count = 1;
    bool overflow = false;
    for (uint64_t d : space.dims) {
        uint64_t product = 0;
        if (!core::checked_mul_u64(count, d, product)) {
            overflow = true;
            break;
        }
        count = product;
    }
    space.count_overflow = overflow;
    space.element_count = overflow ? 0 : count;
    return space;
}

core::SpaceInfo make_null_space() {
    core::SpaceInfo space;
    space.space_class = core::SpaceClass::Null;
    space.element_count = 0;
    return space;
}

core::DatasetInfo make_dataset_info(core::TypeInfo type, core::SpaceInfo space) {
    core::DatasetInfo info;
    info.type = std::move(type);
    info.space = std::move(space);
    if (!info.space.count_overflow && !core::type_is_variable_size(info.type) &&
        info.type.size_known) {
        uint64_t bytes = 0;
        if (core::checked_mul_u64(info.space.element_count, info.type.size, bytes)) {
            info.logical_size_known = true;
            info.logical_size_bytes = bytes;
        }
    }
    return info;
}

core::TypeInfo make_enum_type(core::TypeInfo base,
                              std::vector<std::pair<std::string, std::vector<uint8_t>>> members) {
    core::TypeInfo type;
    type.type_class = core::TypeClass::Enum;
    type.size = base.size;
    type.size_known = base.size_known;
    type.super = std::make_shared<core::TypeInfo>(base);
    for (auto &item : members) {
        core::EnumMember member;
        member.name = std::move(item.first);
        member.raw_value = std::move(item.second);
        type.enum_members.push_back(std::move(member));
    }
    return type;
}

std::vector<uint8_t> int_bytes(uint64_t raw, size_t size, bool big) {
    std::vector<uint8_t> out(size, 0);
    for (size_t i = 0; i < size; ++i) {
        const uint8_t byte = static_cast<uint8_t>((raw >> (8 * i)) & 0xFF);
        if (big) {
            out[size - 1 - i] = byte;
        } else {
            out[i] = byte;
        }
    }
    return out;
}

core::TypeInfo make_array_type(core::TypeInfo super, std::vector<uint64_t> dims) {
    core::TypeInfo type;
    type.type_class = core::TypeClass::Array;
    type.super = std::make_shared<core::TypeInfo>(std::move(super));
    type.array_dims = std::move(dims);
    uint64_t count = 1;
    for (uint64_t d : type.array_dims) {
        uint64_t next = 0;
        if (!core::checked_mul_u64(count, d, next)) {
            count = 0;
            break;
        }
        count = next;
    }
    const uint64_t base = type.super->size_known ? static_cast<uint64_t>(type.super->size) : 0;
    uint64_t total = 0;
    if (count != 0 && base != 0 && core::checked_mul_u64(count, base, total)) {
        type.size = static_cast<size_t>(total);
        type.size_known = true;
    }
    return type;
}

void test_enum_model() {
    using namespace h5b::core;
    using namespace h5b::viewer;

    // Enum value kind follows the supported base integer type exactly.
    for (size_t size : {size_t{1}, size_t{2}, size_t{4}, size_t{8}}) {
        for (bool is_signed : {true, false}) {
            for (ByteOrder order : {ByteOrder::Little, ByteOrder::Big}) {
                TypeInfo base = make_int_type(size, is_signed);
                base.order = order;
                TypeInfo type = make_enum_type(base, {{"A", std::vector<uint8_t>(size, 0)}});
                const auto kind = supported_value_kind(type);
                CHECK(kind.has_value());
                if (kind) {
                    CHECK(*kind == (is_signed ? ValueKind::Int64 : ValueKind::UInt64));
                }
                CHECK(value_base_type(type) == type.super.get());
            }
        }
    }
    {
        TypeInfo base = make_int_type(4, true);
        TypeInfo no_super;
        no_super.type_class = TypeClass::Enum;
        no_super.size = 4;
        no_super.size_known = true;
        CHECK(!supported_value_kind(no_super).has_value());
        CHECK(value_base_type(no_super) == nullptr);

        TypeInfo bad_precision = make_enum_type(base, {{"A", int_bytes(0, 4, false)}});
        bad_precision.super->precision = 12;
        CHECK(!supported_value_kind(bad_precision).has_value());

        TypeInfo bad_offset = make_enum_type(base, {{"A", int_bytes(0, 4, false)}});
        bad_offset.super->bit_offset = 4;
        CHECK(!supported_value_kind(bad_offset).has_value());

        TypeInfo bad_width = make_enum_type(base, {{"A", int_bytes(0, 4, false)}});
        bad_width.super->size = 3;
        bad_width.super->precision = 24;
        CHECK(!supported_value_kind(bad_width).has_value());

        TypeInfo bad_sign = make_enum_type(base, {{"A", int_bytes(0, 4, false)}});
        bad_sign.super->sign = IntSign::Unknown;
        CHECK(!supported_value_kind(bad_sign).has_value());

        TypeInfo bad_order = make_enum_type(base, {{"A", int_bytes(0, 4, false)}});
        bad_order.super->order = ByteOrder::Vax;
        CHECK(!supported_value_kind(bad_order).has_value());

        TypeInfo truncated = make_enum_type(base, {{"A", int_bytes(0, 4, false)}});
        truncated.super->truncated = true;
        CHECK(!supported_value_kind(truncated).has_value());

        TypeInfo non_integer = make_enum_type(make_float_type(4), {});
        CHECK(!supported_value_kind(non_integer).has_value());
    }

    // Enum member raw value decoding: LE/BE, signed extension and UInt64 precision.
    {
        TypeInfo base16 = make_int_type(2, true);
        EnumMember member;
        member.name = "NegTwo";
        member.raw_value = int_bytes(static_cast<uint64_t>(static_cast<int64_t>(-2)), 2, false);
        CHECK_TEXT(enum_member_value_text(member, base16), "-2");
        member.raw_value = int_bytes(static_cast<uint64_t>(static_cast<int64_t>(-2)), 2, true);
        base16.order = ByteOrder::Big;
        CHECK_TEXT(enum_member_value_text(member, base16), "-2");

        TypeInfo base32 = make_int_type(4, true);
        base32.order = ByteOrder::Little;
        member.raw_value = int_bytes(uint64_t{0x80000000}, 4, false);
        CHECK_TEXT(enum_member_value_text(member, base32), "-2147483648");
        base32.order = ByteOrder::Big;
        member.raw_value = int_bytes(uint64_t{0x80000000}, 4, true);
        CHECK_TEXT(enum_member_value_text(member, base32), "-2147483648");

        TypeInfo base64u = make_int_type(8, false);
        base64u.order = ByteOrder::Little;
        member.raw_value = int_bytes(std::numeric_limits<uint64_t>::max(), 8, false);
        CHECK_TEXT(enum_member_value_text(member, base64u), "18446744073709551615");
        base64u.order = ByteOrder::Big;
        member.raw_value = int_bytes(std::numeric_limits<uint64_t>::max(), 8, true);
        CHECK_TEXT(enum_member_value_text(member, base64u), "18446744073709551615");

        TypeInfo bad = make_int_type(4, true);
        bad.precision = 12;
        member.raw_value = {0x2A, 0x00, 0x00, 0x00};
        CHECK_TEXT(enum_member_value_text(member, bad), "2A 00 00 00");
    }

    // Type-aware formatting: exact mapping, non-increasing members, undefined values.
    {
        TypeInfo base = make_int_type(4, true);
        TypeInfo type = make_enum_type(
            base, {{"NinetyNine", int_bytes(99, 4, false)},
                   {"Seven", int_bytes(7, 4, false)},
                   {"NegSeven", int_bytes(static_cast<uint64_t>(-7), 4, false)}});
        DataBuffer data;
        data.kind = ValueKind::Int64;
        data.i64 = {99, 7, -7, -1, 123};
        CHECK_TEXT(format_value(type, data, 0), "NinetyNine (99)");
        CHECK_TEXT(format_value(type, data, 1), "Seven (7)");
        CHECK_TEXT(format_value(type, data, 2), "NegSeven (-7)");
        CHECK_TEXT(format_value(type, data, 3), "未定义 (-1)");
        CHECK_TEXT(format_value(type, data, 4), "未定义 (123)");
        CHECK_TEXT(format_value(type, data, 4, true), "未定义 (123)");
    }
    {
        TypeInfo base = make_int_type(8, false);
        base.order = ByteOrder::Big;
        const uint64_t max = std::numeric_limits<uint64_t>::max();
        const uint64_t above53 = (uint64_t{1} << 53) + 1;
        TypeInfo type = make_enum_type(base, {{"Max", int_bytes(max, 8, true)},
                                              {"Above53", int_bytes(above53, 8, true)}});
        DataBuffer data;
        data.kind = ValueKind::UInt64;
        data.u64 = {max, above53, max - 2};
        CHECK_TEXT(format_value(type, data, 0), "Max (18446744073709551615)");
        CHECK_TEXT(format_value(type, data, 1), "Above53 (9007199254740993)");
        CHECK_TEXT(format_value(type, data, 2), "未定义 (18446744073709551613)");
    }

    // Enum content uses the numeric range/table path but is excluded from plots/heatmaps.
    {
        TypeInfo base = make_int_type(4, true);
        TypeInfo enum_type = make_enum_type(base, {{"Normal", int_bytes(0, 4, false)},
                                                   {"Warning", int_bytes(1, 4, false)}});
        const DatasetInfo one_d = make_dataset_info(enum_type, make_simple_space({5000}));
        const auto plan = plan_dataset_content(one_d);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.presentation == ContentPresentation::NumericTable);
        CHECK(plan.range_kind == RangeViewKind::Page1D);
        CHECK(supports_range_view(one_d));
        CHECK(!supports_plot_view(one_d));
        const auto plot_plan = plan_plot_data(one_d, default_plot_state(one_d));
        CHECK(plot_plan.state == ReadState::Unsupported);
        const auto preview = plan_dataset_preview(one_d);
        CHECK(preview.pre_state == ReadState::Success);
        CHECK(preview.presentation == ContentPresentation::NumericTable);
        CHECK(preview.selection_is_partial);

        const DatasetInfo two_d = make_dataset_info(enum_type, make_simple_space({8, 10}));
        const auto matrix_plan = plan_dataset_content(two_d);
        CHECK(matrix_plan.pre_state == ReadState::Success);
        CHECK(matrix_plan.range_kind == RangeViewKind::Matrix2D);
        CHECK(supports_range_view(two_d));
        CHECK(!supports_plot_view(two_d));
        CHECK(!supports_heatmap_view(two_d));
        const auto range_window =
            plan_heatmap_window(two_d, default_range_state(two_d));
        CHECK(range_window.pre_state == ReadState::Unsupported);
        const auto heatmap_plan =
            plan_heatmap_data(two_d, default_range_state(two_d));
        CHECK(heatmap_plan.state == ReadState::Unsupported);

        // Normal integers remain plottable/heatmappable.
        const DatasetInfo int_one_d =
            make_dataset_info(make_int_type(4, true), make_simple_space({5000}));
        CHECK(supports_plot_view(int_one_d));
        const DatasetInfo int_two_d =
            make_dataset_info(make_int_type(4, true), make_simple_space({8, 10}));
        CHECK(supports_heatmap_view(int_two_d));
    }
    {
        AttributeInfo enum_attr;
        enum_attr.name = "enum_attr";
        enum_attr.type = make_enum_type(make_int_type(2, true),
                                        {{"Zero", int_bytes(0, 2, false)},
                                         {"Neg", int_bytes(static_cast<uint64_t>(-3), 2, false)}});
        enum_attr.space = make_scalar_space();
        const auto preview = plan_attribute_content(enum_attr, false);
        CHECK(preview.pre_state == ReadState::Success);
        CHECK(preview.presentation == ContentPresentation::Scalar);
        CHECK(preview.requires_explicit);
        const auto detail = plan_attribute_content(enum_attr, true);
        CHECK(detail.pre_state == ReadState::Success);
        CHECK(detail.presentation == ContentPresentation::Scalar);

        enum_attr.space = make_simple_space({2049});
        CHECK(plan_attribute_content(enum_attr, false).pre_state == ReadState::NeedsExplicit);
        CHECK(plan_attribute_content(enum_attr, true).pre_state == ReadState::OverBudget);
    }
}

void test_enums_file() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    File file = open_sample("enums.h5");

    auto describe_dataset = [&](const std::string &path) -> DatasetInfo {
        auto desc = file.describe(path);
        CHECK_MSG(desc.ok(), path + ": " + desc.error());
        if (!desc.ok() || !desc.value().dataset) return {};
        return *desc.value().dataset;
    };
    auto format_at = [](const TypeInfo &type, const DataRead &read, size_t index) {
        return format_value(type, read.data, index);
    };
    auto find_attr = [](const AttributeList &list, const std::string &name)
        -> const AttributeInfo * {
        for (const auto &attr : list.attributes) {
            if (attr.name == name) return &attr;
        }
        return nullptr;
    };

    // Scalar datasets for every supported base integer width/sign; includes LE/BE,
    // boundary values, negatives, >2^53 Int64 and large UInt64.
    {
        const DataRead r = read_dataset(file, "/scalar_i8", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::Int64);
        if (!r.data.i64.empty()) CHECK_I64(r.data.i64[0], -128);
        const auto info = describe_dataset("/scalar_i8");
        CHECK(info.type.type_class == TypeClass::Enum);
        CHECK(info.type.super && info.type.super->size == 1 &&
              info.type.super->sign == IntSign::Signed &&
              info.type.super->order == ByteOrder::Little);
        CHECK_TEXT(format_at(info.type, r, 0), "Min (-128)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_u8", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::UInt64);
        if (!r.data.u64.empty()) CHECK_U64(r.data.u64[0], 255);
        const auto info = describe_dataset("/scalar_u8");
        CHECK_TEXT(format_at(info.type, r, 0), "Max (255)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_i16_be", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::Int64);
        if (!r.data.i64.empty()) CHECK_I64(r.data.i64[0], -32768);
        const auto info = describe_dataset("/scalar_i16_be");
        CHECK(info.type.super && info.type.super->size == 2 &&
              info.type.super->order == ByteOrder::Big);
        CHECK_TEXT(format_at(info.type, r, 0), "Min (-32768)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_u16", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::UInt64);
        if (!r.data.u64.empty()) CHECK_U64(r.data.u64[0], 65535);
        const auto info = describe_dataset("/scalar_u16");
        CHECK_TEXT(format_at(info.type, r, 0), "Max (65535)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_i32_be", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::Int64);
        if (!r.data.i64.empty()) CHECK_I64(r.data.i64[0], -2147483648LL);
        const auto info = describe_dataset("/scalar_i32_be");
        CHECK(info.type.super && info.type.super->size == 4 &&
              info.type.super->order == ByteOrder::Big &&
              info.type.super->sign == IntSign::Signed);
        CHECK_TEXT(format_at(info.type, r, 0), "Min (-2147483648)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_u32", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::UInt64);
        if (!r.data.u64.empty()) CHECK_U64(r.data.u64[0], 4294967295ULL);
        const auto info = describe_dataset("/scalar_u32");
        CHECK_TEXT(format_at(info.type, r, 0), "Max (4294967295)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_i64", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::Int64);
        if (!r.data.i64.empty()) CHECK_I64(r.data.i64[0], -9007199254740993LL);
        const auto info = describe_dataset("/scalar_i64");
        CHECK_TEXT(format_at(info.type, r, 0), "Neg (-9007199254740993)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_u64_le", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::UInt64);
        if (!r.data.u64.empty()) CHECK_U64(r.data.u64[0], 18446744073709551615ULL);
        const auto info = describe_dataset("/scalar_u64_le");
        CHECK(info.type.super && info.type.super->order == ByteOrder::Little &&
              info.type.super->sign == IntSign::Unsigned);
        CHECK_TEXT(format_at(info.type, r, 0), "Max (18446744073709551615)");
    }
    {
        const DataRead r = read_dataset(file, "/scalar_u64_be", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::UInt64);
        if (!r.data.u64.empty()) CHECK_U64(r.data.u64[0], 18446744073709551614ULL);
        const auto info = describe_dataset("/scalar_u64_be");
        CHECK(info.type.super && info.type.super->order == ByteOrder::Big);
        CHECK_TEXT(format_at(info.type, r, 0), "Big (18446744073709551614)");
    }
    {
        const DataRead r = read_dataset(file, "/status_scalar_critical", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        const auto info = describe_dataset("/status_scalar_critical");
        CHECK_TEXT(format_at(info.type, r, 0), "Critical (2)");
        const DataRead u = read_dataset(file, "/status_scalar_undefined", {}, ReadLimits{});
        CHECK(u.state == ReadState::Success);
        if (!u.data.i64.empty()) CHECK_I64(u.data.i64[0], 7);
        CHECK_TEXT(format_at(info.type, u, 0), "未定义 (7)");
    }
    {
        auto desc = file.describe("/named_enum_dataset");
        CHECK(desc.ok() && desc.value().dataset);
        const DataRead r = read_dataset(file, "/named_enum_dataset", {}, ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK_TEXT(format_at(desc.value().dataset->type, r, 0), "Warning (1)");
    }

    // Mapping cases: continuous, non-contiguous / non-increasing, negative, undefined.
    {
        const auto info = describe_dataset("/status_i32");
        const DataRead r = read_dataset(file, "/status_i32", full_selection(info.space),
                                        ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::Int64);
        const std::vector<int64_t> expected = {0, 1, 2, 0, 2, 7, -1};
        CHECK(r.data.i64 == expected);
        CHECK_TEXT(format_at(info.type, r, 0), "Normal (0)");
        CHECK_TEXT(format_at(info.type, r, 1), "Warning (1)");
        CHECK_TEXT(format_at(info.type, r, 2), "Critical (2)");
        CHECK_TEXT(format_at(info.type, r, 5), "未定义 (7)");
        CHECK_TEXT(format_at(info.type, r, 6), "未定义 (-1)");
        const auto plan = plan_dataset_content(info);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::Page1D);
        CHECK(!plan.selection_is_partial);
    }
    {
        const auto info = describe_dataset("/unordered_i64");
        CHECK_U64(info.type.enum_members.size(), 6);
        CHECK_TEXT(info.type.enum_members[0].name, "NinetyNine");
        CHECK_TEXT(info.type.enum_members[1].name, "NegHuge");
        CHECK_TEXT(info.type.enum_members[2].name, "NegSeven");
        CHECK_TEXT(info.type.enum_members[3].name, "Zero");
        CHECK_TEXT(info.type.enum_members[4].name, "Fifty");
        CHECK_TEXT(info.type.enum_members[5].name, "Seven");
        CHECK_TEXT(enum_member_value_text(info.type.enum_members[1], *info.type.super),
                   "-9007199254740993");
        const DataRead r = read_dataset(file, "/unordered_i64", full_selection(info.space),
                                        ReadLimits{});
        CHECK(r.state == ReadState::Success);
        const std::vector<int64_t> expected = {
            99, -7, 0, 50, 7, 42, -9007199254740993LL, -5000000000LL};
        CHECK(r.data.i64 == expected);
        CHECK_TEXT(format_at(info.type, r, 0), "NinetyNine (99)");
        CHECK_TEXT(format_at(info.type, r, 1), "NegSeven (-7)");
        CHECK_TEXT(format_at(info.type, r, 2), "Zero (0)");
        CHECK_TEXT(format_at(info.type, r, 3), "Fifty (50)");
        CHECK_TEXT(format_at(info.type, r, 4), "Seven (7)");
        CHECK_TEXT(format_at(info.type, r, 5), "未定义 (42)");
        CHECK_TEXT(format_at(info.type, r, 6), "NegHuge (-9007199254740993)");
        CHECK_TEXT(format_at(info.type, r, 7), "未定义 (-5000000000)");
    }
    for (const char *path : {"/u64_big_le", "/u64_big_be"}) {
        const bool big = std::string(path).find("_be") != std::string::npos;
        const auto info = describe_dataset(path);
        CHECK(info.type.super && info.type.super->size == 8 &&
              info.type.super->sign == IntSign::Unsigned);
        CHECK(info.type.super->order == (big ? ByteOrder::Big : ByteOrder::Little));
        const DataRead r = read_dataset(file, path, full_selection(info.space), ReadLimits{});
        CHECK(r.state == ReadState::Success);
        CHECK(r.data.kind == ValueKind::UInt64);
        const std::vector<uint64_t> expected = {
            0ULL,
            9007199254740993ULL,
            9223372036854775808ULL,
            18446744073709551615ULL,
            18446744073709551614ULL,
            18446744073709551613ULL,
            123456789ULL,
            1ULL};
        CHECK(r.data.u64 == expected);
        CHECK_TEXT(format_at(info.type, r, 0), "Zero (0)");
        CHECK_TEXT(format_at(info.type, r, 1), "Above53 (9007199254740993)");
        CHECK_TEXT(format_at(info.type, r, 2), "One63 (9223372036854775808)");
        CHECK_TEXT(format_at(info.type, r, 3), "Max (18446744073709551615)");
        CHECK_TEXT(format_at(info.type, r, 4), "Big (18446744073709551614)");
        CHECK_TEXT(format_at(info.type, r, 5), "未定义 (18446744073709551613)");
        CHECK_TEXT(format_at(info.type, r, 6), "未定义 (123456789)");
        CHECK_TEXT(format_at(info.type, r, 7), "未定义 (1)");
        // Member raw bytes follow the file byte order of the base integer.
        for (const auto &member : info.type.enum_members) {
            if (member.name == "Above53") {
                CHECK_U64(member.raw_value.size(), 8);
                CHECK(static_cast<int>(member.raw_value[0]) == (big ? 0x00 : 0x01));
                CHECK(static_cast<int>(member.raw_value[7]) == (big ? 0x01 : 0x00));
            }
        }
    }
    {
        const auto info = describe_dataset("/be_i64_array");
        CHECK(info.type.super && info.type.super->order == ByteOrder::Big &&
              info.type.super->sign == IntSign::Signed);
        const DataRead r = read_dataset(file, "/be_i64_array", full_selection(info.space),
                                        ReadLimits{});
        CHECK(r.state == ReadState::Success);
        const std::vector<int64_t> expected = {
            -9007199254740993LL,
            std::numeric_limits<int64_t>::min(),
            std::numeric_limits<int64_t>::max(),
            0,
            -1234567890123456789LL};
        CHECK(r.data.i64 == expected);
        CHECK_TEXT(format_at(info.type, r, 0), "Neg (-9007199254740993)");
        CHECK_TEXT(format_at(info.type, r, 1), "Min (-9223372036854775808)");
        CHECK_TEXT(format_at(info.type, r, 2), "Max (9223372036854775807)");
        CHECK_TEXT(format_at(info.type, r, 3), "Zero (0)");
        CHECK_TEXT(format_at(info.type, r, 4), "未定义 (-1234567890123456789)");
    }

    // 1D pagination, local range, byte budget based on base integer size and previews.
    {
        const auto info = describe_dataset("/paged_enum_i32");
        const auto plan = plan_dataset_content(info);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::Page1D);
        CHECK(plan.selection.count.size() == 1 && plan.selection.count[0] == 1000);
        CHECK(plan.selection_is_partial);
        const DataRead first = read_dataset(file, "/paged_enum_i32",
                                            plan.selection, plan.limits);
        CHECK(first.state == ReadState::Success);
        CHECK_U64(first.data.i64.size(), 1000);
        CHECK_I64(first.data.i64[0], 0);
        CHECK_I64(first.data.i64[1], 1);
        CHECK_I64(first.data.i64[2], 2);
        CHECK_I64(first.data.i64[3], 5);
        CHECK_I64(first.data.i64[4], -1);
        CHECK_TEXT(format_at(info.type, first, 0), "Normal (0)");
        CHECK_TEXT(format_at(info.type, first, 3), "未定义 (5)");
        CHECK_TEXT(format_at(info.type, first, 4), "未定义 (-1)");

        ReadLimits byte_limits;
        byte_limits.max_elements = 10;
        byte_limits.max_bytes = 40; // 10 elements * 4-byte Int32 base
        const DataRead exact_bytes = read_dataset(
            file, "/paged_enum_i32", {{1500}, {10}}, byte_limits);
        CHECK(exact_bytes.state == ReadState::Success);
        CHECK_U64(exact_bytes.data.i64.size(), 10);
        CHECK_I64(exact_bytes.data.i64[0], 0);
        byte_limits.max_bytes = 39;
        const DataRead over_bytes = read_dataset(
            file, "/paged_enum_i32", {{1500}, {10}}, byte_limits);
        CHECK(over_bytes.state == ReadState::OverBudget);
        byte_limits.max_bytes = 40;
        byte_limits.max_elements = 9;
        const DataRead over_elements = read_dataset(
            file, "/paged_enum_i32", {{1500}, {10}}, byte_limits);
        CHECK(over_elements.state == ReadState::OverBudget);
    }

    // 2D matrix window / display-index mapping.
    {
        const auto info = describe_dataset("/matrix_enum_i16");
        const auto default_plan = plan_dataset_content(info);
        CHECK(default_plan.pre_state == ReadState::Success);
        CHECK(default_plan.range_kind == RangeViewKind::Matrix2D);
        CHECK(!default_plan.selection_is_partial);
        RangeViewState request = default_range_state(info);
        request.kind = RangeViewKind::Matrix2D;
        request.row_start = 2;
        request.row_count = 3;
        request.col_start = 3;
        request.col_count = 4;
        const auto local_plan = plan_dataset_range(info, request);
        CHECK(local_plan.pre_state == ReadState::Success);
        CHECK(local_plan.selection.start.size() == 2 &&
              local_plan.selection.start[0] == 2 && local_plan.selection.start[1] == 3);
        CHECK(local_plan.selection.count.size() == 2 &&
              local_plan.selection.count[0] == 3 && local_plan.selection.count[1] == 4);
        CHECK(local_plan.selection_is_partial);
        const DataRead r = read_dataset(file, "/matrix_enum_i16", local_plan.selection,
                                        local_plan.limits);
        CHECK(r.state == ReadState::Success);
        CHECK_U64(r.data.i64.size(), 12);
        CHECK_I64(r.data.i64[0], 0);
        CHECK_I64(r.data.i64[1], 10);
        CHECK_I64(r.data.i64[2], -3);
        CHECK_I64(r.data.i64[3], 50);
        CHECK_TEXT(format_at(info.type, r, 0), "Zero (0)");
        CHECK_TEXT(format_at(info.type, r, 1), "Ten (10)");
        CHECK_TEXT(format_at(info.type, r, 2), "Neg (-3)");
        CHECK_TEXT(format_at(info.type, r, 3), "Fifty (50)");
        const uint64_t display_idx = range_display_index(local_plan, 1, 2);
        CHECK_U64(display_idx, 6);
        CHECK_I64(r.data.i64[static_cast<size_t>(display_idx)], 50);
        CHECK_TEXT(format_at(info.type, r, static_cast<size_t>(display_idx)),
                   "Fifty (50)");
    }

    // 3D / 4D slicing and axis/fixed-index changes.
    {
        const auto info = describe_dataset("/cube_enum_u8");
        const auto plan = plan_dataset_content(info);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::SliceND);
        CHECK(plan.window.is_slice);
        CHECK(plan.window.x_axis == 2 && plan.window.y_axis == 1);
        CHECK(plan.selection.start.size() == 3 &&
              plan.selection.count.size() == 3 &&
              plan.selection.count[0] == 1 && plan.selection.count[1] == 4 &&
              plan.selection.count[2] == 5);
        const DataRead r = read_dataset(file, "/cube_enum_u8", plan.selection, plan.limits);
        CHECK(r.state == ReadState::Success);
        CHECK_U64(r.data.u64.size(), 20);
        const uint64_t idx = range_display_index(plan, 1, 2);
        CHECK_U64(idx, 7);
        CHECK_U64(r.data.u64[static_cast<size_t>(idx)], 200);
        CHECK_TEXT(format_at(info.type, r, static_cast<size_t>(idx)), "Big (200)");

        RangeViewState state = default_range_state(info);
        std::string error;
        CHECK(update_slice_axes(state, info.space, 0, 2, error));
        CHECK(error.empty());
        CHECK(state.x_axis == 0 && state.y_axis == 2);
        CHECK(state.fixed.size() == 3);
        state.fixed[1] = 2;
        const auto switched = plan_dataset_range(info, state);
        CHECK(switched.pre_state == ReadState::Success);
        CHECK(switched.selection.start.size() == 3 &&
              switched.selection.start[0] == 0 && switched.selection.start[1] == 2 &&
              switched.selection.start[2] == 0);
        CHECK(switched.selection.count.size() == 3 &&
              switched.selection.count[0] == 3 && switched.selection.count[1] == 1 &&
              switched.selection.count[2] == 5);
        const DataRead sr = read_dataset(file, "/cube_enum_u8", switched.selection,
                                         switched.limits);
        CHECK(sr.state == ReadState::Success);
        const uint64_t sidx = range_display_index(switched, 1, 2);
        CHECK_U64(sidx, 11);
        CHECK_U64(sr.data.u64[static_cast<size_t>(sidx)], 255);
        CHECK_TEXT(format_at(info.type, sr, static_cast<size_t>(sidx)), "未定义 (255)");
    }
    {
        const auto info = describe_dataset("/hyper_enum_i32");
        const auto plan = plan_dataset_content(info);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::SliceND);
        CHECK(plan.window.rank == 4 && plan.window.x_axis == 3 &&
              plan.window.y_axis == 2);
        CHECK(plan.selection.start.size() == 4 &&
              plan.selection.count.size() == 4 &&
              plan.selection.count[0] == 1 && plan.selection.count[1] == 1 &&
              plan.selection.count[2] == 4 && plan.selection.count[3] == 5);
        const DataRead r = read_dataset(file, "/hyper_enum_i32", plan.selection,
                                        plan.limits);
        CHECK(r.state == ReadState::Success);
        const uint64_t idx = range_display_index(plan, 1, 2);
        CHECK_U64(idx, 7);
        CHECK_I64(r.data.i64[static_cast<size_t>(idx)], 99);
        CHECK_TEXT(format_at(info.type, r, static_cast<size_t>(idx)), "未定义 (99)");
    }

    // Group / Group root / Dataset / Named Datatype Enum attributes.
    auto attrs_root = file.list_attributes("/");
    CHECK(attrs_root.ok());
    if (attrs_root.ok()) {
        CHECK_U64(attrs_root.value().attributes.size(), 3);
        const AttributeInfo *scalar = find_attr(attrs_root.value(), "group_enum_scalar");
        const AttributeInfo *array = find_attr(attrs_root.value(), "group_enum_array");
        const AttributeInfo *large = find_attr(attrs_root.value(), "group_enum_large");
        CHECK(scalar && array && large);
        if (scalar) {
            CHECK(scalar->type.type_class == TypeClass::Enum);
            CHECK(scalar->type.super && scalar->type.super->sign == IntSign::Signed);
            const auto plan_preview = plan_attribute_content(*scalar, false);
            CHECK(plan_preview.pre_state == ReadState::Success);
            CHECK(plan_preview.presentation == ContentPresentation::Scalar);
            CHECK(plan_preview.requires_explicit);
            const auto plan_detail = plan_attribute_content(*scalar, true);
            CHECK(plan_detail.pre_state == ReadState::Success);
            CHECK(plan_detail.presentation == ContentPresentation::Scalar);
            auto r = file.read_attribute("/", "group_enum_scalar", ReadLimits{});
            CHECK(r.ok() && r.value().state == ReadState::Success);
            if (r.ok()) {
                CHECK(r.value().data.kind == ValueKind::Int64);
                CHECK_TEXT(format_at(scalar->type, r.value(), 0), "Warning (1)");
            }
        }
        if (array) {
            CHECK(array->type.super && array->type.super->order == ByteOrder::Big);
            auto r = file.read_attribute("/", "group_enum_array", ReadLimits{});
            CHECK(r.ok() && r.value().state == ReadState::Success);
            CHECK(r.ok() && r.value().data.kind == ValueKind::Int64);
            if (r.ok()) {
                const std::vector<int64_t> expected = {0, 2, 10, 7, -3};
                CHECK(r.value().data.i64 == expected);
                CHECK_TEXT(format_at(array->type, r.value(), 0), "Zero (0)");
                CHECK_TEXT(format_at(array->type, r.value(), 1), "Critical (2)");
                CHECK_TEXT(format_at(array->type, r.value(), 2), "Ten (10)");
                CHECK_TEXT(format_at(array->type, r.value(), 3), "未定义 (7)");
                CHECK_TEXT(format_at(array->type, r.value(), 4), "Neg (-3)");
            }
        }
        if (large) {
            const auto preview = plan_attribute_content(*large, false);
            CHECK(preview.pre_state == ReadState::NeedsExplicit);
            CHECK(!preview.read_allowed);
            const auto detail = plan_attribute_content(*large, true);
            CHECK(detail.pre_state == ReadState::OverBudget);
            CHECK(!detail.read_allowed);
            auto r_default = file.read_attribute("/", "group_enum_large", ReadLimits{});
            CHECK(r_default.ok() && r_default.value().state == ReadState::OverBudget);
            ReadLimits bytes_limited;
            bytes_limited.max_elements = 2049;
            bytes_limited.max_bytes = 2048;
            auto r_bytes = file.read_attribute("/", "group_enum_large", bytes_limited);
            CHECK(r_bytes.ok() && r_bytes.value().state == ReadState::OverBudget);
            ReadLimits ok_limits;
            ok_limits.max_elements = 2049;
            ok_limits.max_bytes = 2049;
            auto r_ok = file.read_attribute("/", "group_enum_large", ok_limits);
            CHECK(r_ok.ok() && r_ok.value().state == ReadState::Success);
            if (r_ok.ok()) {
                CHECK_U64(r_ok.value().data.u64.size(), 2049);
                CHECK_U64(r_ok.value().data.u64[0], 0);
                CHECK_U64(r_ok.value().data.u64[1], 1);
                CHECK_U64(r_ok.value().data.u64[2], 2);
                CHECK_TEXT(format_at(large->type, r_ok.value(), 2), "未定义 (2)");
            }
        }
    }
    {
        auto attrs = file.list_attributes("/group_attrs");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            CHECK_U64(attrs.value().attributes.size(), 3);
            CHECK(attrs.value().owner_kind == ObjectKind::Group);
            const AttributeInfo *scalar = find_attr(attrs.value(), "ga_enum_scalar");
            const AttributeInfo *array = find_attr(attrs.value(), "ga_enum_array");
            const AttributeInfo *unsupported =
                find_attr(attrs.value(), "unsupported_enum_attr");
            CHECK(scalar && array && unsupported);
            if (scalar) {
                CHECK(scalar->type.super && scalar->type.super->size == 4 &&
                      scalar->type.super->sign == IntSign::Unsigned &&
                      scalar->type.super->order == ByteOrder::Big);
                auto r = file.read_attribute("/group_attrs", "ga_enum_scalar", ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK(r.value().data.kind == ValueKind::UInt64);
                    CHECK_TEXT(format_at(scalar->type, r.value(), 0), "Max (4294967295)");
                }
            }
            if (array) {
                auto r = file.read_attribute("/group_attrs", "ga_enum_array", ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    const std::vector<int64_t> expected = {-9007199254740993LL, 0, 7, -1};
                    CHECK(r.value().data.i64 == expected);
                    CHECK_TEXT(format_at(array->type, r.value(), 0),
                               "Neg (-9007199254740993)");
                    CHECK_TEXT(format_at(array->type, r.value(), 1), "Zero (0)");
                    CHECK_TEXT(format_at(array->type, r.value(), 2), "未定义 (7)");
                    CHECK_TEXT(format_at(array->type, r.value(), 3), "未定义 (-1)");
                }
            }
            if (unsupported) {
                CHECK(unsupported->type.type_class == TypeClass::Enum);
                CHECK(unsupported->type.super &&
                      unsupported->type.super->precision == 12);
                CHECK_U64(unsupported->type.enum_members.size(), 2);
                CHECK(!supported_value_kind(unsupported->type).has_value());
                const auto plan = plan_attribute_content(*unsupported, true);
                CHECK(plan.pre_state == ReadState::Unsupported);
                CHECK(plan.presentation == ContentPresentation::Property);
                auto r = file.read_attribute("/group_attrs", "unsupported_enum_attr",
                                             ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
            }
        }
    }
    {
        auto attrs = file.list_attributes("/annotated_enum_ds");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            CHECK(attrs.value().owner_kind == ObjectKind::Dataset);
            const AttributeInfo *scalar = find_attr(attrs.value(), "ds_enum_scalar");
            const AttributeInfo *array = find_attr(attrs.value(), "ds_enum_array");
            CHECK(scalar && array);
            const auto ds_info = describe_dataset("/annotated_enum_ds");
            const DataRead dsr = read_dataset(file, "/annotated_enum_ds", {}, ReadLimits{});
            CHECK(dsr.state == ReadState::Success);
            CHECK_TEXT(format_at(ds_info.type, dsr, 0), "Critical (2)");
            if (scalar) {
                auto r = file.read_attribute("/annotated_enum_ds", "ds_enum_scalar",
                                             ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK_TEXT(format_at(scalar->type, r.value(), 0), "Warning (1)");
            }
            if (array) {
                const auto plan_preview = plan_attribute_content(*array, false);
                CHECK(plan_preview.pre_state == ReadState::Success);
                CHECK(plan_preview.presentation == ContentPresentation::NumericTable);
                auto r = file.read_attribute("/annotated_enum_ds", "ds_enum_array",
                                             ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    const std::vector<int64_t> expected = {0, 10, -3, 7};
                    CHECK(r.value().data.i64 == expected);
                    CHECK_TEXT(format_at(array->type, r.value(), 0), "Zero (0)");
                    CHECK_TEXT(format_at(array->type, r.value(), 1), "Ten (10)");
                    CHECK_TEXT(format_at(array->type, r.value(), 2), "Neg (-3)");
                    CHECK_TEXT(format_at(array->type, r.value(), 3), "未定义 (7)");
                }
            }
        }
    }
    {
        auto desc = file.describe("/named_enum_i32");
        CHECK(desc.ok());
        if (desc.ok()) {
            CHECK(desc.value().kind == ObjectKind::NamedDatatype);
            CHECK(desc.value().named_type &&
                  desc.value().named_type->type_class == TypeClass::Enum);
        }
        auto attrs = file.list_attributes("/named_enum_i32");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            CHECK(attrs.value().owner_kind == ObjectKind::NamedDatatype);
            const AttributeInfo *scalar = find_attr(attrs.value(), "nt_enum_scalar");
            const AttributeInfo *array = find_attr(attrs.value(), "nt_enum_array");
            CHECK(scalar && array);
            if (scalar) {
                auto r = file.read_attribute("/named_enum_i32", "nt_enum_scalar",
                                             ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK_TEXT(format_at(scalar->type, r.value(), 0), "Neg (-7)");
            }
            if (array) {
                auto r = file.read_attribute("/named_enum_i32", "nt_enum_array",
                                             ReadLimits{});
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    const std::vector<int64_t> expected = {0, 1, 2, 7};
                    CHECK(r.value().data.i64 == expected);
                    CHECK_TEXT(format_at(array->type, r.value(), 0), "Normal (0)");
                    CHECK_TEXT(format_at(array->type, r.value(), 1), "Warning (1)");
                    CHECK_TEXT(format_at(array->type, r.value(), 2), "Critical (2)");
                    CHECK_TEXT(format_at(array->type, r.value(), 3), "未定义 (7)");
                }
            }
        }
    }

    // Unsupported non-standard integer Enum bases keep metadata but reject content reads.
    for (const char *path : {"/unsupported_width_enum", "/unsupported_precision_enum",
                             "/unsupported_offset_enum"}) {
        const auto info = describe_dataset(path);
        CHECK(info.type.type_class == TypeClass::Enum);
        CHECK(info.type.super && info.type.super->type_class == TypeClass::Integer);
        CHECK(!info.type.enum_members.empty());
        CHECK(!supported_value_kind(info.type).has_value());
        const auto plan = plan_dataset_content(info);
        CHECK(plan.pre_state == ReadState::Unsupported);
        CHECK(plan.presentation == ContentPresentation::Property);
        const auto preview = plan_dataset_preview(info);
        CHECK(preview.pre_state == ReadState::Unsupported);
        const DataRead r = read_dataset(file, path, {}, ReadLimits{});
        CHECK(r.state == ReadState::Unsupported);
        CHECK(!r.message.empty());
    }
    {
        const auto width = describe_dataset("/unsupported_width_enum");
        CHECK(width.type.super && width.type.super->size == 3 &&
              width.type.super->precision == 24 &&
              width.type.enum_members.size() == 2);
        const auto precision = describe_dataset("/unsupported_precision_enum");
        CHECK(precision.type.super && precision.type.super->size == 4 &&
              precision.type.super->precision == 12 &&
              precision.type.enum_members.size() == 2);
        const auto offset = describe_dataset("/unsupported_offset_enum");
        CHECK(offset.type.super && offset.type.super->bit_offset == 4 &&
              offset.type.super->precision == 8 &&
              offset.type.enum_members.size() == 1);
    }

    // Session-level previews / attributes / mode restrictions / copy semantics.
    {
        auto opened = FileSession::open(sample_path("enums.h5"));
        CHECK(opened.ok());
        if (opened.ok()) {
            auto session = opened.take();
            std::string error;

            // Dataset list previews: scalar, undefined, truncated array with copy.
            auto listing = session->current_listing();
            CHECK(listing != nullptr);
            if (listing) {
                const ObjectEntry *scalar = find_entry(*listing, "status_scalar_critical");
                const ObjectEntry *undef = find_entry(*listing, "status_scalar_undefined");
                const ObjectEntry *paged = find_entry(*listing, "paged_enum_i32");
                CHECK(scalar && undef && paged);
                if (scalar) {
                    const ObjectPreview p = session->preview_for_entry(*scalar, true);
                    CHECK(p.kind == PreviewKind::Scalar);
                    CHECK_TEXT(p.text, "Critical (2)");
                    CHECK_TEXT(p.full_value, "Critical (2)");
                    CHECK(p.has_full_value);
                    CHECK(!p.truncated);
                }
                if (undef) {
                    const ObjectPreview p = session->preview_for_entry(*undef, true);
                    CHECK(p.kind == PreviewKind::Scalar);
                    CHECK_TEXT(p.text, "未定义 (7)");
                    CHECK(p.has_full_value && p.full_value == p.text);
                }
                if (paged) {
                    const ObjectPreview p = session->preview_for_entry(*paged, true);
                    CHECK(p.kind == PreviewKind::NumericArray);
                    CHECK(p.truncated);
                    CHECK(!p.has_full_value);
                    CHECK(p.has_value_for_copy);
                    CHECK(p.text.find("Normal (0)") != std::string::npos);
                    CHECK(p.text.find("…") != std::string::npos);
                    CHECK(p.detail.find("仅显示前 8 个元素") != std::string::npos);
                }
            }

            // Full-selection array preview preserves full value for copy.
            {
                const auto info = describe_dataset("/status_i32");
                const DataRead r = read_dataset(file, "/status_i32",
                                                full_selection(info.space), ReadLimits{});
                const ObjectPreview p = make_value_preview(info.type, info.space, r);
                CHECK(p.kind == PreviewKind::NumericArray);
                CHECK(!p.truncated);
                CHECK(p.has_full_value);
                CHECK_TEXT(p.full_value,
                           "Normal (0), Warning (1), Critical (2), Normal (0), "
                           "Critical (2), 未定义 (7), 未定义 (-1)");
            }

            // 1D paging via session, including local range and cache behavior.
            CHECK(session->navigate_to_path("/paged_enum_i32", error));
            {
                DatasetViewState &view = *session->dataset_view();
                CHECK(view.range.kind == RangeViewKind::Page1D);
                CHECK(view.read_attempted && view.read.state == ReadState::Success);
                CHECK_U64(view.read.data.i64.size(), 1000);
                CHECK(view.plan.selection_is_partial);
                RangeViewState requested = view.range;
                requested.start = 1500;
                CHECK(session->set_dataset_range(requested, error));
                CHECK_U64(view.read.data.i64.size(), 1000);
                CHECK_I64(view.read.data.i64[0], 0);
                CHECK_I64(view.read.data.i64[4], -1);
                requested.start = 2000;
                CHECK(session->set_dataset_range(requested, error));
                CHECK_U64(view.read.data.i64.size(), 501);
                CHECK_I64(view.read.data.i64[500], 0);
                // Enum table view works, but curve/heatmap modes are rejected.
                CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
                CHECK(!error.empty());
                CHECK(!session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
                CHECK(view.view_mode == DatasetViewMode::Table);
            }

            // 2D Enum matrix rejects heatmap/curve view modes.
            CHECK(session->navigate_to_path("/matrix_enum_i16", error));
            {
                DatasetViewState &view = *session->dataset_view();
                CHECK(!supports_plot_view(*view.info));
                CHECK(!supports_heatmap_view(*view.info));
                const auto plot_plan = plan_plot_data(*view.info, view.plot_state);
                CHECK(plot_plan.state == ReadState::Unsupported);
                const auto heat_plan = plan_heatmap_data(*view.info, view.range);
                CHECK(heat_plan.state == ReadState::Unsupported);
                CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
                CHECK(!session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
                CHECK(view.view_mode == DatasetViewMode::Table);
                // Normal local window still works through the table range view.
                RangeViewState requested = view.range;
                requested.row_start = 2;
                requested.row_count = 3;
                requested.col_start = 3;
                requested.col_count = 4;
                CHECK(session->set_dataset_range(requested, error));
                CHECK_U64(view.read.data.i64.size(), 12);
                CHECK_I64(view.read.data.i64[0], 0);
            }

            // Dataset scalar preview and attributes via session.
            CHECK(session->navigate_to_path("/annotated_enum_ds", error));
            {
                const ObjectPreview p = session->preview_for_location(true);
                CHECK(p.kind == PreviewKind::Scalar);
                CHECK_TEXT(p.text, "Critical (2)");
                CHECK(p.has_full_value);
                const auto &attrs = session->ensure_attributes("/annotated_enum_ds");
                CHECK(attrs.loaded && !attrs.failed);
                const AttributeInfo *scalar = find_attr(attrs.list, "ds_enum_scalar");
                const AttributeInfo *array = find_attr(attrs.list, "ds_enum_array");
                CHECK(scalar && array);
                if (scalar) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/annotated_enum_ds", *scalar, true);
                    CHECK(ap.kind == PreviewKind::Scalar);
                    CHECK_TEXT(ap.text, "Warning (1)");
                    CHECK(ap.has_full_value);
                }
                if (array) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/annotated_enum_ds", *array, true);
                    CHECK(ap.kind == PreviewKind::NumericArray);
                    CHECK(ap.has_full_value);
                    CHECK_TEXT(ap.full_value,
                               "Zero (0), Ten (10), Neg (-3), 未定义 (7)");
                }
            }

            // Group attributes: auto preview, explicit read, budget rejection.
            CHECK(session->navigate_to_path("/group_attrs", error));
            {
                const auto &attrs = session->ensure_attributes("/group_attrs");
                CHECK(attrs.loaded && !attrs.failed);
                const AttributeInfo *scalar = find_attr(attrs.list, "ga_enum_scalar");
                const AttributeInfo *array = find_attr(attrs.list, "ga_enum_array");
                const AttributeInfo *unsupported =
                    find_attr(attrs.list, "unsupported_enum_attr");
                CHECK(scalar && array && unsupported);
                if (scalar) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/group_attrs", *scalar, true);
                    CHECK(ap.kind == PreviewKind::Scalar);
                    CHECK_TEXT(ap.text, "Max (4294967295)");
                    CHECK(ap.has_full_value);
                    const auto plan = plan_attribute_content(*scalar, true);
                    CHECK(plan.read_allowed && plan.pre_state == ReadState::Success);
                    const auto &cached = session->read_attribute_cached(
                        "/group_attrs", scalar->name, plan.limits);
                    CHECK(cached.result_ok && cached.read.state == ReadState::Success);
                    if (cached.result_ok) {
                        CHECK_TEXT(format_at(scalar->type, cached.read, 0),
                                   "Max (4294967295)");
                    }
                }
                if (array) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/group_attrs", *array, true);
                    CHECK(ap.kind == PreviewKind::NumericArray);
                    CHECK(ap.has_full_value);
                    CHECK(ap.full_value.find("Neg (-9007199254740993)") !=
                          std::string::npos);
                    CHECK(ap.full_value.find("未定义 (7)") != std::string::npos);
                }
                if (unsupported) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/group_attrs", *unsupported, true);
                    CHECK(ap.kind == PreviewKind::Unsupported);
                    CHECK(!ap.has_value_for_copy);
                }
            }
            {
                const auto &root_attrs = session->ensure_attributes("/");
                CHECK(root_attrs.loaded && !root_attrs.failed);
                const AttributeInfo *large =
                    find_attr(root_attrs.list, "group_enum_large");
                CHECK(large != nullptr);
                if (large) {
                    const ObjectPreview ap =
                        session->attribute_preview("/", *large, true);
                    CHECK(ap.kind == PreviewKind::NeedsExplicit);
                    CHECK(!ap.has_value_for_copy);
                    const auto explicit_plan =
                        plan_attribute_content(*large, true, false, session->settings());
                    CHECK(explicit_plan.pre_state == ReadState::OverBudget);
                    CHECK(!explicit_plan.read_allowed);
                    const auto &cached = session->read_attribute_cached(
                        "/", "group_enum_large", explicit_plan.limits);
                    CHECK(cached.result_ok &&
                          cached.read.state == ReadState::OverBudget);
                    // Larger configured explicit budget allows an explicit read.
                    AppSettings bigger = session->settings();
                    bigger.resource.attr_preview_elements = 4096;
                    bigger.resource.attr_preview_bytes = 1u << 20;
                    bigger.resource.attr_explicit_elements = 4096;
                    bigger.resource.attr_explicit_bytes = 1u << 20;
                    session->apply_settings(bigger);
                    const auto granted =
                        plan_attribute_content(*large, true, false, session->settings());
                    CHECK(granted.pre_state == ReadState::Success);
                    CHECK(granted.read_allowed);
                    const auto &granted_cached = session->read_attribute_cached(
                        "/", "group_enum_large", granted.limits);
                    CHECK(granted_cached.result_ok &&
                          granted_cached.read.state == ReadState::Success);
                    if (granted_cached.result_ok) {
                        CHECK_U64(granted_cached.read.data.u64.size(), 2049);
                        CHECK_TEXT(format_at(large->type, granted_cached.read, 2),
                                   "未定义 (2)");
                    }
                    session->apply_settings(AppSettings{});
                }
            }

            // Named Datatype attributes via session.
            CHECK(session->navigate_to_path("/named_enum_i32", error));
            {
                const auto &attrs = session->ensure_attributes("/named_enum_i32");
                CHECK(attrs.loaded && !attrs.failed);
                const AttributeInfo *scalar = find_attr(attrs.list, "nt_enum_scalar");
                const AttributeInfo *array = find_attr(attrs.list, "nt_enum_array");
                CHECK(scalar && array);
                if (scalar) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/named_enum_i32", *scalar, true);
                    CHECK(ap.kind == PreviewKind::Scalar);
                    CHECK_TEXT(ap.text, "Neg (-7)");
                    CHECK(ap.has_full_value);
                }
                if (array) {
                    const ObjectPreview ap = session->attribute_preview(
                        "/named_enum_i32", *array, true);
                    CHECK(ap.kind == PreviewKind::NumericArray);
                    CHECK(ap.has_full_value);
                    CHECK_TEXT(ap.full_value,
                               "Normal (0), Warning (1), Critical (2), 未定义 (7)");
                }
            }

            // Unsupported Enum datasets keep metadata and show Unsupported previews.
            {
                auto listing_now = session->current_listing();
                CHECK(session->navigate_to_path("/", error));
                listing_now = session->current_listing();
                CHECK(listing_now != nullptr);
                if (listing_now) {
                    const ObjectEntry *entry =
                        find_entry(*listing_now, "unsupported_precision_enum");
                    CHECK(entry && entry->dataset);
                    if (entry) {
                        const ObjectPreview p = session->preview_for_entry(*entry, true);
                        CHECK(p.kind == PreviewKind::Unsupported);
                        CHECK(entry->dataset->type.super &&
                              entry->dataset->type.super->precision == 12);
                        CHECK_U64(entry->dataset->type.enum_members.size(), 2);
                    }
                }
            }
        }
    }
}

core::TypeInfo make_compound_type(size_t size,
                                  std::vector<std::pair<std::string, core::TypeInfo>> members) {
    core::TypeInfo type;
    type.type_class = core::TypeClass::Compound;
    type.size = size;
    type.size_known = true;
    size_t offset = 0;
    for (auto &item : members) {
        core::TypeMember member;
        member.name = std::move(item.first);
        member.offset = offset;
        member.type = std::make_shared<core::TypeInfo>(std::move(item.second));
        offset += member.type->size_known ? member.type->size : 0;
        type.members.push_back(std::move(member));
    }
    return type;
}

void test_compound_model() {
    using namespace h5b::core;
    using namespace h5b::viewer;

    TypeInfo nested = make_compound_type(8, {{"x", make_float_type(4)},
                                             {"y", make_float_type(4)}});
    TypeInfo array;
    array.type_class = TypeClass::Array;
    array.size = 12;
    array.size_known = true;
    array.super = std::make_shared<TypeInfo>(make_float_type(4));
    array.array_dims = {3};
    TypeInfo vlen;
    vlen.type_class = TypeClass::Vlen;
    vlen.variable_length = true;
    vlen.size = 16;
    vlen.size_known = true;
    vlen.super = std::make_shared<TypeInfo>(make_int_type(4, true));
    TypeInfo ref;
    ref.type_class = TypeClass::Reference;
    ref.size = 8;
    ref.size_known = true;
    TypeInfo opaque;
    opaque.type_class = TypeClass::Opaque;
    opaque.size = 4;
    opaque.size_known = true;
    opaque.opaque_tag_known = true;
    opaque.opaque_tag = "raw4";
    TypeInfo bitfield;
    bitfield.type_class = TypeClass::Bitfield;
    bitfield.size = 1;
    bitfield.size_known = true;
    bitfield.precision = 8;
    TypeInfo vstr = make_string_type(8, true);
    TypeInfo odd_int = make_int_type(2, true);
    odd_int.precision = 12;
    TypeInfo odd_enum = make_enum_type(odd_int, {{"Five", int_bytes(5, 2, false)}});
    const TypeInfo enum_i32 =
        make_enum_type(make_int_type(4, true),
                       {{"Normal", int_bytes(0, 4, false)},
                        {"Critical", int_bytes(2, 4, false)},
                        {"Neg", int_bytes(static_cast<uint64_t>(-7), 4, false)}});
    const TypeInfo enum_u64 =
        make_enum_type(make_int_type(8, false),
                       {{"Big", int_bytes(UINT64_MAX, 8, false)}});
    const TypeInfo str_fixed =
        make_string_type(12, false, StringCset::Utf8, StringPad::NullPad);

    TypeInfo compound = make_compound_type(
        128, {{"i32", make_int_type(4, true)},
              {"u64", make_int_type(8, false)},
              {"f32", make_float_type(4)},
              {"f64", make_float_type(8)},
              {"state", enum_i32},
              {"big", enum_u64},
              {"label", str_fixed},
              {"position", nested},
              {"accel", array},
              {"payload", vlen},
              {"reference", ref},
              {"opaque", opaque},
              {"bits", bitfield},
              {"vstr", vstr},
              {"odd_int", odd_int},
              {"odd_enum", odd_enum}});

    // Compound itself is never a regular single-value kind.
    CHECK(!supported_value_kind(compound).has_value());
    CHECK(!supported_value_kind(nested).has_value());

    CHECK(analyze_compound_member(*compound.members[0].type).readable);
    {
        const auto s = analyze_compound_member(*compound.members[0].type);
        CHECK(s.kind == ValueKind::Int64);
        CHECK_U64(s.memory_size, 4);
        CHECK_U64(s.result_size, 8);
        CHECK(!s.special_decode);
    }
    {
        const auto s = analyze_compound_member(*compound.members[1].type);
        CHECK(s.readable && s.kind == ValueKind::UInt64 && s.memory_size == 8 &&
              s.result_size == 8);
    }
    {
        const auto s = analyze_compound_member(*compound.members[2].type);
        CHECK(s.readable && s.kind == ValueKind::Float32 && s.memory_size == 4 &&
              s.result_size == 4);
    }
    {
        const auto s = analyze_compound_member(*compound.members[4].type);
        CHECK(s.readable && s.kind == ValueKind::Int64 && s.special_decode &&
              s.memory_size == 4 && s.result_size == 8);
    }
    {
        const auto s = analyze_compound_member(*compound.members[5].type);
        CHECK(s.readable && s.kind == ValueKind::UInt64 && s.special_decode &&
              s.memory_size == 8 && s.result_size == 8);
    }
    {
        const auto s = analyze_compound_member(*compound.members[6].type);
        CHECK(s.readable && s.kind == ValueKind::String && s.special_decode &&
              s.memory_size == 12 && s.result_size == 12);
    }
    auto reason_for = [&](size_t index) {
        return analyze_compound_member(*compound.members[index].type).reason;
    };
    CHECK(reason_for(7).find("嵌套 Compound") != std::string::npos);
    {
        const auto s = analyze_compound_member(*compound.members[8].type);
        CHECK(s.readable && s.is_array && s.kind == ValueKind::Float32 &&
              !s.special_decode);
        CHECK_U64(s.values_per_record, 3);
        CHECK_U64(s.memory_element_size, 4);
        CHECK_U64(s.memory_size, 12);
        CHECK_U64(s.result_size, 12);
    }
    CHECK(reason_for(9).find("Vlen") != std::string::npos);
    CHECK(reason_for(10).find("HDF5 Reference") != std::string::npos);
    CHECK(reason_for(11).find("Opaque") != std::string::npos);
    CHECK(reason_for(12).find("Bitfield") != std::string::npos);
    CHECK(reason_for(13).find("可变长度字符串") != std::string::npos);
    CHECK(reason_for(14).find("非标准整数") != std::string::npos);
    CHECK(reason_for(15).find("非标准基础类型") != std::string::npos);

    const auto defaults = compound_default_fields(compound);
    CHECK_U64(defaults.size(), 8);
    CHECK_TEXT(defaults[0], "i32");
    CHECK_TEXT(defaults[6], "label");
    CHECK_TEXT(defaults[7], "accel");
    CHECK(compound_field_is_supported(compound, "state"));
    CHECK(compound_field_is_supported(compound, "accel"));
    CHECK(!compound_field_is_supported(compound, "position"));
    CHECK(!compound_field_is_supported(compound, "unknown"));

    // Checked layout arithmetic covers record size, temporary buffer, result
    // buffers and total, including overflow paths.
    {
        CompoundMemoryLayout layout;
        CHECK(compute_compound_memory_layout({4, 8, 4}, {8, 8, 8}, 10, layout));
        CHECK_U64(layout.record_size, 16);
        CHECK_U64(layout.temporary_bytes, 160);
        CHECK_U64(layout.final_bytes, 240);
        CHECK_U64(layout.total_bytes, 400);
        CompoundMemoryLayout bad;
        CHECK(!compute_compound_memory_layout(
            {std::numeric_limits<size_t>::max(), 1}, {8, 8}, 1, bad));
        CHECK(!compute_compound_memory_layout({8}, {8}, UINT64_MAX, bad));
        CHECK(!compute_compound_memory_layout(
            {std::numeric_limits<size_t>::max() / 2},
            {std::numeric_limits<size_t>::max() / 2}, 2, bad));
    }

    // View state operations.
    CompoundViewState state = default_compound_view_state(compound);
    CHECK_U64(state.fields.size(), 8);
    CHECK_U64(state.page_size, default_settings().display.page_1d_default_elements);
    {
        CompoundViewState next = state;
        std::string error;
        CHECK(set_compound_field_selected(compound, next, "i32", false, error));
        CHECK_U64(next.fields.size(), 7);
        CHECK(std::find(next.fields.begin(), next.fields.end(), "i32") == next.fields.end());
        CHECK(set_compound_field_selected(compound, next, "i32", true, error));
        CHECK_TEXT(next.fields.back(), "i32");
        CHECK(!set_compound_field_selected(compound, next, "position", true, error));
        CHECK(error.find("嵌套 Compound") != std::string::npos);
        CHECK(!set_compound_field_selected(compound, next, "missing", true, error));
        std::string validation;
        CHECK(validate_compound_fields(compound, next.fields, validation));
        CHECK(!validate_compound_fields(compound, {"i32", "i32"}, validation));
        CHECK(validation.find("重复") != std::string::npos);
        CHECK(!validate_compound_fields(compound, {"i32", "payload"}, validation));
        CHECK(validation.find("Vlen") != std::string::npos);
        CHECK(!validate_compound_fields(compound, {"nope"}, validation));
        CHECK(validation.find("未知") != std::string::npos);
        compound_clear_fields(next);
        CHECK(next.fields.empty());
        compound_select_all(compound, next);
        CHECK_U64(next.fields.size(), 8);
        CHECK_TEXT(next.fields[0], "i32");
        compound_reset_fields(compound, next);
        CHECK_U64(next.fields.size(), 8);
        CHECK(move_compound_field(next, 1, -1));
        CHECK_TEXT(next.fields[0], "u64");
        CHECK_TEXT(next.fields[1], "i32");
        CHECK(!move_compound_field(next, 0, -1));
        CHECK(move_compound_field(next, 0, 1));
        CHECK_TEXT(next.fields[0], "i32");
    }

    // Cache key canonicalization and type signature.
    CHECK_TEXT(canonical_compound_fields({"i32", "f64"}), canonical_compound_fields({"f64", "i32"}));
    CHECK(canonical_compound_fields({"i32"}) != canonical_compound_fields({"i32", "f64"}));
    {
        const std::string sig = compound_type_signature(compound);
        CHECK(compound_type_signature(compound) == sig);
        TypeInfo changed = compound;
        changed.members[0].offset = 4;
        CHECK(compound_type_signature(changed) != sig);
        TypeInfo enum_changed = compound;
        TypeInfo changed_enum = *compound.members[4].type;
        changed_enum.enum_members[0].raw_value[0] = 9;
        enum_changed.members[4].type =
            std::make_shared<TypeInfo>(std::move(changed_enum));
        CHECK(compound_type_signature(enum_changed) != sig);
    }

    // Planning: scalar/rank1/rank2, budgets, empty selection, attributes.
    {
        DatasetInfo rank1 = make_dataset_info(compound, make_simple_space({5000}));
        CompoundViewState st = default_compound_view_state(compound);
        const auto plan = plan_compound_dataset(rank1, st);
        CHECK(plan.state == ReadState::Success);
        CHECK(plan.record_view_supported && plan.read_allowed && !plan.empty_selection);
        CHECK_U64(plan.total_records, 5000);
        CHECK_U64(plan.start, 0);
        CHECK_U64(plan.count, 1000);
        // i32(4->8) + u64(8->8) + f32(4->4) + f64(8->8) + enum(4->8)*2 + str(12->12)
        // + Array<Float32>[3](12->12)
        CHECK_U64(plan.record_size, 4 + 8 + 4 + 8 + 4 + 8 + 12 + 12);
        CHECK_U64(plan.temporary_bytes, 1000 * plan.record_size);
        CHECK_U64(plan.final_bytes, 1000 * (8 + 8 + 4 + 8 + 8 + 8 + 12 + 12));

        CompoundViewState empty = st;
        compound_clear_fields(empty);
        const auto empty_plan = plan_compound_dataset(rank1, empty);
        CHECK(empty_plan.state == ReadState::Success);
        CHECK(empty_plan.empty_selection && !empty_plan.read_allowed);
        CHECK(empty_plan.fields.empty());
        CHECK(empty_plan.note.find("未选择") != std::string::npos);

        CompoundViewState bad_range = st;
        bad_range.record_start = 9000;
        CHECK(plan_compound_dataset(rank1, bad_range).state == ReadState::InvalidRange);
        bad_range.record_start = 0;
        bad_range.page_size = 0;
        CHECK(plan_compound_dataset(rank1, bad_range).state == ReadState::InvalidRange);

        AppSettings small = default_settings();
        small.resource.max_read_elements = 100;
        CHECK(plan_compound_dataset(rank1, st, small).state == ReadState::OverBudget);
        small.resource.max_read_elements = 0;
        small.resource.max_read_bytes = plan.total_bytes - 1;
        const auto byte_over = plan_compound_dataset(rank1, st, small);
        CHECK(byte_over.state == ReadState::OverBudget);
        CHECK(byte_over.note.find("临时记录缓冲") != std::string::npos);
        small.resource.max_read_bytes = plan.total_bytes;
        CHECK(plan_compound_dataset(rank1, st, small).state == ReadState::Success);
        small.resource.max_read_bytes = plan.temporary_bytes + 1;
        CHECK(plan_compound_dataset(rank1, st, small).state == ReadState::OverBudget);

        DatasetInfo scalar = make_dataset_info(compound, make_scalar_space());
        const auto scalar_plan = plan_compound_dataset(scalar, st);
        CHECK(scalar_plan.state == ReadState::Success);
        CHECK(scalar_plan.read_allowed && scalar_plan.count == 1 &&
              scalar_plan.total_records == 1);

        DatasetInfo rank2 = make_dataset_info(compound, make_simple_space({2, 3}));
        const auto rank2_plan = plan_compound_dataset(rank2, st);
        CHECK(rank2_plan.state == ReadState::Unsupported);
        CHECK(rank2_plan.metadata_only && !rank2_plan.record_view_supported);
        CHECK(rank2_plan.note.find("Rank 2+") != std::string::npos);
    }
    {
        AttributeInfo attr;
        attr.name = "compound_attr";
        attr.type = compound;
        attr.space = make_simple_space({3});
        const CompoundViewState st = default_compound_view_state(compound);
        AppSettings cfg = default_settings();
        cfg.resource.attr_preview_elements = 2;
        cfg.resource.attr_explicit_elements = 9; // 3 records x Array[3] internal values
        const auto preview = plan_compound_attribute(attr, st, false, cfg);
        CHECK(preview.state == ReadState::NeedsExplicit);
        CHECK(!preview.read_allowed);
        const auto explicit_ok = plan_compound_attribute(attr, st, true, cfg);
        CHECK(explicit_ok.state == ReadState::Success && explicit_ok.read_allowed);
        cfg.resource.attr_explicit_elements = 8;
        CHECK(plan_compound_attribute(attr, st, true, cfg).state == ReadState::OverBudget);
        cfg.resource.attr_explicit_elements = 9;
        cfg.resource.attr_explicit_bytes = explicit_ok.total_bytes - 1;
        CHECK(plan_compound_attribute(attr, st, true, cfg).state == ReadState::OverBudget);

        AttributeInfo scalar_attr = attr;
        scalar_attr.space = make_scalar_space();
        CHECK(plan_compound_attribute(scalar_attr, st, true, default_settings()).state ==
              ReadState::Success);
        AttributeInfo rank2_attr = attr;
        rank2_attr.space = make_simple_space({2, 2});
        const auto rank2_plan =
            plan_compound_attribute(rank2_attr, st, true, default_settings());
        CHECK(rank2_plan.state == ReadState::Unsupported && rank2_plan.metadata_only);
    }

    // Formatting, TSV escaping and preview reuse.
    {
        DataBuffer i64;
        i64.kind = ValueKind::Int64;
        i64.i64 = {-123, 7};
        CHECK_TEXT(compound_cell_display(make_int_type(4, true), i64, 0), "-123");
        CHECK_TEXT(compound_cell_tsv(make_int_type(4, true), i64, 0), "-123");
        CHECK_TEXT(compound_cell_display(enum_i32, i64, 1), "未定义 (7)");
        DataBuffer enum_buf;
        enum_buf.kind = ValueKind::Int64;
        enum_buf.i64 = {2, -7, 7};
        CHECK_TEXT(compound_cell_display(enum_i32, enum_buf, 0), "Critical (2)");
        CHECK_TEXT(compound_cell_display(enum_i32, enum_buf, 1), "Neg (-7)");
        CHECK_TEXT(compound_cell_display(enum_i32, enum_buf, 2), "未定义 (7)");
        DataBuffer big_buf;
        big_buf.kind = ValueKind::UInt64;
        big_buf.u64 = {UINT64_MAX, 18446744073709551613ULL};
        CHECK_TEXT(compound_cell_display(enum_u64, big_buf, 0), "Big (18446744073709551615)");
        CHECK_TEXT(compound_cell_display(enum_u64, big_buf, 1), "未定义 (18446744073709551613)");

        CHECK_TEXT(escape_tsv_cell("plain"), "plain");
        CHECK_TEXT(escape_tsv_cell(""), "");
        const std::string tricky = std::string("a\tb\n\"q\"\\z\0end", 13);
        const std::string escaped = escape_tsv_cell(tricky);
        CHECK_TEXT(escaped, "\"a\\tb\\n\\\"q\\\"\\\\z\\0end\"");
        CHECK(escaped.find('\t') == std::string::npos);
        CHECK(escaped.find('\n') == std::string::npos);

        DataBuffer strings;
        strings.kind = ValueKind::String;
        TypeInfo tricky_str =
            make_string_type(32, false, StringCset::Utf8, StringPad::NullPad);
        strings.strings = {"x\ty", "plain"};
        CHECK_TEXT(compound_cell_value(tricky_str, strings, 0), "x\ty");
        CHECK_TEXT(compound_cell_tsv(tricky_str, strings, 0), "\"x\\ty\"");
        CHECK_TEXT(compound_cell_display(tricky_str, strings, 0), "x\\ty");

        CompoundRead read;
        read.state = ReadState::Success;
        read.total_records = 2;
        read.start = 0;
        read.count = 2;
        CompoundFieldBuffer f0;
        f0.name = "i32";
        f0.type = make_int_type(4, true);
        f0.data.kind = ValueKind::Int64;
        f0.data.i64 = {1, -2};
        CompoundFieldBuffer f1;
        f1.name = "label";
        f1.type = tricky_str;
        f1.data.kind = ValueKind::String;
        f1.data.strings = {"x\ty", "plain"};
        CompoundFieldBuffer f2;
        f2.name = "state";
        f2.type = enum_i32;
        f2.data.kind = ValueKind::Int64;
        f2.data.i64 = {2, 7};
        read.fields = {f0, f1, f2};
        const std::string tsv = compound_rows_tsv(read, {"state", "label", "i32"}, 10);
        CHECK_TEXT(tsv, "Index\tstate\tlabel\ti32\n"
                        "10\tCritical (2)\t\"x\\ty\"\t1\n"
                        "11\t未定义 (7)\tplain\t-2\n");
        const auto preview = make_compound_preview(compound, make_scalar_space(), read);
        CHECK(preview.kind == PreviewKind::Compound);
        CHECK(preview.text.find("state=Critical (2)") != std::string::npos);
        CHECK(preview.has_value_for_copy);
    }

    // Compound never enters ordinary numeric range / curve / heatmap paths.
    {
        DatasetInfo rank1 = make_dataset_info(compound, make_simple_space({20}));
        DatasetInfo rank2 = make_dataset_info(compound, make_simple_space({4, 5}));
        CHECK(!supports_range_view(rank1));
        CHECK(!supports_plot_view(rank1));
        CHECK(!supports_plot_view(rank2));
        CHECK(!supports_heatmap_view(rank2));
        CHECK(plan_plot_data(rank1, default_plot_state(rank1)).state == ReadState::Unsupported);
        CHECK(plan_plot_data(rank1, default_plot_state(rank1)).message.find("Compound") !=
              std::string::npos);
        CHECK(plan_heatmap_data(rank2, RangeViewState{}).state == ReadState::Unsupported);
        CHECK(plan_heatmap_data(rank2, RangeViewState{}).message.find("Compound") !=
              std::string::npos);
        CHECK(plan_dataset_content(rank1).pre_state == ReadState::Unsupported);
        CHECK(plan_dataset_preview(rank1).pre_state == ReadState::Unsupported);
        CHECK(plan_attribute_content(AttributeInfo{"a", compound, make_scalar_space()}, true)
                  .pre_state == ReadState::Unsupported);
    }
}

const core::CompoundFieldBuffer *find_compound_field(const core::CompoundRead &read,
                                                     const std::string &name) {
    for (const auto &field : read.fields) {
        if (field.name == name) return &field;
    }
    return nullptr;
}

void test_compounds_file() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    File file = open_sample("compounds.h5");

    auto read_c = [&](const std::string &path, const CompoundSelection &sel,
                      const ReadLimits &limits = ReadLimits{}) -> CompoundRead {
        auto result = file.read_compound(path, sel, limits);
        CHECK_MSG(result.ok(), "read_compound " + path + ": " + result.error());
        if (!result.ok()) return {};
        return result.take();
    };
    auto read_attr_c = [&](const std::string &path, const std::string &name,
                           const CompoundSelection &sel,
                           const ReadLimits &limits = ReadLimits{}) -> CompoundRead {
        auto result = file.read_compound_attribute(path, name, sel, limits);
        CHECK_MSG(result.ok(), "read_compound_attribute " + path + "::" + name + ": " +
                                   result.error());
        if (!result.ok()) return {};
        return result.take();
    };
    auto describe_dataset = [&](const std::string &path) -> DatasetInfo {
        auto desc = file.describe(path);
        CHECK_MSG(desc.ok(), path + ": " + desc.error());
        if (!desc.ok() || !desc.value().dataset) return {};
        return *desc.value().dataset;
    };
    auto find_attr = [](const AttributeList &list, const std::string &name)
        -> const AttributeInfo * {
        for (const auto &attr : list.attributes) {
            if (attr.name == name) return &attr;
        }
        return nullptr;
    };

    // Complete structure of supported/unsupported members is preserved.
    {
        const auto info = describe_dataset("/rank1_mixed");
        CHECK(info.type.type_class == TypeClass::Compound);
        CHECK_U64(info.type.members.size(), 6);
        CHECK_TEXT(info.type.members[0].name, "id");
        CHECK(info.type.members[1].type->type_class == TypeClass::Enum);
        CHECK_U64(info.type.members[1].type->enum_members.size(), 4);
        CHECK(info.type.members[3].type->type_class == TypeClass::String);
        CHECK(info.type.members[3].type->str_pad == StringPad::NullTerm);
        CHECK(info.type.members[3].type->cset == StringCset::Ascii);
        CHECK(info.type.members[4].type->str_pad == StringPad::NullPad);
        CHECK(info.type.members[4].type->cset == StringCset::Utf8);
        CHECK(info.type.members[5].type->str_pad == StringPad::SpacePad);
    }
    {
        const auto info = describe_dataset("/unsupported_mixed");
        CHECK_U64(info.type.members.size(), 9);
        const auto &pos = info.type.members[3];
        CHECK(pos.type->type_class == TypeClass::Compound);
        CHECK_U64(pos.type->members.size(), 2);
        const auto &arr = info.type.members[4];
        CHECK(arr.type->type_class == TypeClass::Array);
        CHECK(arr.type->array_dims.size() == 1 && arr.type->array_dims[0] == 3);
        CHECK(info.type.members[5].type->type_class == TypeClass::Opaque);
        CHECK_TEXT(info.type.members[5].type->opaque_tag, "raw4");
        CHECK(info.type.members[6].type->type_class == TypeClass::Bitfield);
        CHECK(info.type.members[7].type->precision == 12);
        CHECK(info.type.members[8].type->type_class == TypeClass::Enum);
        CHECK(info.type.members[8].type->super &&
              info.type.members[8].type->super->precision == 12);
    }
    {
        const auto info = describe_dataset("/unsupported_vlen_ref");
        CHECK_U64(info.type.members.size(), 6);
        CHECK(info.type.members[3].type->type_class == TypeClass::Vlen);
        CHECK(info.type.members[4].type->type_class == TypeClass::String &&
              info.type.members[4].type->variable_length);
        CHECK(info.type.members[5].type->type_class == TypeClass::Reference);
    }

    // Scalar datasets.
    {
        const auto r =
            read_c("/scalar_single_int", {0, 0, {"only_int"}});
        CHECK(r.state == ReadState::Success && r.scalar_space);
        CHECK_U64(r.total_records, 1);
        CHECK_U64(r.count, 1);
        CHECK_U64(r.fields.size(), 1);
        const auto *f = find_compound_field(r, "only_int");
        CHECK(f && f->data.kind == ValueKind::Int64 && f->data.i64.size() == 1);
        if (f && !f->data.i64.empty()) CHECK_I64(f->data.i64[0], -12345);
    }
    {
        const auto r = read_c("/scalar_single_float", {0, 1, {"only_float"}});
        CHECK(r.state == ReadState::Success);
        const auto *f = find_compound_field(r, "only_float");
        CHECK(f && f->data.kind == ValueKind::Float64);
        if (f && !f->data.f64.empty()) CHECK_DOUBLE(f->data.f64[0], -0.5);
        CHECK(read_c("/scalar_basic", {1, 0, {"id"}}).state == ReadState::Error);
        CHECK(read_c("/scalar_basic", {0, 2, {"id"}}).state == ReadState::Error);
        CHECK(read_c("/scalar_basic", {}, {}).state == ReadState::Success);
        CHECK(read_c("/scalar_basic", {}, {}).fields.empty());
    }
    {
        const auto r = read_c("/scalar_basic", {0, 1, {"value", "id"}});
        CHECK(r.state == ReadState::Success);
        CHECK_U64(r.fields.size(), 2);
        const auto *id = find_compound_field(r, "id");
        const auto *val = find_compound_field(r, "value");
        CHECK(id && val);
        if (id && !id->data.i64.empty()) CHECK_I64(id->data.i64[0], 7);
        if (val && !val->data.f32.empty()) CHECK_DOUBLE(val->data.f32[0], 2.5);
        CHECK_TEXT(compound_cell_display(val->type, val->data, 0), "2.5");
    }

    // Rank 1 basic numeric widths/special values.
    {
        const auto r = read_c("/rank1_basic",
                              {0, 4, {"i8", "u8", "i16", "u16", "i32", "u32",
                                      "i64", "u64", "f32", "f64"}});
        CHECK(r.state == ReadState::Success);
        CHECK_U64(r.count, 4);
        CHECK(r.start == 0);
        const auto *i8 = find_compound_field(r, "i8");
        const auto *u64 = find_compound_field(r, "u64");
        const auto *f32 = find_compound_field(r, "f32");
        const auto *f64 = find_compound_field(r, "f64");
        CHECK(i8 && u64 && f32 && f64);
        if (i8) {
            CHECK_I64(i8->data.i64[0], -128);
            CHECK_I64(i8->data.i64[1], -1);
            CHECK_I64(i8->data.i64[2], 127);
        }
        if (u64) {
            CHECK(u64->data.kind == ValueKind::UInt64);
            CHECK_U64(u64->data.u64[0], UINT64_MAX);
            CHECK_U64(u64->data.u64[1], 9007199254740993ULL);
            CHECK_U64(u64->data.u64[2], 9223372036854775813ULL);
        }
        if (f32) {
            CHECK(std::isnan(f32->data.f32[2]));
            CHECK_DOUBLE(f32->data.f32[3], 6.25);
        }
        if (f64) {
            CHECK(std::isinf(f64->data.f64[1]) && f64->data.f64[1] > 0);
            CHECK(std::isnan(f64->data.f64[2]));
            CHECK_DOUBLE(f64->data.f64[3], -123.456789012345);
        }
        const auto *i64 = find_compound_field(r, "i64");
        CHECK(i64 && i64->data.i64[0] == std::numeric_limits<int64_t>::min());
        CHECK(i64 && i64->data.i64[2] == std::numeric_limits<int64_t>::max());

        // Start/count range and bounds.
        const auto page = read_c("/rank1_basic", {2, 1, {"u64", "i8"}});
        CHECK(page.state == ReadState::Success);
        CHECK_U64(page.start, 2);
        CHECK_U64(page.count, 1);
        const auto *pu = find_compound_field(page, "u64");
        CHECK(pu && pu->data.u64.size() == 1 && pu->data.u64[0] == 9223372036854775813ULL);
        CHECK(read_c("/rank1_basic", {3, 2, {"i8"}}).state == ReadState::Error);
        CHECK(read_c("/rank1_basic", {4, 1, {"i8"}}).state == ReadState::Error);
        CHECK(read_c("/rank1_basic", {0, 0, {"i8"}}).state == ReadState::Empty);
        CHECK(read_c("/rank1_basic", {0, 4, {"i8"}}, ReadLimits{2, 0, 0, true, false}).state ==
              ReadState::OverBudget);
        CHECK(read_c("/rank1_basic", {0, 1, {"i8"}}, ReadLimits{1, 0, 0, true, false}).state ==
              ReadState::Success);
    }

    // Mixed numeric + Enum + fixed strings.
    {
        const auto r = read_c("/rank1_mixed",
                              {0, 4, {"id", "status", "big", "label_ascii",
                                      "label_utf8", "pad_text"}});
        CHECK(r.state == ReadState::Success);
        CHECK_U64(r.count, 4);
        const auto *status = find_compound_field(r, "status");
        const auto *big = find_compound_field(r, "big");
        const auto *ascii = find_compound_field(r, "label_ascii");
        const auto *utf8 = find_compound_field(r, "label_utf8");
        const auto *pad = find_compound_field(r, "pad_text");
        CHECK(status && big && ascii && utf8 && pad);
        if (status) {
            CHECK(status->type.type_class == TypeClass::Enum);
            CHECK_U64(status->type.enum_members.size(), 4);
            CHECK_TEXT(compound_cell_value(status->type, status->data, 0), "Normal (0)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 1), "未定义 (7)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 2), "Neg (-7)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 3), "Critical (2)");
        }
        if (big) {
            CHECK_TEXT(compound_cell_value(big->type, big->data, 0),
                       "Above53 (9007199254740993)");
            CHECK_TEXT(compound_cell_value(big->type, big->data, 1),
                       "Max (18446744073709551615)");
            CHECK_TEXT(compound_cell_value(big->type, big->data, 2),
                       "未定义 (18446744073709551613)");
            CHECK_U64(big->data.u64[2], 18446744073709551613ULL);
        }
        if (ascii) {
            const DecodedString d0 = decode_string(ascii->data.strings[0], ascii->type);
            CHECK_TEXT(d0.logical, "alpha");
            const DecodedString d2 = decode_string(ascii->data.strings[2], ascii->type);
            CHECK_TEXT(d2.logical, "");
            const DecodedString d3 = decode_string(ascii->data.strings[3], ascii->type);
            CHECK_TEXT(d3.logical, "abcdefg");
            CHECK(ascii->type.str_pad == StringPad::NullTerm);
            CHECK(ascii->type.cset == StringCset::Ascii);
        }
        if (utf8) {
            const DecodedString d0 = decode_string(utf8->data.strings[0], utf8->type);
            CHECK_TEXT(d0.logical, "中文 UTF-8");
            const DecodedString d1 = decode_string(utf8->data.strings[1], utf8->type);
            CHECK_TEXT(d1.logical, "a\tb\n\"q\"\\z 中");
            const DecodedString d2 = decode_string(utf8->data.strings[2], utf8->type);
            CHECK_TEXT(d2.logical, "line1\nline2");
            CHECK_TEXT(compound_cell_tsv(utf8->type, utf8->data, 1),
                       "\"a\\tb\\n\\\"q\\\"\\\\z 中\"");
            CHECK(utf8->type.cset == StringCset::Utf8 &&
                  utf8->type.str_pad == StringPad::NullPad);
        }
        if (pad) {
            const DecodedString d0 = decode_string(pad->data.strings[0], pad->type);
            CHECK_TEXT(d0.logical, "pad");
            CHECK(d0.padded_trimmed);
            const DecodedString d2 = decode_string(pad->data.strings[2], pad->type);
            CHECK_TEXT(d2.logical, "x y");
            const DecodedString d3 = decode_string(pad->data.strings[3], pad->type);
            CHECK_TEXT(d3.logical, "");
            CHECK(pad->type.str_pad == StringPad::SpacePad);
        }
        const std::string tsv = compound_rows_tsv(r, {"id", "label_utf8", "status"}, 0);
        CHECK(tsv.find("1\t中文 UTF-8\tNormal (0)\n") != std::string::npos);
        CHECK(tsv.find("2\t\"a\\tb\\n\\\"q\\\"\\\\z 中\"\t未定义 (7)\n") !=
              std::string::npos);
    }

    // Non-contiguous/padded layout and definition order != offset order.
    {
        const auto info = describe_dataset("/rank1_layout");
        CHECK_U64(info.type.members.size(), 5);
        CHECK_TEXT(info.type.members[0].name, "late");
        CHECK_U64(info.type.members[0].offset, 32);
        CHECK_TEXT(info.type.members[1].name, "early");
        CHECK_U64(info.type.members[1].offset, 0);
        CHECK_TEXT(info.type.members[4].name, "label");
        CHECK_U64(info.type.members[4].offset, 4);
        const auto defaults = compound_default_fields(info.type);
        CHECK_U64(defaults.size(), 5);
        CHECK_TEXT(defaults[0], "late");
        CHECK_TEXT(defaults[4], "label");

        const auto r = read_c("/rank1_layout",
                              {0, 3, {"late", "early", "mid", "flag", "label"}});
        CHECK(r.state == ReadState::Success);
        const auto *late = find_compound_field(r, "late");
        const auto *early = find_compound_field(r, "early");
        const auto *mid = find_compound_field(r, "mid");
        const auto *flag = find_compound_field(r, "flag");
        const auto *label = find_compound_field(r, "label");
        CHECK(late && early && mid && flag && label);
        if (late) {
            CHECK_I64(late->data.i64[0], -2);
            CHECK_I64(late->data.i64[1], 300);
            CHECK_I64(late->data.i64[2], -4);
        }
        if (early) {
            CHECK_I64(early->data.i64[0], 100);
            CHECK_I64(early->data.i64[1], -200);
            CHECK_I64(early->data.i64[2], 300);
        }
        if (mid) {
            CHECK_DOUBLE(mid->data.f64[0], 1.5);
            CHECK_DOUBLE(mid->data.f64[1], -3.25);
        }
        if (flag) {
            CHECK_U64(flag->data.u64[0], 1);
            CHECK_U64(flag->data.u64[2], 255);
        }
        if (label) {
            CHECK_TEXT(decode_string(label->data.strings[0], label->type).logical, "abc");
            CHECK_TEXT(decode_string(label->data.strings[1], label->type).logical, "xy");
            CHECK_TEXT(decode_string(label->data.strings[2], label->type).logical, "z");
        }
        // Selection order differs from file definition/offset order.
        const auto subset = read_c("/rank1_layout", {0, 1, {"label", "early"}});
        CHECK(subset.state == ReadState::Success);
        CHECK_U64(subset.fields.size(), 2);
        CHECK_TEXT(subset.fields[0].name, "label");
        CHECK_TEXT(subset.fields[1].name, "early");
    }

    // Big-endian numeric and Enum members.
    {
        const auto r = read_c("/rank1_endian",
                              {0, 4, {"i32_be", "u64_be", "f32_be", "f64_be",
                                      "status_i32_be", "status_u64_be"}});
        CHECK(r.state == ReadState::Success);
        const auto *i32 = find_compound_field(r, "i32_be");
        const auto *u64 = find_compound_field(r, "u64_be");
        const auto *f64 = find_compound_field(r, "f64_be");
        const auto *esi = find_compound_field(r, "status_i32_be");
        const auto *esu = find_compound_field(r, "status_u64_be");
        CHECK(i32 && u64 && f64 && esi && esu);
        if (i32) {
            CHECK_I64(i32->data.i64[0], -123);
            CHECK_I64(i32->data.i64[1], 2147483647LL);
            CHECK_I64(i32->data.i64[2], -2147483648LL);
        }
        if (u64) {
            CHECK_U64(u64->data.u64[0], 9007199254740993ULL);
            CHECK_U64(u64->data.u64[1], UINT64_MAX);
            CHECK_U64(u64->data.u64[3], 18446744073709551614ULL);
        }
        if (f64) {
            CHECK_DOUBLE(f64->data.f64[0], 0.1);
            CHECK(std::isinf(f64->data.f64[1]) && f64->data.f64[1] > 0);
            CHECK(std::isinf(f64->data.f64[2]) && f64->data.f64[2] < 0);
        }
        if (esi) {
            CHECK(esi->type.super && esi->type.super->order == ByteOrder::Big);
            CHECK_TEXT(compound_cell_value(esi->type, esi->data, 0), "Critical (2)");
            CHECK_TEXT(compound_cell_value(esi->type, esi->data, 1), "未定义 (7)");
            CHECK_TEXT(compound_cell_value(esi->type, esi->data, 2), "Neg (-7)");
            CHECK_TEXT(compound_cell_value(esi->type, esi->data, 3), "未定义 (-1)");
            CHECK_I64(esi->data.i64[3], -1);
        }
        if (esu) {
            CHECK(esu->type.super && esu->type.super->order == ByteOrder::Big);
            CHECK_TEXT(compound_cell_value(esu->type, esu->data, 0),
                       "Max (18446744073709551615)");
            CHECK_TEXT(compound_cell_value(esu->type, esu->data, 1),
                       "未定义 (18446744073709551613)");
            CHECK_TEXT(compound_cell_value(esu->type, esu->data, 2),
                       "Above53 (9007199254740993)");
            CHECK_U64(esu->data.u64[1], 18446744073709551613ULL);
        }
        const auto subset = read_c("/rank1_endian", {0, 1, {"status_u64_be", "i32_be"}});
        CHECK(subset.state == ReadState::Success);
        CHECK_U64(subset.fields.size(), 2);
        const auto *su = find_compound_field(subset, "status_u64_be");
        CHECK(su && su->data.u64[0] == UINT64_MAX);
    }

    // Unsupported members are preserved but rejected with concrete reasons;
    // supported siblings remain readable.
    {
        const auto info = describe_dataset("/unsupported_mixed");
        const auto r = read_c("/unsupported_mixed", {0, 3, {"id", "label", "status"}});
        CHECK(r.state == ReadState::Success);
        CHECK_U64(r.fields.size(), 3);
        const auto *id = find_compound_field(r, "id");
        const auto *label = find_compound_field(r, "label");
        const auto *status = find_compound_field(r, "status");
        CHECK(id && label && status);
        if (id) CHECK_I64(id->data.i64[2], 12);
        if (label) CHECK_TEXT(decode_string(label->data.strings[1], label->type).logical, "row1");
        if (status) CHECK_TEXT(compound_cell_value(status->type, status->data, 2), "Critical (2)");

        const std::vector<std::pair<std::string, std::string>> rejected = {
            {"position", "嵌套 Compound"},
            {"opaque_payload", "Opaque"}, {"bits", "Bitfield"},
            {"odd_int", "非标准整数"}, {"odd_enum", "非标准基础类型"}};
        for (const auto &item : rejected) {
            const auto bad = read_c("/unsupported_mixed", {0, 1, {"id", item.first}});
            CHECK(bad.state == ReadState::Unsupported);
            CHECK(bad.message.find(item.second) != std::string::npos);
            CHECK(bad.fields.empty());
        }
        CHECK(compound_default_fields(info.type).size() == 4);
        const auto with_accel = read_c("/unsupported_mixed", {0, 3, {"id", "accel"}});
        CHECK(with_accel.state == ReadState::Success);
        const auto *accel = find_compound_field(with_accel, "accel");
        CHECK(accel && accel->type.type_class == TypeClass::Array);
        CHECK(accel && accel->data.kind == ValueKind::Float32);
        CHECK(accel && accel->data.f32.size() == 9);
        if (accel && accel->data.f32.size() == 9) {
            for (int r = 0; r < 3; ++r) {
                CHECK_DOUBLE(accel->data.f32[static_cast<size_t>(r) * 3], 1.0);
                CHECK_DOUBLE(accel->data.f32[static_cast<size_t>(r) * 3 + 1], 2.0);
                CHECK_DOUBLE(accel->data.f32[static_cast<size_t>(r) * 3 + 2], 3.0);
            }
            CHECK_TEXT(compound_cell_display(accel->type, accel->data, 0), "[1, 2, 3]");
            CHECK_TEXT(compound_cell_value(accel->type, accel->data, 1), "[1, 2, 3]");
        }
    }
    {
        const auto info = describe_dataset("/unsupported_vlen_ref");
        CHECK(compound_default_fields(info.type).size() == 3);
        const auto r = read_c("/unsupported_vlen_ref", {0, 2, {"id", "label", "status"}});
        CHECK(r.state == ReadState::Success);
        const auto *id = find_compound_field(r, "id");
        CHECK(id && id->data.i64[1] == 21);
        const std::vector<std::pair<std::string, std::string>> rejected = {
            {"vlens", "Vlen"},
            {"vstring", "可变长度字符串"},
            {"reference", "HDF5 Reference"}};
        for (const auto &item : rejected) {
            const auto bad = read_c("/unsupported_vlen_ref", {0, 1, {item.first}});
            CHECK(bad.state == ReadState::Unsupported);
            CHECK(bad.message.find(item.second) != std::string::npos);
        }
    }

    // Selection parameter rules and valid empty selection.
    {
        const auto unknown = read_c("/rank1_mixed", {0, 1, {"missing"}});
        CHECK(unknown.state == ReadState::Error);
        CHECK(unknown.message.find("未知字段") != std::string::npos);
        const auto duplicate = read_c("/rank1_mixed", {0, 1, {"id", "id"}});
        CHECK(duplicate.state == ReadState::Error);
        CHECK(duplicate.message.find("重复") != std::string::npos);
        const auto empty = read_c("/rank1_mixed", {0, 0, {}});
        CHECK(empty.state == ReadState::Success);
        CHECK(empty.fields.empty());
        CHECK_U64(empty.total_records, 4);
        CHECK_U64(empty.count, 0);
        const auto scalar_empty = read_c("/scalar_basic", {0, 0, {}});
        CHECK(scalar_empty.state == ReadState::Success && scalar_empty.fields.empty());
    }

    // Budgets count both temporary record buffer and distributed result buffers.
    {
        const auto ok = read_c("/paged_records", {0, 10, {"id", "score", "status"}},
                               ReadLimits{10, 400, 0, true, false});
        CHECK(ok.state == ReadState::Success);
        CHECK_U64(ok.fields.size(), 3);
        CHECK(read_c("/paged_records", {0, 10, {"id", "score", "status"}},
                     ReadLimits{9, 0, 0, true, false})
                  .state == ReadState::OverBudget);
        CHECK(read_c("/paged_records", {0, 10, {"id", "score", "status"}},
                     ReadLimits{0, 399, 0, true, false})
                  .state == ReadState::OverBudget);
        CHECK(read_c("/paged_records", {0, 10, {"id", "score", "status"}},
                     ReadLimits{0, 200, 0, true, false})
                  .state == ReadState::OverBudget); // > temp(160) but < temp+final(400)
        CHECK(read_c("/paged_records", {0, 10, {"id", "score", "status"}},
                     ReadLimits{0, 0, 0, true, false})
                  .state == ReadState::Success);
        const auto page = read_c("/paged_records", {2000, 501, {"id", "score", "status"}});
        CHECK(page.state == ReadState::Success);
        CHECK_U64(page.count, 501);
        const auto *pid = find_compound_field(page, "id");
        const auto *pstatus = find_compound_field(page, "status");
        CHECK(pid && pid->data.i64[1] == 2001);
        CHECK(pstatus);
        if (pstatus) {
            CHECK_TEXT(compound_cell_value(pstatus->type, pstatus->data, 0), "Normal (0)");
            CHECK_TEXT(compound_cell_value(pstatus->type, pstatus->data, 1), "Warning (1)");
            CHECK_TEXT(compound_cell_value(pstatus->type, pstatus->data, 3), "未定义 (7)");
        }
        const auto all = read_c("/paged_records", {0, 2501, {"id", "score", "status"}},
                                ReadLimits{0, 0, 0, true, false});
        CHECK(all.state == ReadState::Success);
        CHECK_U64(all.count, 2501);
        const auto *last = find_compound_field(all, "id");
        CHECK(last && last->data.i64[2500] == 2500);
    }
    {
        // 64 members: record 256 bytes, distributed 512 bytes/record.
        const auto info = describe_dataset("/many_members");
        CHECK_U64(info.type.members.size(), 64);
        const auto all_fields = compound_default_fields(info.type);
        CHECK_U64(all_fields.size(), 64);
        const auto full = read_c("/many_members", {0, 2, all_fields},
                                 ReadLimits{2, 1536, 0, true, false});
        CHECK(full.state == ReadState::Success);
        CHECK_U64(full.fields.size(), 64);
        const auto *m63 = find_compound_field(full, "m063");
        CHECK(m63 && m63->data.i64[0] == 63 && m63->data.i64[1] == 1063);
        CHECK(read_c("/many_members", {0, 2, all_fields},
                     ReadLimits{2, 1535, 0, true, false})
                  .state == ReadState::OverBudget);
        const auto subset = read_c("/many_members", {0, 2, {"m063", "m000"}});
        CHECK(subset.state == ReadState::Success);
        const auto *m0 = find_compound_field(subset, "m000");
        CHECK(m0 && m0->data.i64[1] == 1000);
    }

    // Attributes on root Group, ordinary Group, Dataset, Named Datatype, and
    // Scalar / Rank 1 / Rank 2 shapes.
    {
        auto attrs = file.list_attributes("/");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_attr(attrs.value(), "attr_scalar_compound");
            const auto *rank1 = find_attr(attrs.value(), "attr_rank1_compound");
            const auto *rank2 = find_attr(attrs.value(), "attr_rank2_compound");
            CHECK(scalar && rank1 && rank2);
            if (scalar) {
                const auto r = read_attr_c("/", scalar->name, {0, 0, {"id", "state", "label"}});
                CHECK(r.state == ReadState::Success && r.scalar_space);
                const auto *id = find_compound_field(r, "id");
                const auto *st = find_compound_field(r, "state");
                const auto *label = find_compound_field(r, "label");
                CHECK(id && id->data.i64[0] == 42);
                CHECK(st && compound_cell_value(st->type, st->data, 0) == "Critical (2)");
                CHECK(label &&
                      decode_string(label->data.strings[0], label->type).logical == "root");
            }
            if (rank1) {
                const auto r = read_attr_c(
                    "/", rank1->name, {0, 0, {"id", "score", "state", "tag"}});
                CHECK(r.state == ReadState::Success);
                CHECK_U64(r.total_records, 3);
                CHECK_U64(r.count, 3);
                const auto *tag = find_compound_field(r, "tag");
                const auto *st = find_compound_field(r, "state");
                CHECK(tag && decode_string(tag->data.strings[1], tag->type).logical == "B");
                CHECK(st && compound_cell_value(st->type, st->data, 1) == "未定义 (7)");
                CHECK(read_attr_c("/", rank1->name, {1, 0, {"id"}}).state == ReadState::Error);
                CHECK(read_attr_c("/", rank1->name, {0, 2, {"id"}}).state == ReadState::Error);
                CHECK(read_attr_c("/", rank1->name, {0, 3, {"id"}}).state == ReadState::Success);
            }
            if (rank2) {
                const auto r = read_attr_c("/", rank2->name, {0, 0, {"id"}});
                CHECK(r.state == ReadState::Unsupported);
                CHECK(r.fields.empty());
            }
        }
    }
    {
        auto attrs = file.list_attributes("/group_attrs");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_attr(attrs.value(), "grp_attr_scalar");
            const auto *rank1 = find_attr(attrs.value(), "grp_attr_rank1");
            const auto *rank2 = find_attr(attrs.value(), "grp_attr_rank2");
            const auto *unsupported = find_attr(attrs.value(), "grp_attr_unsupported");
            CHECK(scalar && rank1 && rank2 && unsupported);
            if (scalar) {
                const auto r = read_attr_c("/group_attrs", scalar->name, {0, 0, {"i64", "u64"}});
                const auto *i = find_compound_field(r, "i64");
                const auto *u = find_compound_field(r, "u64");
                CHECK(i && i->data.i64[0] == std::numeric_limits<int64_t>::min());
                CHECK(u && u->data.u64[0] == UINT64_MAX);
            }
            if (rank1) {
                const auto r = read_attr_c("/group_attrs", rank1->name, {0, 0, {"i64", "u64"}});
                CHECK(r.state == ReadState::Success && r.count == 2);
                const auto *i = find_compound_field(r, "i64");
                CHECK(i && i->data.i64[0] == -9007199254740993LL && i->data.i64[1] == 0);
            }
            if (rank2) {
                CHECK(read_attr_c("/group_attrs", rank2->name, {0, 0, {"i64"}}).state ==
                      ReadState::Unsupported);
            }
            if (unsupported) {
                const auto ok = read_attr_c("/group_attrs", unsupported->name,
                                            {0, 0, {"id", "label", "status"}});
                CHECK(ok.state == ReadState::Success);
                const auto *id = find_compound_field(ok, "id");
                CHECK(id && id->data.i64[0] == 99);
                const auto bad =
                    read_attr_c("/group_attrs", unsupported->name, {0, 0, {"position"}});
                CHECK(bad.state == ReadState::Unsupported);
                CHECK(bad.message.find("嵌套 Compound") != std::string::npos);
            }
        }
    }
    {
        auto attrs = file.list_attributes("/group_attrs/sub");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *a = find_attr(attrs.value(), "sub_attr_scalar");
            CHECK(a != nullptr);
            if (a) {
                const auto r = read_attr_c("/group_attrs/sub", a->name, {0, 0, {"a", "b"}});
                CHECK(r.state == ReadState::Success);
                const auto *va = find_compound_field(r, "a");
                const auto *vb = find_compound_field(r, "b");
                CHECK(va && va->data.i64[0] == -5);
                CHECK(vb && vb->data.f32.size() == 1 && vb->data.f32[0] == 4.5f);
            }
        }
    }
    {
        auto attrs = file.list_attributes("/annotated_compound");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_attr(attrs.value(), "ds_attr_scalar");
            const auto *rank1 = find_attr(attrs.value(), "ds_attr_rank1");
            const auto *rank2 = find_attr(attrs.value(), "ds_attr_rank2");
            const auto *unsupported = find_attr(attrs.value(), "ds_attr_unsupported");
            CHECK(scalar && rank1 && rank2 && unsupported);
            if (scalar) {
                const auto r = read_attr_c("/annotated_compound", scalar->name,
                                           {0, 0, {"a", "b"}});
                const auto *a = find_compound_field(r, "a");
                CHECK(a && a->data.i64[0] == 5);
            }
            if (rank1) {
                const auto r = read_attr_c("/annotated_compound", rank1->name,
                                           {0, 0, {"a", "b"}});
                CHECK(r.state == ReadState::Success && r.count == 3);
            }
            if (rank2) {
                CHECK(read_attr_c("/annotated_compound", rank2->name, {0, 0, {"a"}}).state ==
                      ReadState::Unsupported);
            }
            if (unsupported) {
                const auto ok = read_attr_c("/annotated_compound", unsupported->name,
                                            {0, 0, {"id", "status"}});
                CHECK(ok.state == ReadState::Success);
                const auto *id = find_compound_field(ok, "id");
                CHECK(id && id->data.i64[0] == 55);
            }
        }
    }
    {
        auto attrs = file.list_attributes("/named_compound_type");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_attr(attrs.value(), "nt_attr_scalar");
            const auto *rank1 = find_attr(attrs.value(), "nt_attr_rank1");
            const auto *rank2 = find_attr(attrs.value(), "nt_attr_rank2");
            CHECK(scalar && rank1 && rank2);
            if (scalar) {
                const auto r = read_attr_c("/named_compound_type", scalar->name,
                                           {0, 0, {"v", "w"}});
                const auto *v = find_compound_field(r, "v");
                const auto *w = find_compound_field(r, "w");
                CHECK(v && v->data.i64[0] == -8);
                CHECK(w && w->data.i64[0] == 9);
            }
            if (rank1) {
                const auto r = read_attr_c("/named_compound_type", rank1->name,
                                           {0, 0, {"v", "w"}});
                CHECK(r.state == ReadState::Success && r.count == 2);
            }
            if (rank2) {
                CHECK(read_attr_c("/named_compound_type", rank2->name, {0, 0, {"v"}}).state ==
                      ReadState::Unsupported);
            }
        }
    }

    // Rank 2+ Dataset metadata only (never silently flattened).
    {
        const auto info = describe_dataset("/rank2_metadata");
        CHECK(info.space.rank == 2 && info.space.dims == std::vector<uint64_t>({2, 3}));
        const auto r = read_c("/rank2_metadata", {0, 1, {"id"}});
        CHECK(r.state == ReadState::Unsupported);
        CHECK(r.message.find("Rank 2+") != std::string::npos);
        CHECK(r.fields.empty());
    }

    // Failure then valid retry on the same operation path.
    {
        const auto failed = read_c("/rank1_basic", {0, 4, {"i8"}},
                                   ReadLimits{2, 0, 0, true, false});
        CHECK(failed.state == ReadState::OverBudget);
        const auto retried = read_c("/rank1_basic", {0, 4, {"i8"}},
                                    ReadLimits{4, 0, 0, true, false});
        CHECK(retried.state == ReadState::Success && retried.count == 4);
    }

    // HDF5 conversion/read failure on a corrupted gzip chunk, followed by a
    // clean read and handle release.
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        const std::string good_path = "/tmp/h5b_compound_good.h5";
        const std::string bad_path = "/tmp/h5b_compound_bad.h5";
        haddr_t chunk_addr = 0;
        {
            hid_t f = H5Fcreate(good_path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
            CHECK(f >= 0);
            if (f >= 0) {
                hid_t t = H5Tcreate(H5T_COMPOUND, 4);
                H5Tinsert(t, "value", 0, H5T_STD_I32LE);
                const hsize_t dims[1] = {200};
                hid_t s = H5Screate_simple(1, dims, nullptr);
                hid_t p = H5Pcreate(H5P_DATASET_CREATE);
                const hsize_t chunk[1] = {50};
                H5Pset_chunk(p, 1, chunk);
                H5Pset_deflate(p, 4);
                hid_t d = H5Dcreate2(f, "chunked", t, s, H5P_DEFAULT, p, H5P_DEFAULT);
                std::vector<int32_t> values(200);
                for (size_t i = 0; i < values.size(); ++i) values[i] = static_cast<int32_t>(i);
                CHECK(H5Dwrite(d, t, H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data()) >= 0);
                const hsize_t coord[1] = {0};
                unsigned mask = 0;
                hsize_t chunk_size = 0;
                CHECK(H5Dget_chunk_info_by_coord(d, coord, &mask, &chunk_addr, &chunk_size) >= 0);
                H5Dclose(d);
                H5Pclose(p);
                H5Sclose(s);
                H5Tclose(t);
                H5Fclose(f);
            }
        }
        std::string bytes = read_whole_file(good_path);
        if (!bytes.empty() && chunk_addr + 8 < bytes.size()) {
            for (size_t i = 0; i < 8; ++i) {
                bytes[static_cast<size_t>(chunk_addr) + i] = static_cast<char>(0xFF);
            }
            std::ofstream out(bad_path, std::ios::binary);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        {
            auto bad = File::open_readonly(bad_path);
            CHECK(bad.ok());
            if (bad.ok()) {
                auto desc = bad.value().describe("/chunked");
                CHECK(desc.ok());
                auto result = bad.value().read_compound(
                    "/chunked", {0, 50, {"value"}}, ReadLimits{});
                CHECK(result.ok());
                if (result.ok()) {
                    CHECK(result.value().state == ReadState::Error);
                    CHECK(!result.value().message.empty());
                    CHECK(result.value().fields.empty());
                }
            }
        }
        {
            auto good = File::open_readonly(good_path);
            CHECK(good.ok());
            if (good.ok()) {
                auto result = good.value().read_compound(
                    "/chunked", {0, 50, {"value"}}, ReadLimits{});
                CHECK(result.ok());
                if (result.ok()) {
                    CHECK(result.value().state == ReadState::Success);
                    const auto *f = find_compound_field(result.value(), "value");
                    CHECK(f && f->data.i64.size() == 50 && f->data.i64[49] == 49);
                }
            }
        }
        std::error_code ec;
        std::filesystem::remove(good_path, ec);
        std::filesystem::remove(bad_path, ec);
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }
}

void test_compound_session() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;

    auto opened = FileSession::open(sample_path("compounds.h5"));
    CHECK(opened.ok());
    if (!opened.ok()) return;
    auto session = opened.take();
    std::string error;

    // Dataset previews / scalar/rank1/rank2 plans and viewer guards.
    CHECK(session->navigate_to_path("/rank1_mixed", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK_U64(view.compound.fields.size(), 6);
        CHECK_TEXT(view.compound.fields[0], "id");
        CHECK(view.compound_plan.state == ReadState::Success && view.compound_plan.read_allowed);
        CHECK(view.read_attempted);
        CHECK_U64(view.compound_read.count, 4);
        CHECK_U64(session->stats().dataset_read_executions, 1);
        CHECK(!supports_plot_view(*view.info));
        CHECK(!supports_heatmap_view(*view.info));
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(error.find("Compound") != std::string::npos);
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
        CHECK(view.view_mode == DatasetViewMode::Table);

        // Same field set, different display order: cache hit, no HDF5 read.
        CompoundViewState reordered = view.compound;
        std::reverse(reordered.fields.begin(), reordered.fields.end());
        CHECK(session->set_compound_view_state(reordered, error));
        CHECK_U64(session->stats().dataset_read_executions, 1);
        CHECK(session->stats().dataset_read_requests >= 2);

        // Different field set is cache-isolated.
        CompoundViewState subset = reordered;
        subset.fields = {"status", "id"};
        CHECK(session->set_compound_view_state(subset, error));
        CHECK_U64(session->stats().dataset_read_executions, 2);
        const auto *id = find_compound_field(session->dataset_view()->compound_read, "id");
        CHECK(id && id->data.i64[1] == -2);

        // Returning to the original full field set reuses its cached result.
        CompoundViewState full = view.compound;
        CHECK(session->set_compound_view_state(full, error));
        CHECK_U64(session->stats().dataset_read_executions, 2);

        // Empty selection: valid, no read.
        CompoundViewState empty = full;
        compound_clear_fields(empty);
        CHECK(session->set_compound_view_state(empty, error));
        CHECK(session->dataset_view()->compound_plan.empty_selection);
        CHECK(!session->dataset_view()->read_attempted);
        CHECK_U64(session->stats().dataset_read_executions, 2);

        // Unsupported field rejected with concrete reason and state preserved.
        CompoundViewState bad = full;
        bad.fields.push_back("position");
        CHECK(!session->set_compound_view_state(bad, error));
        CHECK(error.find("未知字段") != std::string::npos ||
              error.find("不可读取") != std::string::npos);
        CHECK(session->dataset_view()->compound.fields == empty.fields);

        // Pagination range and invalid range retention / correction.
        CompoundViewState paged = full;
        paged.fields = {"id", "status"};
        paged.page_size = 2;
        paged.record_start = 2;
        CHECK(session->set_compound_view_state(paged, error));
        CHECK_U64(session->dataset_view()->compound_plan.start, 2);
        CHECK_U64(session->dataset_view()->compound_plan.count, 2);
        const auto *pid = find_compound_field(session->dataset_view()->compound_read, "id");
        CHECK(pid && pid->data.i64.size() == 2 && pid->data.i64[0] == 3 &&
              pid->data.i64[1] == 4);
        const uint64_t exec_before_invalid = session->stats().dataset_read_executions;
        CompoundViewState invalid = paged;
        invalid.record_start = 50;
        CHECK(!session->set_compound_view_state(invalid, error));
        CHECK(session->dataset_view()->compound_plan.state == ReadState::InvalidRange);
        CHECK_U64(session->dataset_view()->compound.record_start, 50);
        CHECK(!session->dataset_view()->read_attempted);
        CHECK_U64(session->stats().dataset_read_executions, exec_before_invalid);
        invalid.record_start = 0;
        CHECK(session->set_compound_view_state(invalid, error));
        CHECK(session->dataset_view()->compound_plan.state == ReadState::Success);
    }

    // View state survives switching objects, refresh resets/invalidates.
    {
        CHECK(session->navigate_to_path("/rank2_metadata", error));
        DatasetViewState &rank2 = *session->dataset_view();
        CHECK(rank2.compound_plan.metadata_only);
        CHECK(rank2.compound_plan.state == ReadState::Unsupported);
        CHECK(!rank2.read_attempted);
        CHECK(!session->set_compound_view_state(rank2.compound, error));
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));

        CHECK(session->navigate_to_path("/rank1_mixed", error));
        CHECK(session->dataset_view()->compound.page_size == 2);
        CHECK_U64(session->dataset_view()->compound.record_start, 0);
        CHECK(session->dataset_view()->compound.fields ==
              std::vector<std::string>({"id", "status"}));

        CHECK(session->refresh_location(error));
        DatasetViewState &fresh = *session->dataset_view();
        CHECK_U64(fresh.compound.fields.size(), 6);
        CHECK_U64(fresh.compound.record_start, 0);
        CHECK(fresh.compound.page_size == default_settings().display.page_1d_default_elements);
        CHECK(fresh.compound_plan.state == ReadState::Success);
    }

    // Budget rejection and retry after applying larger settings.
    {
        AppSettings tiny = default_settings();
        tiny.resource.max_read_elements = 2;
        session->apply_settings(tiny);
        CompoundViewState paged = session->dataset_view()->compound;
        paged.page_size = 4;
        CHECK(!session->set_compound_view_state(paged, error));
        CHECK(session->dataset_view()->compound_plan.state == ReadState::OverBudget);
        const uint64_t before = session->stats().dataset_read_executions;
        CHECK(!session->dataset_view()->read_attempted);
        CHECK_U64(session->stats().dataset_read_executions, before);
        paged.page_size = 2;
        CHECK(session->set_compound_view_state(paged, error));
        CHECK(session->dataset_view()->compound_plan.state == ReadState::Success);
        session->apply_settings(AppSettings{});
        CHECK(session->dataset_view()->compound_plan.state == ReadState::Success);
        CHECK(session->dataset_view()->read_attempted);
    }

    // Scalar dataset and previews.
    {
        CHECK(session->navigate_to_path("/scalar_basic", error));
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.compound_plan.read_allowed && view.compound_plan.count == 1);
        CHECK(view.compound_read.scalar_space);
        CompoundViewState full = view.compound;
        CompoundViewState empty = view.compound;
        compound_clear_fields(empty);
        CHECK(session->set_compound_view_state(empty, error));
        CHECK(!session->dataset_view()->read_attempted);
        CHECK(session->set_compound_view_state(full, error));
        CHECK(session->dataset_view()->read_attempted);

        CHECK(session->navigate_to_path("/", error));
        auto listing = session->current_listing();
        CHECK(listing != nullptr);
        if (listing) {
            const ObjectEntry *entry = find_entry(*listing, "scalar_basic");
            CHECK(entry != nullptr);
            if (entry) {
                const ObjectPreview preview =
                    session->preview_for_entry(*entry, true);
                CHECK(preview.kind == PreviewKind::Compound);
                CHECK(preview.text.find("id=7") != std::string::npos);
                CHECK(preview.text.find("value=2.5") != std::string::npos);
            }
        }
    }

    // Attribute previews, state, cached reads and budget distinction.
    {
        CHECK(session->navigate_to_path("/", error));
        const auto &attrs = session->ensure_attributes("/");
        CHECK(attrs.loaded && !attrs.failed);
        const AttributeInfo *scalar = nullptr;
        const AttributeInfo *rank1 = nullptr;
        const AttributeInfo *rank2 = nullptr;
        for (const auto &a : attrs.list.attributes) {
            if (a.name == "attr_scalar_compound") scalar = &a;
            if (a.name == "attr_rank1_compound") rank1 = &a;
            if (a.name == "attr_rank2_compound") rank2 = &a;
        }
        CHECK(scalar && rank1 && rank2);
        if (scalar) {
            const ObjectPreview p = session->attribute_preview("/", *scalar, true);
            CHECK(p.kind == PreviewKind::Compound);
            CHECK(p.text.find("state=Critical (2)") != std::string::npos);
            CHECK(p.has_value_for_copy || p.has_full_value);
        }
        if (rank2) {
            const ObjectPreview p = session->attribute_preview("/", *rank2, true);
            CHECK(p.kind == PreviewKind::Unsupported);
            const CompoundPlan plan =
                plan_compound_attribute(*rank2, default_compound_view_state(rank2->type),
                                        true, session->settings());
            CHECK(plan.metadata_only && plan.state == ReadState::Unsupported);
        }
        if (rank1) {
            session->reset_stats();
            const ObjectPreview p = session->attribute_preview("/", *rank1, true);
            CHECK(p.kind == PreviewKind::Compound);
            CHECK(p.text.find("Normal (0)") != std::string::npos);

            const CompoundViewState &base =
                session->compound_attribute_view("/", *rank1);
            CHECK_U64(base.fields.size(), 4);
            CompoundViewState state = base;
            state.fields = {"tag", "id"};
            CHECK(session->set_compound_attribute_view_state("/", *rank1, state, error));
            CHECK_U64(session->stats().attribute_read_executions, 1);
            const CompoundPlan plan =
                plan_compound_attribute(*rank1, state, true, session->settings());
            CHECK(plan.state == ReadState::Success);
            CompoundSelection sel;
            sel.fields = plan.fields;
            const auto &cached = session->read_compound_attribute_cached(
                "/", rank1->name, sel, plan.limits);
            CHECK(cached.result_ok && cached.compound.state == ReadState::Success);
            CHECK_U64(session->stats().attribute_read_executions, 2);
            const auto *tag = find_compound_field(cached.compound, "tag");
            CHECK(tag &&
                  decode_string(tag->data.strings[0], tag->type).logical == "A");
            // Same field set reordered: cache hit.
            CompoundViewState swapped = state;
            swapped.fields = {"id", "tag"};
            CHECK(session->set_compound_attribute_view_state("/", *rank1, swapped, error));
            sel.fields = swapped.fields;
            const auto &again = session->read_compound_attribute_cached(
                "/", rank1->name, sel, plan.limits);
            CHECK(again.result_ok);
            CHECK_U64(session->stats().attribute_read_executions, 2);
            // Different field set: isolated cache entry.
            CompoundViewState other = state;
            other.fields = {"id"};
            sel.fields = other.fields;
            const auto &diff = session->read_compound_attribute_cached(
                "/", rank1->name, sel, plan.limits);
            CHECK(diff.result_ok);
            CHECK_U64(session->stats().attribute_read_executions, 3);

            // Refresh attribute invalidates attribute view state + cache.
            CHECK(session->refresh_attributes("/", error));
            const auto &refreshed_attrs = session->ensure_attributes("/");
            const AttributeInfo *rank1_after = nullptr;
            for (const auto &a : refreshed_attrs.list.attributes) {
                if (a.name == "attr_rank1_compound") rank1_after = &a;
            }
            CHECK(rank1_after != nullptr);
            if (rank1_after) {
                CHECK_U64(session->compound_attribute_view("/", *rank1_after).fields.size(), 4);
                const CompoundPlan after = plan_compound_attribute(
                    *rank1_after, session->compound_attribute_view("/", *rank1_after), true,
                    session->settings());
                sel.fields = after.fields;
                const auto &fresh = session->read_compound_attribute_cached(
                    "/", rank1_after->name, sel, after.limits);
                CHECK(fresh.result_ok);
                CHECK_U64(session->stats().attribute_read_executions, 4);
            }
        }
        // Preview budget uses NeedsExplicit, explicit detail budget uses OverBudget.
        if (rank1) {
            AppSettings cfg = session->settings();
            cfg.resource.attr_preview_elements = 1;
            session->apply_settings(cfg);
            const auto &attrs2 = session->ensure_attributes("/");
            const AttributeInfo *r1 = nullptr;
            for (const auto &a : attrs2.list.attributes) {
                if (a.name == "attr_rank1_compound") r1 = &a;
            }
            CHECK(r1 != nullptr);
            if (r1) {
                const ObjectPreview p = session->attribute_preview("/", *r1, true);
                CHECK(p.kind == PreviewKind::NeedsExplicit);
                const CompoundPlan preview_plan = plan_compound_attribute(
                    *r1, default_compound_view_state(r1->type), false, session->settings());
                CHECK(preview_plan.state == ReadState::NeedsExplicit);
                cfg.resource.attr_explicit_elements = 1;
                session->apply_settings(cfg);
                const auto &attrs3 = session->ensure_attributes("/");
                const AttributeInfo *r1b = nullptr;
                for (const auto &a : attrs3.list.attributes) {
                    if (a.name == "attr_rank1_compound") r1b = &a;
                }
                if (r1b) {
                    const CompoundPlan explicit_plan = plan_compound_attribute(
                        *r1b, default_compound_view_state(r1b->type), true,
                        session->settings());
                    CHECK(explicit_plan.state == ReadState::OverBudget);
                }
            }
            session->apply_settings(AppSettings{});
        }
        // Mixed unsupported attribute: supported fields readable, nested rejected.
        CHECK(session->navigate_to_path("/group_attrs", error));
        const auto &gattrs = session->ensure_attributes("/group_attrs");
        const AttributeInfo *mixed = nullptr;
        for (const auto &a : gattrs.list.attributes) {
            if (a.name == "grp_attr_unsupported") mixed = &a;
        }
        CHECK(mixed != nullptr);
        if (mixed) {
            const ObjectPreview p = session->attribute_preview("/group_attrs", *mixed, true);
            CHECK(p.kind == PreviewKind::Compound);
            CHECK(p.text.find("id=99") != std::string::npos);
            CompoundViewState state = session->compound_attribute_view("/group_attrs", *mixed);
            CHECK_U64(state.fields.size(), 4);
            std::string err;
            CHECK(!set_compound_field_selected(mixed->type, state, "position", true, err));
            CHECK(err.find("嵌套 Compound") != std::string::npos);
            state.fields = {"id", "status"};
            CHECK(session->set_compound_attribute_view_state("/group_attrs", *mixed, state,
                                                             error));
            CompoundSelection sel;
            sel.fields = state.fields;
            const CompoundPlan plan =
                plan_compound_attribute(*mixed, state, true, session->settings());
            const auto &cached = session->read_compound_attribute_cached(
                "/group_attrs", mixed->name, sel, plan.limits);
            CHECK(cached.result_ok && cached.compound.state == ReadState::Success);
            const auto *id = find_compound_field(cached.compound, "id");
            CHECK(id && id->data.i64[0] == 99);
        }
    }

    // Closing sessions releases all handles.
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        {
            auto handle_session = open_session_sample("compounds.h5");
            std::string e;
            CHECK(handle_session->navigate_to_path("/rank1_mixed", e));
            (void)handle_session->preview_for_location(true);
            (void)handle_session->ensure_attributes("/");
            (void)handle_session->read_compound_dataset_cached(
                "/rank1_mixed", {0, 4, {"id", "status"}}, ReadLimits{});
            CHECK(handle_session->navigate_to_path("/annotated_compound", e));
            const auto &attrs = handle_session->ensure_attributes("/annotated_compound");
            const AttributeInfo *rank1 = nullptr;
            for (const auto &a : attrs.list.attributes) {
                if (a.name == "ds_attr_rank1") rank1 = &a;
            }
            CHECK(rank1 != nullptr);
            if (rank1) {
                (void)handle_session->read_compound_attribute_cached(
                    "/annotated_compound", rank1->name, {0, 0, {"a", "b"}}, ReadLimits{});
            }
        }
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }

    // Regression spot-check: existing normal types still take their own paths.
    {
        auto other = open_session_sample("basic.h5");
        std::string e;
        CHECK(other->navigate_to_path("/data/response", e));
        CHECK(supports_plot_view(*other->dataset_view()->info));
        CHECK(other->dataset_view()->read.state == ReadState::Success);
    }
}

void test_content_plans() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    const AppSettings &cfg = default_settings();

    // Scalar numeric.
    {
        const auto plan =
            plan_dataset_content(make_dataset_info(make_float_type(8), make_scalar_space()));
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.presentation == ContentPresentation::Scalar);
        CHECK(plan.read_allowed);
        CHECK(plan.selection.empty());
        CHECK(plan.limits.max_elements == 1);
    }
    // 1D numeric array: first page (default 1000 elements), partial flag.
    {
        const auto info = make_dataset_info(make_int_type(4, true), make_simple_space({5000}));
        const auto plan = plan_dataset_content(info);
        CHECK(plan.presentation == ContentPresentation::NumericTable);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::Page1D);
        CHECK(plan.selection_is_partial);
        CHECK(plan.selection.count.size() == 1 &&
              plan.selection.count[0] == cfg.display.page_1d_default_elements);
        CHECK(plan.expected_elements == cfg.display.page_1d_default_elements);
        CHECK_U64(plan.window.total_rows, 5000);
        CHECK_U64(plan.window.row_start, 0);
        CHECK_U64(plan.window.row_count, cfg.display.page_1d_default_elements);
        const auto preview = plan_dataset_preview(info);
        CHECK(preview.presentation == ContentPresentation::NumericTable);
        CHECK(preview.selection.count.size() == 1 && preview.selection.count[0] == cfg.resource.list_elements);
        CHECK(preview.limits.max_elements == cfg.resource.list_elements);
        CHECK(preview.selection_is_partial);
    }
    // 2D matrix: default 100x50 window; small matrix complete.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({300, 200}));
        const auto plan = plan_dataset_content(info);
        CHECK(plan.presentation == ContentPresentation::NumericTable);
        CHECK(plan.range_kind == RangeViewKind::Matrix2D);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK_U64(plan.window.total_rows, 300);
        CHECK_U64(plan.window.total_cols, 200);
        CHECK_U64(plan.selection.count[0], cfg.display.matrix_default_rows);
        CHECK_U64(plan.selection.count[1], cfg.display.matrix_default_cols);
        CHECK(plan.expected_elements ==
              static_cast<uint64_t>(cfg.display.matrix_default_rows) * cfg.display.matrix_default_cols);
        CHECK(plan.selection_is_partial);
        const auto preview = plan_dataset_preview(info);
        CHECK(preview.selection.count[0] == 1);
        CHECK(preview.selection.count[1] == cfg.resource.list_elements);
        CHECK(preview.expected_elements == cfg.resource.list_elements);
        CHECK(preview.selection_is_partial);

        const auto small = make_dataset_info(make_float_type(8), make_simple_space({70, 40}));
        const auto small_plan = plan_dataset_content(small);
        CHECK(!small_plan.selection_is_partial);
        CHECK(small_plan.range_kind == RangeViewKind::Matrix2D);
        CHECK(small_plan.expected_elements == 70 * 40);
        CHECK_U64(small_plan.window.row_count, 70);
        CHECK_U64(small_plan.window.col_count, 40);
    }
    // High-dimensional numeric: default slice uses last two dimensions.
    {
        const auto info = make_dataset_info(make_float_type(4), make_simple_space({3, 4, 5}));
        const auto plan = plan_dataset_content(info);
        CHECK(plan.presentation == ContentPresentation::NumericTable);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::SliceND);
        CHECK(plan.window.is_slice);
        CHECK(plan.window.x_axis == 2);
        CHECK(plan.window.y_axis == 1);
        CHECK_U64(plan.window.total_rows, 4);
        CHECK_U64(plan.window.total_cols, 5);
        CHECK_U64(plan.window.row_count, 4);
        CHECK_U64(plan.window.col_count, 5);
        CHECK(plan.selection.start.size() == 3 && plan.selection.start[0] == 0 &&
              plan.selection.start[1] == 0 && plan.selection.start[2] == 0);
        CHECK(plan.selection.count.size() == 3 && plan.selection.count[0] == 1 &&
              plan.selection.count[1] == 4 && plan.selection.count[2] == 5);
        CHECK(plan.expected_elements == 20);
        CHECK(plan.selection_is_partial);
        // Preview still reads a bounded rectangular corner (1x1x5).
        const auto preview = plan_dataset_preview(info);
        CHECK(preview.pre_state == ReadState::Success);
        CHECK(preview.expected_elements == 5);
        CHECK(preview.selection_is_partial);
    }
    // Null dataspace and zero-length dimension are distinct empty states.
    {
        const auto nul = plan_dataset_content(make_dataset_info(make_float_type(8), make_null_space()));
        CHECK(nul.presentation == ContentPresentation::Empty);
        CHECK(nul.pre_state == ReadState::Empty);
        CHECK(!nul.read_allowed);
        const auto zero =
            plan_dataset_content(make_dataset_info(make_float_type(8), make_simple_space({0, 3})));
        CHECK(zero.presentation == ContentPresentation::Empty);
        CHECK(zero.pre_state == ReadState::Empty);
        CHECK(!zero.read_allowed);
    }
    // Unsupported type and blocked access policy.
    {
        TypeInfo compound;
        compound.type_class = TypeClass::Compound;
        compound.size = 12;
        compound.size_known = true;
        const auto plan =
            plan_dataset_content(make_dataset_info(compound, make_simple_space({3})));
        CHECK(plan.presentation == ContentPresentation::Property);
        CHECK(plan.pre_state == ReadState::Unsupported);
        CHECK(!plan.read_allowed);

        auto blocked = make_dataset_info(make_int_type(4, true), make_simple_space({4}));
        blocked.content_read_blocked = true;
        blocked.content_block_reason = "虚拟数据集";
        const auto blocked_plan = plan_dataset_content(blocked);
        CHECK(blocked_plan.presentation == ContentPresentation::Property);
        CHECK(blocked_plan.pre_state == ReadState::Blocked);
        CHECK(blocked_plan.note.find("虚拟") != std::string::npos);
    }
    // Strings: scalar vlen, long fixed (over 1 MiB), vlen array, long fixed array.
    {
        const auto vlen = make_dataset_info(make_string_type(8, true), make_scalar_space());
        const auto plan = plan_dataset_content(vlen);
        CHECK(plan.presentation == ContentPresentation::Text);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.limits.max_vlen_alloc_bytes == cfg.resource.max_vlen_alloc_bytes);
        const auto preview = plan_dataset_preview(vlen);
        CHECK(preview.pre_state == ReadState::Success);
        CHECK(preview.limits.max_vlen_alloc_bytes == cfg.resource.list_vlen_alloc_bytes);

        const auto huge_fixed = make_dataset_info(make_string_type(2u << 20, false), make_scalar_space());
        const auto huge_plan = plan_dataset_content(huge_fixed);
        CHECK(huge_plan.presentation == ContentPresentation::Text);
        CHECK(huge_plan.pre_state == ReadState::OverBudget);
        CHECK(!huge_plan.read_allowed);
        const auto huge_preview = plan_dataset_preview(huge_fixed);
        CHECK(huge_preview.pre_state == ReadState::OverBudget);

        // Larger than the 64 KiB preview budget but within the 1 MiB main text limit.
        const auto medium_fixed =
            make_dataset_info(make_string_type(100000, false), make_scalar_space());
        CHECK(plan_dataset_content(medium_fixed).pre_state == ReadState::Success);
        CHECK(plan_dataset_preview(medium_fixed).pre_state == ReadState::OverBudget);

        const auto vlen_array = make_dataset_info(make_string_type(8, true), make_simple_space({1000}));
        const auto arr_plan = plan_dataset_content(vlen_array);
        CHECK(arr_plan.presentation == ContentPresentation::StringTable);
        CHECK(arr_plan.selection.count[0] == cfg.resource.vlen_string_preview_elements);
        CHECK(arr_plan.selection_is_partial);
        const auto small_vlen_array =
            make_dataset_info(make_string_type(8, true), make_simple_space({3}));
        CHECK(plan_dataset_preview(small_vlen_array).pre_state == ReadState::Success);
        CHECK(plan_dataset_preview(small_vlen_array).selection.count[0] == 3);

        const auto fixed_array =
            make_dataset_info(make_string_type(16, false), make_simple_space({5000}));
        const auto fixed_plan = plan_dataset_content(fixed_array);
        CHECK(fixed_plan.presentation == ContentPresentation::StringTable);
        CHECK(fixed_plan.expected_elements == cfg.resource.string_preview_elements);
        CHECK(fixed_plan.selection_is_partial);

        const auto high_string =
            make_dataset_info(make_string_type(8, true), make_simple_space({2, 2, 2}));
        const auto hs_plan = plan_dataset_content(high_string);
        CHECK(hs_plan.presentation == ContentPresentation::Property);
        CHECK(hs_plan.pre_state == ReadState::Unsupported);
    }
    // Attribute plans: full-read budget rules and explicit VLEN policy.
    {
        AttributeInfo fixed_text;
        fixed_text.name = "unit";
        fixed_text.type = make_string_type(3, false);
        fixed_text.space = make_scalar_space();
        const auto preview = plan_attribute_content(fixed_text, false);
        CHECK(preview.pre_state == ReadState::Success);
        CHECK(preview.presentation == ContentPresentation::Text);
        CHECK(preview.read_allowed);
        const auto detail = plan_attribute_content(fixed_text, true);
        CHECK(detail.pre_state == ReadState::Success);
        CHECK(detail.presentation == ContentPresentation::Text);

        AttributeInfo vlen_attr;
        vlen_attr.name = "long_name";
        vlen_attr.type = make_string_type(8, true);
        vlen_attr.space = make_scalar_space();
        const auto vlen_preview = plan_attribute_content(vlen_attr, false);
        CHECK(vlen_preview.pre_state == ReadState::NeedsExplicit);
        CHECK(!vlen_preview.read_allowed);
        const auto vlen_detail = plan_attribute_content(vlen_attr, true, false);
        CHECK(vlen_detail.pre_state == ReadState::NeedsExplicit);
        CHECK(vlen_detail.requires_explicit);
        const auto vlen_granted = plan_attribute_content(vlen_attr, true, true);
        CHECK(vlen_granted.pre_state == ReadState::Success);
        CHECK(vlen_granted.read_allowed);
        CHECK(vlen_granted.limits.allow_unbounded_vlen);
        CHECK(vlen_granted.limits.max_elements == cfg.resource.attr_explicit_vlen_elements);

        AttributeInfo vlen_array_attr;
        vlen_array_attr.name = "tags";
        vlen_array_attr.type = make_string_type(8, true);
        vlen_array_attr.space = make_simple_space({100});
        CHECK(plan_attribute_content(vlen_array_attr, true, true).pre_state == ReadState::OverBudget);

        AttributeInfo huge_attr;
        huge_attr.name = "blob";
        huge_attr.type = make_string_type(2u << 20, false);
        huge_attr.space = make_scalar_space();
        CHECK(plan_attribute_content(huge_attr, false).pre_state == ReadState::NeedsExplicit);
        CHECK(plan_attribute_content(huge_attr, true).pre_state == ReadState::OverBudget);

        AttributeInfo small_array;
        small_array.name = "limits";
        small_array.type = make_float_type(8);
        small_array.space = make_simple_space({2});
        CHECK(plan_attribute_content(small_array, false).pre_state == ReadState::Success);
        const auto arr_detail = plan_attribute_content(small_array, true);
        CHECK(arr_detail.pre_state == ReadState::Success);
        CHECK(arr_detail.presentation == ContentPresentation::NumericTable);

        AttributeInfo nine_elements;
        nine_elements.name = "vals";
        nine_elements.type = make_float_type(8);
        nine_elements.space = make_simple_space({9});
        CHECK(plan_attribute_content(nine_elements, false).pre_state == ReadState::NeedsExplicit);
        CHECK(plan_attribute_content(nine_elements, true).pre_state == ReadState::Success);

        AttributeInfo too_many;
        too_many.name = "many";
        too_many.type = make_float_type(8);
        too_many.space = make_simple_space({cfg.resource.attr_explicit_elements + 1});
        CHECK(plan_attribute_content(too_many, true).pre_state == ReadState::OverBudget);

        AttributeInfo high_attr;
        high_attr.name = "grid";
        high_attr.type = make_float_type(8);
        high_attr.space = make_simple_space({1, 1, 2});
        const auto high_plan = plan_attribute_content(high_attr, true);
        CHECK(high_plan.pre_state == ReadState::Unsupported);
        CHECK(high_plan.presentation == ContentPresentation::Property);
    }
    // Preview value construction: partial numeric arrays and string arrays.
    {
        DataRead read;
        read.state = ReadState::Success;
        read.scalar_space = false;
        read.selection_is_full = false;
        read.data.kind = ValueKind::Int64;
        read.data.i64 = {1, 2, 3, 4, 5, 6, 7, 8};
        read.data.selection_dims = {8};
        SpaceInfo space = make_simple_space({100});
        TypeInfo type = make_int_type(8, true);
        const auto preview = make_value_preview(type, space, read);
        CHECK(preview.kind == PreviewKind::NumericArray);
        CHECK(preview.truncated);
        CHECK(!preview.has_full_value);
        CHECK(preview.has_value_for_copy);
        CHECK(preview.text.find("…") != std::string::npos);

        DataRead complete = read;
        complete.selection_is_full = true;
        const auto complete_preview = make_value_preview(type, space, complete);
        CHECK(!complete_preview.truncated);
        CHECK(complete_preview.has_full_value);
        CHECK_TEXT(complete_preview.full_value, "1, 2, 3, 4, 5, 6, 7, 8");

        DataRead text_read;
        text_read.state = ReadState::Success;
        text_read.scalar_space = true;
        text_read.data.kind = ValueKind::String;
        text_read.data.strings = {"hello world"};
        const auto text_preview =
            make_value_preview(make_string_type(0, true), make_scalar_space(), text_read);
        CHECK(text_preview.kind == PreviewKind::Text);
        CHECK_TEXT(text_preview.text, "hello world");
        CHECK(text_preview.has_full_value);
        CHECK_TEXT(text_preview.full_value, "hello world");
    }
}

void create_medium_vlen_file(const std::string &path, size_t length) {
    hid_t file = H5Fcreate(path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    CHECK(file >= 0);
    if (file < 0) return;
    hid_t type = H5Tcopy(H5T_C_S1);
    H5Tset_size(type, H5T_VARIABLE);
    H5Tset_cset(type, H5T_CSET_UTF8);
    hid_t space = H5Screate(H5S_SCALAR);
    hid_t dset = H5Dcreate2(file, "medium_vlen", type, space, H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
    CHECK(dset >= 0);
    std::string payload(length, 'v');
    const char *ptr = payload.c_str();
    CHECK(H5Dwrite(dset, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, &ptr) >= 0);
    H5Dclose(dset);
    H5Sclose(space);
    H5Tclose(type);
    H5Fclose(file);
}

void test_session_cache_retry_after_preview_budget() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    const std::string path = "/tmp/h5b_medium_vlen_test.h5";
    const size_t length = 200000; // > 64 KiB preview budget, < 1 MiB main budget
    create_medium_vlen_file(path, length);
    {
        auto opened = FileSession::open(path);
        CHECK(opened.ok());
        if (opened.ok()) {
            auto session = opened.take();
            CHECK(session->current_listing() != nullptr);
            if (session->current_listing()) {
                const auto *entry = find_entry(*session->current_listing(), "medium_vlen");
                CHECK(entry != nullptr && entry->dataset);
                if (entry) {
                    // Preview under the small preview budget fails with OverBudget.
                    const auto preview = session->preview_for_entry(*entry, true);
                    CHECK(preview.kind == PreviewKind::OverBudget);
                    CHECK(preview.detail.find("65536") != std::string::npos);
                }
            }
            std::string error;
            CHECK(session->navigate_to_path("/medium_vlen", error));
            const auto &view = session->dataset_view();
            CHECK(view != nullptr);
            if (view) {
                CHECK(view->plan.presentation == ContentPresentation::Text);
                CHECK(view->read_attempted);
                CHECK(view->error.empty());
                CHECK(view->read.state == ReadState::Success);
                if (!view->read.data.strings.empty()) {
                    CHECK_U64(view->read.data.strings[0].size(), length);
                } else {
                    CHECK(false);
                }
            }
            // The cached preview is refreshed from the successful main read.
            const auto location_preview = session->preview_for_location(true);
            CHECK(location_preview.kind == PreviewKind::Text);
            CHECK(location_preview.has_full_value);
            CHECK_U64(location_preview.full_value.size(), length);
        }
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void test_platform_path_helpers() {
    std::vector<std::string> candidates;
    std::string error;
    CHECK(platform::hdf5_file_path_candidates("tests/samples/basic.h5", candidates, error));
    CHECK(candidates.size() == 1 && candidates[0] == "tests/samples/basic.h5");
    CHECK(error.empty());
    candidates.clear();
    CHECK(!platform::hdf5_file_path_candidates("", candidates, error));
    CHECK(!error.empty());
    // Non-ASCII UTF-8 paths are passed through without lossy conversion on POSIX.
    const std::string chinese_path = "目录/数据 文件.h5";
    candidates.clear();
    CHECK(platform::hdf5_file_path_candidates(chinese_path, candidates, error));
    CHECK(candidates.size() == 1 && candidates[0] == chinese_path);

    char arg0[] = "hdf5_browser";
    char arg1[] = "/tmp/中文 路径.h5";
    char *argv[] = {arg0, arg1};
    std::vector<std::string> args;
    CHECK(platform::command_line_arguments_utf8(2, argv, args, error));
    CHECK(args.size() == 2 && args[0] == "hdf5_browser" && args[1] == "/tmp/中文 路径.h5");
    CHECK(error.empty());
}

void test_range_model() {
    using namespace h5b::core;
    using namespace h5b::viewer;

    // Default states.
    {
        const auto info1 = make_dataset_info(make_int_type(4, true), make_simple_space({2501}));
        const auto state1 = default_range_state(info1);
        CHECK(state1.kind == RangeViewKind::Page1D);
        CHECK_U64(state1.page_size, default_settings().display.page_1d_default_elements);
        CHECK_U64(state1.start, 0);

        const auto info2 = make_dataset_info(make_float_type(8), make_simple_space({300, 200}));
        const auto state2 = default_range_state(info2);
        CHECK(state2.kind == RangeViewKind::Matrix2D);
        CHECK_U64(state2.row_count, default_settings().display.matrix_default_rows);
        CHECK_U64(state2.col_count, default_settings().display.matrix_default_cols);

        const auto info4 = make_dataset_info(
            make_float_type(4), make_simple_space({3, 4, 5, 6}));
        const auto state4 = default_range_state(info4);
        CHECK(state4.kind == RangeViewKind::SliceND);
        CHECK(state4.rank == 4);
        CHECK(state4.x_axis == 3);
        CHECK(state4.y_axis == 2);
        CHECK(state4.fixed.size() == 4);
        CHECK_U64(state4.fixed[0], 0);
        CHECK_U64(state4.fixed[1], 0);
        CHECK_U64(state4.row_count, 5);
        CHECK_U64(state4.col_count, 6);

        // Non-numeric / blocked datasets do not use range view.
        const auto str_info =
            make_dataset_info(make_string_type(8, true), make_simple_space({10}));
        CHECK(default_range_state(str_info).kind == RangeViewKind::None);
        auto blocked = make_dataset_info(make_int_type(4, true), make_simple_space({10}));
        blocked.content_read_blocked = true;
        CHECK(!supports_range_view(blocked));
        CHECK(default_range_state(blocked).kind == RangeViewKind::None);
        const auto empty = make_dataset_info(make_float_type(8), make_simple_space({0, 3}));
        CHECK(default_range_state(empty).kind == RangeViewKind::None);
    }

    // 1D paging plans and boundaries.
    {
        const auto info = make_dataset_info(make_int_type(4, true), make_simple_space({2501}));
        RangeViewState state = default_range_state(info);
        ContentPlan plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.presentation == ContentPresentation::NumericTable);
        CHECK(plan.range_kind == RangeViewKind::Page1D);
        CHECK(plan.selection.count.size() == 1 && plan.selection.count[0] == 1000);
        CHECK_U64(plan.selection.start[0], 0);
        CHECK_U64(plan.window.row_start, 0);
        CHECK_U64(plan.window.row_count, 1000);
        CHECK_U64(plan.window.total_rows, 2501);
        CHECK(plan.expected_elements == 1000);
        CHECK(plan.selection_is_partial);
        CHECK(plan.read_allowed);

        state.start = 2000;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.selection.count.size() == 1 && plan.selection.count[0] == 501);
        CHECK_U64(plan.window.row_start, 2000);
        CHECK_U64(plan.window.row_count, 501);
        CHECK(plan.selection_is_partial);

        state.start = 2500;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.selection.count[0] == 1);
        CHECK(plan.selection_is_partial);

        state.start = 2501;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::InvalidRange);
        CHECK(!plan.read_allowed);
        CHECK(!plan.note.empty());

        state.start = UINT64_MAX - 1;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::InvalidRange);

        state.start = 0;
        state.page_size = 0;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::InvalidRange);

        state.page_size = 1;
        state.start = 2500;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.selection.count[0] == 1);

        const auto big_info =
            make_dataset_info(make_int_type(4, true), make_simple_space({100000}));
        RangeViewState big_state = default_range_state(big_info);
        big_state.page_size = 100000; // > range_max_elements
        big_state.start = 0;
        plan = plan_dataset_range(big_info, big_state);
        CHECK(plan.pre_state == ReadState::OverBudget);
        CHECK(!plan.read_allowed);
        CHECK(plan.note.find("预算") != std::string::npos ||
              plan.note.find("上限") != std::string::npos);
    }

    // 1D paged navigation helpers.
    {
        const auto space = make_simple_space({2501});
        RangeViewState state;
        state.kind = RangeViewKind::Page1D;
        state.page_size = 1000;
        state.start = 0;
        Paged1DNav nav = paged_1d_nav(space, state);
        CHECK_U64(nav.total, 2501);
        CHECK_U64(nav.count, 1000);
        CHECK_U64(nav.page_count, 3);
        CHECK_U64(nav.page_index, 0);
        CHECK(!nav.can_prev);
        CHECK(nav.can_next);
        CHECK_U64(paged_next_start(nav), 1000);
        CHECK_U64(paged_prev_start(nav), 0);
        CHECK_U64(paged_last_start(nav), 2000);

        state.start = 1000;
        nav = paged_1d_nav(space, state);
        CHECK_U64(nav.count, 1000);
        CHECK_U64(nav.page_index, 1);
        CHECK(nav.can_prev && nav.can_next);
        CHECK_U64(paged_prev_start(nav), 0);
        CHECK_U64(paged_next_start(nav), 2000);

        state.start = 2000;
        nav = paged_1d_nav(space, state);
        CHECK_U64(nav.count, 501);
        CHECK_U64(nav.page_index, 2);
        CHECK(nav.can_prev && !nav.can_next);
        CHECK_U64(paged_prev_start(nav), 1000);
        CHECK_U64(paged_next_start(nav), 2000);
        CHECK_U64(paged_last_start(nav), 2000);

        state.start = 2500;
        nav = paged_1d_nav(space, state);
        CHECK_U64(nav.count, 1);
        CHECK(nav.can_prev && !nav.can_next);

        state.start = 2501; // invalid start is clamped to zero elements in nav
        nav = paged_1d_nav(space, state);
        CHECK_U64(nav.count, 0);
        CHECK(!nav.can_next);

        const auto empty_space = make_simple_space({0});
        state.start = 0;
        nav = paged_1d_nav(empty_space, state);
        CHECK_U64(nav.page_count, 0);
        CHECK_U64(nav.count, 0);
        CHECK(!nav.can_prev && !nav.can_next);

        const auto exact_space = make_simple_space({512});
        state.page_size = 512;
        state.start = 0;
        nav = paged_1d_nav(exact_space, state);
        CHECK_U64(nav.count, 512);
        CHECK_U64(nav.page_count, 1);
        CHECK(!nav.can_next);
        CHECK_U64(paged_last_start(nav), 0);

        const auto huge_space = make_simple_space({UINT64_MAX});
        state.page_size = 1000;
        state.start = UINT64_MAX - 5;
        nav = paged_1d_nav(huge_space, state);
        CHECK_U64(nav.count, 5);
        CHECK(!nav.can_next);
        CHECK(nav.can_prev);
        CHECK_U64(paged_prev_start(nav), (UINT64_MAX - 5) - 1000);
        CHECK_U64(paged_last_start(nav), ((UINT64_MAX - 1) / 1000) * 1000);
    }

    // 2D matrix windows and boundaries.
    {
        const auto info = make_dataset_info(make_int_type(4, true), make_simple_space({300, 200}));
        const RangeViewState def = default_range_state(info);
        ContentPlan plan = plan_dataset_range(info, def);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::Matrix2D);
        CHECK(plan.selection.start.size() == 2);
        CHECK_U64(plan.selection.start[0], 0);
        CHECK_U64(plan.selection.start[1], 0);
        CHECK_U64(plan.selection.count[0], 100);
        CHECK_U64(plan.selection.count[1], 50);
        CHECK_U64(plan.window.total_rows, 300);
        CHECK_U64(plan.window.total_cols, 200);
        CHECK_U64(plan.window.x_axis, 1);
        CHECK_U64(plan.window.y_axis, 0);
        CHECK(plan.expected_elements == 5000);
        CHECK(plan.selection_is_partial);

        // Edge window clamping.
        RangeViewState state = def;
        state.row_start = 250;
        state.col_start = 180;
        state.row_count = 100;
        state.col_count = 50;
        plan = plan_dataset_range(info, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK_U64(plan.selection.count[0], 50);
        CHECK_U64(plan.selection.count[1], 20);
        CHECK_U64(plan.window.row_count, 50);
        CHECK_U64(plan.window.col_count, 20);
        CHECK(plan.expected_elements == 1000);
        CHECK(plan.selection_is_partial);

        // Display index mapping.
        CHECK_U64(range_display_index(plan, 0, 0), 0);
        CHECK_U64(range_display_index(plan, 0, 19), 19);
        CHECK_U64(range_display_index(plan, 49, 0), 49 * 20);
        CHECK_U64(range_display_index(plan, 49, 19), 50 * 20 - 1);

        // Invalid requests.
        RangeViewState bad = def;
        bad.row_start = 300;
        CHECK(plan_dataset_range(info, bad).pre_state == ReadState::InvalidRange);
        bad = def;
        bad.col_start = 200;
        CHECK(plan_dataset_range(info, bad).pre_state == ReadState::InvalidRange);
        bad = def;
        bad.row_count = 0;
        CHECK(plan_dataset_range(info, bad).pre_state == ReadState::InvalidRange);
        bad = def;
        bad.col_count = 0;
        CHECK(plan_dataset_range(info, bad).pre_state == ReadState::InvalidRange);

        // Budget limits (element cap and column cap).
        const auto wide = make_dataset_info(make_float_type(8), make_simple_space({300, 500}));
        bad = default_range_state(wide);
        bad.row_count = 100;
        bad.col_count = 100; // 10000 > 8192
        plan = plan_dataset_range(wide, bad);
        CHECK(plan.pre_state == ReadState::OverBudget);
        CHECK(!plan.read_allowed);
        bad.row_count = 1;
        bad.col_count = 257; // default max_view_cols=0 unlimited -> allowed
        plan = plan_dataset_range(wide, bad);
        CHECK(plan.pre_state == ReadState::Success);
        AppSettings col_limited = default_settings();
        col_limited.resource.max_view_cols = 256;
        CHECK(plan_dataset_range(wide, bad, col_limited).pre_state == ReadState::OverBudget);

        const auto small = make_dataset_info(make_float_type(8), make_simple_space({70, 40}));
        const auto small_state = default_range_state(small);
        CHECK_U64(small_state.row_count, 70);
        CHECK_U64(small_state.col_count, 40);
        const auto small_plan = plan_dataset_range(small, small_state);
        CHECK(small_plan.pre_state == ReadState::Success);
        CHECK(!small_plan.selection_is_partial);
        CHECK(small_plan.expected_elements == 2800);
    }

    // Axis-window navigation helper.
    {
        AxisWindowNav nav = axis_window_nav(250, 0, 100);
        CHECK(!nav.can_prev);
        CHECK(nav.can_next);
        CHECK_U64(nav.prev_start, 0);
        CHECK_U64(nav.next_start, 100);
        nav = axis_window_nav(250, 100, 100);
        CHECK(nav.can_prev && nav.can_next);
        CHECK_U64(nav.prev_start, 0);
        CHECK_U64(nav.next_start, 200);
        nav = axis_window_nav(250, 200, 100);
        CHECK(nav.can_prev && !nav.can_next);
        CHECK_U64(nav.prev_start, 100);
        CHECK_U64(nav.next_start, 200);
        nav = axis_window_nav(250, 0, 250);
        CHECK(!nav.can_prev && !nav.can_next);
        nav = axis_window_nav(0, 0, 100);
        CHECK(!nav.can_prev && !nav.can_next);
        nav = axis_window_nav(250, 100, 0);
        CHECK(!nav.can_next);
        nav = axis_window_nav(UINT64_MAX, UINT64_MAX - 50, 100);
        CHECK(nav.can_prev);
        CHECK(!nav.can_next);
        CHECK_U64(nav.prev_start, (UINT64_MAX - 50) - 100);
    }

    // 3+ dimensional slice planning and dimension mapping.
    {
        const auto info4 =
            make_dataset_info(make_float_type(4), make_simple_space({3, 4, 5, 6}));
        RangeViewState state = default_range_state(info4);
        ContentPlan plan = plan_dataset_range(info4, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK(plan.range_kind == RangeViewKind::SliceND);
        CHECK(plan.window.is_slice);
        CHECK(plan.window.x_axis == 3);
        CHECK(plan.window.y_axis == 2);
        CHECK_U64(plan.window.total_rows, 5);
        CHECK_U64(plan.window.total_cols, 6);
        CHECK_U64(plan.window.row_count, 5);
        CHECK_U64(plan.window.col_count, 6);
        CHECK(plan.selection.start.size() == 4);
        CHECK(plan.selection.count.size() == 4);
        CHECK_U64(plan.selection.count[0], 1);
        CHECK_U64(plan.selection.count[1], 1);
        CHECK_U64(plan.selection.count[2], 5);
        CHECK_U64(plan.selection.count[3], 6);
        CHECK(plan.expected_elements == 30);
        CHECK(plan.selection_is_partial);
        CHECK_U64(range_display_index(plan, 0, 0), 0);
        CHECK_U64(range_display_index(plan, 1, 0), 6);
        CHECK_U64(range_display_index(plan, 1, 4), 10);
        CHECK_U64(range_display_index(plan, 4, 5), 29);

        // Fixed indices and a sub-window.
        state.fixed[0] = 2;
        state.fixed[1] = 3;
        state.row_start = 1;
        state.row_count = 3;
        state.col_start = 2;
        state.col_count = 4;
        plan = plan_dataset_range(info4, state);
        CHECK(plan.pre_state == ReadState::Success);
        CHECK_U64(plan.selection.start[0], 2);
        CHECK_U64(plan.selection.start[1], 3);
        CHECK_U64(plan.selection.start[2], 1);
        CHECK_U64(plan.selection.start[3], 2);
        CHECK_U64(plan.selection.count[0], 1);
        CHECK_U64(plan.selection.count[1], 1);
        CHECK_U64(plan.selection.count[2], 3);
        CHECK_U64(plan.selection.count[3], 4);
        CHECK(plan.expected_elements == 12);
        CHECK_U64(range_display_index(plan, 0, 0), 0);
        CHECK_U64(range_display_index(plan, 2, 3), 11);

        // Fixed index out of range / rank-shape mismatch / axis collision.
        RangeViewState bad = state;
        bad.fixed[0] = 3; // dim0 size is 3 -> invalid
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.shape[1] = 99;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.rank = 3;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.x_axis = 2;
        bad.y_axis = 2;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.x_axis = 4;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.col_start = 6;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.row_start = 5;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);
        bad = state;
        bad.row_count = 0;
        CHECK(plan_dataset_range(info4, bad).pre_state == ReadState::InvalidRange);

        // Axis changes preserve valid old fixed indices, reset new fixed dims
        // to 0, preserve unchanged-axis ranges and reset changed-axis ranges.
        const auto space4 = make_simple_space({3, 4, 5, 6});
        RangeViewState axis_state = default_range_state(info4);
        axis_state.fixed[0] = 2;
        axis_state.fixed[1] = 3;
        axis_state.row_start = 1;
        axis_state.row_count = 4;
        axis_state.col_start = 2;
        axis_state.col_count = 3;
        std::string error;
        CHECK(update_slice_axes(axis_state, space4, 1, 2, error));
        CHECK(error.empty());
        CHECK(axis_state.x_axis == 1);
        CHECK(axis_state.y_axis == 2);
        CHECK(axis_state.fixed.size() == 4);
        CHECK_U64(axis_state.fixed[0], 2); // old fixed dim0 stays valid and is preserved
        CHECK_U64(axis_state.fixed[3], 0); // old x axis becomes fixed -> 0
        CHECK_U64(axis_state.col_start, 0);    // changed axis -> reset
        CHECK_U64(axis_state.col_count, 4);    // min(default 50, new x dim 4)
        CHECK_U64(axis_state.row_start, 1);    // y axis unchanged -> preserved
        CHECK_U64(axis_state.row_count, 4);    // preserved within dim 5

        // Invalid fixed index on an old fixed dimension falls back to 0 when
        // that dimension remains fixed.
        RangeViewState carry = default_range_state(info4);
        carry.kind = RangeViewKind::SliceND;
        carry.x_axis = 2;
        carry.y_axis = 3;
        carry.fixed.assign(4, 0);
        carry.fixed[0] = 9; // invalid for dim0 size 3
        carry.col_start = 1;
        carry.col_count = 2;
        carry.row_start = 4;
        carry.row_count = 3;
        CHECK(update_slice_axes(carry, space4, 1, 3, error));
        CHECK_U64(carry.fixed[0], 0); // invalid fixed reset
        CHECK_U64(carry.fixed[2], 0); // old y? old x=2 -> new fixed -> 0
        CHECK_U64(carry.col_count, 4); // x changed
        CHECK_U64(carry.row_count, 2); // y unchanged: min(old 3, dims[3]=6 - start4 = 2)

        // Same axis / out-of-range / zero-length dimension rejected without mutation.
        RangeViewState unchanged = carry;
        CHECK(!update_slice_axes(carry, space4, 2, 2, error));
        CHECK(!error.empty());
        CHECK(carry.x_axis == unchanged.x_axis && carry.y_axis == unchanged.y_axis);
        CHECK(!update_slice_axes(carry, space4, 0, 4, error));
        CHECK(carry.x_axis == unchanged.x_axis && carry.y_axis == unchanged.y_axis);
        const auto zero_space = make_simple_space({2, 0, 3});
        RangeViewState zero_state;
        zero_state.kind = RangeViewKind::SliceND;
        zero_state.rank = 3;
        zero_state.shape = {2, 0, 3};
        zero_state.x_axis = 2;
        zero_state.y_axis = 0;
        zero_state.fixed = {0, 0, 0};
        CHECK(!update_slice_axes(zero_state, zero_space, 2, 0, error));
        CHECK(!error.empty());
    }
}

void test_ranges_file_paging() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    auto session = open_session_sample("ranges.h5");
    std::string error;

    CHECK(session->navigate_to_path("/paged_int32", error));
    {
        const auto &view_ptr = session->dataset_view();
        CHECK(view_ptr != nullptr);
        if (!view_ptr) return;
        DatasetViewState &view = *view_ptr;
        CHECK(view.range.kind == RangeViewKind::Page1D);
        CHECK_U64(view.range.page_size, 1000);
        CHECK_U64(view.range.start, 0);
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK(view.read.state == ReadState::Success);
        CHECK_U64(view.read.data.i64.size(), 1000);
        CHECK_I64(view.read.data.i64[0], -1000);
        CHECK_I64(view.read.data.i64[999], -1);
        CHECK_U64(view.plan.window.total_rows, 2501);

        // Next page: [1000, 2000)
        RangeViewState requested = view.range;
        requested.start = 1000;
        CHECK(session->set_dataset_range(requested, error));
        CHECK_U64(view.read.data.i64.size(), 1000);
        CHECK_I64(view.read.data.i64[0], 0);
        CHECK_I64(view.read.data.i64[999], 999);

        // Revisiting page 1 hits the cache instead of re-reading.
        auto stats_before = session->stats();
        requested.start = 0;
        CHECK(session->set_dataset_range(requested, error));
        auto stats_after = session->stats();
        CHECK(stats_after.dataset_read_executions == stats_before.dataset_read_executions);
        CHECK(stats_after.dataset_cache_hits == stats_before.dataset_cache_hits + 1);
        CHECK_I64(view.read.data.i64[0], -1000);

        // Last page: 501 elements.
        requested.start = 2000;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 501);
        CHECK_U64(view.plan.window.row_count, 501);
        CHECK_U64(view.read.data.i64.size(), 501);
        CHECK_I64(view.read.data.i64[0], 1000);
        CHECK_I64(view.read.data.i64[500], 1500);

        // Invalid start: no read is executed, state is InvalidRange.
        stats_before = session->stats();
        requested.start = 2501;
        CHECK(!session->set_dataset_range(requested, error));
        CHECK(!error.empty());
        CHECK(view.plan.pre_state == ReadState::InvalidRange);
        CHECK(!view.read_attempted);
        CHECK(session->stats().dataset_read_executions ==
              stats_before.dataset_read_executions);

        // Page size change recalculates range.
        requested = view.range;
        requested.page_size = 512;
        requested.start = 0;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 512);
        CHECK_I64(view.read.data.i64[511], -489);

        // Page size larger than the remaining elements reads the rest in one
        // page (actual count stays within the element budget).
        requested.page_size = 4096;
        requested.start = 0;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 2501);
        CHECK(!view.plan.selection_is_partial);
        CHECK_U64(view.read.data.i64.size(), 2501);
        CHECK_I64(view.read.data.i64[2500], 1500);
    }

    // 64-bit unsigned precision across pages.
    CHECK(session->navigate_to_path("/paged_uint64", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK_U64(view.read.data.u64.size(), 1000);
        const uint64_t expected0 = (uint64_t{1} << 63) + 3;
        CHECK_U64(view.read.data.u64[0], expected0);
        CHECK_U64(view.read.data.u64[999], expected0 + 999 * 7);
        RangeViewState requested = view.range;
        requested.start = 2000;
        CHECK(session->set_dataset_range(requested, error));
        CHECK_U64(view.read.data.u64.size(), 500);
        CHECK_U64(view.read.data.u64[0], expected0 + 2000 * 7);
        CHECK_U64(view.read.data.u64[499], expected0 + 2499 * 7);
        CHECK(view.read.data.u64[499] > (uint64_t{1} << 53));
    }

    // Float64 special values and last partial page.
    CHECK(session->navigate_to_path("/paged_float64", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK_U64(view.read.data.f64.size(), 1000);
        CHECK(std::isnan(view.read.data.f64[0]));
        CHECK(std::isinf(view.read.data.f64[1]) && view.read.data.f64[1] > 0);
        CHECK(std::isinf(view.read.data.f64[2]) && view.read.data.f64[2] < 0);
        CHECK(view.read.data.f64[3] == 0.0 && std::signbit(view.read.data.f64[3]));
        CHECK_DOUBLE(view.read.data.f64[4], 1.0);
        CHECK_DOUBLE(view.read.data.f64[999], 999 * 0.25);
        RangeViewState requested = view.range;
        requested.start = 1000;
        CHECK(session->set_dataset_range(requested, error));
        CHECK_U64(view.read.data.f64.size(), 200);
        CHECK_DOUBLE(view.read.data.f64[0], 250.0);
        CHECK_DOUBLE(view.read.data.f64[199], 1199 * 0.25);
    }

    // Single element and exactly-one-page datasets.
    CHECK(session->navigate_to_path("/paged_single", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 1);
        CHECK(!view.plan.selection_is_partial);
        CHECK_U64(view.read.data.i64.size(), 1);
        CHECK_I64(view.read.data.i64[0], -9007199254740993LL);
    }
    CHECK(session->navigate_to_path("/paged_exact_512", error));
    {
        DatasetViewState &view = *session->dataset_view();
        RangeViewState requested = view.range;
        requested.page_size = 512;
        requested.start = 0;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 512);
        CHECK(!view.plan.selection_is_partial);
        CHECK_U64(view.read.data.u64.size(), 512);
        CHECK_U64(view.read.data.u64[511], 511);
    }

    // Cache eviction is bounded (128 entries) and revisits miss after eviction.
    CHECK(session->navigate_to_path("/paged_float64", error));
    {
        DatasetViewState &view = *session->dataset_view();
        session->reset_stats();
        RangeViewState requested = view.range;
        requested.page_size = 1;
        for (uint64_t i = 0; i < 140; ++i) {
            requested.start = i;
            CHECK(session->set_dataset_range(requested, error));
            CHECK_U64(view.read.data.f64.size(), 1);
            if (i == 0) {
                CHECK(std::isnan(view.read.data.f64[0]));
            } else if (i == 1) {
                CHECK(std::isinf(view.read.data.f64[0]) && view.read.data.f64[0] > 0);
            } else if (i == 2) {
                CHECK(std::isinf(view.read.data.f64[0]) && view.read.data.f64[0] < 0);
            } else if (i == 3) {
                CHECK(view.read.data.f64[0] == 0.0 && std::signbit(view.read.data.f64[0]));
            } else {
                CHECK_DOUBLE(view.read.data.f64[0], static_cast<double>(i) * 0.25);
            }
        }
        auto stats = session->stats();
        CHECK_U64(stats.dataset_read_executions, 140);
        CHECK(stats.cache_evictions > 0);

        auto before = session->stats();
        requested.start = 139;
        CHECK(session->set_dataset_range(requested, error));
        auto after_hit = session->stats();
        CHECK(after_hit.dataset_read_executions == before.dataset_read_executions);
        CHECK(after_hit.dataset_cache_hits == before.dataset_cache_hits + 1);
        CHECK_DOUBLE(view.read.data.f64[0], 139.0 * 0.25);

        before = session->stats();
        requested.start = 0; // evicted earlier
        CHECK(session->set_dataset_range(requested, error));
        auto after_miss = session->stats();
        CHECK(after_miss.dataset_read_executions == before.dataset_read_executions + 1);
        CHECK(std::isnan(view.read.data.f64[0]));
    }
}

void test_ranges_file_matrix_and_slices() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    auto session = open_session_sample("ranges.h5");
    std::string error;

    // Chunked + compressed 300x200 Float32 matrix.
    CHECK(session->navigate_to_path("/matrix_300x200", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.range.kind == RangeViewKind::Matrix2D);
        CHECK(view.plan.pre_state == ReadState::Success);
        const auto &plan = view.plan;
        CHECK_U64(plan.window.row_count, 100);
        CHECK_U64(plan.window.col_count, 50);
        CHECK_U64(view.read.data.f32.size(), 5000);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(plan, 0, 0)], 0.0);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(plan, 0, 49)], 49.0);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(plan, 99, 0)], 99.0 * 200.0);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(plan, 99, 49)], 99.0 * 200.0 + 49.0);

        // Interior sub-window.
        RangeViewState requested = view.range;
        requested.row_start = 100;
        requested.col_start = 50;
        requested.row_count = 50;
        requested.col_count = 25;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 50);
        CHECK_U64(view.plan.selection.count[1], 25);
        CHECK_U64(view.read.data.f32.size(), 1250);
        const auto &p2 = view.plan;
        CHECK_DOUBLE(view.read.data.f32[range_display_index(p2, 0, 0)],
                     100.0 * 200.0 + 50.0);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(p2, 49, 24)],
                     149.0 * 200.0 + 74.0);

        // Edge window clipped at the bottom/right.
        requested = view.range;
        requested.row_start = 280;
        requested.col_start = 190;
        requested.row_count = 100;
        requested.col_count = 50;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.window.row_count, 20);
        CHECK_U64(view.plan.window.col_count, 10);
        CHECK_U64(view.plan.selection.count[0], 20);
        CHECK_U64(view.plan.selection.count[1], 10);
        CHECK_U64(view.read.data.f32.size(), 200);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(view.plan, 0, 0)],
                     280.0 * 200.0 + 190.0);
        CHECK_DOUBLE(view.read.data.f32[range_display_index(view.plan, 19, 9)],
                     299.0 * 200.0 + 199.0);

        // Invalid and over-budget requests perform no HDF5 read.
        auto before = session->stats();
        requested = view.range;
        requested.row_start = 300;
        CHECK(!session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::InvalidRange);
        CHECK(!view.read_attempted);
        CHECK(session->stats().dataset_read_executions ==
              before.dataset_read_executions);

        requested = view.range;
        requested.row_start = 0;
        requested.col_start = 0;
        requested.row_count = 100;
        requested.col_count = 100; // 10000 > 8192 elements
        CHECK(!session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::OverBudget);
        CHECK(session->stats().dataset_read_executions ==
              before.dataset_read_executions);

        requested = view.range;
        requested.row_count = 100;
        requested.col_count = 257; // clamped to 200 cols, still 20000 elements
        CHECK(!session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::OverBudget);

        requested = view.range;
        requested.row_count = 1;
        requested.col_count = 0;
        CHECK(!session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::InvalidRange);

        // Returning to the initial default window can reuse the read cache.
        requested = viewer::RangeViewState{};
        const auto &info = *view.info;
        requested = viewer::default_range_state(info);
        auto before_back = session->stats();
        CHECK(session->set_dataset_range(requested, error));
        auto after_back = session->stats();
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK(after_back.dataset_read_executions == before_back.dataset_read_executions);
        CHECK(after_back.dataset_cache_hits == before_back.dataset_cache_hits + 1);
    }

    // Chunked Float64 matrix interior/edge precision.
    CHECK(session->navigate_to_path("/matrix_150x120_f64", error));
    {
        DatasetViewState &view = *session->dataset_view();
        RangeViewState requested = view.range;
        requested.row_start = 31;
        requested.col_start = 17;
        requested.row_count = 10;
        requested.col_count = 12;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.read.data.f64.size(), 120);
        const auto &plan = view.plan;
        for (uint64_t r = 0; r < 10; ++r) {
            for (uint64_t c = 0; c < 12; ++c) {
                const uint64_t idx = range_display_index(plan, r, c);
                const double expected = static_cast<double>(31 + r) * 1000.0 +
                                        static_cast<double>(17 + c) + 0.5;
                CHECK_DOUBLE(view.read.data.f64[idx], expected);
            }
        }
        // Right/bottom edge.
        requested = view.range;
        requested.row_start = 145;
        requested.col_start = 115;
        requested.row_count = 10;
        requested.col_count = 10;
        CHECK(session->set_dataset_range(requested, error));
        CHECK_U64(view.plan.window.row_count, 5);
        CHECK_U64(view.plan.window.col_count, 5);
        CHECK_U64(view.read.data.f64.size(), 25);
        CHECK_DOUBLE(view.read.data.f64[range_display_index(view.plan, 4, 4)],
                     149.0 * 1000.0 + 119.0 + 0.5);
    }

    // 3D slice: default, fixed index, axis swap/transposition and invalid fixed.
    CHECK(session->navigate_to_path("/slice_3d_int32", error));
    {
        DatasetViewState &view = *session->dataset_view();
        const auto &space = view.info->space;
        CHECK(view.range.kind == RangeViewKind::SliceND);
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK(view.range.x_axis == 2);
        CHECK(view.range.y_axis == 1);
        CHECK_U64(view.read.data.i64.size(), 30);
        for (uint64_t r = 0; r < 5; ++r) {
            for (uint64_t c = 0; c < 6; ++c) {
                const int64_t expected = static_cast<int64_t>(r * 10 + c);
                CHECK_I64(view.read.data.i64[range_display_index(view.plan, r, c)], expected);
            }
        }
        RangeViewState requested = view.range;
        requested.fixed[0] = 2;
        requested.row_start = 1;
        requested.row_count = 3;
        requested.col_start = 2;
        requested.col_count = 4;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.start[0], 2);
        CHECK_U64(view.plan.selection.start[1], 1);
        CHECK_U64(view.plan.selection.start[2], 2);
        CHECK_U64(view.read.data.i64.size(), 12);
        for (uint64_t r = 0; r < 3; ++r) {
            for (uint64_t c = 0; c < 4; ++c) {
                const int64_t expected =
                    static_cast<int64_t>(2 * 100 + (1 + r) * 10 + (2 + c));
                CHECK_I64(view.read.data.i64[range_display_index(view.plan, r, c)], expected);
            }
        }
        // Invalid fixed index is rejected without reading.
        auto before = session->stats();
        requested = view.range;
        requested.fixed[0] = 4;
        CHECK(!session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::InvalidRange);
        CHECK(session->stats().dataset_read_executions ==
              before.dataset_read_executions);

        // Axis change x=1,y=0 via helper on applied state (fixed dim2 -> 0).
        RangeViewState next = view.range;
        next.fixed[0] = 0;
        next.row_start = 0;
        next.row_count = 4;
        next.col_start = 0;
        next.col_count = 5;
        CHECK(update_slice_axes(next, space, 1, 2, error));
        // x=1, y=2 (shape [4,5,6]) -> fixed dim0 preserved (0); ranges reset for
        // both axes because both changed from x=2,y=1.
        CHECK(next.x_axis == 1);
        CHECK(next.y_axis == 2);
        CHECK_U64(next.col_count, 5); // dim1 size 5
        CHECK_U64(next.row_count, 6); // dim2 size 6
        CHECK(session->set_dataset_range(next, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        // Selection order is original [dim0, dim1, dim2] = [1, 5, 6].
        CHECK_U64(view.plan.selection.start[0], 0);
        CHECK_U64(view.plan.selection.start[1], 0);
        CHECK_U64(view.plan.selection.start[2], 0);
        CHECK_U64(view.plan.selection.count[0], 1);
        CHECK_U64(view.plan.selection.count[1], 5);
        CHECK_U64(view.plan.selection.count[2], 6);
        CHECK_U64(view.read.data.i64.size(), 30);
        for (uint64_t r = 0; r < 6; ++r) { // y = axis 2
            for (uint64_t c = 0; c < 5; ++c) { // x = axis 1
                const int64_t expected = static_cast<int64_t>(c * 10 + r);
                CHECK_I64(view.read.data.i64[range_display_index(view.plan, r, c)], expected);
            }
        }

        // x=0 (cols), y=2 (rows): x < y; read buffer is column-major in display terms.
        RangeViewState transposed = view.range;
        CHECK(update_slice_axes(transposed, space, 0, 2, error));
        // fixed dim1 gets 0; ranges reset to dim sizes 4 (x=dim0) and 6 (y=dim2).
        CHECK_U64(transposed.col_count, 4);
        CHECK_U64(transposed.row_count, 6);
        CHECK(session->set_dataset_range(transposed, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 4);
        CHECK_U64(view.plan.selection.count[1], 1);
        CHECK_U64(view.plan.selection.count[2], 6);
        CHECK_U64(view.read.data.i64.size(), 24);
        for (uint64_t r = 0; r < 6; ++r) {
            for (uint64_t c = 0; c < 4; ++c) {
                const int64_t expected = static_cast<int64_t>(c * 100 + r);
                CHECK_I64(view.read.data.i64[range_display_index(view.plan, r, c)], expected);
            }
        }
    }

    // 4D Float32 slice with arbitrary axes and preserved fixed index.
    CHECK(session->navigate_to_path("/slice_4d_float32", error));
    {
        DatasetViewState &view = *session->dataset_view();
        const auto &space = view.info->space;
        RangeViewState state = view.range;
        state.fixed[0] = 2;
        CHECK(update_slice_axes(state, space, 1, 3, error));
        CHECK(state.x_axis == 1);
        CHECK(state.y_axis == 3);
        CHECK_U64(state.fixed[0], 2);
        CHECK_U64(state.fixed[2], 0);
        CHECK(session->set_dataset_range(state, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 1);
        CHECK_U64(view.plan.selection.count[1], 4);
        CHECK_U64(view.plan.selection.count[2], 1);
        CHECK_U64(view.plan.selection.count[3], 6);
        CHECK_U64(view.read.data.f32.size(), 24);
        for (uint64_t r = 0; r < 6; ++r) {
            for (uint64_t c = 0; c < 4; ++c) {
                const uint64_t original = 2 * 1000 + c * 100 + 0 * 10 + r;
                CHECK_DOUBLE(view.read.data.f32[range_display_index(view.plan, r, c)],
                             static_cast<double>(original));
            }
        }
    }

    // 5D UInt16 slice with all three remaining dimensions fixed.
    CHECK(session->navigate_to_path("/slice_5d_uint16", error));
    {
        DatasetViewState &view = *session->dataset_view();
        RangeViewState requested = view.range;
        requested.fixed[0] = 1;
        requested.fixed[1] = 2;
        requested.fixed[2] = 3;
        requested.row_start = 1; // y = axis 3 (size 5)
        requested.row_count = 4;
        requested.col_start = 2; // x = axis 4 (size 6)
        requested.col_count = 4;
        CHECK(session->set_dataset_range(requested, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.selection.count[0], 1);
        CHECK_U64(view.plan.selection.count[1], 1);
        CHECK_U64(view.plan.selection.count[2], 1);
        CHECK_U64(view.plan.selection.count[3], 4);
        CHECK_U64(view.plan.selection.count[4], 4);
        CHECK_U64(view.read.data.u64.size(), 16);
        for (uint64_t r = 0; r < 4; ++r) {
            for (uint64_t c = 0; c < 4; ++c) {
                const uint64_t expected =
                    1 * 10000 + 2 * 1000 + 3 * 100 + (1 + r) * 10 + (2 + c);
                CHECK_U64(view.read.data.u64[range_display_index(view.plan, r, c)], expected);
            }
        }
    }

    // Degenerate 1-length dimensions.
    CHECK(session->navigate_to_path("/slice_degenerate", error));
    {
        DatasetViewState &view = *session->dataset_view();
        const auto &space = view.info->space;
        // Shape [1,5,1,6]: default x=3(6), y=2(1).
        CHECK(view.range.x_axis == 3);
        CHECK(view.range.y_axis == 2);
        CHECK_U64(view.plan.window.row_count, 1);
        CHECK_U64(view.plan.window.col_count, 6);
        CHECK_U64(view.read.data.i64.size(), 6);
        for (uint64_t c = 0; c < 6; ++c) {
            CHECK_I64(view.read.data.i64[range_display_index(view.plan, 0, c)],
                      static_cast<int64_t>(c));
        }
        RangeViewState state = view.range;
        CHECK(update_slice_axes(state, space, 1, 3, error));
        CHECK(session->set_dataset_range(state, error));
        CHECK(view.plan.pre_state == ReadState::Success);
        CHECK_U64(view.plan.window.row_count, 6);
        CHECK_U64(view.plan.window.col_count, 5);
        CHECK_U64(view.read.data.i64.size(), 30);
        for (uint64_t r = 0; r < 6; ++r) {
            for (uint64_t c = 0; c < 5; ++c) {
                const int64_t expected = static_cast<int64_t>(c * 10 + r);
                CHECK_I64(view.read.data.i64[range_display_index(view.plan, r, c)], expected);
            }
        }
        // Length-1 fixed dimension only accepts index 0.
        state = view.range;
        state.fixed[0] = 1;
        CHECK(!session->set_dataset_range(state, error));
        CHECK(view.plan.pre_state == ReadState::InvalidRange);
    }

    // Zero-length dimension dataset is an empty state (no range request issued).
    {
        auto desc = session->file().describe("/slice_zero_dim");
        CHECK(desc.ok());
        if (desc.ok()) {
            const auto plan = plan_dataset_content(*desc.value().dataset);
            CHECK(plan.pre_state == ReadState::Empty);
            CHECK(plan.presentation == ContentPresentation::Empty);
            CHECK(plan.range_kind == RangeViewKind::None);
            const auto &space = desc.value().dataset->space;
            auto limits = ReadLimits{};
            auto read = session->file().read_dataset(
                "/slice_zero_dim", full_selection(space), limits);
            CHECK(read.ok());
            if (read.ok()) CHECK(read.value().state == ReadState::Empty);
        }
    }
}

void test_cache_invalidation_and_stats() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    std::string error;

    // Group refresh: subtree caches refreshed, unrelated branches preserved.
    {
        auto session = open_session_sample("basic.h5");
        const ReadLimits default_limits;
        const auto &rate0 = session->read_dataset_cached("/metadata/rate", {}, default_limits);
        CHECK(rate0.result_ok && rate0.read.state == ReadState::Success);
        auto stats_mid = session->stats();
        const auto &rate1 = session->read_dataset_cached("/metadata/rate", {}, default_limits);
        auto stats_after = session->stats();
        CHECK(rate1.result_ok);
        CHECK(stats_after.dataset_read_executions == stats_mid.dataset_read_executions);
        CHECK(stats_after.dataset_cache_hits == stats_mid.dataset_cache_hits + 1);

        ReadLimits attr_limits;
        attr_limits.max_elements = 8;
        attr_limits.max_bytes = 64 * 1024;
        const auto &scale0 = session->read_attribute_cached("/", "scale", attr_limits);
        CHECK(scale0.result_ok && scale0.read.state == ReadState::Success);
        auto st_attr0 = session->stats();
        const auto &scale1 = session->read_attribute_cached("/", "scale", attr_limits);
        auto st_attr1 = session->stats();
        CHECK(st_attr1.attribute_read_executions == st_attr0.attribute_read_executions);
        CHECK(st_attr1.attribute_cache_hits == st_attr0.attribute_cache_hits + 1);
        (void)scale1;

        CHECK(session->navigate_to_path("/data", error));
        CHECK(session->select_entry("/data/response", error));
        session->set_filter("resp");
        const auto *response_entry = find_entry(*session->current_listing(), "response");
        CHECK(response_entry != nullptr);
        if (response_entry) {
            const auto p1 = session->preview_for_entry(*response_entry, true);
            CHECK(p1.kind != PreviewKind::Pending);
        }
        session->toggle_tree_node("/data");
        auto *tree_data = session->find_tree_node("/data");
        CHECK(tree_data && tree_data->loaded && tree_data->expanded);

        auto before_refresh = session->stats();
        CHECK(session->refresh_location(error));
        CHECK(error.empty());
        CHECK(session->location().path == "/data");
        CHECK(session->selection_path() == "/data/response");
        CHECK(session->filter() == "resp");
        auto after_refresh = session->stats();
        CHECK(after_refresh.listing_calls == before_refresh.listing_calls + 1);
        tree_data = session->find_tree_node("/data");
        CHECK(tree_data && tree_data->loaded && tree_data->listing && tree_data->expanded);

        // /metadata/rate and root attribute caches are outside the refreshed subtree.
        auto st_unrelated0 = session->stats();
        const auto &rate2 = session->read_dataset_cached("/metadata/rate", {}, default_limits);
        auto st_unrelated1 = session->stats();
        CHECK(rate2.result_ok);
        CHECK(st_unrelated1.dataset_read_executions == st_unrelated0.dataset_read_executions);
        CHECK(st_unrelated1.dataset_cache_hits == st_unrelated0.dataset_cache_hits + 1);
        const auto &scale2 = session->read_attribute_cached("/", "scale", attr_limits);
        auto st_unrelated2 = session->stats();
        CHECK(scale2.result_ok);
        CHECK(st_unrelated2.attribute_read_executions ==
              st_unrelated1.attribute_read_executions);
        CHECK(st_unrelated2.attribute_cache_hits == st_unrelated1.attribute_cache_hits + 1);

        // Refreshed group's child preview got invalidated and re-read.
        const auto *new_entry = find_entry(*session->current_listing(), "response");
        CHECK(new_entry != nullptr);
        if (new_entry) {
            auto st_prev0 = session->stats();
            const auto p2 = session->preview_for_entry(*new_entry, true);
            auto st_prev1 = session->stats();
            CHECK(p2.kind != PreviewKind::Pending);
            CHECK(st_prev1.dataset_read_executions == st_prev0.dataset_read_executions + 1);
        }

        // Refresh root group subtree: root attribute cache is refreshed too.
        CHECK(session->navigate_to_path("/", error));
        auto st_root0 = session->stats();
        CHECK(session->refresh_location(error));
        auto st_root1 = session->stats();
        CHECK(st_root1.listing_calls == st_root0.listing_calls + 1);
        const auto &scale3 = session->read_attribute_cached("/", "scale", attr_limits);
        auto st_root2 = session->stats();
        CHECK(scale3.result_ok);
        CHECK(st_root2.attribute_read_executions == st_root1.attribute_read_executions + 1);
    }

    // Dataset refresh invalidates read/view/preview/attrs for that object and
    // refreshes its parent listing without clearing unrelated datasets.
    {
        auto session = open_session_sample("ranges.h5");
        CHECK(session->navigate_to_path("/paged_int32", error));
        {
            DatasetViewState &view = *session->dataset_view();
            RangeViewState requested = view.range;
            requested.start = 1500;
            CHECK(session->set_dataset_range(requested, error));
            CHECK_U64(view.read.data.i64.size(), 1000);
            CHECK_I64(view.read.data.i64[0], 500);
        }
        // Unrelated cache entry.
        const ReadLimits default_limits;
        const auto &matrix_cached =
            session->read_dataset_cached("/paged_single", {}, default_limits);
        CHECK(matrix_cached.result_ok);
        auto st_before_refresh = session->stats();
        CHECK(session->refresh_location(error));
        auto st_after_refresh = session->stats();
        CHECK(session->location().path == "/paged_int32");
        CHECK(session->dataset_view() != nullptr);
        if (session->dataset_view()) {
            CHECK(session->dataset_view()->range.start == 0);
            CHECK(session->dataset_view()->plan.pre_state == ReadState::Success);
            CHECK_I64(session->dataset_view()->read.data.i64[0], -1000);
        }
        CHECK(st_after_refresh.listing_calls == st_before_refresh.listing_calls + 1);
        CHECK(st_after_refresh.dataset_read_executions ==
              st_before_refresh.dataset_read_executions + 1);
        // Old range read cache was invalidated.
        auto st_reread0 = session->stats();
        RangeViewState requested = session->dataset_view()->range;
        requested.start = 1500;
        CHECK(session->set_dataset_range(requested, error));
        auto st_reread1 = session->stats();
        CHECK(st_reread1.dataset_read_executions == st_reread0.dataset_read_executions + 1);
        // Unrelated dataset cache still hits.
        auto st_other0 = session->stats();
        const auto &other_again =
            session->read_dataset_cached("/paged_single", {}, default_limits);
        auto st_other1 = session->stats();
        CHECK(other_again.result_ok);
        CHECK(st_other1.dataset_read_executions == st_other0.dataset_read_executions);
        CHECK(st_other1.dataset_cache_hits == st_other0.dataset_cache_hits + 1);
    }

    // Attribute refresh invalidates only that object's attribute caches.
    {
        auto session = open_session_sample("containers.h5");
        CHECK(session->navigate_to_path("/annotated_scalar", error));
        DatasetViewState &view = *session->dataset_view();
        const auto &attrs0 = session->ensure_attributes("/annotated_scalar");
        CHECK(attrs0.loaded && !attrs0.failed);
        const AttributeInfo *unit = nullptr;
        for (const auto &attr : attrs0.list.attributes) {
            if (attr.name == "unit") unit = &attr;
        }
        CHECK(unit != nullptr);
        if (unit) {
            const auto p0 = session->attribute_preview("/annotated_scalar", *unit, true);
            CHECK(p0.kind == PreviewKind::Text);
            CHECK_TEXT(p0.full_value, "m/s");
        }
        // Dataset value cache exists and should survive attribute-only refresh.
        const auto &val0 =
            session->read_dataset_cached("/annotated_scalar", view.plan.selection,
                                         view.plan.limits);
        CHECK(val0.result_ok && val0.read.state == ReadState::Success);
        auto st_before = session->stats();
        CHECK(session->refresh_attributes("/annotated_scalar", error));
        CHECK(error.empty());
        auto st_after_refresh = session->stats();
        const auto &attrs1 = session->ensure_attributes("/annotated_scalar");
        CHECK(attrs1.loaded && !attrs1.failed);
        const AttributeInfo *unit1 = nullptr;
        for (const auto &attr : attrs1.list.attributes) {
            if (attr.name == "unit") unit1 = &attr;
        }
        CHECK(unit1 != nullptr);
        auto st_attr0 = session->stats();
        if (unit1) {
            const auto p1 = session->attribute_preview("/annotated_scalar", *unit1, true);
            CHECK(p1.kind == PreviewKind::Text);
            CHECK_TEXT(p1.full_value, "m/s");
        }
        auto st_attr1 = session->stats();
        CHECK(st_attr1.attribute_read_executions >= st_attr0.attribute_read_executions + 1);
        CHECK(st_after_refresh.attribute_read_executions >=
              st_before.attribute_read_executions); // metadata refresh does not over-read
        // Dataset value cache survived.
        auto st_val0 = session->stats();
        const auto &val1 =
            session->read_dataset_cached("/annotated_scalar", view.plan.selection,
                                         view.plan.limits);
        auto st_val1 = session->stats();
        CHECK(val1.result_ok);
        CHECK(st_val1.dataset_read_executions == st_val0.dataset_read_executions);
        CHECK(st_val1.dataset_cache_hits == st_val0.dataset_cache_hits + 1);

        // Refreshing attributes on another object must not touch the dataset.
        CHECK(session->navigate_to_path("/", error));
        CHECK(session->refresh_attributes("/", error));
        CHECK(error.empty());
        auto st_val2 = session->stats();
        const auto &val2 =
            session->read_dataset_cached("/annotated_scalar", view.plan.selection,
                                         view.plan.limits);
        auto st_val3 = session->stats();
        CHECK(val2.result_ok);
        CHECK(st_val3.dataset_read_executions == st_val2.dataset_read_executions);
    }
}

void test_selection_boundaries_and_resources() {
    using namespace h5b::core;
    using namespace h5b::doc;
    // Core selection boundary checks use subtraction-based validation.
    {
        auto file = open_sample("ranges.h5");
        ReadLimits limits;
        auto r = file.read_dataset("/paged_int32", {{2500}, {1}}, limits);
        CHECK(r.ok());
        if (r.ok()) {
            CHECK(r.value().state == ReadState::Success);
            CHECK_I64(r.value().data.i64[0], 1500);
        }
        auto out_of_range = file.read_dataset("/paged_int32", {{2501}, {1}}, limits);
        CHECK(out_of_range.ok());
        if (out_of_range.ok()) CHECK(out_of_range.value().state == ReadState::Error);

        auto huge_start =
            file.read_dataset("/paged_int32", {{UINT64_MAX}, {1}}, limits);
        CHECK(huge_start.ok());
        if (huge_start.ok()) CHECK(huge_start.value().state == ReadState::Error);

        auto huge_count =
            file.read_dataset("/paged_int32", {{5}, {UINT64_MAX}}, limits);
        CHECK(huge_count.ok());
        if (huge_count.ok()) CHECK(huge_count.value().state == ReadState::Error);

        auto zero_count = file.read_dataset("/paged_int32", {{0}, {0}}, limits);
        CHECK(zero_count.ok());
        if (zero_count.ok()) CHECK(zero_count.value().state == ReadState::Empty);
    }

    // Closing a session releases HDF5 file/object handles.
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        {
            auto session = open_session_sample("ranges.h5");
            std::string error;
            CHECK(session->navigate_to_path("/slice_5d_uint16", error));
            CHECK(session->dataset_view() != nullptr);
            (void)session->preview_for_location(true);
            (void)session->ensure_attributes("/");
            session->toggle_tree_node("/slice_5d_uint16");
        }
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }
}


namespace {

core::DatasetInfo make_plot_dataset_info(core::ValueKind kind, uint64_t count) {
    core::TypeInfo type;
    switch (kind) {
        case core::ValueKind::Int64: type = make_int_type(8, true); break;
        case core::ValueKind::UInt64: type = make_int_type(8, false); break;
        case core::ValueKind::Float32: type = make_float_type(4); break;
        default: type = make_float_type(8); break;
    }
    return make_dataset_info(type, make_simple_space({count}));
}

core::DataBuffer make_i64_buffer(const std::vector<int64_t> &values) {
    core::DataBuffer buffer;
    buffer.kind = core::ValueKind::Int64;
    buffer.i64 = values;
    buffer.selection_dims = {values.size()};
    return buffer;
}

core::DataBuffer make_u64_buffer(const std::vector<uint64_t> &values) {
    core::DataBuffer buffer;
    buffer.kind = core::ValueKind::UInt64;
    buffer.u64 = values;
    buffer.selection_dims = {values.size()};
    return buffer;
}

core::DataBuffer make_f32_buffer(const std::vector<float> &values) {
    core::DataBuffer buffer;
    buffer.kind = core::ValueKind::Float32;
    buffer.f32 = values;
    buffer.selection_dims = {values.size()};
    return buffer;
}

core::DataBuffer make_f64_buffer(const std::vector<double> &values) {
    core::DataBuffer buffer;
    buffer.kind = core::ValueKind::Float64;
    buffer.f64 = values;
    buffer.selection_dims = {values.size()};
    return buffer;
}

void create_many_dataset_file(const std::string &path, int count) {
    hid_t file = H5Fcreate(path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
    CHECK(file >= 0);
    if (file < 0) return;
    for (int i = 0; i < count; ++i) {
        char name[64];
        std::snprintf(name, sizeof(name), "/ds_%03d", i);
        hsize_t dims[1] = {10};
        hid_t space = H5Screate_simple(1, dims, nullptr);
        hid_t dset = H5Dcreate2(file, name, H5T_NATIVE_INT32, space, H5P_DEFAULT, H5P_DEFAULT,
                                H5P_DEFAULT);
        if (dset >= 0) {
            std::vector<int32_t> data(10, static_cast<int32_t>(i));
            H5Dwrite(dset, H5T_NATIVE_INT32, H5S_ALL, H5S_ALL, H5P_DEFAULT, data.data());
            H5Dclose(dset);
        }
        H5Sclose(space);
    }
    H5Fclose(file);
}

void test_read_cache_lru_and_view_state_lru() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    std::string error;

    // H04-0-A: cache hit updates recency -> strict LRU (A, B, C; touch A;
    // insert enough entries to trigger eviction; B is evicted, A remains).
    {
        auto session = open_session_sample("ranges.h5");
        session->reset_stats();
        ReadLimits limits;
        limits.max_elements = 1;
        limits.max_bytes = 64;
        auto read_at = [&](uint64_t index) {
            return session->read_dataset_cached("/paged_int32", {{index}, {1}}, limits);
        };
        const auto &a = read_at(0);
        const auto &b = read_at(1);
        const auto &c = read_at(2);
        CHECK(a.result_ok && b.result_ok && c.result_ok);
        CHECK_I64(a.read.data.i64[0], -1000);
        CHECK_I64(b.read.data.i64[0], -999);
        CHECK_I64(c.read.data.i64[0], -998);
        auto before_hit = session->stats();
        const auto &a_hit = read_at(0);
        auto after_hit = session->stats();
        CHECK(a_hit.result_ok);
        CHECK_I64(a_hit.read.data.i64[0], -1000);
        CHECK_U64(after_hit.dataset_cache_hits, before_hit.dataset_cache_hits + 1);
        CHECK_U64(after_hit.dataset_read_executions, before_hit.dataset_read_executions);

        // entries currently: 0,1,2. Insert 3..128 (126 new) => 129 entries.
        for (uint64_t index = 3; index <= 128; ++index) {
            const auto &entry = read_at(index);
            CHECK(entry.result_ok && entry.read.data.i64[0] ==
                                         static_cast<int64_t>(index) - 1000);
        }
        auto before_b = session->stats();
        const auto &b_again = read_at(1); // LRU victim was B (stamp updated? no)
        auto after_b = session->stats();
        CHECK(b_again.result_ok);
        CHECK_U64(after_b.dataset_read_executions, before_b.dataset_read_executions + 1);
        CHECK_U64(after_b.cache_evictions, before_b.cache_evictions + 1); // inserting B evicts next
        auto before_a = session->stats();
        const auto &a_again = read_at(0); // A was touched and must still be cached
        auto after_a = session->stats();
        CHECK(a_again.result_ok);
        CHECK_I64(a_again.read.data.i64[0], -1000);
        CHECK_U64(after_a.dataset_read_executions, before_a.dataset_read_executions);
        CHECK_U64(after_a.dataset_cache_hits, before_a.dataset_cache_hits + 1);
    }

    // H04-0-B: Dataset view state cache is bounded LRU (64), not cleared all
    // at once. Range state survives revisits and only evicted oldest loses it.
    {
        const std::string temp_path = "/tmp/h5b_h04_view_state_lru.h5";
        std::error_code ec;
        std::filesystem::remove(temp_path, ec);
        create_many_dataset_file(temp_path, 72);
        {
            auto result = FileSession::open(temp_path);
            CHECK_MSG(result.ok(), "cannot open temp view-state file: " + result.error());
            if (result.ok()) {
                auto session = result.take();
                for (int i = 0; i < 70; ++i) {
                    char path[32];
                    std::snprintf(path, sizeof(path), "/ds_%03d", i);
                    CHECK(session->navigate_to_path(path, error));
                    DatasetViewState &view = *session->dataset_view();
                    RangeViewState requested = view.range;
                    requested.start = 1 + static_cast<uint64_t>(i % 4);
                    CHECK(session->set_dataset_range(requested, error));
                }
                // The most recent entries still retain their range state.
                CHECK(session->navigate_to_path("/ds_069", error));
                CHECK_U64(session->dataset_view()->range.start, 1 + (69 % 4));
                // Touch ds_006 so it becomes most recently used.
                CHECK(session->navigate_to_path("/ds_006", error));
                CHECK_U64(session->dataset_view()->range.start, 1 + (6 % 4));
                // Two new datasets evict the two least recently used (007, 008).
                CHECK(session->navigate_to_path("/ds_070", error));
                CHECK(session->navigate_to_path("/ds_071", error));
                CHECK(session->navigate_to_path("/ds_006", error));
                CHECK_U64(session->dataset_view()->range.start, 1 + (6 % 4));
                CHECK(session->navigate_to_path("/ds_007", error));
                CHECK_U64(session->dataset_view()->range.start, 0); // evicted -> default
                CHECK(session->dataset_view()->plan.pre_state == ReadState::Success);
            }
        }
        std::filesystem::remove(temp_path, ec);
    }
}

void test_settings_and_budgets() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    using namespace h5b::platform;
    const AppSettings def = default_settings();

    // Default policy: display/raw/column limits unlimited (0), resource
    // protection and Min-Max target retain finite defaults.
    CHECK_U64(def.display.page_1d_default_elements, 1000);
    CHECK_U64(def.display.matrix_default_rows, 100);
    CHECK_U64(def.display.matrix_default_cols, 50);
    CHECK_U64(def.plot.max_raw_points, 0);
    CHECK_U64(def.plot.minmax_target_points, 20000);
    CHECK_U64(def.plot.max_curves, 0);
    CHECK_U64(def.plot.max_total_points, 0);
    CHECK_U64(def.plot.plot_cache_entries, 24);
    CHECK_U64(def.plot.plot_cache_bytes, 16ull * 1024 * 1024);
    CHECK_U64(def.plot.heatmap_max_rows, 512);
    CHECK_U64(def.plot.heatmap_max_cols, 512);
    CHECK_U64(def.resource.max_read_elements, 8192);
    CHECK_U64(def.resource.max_read_bytes, 1ull << 20);
    CHECK_U64(def.resource.max_view_cols, 0);
    CHECK_U64(def.resource.max_vlen_alloc_bytes, 1ull << 20);
    CHECK_U64(def.resource.read_cache_entries, 128);
    CHECK_U64(def.resource.read_cache_bytes, 24ull * 1024 * 1024);
    CHECK_U64(def.resource.view_state_cache_entries, 64);
    CHECK_U64(def.resource.auto_preview_objects_per_frame, 4);
    CHECK_U64(def.resource.auto_attribute_reads_per_frame, 8);

    // Unified 0=unlimited predicate.
    CHECK(!budget_exceeded(0, 0));
    CHECK(!budget_exceeded(1000000000ull, 0));
    CHECK(!budget_exceeded(10, 10));
    CHECK(budget_exceeded(11, 10));

    // Normalization restores invalid positive defaults, keeps explicit 0 limits.
    {
        AppSettings bad = def;
        bad.display.page_1d_default_elements = 0;
        bad.display.matrix_default_rows = 0;
        bad.plot.minmax_target_points = 1;
        bad.resource.string_preview_rows = 0;
        std::vector<std::string> warnings;
        const AppSettings fixed = normalize_settings(bad, &warnings);
        CHECK(!warnings.empty());
        CHECK_U64(fixed.display.page_1d_default_elements, 1000);
        CHECK_U64(fixed.display.matrix_default_rows, 100);
        CHECK_U64(fixed.plot.minmax_target_points, 20000);
        CHECK_U64(fixed.resource.string_preview_rows, def.resource.string_preview_rows);

        AppSettings unlimited = def;
        unlimited.plot.max_raw_points = 0;
        unlimited.plot.max_curves = 0;
        unlimited.plot.max_total_points = 0;
        unlimited.resource.max_read_elements = 0;
        unlimited.resource.max_read_bytes = 0;
        unlimited.resource.max_view_cols = 0;
        unlimited.resource.read_cache_entries = 0;
        unlimited.resource.read_cache_bytes = 0;
        warnings.clear();
        const AppSettings keep = normalize_settings(unlimited, &warnings);
        CHECK(warnings.empty());
        CHECK_U64(keep.resource.max_read_elements, 0);
        CHECK_U64(keep.resource.read_cache_entries, 0);
        CHECK_U64(keep.plot.max_raw_points, 0);
    }

    // Signature changes with config fields.
    {
        CHECK_TEXT(settings_signature(def), settings_signature(def));
        AppSettings a = def;
        AppSettings b = def;
        b.plot.max_raw_points = 123;
        CHECK(settings_signature(a) != settings_signature(b));
        b = def;
        b.resource.max_read_elements = 99;
        CHECK(settings_signature(a) != settings_signature(b));
        b = def;
        b.display.matrix_default_cols = 51;
        CHECK(settings_signature(a) != settings_signature(b));
    }

    // Config path and load/save/reload/version/missing/invalid handling.
    {
        const std::string path = default_settings_path();
        CHECK(!path.empty());
        CHECK(path.find("settings.conf") != std::string::npos);

        const std::string file = "/tmp/h5b_h04_2_settings_roundtrip.conf";
        std::error_code ec;
        std::filesystem::remove(file, ec);
        auto missing = load_app_settings(file);
        CHECK(missing.ok);
        CHECK(!missing.file_found);
        CHECK_TEXT(missing.error, "");
        CHECK_U64(missing.settings.plot.minmax_target_points, 20000);

        AppSettings custom = def;
        custom.display.page_1d_default_elements = 333;
        custom.display.matrix_default_rows = 12;
        custom.display.matrix_default_cols = 34;
        custom.plot.max_raw_points = 0;
        custom.plot.minmax_target_points = 7777;
        custom.plot.max_curves = 5;
        custom.plot.heatmap_max_rows = 128;
        custom.resource.max_read_elements = 0;
        custom.resource.max_read_bytes = 0;
        custom.resource.max_view_cols = 77;
        custom.resource.read_cache_entries = 9;
        custom.resource.auto_preview_bytes_per_frame = 0;
        std::string save_error;
        CHECK(save_app_settings(file, custom, save_error));
        CHECK(save_error.empty());
        const std::string raw = read_whole_file(file);
        CHECK(raw.find("version=1") != std::string::npos);
        auto loaded = load_app_settings(file);
        CHECK(loaded.ok);
        CHECK(loaded.file_found);
        CHECK(loaded.error.empty());
        CHECK_U64(loaded.settings.display.page_1d_default_elements, 333);
        CHECK_U64(loaded.settings.display.matrix_default_rows, 12);
        CHECK_U64(loaded.settings.display.matrix_default_cols, 34);
        CHECK_U64(loaded.settings.plot.max_raw_points, 0);
        CHECK_U64(loaded.settings.plot.minmax_target_points, 7777);
        CHECK_U64(loaded.settings.plot.max_curves, 5);
        CHECK_U64(loaded.settings.plot.heatmap_max_rows, 128);
        CHECK_U64(loaded.settings.resource.max_read_elements, 0);
        CHECK_U64(loaded.settings.resource.max_read_bytes, 0);
        CHECK_U64(loaded.settings.resource.max_view_cols, 77);
        CHECK_U64(loaded.settings.resource.read_cache_entries, 9);
        CHECK_U64(loaded.settings.resource.auto_preview_bytes_per_frame, 0);

        // Missing new fields use defaults; unknown keys ignored.
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "version=1\nfuture.key=42\nfuture.non_numeric=hello\n"
                   "display.matrix_default_rows=17\nplot.max_raw_points=12345\n";
        }
        auto partial = load_app_settings(file);
        CHECK(partial.ok);
        CHECK(partial.file_found);
        CHECK_U64(partial.settings.display.matrix_default_rows, 17);
        CHECK_U64(partial.settings.plot.max_raw_points, 12345);
        CHECK_U64(partial.settings.display.matrix_default_cols, 50);
        CHECK_U64(partial.settings.plot.minmax_target_points, 20000);

        // Invalid individual value -> error with default fallback; valid others apply.
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "version=1\ndisplay.matrix_default_rows=abc\nplot.max_raw_points=321\n";
        }
        auto invalid_value = load_app_settings(file);
        CHECK(!invalid_value.ok);
        CHECK(!invalid_value.error.empty());
        CHECK_U64(invalid_value.settings.display.matrix_default_rows, 100);
        CHECK_U64(invalid_value.settings.plot.max_raw_points, 321);

        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "version=1\ndisplay.page_1d_default_elements=0\n";
        }
        auto invalid_positive = load_app_settings(file);
        CHECK(!invalid_positive.ok);
        CHECK_U64(invalid_positive.settings.display.page_1d_default_elements, 1000);

        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << "version=99\nplot.max_raw_points=5\n";
        }
        auto bad_version = load_app_settings(file);
        CHECK(!bad_version.ok);
        CHECK(!bad_version.error.empty());
        CHECK_U64(bad_version.settings.plot.max_raw_points, 0);

        // Save creates nested parent directories; cleanup afterwards.
        const std::string nested_dir = "/tmp/h5b_h04_2_cfg_dir";
        std::filesystem::remove_all(nested_dir, ec);
        const std::string nested_file = nested_dir + "/sub/settings.conf";
        CHECK(save_app_settings(nested_file, def, save_error));
        CHECK(std::filesystem::exists(nested_file));
        std::filesystem::remove_all(nested_dir, ec);
        std::filesystem::remove(file, ec);
    }

    // Core ReadLimits 0=unlimited does not bypass other checks or overflow.
    {
        auto file = open_sample("ranges.h5");
        ReadLimits lim;
        lim.max_elements = 0;
        lim.max_bytes = 0;
        lim.max_vlen_alloc_bytes = 0;
        auto r = file.read_dataset("/paged_int32", {{0}, {2501}}, lim);
        CHECK(r.ok());
        if (r.ok()) {
            CHECK(r.value().state == ReadState::Success);
            CHECK_U64(r.value().data.i64.size(), 2501);
            CHECK_I64(r.value().data.i64[0], -1000);
            CHECK_I64(r.value().data.i64[2500], 1500);
        }
        // Finite byte limit still applies even when element limit is unlimited.
        ReadLimits byte_lim = lim;
        byte_lim.max_bytes = 100;
        auto too_big = file.read_dataset("/paged_int32", {{0}, {2501}}, byte_lim);
        CHECK(too_big.ok());
        if (too_big.ok()) CHECK(too_big.value().state == ReadState::OverBudget);
        // Finite element limit still applies when bytes unlimited.
        ReadLimits elem_lim = lim;
        elem_lim.max_elements = 10;
        auto too_many = file.read_dataset("/paged_int32", {{0}, {2501}}, elem_lim);
        CHECK(too_many.ok());
        if (too_many.ok()) CHECK(too_many.value().state == ReadState::OverBudget);
        // Selection overflow / platform safety still rejected.
        ReadLimits unit_lim;
        unit_lim.max_elements = 0;
        unit_lim.max_bytes = 0;
        auto overflow = file.read_dataset("/paged_int32", {{5}, {UINT64_MAX}}, unit_lim);
        CHECK(overflow.ok());
        if (overflow.ok()) CHECK(overflow.value().state == ReadState::Error);
    }

    // Range planning uses explicit display/read settings and 0=unlimited.
    {
        const auto matrix = make_dataset_info(make_float_type(4), make_simple_space({300, 200}));
        AppSettings unlimited = def;
        unlimited.resource.max_read_elements = 0;
        unlimited.resource.max_read_bytes = 0;
        unlimited.resource.max_view_cols = 0;
        RangeViewState state = default_range_state(matrix, def);
        RangeViewState full = state;
        full.row_count = 300;
        full.col_count = 200;
        const auto denied = plan_dataset_range(matrix, full, def);
        CHECK(denied.pre_state == ReadState::OverBudget); // 60000 > 8192
        const auto allowed = plan_dataset_range(matrix, full, unlimited);
        CHECK(allowed.pre_state == ReadState::Success);
        CHECK_U64(allowed.window.row_count, 300);
        CHECK_U64(allowed.window.col_count, 200);
        CHECK_U64(allowed.limits.max_elements, 0);
        CHECK_U64(allowed.limits.max_bytes, 0);

        AppSettings with_cols = unlimited;
        with_cols.resource.max_view_cols = 199;
        CHECK(plan_dataset_range(matrix, full, with_cols).pre_state == ReadState::OverBudget);
        with_cols.resource.max_view_cols = 0;
        CHECK(plan_dataset_range(matrix, full, with_cols).pre_state == ReadState::Success);

        // Prefix selection honors 0=unlimited and remains bounded otherwise.
        {
            const SpaceInfo space = make_simple_space({3, 4});
            const auto full_sel = prefix_selection(space, 0);
            CHECK(full_sel.count.size() == 2);
            CHECK_U64(full_sel.count[0], 3);
            CHECK_U64(full_sel.count[1], 4);
            const auto bounded_sel = prefix_selection(space, 5);
            CHECK_U64(bounded_sel.count[0], 1);
            CHECK_U64(bounded_sel.count[1], 4);
        }

        // Custom display defaults affect table plans.
        AppSettings disp = def;
        disp.display.page_1d_default_elements = 77;
        disp.display.matrix_default_rows = 7;
        disp.display.matrix_default_cols = 9;
        const auto one_d = make_dataset_info(make_float_type(8), make_simple_space({500}));
        const auto one_state = default_range_state(one_d, disp);
        CHECK_U64(one_state.page_size, 77);
        const auto one_plan = plan_dataset_content(one_d, disp);
        CHECK(one_plan.pre_state == ReadState::Success);
        CHECK_U64(one_plan.selection.count[0], 77);
        const auto matrix_small =
            make_dataset_info(make_float_type(8), make_simple_space({20, 30}));
        const auto mat_state = default_range_state(matrix_small, disp);
        CHECK_U64(mat_state.row_count, 7);
        CHECK_U64(mat_state.col_count, 9);
        const auto mat_plan = plan_dataset_content(matrix_small, disp);
        CHECK(mat_plan.pre_state == ReadState::Success);
        CHECK_U64(mat_plan.window.row_count, 7);
        CHECK_U64(mat_plan.window.col_count, 9);
    }
}

void test_settings_apply_session() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    using namespace h5b::doc;
    std::string error;

    // Applying settings preserves local table range/curve direction/curve
    // selection/heatmap controls but revalidates plans and clears caches.
    {
        auto session = open_session_sample("ranges.h5");
        CHECK(session->navigate_to_path("/matrix_150x120_f64", error));
        DatasetViewState &view = *session->dataset_view();
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        PlotViewState ps = default_plot_state(*view.info);
        set_plot_direction(ps, 2, PlotDirection::ByColumn);
        ps.range.full = false;
        ps.range.start = 10;
        ps.range.count = 20;
        ps.series_start = 3;
        ps.series_count = 2;
        CHECK(session->set_plot_view_state(ps, error));
        const PlotData *before = session->ensure_plot_data(error);
        CHECK(before != nullptr && before->state == ReadState::Success);
        CHECK_U64(before->series.size(), 2);
        CHECK_TEXT(before->series[0].label, "列 3");
        CHECK_TEXT(before->series[1].label, "列 4");
        CHECK_DOUBLE(before->series[0].y[0], 10 * 1000.0 + 3 + 0.5); // row 10 col 3
        CHECK_DOUBLE(before->series[1].y[5], 15 * 1000.0 + 4.5);
        const auto before_stats = session->stats();
        CHECK_U64(before_stats.plot_builds, 1);

        // Tight read budget smaller than selected curve count -> plot plan
        // over budget after revalidation; local state is not overwritten.
        AppSettings tight = session->settings();
        tight.resource.max_read_elements = 1;
        tight.resource.max_read_bytes = 1; // also makes single element too big
        session->apply_settings(tight);
        const DatasetViewState &after_tight = *session->dataset_view();
        CHECK(after_tight.view_mode == DatasetViewMode::Curve);
        CHECK(after_tight.plot_state.rank == 2);
        CHECK(after_tight.plot_state.x_axis == 0);
        CHECK(after_tight.plot_state.series_axis == 1);
        CHECK(after_tight.plot_state.series_start == 3);
        CHECK(after_tight.plot_state.series_count == 2);
        CHECK(!after_tight.plot_state.range.full);
        CHECK_U64(after_tight.plot_state.range.start, 10);
        CHECK_U64(after_tight.plot_state.range.count, 20);
        const PlotData *limited = session->ensure_plot_data(error);
        CHECK(limited != nullptr);
        if (limited) CHECK(limited->state == ReadState::OverBudget);
        CHECK(session->stats().plot_builds == before_stats.plot_builds + 1);

        // Restore larger settings: same local curve state yields correct data.
        session->apply_settings(session->settings().plot.max_raw_points == 0
                                    ? default_settings()
                                    : default_settings());
        CHECK(session->dataset_view()->plot_state.series_start == 3);
        CHECK(session->dataset_view()->plot_state.series_count == 2);
        const PlotData *restored = session->ensure_plot_data(error);
        CHECK(restored != nullptr && restored->state == ReadState::Success);
        if (restored) {
            CHECK_U64(restored->series.size(), 2);
            CHECK_DOUBLE(restored->series[0].y[0], 10003.5);
            CHECK_DOUBLE(restored->series[1].y[5], 15004.5);
        }

        // Table matrix window local state preserved and revalidated.
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Table, error));
        RangeViewState rs = session->dataset_view()->range;
        rs.row_start = 10;
        rs.row_count = 90;
        rs.col_start = 5;
        rs.col_count = 40;
        CHECK(session->set_dataset_range(rs, error));
        CHECK_U64(session->dataset_view()->read.data.f64.size(), 3600);
        AppSettings tight_table = default_settings();
        tight_table.resource.max_read_elements = 100;
        session->apply_settings(tight_table);
        const DatasetViewState &tv = *session->dataset_view();
        CHECK_U64(tv.range.row_start, 10);
        CHECK_U64(tv.range.row_count, 90);
        CHECK_U64(tv.range.col_start, 5);
        CHECK_U64(tv.range.col_count, 40);
        CHECK(tv.plan.pre_state == ReadState::OverBudget);
        CHECK(!tv.read_attempted);
        session->apply_settings(default_settings());
        const DatasetViewState &tv2 = *session->dataset_view();
        CHECK(tv2.plan.pre_state == ReadState::Success);
        CHECK(tv2.read_attempted);
        CHECK_U64(tv2.read.data.f64.size(), 3600);

        // Cached view for another dataset preserves its local state across
        // apply_settings and is lazily revalidated when revisited.
        CHECK(session->navigate_to_path("/paged_int32", error));
        RangeViewState paged = session->dataset_view()->range;
        paged.start = 123;
        paged.page_size = 512;
        CHECK(session->set_dataset_range(paged, error));
        CHECK(session->navigate_to_path("/matrix_150x120_f64", error));
        session->apply_settings(default_settings());
        CHECK(session->navigate_to_path("/paged_int32", error));
        CHECK_U64(session->dataset_view()->range.start, 123);
        CHECK_U64(session->dataset_view()->range.page_size, 512);
        CHECK(session->dataset_view()->plan.pre_state == ReadState::Success);
        CHECK_U64(session->dataset_view()->plan.window.row_start, 123);
        CHECK_U64(session->dataset_view()->plan.window.row_count, 512);
        CHECK(session->dataset_view()->read_attempted);
    }
}

void test_plot_model() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    const AppSettings def = default_settings();

    // supports_plot_view covers Rank 1/2/3+ numeric datasets.
    {
        CHECK(supports_plot_view(make_plot_dataset_info(ValueKind::Float64, 100)));
        CHECK(supports_plot_view(make_dataset_info(make_float_type(4), make_simple_space({3, 4}))));
        CHECK(supports_plot_view(make_dataset_info(make_int_type(4, true),
                                                    make_simple_space({2, 3, 4, 5}))));
        CHECK(!supports_plot_view(make_dataset_info(make_float_type(8), make_scalar_space())));
        CHECK(!supports_plot_view(make_dataset_info(make_string_type(8, true),
                                                     make_simple_space({4}))));
        CHECK(!supports_plot_view(make_plot_dataset_info(ValueKind::Float32, 0)));
        auto blocked = make_plot_dataset_info(ValueKind::Float32, 10);
        blocked.content_read_blocked = true;
        CHECK(!supports_plot_view(blocked));
    }

    // Default states / directions / axis updates.
    {
        const auto one = make_plot_dataset_info(ValueKind::Float64, 100);
        const auto s1 = default_plot_state(one);
        CHECK(s1.rank == 1);
        CHECK(s1.x_axis == -1 && s1.series_axis == -1);
        CHECK(s1.series_count == 1);

        const auto two = make_dataset_info(make_float_type(4), make_simple_space({3, 5}));
        PlotViewState s2 = default_plot_state(two);
        CHECK(s2.rank == 2);
        CHECK(s2.x_axis == 1 && s2.series_axis == 0);
        CHECK(s2.series_start == 0 && s2.series_count == 1);
        CHECK(plot_direction_for(s2, 2) == PlotDirection::ByRow);
        set_plot_direction(s2, 2, PlotDirection::ByColumn);
        CHECK(s2.x_axis == 0 && s2.series_axis == 1);
        CHECK(plot_direction_for(s2, 2) == PlotDirection::ByColumn);
        set_plot_direction(s2, 2, PlotDirection::ByRow);
        CHECK(s2.x_axis == 1 && s2.series_axis == 0);

        const auto four = make_dataset_info(make_float_type(4), make_simple_space({2, 3, 4, 5}));
        PlotViewState s4 = default_plot_state(four);
        CHECK(s4.rank == 4 && s4.x_axis == 3 && s4.series_axis == 2);
        CHECK(s4.fixed.size() == 4 && s4.fixed[0] == 0 && s4.fixed[1] == 0);
        s4.fixed[0] = 1;
        s4.fixed[1] = 2;
        s4.range.full = false;
        s4.range.start = 1;
        s4.range.count = 4;
        s4.series_start = 1;
        s4.series_count = 2;
        std::string axis_error;
        CHECK(update_plot_axes(s4, four.space, 1, 3, axis_error, def));
        CHECK(s4.x_axis == 1 && s4.series_axis == 3);
        CHECK(s4.fixed.size() == 4);
        CHECK_U64(s4.fixed[0], 1); // remained fixed -> preserved
        CHECK_U64(s4.fixed[2], 0); // old series axis becomes fixed -> reset
        // Both axes changed -> x range reset; series axis changed -> one curve.
        CHECK(s4.range.full);
        CHECK(s4.series_start == 0 && s4.series_count == 1);

        s4.range.full = false;
        s4.range.start = 1;
        s4.range.count = 2;
        s4.series_start = 1;
        s4.series_count = 3;
        CHECK(update_plot_axes(s4, four.space, 1, 2, axis_error, def));
        CHECK(s4.x_axis == 1 && s4.series_axis == 2);
        CHECK(!s4.range.full);
        CHECK_U64(s4.range.start, 1);
        CHECK_U64(s4.range.count, 2);
        CHECK(s4.series_start == 0 && s4.series_count == 1);
        CHECK_U64(s4.fixed[0], 1);
        CHECK_U64(s4.fixed[3], 0); // old series axis reset

        CHECK(!update_plot_axes(s4, four.space, 2, 2, axis_error, def));
        CHECK(!axis_error.empty());
        CHECK(!update_plot_axes(s4, four.space, -1, 2, axis_error, def));
        CHECK(!update_plot_axes(s4, four.space, 0, 4, axis_error, def));
    }

    // Rank 1 planning: budgets, local range validation, chunking, Min-Max.
    {
        const auto info = make_plot_dataset_info(ValueKind::Float64, 5000);
        PlotViewState state = default_plot_state(info);
        PlotPlan full = plan_plot_data(info, state, def);
        CHECK(full.state == ReadState::Success);
        CHECK(full.rank == 1);
        CHECK_U64(full.source_start, 0);
        CHECK_U64(full.source_count, 5000);
        CHECK_U64(full.series_count, 1);
        CHECK(full.series_plans.size() == 1);
        CHECK_TEXT(full.series_plans[0].label, "曲线");
        CHECK_U64(full.plot_budget, 0); // raw unlimited default
        CHECK_U64(full.chunk_elements, 8192);

        AppSettings s = def;
        s.plot.max_raw_points = 100;
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget);
        s = def;
        s.plot.max_total_points = 50;
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget);
        s = def;
        s.plot.max_raw_points = 5000;
        s.plot.max_total_points = 5000;
        const PlotPlan bounded = plan_plot_data(info, state, s);
        CHECK(bounded.state == ReadState::Success);
        CHECK_U64(bounded.plot_budget, 5000);

        AppSettings read_s = def;
        read_s.resource.max_read_elements = 17;
        CHECK_U64(plan_plot_data(info, state, read_s).chunk_elements, 17);
        read_s.resource.max_read_elements = 0;
        read_s.resource.max_read_bytes = 0;
        CHECK_U64(plan_plot_data(info, state, read_s).chunk_elements, 0);
        read_s.resource.max_read_elements = 0;
        read_s.resource.max_read_bytes = 80; // 80/8 = 10 elements
        CHECK_U64(plan_plot_data(info, state, read_s).chunk_elements, 10);
        read_s.resource.max_read_bytes = 4; // < type size 8
        CHECK(plan_plot_data(info, state, read_s).state == ReadState::OverBudget);

        state.range.full = false;
        state.range.start = 100;
        state.range.count = 50;
        const PlotPlan local = plan_plot_data(info, state, def);
        CHECK(local.state == ReadState::Success);
        CHECK(!local.range_full);
        CHECK_U64(local.source_start, 100);
        CHECK_U64(local.source_count, 50);
        state.range.start = 4950;
        state.range.count = 100;
        const PlotPlan clamped = plan_plot_data(info, state, def);
        CHECK(clamped.state == ReadState::Success);
        CHECK_U64(clamped.source_start, 4950);
        CHECK_U64(clamped.source_count, 50);
        state.range.count = 0;
        CHECK(plan_plot_data(info, state, def).state == ReadState::InvalidRange);
        state.range.count = 10;
        state.range.start = 5000;
        CHECK(plan_plot_data(info, state, def).state == ReadState::InvalidRange);
        state.range.start = UINT64_MAX;
        CHECK(plan_plot_data(info, state, def).state == ReadState::InvalidRange);

        // Min-Max target is a total output budget.
        PlotViewState mm = default_plot_state(info);
        mm.options.minmax_enabled = true;
        AppSettings mm_s = def;
        mm_s.plot.minmax_target_points = 100;
        const PlotPlan mm_plan = plan_plot_data(info, mm, mm_s);
        CHECK(mm_plan.state == ReadState::Success);
        CHECK(mm_plan.minmax);
        CHECK_U64(mm_plan.series_plans[0].bucket_count, 50);
        CHECK_U64(mm_plan.plot_budget, 100);
        mm_s.plot.minmax_target_points = 0;
        const PlotPlan unlimited_mm = plan_plot_data(info, mm, mm_s);
        CHECK(unlimited_mm.state == ReadState::Success);
        CHECK_U64(unlimited_mm.series_plans[0].bucket_count, 5000);
        CHECK_U64(unlimited_mm.plot_budget, 0);
        mm_s.plot.minmax_target_points = 1;
        CHECK(plan_plot_data(info, mm, mm_s).state == ReadState::InvalidRange);
        mm_s.plot.minmax_target_points = 0;
        mm_s.plot.max_total_points = 300;
        const PlotPlan capped_mm = plan_plot_data(info, mm, mm_s);
        CHECK(capped_mm.state == ReadState::Success);
        CHECK_U64(capped_mm.series_plans[0].bucket_count, 150);
        CHECK_U64(capped_mm.plot_budget, 300);
        mm_s = def;
        mm_s.plot.minmax_target_points = 8;
        mm_s.plot.max_total_points = 8;
        CHECK_U64(plan_plot_data(info, mm, mm_s).plot_budget, 8);
    }

    // Rank 2 planning: directions, curves, budgets and single rectangle reads.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({10, 20}));
        PlotViewState state = default_plot_state(info);
        PlotPlan plan = plan_plot_data(info, state, def);
        CHECK(plan.state == ReadState::Success);
        CHECK(plan.rank == 2 && plan.x_axis == 1 && plan.series_axis == 0);
        CHECK_U64(plan.source_count, 20);
        CHECK_U64(plan.series_total, 10);
        CHECK_U64(plan.series_count, 1);
        CHECK_U64(plan.total_source_elements, 20);
        CHECK(plan.series_plans.size() == 1);
        CHECK_TEXT(plan.series_plans[0].label, "行 0");
        CHECK_U64(plan.chunk_elements, 8192);

        set_plot_direction(state, 2, PlotDirection::ByColumn);
        state.range.full = false;
        state.range.start = 2;
        state.range.count = 7;
        state.series_start = 3;
        state.series_count = 4;
        plan = plan_plot_data(info, state, def);
        CHECK(plan.state == ReadState::Success);
        CHECK(plan.x_axis == 0 && plan.series_axis == 1);
        CHECK_U64(plan.source_start, 2);
        CHECK_U64(plan.source_count, 7);
        CHECK_U64(plan.series_total, 20);
        CHECK_U64(plan.series_count, 4);
        CHECK_U64(plan.total_source_elements, 28);
        CHECK(plan.series_plans.size() == 4);
        CHECK_TEXT(plan.series_plans[0].label, "列 3");
        CHECK_TEXT(plan.series_plans[3].label, "列 6");
        CHECK_U64(plan.chunk_elements, 2048); // 8192 max cells / 4 curves

        PlotViewState clamp = state;
        clamp.series_start = 18;
        clamp.series_count = 10;
        const PlotPlan clamped = plan_plot_data(info, clamp, def);
        CHECK(clamped.state == ReadState::Success);
        CHECK_U64(clamped.series_count, 2);
        clamp.series_start = 20;
        CHECK(plan_plot_data(info, clamp, def).state == ReadState::InvalidRange);
        clamp.series_start = 0;
        clamp.series_count = 0;
        CHECK(plan_plot_data(info, clamp, def).state == ReadState::InvalidRange);

        AppSettings s = def;
        s.plot.max_curves = 3;
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget);
        s.plot.max_curves = 4;
        CHECK(plan_plot_data(info, state, s).state == ReadState::Success);
        s = def;
        s.plot.max_total_points = 27;
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget); // 28 total
        s.plot.max_total_points = 28;
        CHECK(plan_plot_data(info, state, s).state == ReadState::Success);
        s = def;
        s.plot.max_raw_points = 6;
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget);
        s.plot.max_raw_points = 7;
        CHECK(plan_plot_data(info, state, s).state == ReadState::Success);

        // Chunk cells = chunk_x * series_count <= max read cells.
        s = def;
        s.resource.max_read_elements = 20;
        CHECK_U64(plan_plot_data(info, state, s).chunk_elements, 5);
        s.resource.max_read_elements = 3;
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget);
        s = def;
        s.resource.max_read_elements = 0;
        s.resource.max_read_bytes = 8ull * 4 * 3; // 12 cells / 4 curves = 3 x
        CHECK_U64(plan_plot_data(info, state, s).chunk_elements, 3);
        s.resource.max_read_bytes = 16; // 2 cells < 4 curves
        CHECK(plan_plot_data(info, state, s).state == ReadState::OverBudget);

        // Min-Max total target shared across four curves (source x count 20).
        PlotViewState mm = state;
        mm.range = PlotRangeRequest{}; // full x range along row axis = 20
        mm.options.minmax_enabled = true;
        AppSettings mm_s = def;
        mm_s.plot.minmax_target_points = 100;
        const PlotPlan mm_plan = plan_plot_data(info, mm, mm_s);
        CHECK(mm_plan.state == ReadState::Success);
        CHECK_U64(mm_plan.source_count, 10); // ByColumn: x=axis0 (10 rows)
        CHECK_U64(mm_plan.series_plans.size(), 4);
        for (const auto &sp : mm_plan.series_plans) CHECK_U64(sp.bucket_count, 10);
        CHECK_U64(mm_plan.plot_budget, 100);
        mm_s.plot.minmax_target_points = 8;
        const PlotPlan exact = plan_plot_data(info, mm, mm_s);
        CHECK(exact.state == ReadState::Success);
        for (const auto &sp : exact.series_plans) CHECK_U64(sp.bucket_count, 1);
        mm_s.plot.minmax_target_points = 7; // < 2*4
        CHECK(plan_plot_data(info, mm, mm_s).state == ReadState::OverBudget);
        mm_s.plot.minmax_target_points = 0;
        const PlotPlan mm_unlim = plan_plot_data(info, mm, mm_s);
        CHECK(mm_unlim.state == ReadState::Success);
        for (const auto &sp : mm_unlim.series_plans) CHECK_U64(sp.bucket_count, 10);
        CHECK_U64(mm_unlim.plot_budget, 0);
    }

    // Rank 3+ planning axes/fixed validation.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({2, 3, 4, 5}));
        PlotViewState state = default_plot_state(info);
        CHECK(state.rank == 4 && state.x_axis == 3 && state.series_axis == 2);
        state.series_start = 1;
        state.series_count = 2;
        state.range.full = false;
        state.range.start = 0;
        state.range.count = 5;
        state.fixed[0] = 1;
        PlotPlan plan = plan_plot_data(info, state, def);
        CHECK(plan.state == ReadState::Success);
        CHECK(plan.rank == 4);
        CHECK_U64(plan.source_start, 0);
        CHECK_U64(plan.source_count, 5);
        CHECK_U64(plan.series_total, 4);
        CHECK_U64(plan.series_count, 2);
        CHECK_U64(plan.total_source_elements, 10);
        CHECK(plan.series_plans.size() == 2);
        CHECK_TEXT(plan.series_plans[0].label, "Axis 2 = 1");
        CHECK_TEXT(plan.series_plans[1].label, "Axis 2 = 2");

        PlotViewState bad = state;
        bad.fixed[0] = 2; // dim 0 size 2
        CHECK(plan_plot_data(info, bad, def).state == ReadState::InvalidRange);
        bad = state;
        bad.series_start = 4;
        CHECK(plan_plot_data(info, bad, def).state == ReadState::InvalidRange);
        bad = state;
        bad.x_axis = 2; // same as series axis
        CHECK(plan_plot_data(info, bad, def).state == ReadState::InvalidRange);
        bad = state;
        bad.rank = 3;
        bad.shape = {2, 3, 4};
        CHECK(plan_plot_data(info, bad, def).state == ReadState::InvalidRange);
    }

    // Raw builder: Rank 2 multi-series extraction across chunks.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({3, 4}));
        PlotViewState state = default_plot_state(info);
        state.series_start = 1;
        state.series_count = 2;
        state.range.full = false;
        state.range.start = 1;
        state.range.count = 3;
        const PlotPlan plan = plan_plot_data(info, state, def);
        CHECK(plan.state == ReadState::Success);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        CHECK(builder.feed_chunk(make_f64_buffer({11.0, 21.0}), 1, error));
        CHECK(builder.feed_chunk(make_f64_buffer({12.0, 13.0, 22.0, 23.0}), 2, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.series.size(), 2);
        CHECK_TEXT(data.series[0].label, "行 1");
        CHECK_TEXT(data.series[1].label, "行 2");
        CHECK_U64(data.series[0].point_count(), 3);
        CHECK_U64(data.series[1].point_count(), 3);
        const std::vector<uint64_t> expected_idx = {1, 2, 3};
        const std::vector<double> expected0 = {11, 12, 13};
        const std::vector<double> expected1 = {21, 22, 23};
        for (size_t i = 0; i < 3; ++i) {
            CHECK_U64(data.series[0].source_indices[i], expected_idx[i]);
            CHECK_DOUBLE(data.series[0].x[i], static_cast<double>(expected_idx[i]));
            CHECK_DOUBLE(data.series[0].y[i], expected0[i]);
            CHECK_U64(data.series[1].source_indices[i], expected_idx[i]);
            CHECK_DOUBLE(data.series[1].y[i], expected1[i]);
        }
        CHECK_U64(data.point_count(), 6);
        CHECK_U64(data.finite_count, 6);
        CHECK_U64(data.elements_scanned, 6);
    }

    // Raw builder: Rank 3 strided extraction when x_axis < series_axis.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({4, 3, 5}));
        PlotViewState state = default_plot_state(info);
        std::string axis_error;
        // default x=2, series=1 -> set x=0, series=2 and fixed axis1=1.
        CHECK(update_plot_axes(state, info.space, 0, 2, axis_error, def));
        state.fixed[1] = 1;
        state.series_start = 0;
        state.series_count = 2;
        state.range.full = true;
        const PlotPlan plan = plan_plot_data(info, state, def);
        CHECK(plan.state == ReadState::Success);
        CHECK(plan.rank == 3 && plan.x_axis == 0 && plan.series_axis == 2);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        // original dims [x, fixed, series]; counts [4,1,2]; flat = x*2 + s.
        std::vector<double> chunk;
        for (uint64_t x = 0; x < 4; ++x) {
            for (uint64_t s = 0; s < 2; ++s) {
                chunk.push_back(static_cast<double>(x * 100 + 10 + s));
            }
        }
        CHECK(builder.feed_chunk(make_f64_buffer(chunk), 4, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.series.size(), 2);
        for (uint64_t x = 0; x < 4; ++x) {
            CHECK_U64(data.series[0].source_indices[x], x);
            CHECK_DOUBLE(data.series[0].y[x], static_cast<double>(x * 100 + 10));
            CHECK_DOUBLE(data.series[1].y[x], static_cast<double>(x * 100 + 11));
        }
    }

    // Raw builder details: 1D local indices, nonfinite flags, precision.
    {
        const auto info = make_plot_dataset_info(ValueKind::Float64, 20);
        PlotViewState state = default_plot_state(info);
        state.range.full = false;
        state.range.start = 10;
        state.range.count = 4;
        const PlotPlan plan = plan_plot_data(info, state, def);
        CHECK(plan.state == ReadState::Success);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        const auto chunk1 = make_f64_buffer({1.5, std::numeric_limits<double>::quiet_NaN()});
        const auto chunk2 = make_f64_buffer({std::numeric_limits<double>::infinity(),
                                             -std::numeric_limits<double>::infinity()});
        CHECK(builder.feed_chunk(chunk1, 2, error));
        CHECK(builder.feed_chunk(chunk2, 2, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.series.size(), 1);
        const auto &s = data.series[0];
        CHECK_U64(s.point_count(), 4);
        CHECK_DOUBLE(s.x[0], 10.0);
        CHECK_DOUBLE(s.x[3], 13.0);
        CHECK_U64(s.source_indices[0], 10);
        CHECK_U64(s.source_indices[3], 13);
        CHECK_DOUBLE(s.y[0], 1.5);
        CHECK(std::isnan(s.y[1]));
        CHECK(std::isnan(s.y[2]));
        CHECK(std::isnan(s.y[3]));
        CHECK(s.point_flags[0] == static_cast<uint8_t>(PlotPointFlag::Finite));
        CHECK(s.point_flags[1] == static_cast<uint8_t>(PlotPointFlag::NaN));
        CHECK(s.point_flags[2] == static_cast<uint8_t>(PlotPointFlag::PosInf));
        CHECK(s.point_flags[3] == static_cast<uint8_t>(PlotPointFlag::NegInf));
        CHECK_U64(s.finite_count, 1);
        CHECK_U64(s.nan_count, 1);
        CHECK_U64(s.pos_inf_count, 1);
        CHECK_U64(s.neg_inf_count, 1);
        CHECK_U64(data.finite_count, 1);
        CHECK_U64(data.elements_scanned, 4);

        PlotDataBuilder rejected(plan, ValueKind::Float64);
        CHECK(!rejected.feed_chunk(make_i64_buffer({1, 2}), 2, error));
        CHECK(!error.empty());
        PlotDataBuilder wrong_size(plan, ValueKind::Float64);
        CHECK(!wrong_size.feed_chunk(make_f64_buffer({1.0}), 2, error));
        PlotDataBuilder too_many(plan, ValueKind::Float64);
        CHECK(!too_many.feed_chunk(make_f64_buffer({1, 2, 3, 4, 5}), 5, error));
        PlotDataBuilder incomplete(plan, ValueKind::Float64);
        CHECK(incomplete.feed_chunk(chunk1, 2, error));
        const PlotData partial = incomplete.finish();
        CHECK(partial.state == ReadState::Error);
        CHECK_U64(partial.point_count(), 0);

        // Integer precision flags and exact indices beyond 2^53.
        const uint64_t exact_limit = uint64_t{1} << 53;
        const auto huge_info = make_dataset_info(make_int_type(8, true),
                                                 make_simple_space({exact_limit + 100}));
        PlotViewState huge_state = default_plot_state(huge_info);
        huge_state.range.full = false;
        huge_state.range.start = exact_limit - 1;
        huge_state.range.count = 3;
        const PlotPlan huge_plan = plan_plot_data(huge_info, huge_state, def);
        CHECK(huge_plan.state == ReadState::Success);
        PlotDataBuilder huge_builder(huge_plan, ValueKind::Int64);
        const int64_t max_exact = static_cast<int64_t>(exact_limit);
        CHECK(huge_builder.feed_chunk(
            make_i64_buffer({max_exact, max_exact + 1, max_exact + 2}), 3, error));
        const PlotData huge_data = huge_builder.finish();
        CHECK(huge_data.state == ReadState::Success);
        CHECK(huge_data.x_precision_lossy);
        CHECK(huge_data.y_precision_lossy);
        CHECK_U64(huge_data.series[0].source_indices[0], exact_limit - 1);
        CHECK_U64(huge_data.series[0].source_indices[1], exact_limit);
        CHECK_DOUBLE(huge_data.series[0].x[1], static_cast<double>(exact_limit));
        CHECK_DOUBLE(huge_data.series[0].x[2], static_cast<double>(exact_limit));
    }

    // Min-Max correctness: order, constant, non-divisible, odd budget, peaks,
    // NaN/Inf/all-nonfinite, uint64 exact comparison, multi-curve sharing.
    {
        const auto info = make_plot_dataset_info(ValueKind::Int64, 10);
        PlotViewState state = default_plot_state(info);
        state.options.minmax_enabled = true;
        AppSettings s = def;
        s.plot.minmax_target_points = 8; // 4 buckets: sizes 3,3,2,2
        const PlotPlan plan = plan_plot_data(info, state, s);
        CHECK(plan.state == ReadState::Success);
        CHECK_U64(plan.series_plans[0].bucket_count, 4);
        PlotDataBuilder builder(plan, ValueKind::Int64);
        std::string error;
        CHECK(builder.feed_chunk(make_i64_buffer({5, 10, 3, 0, 0}), 5, error));
        CHECK(builder.feed_chunk(make_i64_buffer({0, 9, 4, 7, 2}), 5, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK(data.minmax);
        CHECK(data.point_count() <= 8);
        CHECK_U64(data.point_count(), 7);
        const auto &ser = data.series[0];
        const std::vector<uint64_t> expected_idx = {1, 2, 3, 6, 7, 8, 9};
        const std::vector<double> expected_val = {10, 3, 0, 9, 4, 7, 2};
        for (size_t i = 0; i < expected_idx.size(); ++i) {
            CHECK_U64(ser.source_indices[i], expected_idx[i]);
            CHECK_DOUBLE(ser.x[i], static_cast<double>(expected_idx[i]));
            CHECK_DOUBLE(ser.y[i], expected_val[i]);
        }
        CHECK_U64(data.elements_scanned, 10);

        // Constant data -> one point per bucket, no duplicates.
        PlotViewState cstate = state;
        PlotDataBuilder cbuilder(plan, ValueKind::Int64);
        std::vector<int64_t> constant(10, 5);
        CHECK(cbuilder.feed_chunk(make_i64_buffer(constant), 10, error));
        const PlotData cdata = cbuilder.finish();
        CHECK_U64(cdata.point_count(), 4);
        for (size_t i = 0; i < cdata.point_count(); ++i) {
            CHECK_DOUBLE(cdata.series[0].y[i], 5.0);
        }
        (void)cstate;

        // Budget larger than data length -> single-element buckets.
        AppSettings small_s = def;
        small_s.plot.minmax_target_points = 8;
        const auto small_info = make_plot_dataset_info(ValueKind::Int64, 4);
        const PlotPlan small_plan =
            plan_plot_data(small_info, state, small_s);
        CHECK(small_plan.state == ReadState::Success);
        CHECK_U64(small_plan.series_plans[0].bucket_count, 4);
        PlotDataBuilder small_builder(small_plan, ValueKind::Int64);
        CHECK(small_builder.feed_chunk(make_i64_buffer({4, -1, 4, 9}), 4, error));
        const PlotData small_data = small_builder.finish();
        CHECK_U64(small_data.point_count(), 4);
        CHECK_DOUBLE(small_data.series[0].y[0], 4);
        CHECK_DOUBLE(small_data.series[0].y[1], -1);
        CHECK_DOUBLE(small_data.series[0].y[2], 4);
        CHECK_DOUBLE(small_data.series[0].y[3], 9);

        // Odd budget 5 -> 2 buckets -> at most 4 points.
        AppSettings odd_s = def;
        odd_s.plot.minmax_target_points = 5;
        const auto odd_info = make_plot_dataset_info(ValueKind::Float64, 100);
        const PlotPlan odd_plan = plan_plot_data(odd_info, state, odd_s);
        CHECK_U64(odd_plan.series_plans[0].bucket_count, 2);
        PlotDataBuilder odd_builder(odd_plan, ValueKind::Float64);
        std::vector<double> odd_values(100, 0.0);
        odd_values[10] = 500.0;
        odd_values[90] = -600.0;
        CHECK(odd_builder.feed_chunk(make_f64_buffer(odd_values), 100, error));
        const PlotData odd_data = odd_builder.finish();
        CHECK(odd_data.state == ReadState::Success);
        CHECK(odd_data.point_count() <= 4);
        CHECK(odd_data.point_count() <= 5);
    }

    // NaN / +/-Inf / all non-finite bucket / narrow peaks / integer exact compare.
    {
        const auto info = make_plot_dataset_info(ValueKind::Float64, 8);
        PlotViewState state = default_plot_state(info);
        state.options.minmax_enabled = true;
        AppSettings s = def;
        s.plot.minmax_target_points = 8; // 4 buckets of 2
        const PlotPlan plan = plan_plot_data(info, state, s);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        CHECK(builder.feed_chunk(make_f64_buffer({nan, nan, 5.0, nan, 1.0, inf, -inf, inf}),
                                 8, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.nan_count, 3);
        CHECK_U64(data.finite_count, 2);
        CHECK_U64(data.pos_inf_count, 2);
        CHECK_U64(data.neg_inf_count, 1);
        const auto &ser = data.series[0];
        CHECK_U64(ser.point_count(), 6);
        CHECK_U64(ser.source_indices[0], 0);
        CHECK(ser.point_flags[0] == static_cast<uint8_t>(PlotPointFlag::NaN));
        CHECK_U64(ser.source_indices[1], 2);
        CHECK_DOUBLE(ser.y[1], 5.0);
        CHECK_U64(ser.source_indices[2], 4);
        CHECK_DOUBLE(ser.y[2], 1.0);
        CHECK_U64(ser.source_indices[3], 5);
        CHECK(ser.point_flags[3] == static_cast<uint8_t>(PlotPointFlag::PosInf));
        CHECK_U64(ser.source_indices[4], 6);
        CHECK(ser.point_flags[4] == static_cast<uint8_t>(PlotPointFlag::NegInf));
        CHECK_U64(ser.source_indices[5], 7);
        CHECK(ser.point_flags[5] == static_cast<uint8_t>(PlotPointFlag::PosInf));

        // Narrow peaks preserved.
        const auto peak_info = make_plot_dataset_info(ValueKind::Float32, 2000);
        AppSettings peak_s = def;
        peak_s.plot.minmax_target_points = 100;
        const PlotPlan peak_plan = plan_plot_data(peak_info, state, peak_s);
        std::vector<float> peaks(2000, 0.0f);
        peaks[123] = 1000.0f;
        peaks[124] = -800.0f;
        peaks[501] = 650.0f;
        peaks[1999] = 42.0f;
        PlotDataBuilder peak_builder(peak_plan, ValueKind::Float32);
        CHECK(peak_builder.feed_chunk(make_f32_buffer(peaks), 2000, error));
        const PlotData peak_data = peak_builder.finish();
        CHECK(peak_data.state == ReadState::Success);
        CHECK(peak_data.point_count() <= 100);
        bool saw123 = false, saw124 = false, saw1999 = false;
        for (size_t i = 0; i < peak_data.point_count(); ++i) {
            const uint64_t idx = peak_data.series[0].source_indices[i];
            if (idx == 123) {
                saw123 = true;
                CHECK_DOUBLE(peak_data.series[0].y[i], 1000.0);
            }
            if (idx == 124) {
                saw124 = true;
                CHECK_DOUBLE(peak_data.series[0].y[i], -800.0);
            }
            if (idx == 1999) {
                saw1999 = true;
                CHECK_DOUBLE(peak_data.series[0].y[i], 42.0);
            }
        }
        CHECK(saw123 && saw124 && saw1999);

        // Exact uint64 comparison beyond double precision.
        const auto uinfo = make_plot_dataset_info(ValueKind::UInt64, 4);
        AppSettings us = def;
        us.plot.minmax_target_points = 2; // 1 bucket
        const PlotPlan uplan = plan_plot_data(uinfo, state, us);
        PlotDataBuilder ubuilder(uplan, ValueKind::UInt64);
        const uint64_t base = uint64_t{1} << 63;
        CHECK(ubuilder.feed_chunk(make_u64_buffer({base, base + 5, base + 2, base + 7}), 4,
                                  error));
        const PlotData udata = ubuilder.finish();
        CHECK(udata.state == ReadState::Success);
        CHECK_U64(udata.point_count(), 2);
        CHECK_U64(udata.series[0].source_indices[0], 0);
        CHECK_U64(udata.series[0].source_indices[1], 3);
        CHECK(udata.y_precision_lossy);
    }

    // Multi-curve Min-Max: shared total budget, each series preserves peaks.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({2, 8}));
        PlotViewState state = default_plot_state(info);
        state.series_count = 2;
        state.options.minmax_enabled = true;
        AppSettings s = def;
        s.plot.minmax_target_points = 8; // 4 per series -> 2 buckets each
        const PlotPlan plan = plan_plot_data(info, state, s);
        CHECK(plan.state == ReadState::Success);
        CHECK_U64(plan.plot_budget, 8);
        CHECK(plan.series_plans.size() == 2);
        CHECK_U64(plan.series_plans[0].bucket_count, 2);
        CHECK_U64(plan.series_plans[1].bucket_count, 2);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        std::vector<double> values = {0, 10, 0, 0, 0, 0, 0, -5,
                                      5, 0, 0, 0, 9, 0, 0, 3};
        CHECK(builder.feed_chunk(make_f64_buffer(values), 8, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.series.size(), 2);
        CHECK(data.point_count() <= 8);
        CHECK_U64(data.series[0].point_count(), 4);
        CHECK_U64(data.series[1].point_count(), 4);
        // Series 0 buckets: [0..3] max@1=10,min@0=0 ; [4..7] max@4=0,min@7=-5
        const std::vector<uint64_t> idx0 = {0, 1, 4, 7};
        const std::vector<double> val0 = {0, 10, 0, -5};
        for (size_t i = 0; i < idx0.size(); ++i) {
            CHECK_U64(data.series[0].source_indices[i], idx0[i]);
            CHECK_DOUBLE(data.series[0].y[i], val0[i]);
        }
        // Series 1 buckets: [5,0,0,0] max@0=5,min@1=0 ; [9,0,0,3] max@4=9,min@5=0
        const std::vector<uint64_t> idx1 = {0, 1, 4, 5};
        const std::vector<double> val1 = {5, 0, 9, 0};
        for (size_t i = 0; i < idx1.size(); ++i) {
            CHECK_U64(data.series[1].source_indices[i], idx1[i]);
            CHECK_DOUBLE(data.series[1].y[i], val1[i]);
        }
        CHECK_U64(data.elements_scanned, 16);
    }

    // Per-series NaN/Inf handling and multi-series bounds.
    {
        const auto info = make_dataset_info(make_float_type(8), make_simple_space({2, 4}));
        PlotViewState state = default_plot_state(info);
        state.series_count = 2;
        const PlotPlan plan = plan_plot_data(info, state, def);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        std::vector<double> values = {nan, nan, nan, nan, 1, 2, inf, -inf};
        CHECK(builder.feed_chunk(make_f64_buffer(values), 4, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.series[0].finite_count, 0);
        CHECK_U64(data.series[0].nan_count, 4);
        CHECK_U64(data.series[1].finite_count, 2);
        CHECK_U64(data.series[1].pos_inf_count, 1);
        CHECK_U64(data.series[1].neg_inf_count, 1);
        CHECK_U64(data.finite_count, 2);
        CHECK(data.nan_count == 4 && data.pos_inf_count == 1 && data.neg_inf_count == 1);
        const PlotBounds b = plot_bounds(data);
        CHECK(b.has_finite_y);
        CHECK_DOUBLE(b.x_min, 0.0);
        CHECK_DOUBLE(b.x_max, 3.0);
        CHECK_DOUBLE(b.y_min, 1.0);
        CHECK_DOUBLE(b.y_max, 2.0);

        PlotData all_nan;
        PlotSeries s0;
        s0.x = {0, 1};
        s0.y = {nan, nan};
        all_nan.series.push_back(s0);
        const PlotBounds nb = plot_bounds(all_nan);
        CHECK(!nb.has_finite_y);
        CHECK_DOUBLE(nb.y_min, -1.0);
        CHECK_DOUBLE(nb.y_max, 1.0);

        PlotData single;
        PlotSeries s1;
        s1.x = {5};
        s1.y = {3};
        single.series.push_back(s1);
        const PlotBounds sb = plot_bounds(single);
        CHECK_DOUBLE(sb.x_min, 4.5);
        CHECK_DOUBLE(sb.x_max, 5.5);
        CHECK(sb.y_min < 3.0 && sb.y_max > 3.0);
        CHECK(!format_plot_duration(0.001).empty());
        CHECK(!format_plot_duration(1234.0).empty());
    }
}

void test_plot_session_rank1_regression() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    using namespace h5b::doc;
    std::string error;

    // Small dataset: raw unlimited default, cache reuse, switches, local range.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.view_mode == DatasetViewMode::Table);
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        session->reset_stats();
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr && data->state == ReadState::Success);
        if (data) {
            CHECK_U64(data->rank, 1);
            CHECK_U64(data->series.size(), 1);
            const auto &s = data->series[0];
            CHECK_U64(s.point_count(), 10000);
            CHECK_U64(s.source_indices[0], 0);
            CHECK_U64(s.source_indices[9999], 9999);
            CHECK_DOUBLE(s.y[0], 0.0);
            const double expected_10 = std::sin(10 * 0.01) * 100.0 + 10 * 0.002;
            CHECK(std::fabs(s.y[10] - expected_10) < 1e-4);
            CHECK_U64(data->read_chunks, 2);
            CHECK_U64(data->read_executions, 2);
            CHECK_U64(data->plot_budget, 0);
        }
        const auto after_first = session->stats();
        CHECK_U64(after_first.plot_builds, 1);
        CHECK_U64(after_first.dataset_read_executions, 2);
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Table, error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        const auto after_hits = session->stats();
        CHECK_U64(after_hits.plot_builds, 1);
        CHECK_U64(after_hits.plot_cache_hits, 2);
        CHECK_U64(after_hits.dataset_read_executions, 2);

        PlotViewState state = default_plot_state(*view.info);
        state.range.full = false;
        state.range.start = 500;
        state.range.count = 25;
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *local = session->ensure_plot_data(error);
        CHECK(local != nullptr && local->state == ReadState::Success);
        if (local) {
            const auto &s = local->series[0];
            CHECK_U64(local->source_start, 500);
            CHECK_U64(local->source_count, 25);
            CHECK_U64(s.point_count(), 25);
            CHECK_DOUBLE(s.x[0], 500.0);
            CHECK_DOUBLE(s.x[24], 524.0);
            CHECK_U64(s.source_indices[0], 500);
            const double expected = std::sin(510 * 0.01) * 100.0 + 510 * 0.002;
            CHECK(std::fabs(s.y[10] - expected) < 1e-4);
        }
        CHECK_U64(session->stats().plot_builds, 2);

        state.range.start = 9990;
        state.range.count = 100;
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *clamped = session->ensure_plot_data(error);
        CHECK(clamped != nullptr && clamped->state == ReadState::Success);
        if (clamped) {
            CHECK_U64(clamped->source_start, 9990);
            CHECK_U64(clamped->source_count, 10);
            CHECK_U64(clamped->series[0].point_count(), 10);
        }

        auto before_invalid = session->stats();
        state.range.start = 20000;
        state.range.count = 10;
        CHECK(!session->set_plot_view_state(state, error));
        const PlotData *invalid = session->ensure_plot_data(error);
        CHECK(invalid != nullptr && invalid->state == ReadState::InvalidRange);
        CHECK_U64(session->stats().dataset_read_executions,
                  before_invalid.dataset_read_executions);

        // Over-budget raw via explicit settings; no read and no partial data.
        auto over_session = open_session_sample("plots.h5");
        AppSettings over_settings = default_settings();
        over_settings.plot.max_raw_points = 100;
        over_session->apply_settings(over_settings);
        CHECK(over_session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(over_session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        over_session->reset_stats();
        PlotViewState over = default_plot_state(*over_session->dataset_view()->info);
        CHECK(!over_session->set_plot_view_state(over, error));
        const PlotData *over_data = over_session->ensure_plot_data(error);
        CHECK(over_data != nullptr && over_data->state == ReadState::OverBudget);
        CHECK(over_data && over_data->message.find("降采样") != std::string::npos);
        CHECK_U64(over_session->stats().dataset_read_executions, 0);
    }

    // Peak, NaN/Inf, all-nonfinite, precision, single and chunked gzip samples.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_peak_2000_f32", error));
        PlotViewState mm = default_plot_state(*session->dataset_view()->info);
        mm.options.minmax_enabled = true;
        AppSettings mm_s = default_settings();
        mm_s.plot.minmax_target_points = 100;
        session->apply_settings(mm_s);
        CHECK(session->set_plot_view_state(mm, error));
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr && data->state == ReadState::Success);
        if (data) {
            CHECK(data->point_count() <= 100);
            bool saw123 = false, saw124 = false, saw501 = false, saw1999 = false;
            for (size_t i = 0; i < data->point_count(); ++i) {
                const auto &s = data->series[0];
                if (s.source_indices[i] == 123 && s.y[i] == 1000.0) saw123 = true;
                if (s.source_indices[i] == 124 && s.y[i] == -800.0) saw124 = true;
                if (s.source_indices[i] == 501 && s.y[i] == 650.0) saw501 = true;
                if (s.source_indices[i] == 1999 && s.y[i] == 42.0) saw1999 = true;
            }
            CHECK(saw123 && saw124 && saw501 && saw1999);
        }
    }
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_nan_inf_300_f64", error));
        PlotViewState raw = default_plot_state(*session->dataset_view()->info);
        CHECK(session->set_plot_view_state(raw, error));
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr && data->state == ReadState::Success);
        if (data) {
            const auto &s = data->series[0];
            CHECK_U64(data->finite_count, 295);
            CHECK_U64(data->nan_count, 2);
            CHECK_U64(data->pos_inf_count, 2);
            CHECK_U64(data->neg_inf_count, 1);
            CHECK(s.point_flags[10] == static_cast<uint8_t>(PlotPointFlag::NaN));
            CHECK(s.point_flags[20] == static_cast<uint8_t>(PlotPointFlag::PosInf));
            CHECK(s.point_flags[21] == static_cast<uint8_t>(PlotPointFlag::NegInf));
            CHECK(std::isnan(s.y[10]) && std::isnan(s.y[20]) && std::isnan(s.y[21]));
            CHECK(s.point_flags[299] == static_cast<uint8_t>(PlotPointFlag::PosInf));
            CHECK(std::isnan(s.y[299]));
        }
        CHECK(session->navigate_to_path("/plot_all_nonfinite_64_f64", error));
        PlotViewState all_raw = default_plot_state(*session->dataset_view()->info);
        CHECK(session->set_plot_view_state(all_raw, error));
        const PlotData *all = session->ensure_plot_data(error);
        CHECK(all != nullptr && all->state == ReadState::Success);
        if (all) {
            CHECK_U64(all->finite_count, 0);
            CHECK_U64(all->nan_count, 61);
            CHECK_U64(all->pos_inf_count, 2);
            CHECK_U64(all->neg_inf_count, 1);
            CHECK_U64(all->series[0].point_count(), 64);
        }
        PlotViewState all_mm = all_raw;
        all_mm.options.minmax_enabled = true;
        session->apply_settings([] {
            AppSettings s = default_settings();
            s.plot.minmax_target_points = 10;
            return s;
        }());
        CHECK(session->set_plot_view_state(all_mm, error));
        const PlotData *all_mm_data = session->ensure_plot_data(error);
        CHECK(all_mm_data != nullptr && all_mm_data->state == ReadState::Success);
        if (all_mm_data) {
            CHECK(all_mm_data->point_count() <= 10);
            CHECK_U64(all_mm_data->finite_count, 0);
            bool pos = false, neg = false, nanp = false;
            for (size_t i = 0; i < all_mm_data->point_count(); ++i) {
                const uint8_t f = all_mm_data->series[0].point_flags[i];
                if (f == static_cast<uint8_t>(PlotPointFlag::PosInf)) pos = true;
                if (f == static_cast<uint8_t>(PlotPointFlag::NegInf)) neg = true;
                if (f == static_cast<uint8_t>(PlotPointFlag::NaN)) nanp = true;
            }
            CHECK(pos && neg && nanp);
        }
    }
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_int64_precision_8", error));
        PlotViewState raw = default_plot_state(*session->dataset_view()->info);
        CHECK(session->set_plot_view_state(raw, error));
        const PlotData *prec = session->ensure_plot_data(error);
        CHECK(prec != nullptr && prec->state == ReadState::Success);
        if (prec) {
            const auto &s = prec->series[0];
            CHECK_U64(s.point_count(), 8);
            CHECK(prec->y_precision_lossy);
            CHECK(!prec->x_precision_lossy);
            CHECK_DOUBLE(s.y[0], static_cast<double>(uint64_t{1} << 53));
            CHECK_DOUBLE(s.y[0], s.y[1]); // 2^53 and 2^53+1 collapse in double
        }
        PlotViewState mm = raw;
        mm.options.minmax_enabled = true;
        AppSettings s = default_settings();
        s.plot.minmax_target_points = 4;
        session->apply_settings(s);
        CHECK(session->set_plot_view_state(mm, error));
        const PlotData *prec_mm = session->ensure_plot_data(error);
        CHECK(prec_mm != nullptr && prec_mm->state == ReadState::Success);
        if (prec_mm) {
            CHECK(prec_mm->y_precision_lossy);
            bool saw_max = false, saw_min = false;
            for (size_t i = 0; i < prec_mm->series[0].point_count(); ++i) {
                const uint64_t idx = prec_mm->series[0].source_indices[i];
                if (idx == 3) saw_max = true;
                if (idx == 5) saw_min = true;
            }
            CHECK(saw_max && saw_min);
        }
        CHECK(session->navigate_to_path("/plot_uint64_large_6", error));
        PlotViewState ur = default_plot_state(*session->dataset_view()->info);
        CHECK(session->set_plot_view_state(ur, error));
        const PlotData *uprec = session->ensure_plot_data(error);
        CHECK(uprec != nullptr && uprec->state == ReadState::Success);
        if (uprec) CHECK(uprec->y_precision_lossy);
        CHECK(session->navigate_to_path("/plot_single_point_f64", error));
        PlotViewState sp = default_plot_state(*session->dataset_view()->info);
        CHECK(session->set_plot_view_state(sp, error));
        const PlotData *single = session->ensure_plot_data(error);
        CHECK(single != nullptr && single->state == ReadState::Success);
        if (single) {
            CHECK_U64(single->series[0].point_count(), 1);
            CHECK_DOUBLE(single->series[0].y[0], 42.5);
        }
    }
    {
        auto session = open_session_sample("plots.h5");
        AppSettings chunk_s = default_settings();
        chunk_s.resource.max_read_elements = 4096;
        session->apply_settings(chunk_s);
        CHECK(session->navigate_to_path("/plot_chunked_gzip_20k_f64", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        session->reset_stats();
        PlotViewState raw = default_plot_state(*session->dataset_view()->info);
        CHECK(session->set_plot_view_state(raw, error));
        const PlotData *gz = session->ensure_plot_data(error);
        CHECK(gz != nullptr && gz->state == ReadState::Success);
        if (gz) {
            CHECK_U64(gz->series[0].point_count(), 20000);
            CHECK_U64(gz->read_chunks, 5);
            CHECK_U64(gz->read_executions, 5);
            CHECK_DOUBLE(gz->series[0].y[1234], 900.0);
            CHECK_DOUBLE(gz->series[0].y[18000], -950.0);
        }
        PlotViewState mm = raw;
        mm.options.minmax_enabled = true;
        AppSettings mm_s = chunk_s;
        mm_s.plot.minmax_target_points = 1000;
        session->apply_settings(mm_s);
        CHECK(session->set_plot_view_state(mm, error));
        const PlotData *gz_mm = session->ensure_plot_data(error);
        CHECK(gz_mm != nullptr && gz_mm->state == ReadState::Success);
        if (gz_mm) {
            CHECK(gz_mm->point_count() <= 1000);
            bool saw1234 = false, saw18000 = false;
            for (size_t i = 0; i < gz_mm->series[0].point_count(); ++i) {
                const auto &s = gz_mm->series[0];
                if (s.source_indices[i] == 1234 && s.y[i] == 900.0) saw1234 = true;
                if (s.source_indices[i] == 18000 && s.y[i] == -950.0) saw18000 = true;
            }
            CHECK(saw1234 && saw18000);
        }
    }

    // Shared cache behaviour: Dataset refresh/list/group settings invalidation.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().plot_builds, 1);
        CHECK(session->navigate_to_path("/plot_peak_2000_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().plot_builds, 2);

        auto before_refresh = session->stats();
        CHECK(session->refresh_location(error));
        CHECK(session->dataset_view()->view_mode == DatasetViewMode::Table);
        CHECK(session->dataset_view()->plot_state.range.full);
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        const auto after_refresh = session->stats();
        CHECK_U64(after_refresh.plot_builds, before_refresh.plot_builds + 1);
        CHECK_U64(after_refresh.listing_calls, before_refresh.listing_calls + 1);

        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        auto before_unrelated = session->stats();
        CHECK(session->ensure_plot_data(error) != nullptr);
        const auto after_unrelated = session->stats();
        CHECK_U64(after_unrelated.plot_builds, before_unrelated.plot_builds);
        CHECK_U64(after_unrelated.plot_cache_hits, before_unrelated.plot_cache_hits + 1);
        CHECK_U64(after_unrelated.dataset_read_executions,
                  before_unrelated.dataset_read_executions);

        CHECK(session->navigate_to_path("/", error));
        CHECK(session->refresh_location(error));
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        const auto before_rebuild = session->stats();
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK(session->stats().plot_builds >= before_rebuild.plot_builds + 1);
        CHECK(session->stats().dataset_read_executions >
              before_rebuild.dataset_read_executions);
    }

    // Plot cache bounded by entry limit and byte budget.
    {
        auto session = open_session_sample("plots.h5");
        AppSettings cache_s = default_settings();
        cache_s.plot.plot_cache_entries = 4;
        session->apply_settings(cache_s);
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        for (uint64_t i = 0; i < 10; ++i) {
            PlotViewState state = default_plot_state(*session->dataset_view()->info);
            state.range.full = false;
            state.range.start = i;
            state.range.count = 10;
            CHECK(session->set_plot_view_state(state, error));
            CHECK(session->ensure_plot_data(error) != nullptr);
        }
        CHECK(session->stats().plot_builds >= 10);
        CHECK(session->stats().plot_cache_evictions > 0);
        PlotViewState recent = default_plot_state(*session->dataset_view()->info);
        recent.range.full = false;
        recent.range.start = 9;
        recent.range.count = 10;
        CHECK(session->set_plot_view_state(recent, error));
        const auto before_recent = session->stats();
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().plot_cache_hits, before_recent.plot_cache_hits + 1);
    }
    {
        const std::string temp_path = "/tmp/h5b_h04_2_plot_bytes.h5";
        std::error_code ec;
        std::filesystem::remove(temp_path, ec);
        {
            hid_t file = H5Fcreate(temp_path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
            CHECK(file >= 0);
            if (file >= 0) {
                hsize_t dims[1] = {300000};
                hid_t space = H5Screate_simple(1, dims, nullptr);
                hid_t dset = H5Dcreate2(file, "/curve", H5T_NATIVE_FLOAT, space, H5P_DEFAULT,
                                        H5P_DEFAULT, H5P_DEFAULT);
                if (dset >= 0) {
                    std::vector<float> values(300000);
                    for (size_t i = 0; i < values.size(); ++i) {
                        values[i] = static_cast<float>(i % 100);
                    }
                    H5Dwrite(dset, H5T_NATIVE_FLOAT, H5S_ALL, H5S_ALL, H5P_DEFAULT,
                             values.data());
                    H5Dclose(dset);
                }
                H5Sclose(space);
                H5Fclose(file);
            }
        }
        {
            AppSettings bs = default_settings();
            bs.plot.plot_cache_bytes = 2 * 1024 * 1024; // two large raw entries exceed this
            auto result = FileSession::open(temp_path, bs);
            CHECK_MSG(result.ok(), "cannot open temp plot byte file: " + result.error());
            if (result.ok()) {
                auto session = result.take();
                CHECK(session->navigate_to_path("/curve", error));
                CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
                PlotViewState a = default_plot_state(*session->dataset_view()->info);
                a.range.full = false;
                a.range.start = 0;
                a.range.count = 250000;
                CHECK(session->set_plot_view_state(a, error));
                const PlotData *first = session->ensure_plot_data(error);
                CHECK(first != nullptr && first->state == ReadState::Success);
                if (first) CHECK(first->approximate_bytes() > 4ull * 1024 * 1024);
                PlotViewState b = a;
                b.range.start = 100;
                b.range.count = 250000;
                CHECK(session->set_plot_view_state(b, error));
                CHECK(session->ensure_plot_data(error) != nullptr);
                CHECK(session->stats().plot_cache_evictions > 0);
                const auto before = session->stats();
                CHECK(session->set_plot_view_state(a, error));
                CHECK(session->ensure_plot_data(error) != nullptr);
                CHECK_U64(session->stats().plot_builds, before.plot_builds + 1);
            }
        }
        std::filesystem::remove(temp_path, ec);
    }

    // Unsupported and handle release.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_zero_len", error));
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->dataset_view()->view_mode == DatasetViewMode::Table);
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
    }
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        {
            auto session = open_session_sample("plots.h5");
            CHECK(session->navigate_to_path("/plot_chunked_gzip_20k_f64", error));
            CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
            PlotViewState mm = default_plot_state(*session->dataset_view()->info);
            mm.options.minmax_enabled = true;
            CHECK(session->set_plot_view_state(mm, error));
            CHECK(session->ensure_plot_data(error) != nullptr);
        }
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }
}

void test_plot_session_matrix_and_nd() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    using namespace h5b::doc;
    std::string error;

    // Rank 2 rows/columns/multi-curve/local range and single rectangle read.
    {
        auto session = open_session_sample("ranges.h5");
        CHECK(session->navigate_to_path("/matrix_150x120_f64", error));
        DatasetViewState &view = *session->dataset_view();
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        session->reset_stats();
        const PlotData *by_row = session->ensure_plot_data(error);
        CHECK(by_row != nullptr && by_row->state == ReadState::Success);
        if (by_row) {
            CHECK(by_row->rank == 2 && by_row->x_axis == 1 && by_row->series_axis == 0);
            CHECK_U64(by_row->source_start, 0);
            CHECK_U64(by_row->source_count, 120);
            CHECK_U64(by_row->series_total, 150);
            CHECK_U64(by_row->series_count, 1);
            CHECK_U64(by_row->series.size(), 1);
            CHECK_TEXT(by_row->series[0].label, "行 0");
            CHECK_U64(by_row->series[0].source_indices[0], 0);
            CHECK_U64(by_row->series[0].source_indices[119], 119);
            CHECK_DOUBLE(by_row->series[0].y[0], 0.5);
            CHECK_DOUBLE(by_row->series[0].y[119], 119.5);
            CHECK_U64(by_row->read_chunks, 1);
            CHECK_U64(by_row->read_executions, 1);
        }
        CHECK_U64(session->stats().plot_builds, 1);
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().plot_builds, 1);
        CHECK_U64(session->stats().plot_cache_hits, 1);

        PlotViewState state = default_plot_state(*view.info);
        set_plot_direction(state, 2, PlotDirection::ByColumn);
        state.series_start = 3;
        state.series_count = 5;
        state.range.full = false;
        state.range.start = 20;
        state.range.count = 30;
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *by_col = session->ensure_plot_data(error);
        CHECK(by_col != nullptr && by_col->state == ReadState::Success);
        if (by_col) {
            CHECK(by_col->x_axis == 0 && by_col->series_axis == 1);
            CHECK_U64(by_col->source_start, 20);
            CHECK_U64(by_col->source_count, 30);
            CHECK_U64(by_col->series_count, 5);
            CHECK_U64(by_col->series.size(), 5);
            CHECK_TEXT(by_col->series[0].label, "列 3");
            CHECK_TEXT(by_col->series[4].label, "列 7");
            for (uint64_t i = 0; i < 5; ++i) {
                const auto &s = by_col->series[static_cast<size_t>(i)];
                CHECK_U64(s.source_indices[0], 20);
                CHECK_U64(s.source_indices[29], 49);
                CHECK_DOUBLE(s.y[0], 20 * 1000.0 + (3 + i) + 0.5);
                CHECK_DOUBLE(s.y[29], 49 * 1000.0 + (3 + i) + 0.5);
            }
            // Whole selected rectangle is read by one HDF5 call, not per curve.
            CHECK_U64(by_col->read_chunks, 1);
            CHECK_U64(by_col->read_executions, 1);
        }
        CHECK_U64(session->stats().plot_builds, 2);

        // Invalid series range / invalid local range explicitly rejected.
        PlotViewState bad = state;
        bad.series_start = 200;
        CHECK(!session->set_plot_view_state(bad, error));
        const PlotData *invalid = session->ensure_plot_data(error);
        CHECK(invalid != nullptr && invalid->state == ReadState::InvalidRange);
        auto before = session->stats();
        CHECK(!session->set_plot_view_state(bad, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().dataset_read_executions,
                  before.dataset_read_executions);

        bad = state;
        bad.series_count = 0;
        CHECK(!session->set_plot_view_state(bad, error));
        CHECK(session->ensure_plot_data(error)->state == ReadState::InvalidRange);

        // Clamp series count to the dimension end.
        PlotViewState clamp = state;
        clamp.series_start = 118;
        clamp.series_count = 10;
        CHECK(session->set_plot_view_state(clamp, error));
        const PlotData *clamped = session->ensure_plot_data(error);
        CHECK(clamped != nullptr && clamped->state == ReadState::Success);
        if (clamped) {
            CHECK_U64(clamped->series_count, 2);
            CHECK_TEXT(clamped->series[0].label, "列 118");
            CHECK_TEXT(clamped->series[1].label, "列 119");
        }

        // Local request covering whole x axis is marked range_full.
        PlotViewState whole = state;
        whole.range.start = 0;
        whole.range.count = 150;
        CHECK(session->set_plot_view_state(whole, error));
        const PlotData *whole_data = session->ensure_plot_data(error);
        CHECK(whole_data != nullptr && whole_data->state == ReadState::Success);
        if (whole_data) CHECK(whole_data->range_full);
    }

    // Rank 2 NaN/Inf and multi-curve Min-Max on h04_2 sample.
    {
        auto session = open_session_sample("h04_2.h5");
        CHECK(session->navigate_to_path("/matrix_nan_inf_3x4_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        PlotViewState state = default_plot_state(*session->dataset_view()->info);
        state.series_start = 0;
        state.series_count = 3; // all rows
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr && data->state == ReadState::Success);
        if (data) {
            CHECK_U64(data->series.size(), 3);
            const auto &r0 = data->series[0];
            CHECK(r0.point_flags[2] == static_cast<uint8_t>(PlotPointFlag::NaN));
            CHECK(std::isnan(r0.y[2]));
            const auto &r1 = data->series[1];
            CHECK(r1.point_flags[0] == static_cast<uint8_t>(PlotPointFlag::PosInf));
            CHECK(r1.point_flags[1] == static_cast<uint8_t>(PlotPointFlag::NegInf));
            CHECK(std::isnan(r1.y[0]) && std::isnan(r1.y[1]));
            CHECK_U64(data->pos_inf_count, 1);
            CHECK_U64(data->neg_inf_count, 1);
            CHECK_U64(data->nan_count, 1);
            CHECK_U64(data->finite_count, 9);
        }

        CHECK(session->navigate_to_path("/matrix_peaks_4x1000_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        PlotViewState peaks = default_plot_state(*session->dataset_view()->info);
        peaks.series_count = 4;
        peaks.options.minmax_enabled = true;
        AppSettings ps = default_settings();
        ps.plot.minmax_target_points = 400; // 100 per curve -> 50 buckets each
        session->apply_settings(ps);
        CHECK(session->set_plot_view_state(peaks, error));
        const PlotData *peak_data = session->ensure_plot_data(error);
        CHECK(peak_data != nullptr && peak_data->state == ReadState::Success);
        if (peak_data) {
            CHECK_U64(peak_data->series.size(), 4);
            CHECK(peak_data->point_count() <= 400);
            for (const auto &series : peak_data->series) {
                CHECK(series.point_count() <= 100);
                CHECK(series.point_count() >= 50);
            }
            auto has_point = [](const PlotSeries &s, uint64_t idx, double value) {
                for (size_t i = 0; i < s.point_count(); ++i) {
                    if (s.source_indices[i] == idx && s.y[i] == value) return true;
                }
                return false;
            };
            CHECK(has_point(peak_data->series[0], 123, 500.0));
            CHECK(has_point(peak_data->series[0], 777, -450.0));
            CHECK(has_point(peak_data->series[1], 250, 900.0));
            CHECK(has_point(peak_data->series[1], 900, -700.0));
            CHECK(has_point(peak_data->series[2], 500, 300.0));
            CHECK(has_point(peak_data->series[2], 999, 650.0));
            CHECK(has_point(peak_data->series[3], 650, 275.0));
            CHECK(has_point(peak_data->series[3], 651, -275.0));
            // NaN/+Inf in row 3 are preserved as gaps in its Min-Max output.
            bool nan_gap = false, inf_gap = false;
            for (size_t i = 0; i < peak_data->series[3].point_count(); ++i) {
                if (peak_data->series[3].point_flags[i] ==
                        static_cast<uint8_t>(PlotPointFlag::NaN))
                    nan_gap = true;
                if (peak_data->series[3].point_flags[i] ==
                        static_cast<uint8_t>(PlotPointFlag::PosInf))
                    inf_gap = true;
            }
            CHECK(nan_gap || peak_data->series[3].nan_count > 0);
            CHECK(peak_data->series[3].nan_count == 1);
            CHECK(peak_data->series[3].pos_inf_count == 1);
            (void)inf_gap;
        }
    }

    // Rank 3+ slices reused for multi-curve extraction and axis updates.
    {
        auto session = open_session_sample("ranges.h5");
        CHECK(session->navigate_to_path("/slice_4d_float32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        PlotViewState state = default_plot_state(*session->dataset_view()->info);
        CHECK(state.rank == 4 && state.x_axis == 3 && state.series_axis == 2);
        state.series_count = 4; // axes 2 size 5 -> series 0..3
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr && data->state == ReadState::Success);
        if (data) {
            CHECK_U64(data->series.size(), 4);
            for (uint64_t s = 0; s < 4; ++s) {
                const auto &ser = data->series[static_cast<size_t>(s)];
                CHECK_TEXT(ser.label, "Axis 2 = " + std::to_string(s));
                for (uint64_t x = 0; x < 6; ++x) {
                    CHECK_U64(ser.source_indices[x], x);
                    CHECK_DOUBLE(ser.y[x], static_cast<double>(s * 10 + x));
                }
            }
            CHECK_U64(data->fixed[0], 0);
            CHECK_U64(data->fixed[1], 0);
            CHECK_U64(data->read_chunks, 1);
        }

        // Change axes/fixed indices through reuse of slice axis state.
        PlotViewState next = state;
        std::string axis_error;
        CHECK(update_plot_axes(next, session->dataset_view()->info->space, 1, 3, axis_error,
                               session->settings()));
        CHECK(next.x_axis == 1 && next.series_axis == 3);
        next.fixed[0] = 2;
        next.fixed[2] = 4;
        next.series_start = 1;
        next.series_count = 2; // l = 1,2
        next.range.full = false;
        next.range.start = 1;
        next.range.count = 2; // j = 1,2
        CHECK(session->set_plot_view_state(next, error));
        const PlotData *next_data = session->ensure_plot_data(error);
        CHECK(next_data != nullptr && next_data->state == ReadState::Success);
        if (next_data) {
            CHECK(next_data->rank == 4 && next_data->x_axis == 1 && next_data->series_axis == 3);
            CHECK_U64(next_data->series.size(), 2);
            CHECK_TEXT(next_data->series[0].label, "Axis 3 = 1");
            CHECK_TEXT(next_data->series[1].label, "Axis 3 = 2");
            for (uint64_t si = 0; si < 2; ++si) {
                const auto &ser = next_data->series[static_cast<size_t>(si)];
                for (uint64_t xi = 0; xi < 2; ++xi) {
                    const uint64_t j = 1 + xi;
                    const uint64_t l = 1 + si;
                    const double expected = 2 * 1000.0 + j * 100.0 + 4 * 10.0 + l;
                    CHECK_U64(ser.source_indices[xi], j);
                    CHECK_DOUBLE(ser.y[xi], expected);
                }
            }
        }
    }
}

void test_heatmap_model_and_session() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    using namespace h5b::doc;
    std::string error;

    // Default state, support, planning, display grid and color range helpers.
    {
        HeatmapViewState hs = default_heatmap_state();
        CHECK(hs.auto_color_range);
        CHECK(hs.colormap == 4);
        const auto one = make_plot_dataset_info(ValueKind::Float32, 100);
        const auto two = make_dataset_info(make_float_type(4), make_simple_space({300, 200}));
        CHECK(!supports_heatmap_view(one));
        CHECK(supports_heatmap_view(two));
        CHECK(!supports_heatmap_view(
            make_dataset_info(make_string_type(8, true), make_simple_space({2, 2}))));

        AppSettings def = default_settings();
        RangeViewState range = default_range_state(two, def);
        range.row_count = 300;
        range.col_count = 200;
        const HeatmapPlan plan = plan_heatmap_data(two, range, def);
        CHECK(plan.state == ReadState::Success);
        CHECK_U64(plan.row_start, 0);
        CHECK_U64(plan.row_count, 300);
        CHECK_U64(plan.col_start, 0);
        CHECK_U64(plan.col_count, 200);
        CHECK_U64(plan.display_rows, 300);
        CHECK_U64(plan.display_cols, 200);
        CHECK_U64(plan.source_cells, 60000);
        // 8192 elements cap -> tile_cols = min(200,8192)=200, tile_rows=40.
        CHECK_U64(plan.tile_cols, 200);
        CHECK_U64(plan.tile_rows, 40);

        AppSettings small_display = def;
        small_display.plot.heatmap_max_rows = 100;
        small_display.plot.heatmap_max_cols = 80;
        const HeatmapPlan down = plan_heatmap_data(two, range, small_display);
        CHECK(down.state == ReadState::Success);
        CHECK_U64(down.display_rows, 100);
        CHECK_U64(down.display_cols, 80);

        // Row/col window clamping at edges and invalid zero window.
        RangeViewState edge = range;
        edge.row_start = 280;
        edge.row_count = 100;
        edge.col_start = 190;
        edge.col_count = 50;
        const HeatmapPlan edge_plan = plan_heatmap_data(two, edge, def);
        CHECK(edge_plan.state == ReadState::Success);
        CHECK_U64(edge_plan.row_count, 20);
        CHECK_U64(edge_plan.col_count, 10);
        RangeViewState zero = range;
        zero.row_count = 0;
        CHECK(plan_heatmap_data(two, zero, def).state == ReadState::InvalidRange);
        zero = range;
        zero.row_start = 300;
        CHECK(plan_heatmap_data(two, zero, def).state == ReadState::InvalidRange);
    }

    // Builder: exact values, NaN/Inf/mixed flags, block mean, sampling.
    {
        const auto info = make_dataset_info(make_float_type(4), make_simple_space({4, 6}));
        RangeViewState range = default_range_state(info);
        range.row_count = 4;
        range.col_count = 6;
        AppSettings def = default_settings();
        def.plot.heatmap_max_rows = 2;
        def.plot.heatmap_max_cols = 3;
        const HeatmapPlan plan = plan_heatmap_data(info, range, def);
        CHECK(plan.state == ReadState::Success);
        CHECK_U64(plan.display_rows, 2);
        CHECK_U64(plan.display_cols, 3);
        HeatmapDataBuilder builder(plan, ValueKind::Float32);
        std::string err;
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        // 4x6 values; each display cell covers 2x2 source cells.
        std::vector<float> values = {
            1, 2, 3, 4, nan, 6,
            5, 6, 7, 8, 9, 10,
            10, 20, inf, -inf, 30, 40,
            30, 40, 1, 2, 50, 60,
        };
        CHECK(builder.feed_chunk(make_f32_buffer(values), 0, 0, 4, 6, err));
        const HeatmapData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.display_rows, 2);
        CHECK_U64(data.display_cols, 3);
        CHECK_U64(data.source_cells, 24);
        CHECK_U64(data.finite_count, 21);
        CHECK_U64(data.nan_count, 1);
        CHECK_U64(data.pos_inf_count, 1);
        CHECK_U64(data.neg_inf_count, 1);
        // cell (0,0): rows0-1 cols0-1 => (1,2,5,6) mean 3.5
        CHECK_DOUBLE(data.values[0], 3.5);
        CHECK(data.flags[0] == static_cast<uint8_t>(HeatmapCellFlag::Finite));
        // cell (0,1): rows0-1 cols2-3 => (3,4,7,8) mean 5.5
        CHECK_DOUBLE(data.values[1], 5.5);
        // cell (0,2): rows0-1 cols4-5 => (nan,6,9,10) finite mean 25/3, mixed
        CHECK(std::fabs(data.values[2] - 25.0 / 3.0) < 1e-5);
        CHECK(data.flags[2] == static_cast<uint8_t>(HeatmapCellFlag::MixedNonFinite));
        // cell (1,0): rows2-3 cols0-1 => (10,20,30,40) mean 25
        CHECK_DOUBLE(data.values[3], 25.0);
        // cell (1,1): rows2-3 cols2-3 => (+Inf,-Inf,1,2) mean 1.5 mixed
        CHECK_DOUBLE(data.values[4], 1.5);
        CHECK(data.flags[4] == static_cast<uint8_t>(HeatmapCellFlag::MixedNonFinite));
        // cell (1,2): rows2-3 cols4-5 => (30,40,50,60) mean 45
        CHECK_DOUBLE(data.values[5], 45.0);
        CHECK_DOUBLE(data.auto_min, 1.0);
        CHECK_DOUBLE(data.auto_max, 60.0);

        HeatmapCellSample sample;
        CHECK(heatmap_sample_at(data, 0.0, 0.0, sample));
        CHECK_U64(sample.source_row, 0);
        CHECK_U64(sample.source_col, 0);
        CHECK_U64(sample.display_row, 0);
        CHECK_U64(sample.display_col, 0);
        CHECK_U64(sample.source_row_begin, 0);
        CHECK_U64(sample.source_row_end, 2);
        CHECK_U64(sample.source_col_end, 2);
        CHECK_DOUBLE(sample.value, 3.5);
        CHECK(heatmap_sample_at(data, 5.9, 3.9, sample));
        CHECK_U64(sample.source_row, 3);
        CHECK_U64(sample.source_col, 5);
        CHECK_U64(sample.display_row, 1);
        CHECK_U64(sample.display_col, 2);
        CHECK(!heatmap_sample_at(data, 6.0, 0.0, sample));
        CHECK(!heatmap_sample_at(data, -0.1, 0.0, sample));

        // Tile feeding split into chunks produces same result.
        HeatmapDataBuilder split(plan, ValueKind::Float32);
        CHECK(split.feed_chunk(make_f32_buffer({1, 2, 3, 4, nan, 6, 5, 6, 7, 8, 9, 10}), 0,
                               0, 2, 6, err));
        CHECK(split.feed_chunk(make_f32_buffer({10, 20, inf, -inf, 30, 40, 30, 40, 1, 2, 50, 60}),
                               2, 0, 2, 6, err));
        const HeatmapData split_data = split.finish();
        CHECK(split_data.state == ReadState::Success);
        CHECK_DOUBLE(split_data.values[0], 3.5);
        CHECK_DOUBLE(split_data.values[5], 45.0);
        CHECK_U64(split_data.finite_count, 21);

        // Incomplete / bad size / wrong kind errors.
        HeatmapDataBuilder bad_plan_builder(plan, ValueKind::Float64);
        CHECK(!bad_plan_builder.feed_chunk(make_f32_buffer(values), 0, 0, 4, 6, err));
        HeatmapDataBuilder incomplete(plan, ValueKind::Float32);
        CHECK(incomplete.feed_chunk(make_f32_buffer({1, 2, 3, 4, 5, 6}), 0, 0, 1, 6, err));
        const HeatmapData partial = incomplete.finish();
        CHECK(partial.state == ReadState::Error);
        CHECK(partial.values.empty());

        // Color range resolve: auto, manual valid/invalid, constant/all-nonfinite.
        HeatmapViewState view;
        double cmin = 0.0, cmax = 0.0;
        std::string color_err;
        CHECK(resolve_heatmap_color_range(data, view, cmin, cmax, color_err));
        CHECK_DOUBLE(cmin, 1.0);
        CHECK_DOUBLE(cmax, 60.0);

        {
            const auto cinfo =
                make_dataset_info(make_float_type(4), make_simple_space({1, 1}));
            RangeViewState crange = default_range_state(cinfo);
            crange.row_count = 1;
            crange.col_count = 1;
            AppSettings cs = default_settings();
            const HeatmapPlan cplan = plan_heatmap_data(cinfo, crange, cs);
            HeatmapDataBuilder cbuilder(cplan, ValueKind::Float32);
            std::string cerr;
            CHECK(cbuilder.feed_chunk(make_f32_buffer({5.0f}), 0, 0, 1, 1, cerr));
            const HeatmapData cdata = cbuilder.finish();
            CHECK(cdata.state == ReadState::Success);
            HeatmapViewState cv;
            CHECK(resolve_heatmap_color_range(cdata, cv, cmin, cmax, color_err));
            CHECK(cmin < 5.0 && cmax > 5.0);

            HeatmapDataBuilder nbuilder(cplan, ValueKind::Float32);
            CHECK(nbuilder.feed_chunk(
                make_f32_buffer({std::numeric_limits<float>::quiet_NaN()}), 0, 0, 1, 1, cerr));
            const HeatmapData ndata = nbuilder.finish();
            CHECK(ndata.state == ReadState::Success);
            CHECK_U64(ndata.finite_count, 0);
            CHECK(resolve_heatmap_color_range(ndata, cv, cmin, cmax, color_err));
            CHECK_DOUBLE(cmin, 0.0);
            CHECK_DOUBLE(cmax, 1.0);
        }
        view.auto_color_range = false;
        view.color_min = -10.0;
        view.color_max = 100.0;
        CHECK(resolve_heatmap_color_range(data, view, cmin, cmax, color_err));
        CHECK_DOUBLE(cmin, -10.0);
        CHECK_DOUBLE(cmax, 100.0);
        view.color_min = 10.0;
        view.color_max = 10.0;
        CHECK(!resolve_heatmap_color_range(data, view, cmin, cmax, color_err));
        CHECK(!color_err.empty());
        view.color_min = std::numeric_limits<double>::quiet_NaN();
        view.color_max = 10.0;
        CHECK(!resolve_heatmap_color_range(data, view, cmin, cmax, color_err));
    }

    // Session heatmap on existing matrix/ND slices, cache and table switch.
    {
        auto session = open_session_sample("ranges.h5");
        CHECK(session->navigate_to_path("/matrix_150x120_f64", error));
        DatasetViewState &view = *session->dataset_view();
        CHECK(supports_heatmap_view(*view.info));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
        session->reset_stats();
        const HeatmapData *data = session->ensure_heatmap_data(error);
        CHECK(data != nullptr && data->state == ReadState::Success);
        if (data) {
            CHECK_U64(data->row_count, 100);
            CHECK_U64(data->col_count, 50);
            CHECK_U64(data->display_rows, 100);
            CHECK_U64(data->display_cols, 50);
            CHECK_U64(data->values.size(), 5000);
            CHECK_DOUBLE(data->values[0], 0.5);
            CHECK_DOUBLE(data->values[1], 1.5);
            CHECK_DOUBLE(data->values[50], 1000.5);
            CHECK_DOUBLE(data->auto_min, 0.5);
            CHECK_DOUBLE(data->auto_max, 99 * 1000.0 + 49 + 0.5);
            CHECK_U64(data->read_chunks, 1);
            CHECK(data->read_executions <= 1); // may reuse the table's cached read
        }
        CHECK_U64(session->stats().heatmap_builds, 1);
        CHECK(session->ensure_heatmap_data(error) != nullptr);
        CHECK_U64(session->stats().heatmap_builds, 1);
        CHECK_U64(session->stats().heatmap_cache_hits, 1);

        // Color options do not rebuild HDF5 heatmap data.
        HeatmapViewState hv = default_heatmap_state();
        hv.auto_color_range = false;
        hv.color_min = 10.0;
        hv.color_max = 50.0;
        CHECK(session->set_heatmap_view_state(hv, error));
        CHECK(session->dataset_view()->heatmap.color_min == 10.0);
        CHECK(session->ensure_heatmap_data(error) != nullptr);
        CHECK_U64(session->stats().heatmap_builds, 1);
        hv.color_min = 50.0;
        hv.color_max = 10.0;
        CHECK(!session->set_heatmap_view_state(hv, error));
        CHECK(session->dataset_view()->heatmap.color_min == 10.0);
        HeatmapViewState bad_cmap = default_heatmap_state();
        bad_cmap.colormap = 999;
        CHECK(!session->set_heatmap_view_state(bad_cmap, error));
        CHECK(session->dataset_view()->heatmap.colormap == 4);

        // Window change in heatmap mode reuses H03 range UI/model, even when
        // the window exceeds the table's single-read budget.
        RangeViewState edge = session->dataset_view()->range;
        edge.row_start = 120;
        edge.row_count = 100;
        edge.col_start = 100;
        edge.col_count = 50;
        CHECK(session->set_dataset_range(edge, error));
        CHECK(session->dataset_view()->plan.pre_state == ReadState::Success);
        const HeatmapData *edge_data = session->ensure_heatmap_data(error);
        CHECK(edge_data != nullptr && edge_data->state == ReadState::Success);
        if (edge_data) {
            CHECK_U64(edge_data->row_start, 120);
            CHECK_U64(edge_data->row_count, 30);
            CHECK_U64(edge_data->col_start, 100);
            CHECK_U64(edge_data->col_count, 20);
            CHECK_U64(edge_data->display_rows, 30);
            CHECK_U64(edge_data->display_cols, 20);
            CHECK_DOUBLE(edge_data->values[0], 120 * 1000.0 + 100 + 0.5);
            CHECK_DOUBLE(edge_data->values[29 * 20 + 19], 149 * 1000.0 + 119 + 0.5);
        }
        // Switching back to table revalidates table plan/read for current range.
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Table, error));
        CHECK(session->dataset_view()->plan.pre_state == ReadState::Success);
        CHECK(session->dataset_view()->read_attempted);
        CHECK_U64(session->dataset_view()->range.row_count, 100);

        // ND slice heatmap: axes/fixed mapping.
        CHECK(session->navigate_to_path("/slice_4d_float32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
        const HeatmapData *slice_data = session->ensure_heatmap_data(error);
        CHECK(slice_data != nullptr && slice_data->state == ReadState::Success);
        if (slice_data) {
            CHECK_U64(slice_data->display_rows, 5); // axis2 size5
            CHECK_U64(slice_data->display_cols, 6); // axis3 size6
            for (uint64_t r = 0; r < 5; ++r) {
                for (uint64_t c = 0; c < 6; ++c) {
                    CHECK_DOUBLE(slice_data->values[r * 6 + c],
                                 static_cast<double>(r * 10 + c));
                }
            }
        }
        RangeViewState slice_range = session->dataset_view()->range;
        CHECK(slice_range.kind == RangeViewKind::SliceND);
        slice_range.x_axis = 1; // axis1 size4 columns
        slice_range.y_axis = 2; // axis2 size5 rows
        slice_range.fixed[0] = 2;
        slice_range.fixed[3] = 3;
        slice_range.row_count = 5;
        slice_range.col_count = 4;
        CHECK(session->set_dataset_range(slice_range, error));
        const HeatmapData *slice2 = session->ensure_heatmap_data(error);
        CHECK(slice2 != nullptr && slice2->state == ReadState::Success);
        if (slice2) {
            CHECK_U64(slice2->display_rows, 5);
            CHECK_U64(slice2->display_cols, 4);
            for (uint64_t r = 0; r < 5; ++r) {
                for (uint64_t c = 0; c < 4; ++c) {
                    const double expected = 2 * 1000.0 + c * 100.0 + r * 10.0 + 3;
                    CHECK_DOUBLE(slice2->values[r * 4 + c], expected);
                }
            }
        }

        // apply_settings preserves heatmap local axes/window/color state and
        // revalidates/rebuilds data under the new budgets.
        CHECK(session->navigate_to_path("/matrix_150x120_f64", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
        RangeViewState hm_range = session->dataset_view()->range;
        hm_range.row_start = 5;
        hm_range.row_count = 12;
        hm_range.col_start = 7;
        hm_range.col_count = 9;
        CHECK(session->set_dataset_range(hm_range, error));
        HeatmapViewState hm_view = default_heatmap_state();
        hm_view.auto_color_range = false;
        hm_view.color_min = 2.0;
        hm_view.color_max = 20000.0;
        hm_view.colormap = 5;
        CHECK(session->set_heatmap_view_state(hm_view, error));
        const HeatmapData *hm_before = session->ensure_heatmap_data(error);
        CHECK(hm_before != nullptr && hm_before->state == ReadState::Success);
        if (hm_before) {
            CHECK_DOUBLE(hm_before->values[0], 5 * 1000.0 + 7 + 0.5);
        }
        AppSettings tight = default_settings();
        tight.resource.max_read_bytes = 8; // one float64 element only
        tight.plot.heatmap_max_rows = 5;
        tight.plot.heatmap_max_cols = 6;
        session->apply_settings(tight);
        const DatasetViewState &hm_view_after = *session->dataset_view();
        CHECK(hm_view_after.view_mode == DatasetViewMode::Heatmap);
        CHECK_U64(hm_view_after.range.row_start, 5);
        CHECK_U64(hm_view_after.range.row_count, 12);
        CHECK_U64(hm_view_after.range.col_start, 7);
        CHECK_U64(hm_view_after.range.col_count, 9);
        CHECK(!hm_view_after.heatmap.auto_color_range);
        CHECK_DOUBLE(hm_view_after.heatmap.color_min, 2.0);
        CHECK_DOUBLE(hm_view_after.heatmap.color_max, 20000.0);
        CHECK(hm_view_after.heatmap.colormap == 5);
        const HeatmapData *hm_after = session->ensure_heatmap_data(error);
        CHECK(hm_after != nullptr && hm_after->state == ReadState::Success);
        if (hm_after) {
            // 12x9 window downsampled to 5x6 display grid, chunks fit budget 1 cell.
            CHECK_U64(hm_after->display_rows, 5);
            CHECK_U64(hm_after->display_cols, 6);
            CHECK(hm_after->read_chunks > 1);
        }
    }

    // Large matrix: chunked reads, display downsampling, special values, cache
    // budget entry eviction, refresh invalidation, handle release.
    {
        const std::string temp_path = "/tmp/h5b_h04_2_heatmap_large.h5";
        std::error_code ec;
        std::filesystem::remove(temp_path, ec);
        {
            hid_t file = H5Fcreate(temp_path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
            CHECK(file >= 0);
            if (file >= 0) {
                hsize_t dims[2] = {600, 800};
                hid_t space = H5Screate_simple(2, dims, nullptr);
                hid_t dset = H5Dcreate2(file, "/big", H5T_NATIVE_FLOAT, space, H5P_DEFAULT,
                                        H5P_DEFAULT, H5P_DEFAULT);
                if (dset >= 0) {
                    std::vector<float> values(600 * 800);
                    for (uint64_t r = 0; r < 600; ++r) {
                        for (uint64_t c = 0; c < 800; ++c) {
                            values[static_cast<size_t>(r * 800 + c)] =
                                static_cast<float>(r * 1000 + c);
                        }
                    }
                    // All-nonfinite display cell at rows [2,4) cols [2,4).
                    values[2 * 800 + 2] = std::numeric_limits<float>::quiet_NaN();
                    values[2 * 800 + 3] = std::numeric_limits<float>::infinity();
                    values[3 * 800 + 2] = -std::numeric_limits<float>::infinity();
                    values[3 * 800 + 3] = std::numeric_limits<float>::quiet_NaN();
                    H5Dwrite(dset, H5T_NATIVE_FLOAT, H5S_ALL, H5S_ALL, H5P_DEFAULT,
                             values.data());
                    H5Dclose(dset);
                }
                H5Sclose(space);
                H5Fclose(file);
            }
        }
        {
            auto result = FileSession::open(temp_path);
            CHECK_MSG(result.ok(), "cannot open temp heatmap file: " + result.error());
            if (result.ok()) {
                auto session = result.take();
                CHECK(session->navigate_to_path("/big", error));
                DatasetViewState &view = *session->dataset_view();
                CHECK(session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
                RangeViewState range = view.range;
                range.row_count = 600;
                range.col_count = 800;
                CHECK(session->set_dataset_range(range, error));
                session->reset_stats();
                const HeatmapData *data = session->ensure_heatmap_data(error);
                CHECK(data != nullptr && data->state == ReadState::Success);
                if (data) {
                    CHECK_U64(data->row_count, 600);
                    CHECK_U64(data->col_count, 800);
                    CHECK_U64(data->display_rows, 512);
                    CHECK_U64(data->display_cols, 512);
                    CHECK_U64(data->source_cells, 480000);
                    CHECK_U64(data->read_chunks, 60); // tile_rows 10, tile_cols 800
                    CHECK_U64(data->read_executions, 60);
                    // display cell (0,0) covers source rows [0,2), cols [0,2):
                    // 0,1,1000,1001 -> mean 500.5
                    CHECK_DOUBLE(data->values[0], 500.5);
                    CHECK(data->flags[0] == static_cast<uint8_t>(HeatmapCellFlag::Finite));
                    // display cell (1,1) covers rows [2,4), cols [2,4) -> NaN priority
                    CHECK(data->flags[1 * 512 + 1] ==
                          static_cast<uint8_t>(HeatmapCellFlag::NaN));
                    CHECK(std::isnan(data->values[1 * 512 + 1]));
                    // cell (0,2) covers rows[0,2) cols[4,6) normal finite
                    CHECK_DOUBLE(data->values[2], (4 + 5 + 1004 + 1005) / 4.0);
                    CHECK_U64(data->nan_count, 2);
                    CHECK_U64(data->pos_inf_count, 1);
                    CHECK_U64(data->neg_inf_count, 1);

                    HeatmapCellSample sample;
                    CHECK(heatmap_sample_at(*data, 0.5, 0.5, sample));
                    CHECK_U64(sample.source_row, 0);
                    CHECK_U64(sample.source_col, 0);
                    CHECK_U64(sample.source_row_begin, 0);
                    CHECK_U64(sample.source_row_end, 2);
                    CHECK_U64(sample.source_col_end, 2);
                    CHECK_DOUBLE(sample.value, 500.5);
                    CHECK(heatmap_sample_at(*data, 799.5, 599.5, sample));
                    CHECK_U64(sample.source_row, 599);
                    CHECK_U64(sample.source_col, 799);
                    CHECK_U64(sample.display_row, 511);
                    CHECK_U64(sample.display_col, 511);
                    CHECK_U64(sample.source_row_begin, 599);
                    CHECK_U64(sample.source_row_end, 600);
                    CHECK_U64(sample.source_col_begin, 799);
                    CHECK_U64(sample.source_col_end, 800);
                    // Coordinates in original axis space are offset by window start.
                }
                CHECK_U64(session->stats().heatmap_builds, 1);
                CHECK(session->ensure_heatmap_data(error) != nullptr);
                CHECK_U64(session->stats().heatmap_builds, 1);
                CHECK_U64(session->stats().heatmap_cache_hits, 1);

                // Refresh invalidates cached heatmap data for this dataset.
                CHECK(session->refresh_location(error));
                CHECK(session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
                CHECK(session->ensure_heatmap_data(error) != nullptr);
                CHECK_U64(session->stats().heatmap_builds, 2);

                // Entry-budget eviction with small cache capacity.
                AppSettings cs = session->settings();
                cs.plot.plot_cache_entries = 1;
                session->apply_settings(cs);
                RangeViewState r2 = session->dataset_view()->range;
                r2.row_count = 100;
                r2.col_count = 100;
                CHECK(session->set_dataset_range(r2, error));
                CHECK(session->ensure_heatmap_data(error) != nullptr);
                r2.row_count = 200;
                CHECK(session->set_dataset_range(r2, error));
                CHECK(session->ensure_heatmap_data(error) != nullptr);
                CHECK(session->stats().heatmap_cache_evictions > 0);
            }
        }
        std::filesystem::remove(temp_path, ec);
    }
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        {
            auto session = open_session_sample("ranges.h5");
            CHECK(session->navigate_to_path("/slice_4d_float32", error));
            CHECK(session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
            CHECK(session->ensure_heatmap_data(error) != nullptr);
        }
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }
}


void test_array_model() {
    using namespace h5b::core;
    using namespace h5b::viewer;

    // Checked helpers: layout validation, offsets and flat indexing.
    {
        TypeInfo i32 = make_int_type(4, true);
        CHECK(supported_value_kind(i32).has_value());
        TypeInfo arr = make_array_type(i32, {3});
        uint64_t vpe = 0;
        CHECK(array_values_per_element(arr, vpe));
        CHECK_U64(vpe, 3);
        CHECK(arr.size_known && arr.size == 12);
        uint64_t offset = 0;
        CHECK(array_element_byte_offset(arr, 2, offset));
        CHECK_U64(offset, 8);
        CHECK(!array_element_byte_offset(arr, 3, offset));
        uint64_t flat = 0;
        CHECK(value_flat_index(arr, 5, 2, flat));
        CHECK_U64(flat, 17);
        CHECK(!value_flat_index(arr, 5, 3, flat));
        CHECK(!value_flat_index(arr, UINT64_MAX, 2, flat));
        TypeInfo scalar = make_int_type(4, true);
        CHECK(type_values_per_record(scalar, vpe));
        CHECK_U64(vpe, 1);
        CHECK(value_flat_index(scalar, 9, 0, flat));
        CHECK_U64(flat, 9);
        CHECK(!value_flat_index(scalar, 9, 1, flat));
        CHECK(!supported_value_kind(arr).has_value());

        uint64_t bad = 0;
        TypeInfo not_array = make_int_type(4, true);
        CHECK(!array_values_per_element(not_array, bad));
        TypeInfo truncated = arr;
        truncated.truncated = true;
        CHECK(!array_values_per_element(truncated, bad));
        TypeInfo no_super = arr;
        no_super.super.reset();
        CHECK(!array_values_per_element(no_super, bad));
        TypeInfo super_trunc = arr;
        super_trunc.super->truncated = true;
        CHECK(!array_values_per_element(super_trunc, bad));
        TypeInfo no_dims = arr;
        no_dims.array_dims.clear();
        CHECK(!array_values_per_element(no_dims, bad));
        TypeInfo zero_dim = arr;
        zero_dim.array_dims = {0, 3};
        CHECK(!array_values_per_element(zero_dim, bad));
        TypeInfo overflow_dims = arr;
        overflow_dims.array_dims = {UINT64_MAX, 2};
        CHECK(!array_values_per_element(overflow_dims, bad));
        TypeInfo mismatch = arr;
        mismatch.size = 13;
        CHECK(!array_values_per_element(mismatch, bad));
        TypeInfo unknown_size = arr;
        unknown_size.size_known = false;
        CHECK(!array_values_per_element(unknown_size, bad));
        std::string reason;
        CHECK(!validate_array_layout(mismatch, bad, &reason));
        CHECK(!reason.empty());
    }

    // Array base type support analysis and concrete unsupported reasons.
    {
        for (size_t width : {size_t{1}, size_t{2}, size_t{4}, size_t{8}}) {
            for (bool is_signed : {true, false}) {
                TypeInfo base = make_int_type(width, is_signed);
                TypeInfo arr = make_array_type(base, {2, 3});
                const ArraySupport s = analyze_array_type(arr);
                CHECK(s.readable);
                CHECK(s.kind == (is_signed ? ValueKind::Int64 : ValueKind::UInt64));
                CHECK_U64(s.values_per_element, 6);
                CHECK_U64(s.memory_element_size, width);
                CHECK_U64(s.memory_size, width * 6);
                CHECK_U64(s.result_slot_size, sizeof(int64_t));
                CHECK_U64(s.result_size, 6 * sizeof(int64_t));
                CHECK(!s.special_decode && !s.is_string);
            }
        }
        {
            TypeInfo f32 = make_array_type(make_float_type(4), {3});
            const ArraySupport s = analyze_array_type(f32);
            CHECK(s.readable && s.kind == ValueKind::Float32);
            CHECK_U64(s.memory_element_size, 4);
            CHECK_U64(s.result_slot_size, 4);
            CHECK_U64(s.result_size, 12);
            TypeInfo f64 = make_array_type(make_float_type(8), {2});
            CHECK(analyze_array_type(f64).kind == ValueKind::Float64);
        }
        {
            TypeInfo enum_type = make_enum_type(
                make_int_type(4, false),
                {{"A", int_bytes(0, 4, false)}, {"B", int_bytes(UINT64_MAX, 4, false)}});
            TypeInfo arr = make_array_type(enum_type, {4});
            const ArraySupport s = analyze_array_type(arr);
            CHECK(s.readable && s.kind == ValueKind::UInt64 && s.special_decode);
            CHECK_U64(s.memory_element_size, 4);
            CHECK_U64(s.result_size, 4 * sizeof(uint64_t));
        }
        {
            TypeInfo str = make_string_type(8, false, StringCset::Utf8, StringPad::SpacePad);
            TypeInfo arr = make_array_type(str, {2, 3});
            const ArraySupport s = analyze_array_type(arr);
            CHECK(s.readable && s.kind == ValueKind::String && s.special_decode && s.is_string);
            CHECK_U64(s.memory_element_size, 8);
            CHECK_U64(s.string_element_size, 8);
            CHECK_U64(s.result_slot_size, 8 + sizeof(std::string));
            CHECK_U64(s.result_size, 6 * (8 + sizeof(std::string)));
        }
        auto reason_for = [](TypeInfo arr) { return analyze_array_type(arr).reason; };
        {
            TypeInfo nested = make_array_type(make_array_type(make_float_type(4), {2}), {3});
            CHECK(reason_for(nested).find("嵌套 Array") != std::string::npos);
            TypeInfo comp = make_compound_type(8, {{"x", make_float_type(4)},
                                                   {"y", make_float_type(4)}});
            CHECK(reason_for(make_array_type(comp, {2})).find("Compound") != std::string::npos);
            TypeInfo vlen;
            vlen.type_class = TypeClass::Vlen;
            vlen.variable_length = true;
            vlen.size = 16;
            vlen.size_known = true;
            vlen.super = std::make_shared<TypeInfo>(make_int_type(4, true));
            CHECK(reason_for(make_array_type(vlen, {2})).find("Vlen") != std::string::npos);
            CHECK(reason_for(make_array_type(make_string_type(8, true), {2}))
                      .find("可变长度字符串") != std::string::npos);
            TypeInfo ref;
            ref.type_class = TypeClass::Reference;
            ref.size = 8;
            ref.size_known = true;
            CHECK(reason_for(make_array_type(ref, {2})).find("Reference") != std::string::npos);
            TypeInfo opaque;
            opaque.type_class = TypeClass::Opaque;
            opaque.size = 4;
            opaque.size_known = true;
            CHECK(reason_for(make_array_type(opaque, {2})).find("Opaque") != std::string::npos);
            TypeInfo bits;
            bits.type_class = TypeClass::Bitfield;
            bits.size = 1;
            bits.size_known = true;
            bits.precision = 8;
            CHECK(reason_for(make_array_type(bits, {2})).find("Bitfield") != std::string::npos);
            TypeInfo time_type;
            time_type.type_class = TypeClass::Time;
            time_type.size = 4;
            time_type.size_known = true;
            CHECK(reason_for(make_array_type(time_type, {2})).find("Time") != std::string::npos);
            TypeInfo complex;
            complex.type_class = TypeClass::Complex;
            complex.size = 8;
            complex.size_known = true;
            CHECK(reason_for(make_array_type(complex, {2})).find("Complex") != std::string::npos);
            TypeInfo odd_int = make_int_type(2, true);
            odd_int.precision = 12;
            CHECK(reason_for(make_array_type(odd_int, {2})).find("非标准整数") !=
                  std::string::npos);
            TypeInfo odd_float = make_float_type(4);
            odd_float.precision = 16;
            CHECK(reason_for(make_array_type(odd_float, {2})).find("非标准浮点") !=
                  std::string::npos);
            TypeInfo odd_enum = make_enum_type(odd_int, {{"A", int_bytes(0, 2, false)}});
            CHECK(reason_for(make_array_type(odd_enum, {2})).find("非标准基础类型") !=
                  std::string::npos);
            TypeInfo bad_enum;
            bad_enum.type_class = TypeClass::Enum;
            bad_enum.size = 4;
            bad_enum.size_known = true;
            CHECK(reason_for(make_array_type(bad_enum, {2})).find("非标准基础类型") !=
                  std::string::npos);
        }
        {
            TypeInfo compound = make_compound_type(
                20, {{"i", make_int_type(4, true)},
                     {"a", make_array_type(make_float_type(4), {3})},
                     {"s", make_array_type(
                               make_string_type(8, false, StringCset::Utf8, StringPad::NullPad),
                               {2})}});
            const auto si = analyze_compound_member(*compound.members[0].type);
            CHECK(si.readable && !si.is_array && si.values_per_record == 1);
            const auto sa = analyze_compound_member(*compound.members[1].type);
            CHECK(sa.readable && sa.is_array && sa.kind == ValueKind::Float32);
            CHECK_U64(sa.values_per_record, 3);
            CHECK_U64(sa.memory_size, 12);
            CHECK_U64(sa.result_size, 12);
            const auto ss = analyze_compound_member(*compound.members[2].type);
            CHECK(ss.readable && ss.is_array && ss.kind == ValueKind::String);
            CHECK_U64(ss.values_per_record, 2);
            CHECK_U64(ss.memory_size, 16);
            CHECK_U64(ss.result_size, 2 * (8 + sizeof(std::string)));
            CompoundMemoryLayout layout;
            CHECK(compute_compound_memory_layout(
                {si.memory_size, sa.memory_size, ss.memory_size},
                {si.result_size, sa.result_size, ss.result_size}, 10, layout));
            CHECK_U64(layout.record_size, 4 + 12 + 16);
            CHECK_U64(layout.temporary_bytes, 10 * 32);
            CHECK_U64(layout.final_bytes,
                      10 * (8 + 12 + 2 * (8 + static_cast<uint64_t>(sizeof(std::string)))));
        }
    }

    // Formatting: summary/detail/full/TSV and bounded large-array previews.
    {
        TypeInfo arr = make_array_type(make_float_type(4), {2, 3});
        DataBuffer data;
        data.kind = ValueKind::Float32;
        data.f32 = {1, 2, 3, 4, 5, 6};
        CHECK_TEXT(array_shape_label(arr), "Array[2 × 3]");
        CHECK_TEXT(format_array_summary(arr, data, 0), "Array[2 × 3]");
        CHECK_TEXT(format_array_full(arr, data, 0), "[[1, 2, 3], [4, 5, 6]]");
        const std::string detail = format_array_detail(arr, data, 0);
        CHECK(detail.find("Array[2 × 3]") != std::string::npos);
        CHECK(detail.find("[1, 2, 3]") != std::string::npos);
        CHECK(detail.find("[4, 5, 6]") != std::string::npos);
    }
    {
        TypeInfo arr = make_array_type(make_float_type(4), {3});
        DataBuffer data;
        data.kind = ValueKind::Float32;
        data.f32 = {1.5f, -2.25f, 3.75f};
        CHECK_TEXT(format_array_summary(arr, data, 0), "[1.5, -2.25, 3.75]");
        CHECK_TEXT(format_array_full(arr, data, 0), "[1.5, -2.25, 3.75]");
        CHECK(format_array_detail(arr, data, 0).find("[1.5, -2.25, 3.75]") !=
              std::string::npos);
    }
    {
        TypeInfo arr = make_array_type(make_float_type(4), {600});
        DataBuffer data;
        data.kind = ValueKind::Float32;
        data.f32.resize(600);
        for (size_t i = 0; i < 600; ++i) data.f32[i] = static_cast<float>(i);
        const std::string summary = format_array_summary(arr, data, 0);
        CHECK(summary.find("elements") != std::string::npos);
        CHECK(summary.find("600") != std::string::npos);
        CHECK(summary.find("…") == std::string::npos);
        CHECK(summary.size() < 160);
        const std::string detail = format_array_detail(arr, data, 0);
        const std::string full = format_array_full(arr, data, 0);
        CHECK(detail.find("仅显示前") != std::string::npos);
        CHECK(detail.size() < full.size());
        CHECK(full.find("599") != std::string::npos);
    }
    {
        TypeInfo arr = make_array_type(make_float_type(4), {3, 5, 13});
        DataBuffer data;
        data.kind = ValueKind::Float32;
        data.f32.resize(195);
        for (size_t i = 0; i < 195; ++i) data.f32[i] = static_cast<float>(i);
        CHECK_TEXT(array_shape_label(arr), "Array[3 × 5 × 13]");
        CHECK_TEXT(format_array_summary(arr, data, 0), "Array[3 × 5 × 13]");
        const std::string detail = format_array_detail(arr, data, 0);
        CHECK(detail.find("Array[3 × 5 × 13]") != std::string::npos);
        CHECK(detail.find("首个切片") != std::string::npos);
        CHECK(detail.size() < 3000);
    }
    {
        TypeInfo enum_type = make_enum_type(
            make_int_type(4, true),
            {{"Normal", int_bytes(0, 4, false)},
             {"Critical", int_bytes(2, 4, false)},
             {"Neg", int_bytes(static_cast<uint64_t>(-7), 4, false)}});
        TypeInfo arr = make_array_type(enum_type, {4});
        DataBuffer data;
        data.kind = ValueKind::Int64;
        data.i64 = {0, 2, 7, -7};
        const std::string summary = format_array_summary(arr, data, 0);
        CHECK(summary.find("Normal (0)") != std::string::npos);
        CHECK(summary.find("Critical (2)") != std::string::npos);
        CHECK(summary.find("未定义 (7)") != std::string::npos);
        CHECK(summary.find("Neg (-7)") != std::string::npos);
    }
    {
        TypeInfo str = make_string_type(8, false, StringCset::Utf8, StringPad::NullPad);
        TypeInfo arr = make_array_type(str, {2});
        DataBuffer data;
        data.kind = ValueKind::String;
        data.strings = {"a\tb", "q\"\\\n"};
        const std::string summary = format_array_summary(arr, data, 0);
        CHECK(summary.find('\t') == std::string::npos);
        CHECK(summary.find('\n') == std::string::npos);
        CHECK(summary.find("a\\tb") != std::string::npos);
        const std::string full = format_array_full(arr, data, 0);
        CHECK(full.find('\t') != std::string::npos);
        const std::string tsv = array_cell_tsv(arr, data, 0);
        CHECK(tsv.find('\t') == std::string::npos);
        CHECK(tsv.find('\n') == std::string::npos);
        CHECK(tsv.find("\\t") != std::string::npos);
        CHECK(tsv.find("\\n") != std::string::npos);
        CHECK(tsv.find("\\\"") != std::string::npos);
        DataBuffer two;
        two.kind = ValueKind::String;
        two.strings = {"a\tb", "q\"\\\n", "x", "y"};
        const std::string rows = array_rows_tsv(arr, two, 5, 2);
        CHECK(rows.find("Index\tArray\n") == 0);
        std::istringstream in(rows);
        std::string line;
        int lines = 0;
        while (std::getline(in, line)) {
            ++lines;
            CHECK(std::count(line.begin(), line.end(), '\t') == 1);
        }
        CHECK(lines == 3);
        CHECK(rows.find("5\t") != std::string::npos);
        CHECK(rows.find("6\t") != std::string::npos);

        TypeInfo compound = make_compound_type(8, {{"arr", arr}});
        CHECK_TEXT(compound_cell_display(compound.members[0].type ? *compound.members[0].type : arr,
                                         data, 0),
                   format_array_summary(arr, data, 0));
        CHECK_TEXT(compound_cell_value(arr, data, 0), full);
        CHECK(compound_cell_detail(arr, data, 0).find("Array[2]") != std::string::npos);
        DataBuffer records;
        records.kind = ValueKind::String;
        records.strings = {"a", "b", "c", "d"};
        CHECK_TEXT(compound_cell_display(arr, records, 1), "[c, d]");
        CHECK_TEXT(compound_cell_value(arr, records, 1), "[c, d]");
        CHECK_TEXT(compound_cell_tsv(arr, records, 1), "[c, d]");
    }
    {
        TypeInfo arr = make_array_type(make_float_type(4), {100});
        DataBuffer records;
        records.kind = ValueKind::Float32;
        records.f32.resize(100);
        for (size_t i = 0; i < 100; ++i) records.f32[i] = static_cast<float>(i);
        const std::string summary = compound_cell_display(arr, records, 0);
        const std::string full = compound_cell_value(arr, records, 0);
        CHECK(summary.size() < 200);
        CHECK(summary.find("elements") != std::string::npos);
        CHECK(full.size() > summary.size() * 2);
        CHECK(full.find("99") != std::string::npos);
    }

    // Dataset / Attribute planning, budgets, metadata-only and entry guards.
    {
        const AppSettings &cfg = default_settings();
        TypeInfo arr = make_array_type(make_float_type(4), {3});
        DatasetInfo scalar = make_dataset_info(arr, make_scalar_space());
        const ArrayPlan scalar_plan = plan_array_dataset(scalar, default_array_view_state(cfg));
        CHECK(scalar_plan.state == ReadState::Success && scalar_plan.read_allowed);
        CHECK_U64(scalar_plan.total_records, 1);
        CHECK_U64(scalar_plan.record_count, 1);
        CHECK_U64(scalar_plan.values_per_element, 3);
        CHECK_U64(scalar_plan.expected_values, 3);
        CHECK_U64(scalar_plan.temporary_bytes, 12);
        CHECK_U64(scalar_plan.final_bytes, 12);
        CHECK_U64(scalar_plan.total_bytes, 24);
        CHECK(scalar_plan.selection.empty());

        AppSettings small = cfg;
        small.resource.max_read_elements = 2;
        CHECK(plan_array_dataset(scalar, default_array_view_state(cfg), small).state ==
              ReadState::OverBudget);
        small = cfg;
        small.resource.max_read_bytes = 23;
        CHECK(plan_array_dataset(scalar, default_array_view_state(cfg), small).state ==
              ReadState::OverBudget);
        small.resource.max_read_bytes = 24;
        CHECK(plan_array_dataset(scalar, default_array_view_state(cfg), small).state ==
              ReadState::Success);

        TypeInfo arr2d = make_array_type(make_float_type(4), {2, 3});
        DatasetInfo rank1 = make_dataset_info(arr2d, make_simple_space({2501}));
        ArrayViewState state = default_array_view_state(cfg);
        const ArrayPlan page = plan_array_dataset(rank1, state, cfg);
        CHECK(page.state == ReadState::Success && page.read_allowed);
        CHECK_U64(page.total_records, 2501);
        CHECK_U64(page.record_start, 0);
        CHECK_U64(page.record_count, 1000);
        CHECK_U64(page.expected_values, 6000);
        CHECK_U64(page.temporary_bytes, 6000 * 4);
        CHECK_U64(page.final_bytes, 6000 * 4);
        CHECK_U64(page.total_bytes, 6000 * 8);
        CHECK(page.selection.start == std::vector<uint64_t>({0}));
        CHECK(page.selection.count == std::vector<uint64_t>({1000}));
        state.record_start = 2500;
        const ArrayPlan last = plan_array_dataset(rank1, state, cfg);
        CHECK(last.state == ReadState::Success && last.record_count == 1);
        state.record_start = 2501;
        CHECK(plan_array_dataset(rank1, state, cfg).state == ReadState::InvalidRange);
        state.record_start = 0;
        state.page_size = 0;
        CHECK(plan_array_dataset(rank1, state, cfg).state == ReadState::InvalidRange);
        state = default_array_view_state(cfg);
        small = cfg;
        small.resource.max_read_elements = 5999;
        CHECK(plan_array_dataset(rank1, state, small).state == ReadState::OverBudget);

        DatasetInfo rank2 = make_dataset_info(arr, make_simple_space({2, 3}));
        const ArrayPlan meta = plan_array_dataset(rank2, state, cfg);
        CHECK(meta.state == ReadState::Unsupported && meta.metadata_only);
        CHECK(meta.note.find("Rank 2+") != std::string::npos);

        TypeInfo unsupported = make_array_type(make_string_type(8, true), {2});
        DatasetInfo bad_ds = make_dataset_info(unsupported, make_simple_space({2}));
        const ArrayPlan bad_plan = plan_array_dataset(bad_ds, state, cfg);
        CHECK(bad_plan.state == ReadState::Unsupported);
        CHECK(bad_plan.note.find("可变长度字符串") != std::string::npos);

        AttributeInfo attr;
        attr.name = "arr_attr";
        attr.type = arr;
        attr.space = make_scalar_space();
        const ArrayPlan attr_preview = plan_array_attribute(attr, false, cfg);
        CHECK(attr_preview.state == ReadState::Success && attr_preview.read_allowed);
        CHECK_U64(attr_preview.expected_values, 3);

        attr.space = make_simple_space({20});
        const ArrayPlan large_preview = plan_array_attribute(attr, false, cfg);
        CHECK(large_preview.state == ReadState::NeedsExplicit && !large_preview.read_allowed);
        CHECK(large_preview.note.find("自动预览预算") != std::string::npos);
        const ArrayPlan large_explicit = plan_array_attribute(attr, true, cfg);
        CHECK(large_explicit.state == ReadState::Success && large_explicit.read_allowed);
        CHECK_U64(large_explicit.expected_values, 60);
        CHECK_U64(large_explicit.total_bytes, 60 * 4 * 2);
        AppSettings attr_small = cfg;
        attr_small.resource.attr_explicit_elements = 59;
        CHECK(plan_array_attribute(attr, true, attr_small).state == ReadState::OverBudget);
        attr_small = cfg;
        attr_small.resource.attr_explicit_bytes = large_explicit.total_bytes - 1;
        CHECK(plan_array_attribute(attr, true, attr_small).state == ReadState::OverBudget);
        attr.space = make_simple_space({2, 2});
        const ArrayPlan attr_rank2 = plan_array_attribute(attr, true, cfg);
        CHECK(attr_rank2.state == ReadState::Unsupported && attr_rank2.metadata_only);
        attr.type = unsupported;
        attr.space = make_scalar_space();
        const ArrayPlan attr_bad = plan_array_attribute(attr, true, cfg);
        CHECK(attr_bad.state == ReadState::Unsupported);
        attr.type = arr;
        attr.space.space_class = SpaceClass::Unknown;
        CHECK(plan_array_attribute(attr, true, cfg).state == ReadState::Error);
        attr.space = make_null_space();
        CHECK(plan_array_attribute(attr, true, cfg).state == ReadState::Empty);
        attr.space = make_simple_space({0});
        CHECK(plan_array_attribute(attr, true, cfg).state == ReadState::Empty);

        // Array never enters ordinary numeric table / range / curve / heatmap.
        DatasetInfo array_rank1 = make_dataset_info(arr, make_simple_space({10}));
        DatasetInfo array_rank2 = make_dataset_info(arr, make_simple_space({4, 5}));
        DatasetInfo blocked_array = array_rank1;
        blocked_array.content_read_blocked = true;
        blocked_array.content_block_reason = "虚拟数据集";
        CHECK(plan_array_dataset(blocked_array, default_array_view_state(cfg)).state ==
              ReadState::Blocked);
        CHECK(plan_array_dataset(blocked_array, default_array_view_state(cfg))
                  .note.find("虚拟") != std::string::npos);
        CHECK(!supports_range_view(array_rank1));
        CHECK(!supports_plot_view(array_rank1));
        CHECK(!supports_plot_view(array_rank2));
        CHECK(!supports_heatmap_view(array_rank2));
        CHECK(plan_dataset_content(array_rank1).pre_state == ReadState::Unsupported);
        CHECK(plan_dataset_content(array_rank1).note.find("Array") != std::string::npos);
        CHECK(plan_dataset_preview(array_rank1).pre_state == ReadState::Unsupported);
        CHECK(plan_dataset_range(array_rank1, RangeViewState{}).pre_state ==
              ReadState::Unsupported);
        CHECK(plan_plot_data(array_rank1, default_plot_state(array_rank1)).state ==
              ReadState::Unsupported);
        CHECK(plan_plot_data(array_rank1, default_plot_state(array_rank1)).message.find("Array") !=
              std::string::npos);
        CHECK(plan_heatmap_data(array_rank2, RangeViewState{}).state == ReadState::Unsupported);
        CHECK(plan_heatmap_data(array_rank2, RangeViewState{}).message.find("Array") !=
              std::string::npos);
        AttributeInfo array_attr;
        array_attr.name = "a";
        array_attr.type = arr;
        array_attr.space = make_scalar_space();
        CHECK(plan_attribute_content(array_attr, true).pre_state == ReadState::Unsupported);
    }

    // Type signature includes Array dimensions and base type metadata.
    {
        TypeInfo arr = make_array_type(make_float_type(4), {2, 3});
        const std::string sig = type_signature(arr);
        CHECK(type_signature(arr) == sig);
        TypeInfo dims_changed = arr;
        dims_changed.array_dims = {3, 2};
        CHECK(type_signature(dims_changed) != sig);
        TypeInfo base_changed = make_array_type(make_float_type(8), {2, 3});
        CHECK(type_signature(base_changed) != sig);
        base_changed.size = arr.size;
        base_changed.size_known = true;
        CHECK(type_signature(base_changed) != sig);
        TypeInfo trunc = arr;
        trunc.truncated = true;
        CHECK(type_signature(trunc) != sig);
    }

    // Preview construction (summary / truncation / full value policy).
    {
        TypeInfo arr = make_array_type(make_float_type(4), {3});
        DataRead read;
        read.state = ReadState::Success;
        read.scalar_space = true;
        read.total_elements = 1;
        read.selection_is_full = true;
        read.data.kind = ValueKind::Float32;
        read.data.f32 = {1.5f, -2.25f, 3.75f};
        const ObjectPreview p =
            make_array_preview(arr, make_scalar_space(), read);
        CHECK(p.kind == PreviewKind::NumericArray);
        CHECK_TEXT(p.text, "[1.5, -2.25, 3.75]");
        CHECK(p.has_full_value && !p.truncated);
        CHECK_TEXT(p.full_value, "[1.5, -2.25, 3.75]");

        TypeInfo arr2d = make_array_type(make_float_type(4), {2, 3});
        DataRead r2;
        r2.state = ReadState::Success;
        r2.scalar_space = true;
        r2.total_elements = 1;
        r2.selection_is_full = true;
        r2.data.kind = ValueKind::Float32;
        r2.data.f32 = {1, 2, 3, 4, 5, 6};
        const ObjectPreview p2 = make_array_preview(arr2d, make_scalar_space(), r2);
        CHECK_TEXT(p2.text, "Array[2 × 3]");
        CHECK(p2.truncated && !p2.has_full_value);
        CHECK(p2.has_value_for_copy);

        DataRead rank1;
        rank1.state = ReadState::Success;
        rank1.scalar_space = false;
        rank1.total_elements = 4;
        rank1.selection_is_full = false;
        rank1.data.kind = ValueKind::Float32;
        rank1.data.f32.resize(6);
        for (size_t i = 0; i < 6; ++i) rank1.data.f32[i] = static_cast<float>(i);
        const ObjectPreview pr =
            make_array_preview(arr2d, make_simple_space({4}), rank1);
        CHECK(pr.kind == PreviewKind::NumericArray);
        CHECK(pr.truncated && !pr.has_full_value);
        CHECK(pr.detail.find("仅显示前 1 条记录") != std::string::npos);
    }
}

const core::AttributeInfo *find_array_attr(const core::AttributeList &list,
                                           const std::string &name) {
    for (const auto &attr : list.attributes) {
        if (attr.name == name) return &attr;
    }
    return nullptr;
}

void test_arrays_file() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    File file = open_sample("arrays.h5");
    ReadLimits wide;
    wide.max_elements = 0;
    wide.max_bytes = 0;
    wide.max_vlen_alloc_bytes = 0;

    auto describe_ds = [&](const std::string &path) -> DatasetInfo {
        auto desc = file.describe(path);
        CHECK_MSG(desc.ok(), path + ": " + desc.error());
        if (!desc.ok() || !desc.value().dataset) return {};
        return *desc.value().dataset;
    };

    {
        const auto info = describe_ds("/scalar_f32_3");
        CHECK(info.type.type_class == TypeClass::Array);
        CHECK(info.type.super && info.type.super->type_class == TypeClass::Float &&
              info.type.super->size == 4);
        CHECK(info.type.array_dims == std::vector<uint64_t>({3}));
        CHECK_U64(info.type.size, 12);
        uint64_t vpe = 0;
        CHECK(array_values_per_element(info.type, vpe) && vpe == 3);
        CHECK(analyze_array_type(info.type).readable);
        const DataRead r = read_dataset(file, "/scalar_f32_3", {}, wide);
        CHECK(r.state == ReadState::Success && r.scalar_space);
        CHECK(r.data.kind == ValueKind::Float32);
        CHECK_U64(r.data.f32.size(), 3);
        CHECK_U64(r.total_elements, 1);
        CHECK_DOUBLE(r.data.f32[0], 1.5);
        CHECK_DOUBLE(r.data.f32[1], -2.25);
        CHECK_DOUBLE(r.data.f32[2], 3.75);
        CHECK_TEXT(format_array_summary(info.type, r.data, 0), "[1.5, -2.25, 3.75]");
        const ObjectPreview preview = make_array_preview(info.type, info.space, r);
        CHECK(preview.kind == PreviewKind::NumericArray && preview.has_full_value);
    }
    {
        const auto info = describe_ds("/scalar_i32_2x3");
        const DataRead r = read_dataset(file, "/scalar_i32_2x3", {}, wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Int64);
        CHECK(r.data.i64 == std::vector<int64_t>({1, 2, 3, 4, 5, 6}));
        CHECK_TEXT(format_array_summary(info.type, r.data, 0), "Array[2 × 3]");
        CHECK_TEXT(format_array_full(info.type, r.data, 0), "[[1, 2, 3], [4, 5, 6]]");
        const std::string detail = format_array_detail(info.type, r.data, 0);
        CHECK(detail.find("Array[2 × 3]") != std::string::npos);
        CHECK(detail.find("[1, 2, 3]") != std::string::npos);
        CHECK(detail.find("[4, 5, 6]") != std::string::npos);
    }
    {
        const auto info = describe_ds("/scalar_f64_be_3");
        CHECK(info.type.super && info.type.super->order == ByteOrder::Big);
        const DataRead r = read_dataset(file, "/scalar_f64_be_3", {}, wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Float64);
        CHECK_U64(r.data.f64.size(), 3);
        CHECK_DOUBLE(r.data.f64[0], 0.1);
        CHECK_DOUBLE(r.data.f64[1], -2.5);
        CHECK_DOUBLE(r.data.f64[2], 1e300);
    }
    {
        const auto info = describe_ds("/rank1_f32_2x3");
        CHECK(info.space.rank == 1 && info.space.dims == std::vector<uint64_t>({4}));
        CHECK_U64(info.space.element_count, 4);
        CHECK(info.type.array_dims == std::vector<uint64_t>({2, 3}));
        DataSelection sel;
        sel.start = {0};
        sel.count = {4};
        const DataRead r = read_dataset(file, "/rank1_f32_2x3", sel, wide);
        CHECK(r.state == ReadState::Success && !r.scalar_space);
        CHECK(r.selection_is_full);
        CHECK_U64(r.data.f32.size(), 24);
        CHECK(r.data.selection_dims == std::vector<uint64_t>({4}));
        for (size_t i = 0; i < 24; ++i) CHECK_DOUBLE(r.data.f32[i], static_cast<float>(i));
        CHECK_DOUBLE(r.data.f32[0], 0.0);
        CHECK_DOUBLE(r.data.f32[1], 1.0);
        CHECK_DOUBLE(r.data.f32[2], 2.0);
        CHECK_DOUBLE(r.data.f32[3], 3.0);
        CHECK_DOUBLE(r.data.f32[4], 4.0);
        CHECK_DOUBLE(r.data.f32[5], 5.0);
        CHECK_TEXT(format_array_full(info.type, r.data, 6), "[[6, 7, 8], [9, 10, 11]]");
        DataSelection paged;
        paged.start = {2};
        paged.count = {1};
        const DataRead page = read_dataset(file, "/rank1_f32_2x3", paged,
                                           ReadLimits{6, 0, 0, true, false});
        CHECK(page.state == ReadState::Success);
        CHECK_U64(page.data.f32.size(), 6);
        CHECK_DOUBLE(page.data.f32[0], 12.0);
        CHECK_DOUBLE(page.data.f32[5], 17.0);
    }
    {
        const auto info = describe_ds("/rank1_f64_be_3");
        const DataRead r = read_dataset(file, "/rank1_f64_be_3",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Float64);
        CHECK_U64(r.data.f64.size(), 6);
        CHECK_DOUBLE(r.data.f64[0], 1.25);
        CHECK_DOUBLE(r.data.f64[3], 0.1);
        CHECK_DOUBLE(r.data.f64[4], 1e300);
        CHECK(r.data.f64[5] == 0.0 && std::signbit(r.data.f64[5]));
    }
    {
        const auto info = describe_ds("/rank1_u64_3");
        const DataRead r = read_dataset(file, "/rank1_u64_3",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::UInt64);
        const std::vector<uint64_t> expected = {
            0ULL, 9007199254740993ULL, 9223372036854775808ULL,
            UINT64_MAX, UINT64_MAX - 2, 1234567890123456789ULL};
        CHECK(r.data.u64 == expected);
    }
    {
        const auto info = describe_ds("/rank1_i32_be_2");
        CHECK(info.type.super && info.type.super->order == ByteOrder::Big);
        const DataRead r = read_dataset(file, "/rank1_i32_be_2",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Int64);
        const std::vector<int64_t> expected = {-123, 2147483647LL, -2147483648LL, 0, 7, -7};
        CHECK(r.data.i64 == expected);
    }
    {
        const auto info = describe_ds("/rank1_i16_3_paged");
        DataSelection sel;
        sel.start = {0};
        sel.count = {1000};
        ReadLimits limits{8192, 0, 0, true, false};
        const DataRead r = read_dataset(file, "/rank1_i16_3_paged", sel, limits);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Int64);
        CHECK_U64(r.data.i64.size(), 3000);
        CHECK_I64(r.data.i64[0], 1);
        CHECK_I64(r.data.i64[1], 2);
        CHECK_I64(r.data.i64[2], 3);
        CHECK_I64(r.data.i64[2997], 9991);
        CHECK_I64(r.data.i64[2998], 9992);
        CHECK_I64(r.data.i64[2999], 9993);
        DataSelection last_sel;
        last_sel.start = {2500};
        last_sel.count = {1};
        const DataRead last = read_dataset(file, "/rank1_i16_3_paged", last_sel, limits);
        CHECK(last.state == ReadState::Success && last.data.i64.size() == 3);
        CHECK_I64(last.data.i64[0], 25001);
        CHECK_I64(last.data.i64[2], 25003);
        ReadLimits exact{3000, 30000, 0, true, false};
        const DataRead ok = read_dataset(file, "/rank1_i16_3_paged", sel, exact);
        CHECK(ok.state == ReadState::Success);
        CHECK(read_dataset(file, "/rank1_i16_3_paged", sel,
                           ReadLimits{2999, 0, 0, true, false}).state == ReadState::OverBudget);
        CHECK(read_dataset(file, "/rank1_i16_3_paged", sel,
                           ReadLimits{3000, 29999, 0, true, false}).state == ReadState::OverBudget);
        CHECK(read_dataset(file, "/rank1_i16_3_paged", sel,
                           ReadLimits{999, 0, 0, true, false}).state == ReadState::OverBudget);
        DataSelection bad = sel;
        bad.start = {2501};
        const DataRead err = read_dataset(file, "/rank1_i16_3_paged", bad, limits);
        CHECK(err.state == ReadState::Error && err.data.size() == 0 && !err.message.empty());
        const DataRead retried = read_dataset(file, "/rank1_i16_3_paged", sel, limits);
        CHECK(retried.state == ReadState::Success && retried.data.i64.size() == 3000);
        (void)info;
    }
    {
        const auto info = describe_ds("/rank1_i32_3x5x13");
        CHECK(info.type.array_dims == std::vector<uint64_t>({3, 5, 13}));
        const DataRead r = read_dataset(file, "/rank1_i32_3x5x13",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Int64);
        CHECK_U64(r.data.i64.size(), 390);
        CHECK_I64(r.data.i64[94], 94);
        CHECK_I64(r.data.i64[195], 1000);
        CHECK_I64(r.data.i64[195 + 194], 1194);
        CHECK_TEXT(array_shape_label(info.type), "Array[3 × 5 × 13]");
        const std::string detail = format_array_detail(info.type, r.data, 0);
        CHECK(detail.find("Array[3 × 5 × 13]") != std::string::npos);
        CHECK(detail.find("首个切片") != std::string::npos);
        CHECK(detail.size() < 3000);
        const std::string full = format_array_full(info.type, r.data, 0);
        CHECK(full.find("194") != std::string::npos);
    }
    {
        const auto info = describe_ds("/rank1_enum_i32_4");
        CHECK(info.type.super && info.type.super->type_class == TypeClass::Enum);
        const DataRead r = read_dataset(file, "/rank1_enum_i32_4",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::Int64);
        CHECK(r.data.i64 == std::vector<int64_t>({0, 1, 2, -7, 1, 7, 0, -1, 2, 2, 2, 2}));
        const std::string summary0 = format_array_summary(info.type, r.data, 0);
        CHECK(summary0.find("Normal (0)") != std::string::npos);
        CHECK(summary0.find("Critical (2)") != std::string::npos);
        CHECK(summary0.find("Neg (-7)") != std::string::npos);
        const std::string summary1 = format_array_summary(info.type, r.data, 4);
        CHECK(summary1.find("未定义 (7)") != std::string::npos);
        CHECK(summary1.find("未定义 (-1)") != std::string::npos);
    }
    {
        const auto info = describe_ds("/rank1_enum_u64_be_3");
        CHECK(info.type.super && info.type.super->type_class == TypeClass::Enum &&
              info.type.super->super && info.type.super->super->order == ByteOrder::Big);
        const DataRead r = read_dataset(file, "/rank1_enum_u64_be_3",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::UInt64);
        const std::vector<uint64_t> expected = {
            0ULL, 9007199254740993ULL, UINT64_MAX,
            UINT64_MAX - 2, 9223372036854775808ULL, 7};
        CHECK(r.data.u64 == expected);
        const std::string s0 = format_array_summary(info.type, r.data, 0);
        CHECK(s0.find("Max (18446744073709551615)") != std::string::npos);
        CHECK(s0.find("Above53 (9007199254740993)") != std::string::npos);
        const std::string s1 = format_array_summary(info.type, r.data, 3);
        CHECK(s1.find("未定义 (7)") != std::string::npos);
    }
    {
        const auto info = describe_ds("/rank1_fixed_ascii_3");
        CHECK(info.type.super && info.type.super->type_class == TypeClass::String &&
              info.type.super->str_pad == StringPad::NullPad &&
              info.type.super->cset == StringCset::Ascii &&
              info.type.super->size == 12);
        const DataRead r = read_dataset(file, "/rank1_fixed_ascii_3",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::String);
        CHECK_U64(r.data.strings.size(), 6);
        CHECK_U64(r.data.strings[0].size(), 12);
        CHECK_TEXT(decode_string(r.data.strings[0], *info.type.super).logical, "alpha");
        const std::string rec1_0 = decode_string(r.data.strings[3], *info.type.super).logical;
        const std::string rec1_1 = decode_string(r.data.strings[4], *info.type.super).logical;
        const std::string rec1_2 = decode_string(r.data.strings[5], *info.type.super).logical;
        CHECK_TEXT(rec1_0, "");
        CHECK_TEXT(rec1_1, "a\tb\n");
        CHECK_TEXT(rec1_2, "q\"\\");
        const std::string summary = format_array_summary(info.type, r.data, 3);
        CHECK(summary.find('\t') == std::string::npos);
        CHECK(summary.find('\n') == std::string::npos);
        const std::string full = format_array_full(info.type, r.data, 3);
        CHECK(full.find('\t') != std::string::npos);
        const std::string tsv = array_cell_tsv(info.type, r.data, 3);
        CHECK(tsv.find('\t') == std::string::npos);
        CHECK(tsv.find('\n') == std::string::npos);
        CHECK(tsv.find("\\t") != std::string::npos);
        CHECK(tsv.find("\\n") != std::string::npos);
        const uint64_t per_value = static_cast<uint64_t>(12 + sizeof(std::string));
        ReadLimits str_limits;
        str_limits.max_elements = 100;
        str_limits.max_bytes = 6 * 12 + 6 * per_value;
        const DataRead ok = read_dataset(file, "/rank1_fixed_ascii_3",
                                         full_selection(info.space), str_limits);
        CHECK(ok.state == ReadState::Success);
        str_limits.max_bytes -= 1;
        CHECK(read_dataset(file, "/rank1_fixed_ascii_3", full_selection(info.space), str_limits)
                  .state == ReadState::OverBudget);
    }
    {
        const auto info = describe_ds("/rank1_fixed_utf8_2x2");
        CHECK(info.type.super && info.type.super->cset == StringCset::Utf8 &&
              info.type.super->size == 16);
        const DataRead r = read_dataset(file, "/rank1_fixed_utf8_2x2",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::String);
        CHECK_U64(r.data.strings.size(), 8);
        CHECK_TEXT(decode_string(r.data.strings[0], *info.type.super).logical, "中文");
        CHECK_TEXT(decode_string(r.data.strings[2], *info.type.super).logical, "line\n");
        CHECK_TEXT(decode_string(r.data.strings[6], *info.type.super).logical, "世界");
    }
    {
        const auto info = describe_ds("/rank1_fixed_nullterm_2");
        CHECK(info.type.super && info.type.super->str_pad == StringPad::NullTerm &&
              info.type.super->cset == StringCset::Ascii &&
              info.type.super->size == 8);
        const DataRead r = read_dataset(file, "/rank1_fixed_nullterm_2",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success && r.data.kind == ValueKind::String);
        CHECK_U64(r.data.strings.size(), 2);
        CHECK_TEXT(decode_string(r.data.strings[0], *info.type.super).logical, "hello");
        CHECK_TEXT(decode_string(r.data.strings[1], *info.type.super).logical, "abc");
    }
    {
        const auto info = describe_ds("/rank1_fixed_spacepad_3");
        CHECK(info.type.super && info.type.super->str_pad == StringPad::SpacePad);
        const DataRead r = read_dataset(file, "/rank1_fixed_spacepad_3",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Success);
        const DecodedString d0 = decode_string(r.data.strings[0], *info.type.super);
        CHECK_TEXT(d0.logical, "pad");
        CHECK(d0.padded_trimmed);
        CHECK_TEXT(decode_string(r.data.strings[1], *info.type.super).logical, "x y");
        CHECK_TEXT(decode_string(r.data.strings[2], *info.type.super).logical, "");
    }
    {
        const auto info = describe_ds("/rank2_metadata_i32");
        CHECK(info.space.rank == 2 && info.type.type_class == TypeClass::Array);
        const ArrayPlan plan = plan_array_dataset(info, default_array_view_state());
        CHECK(plan.state == ReadState::Unsupported && plan.metadata_only);
        CHECK(plan.note.find("Rank 2+") != std::string::npos);
        const DataRead r = read_dataset(file, "/rank2_metadata_i32",
                                        full_selection(info.space), wide);
        CHECK(r.state == ReadState::Unsupported);
        CHECK(r.message.find("Rank 2+") != std::string::npos);
        CHECK(r.data.size() == 0);
    }

    {
        const std::vector<std::pair<std::string, std::string>> cases = {
            {"/unsupported_nested_array", "嵌套 Array"},
            {"/unsupported_array_compound", "Compound"},
            {"/unsupported_array_ref", "Reference"},
            {"/unsupported_array_opaque", "Opaque"},
            {"/unsupported_array_bitfield", "Bitfield"},
            {"/unsupported_array_odd_int", "非标准整数"},
            {"/unsupported_array_odd_enum", "非标准基础类型"},
            {"/unsupported_array_vstr", "可变长度字符串"},
            {"/unsupported_array_vlen", "Vlen"},
            {"/unsupported_array_complex", "Complex"}};
        for (const auto &item : cases) {
            const auto info = describe_ds(item.first);
            CHECK_MSG(info.type.type_class == TypeClass::Array, item.first);
            CHECK_MSG(info.type.super != nullptr, item.first);
            const ArraySupport support = analyze_array_type(info.type);
            CHECK_MSG(!support.readable, item.first);
            CHECK_MSG(support.reason.find(item.second) != std::string::npos,
                      item.first + ": " + support.reason);
            const DataRead r = read_dataset(file, item.first, {}, wide);
            CHECK_MSG(r.state == ReadState::Unsupported, item.first);
            CHECK_MSG(r.message.find(item.second) != std::string::npos,
                      item.first + ": " + r.message);
            CHECK_MSG(r.data.size() == 0, item.first);
            const ArrayPlan plan = plan_array_dataset(info, default_array_view_state());
            CHECK_MSG(plan.state == ReadState::Unsupported, item.first);
            CHECK_MSG(plan.note.find(item.second) != std::string::npos,
                      item.first + ": " + plan.note);
        }
        const auto nested = describe_ds("/unsupported_nested_array");
        CHECK(nested.type.super && nested.type.super->type_class == TypeClass::Array &&
              nested.type.super->array_dims == std::vector<uint64_t>({2}));
        const auto comp = describe_ds("/unsupported_array_compound");
        CHECK(comp.type.super && comp.type.super->type_class == TypeClass::Compound &&
              comp.type.super->members.size() == 2);
    }

    {
        auto attrs = file.list_attributes("/");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_array_attr(attrs.value(), "root_scalar_arr_f32_3");
            const auto *rank1 = find_array_attr(attrs.value(), "root_rank1_arr_i32_2");
            const auto *rank2 = find_array_attr(attrs.value(), "root_rank2_arr_i32_2");
            const auto *common = find_array_attr(attrs.value(), "common_scalar_arr");
            CHECK(scalar && rank1 && rank2 && common);
            if (scalar) {
                const auto plan = plan_array_attribute(*scalar, false);
                CHECK(plan.state == ReadState::Success);
                auto r = file.read_attribute("/", scalar->name, plan.limits);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK(r.value().data.kind == ValueKind::Float32);
                    CHECK_U64(r.value().data.f32.size(), 3);
                    CHECK_DOUBLE(r.value().data.f32[1], -2.25);
                }
            }
            if (rank1) {
                auto r = file.read_attribute("/", rank1->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({1, 2, 3, 4}));
            }
            if (rank2) {
                const auto plan = plan_array_attribute(*rank2, true);
                CHECK(plan.state == ReadState::Unsupported && plan.metadata_only);
                auto r = file.read_attribute("/", rank2->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
                if (r.ok()) CHECK(r.value().data.size() == 0);
            }
            if (common) {
                auto r = file.read_attribute("/", common->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({-1, 42}));
            }
        }
    }
    {
        auto attrs = file.list_attributes("/attrs_group");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_array_attr(attrs.value(), "grp_scalar_arr_f32_3");
            const auto *rank1 = find_array_attr(attrs.value(), "grp_rank1_arr_i32_3");
            const auto *rank2 = find_array_attr(attrs.value(), "grp_rank2_arr_i32_3");
            const auto *large = find_array_attr(attrs.value(), "grp_large_arr_needs_explicit");
            const auto *over = find_array_attr(attrs.value(), "grp_over_budget_arr");
            const auto *unsupported =
                find_array_attr(attrs.value(), "grp_unsupported_arr_opaque");
            const auto *enum_attr = find_array_attr(attrs.value(), "grp_scalar_arr_enum_i32_4");
            const auto *str_attr = find_array_attr(attrs.value(), "grp_rank1_arr_string_2x2");
            const auto *common = find_array_attr(attrs.value(), "common_scalar_arr");
            CHECK(scalar && rank1 && rank2 && large && over && unsupported && enum_attr &&
                  str_attr && common);
            if (scalar) {
                auto r = file.read_attribute("/attrs_group", scalar->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.f32.size() == 3);
            }
            if (rank1) {
                auto r = file.read_attribute("/attrs_group", rank1->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK(r.value().data.i64 ==
                          std::vector<int64_t>({-3, -1, 1, 3, 5, 7}));
                }
            }
            if (rank2) {
                CHECK(plan_array_attribute(*rank2, true).state == ReadState::Unsupported);
                auto r = file.read_attribute("/attrs_group", rank2->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
            }
            if (large) {
                const auto preview = plan_array_attribute(*large, false);
                CHECK(preview.state == ReadState::NeedsExplicit && !preview.read_allowed);
                auto r_preview = file.read_attribute("/attrs_group", large->name, preview.limits);
                CHECK(r_preview.ok() && r_preview.value().state == ReadState::OverBudget);
                const auto explicit_plan = plan_array_attribute(*large, true);
                CHECK(explicit_plan.state == ReadState::Success && explicit_plan.read_allowed);
                CHECK_U64(explicit_plan.expected_values, 60);
                CHECK_U64(explicit_plan.total_bytes, 60 * (2 + 8));
                auto r = file.read_attribute("/attrs_group", large->name, explicit_plan.limits);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK_U64(r.value().data.i64.size(), 60);
                    CHECK_I64(r.value().data.i64[0], 0);
                    CHECK_I64(r.value().data.i64[59], 59);
                }
            }
            if (over) {
                CHECK(plan_array_attribute(*over, false).state == ReadState::NeedsExplicit);
                const auto explicit_plan = plan_array_attribute(*over, true);
                CHECK(explicit_plan.state == ReadState::OverBudget && !explicit_plan.read_allowed);
                auto r = file.read_attribute("/attrs_group", over->name, explicit_plan.limits);
                CHECK(r.ok() && r.value().state == ReadState::OverBudget);
                if (r.ok()) CHECK(r.value().data.size() == 0);
            }
            if (unsupported) {
                const auto plan = plan_array_attribute(*unsupported, true);
                CHECK(plan.state == ReadState::Unsupported);
                CHECK(plan.note.find("Opaque") != std::string::npos);
                auto r = file.read_attribute("/attrs_group", unsupported->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
                if (r.ok()) CHECK(r.value().data.size() == 0);
            }
            if (enum_attr) {
                auto r = file.read_attribute("/attrs_group", enum_attr->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK(r.value().data.kind == ValueKind::Int64);
                    const std::string summary =
                        format_array_summary(enum_attr->type, r.value().data, 0);
                    CHECK(summary.find("Critical (2)") != std::string::npos);
                    CHECK(summary.find("Neg (-7)") != std::string::npos);
                }
            }
            if (str_attr) {
                auto r = file.read_attribute("/attrs_group", str_attr->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK(r.value().data.kind == ValueKind::String);
                    CHECK_U64(r.value().data.strings.size(), 8);
                    CHECK_TEXT(decode_string(r.value().data.strings[0],
                                             *str_attr->type.super).logical,
                               "中文");
                }
            }
            if (common) {
                auto r = file.read_attribute("/attrs_group", common->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({7, 8}));
            }
        }
    }
    {
        auto attrs = file.list_attributes("/scalar_f32_3");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_array_attr(attrs.value(), "ds_scalar_arr_i32_2");
            const auto *rank1 = find_array_attr(attrs.value(), "ds_rank1_arr_i32_2");
            const auto *rank2 = find_array_attr(attrs.value(), "ds_rank2_arr_i32_2");
            CHECK(scalar && rank1 && rank2);
            if (scalar) {
                auto r = file.read_attribute("/scalar_f32_3", scalar->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({-5, 6}));
            }
            if (rank1) {
                auto r = file.read_attribute("/scalar_f32_3", rank1->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({1, 2, 3, 4}));
            }
            if (rank2) {
                auto r = file.read_attribute("/scalar_f32_3", rank2->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
            }
        }
    }
    {
        auto desc = file.describe("/named_array_i32_2x3");
        CHECK(desc.ok() && desc.value().kind == ObjectKind::NamedDatatype &&
              desc.value().named_type &&
              desc.value().named_type->type_class == TypeClass::Array);
        auto attrs = file.list_attributes("/named_array_i32_2x3");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            CHECK(attrs.value().owner_kind == ObjectKind::NamedDatatype);
            const auto *scalar = find_array_attr(attrs.value(), "nt_scalar_arr_i16_2");
            const auto *rank1 = find_array_attr(attrs.value(), "nt_rank1_arr_i16_2");
            const auto *rank2 = find_array_attr(attrs.value(), "nt_rank2_arr_i16_2");
            CHECK(scalar && rank1 && rank2);
            if (scalar) {
                auto r = file.read_attribute("/named_array_i32_2x3", scalar->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({-8, 9}));
            }
            if (rank1) {
                auto r = file.read_attribute("/named_array_i32_2x3", rank1->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK(r.value().data.i64 == std::vector<int64_t>({0, 1, 2, 3}));
            }
            if (rank2) {
                auto r = file.read_attribute("/named_array_i32_2x3", rank2->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
            }
        }
    }

    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        const std::string good_path = "/tmp/h5b_array_good.h5";
        const std::string bad_path = "/tmp/h5b_array_bad.h5";
        haddr_t chunk_addr = 0;
        {
            hid_t f = H5Fcreate(good_path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
            CHECK(f >= 0);
            if (f >= 0) {
                const hsize_t dims[1] = {3};
                hid_t arr = H5Tarray_create2(H5T_STD_I32LE, 1, dims);
                CHECK(arr >= 0);
                const hsize_t space_dims[1] = {200};
                hid_t s = H5Screate_simple(1, space_dims, nullptr);
                hid_t p = H5Pcreate(H5P_DATASET_CREATE);
                const hsize_t chunk[1] = {50};
                H5Pset_chunk(p, 1, chunk);
                H5Pset_deflate(p, 4);
                hid_t d = H5Dcreate2(f, "chunked_array", arr, s, H5P_DEFAULT, p, H5P_DEFAULT);
                std::vector<int32_t> values(200 * 3);
                for (size_t i = 0; i < values.size(); ++i)
                    values[i] = static_cast<int32_t>(i);
                CHECK(H5Dwrite(d, arr, H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data()) >= 0);
                const hsize_t coord[1] = {0};
                unsigned mask = 0;
                hsize_t chunk_size = 0;
                CHECK(H5Dget_chunk_info_by_coord(d, coord, &mask, &chunk_addr, &chunk_size) >= 0);
                H5Dclose(d);
                H5Pclose(p);
                H5Sclose(s);
                H5Tclose(arr);
                H5Fclose(f);
            }
        }
        std::string bytes = read_whole_file(good_path);
        if (!bytes.empty() && chunk_addr + 8 < bytes.size()) {
            for (size_t i = 0; i < 8; ++i)
                bytes[static_cast<size_t>(chunk_addr) + i] = static_cast<char>(0xFF);
            std::ofstream out(bad_path, std::ios::binary);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        {
            auto bad = File::open_readonly(bad_path);
            CHECK(bad.ok());
            if (bad.ok()) {
                DataSelection sel;
                sel.start = {0};
                sel.count = {50};
                auto result = bad.value().read_dataset("/chunked_array", sel, wide);
                CHECK(result.ok());
                if (result.ok()) {
                    CHECK(result.value().state == ReadState::Error);
                    CHECK(result.value().data.size() == 0);
                    CHECK(!result.value().message.empty());
                }
            }
        }
        {
            auto good = File::open_readonly(good_path);
            CHECK(good.ok());
            if (good.ok()) {
                DataSelection sel;
                sel.start = {0};
                sel.count = {50};
                auto result = good.value().read_dataset("/chunked_array", sel, wide);
                CHECK(result.ok());
                if (result.ok()) {
                    CHECK(result.value().state == ReadState::Success);
                    CHECK(result.value().data.i64.size() == 150);
                    CHECK(result.value().data.i64[149] == 149);
                }
            }
        }
        std::error_code ec;
        std::filesystem::remove(good_path, ec);
        std::filesystem::remove(bad_path, ec);
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }
}

void test_comprehensive_file() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    File file = open_sample("comprehensive.h5");
    ReadLimits wide;
    wide.max_elements = 0;
    wide.max_bytes = 0;
    wide.max_vlen_alloc_bytes = 0;

    auto describe_ds = [&](const std::string &path) -> DatasetInfo {
        auto desc = file.describe(path);
        CHECK_MSG(desc.ok(), path + ": " + desc.error());
        if (!desc.ok() || !desc.value().dataset) return {};
        return *desc.value().dataset;
    };
    auto read_c = [&](const std::string &path, const CompoundSelection &sel,
                      const ReadLimits &limits = ReadLimits{}) -> CompoundRead {
        auto result = file.read_compound(path, sel, limits);
        CHECK_MSG(result.ok(), "read_compound " + path + ": " + result.error());
        if (!result.ok()) return {};
        return result.take();
    };
    auto find_field = [](const CompoundRead &read, const std::string &name)
        -> const CompoundFieldBuffer * {
        for (const auto &field : read.fields) {
            if (field.name == name) return &field;
        }
        return nullptr;
    };

    {
        const auto info = describe_ds("/compound_rank1");
        CHECK(info.type.type_class == TypeClass::Compound);
        CHECK_U64(info.type.members.size(), 6);
        CHECK_U64(info.type.size, 64);
        const std::vector<std::string> names = {"label", "big", "status",
                                                "id", "accel", "ratio"};
        const std::vector<size_t> offsets = {36, 8, 4, 0, 48, 16};
        for (size_t i = 0; i < names.size(); ++i) {
            CHECK_TEXT(info.type.members[i].name, names[i]);
            CHECK_U64(info.type.members[i].offset, offsets[i]);
        }
        const auto defaults = compound_default_fields(info.type);
        CHECK(defaults == names);
        const auto accel_support = analyze_compound_member(*info.type.members[4].type);
        CHECK(accel_support.readable && accel_support.is_array &&
              accel_support.kind == ValueKind::Float32);
        CHECK_U64(accel_support.values_per_record, 3);

        const CompoundRead r =
            read_c("/compound_rank1", {0, 4, {"id", "label", "status", "big", "ratio", "accel"}},
                   wide);
        CHECK(r.state == ReadState::Success && r.count == 4);
        CHECK_U64(r.fields.size(), 6);
        CHECK_TEXT(r.fields[0].name, "id");
        CHECK_TEXT(r.fields[5].name, "accel");
        const auto *id = find_field(r, "id");
        const auto *label = find_field(r, "label");
        const auto *status = find_field(r, "status");
        const auto *big = find_field(r, "big");
        const auto *ratio = find_field(r, "ratio");
        const auto *accel = find_field(r, "accel");
        CHECK(id && label && status && big && ratio && accel);
        if (id) CHECK(id->data.i64 == std::vector<int64_t>({0, 1, 2, 3}));
        if (big) {
            CHECK_U64(big->data.u64[1], 9007199254740993ULL);
            CHECK_U64(big->data.u64[2], UINT64_MAX);
            CHECK_U64(big->data.u64[3], UINT64_MAX - 2);
        }
        if (ratio) {
            CHECK_DOUBLE(ratio->data.f64[0], -10.0);
            CHECK_DOUBLE(ratio->data.f64[1], -9.75);
        }
        if (status) {
            CHECK_TEXT(compound_cell_value(status->type, status->data, 0), "Normal (0)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 1), "Warning (1)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 2), "Critical (2)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 3), "未定义 (7)");
        }
        if (label) {
            CHECK_TEXT(compound_cell_value(label->type, label->data, 0), "alpha");
            CHECK_TEXT(compound_cell_value(label->type, label->data, 1),
                       "a\tb\n\"q\"\\中");
            CHECK_TEXT(compound_cell_tsv(label->type, label->data, 1),
                       "\"a\\tb\\n\\\"q\\\"\\\\中\"");
            CHECK_TEXT(compound_cell_value(label->type, label->data, 2), "");
        }
        if (accel) {
            CHECK(accel->type.type_class == TypeClass::Array);
            CHECK(accel->data.kind == ValueKind::Float32);
            CHECK_U64(accel->data.f32.size(), 12);
            CHECK_DOUBLE(accel->data.f32[0], 0.5);
            CHECK_DOUBLE(accel->data.f32[1], -0.25);
            CHECK_DOUBLE(accel->data.f32[2], 0.0);
            CHECK_DOUBLE(accel->data.f32[3], 1.5);
            CHECK_DOUBLE(accel->data.f32[4], -1.25);
            CHECK_DOUBLE(accel->data.f32[5], 0.125);
            CHECK_TEXT(compound_cell_display(accel->type, accel->data, 1),
                       "[1.5, -1.25, 0.125]");
            CHECK_TEXT(compound_cell_value(accel->type, accel->data, 1),
                       "[1.5, -1.25, 0.125]");
            CHECK(compound_cell_detail(accel->type, accel->data, 1)
                      .find("Array[3]") != std::string::npos);
        }
        const std::string tsv = compound_rows_tsv(r, {"id", "label", "accel", "status"}, 10);
        std::istringstream in(tsv);
        std::string line;
        int line_count = 0;
        while (std::getline(in, line)) {
            ++line_count;
            CHECK(std::count(line.begin(), line.end(), '\t') == 4);
        }
        CHECK(line_count == 5);
        CHECK(tsv.find("10\t0\talpha\t[0.5, -0.25, 0]\tNormal (0)\n") != std::string::npos);
        CHECK(tsv.find("11\t1\t\"a\\tb\\n\\\"q\\\"\\\\中\"\t[1.5, -1.25, 0.125]\tWarning (1)\n") !=
              std::string::npos);
        CHECK(tsv.find("13\t3\trow\t[3.5, -3.25, 0.375]\t未定义 (7)\n") != std::string::npos);
    }
    {
        const CompoundRead page =
            read_c("/compound_rank1", {1000, 5, {"ratio", "accel", "id"}}, wide);
        CHECK(page.state == ReadState::Success && page.start == 1000 && page.count == 5);
        CHECK_TEXT(page.fields[0].name, "ratio");
        CHECK_TEXT(page.fields[1].name, "accel");
        CHECK_TEXT(page.fields[2].name, "id");
        const auto *id = find_field(page, "id");
        const auto *accel = find_field(page, "accel");
        CHECK(id && id->data.i64.front() == 1000 && id->data.i64.back() == 1004);
        CHECK(accel && accel->data.f32.size() == 15);
        CHECK(read_c("/compound_rank1", {1005, 1, {"id"}}, wide).state == ReadState::Error);
        CHECK(read_c("/compound_rank1", {1004, 1, {"id"}}, wide).state == ReadState::Success);
        CHECK(read_c("/compound_rank1", {0, 0, {"id"}}, wide).state == ReadState::Empty);
        CompoundSelection sel{0, 1000, {"id", "accel"}};
        CHECK(read_c("/compound_rank1", sel, ReadLimits{2999, 0, 0, true, false}).state ==
              ReadState::OverBudget);
        CHECK(read_c("/compound_rank1", sel, ReadLimits{3000, 0, 0, true, false}).state ==
              ReadState::Success);
    }
    {
        const CompoundRead r =
            read_c("/compound_scalar_mixed", {0, 1, {"id", "label", "accel", "status"}}, wide);
        CHECK(r.state == ReadState::Success && r.scalar_space && r.count == 1);
        const auto *id = find_field(r, "id");
        const auto *label = find_field(r, "label");
        const auto *accel = find_field(r, "accel");
        const auto *status = find_field(r, "status");
        CHECK(id && id->data.i64[0] == 42);
        CHECK(label && compound_cell_value(label->type, label->data, 0) == "标\t签\n\"x\"");
        CHECK(status && compound_cell_value(status->type, status->data, 0) == "Critical (2)");
        CHECK(accel && accel->data.f32.size() == 3);
        if (accel) {
            CHECK_TEXT(compound_cell_value(accel->type, accel->data, 0),
                       "[0.125, -0.25, 0.5]");
        }
        const std::string tsv = compound_rows_tsv(r, {"id", "label", "accel"}, 0);
        CHECK(tsv.find("0\t42\t\"标\\t签\\n\\\"x\\\"\"\t[0.125, -0.25, 0.5]\n") !=
              std::string::npos);
    }
    {
        const auto info = describe_ds("/compound_be_array2d");
        CHECK_U64(info.type.members.size(), 5);
        CHECK(info.type.members[3].type->array_dims == std::vector<uint64_t>({2, 3}));
        CHECK(info.type.members[3].type->super &&
              info.type.members[3].type->super->order == ByteOrder::Big);
        const CompoundRead r =
            read_c("/compound_be_array2d",
                   {0, 5, {"u64_be", "status_u64_be", "scale", "array2d", "text"}}, wide);
        CHECK(r.state == ReadState::Success && r.count == 5);
        const auto *u64 = find_field(r, "u64_be");
        const auto *status = find_field(r, "status_u64_be");
        const auto *scale = find_field(r, "scale");
        const auto *array2d = find_field(r, "array2d");
        const auto *text = find_field(r, "text");
        CHECK(u64 && status && scale && array2d && text);
        if (u64) {
            CHECK_U64(u64->data.u64[1], 9007199254740993ULL);
            CHECK_U64(u64->data.u64[2], UINT64_MAX);
            CHECK_U64(u64->data.u64[4], 18446744073709551613ULL);
        }
        if (status) {
            CHECK_TEXT(compound_cell_value(status->type, status->data, 0), "Zero (0)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 1),
                       "Above53 (9007199254740993)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 2),
                       "Max (18446744073709551615)");
            CHECK_TEXT(compound_cell_value(status->type, status->data, 3), "未定义 (7)");
        }
        if (scale) {
            CHECK_DOUBLE(scale->data.f32[0], 1.25);
            CHECK_DOUBLE(scale->data.f32[1], -2.5);
            CHECK(scale->data.f32[3] == 0.0f && std::signbit(scale->data.f32[3]));
            CHECK_DOUBLE(scale->data.f32[4], 1.0e10f);
        }
        if (array2d) {
            CHECK(array2d->data.kind == ValueKind::Int64);
            CHECK_U64(array2d->data.i64.size(), 30);
            const std::vector<int64_t> expected = {100, 101, 102, 103, 104, 105};
            CHECK(std::vector<int64_t>(array2d->data.i64.begin() + 6,
                                       array2d->data.i64.begin() + 12) == expected);
            CHECK_TEXT(compound_cell_display(array2d->type, array2d->data, 1), "Array[2 × 3]");
            CHECK_TEXT(compound_cell_value(array2d->type, array2d->data, 1),
                       "[[100, 101, 102], [103, 104, 105]]");
            const std::string detail =
                compound_cell_detail(array2d->type, array2d->data, 1);
            CHECK(detail.find("[100, 101, 102]") != std::string::npos);
            CHECK(detail.find("[103, 104, 105]") != std::string::npos);
            const std::string tsv = compound_rows_tsv(r, {"array2d"}, 0);
            CHECK(tsv.find("1\t[[100, 101, 102], [103, 104, 105]]\n") != std::string::npos);
        }
        if (text) {
            CHECK_TEXT(compound_cell_value(text->type, text->data, 0), "abc");
            CHECK_TEXT(compound_cell_value(text->type, text->data, 1), "a\tb");
            CHECK_TEXT(compound_cell_value(text->type, text->data, 2), "q\"\\");
            CHECK_TEXT(compound_cell_value(text->type, text->data, 3), "");
            CHECK_TEXT(compound_cell_value(text->type, text->data, 4), "last");
        }
    }
    {
        const auto info = describe_ds("/compound_array_variants");
        CHECK_U64(info.type.members.size(), 3);
        CHECK(info.type.members[0].type->array_dims == std::vector<uint64_t>({2}));
        CHECK(info.type.members[1].type->array_dims == std::vector<uint64_t>({2}));
        CHECK(info.type.members[2].type->array_dims == std::vector<uint64_t>({2}));
        const CompoundRead r =
            read_c("/compound_array_variants", {0, 2, {"enum_arr", "str_arr", "int_arr"}}, wide);
        CHECK(r.state == ReadState::Success && r.count == 2);
        const auto *enum_arr = find_field(r, "enum_arr");
        const auto *str_arr = find_field(r, "str_arr");
        const auto *int_arr = find_field(r, "int_arr");
        CHECK(enum_arr && str_arr && int_arr);
        if (enum_arr) {
            CHECK(enum_arr->type.type_class == TypeClass::Array &&
                  enum_arr->type.super &&
                  enum_arr->type.super->type_class == TypeClass::Enum);
            CHECK(enum_arr->data.kind == ValueKind::Int64);
            CHECK_U64(enum_arr->data.i64.size(), 4);
            CHECK(enum_arr->data.i64 == std::vector<int64_t>({0, 2, 7, -7}));
            const std::string s0 = compound_cell_display(enum_arr->type, enum_arr->data, 0);
            CHECK(s0.find("Normal (0)") != std::string::npos);
            CHECK(s0.find("Critical (2)") != std::string::npos);
            const std::string s1 = compound_cell_value(enum_arr->type, enum_arr->data, 1);
            CHECK(s1.find("未定义 (7)") != std::string::npos);
            CHECK(s1.find("Neg (-7)") != std::string::npos);
        }
        if (str_arr) {
            CHECK(str_arr->type.type_class == TypeClass::Array &&
                  str_arr->type.super &&
                  str_arr->type.super->type_class == TypeClass::String);
            CHECK(str_arr->data.kind == ValueKind::String);
            CHECK_U64(str_arr->data.strings.size(), 4);
            CHECK_U64(str_arr->data.strings[0].size(), 12);
            CHECK_TEXT(decode_string(str_arr->data.strings[0], *str_arr->type.super).logical,
                       "a\tb");
            CHECK_TEXT(decode_string(str_arr->data.strings[1], *str_arr->type.super).logical,
                       "中文");
            CHECK_TEXT(decode_string(str_arr->data.strings[2], *str_arr->type.super).logical,
                       "q\"\\");
            CHECK_TEXT(decode_string(str_arr->data.strings[3], *str_arr->type.super).logical,
                       "line\n");
            const std::string summary =
                compound_cell_display(str_arr->type, str_arr->data, 1);
            CHECK(summary.find('\t') == std::string::npos);
            CHECK(summary.find('\n') == std::string::npos);
            const std::string full = compound_cell_value(str_arr->type, str_arr->data, 1);
            CHECK(full.find('\n') != std::string::npos);
            const std::string tsv = compound_cell_tsv(str_arr->type, str_arr->data, 1);
            CHECK(tsv.find('\t') == std::string::npos);
            CHECK(tsv.find('\n') == std::string::npos);
            CHECK(tsv.find("\\n") != std::string::npos);
        }
        if (int_arr) {
            CHECK(int_arr->data.kind == ValueKind::UInt64);
            CHECK(int_arr->data.u64 == std::vector<uint64_t>({1, 65535, 0, 42}));
            CHECK_TEXT(compound_cell_display(int_arr->type, int_arr->data, 0),
                       "[1, 65535]");
            CHECK_TEXT(compound_cell_value(int_arr->type, int_arr->data, 1), "[0, 42]");
        }
        const std::string tsv = compound_rows_tsv(r, {"int_arr", "enum_arr"}, 0);
        std::istringstream in(tsv);
        std::string line;
        int lines = 0;
        while (std::getline(in, line)) {
            ++lines;
            CHECK(std::count(line.begin(), line.end(), '\t') == 2);
        }
        CHECK(lines == 3);
        CHECK(tsv.find("0\t[1, 65535]\t[Normal (0), Critical (2)]\n") != std::string::npos);
        CHECK(tsv.find("1\t[0, 42]\t[未定义 (7), Neg (-7)]\n") != std::string::npos);
    }
    {
        auto attrs = file.list_attributes("/compound_group");
        CHECK(attrs.ok());
        if (attrs.ok()) {
            const auto *scalar = find_array_attr(attrs.value(), "grp_comp_scalar");
            const auto *rank1 = find_array_attr(attrs.value(), "grp_comp_rank1");
            const auto *rank2 = find_array_attr(attrs.value(), "grp_comp_rank2");
            CHECK(scalar && rank1 && rank2);
            if (scalar) {
                auto r = file.read_compound_attribute("/compound_group", scalar->name,
                                                      {0, 0, {"id", "label", "accel"}}, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    const auto *label = find_field(r.value(), "label");
                    const auto *accel = find_field(r.value(), "accel");
                    CHECK(label && compound_cell_value(label->type, label->data, 0) ==
                                        "grp\tattr");
                    CHECK(accel && accel->data.f32.size() == 3);
                }
            }
            if (rank1) {
                auto r = file.read_compound_attribute(
                    "/compound_group", rank1->name, {0, 0, {"id", "accel", "status"}}, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    CHECK_U64(r.value().count, 3);
                    const auto *accel = find_field(r.value(), "accel");
                    CHECK(accel && accel->data.f32.size() == 9);
                    const auto *status = find_field(r.value(), "status");
                    CHECK(status && compound_cell_value(status->type, status->data, 1) ==
                                        "Critical (2)");
                }
            }
            if (rank2) {
                auto r = file.read_compound_attribute("/compound_group", rank2->name,
                                                      {0, 0, {"id"}}, wide);
                CHECK(r.ok() && r.value().state == ReadState::Unsupported);
            }
        }
        const auto standalone_scalar = describe_ds("/standalone_array_scalar");
        const DataRead s = read_dataset(file, "/standalone_array_scalar", {}, wide);
        CHECK(s.state == ReadState::Success);
        if (s.state == ReadState::Success) {
            CHECK_TEXT(format_array_summary(standalone_scalar.type, s.data, 0),
                       "[7.5, -1.5, 2.25]");
        }
        const auto standalone_rank1 = describe_ds("/standalone_array_rank1");
        const DataRead r = read_dataset(file, "/standalone_array_rank1",
                                        full_selection(standalone_rank1.space), wide);
        CHECK(r.state == ReadState::Success && r.data.f32.size() == 18);
        if (r.state == ReadState::Success) {
            CHECK_TEXT(format_array_full(standalone_rank1.type, r.data, 6),
                       "[[10, 11, 12], [13, 14, 15]]");
        }
        auto root_attrs = file.list_attributes("/");
        CHECK(root_attrs.ok());
        if (root_attrs.ok()) {
            const auto *scalar = find_array_attr(root_attrs.value(),
                                                 "standalone_array_attr_scalar");
            const auto *rank1 = find_array_attr(root_attrs.value(),
                                                "standalone_array_attr_rank1");
            CHECK(scalar && rank1);
            if (scalar) {
                auto ar = file.read_attribute("/", scalar->name, wide);
                CHECK(ar.ok() && ar.value().state == ReadState::Success);
                if (ar.ok()) CHECK(ar.value().data.i64 ==
                                   std::vector<int64_t>({1, 2, 3, 4, 5, 6}));
            }
            if (rank1) {
                auto ar = file.read_attribute("/", rank1->name, wide);
                CHECK(ar.ok() && ar.value().state == ReadState::Success);
                if (ar.ok()) CHECK_U64(ar.value().data.f32.size(), 18);
            }
        }
        auto ds_attrs = file.list_attributes("/standalone_array_scalar");
        CHECK(ds_attrs.ok());
        if (ds_attrs.ok()) {
            const auto *comp_attr = find_array_attr(ds_attrs.value(), "ds_comp_scalar");
            const auto *arr_attr = find_array_attr(ds_attrs.value(), "ds_array_attr_rank1");
            CHECK(comp_attr && arr_attr);
            if (comp_attr) {
                auto r = file.read_compound_attribute("/standalone_array_scalar", comp_attr->name,
                                                      {0, 0, {"id", "accel"}}, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) {
                    const auto *accel = find_field(r.value(), "accel");
                    CHECK(accel && accel->data.f32.size() == 3);
                }
            }
            if (arr_attr) {
                auto r = file.read_attribute("/standalone_array_scalar", arr_attr->name, wide);
                CHECK(r.ok() && r.value().state == ReadState::Success);
                if (r.ok()) CHECK_U64(r.value().data.f32.size(), 4);
            }
        }
    }
}

void test_array_session() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;

    auto opened = FileSession::open(sample_path("arrays.h5"));
    CHECK(opened.ok());
    if (!opened.ok()) return;
    auto session = opened.take();
    std::string error;

    CHECK(session->navigate_to_path("/scalar_f32_3", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.info && view.info->type.type_class == TypeClass::Array);
        CHECK(view.array_plan.state == ReadState::Success && view.array_plan.read_allowed);
        CHECK(view.array_read_attempted && view.array_read.state == ReadState::Success);
        CHECK_U64(view.array_read.data.f32.size(), 3);
        CHECK_U64(session->stats().dataset_read_executions, 1);
        CHECK(!supports_plot_view(*view.info));
        CHECK(!supports_heatmap_view(*view.info));
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(error.find("Array") != std::string::npos);
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
        CHECK(view.view_mode == DatasetViewMode::Table);
        RangeViewState range;
        CHECK(!session->set_dataset_range(range, error));
        CHECK(error.find("Array") != std::string::npos);

        const ObjectPreview p = session->preview_for_location(true);
        CHECK(p.kind == PreviewKind::NumericArray);
        CHECK_TEXT(p.text, "[1.5, -2.25, 3.75]");
        CHECK(p.has_full_value && p.full_value == p.text);
    }

    CHECK(session->navigate_to_path("/rank1_f32_2x3", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.array_plan.state == ReadState::Success);
        CHECK_U64(view.array_plan.record_count, 4);
        CHECK_U64(view.array_read.data.f32.size(), 24);
        const uint64_t exec_before = session->stats().dataset_read_executions;
        CHECK(session->set_array_view_state(view.array, error));
        CHECK_U64(session->stats().dataset_read_executions, exec_before);

        viewer::ArrayViewState paged;
        paged.page_size = 2;
        paged.record_start = 2;
        CHECK(session->set_array_view_state(paged, error));
        CHECK_U64(session->dataset_view()->array_plan.record_start, 2);
        CHECK_U64(session->dataset_view()->array_plan.record_count, 2);
        CHECK_U64(session->dataset_view()->array_read.data.f32.size(), 12);
        CHECK_DOUBLE(session->dataset_view()->array_read.data.f32[0], 12.0);
        CHECK_U64(session->stats().dataset_read_executions, exec_before + 1);

        viewer::ArrayViewState other = paged;
        other.record_start = 1;
        CHECK(session->set_array_view_state(other, error));
        CHECK_U64(session->stats().dataset_read_executions, exec_before + 2);
        CHECK_DOUBLE(session->dataset_view()->array_read.data.f32[0], 6.0);
        CHECK(session->set_array_view_state(paged, error));
        CHECK_U64(session->stats().dataset_read_executions, exec_before + 2);

        viewer::ArrayViewState invalid = paged;
        invalid.record_start = 99;
        CHECK(!session->set_array_view_state(invalid, error));
        CHECK(session->dataset_view()->array_plan.state == ReadState::InvalidRange);
        CHECK_U64(session->dataset_view()->array.record_start, 99);
        CHECK(!session->dataset_view()->array_read_attempted);
        const uint64_t exec_invalid = session->stats().dataset_read_executions;
        CHECK(!session->set_array_view_state(invalid, error));
        CHECK_U64(session->stats().dataset_read_executions, exec_invalid);

        // View state survives switching objects and resets on refresh.
        CHECK(session->navigate_to_path("/scalar_f32_3", error));
        CHECK(session->navigate_to_path("/rank1_f32_2x3", error));
        CHECK_U64(session->dataset_view()->array.page_size, 2);
        CHECK_U64(session->dataset_view()->array.record_start, 99);
        viewer::ArrayViewState fixed = paged;
        CHECK(session->set_array_view_state(fixed, error));
        CHECK(session->refresh_location(error));
        CHECK_U64(session->dataset_view()->array.page_size,
                 default_settings().display.page_1d_default_elements);
        CHECK_U64(session->dataset_view()->array.record_start, 0);
        CHECK(session->dataset_view()->array_plan.state == ReadState::Success);
    }

    // Preview summaries/truncation for all root Dataset kinds.
    CHECK(session->navigate_to_path("/", error));
    {
        const auto listing = session->current_listing();
        CHECK(listing != nullptr);
        if (listing) {
            const auto *scalar = find_entry(*listing, "scalar_f32_3");
            const auto *rank1 = find_entry(*listing, "rank1_f32_2x3");
            const auto *rank2 = find_entry(*listing, "rank2_metadata_i32");
            const auto *unsupported = find_entry(*listing, "unsupported_nested_array");
            const auto *paged = find_entry(*listing, "rank1_i16_3_paged");
            CHECK(scalar && rank1 && rank2 && unsupported && paged);
            if (scalar) {
                const auto p = session->preview_for_entry(*scalar, true);
                CHECK(p.kind == PreviewKind::NumericArray);
                CHECK_TEXT(p.text, "[1.5, -2.25, 3.75]");
                CHECK(p.has_full_value && !p.truncated);
            }
            if (rank1) {
                const auto p = session->preview_for_entry(*rank1, true);
                CHECK(p.kind == PreviewKind::NumericArray);
                CHECK(p.truncated && !p.has_full_value);
                CHECK(p.text.find("Array[2 × 3]") != std::string::npos);
                CHECK(p.detail.find("仅显示前 1 条记录") != std::string::npos);
            }
            if (rank2) {
                const auto p = session->preview_for_entry(*rank2, true);
                CHECK(p.kind == PreviewKind::Unsupported);
                CHECK(p.detail.find("Rank 2+") != std::string::npos);
            }
            if (unsupported) {
                const auto p = session->preview_for_entry(*unsupported, true);
                CHECK(p.kind == PreviewKind::Unsupported);
                CHECK(p.detail.find("嵌套 Array") != std::string::npos);
            }
            if (paged) {
                const auto p = session->preview_for_entry(*paged, true);
                CHECK(p.kind == PreviewKind::NumericArray);
                CHECK(p.truncated && !p.has_full_value);
                CHECK(p.text.find("[1, 2, 3]") != std::string::npos);
                CHECK(p.detail.find("仅显示前 2 条记录") != std::string::npos);
                CHECK(p.detail.find("2,501") != std::string::npos);
            }
        }
    }

    // Budget-dependent Array reads + failure signature isolation + retry.
    CHECK(session->navigate_to_path("/rank1_i16_3_paged", error));
    {
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.array_plan.state == ReadState::Success);
        CHECK_U64(view.array_plan.record_count, 1000);
        CHECK_U64(view.array_read.data.i64.size(), 3000);
        AppSettings tiny = default_settings();
        tiny.resource.max_read_elements = 100;
        session->apply_settings(tiny);
        CHECK(session->dataset_view()->array_plan.state == ReadState::OverBudget);
        CHECK(!session->dataset_view()->array_read_attempted);
        session->apply_settings(AppSettings{});
        CHECK(session->dataset_view()->array_plan.state == ReadState::Success);
        CHECK(session->dataset_view()->array_read_attempted);

        DataSelection sel;
        sel.start = {0};
        sel.count = {1}; // 3 internal values
        ReadLimits small;
        small.max_elements = 2;
        small.max_bytes = 0;
        small.max_vlen_alloc_bytes = 0;
        small.allow_vlen = false;
        const uint64_t exec_before = session->stats().dataset_read_executions;
        const auto &failed =
            session->read_array_dataset_cached("/rank1_f32_2x3", sel, small);
        CHECK(failed.result_ok && failed.read.state == ReadState::OverBudget);
        CHECK_U64(session->stats().dataset_read_executions, exec_before + 1);
        ReadLimits larger;
        larger.max_elements = 6;
        larger.max_bytes = 0;
        larger.max_vlen_alloc_bytes = 0;
        larger.allow_vlen = false;
        const auto &good = session->read_array_dataset_cached("/rank1_f32_2x3", sel, larger);
        CHECK(good.result_ok && good.read.state == ReadState::Success);
        CHECK_U64(session->stats().dataset_read_executions, exec_before + 2);
        const auto &hit = session->read_array_dataset_cached("/rank1_f32_2x3", sel, larger);
        CHECK(hit.result_ok && hit.read.state == ReadState::Success);
        CHECK_U64(session->stats().dataset_read_executions, exec_before + 2);
    }

    // Array Attribute previews, auto vs explicit budget, error, object isolation
    // and refresh/view-state lifecycle.
    {
        const auto &attrs = session->ensure_attributes("/attrs_group");
        CHECK(attrs.loaded && !attrs.failed);
        const auto *scalar = find_array_attr(attrs.list, "grp_scalar_arr_f32_3");
        const auto *large = find_array_attr(attrs.list, "grp_large_arr_needs_explicit");
        const auto *over = find_array_attr(attrs.list, "grp_over_budget_arr");
        const auto *unsupported = find_array_attr(attrs.list, "grp_unsupported_arr_opaque");
        const auto *rank2 = find_array_attr(attrs.list, "grp_rank2_arr_i32_3");
        const auto *common_group = find_array_attr(attrs.list, "common_scalar_arr");
        CHECK(scalar && large && over && unsupported && rank2 && common_group);
        if (scalar) {
            const ObjectPreview p = session->attribute_preview("/attrs_group", *scalar, true);
            CHECK(p.kind == PreviewKind::NumericArray);
            CHECK_TEXT(p.text, "[1.5, -2.25, 3.75]");
            CHECK(p.has_full_value);
        }
        if (large) {
            const ObjectPreview p = session->attribute_preview("/attrs_group", *large, true);
            CHECK(p.kind == PreviewKind::NeedsExplicit);
            CHECK(!p.has_value_for_copy);
            const ArrayPlan preview_plan = plan_array_attribute(*large, false, session->settings());
            CHECK(preview_plan.state == ReadState::NeedsExplicit);
            const auto &preview_fail = session->read_array_attribute_cached(
                "/attrs_group", large->name, preview_plan.limits);
            CHECK(preview_fail.result_ok && preview_fail.read.state == ReadState::OverBudget);
            const ArrayPlan explicit_plan = plan_array_attribute(*large, true, session->settings());
            CHECK(explicit_plan.state == ReadState::Success);
            const uint64_t exec_before = session->stats().attribute_read_executions;
            const auto &cached = session->read_array_attribute_cached(
                "/attrs_group", large->name, explicit_plan.limits);
            CHECK(cached.result_ok && cached.read.state == ReadState::Success);
            CHECK_U64(cached.read.data.i64.size(), 60);
            CHECK_U64(session->stats().attribute_read_executions, exec_before + 1);
            const auto &hit = session->read_array_attribute_cached(
                "/attrs_group", large->name, explicit_plan.limits);
            CHECK(hit.result_ok && hit.read.state == ReadState::Success);
            CHECK_U64(session->stats().attribute_read_executions, exec_before + 1);

            ArrayAttributeViewState view_state;
            view_state.explicit_detail = true;
            CHECK(session->set_array_attribute_view_state("/attrs_group", *large, view_state,
                                                          error));
            CHECK(session->array_attribute_view("/attrs_group", *large).explicit_detail);
            CHECK(session->refresh_attributes("/attrs_group", error));
            const auto &fresh_attrs = session->ensure_attributes("/attrs_group");
            const auto *large_after =
                find_array_attr(fresh_attrs.list, "grp_large_arr_needs_explicit");
            CHECK(large_after != nullptr);
            if (large_after) {
                CHECK(!session->array_attribute_view("/attrs_group", *large_after)
                           .explicit_detail);
                const ObjectPreview p =
                    session->attribute_preview("/attrs_group", *large_after, true);
                CHECK(p.kind == PreviewKind::NeedsExplicit);
            }
        }
        if (over) {
            const ObjectPreview p = session->attribute_preview("/attrs_group", *over, true);
            CHECK(p.kind == PreviewKind::NeedsExplicit);
            const ArrayPlan explicit_plan = plan_array_attribute(*over, true, session->settings());
            CHECK(explicit_plan.state == ReadState::OverBudget);
        }
        if (unsupported) {
            const ObjectPreview p =
                session->attribute_preview("/attrs_group", *unsupported, true);
            CHECK(p.kind == PreviewKind::Unsupported);
            CHECK(!p.has_value_for_copy);
        }
        if (rank2) {
            const ObjectPreview p = session->attribute_preview("/attrs_group", *rank2, true);
            CHECK(p.kind == PreviewKind::Unsupported);
        }
        if (common_group) {
            auto root_attrs = session->ensure_attributes("/");
            const auto *common_root = find_array_attr(root_attrs.list, "common_scalar_arr");
            CHECK(common_root != nullptr);
            if (common_root) {
                const auto &r1 =
                    session->read_array_attribute_cached("/", common_root->name,
                                                         plan_array_attribute(*common_root, true,
                                                                              session->settings())
                                                             .limits);
                const auto &r2 =
                    session->read_array_attribute_cached("/attrs_group", common_group->name,
                                                         plan_array_attribute(*common_group, true,
                                                                              session->settings())
                                                             .limits);
                CHECK(r1.result_ok && r1.read.state == ReadState::Success);
                CHECK(r2.result_ok && r2.read.state == ReadState::Success);
                if (r1.result_ok && r2.result_ok) {
                    CHECK(r1.read.data.i64 == std::vector<int64_t>({-1, 42}));
                    CHECK(r2.read.data.i64 == std::vector<int64_t>({7, 8}));
                }
            }
        }
        if (scalar) {
            // Object/attribute identity failure isolation: a missing attribute
            // returns an Error preview state (not Unsupported/OverBudget).
            AttributeInfo missing = *scalar;
            missing.name = "missing_array_attr";
            const ObjectPreview p = session->attribute_preview("/attrs_group", missing, true);
            CHECK(p.kind == PreviewKind::Error);
            CHECK(p.is_error);
            CHECK(!p.detail.empty());
        }
    }

    // Compound + Array session: field/order/cache isolation, pagination, preview.
    {
        auto comp_opened = FileSession::open(sample_path("comprehensive.h5"));
        CHECK(comp_opened.ok());
        if (comp_opened.ok()) {
            auto comp = comp_opened.take();
            CHECK(comp->navigate_to_path("/compound_rank1", error));
            DatasetViewState &view = *comp->dataset_view();
            CHECK_U64(view.compound.fields.size(), 6);
            CHECK(view.compound_plan.state == ReadState::Success);
            CHECK(view.read_attempted);
            const auto *accel0 = [&]() -> const core::CompoundFieldBuffer * {
                for (const auto &f : view.compound_read.fields)
                    if (f.name == "accel") return &f;
                return nullptr;
            }();
            CHECK(accel0 && accel0->data.f32.size() == 3000);
            const uint64_t exec0 = comp->stats().dataset_read_executions;
            CHECK(exec0 == 1);

            CompoundViewState reordered = view.compound;
            std::reverse(reordered.fields.begin(), reordered.fields.end());
            CHECK(comp->set_compound_view_state(reordered, error));
            CHECK_U64(comp->stats().dataset_read_executions, 1);
            CompoundViewState subset = reordered;
            subset.fields = {"accel", "id"};
            CHECK(comp->set_compound_view_state(subset, error));
            CHECK_U64(comp->stats().dataset_read_executions, 2);
            CompoundViewState paged = subset;
            paged.page_size = 5;
            paged.record_start = 1000;
            CHECK(comp->set_compound_view_state(paged, error));
            CHECK_U64(comp->dataset_view()->compound_plan.count, 5);
            CHECK_U64(comp->stats().dataset_read_executions, 3);
            const auto *pid = [&]() -> const core::CompoundFieldBuffer * {
                for (const auto &f : comp->dataset_view()->compound_read.fields)
                    if (f.name == "id") return &f;
                return nullptr;
            }();
            CHECK(pid && pid->data.i64.front() == 1000 && pid->data.i64.back() == 1004);
            const auto *paccel = [&]() -> const core::CompoundFieldBuffer * {
                for (const auto &f : comp->dataset_view()->compound_read.fields)
                    if (f.name == "accel") return &f;
                return nullptr;
            }();
            CHECK(paccel && paccel->data.f32.size() == 15);
            CHECK_TEXT(compound_cell_display(paccel->type, paccel->data, 0),
                       "[1000.5, -1000.25, 125]");
            const std::string tsv = compound_rows_tsv(comp->dataset_view()->compound_read,
                                                      {"id", "accel"}, 1000);
            CHECK(tsv.find("1000\t1000\t[1000.5, -1000.25, 125]\n") != std::string::npos);
            CompoundViewState tail = paged;
            tail.record_start = 1004;
            tail.page_size = 10;
            CHECK(comp->set_compound_view_state(tail, error));
            CHECK_U64(comp->dataset_view()->compound_plan.count, 1);
            CHECK_U64(comp->stats().dataset_read_executions, 4);
            CompoundViewState invalid = paged;
            invalid.record_start = 1005;
            CHECK(!comp->set_compound_view_state(invalid, error));
            CHECK(comp->dataset_view()->compound_plan.state == ReadState::InvalidRange);
            CHECK(!comp->dataset_view()->read_attempted);
            CHECK_U64(comp->stats().dataset_read_executions, 4);
            CHECK(!comp->set_dataset_view_mode(DatasetViewMode::Curve, error));
            CHECK(error.find("Compound") != std::string::npos);
            CHECK(!comp->set_dataset_view_mode(DatasetViewMode::Heatmap, error));
            CHECK(comp->refresh_location(error));
            CHECK_U64(comp->dataset_view()->compound.fields.size(), 6);
            CHECK_U64(comp->dataset_view()->compound.record_start, 0);
            CHECK(comp->dataset_view()->compound_plan.state == ReadState::Success);

            // Preview with Array member stays bounded (2 records <= list budget).
            CHECK(comp->navigate_to_path("/", error));
            const auto listing = comp->current_listing();
            if (listing) {
                const auto *entry = find_entry(*listing, "compound_rank1");
                CHECK(entry != nullptr);
                if (entry) {
                    const ObjectPreview p = comp->preview_for_entry(*entry, true);
                    CHECK(p.kind == PreviewKind::Compound);
                    CHECK(p.truncated);
                    CHECK(p.text.find("accel=") != std::string::npos);
                }
            }
        }
    }

    // Multi-file tab cache isolation + session close handle release.
    {
        auto comp_opened = FileSession::open(sample_path("comprehensive.h5"));
        CHECK(comp_opened.ok());
        std::unique_ptr<FileSession> other;
        if (comp_opened.ok()) other = comp_opened.take();
        auto arrays_opened = FileSession::open(sample_path("arrays.h5"));
        CHECK(arrays_opened.ok());
        std::unique_ptr<FileSession> third;
        if (arrays_opened.ok()) third = arrays_opened.take();
        if (third) {
            third->reset_stats();
            DataSelection sel;
            sel.start = {0};
            sel.count = {1};
            ReadLimits limits;
            limits.max_elements = 6;
            const auto &r = third->read_array_dataset_cached("/rank1_f32_2x3", sel, limits);
            CHECK(r.result_ok && r.read.state == ReadState::Success);
            CHECK_U64(third->stats().dataset_read_executions, 1);
            const auto &hit = third->read_array_dataset_cached("/rank1_f32_2x3", sel, limits);
            CHECK(hit.result_ok);
            CHECK_U64(third->stats().dataset_read_executions, 1);
        }
        if (other) {
            CHECK(other->navigate_to_path("/compound_rank1", error));
            CHECK(other->dataset_view()->compound_plan.state == ReadState::Success);
        }
        // Closing one tab does not disturb the other.
        third.reset();
        if (other) {
            CHECK(other->navigate_to_path("/", error));
            CHECK(other->current_listing() != nullptr);
        }
        CHECK(session->navigate_to_path("/scalar_f32_3", error));
        CHECK(session->dataset_view()->array_read.state == ReadState::Success);
    }
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        {
            auto handle_session = open_session_sample("arrays.h5");
            std::string e;
            CHECK(handle_session->navigate_to_path("/rank1_f32_2x3", e));
            (void)handle_session->preview_for_location(true);
            (void)handle_session->ensure_attributes("/attrs_group");
            CHECK(handle_session->navigate_to_path("/scalar_f32_3", e));
            (void)handle_session->ensure_attributes("/scalar_f32_3");
            const auto &attrs = handle_session->ensure_attributes("/attrs_group");
            const auto *large = find_array_attr(attrs.list, "grp_large_arr_needs_explicit");
            if (large) {
                (void)handle_session->read_array_attribute_cached(
                    "/attrs_group", large->name, plan_array_attribute(*large, true,
                                                                     handle_session->settings())
                                              .limits);
            }
        }
        CHECK_U64(static_cast<uint64_t>(count_open_objects()),
                  static_cast<uint64_t>(baseline));
    }
}

} // namespace

} // namespace

int main() {
    std::cout << "HDF5 " << h5b::core::hdf5_version_string() << " core tests\n";
    std::vector<std::pair<std::string, std::string>> snapshots;
    for (const char *name : {"basic.h5", "types.h5", "containers.h5", "ranges.h5",
                             "plots.h5", "h04_2.h5", "enums.h5", "compounds.h5",
                             "arrays.h5", "comprehensive.h5", "special.h5",
                             "vds_source.h5"}) {
        const std::string path = sample_path(name);
        snapshots.emplace_back(path, read_whole_file(path));
    }
    test_paths();
    test_platform_path_helpers();
    test_text_and_format();
    test_open_errors();
    test_basic_file();
    test_types_file();
    test_containers_file();
    test_special_file();
    test_session();
    test_session_cycles_and_autopreview();
    test_enum_model();
    test_compound_model();
    test_content_plans();
    test_enums_file();
    test_compounds_file();
    test_compound_session();
    test_array_model();
    test_arrays_file();
    test_comprehensive_file();
    test_array_session();
    test_session_cache_retry_after_preview_budget();
    test_range_model();
    test_ranges_file_paging();
    test_ranges_file_matrix_and_slices();
    test_cache_invalidation_and_stats();
    test_selection_boundaries_and_resources();
    test_read_cache_lru_and_view_state_lru();
    test_settings_and_budgets();
    test_settings_apply_session();
    test_plot_model();
    test_plot_session_rank1_regression();
    test_plot_session_matrix_and_nd();
    test_heatmap_model_and_session();
    test_files_remain_readonly(snapshots);
    std::error_code ec;
    std::filesystem::remove("/tmp/h5b_test_not_hdf5.txt", ec);
    std::cout << (g_failures == 0 ? "PASSED " : "FAILED ") << g_checks << " checks, "
              << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
