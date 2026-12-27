#include "core/error.hpp"
#include "core/file.hpp"
#include "core/path.hpp"
#include "core/space.hpp"
#include "core/types.hpp"
#include "document/session.hpp"
#include "platform/path.hpp"
#include "viewer/content.hpp"
#include "viewer/format.hpp"
#include "viewer/plot_view.hpp"
#include "viewer/range_view.hpp"
#include "viewer/text.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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
        CHECK(read.state == ReadState::Unsupported);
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
        CHECK(read.state == ReadState::Unsupported);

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
        CHECK(computed_first_frame <= viewer::budgets().auto_preview_objects_per_frame);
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

void test_content_plans() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    const BudgetConfig &cfg = budgets();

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
              plan.selection.count[0] == cfg.page_1d_default_elements);
        CHECK(plan.expected_elements == cfg.page_1d_default_elements);
        CHECK_U64(plan.window.total_rows, 5000);
        CHECK_U64(plan.window.row_start, 0);
        CHECK_U64(plan.window.row_count, cfg.page_1d_default_elements);
        const auto preview = plan_dataset_preview(info);
        CHECK(preview.presentation == ContentPresentation::NumericTable);
        CHECK(preview.selection.count.size() == 1 && preview.selection.count[0] == cfg.list_elements);
        CHECK(preview.limits.max_elements == cfg.list_elements);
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
        CHECK_U64(plan.selection.count[0], cfg.matrix_default_rows);
        CHECK_U64(plan.selection.count[1], cfg.matrix_default_cols);
        CHECK(plan.expected_elements ==
              static_cast<uint64_t>(cfg.matrix_default_rows) * cfg.matrix_default_cols);
        CHECK(plan.selection_is_partial);
        const auto preview = plan_dataset_preview(info);
        CHECK(preview.selection.count[0] == 1);
        CHECK(preview.selection.count[1] == cfg.list_elements);
        CHECK(preview.expected_elements == cfg.list_elements);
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
        CHECK(plan.limits.max_vlen_alloc_bytes == cfg.main_vlen_alloc_bytes);
        const auto preview = plan_dataset_preview(vlen);
        CHECK(preview.pre_state == ReadState::Success);
        CHECK(preview.limits.max_vlen_alloc_bytes == cfg.list_vlen_alloc_bytes);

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
        CHECK(arr_plan.selection.count[0] == cfg.main_vlen_string_elements);
        CHECK(arr_plan.selection_is_partial);
        const auto small_vlen_array =
            make_dataset_info(make_string_type(8, true), make_simple_space({3}));
        CHECK(plan_dataset_preview(small_vlen_array).pre_state == ReadState::Success);
        CHECK(plan_dataset_preview(small_vlen_array).selection.count[0] == 3);

        const auto fixed_array =
            make_dataset_info(make_string_type(16, false), make_simple_space({5000}));
        const auto fixed_plan = plan_dataset_content(fixed_array);
        CHECK(fixed_plan.presentation == ContentPresentation::StringTable);
        CHECK(fixed_plan.expected_elements == cfg.main_string_elements);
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
        CHECK(vlen_granted.limits.max_elements == cfg.attr_explicit_vlen_elements);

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
        too_many.space = make_simple_space({cfg.attr_explicit_elements + 1});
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
        CHECK_U64(state1.page_size, budgets().page_1d_default_elements);
        CHECK_U64(state1.start, 0);

        const auto info2 = make_dataset_info(make_float_type(8), make_simple_space({300, 200}));
        const auto state2 = default_range_state(info2);
        CHECK(state2.kind == RangeViewKind::Matrix2D);
        CHECK_U64(state2.row_count, budgets().matrix_default_rows);
        CHECK_U64(state2.col_count, budgets().matrix_default_cols);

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
        bad.col_count = 257; // > 256 columns
        plan = plan_dataset_range(wide, bad);
        CHECK(plan.pre_state == ReadState::OverBudget);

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

void test_plot_model() {
    using namespace h5b::core;
    using namespace h5b::viewer;
    const BudgetConfig &cfg = budgets();

    // Supports only readable Rank=1 numeric standard types.
    {
        CHECK(supports_plot_view(make_plot_dataset_info(ValueKind::Float64, 100)));
        CHECK(supports_plot_view(make_plot_dataset_info(ValueKind::Int64, 100)));
        CHECK(supports_plot_view(make_plot_dataset_info(ValueKind::UInt64, 100)));
        CHECK(supports_plot_view(make_plot_dataset_info(ValueKind::Float32, 100)));
        CHECK(!supports_plot_view(make_dataset_info(make_float_type(8), make_scalar_space())));
        CHECK(!supports_plot_view(make_dataset_info(make_float_type(8), make_simple_space({3, 4}))));
        CHECK(!supports_plot_view(make_dataset_info(make_string_type(8, true), make_simple_space({4}))));
        CHECK(!supports_plot_view(make_plot_dataset_info(ValueKind::Float32, 0)));
        auto blocked = make_plot_dataset_info(ValueKind::Float32, 10);
        blocked.content_read_blocked = true;
        CHECK(!supports_plot_view(blocked));
    }

    // Planning: defaults, local validation, budget separation and clamping.
    {
        const auto info = make_plot_dataset_info(ValueKind::Float64, 5000);
        PlotViewState state;
        const PlotPlan full = plan_plot_data(info, state);
        CHECK(full.state == ReadState::Success);
        CHECK(!full.minmax);
        CHECK(full.range_full);
        CHECK_U64(full.source_start, 0);
        CHECK_U64(full.source_count, 5000);
        CHECK_U64(full.plot_budget, state.options.max_raw_points);
        CHECK_U64(full.chunk_elements, cfg.range_max_elements);

        state.range.full = false;
        state.range.start = 100;
        state.range.count = 50;
        const PlotPlan local = plan_plot_data(info, state);
        CHECK(local.state == ReadState::Success);
        CHECK(!local.range_full);
        CHECK_U64(local.source_start, 100);
        CHECK_U64(local.source_count, 50);

        state.range.start = 4990;
        state.range.count = 100; // clamped to 10
        const PlotPlan clamped = plan_plot_data(info, state);
        CHECK(clamped.state == ReadState::Success);
        CHECK_U64(clamped.source_start, 4990);
        CHECK_U64(clamped.source_count, 10);
        CHECK(!clamped.range_full);

        state.range.count = 0;
        CHECK(plan_plot_data(info, state).state == ReadState::InvalidRange);
        state.range.count = 10;
        state.range.start = 5000;
        CHECK(plan_plot_data(info, state).state == ReadState::InvalidRange);
        state.range.start = UINT64_MAX;
        CHECK(plan_plot_data(info, state).state == ReadState::InvalidRange);

        // Raw the cut is Off by default budget; exceeding it is explicit.
        PlotViewState raw_state;
        raw_state.options.max_raw_points = 100;
        const PlotPlan raw_over = plan_plot_data(info, raw_state);
        CHECK(raw_over.state == ReadState::OverBudget);
        CHECK(raw_over.message.find("预算") != std::string::npos);
        CHECK(raw_over.message.find("降采样") != std::string::npos);
        raw_state.options.max_raw_points = 5000;
        CHECK(plan_plot_data(info, raw_state).state == ReadState::Success);

        // Min-Max output budget; odd budget emits <= max_plot_points.
        PlotViewState mm;
        mm.options.minmax_enabled = true;
        mm.options.max_plot_points = 100;
        const PlotPlan mm_plan = plan_plot_data(info, mm);
        CHECK(mm_plan.state == ReadState::Success);
        CHECK(mm_plan.minmax);
        CHECK_U64(mm_plan.bucket_count, 50);
        CHECK_U64(mm_plan.plot_budget, 100);
        mm.options.max_plot_points = 5;
        CHECK_U64(plan_plot_data(info, mm).bucket_count, 2);
        mm.options.max_plot_points = 1;
        CHECK(plan_plot_data(info, mm).state == ReadState::InvalidRange);
        // Min-Max ignores raw point cap and can scan large datasets.
        mm.options.max_plot_points = 100;
        mm.options.max_raw_points = 10;
        CHECK(plan_plot_data(info, mm).state == ReadState::Success);
        // Explicit scan chunk is capped by the H03 read budget.
        mm.options.scan_chunk_elements = 1000000;
        CHECK_U64(plan_plot_data(info, mm).chunk_elements, cfg.range_max_elements);
        mm.options.scan_chunk_elements = 17;
        CHECK_U64(plan_plot_data(info, mm).chunk_elements, 17);

        // Empty / null / wrong rank / blocked / unsupported.
        CHECK(plan_plot_data(make_plot_dataset_info(ValueKind::Float32, 0), PlotViewState{}).state ==
              ReadState::Empty);
        CHECK(plan_plot_data(make_dataset_info(make_float_type(8), make_null_space()),
                             PlotViewState{})
                  .state == ReadState::Empty);
        CHECK(plan_plot_data(make_dataset_info(make_float_type(8), make_simple_space({2, 3})),
                             PlotViewState{})
                  .state == ReadState::Unsupported);
        CHECK(plan_plot_data(make_dataset_info(make_string_type(8, true), make_simple_space({3})),
                             PlotViewState{})
                  .state == ReadState::Unsupported);
        auto blocked = make_plot_dataset_info(ValueKind::Float32, 10);
        blocked.content_read_blocked = true;
        CHECK(plan_plot_data(blocked, PlotViewState{}).state == ReadState::Blocked);
    }

    // Raw builder: local range x indices, chunk feed, non-finite flags, counts.
    {
        const auto info = make_plot_dataset_info(ValueKind::Float64, 20);
        PlotViewState state;
        state.range.full = false;
        state.range.start = 10;
        state.range.count = 4;
        const PlotPlan plan = plan_plot_data(info, state);
        CHECK(plan.state == ReadState::Success);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        const auto chunk1 = make_f64_buffer({1.5, std::numeric_limits<double>::quiet_NaN()});
        const auto chunk2 = make_f64_buffer({std::numeric_limits<double>::infinity(),
                                             -std::numeric_limits<double>::infinity()});
        CHECK(builder.feed(chunk1, error));
        CHECK(builder.feed(chunk2, error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK(!data.minmax);
        CHECK_U64(data.source_start, 10);
        CHECK_U64(data.source_count, 4);
        CHECK_U64(data.point_count(), 4);
        CHECK_DOUBLE(data.x[0], 10.0);
        CHECK_DOUBLE(data.x[3], 13.0);
        CHECK_U64(data.source_indices[0], 10);
        CHECK_U64(data.source_indices[3], 13);
        CHECK_DOUBLE(data.y[0], 1.5);
        CHECK(std::isnan(data.y[1]));
        CHECK(std::isnan(data.y[2]));
        CHECK(std::isnan(data.y[3]));
        CHECK(data.point_flags[0] == static_cast<uint8_t>(PlotPointFlag::Finite));
        CHECK(data.point_flags[1] == static_cast<uint8_t>(PlotPointFlag::NaN));
        CHECK(data.point_flags[2] == static_cast<uint8_t>(PlotPointFlag::PosInf));
        CHECK(data.point_flags[3] == static_cast<uint8_t>(PlotPointFlag::NegInf));
        CHECK_U64(data.finite_count, 1);
        CHECK_U64(data.nan_count, 1);
        CHECK_U64(data.pos_inf_count, 1);
        CHECK_U64(data.neg_inf_count, 1);
        CHECK_U64(data.elements_scanned, 4);
        CHECK(!data.x_precision_lossy);
        CHECK(!data.y_precision_lossy);

        // Wrong kind and incomplete feed are rejected.
        PlotDataBuilder rejected(plan, ValueKind::Float64);
        CHECK(!rejected.feed(make_i64_buffer({1}), error));
        CHECK(!error.empty());
        PlotDataBuilder incomplete(plan, ValueKind::Float64);
        CHECK(incomplete.feed(chunk1, error));
        const PlotData partial = incomplete.finish();
        CHECK(partial.state == ReadState::Error);
        CHECK_U64(partial.point_count(), 0);

        // Raw integer precision flags and exact indices beyond 2^53.
        const uint64_t exact_limit = uint64_t{1} << 53;
        const auto huge_info = make_dataset_info(make_int_type(8, true),
                                                 make_simple_space({exact_limit + 100}));
        PlotViewState huge_state;
        huge_state.range.full = false;
        huge_state.range.start = exact_limit - 1;
        huge_state.range.count = 3;
        const PlotPlan huge_plan = plan_plot_data(huge_info, huge_state);
        CHECK(huge_plan.state == ReadState::Success);
        PlotDataBuilder huge_builder(huge_plan, ValueKind::Int64);
        const int64_t max_exact = static_cast<int64_t>(exact_limit);
        CHECK(huge_builder.feed(make_i64_buffer({max_exact, max_exact + 1, max_exact + 2}),
                                error));
        const PlotData huge_data = huge_builder.finish();
        CHECK(huge_data.state == ReadState::Success);
        CHECK(huge_data.x_precision_lossy);
        CHECK(huge_data.y_precision_lossy);
        CHECK_U64(huge_data.source_indices[0], exact_limit - 1);
        CHECK_U64(huge_data.source_indices[1], exact_limit);
        CHECK_U64(huge_data.source_indices[2], exact_limit + 1);
        CHECK_DOUBLE(huge_data.x[0], static_cast<double>(exact_limit - 1));
        // 2^53 and 2^53+1 both round to 2^53 as double.
        CHECK_DOUBLE(huge_data.x[1], static_cast<double>(exact_limit));
        CHECK_DOUBLE(huge_data.x[2], static_cast<double>(exact_limit));
    }

    // Min-Max: bucket extrema, ordering, duplicates, non-divisible lengths.
    {
        const auto info = make_plot_dataset_info(ValueKind::Int64, 10);
        PlotViewState state;
        state.options.minmax_enabled = true;
        state.options.max_plot_points = 8; // 4 buckets: sizes 3,3,2,2
        const PlotPlan plan = plan_plot_data(info, state);
        CHECK(plan.state == ReadState::Success);
        CHECK_U64(plan.bucket_count, 4);
        PlotDataBuilder builder(plan, ValueKind::Int64);
        std::string error;
        CHECK(builder.feed(make_i64_buffer({5, 10, 3, 0, 0}), error));
        CHECK(builder.feed(make_i64_buffer({0, 9, 4, 7, 2}), error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK(data.minmax);
        CHECK(data.point_count() <= 8);
        CHECK_U64(data.point_count(), 7);
        const std::vector<uint64_t> expected_idx = {1, 2, 3, 6, 7, 8, 9};
        const std::vector<double> expected_val = {10, 3, 0, 9, 4, 7, 2};
        CHECK_U64(data.source_indices.size(), expected_idx.size());
        for (size_t i = 0; i < expected_idx.size() && i < data.source_indices.size(); ++i) {
            CHECK_U64(data.source_indices[i], expected_idx[i]);
            CHECK_DOUBLE(data.x[i], static_cast<double>(expected_idx[i]));
            CHECK_DOUBLE(data.y[i], expected_val[i]);
        }
        CHECK_U64(data.elements_scanned, 10);

        // max_plot_points > data length -> one-element buckets, one output each.
        PlotViewState small;
        small.options.minmax_enabled = true;
        small.options.max_plot_points = 8; // N=4 => buckets=4
        const PlotPlan small_plan =
            plan_plot_data(make_plot_dataset_info(ValueKind::Int64, 4), small);
        CHECK_U64(small_plan.bucket_count, 4);
        PlotDataBuilder small_builder(small_plan, ValueKind::Int64);
        CHECK(small_builder.feed(make_i64_buffer({4, -1, 4, 9}), error));
        const PlotData small_data = small_builder.finish();
        CHECK_U64(small_data.point_count(), 4);
        CHECK_U64(small_data.source_indices[0], 0);
        CHECK_DOUBLE(small_data.y[0], 4);
        CHECK_U64(small_data.source_indices[1], 1);
        CHECK_DOUBLE(small_data.y[1], -1);
        CHECK_U64(small_data.source_indices[2], 2);
        CHECK_DOUBLE(small_data.y[2], 4);
        CHECK_U64(small_data.source_indices[3], 3);
        CHECK_DOUBLE(small_data.y[3], 9);

        // Odd plot budget: 5 -> 2 buckets -> at most 4 points.
        PlotViewState odd;
        odd.options.minmax_enabled = true;
        odd.options.max_plot_points = 5;
        const PlotPlan odd_plan =
            plan_plot_data(make_plot_dataset_info(ValueKind::Float64, 100), odd);
        CHECK_U64(odd_plan.bucket_count, 2);
        PlotDataBuilder odd_builder(odd_plan, ValueKind::Float64);
        std::vector<double> odd_values(100, 0.0);
        odd_values[10] = 500.0;
        odd_values[90] = -600.0;
        CHECK(odd_builder.feed(make_f64_buffer(odd_values), error));
        const PlotData odd_data = odd_builder.finish();
        CHECK(odd_data.state == ReadState::Success);
        CHECK(odd_data.point_count() <= 5);
        CHECK(odd_data.point_count() <= 4);
    }

    // Min-Max: NaN / +/-Inf / all non-finite buckets and narrow peaks.
    {
        const auto info = make_plot_dataset_info(ValueKind::Float64, 8);
        PlotViewState state;
        state.options.minmax_enabled = true;
        state.options.max_plot_points = 8; // 4 buckets of 2
        const PlotPlan plan = plan_plot_data(info, state);
        PlotDataBuilder builder(plan, ValueKind::Float64);
        std::string error;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        CHECK(builder.feed(make_f64_buffer({nan, nan, 5.0, nan, 1.0, inf, -inf, inf}), error));
        const PlotData data = builder.finish();
        CHECK(data.state == ReadState::Success);
        CHECK_U64(data.nan_count, 3);
        CHECK_U64(data.finite_count, 2);
        CHECK_U64(data.pos_inf_count, 2);
        CHECK_U64(data.neg_inf_count, 1);
        CHECK_U64(data.point_count(), 6);
        // bucket0 all NaN -> one NaN at first index 0
        CHECK_U64(data.source_indices[0], 0);
        CHECK(data.point_flags[0] == static_cast<uint8_t>(PlotPointFlag::NaN));
        CHECK(std::isnan(data.y[0]));
        // bucket1 [5, NaN] -> finite max/min at idx2
        CHECK_U64(data.source_indices[1], 2);
        CHECK_DOUBLE(data.y[1], 5.0);
        // bucket2 [1, +Inf] -> idx4 finite, idx5 +Inf
        CHECK_U64(data.source_indices[2], 4);
        CHECK_DOUBLE(data.y[2], 1.0);
        CHECK_U64(data.source_indices[3], 5);
        CHECK(data.point_flags[3] == static_cast<uint8_t>(PlotPointFlag::PosInf));
        CHECK(std::isnan(data.y[3]));
        // bucket3 [-Inf, +Inf] -> idx6 -Inf, idx7 +Inf
        CHECK_U64(data.source_indices[4], 6);
        CHECK(data.point_flags[4] == static_cast<uint8_t>(PlotPointFlag::NegInf));
        CHECK_U64(data.source_indices[5], 7);
        CHECK(data.point_flags[5] == static_cast<uint8_t>(PlotPointFlag::PosInf));
        for (size_t i = 1; i < data.source_indices.size(); ++i) {
            CHECK(data.source_indices[i] > data.source_indices[i - 1]);
        }

        // Narrow peaks are preserved even with far fewer buckets than points.
        const auto peak_info = make_plot_dataset_info(ValueKind::Float32, 2000);
        PlotViewState peak_state;
        peak_state.options.minmax_enabled = true;
        peak_state.options.max_plot_points = 100; // 50 buckets of 40
        const PlotPlan peak_plan = plan_plot_data(peak_info, peak_state);
        std::vector<float> peaks(2000, 0.0f);
        peaks[123] = 1000.0f;
        peaks[124] = -800.0f;
        peaks[501] = 650.0f;
        peaks[1999] = 42.0f;
        PlotDataBuilder peak_builder(peak_plan, ValueKind::Float32);
        CHECK(peak_builder.feed(make_f32_buffer(peaks), error));
        const PlotData peak_data = peak_builder.finish();
        CHECK(peak_data.state == ReadState::Success);
        CHECK(peak_data.point_count() <= 100);
        bool saw_pos_peak = false;
        bool saw_neg_peak = false;
        bool saw_far_peak = false;
        for (size_t i = 0; i < peak_data.point_count(); ++i) {
            const uint64_t idx = peak_data.source_indices[i];
            if (idx == 123) {
                saw_pos_peak = true;
                CHECK_DOUBLE(peak_data.y[i], 1000.0);
            }
            if (idx == 124) {
                saw_neg_peak = true;
                CHECK_DOUBLE(peak_data.y[i], -800.0);
            }
            if (idx == 1999) {
                saw_far_peak = true;
                CHECK_DOUBLE(peak_data.y[i], 42.0);
            }
        }
        CHECK(saw_pos_peak && saw_neg_peak && saw_far_peak);

        // Exact integer comparison beyond double precision.
        const auto uinfo = make_plot_dataset_info(ValueKind::UInt64, 4);
        PlotViewState ustate;
        ustate.options.minmax_enabled = true;
        ustate.options.max_plot_points = 2; // 1 bucket
        const PlotPlan uplan = plan_plot_data(uinfo, ustate);
        PlotDataBuilder ubuilder(uplan, ValueKind::UInt64);
        const uint64_t base = uint64_t{1} << 63;
        CHECK(ubuilder.feed(make_u64_buffer({base, base + 5, base + 2, base + 7}), error));
        const PlotData udata = ubuilder.finish();
        CHECK(udata.state == ReadState::Success);
        CHECK_U64(udata.point_count(), 2);
        CHECK_U64(udata.source_indices[0], 0);
        CHECK_U64(udata.source_indices[1], 3);
        CHECK(udata.y_precision_lossy);
        (void)cfg;
    }

    // Bounds and duration formatting.
    {
        PlotData data;
        data.source_start = 10;
        data.source_count = 3;
        data.x = {10.0, 11.0, 12.0};
        data.y = {2.0, std::numeric_limits<double>::quiet_NaN(), 4.0};
        PlotBounds bounds = plot_bounds(data);
        CHECK(bounds.has_finite_y);
        CHECK_DOUBLE(bounds.x_min, 10.0);
        CHECK_DOUBLE(bounds.x_max, 12.0);
        CHECK_DOUBLE(bounds.y_min, 2.0);
        CHECK_DOUBLE(bounds.y_max, 4.0);

        PlotData all_nan;
        all_nan.x = {0.0, 1.0};
        all_nan.y = {std::numeric_limits<double>::quiet_NaN(),
                     std::numeric_limits<double>::quiet_NaN()};
        bounds = plot_bounds(all_nan);
        CHECK(!bounds.has_finite_y);
        CHECK_DOUBLE(bounds.y_min, -1.0);
        CHECK_DOUBLE(bounds.y_max, 1.0);

        PlotData single;
        single.source_start = 5;
        single.source_count = 1;
        single.x = {5.0};
        single.y = {3.0};
        bounds = plot_bounds(single);
        CHECK_DOUBLE(bounds.x_min, 4.5);
        CHECK_DOUBLE(bounds.x_max, 5.5);
        CHECK(bounds.y_min < 3.0 && bounds.y_max > 3.0);
        CHECK(!format_plot_duration(0.001).empty());
        CHECK(!format_plot_duration(123.4).empty());
        CHECK(!format_plot_duration(1234.0).empty());
    }
}

void test_plot_session_and_cache() {
    using namespace h5b::core;
    using namespace h5b::doc;
    using namespace h5b::viewer;
    std::string error;

    // Small dataset: table <-> curve switching reuses prepared plot data.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        DatasetViewState &view = *session->dataset_view();
        CHECK(view.view_mode == DatasetViewMode::Table);
        CHECK(supports_plot_view(*view.info));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(view.view_mode == DatasetViewMode::Curve);

        session->reset_stats();
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr);
        CHECK(error.empty());
        if (data) {
            CHECK(data->state == ReadState::Success);
            CHECK(!data->minmax);
            CHECK_U64(data->source_start, 0);
            CHECK_U64(data->source_count, 10000);
            CHECK_U64(data->point_count(), 10000);
            CHECK_U64(data->source_indices[0], 0);
            CHECK_U64(data->source_indices[9999], 9999);
            CHECK_DOUBLE(data->y[0], 0.0); // sin(0)*100 + 0
            const double expected_10 = std::sin(10 * 0.01) * 100.0 + 10 * 0.002;
            CHECK(std::fabs(data->y[10] - expected_10) < 1e-4); // float32 sample
            CHECK_U64(data->read_chunks, 2); // 8192 + 1808
            CHECK_U64(data->read_executions, 2);
            CHECK(data->total_ms >= 0.0);
        }
        const auto after_first = session->stats();
        CHECK_U64(after_first.plot_builds, 1);
        CHECK_U64(after_first.dataset_read_executions, 2);

        // Re-ensure and table/curve switches do not rebuild or reread.
        const PlotData *again = session->ensure_plot_data(error);
        CHECK(again != nullptr);
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Table, error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        const PlotData *after_switch = session->ensure_plot_data(error);
        CHECK(after_switch != nullptr);
        const auto after_hits = session->stats();
        CHECK_U64(after_hits.plot_builds, 1);
        CHECK_U64(after_hits.plot_cache_hits, 2);
        CHECK_U64(after_hits.dataset_read_executions, 2);

        // Local range: original x indices preserved, values match.
        PlotViewState state;
        state.range.full = false;
        state.range.start = 500;
        state.range.count = 25;
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *local = session->ensure_plot_data(error);
        CHECK(local != nullptr);
        if (local) {
            CHECK(local->state == ReadState::Success);
            CHECK_U64(local->source_start, 500);
            CHECK_U64(local->source_count, 25);
            CHECK_U64(local->point_count(), 25);
            CHECK_DOUBLE(local->x[0], 500.0);
            CHECK_DOUBLE(local->x[24], 524.0);
            CHECK_U64(local->source_indices[0], 500);
            CHECK_U64(local->source_indices[24], 524);
            const double expected = std::sin(510 * 0.01) * 100.0 + 510 * 0.002;
            CHECK(std::fabs(local->y[10] - expected) < 1e-4);
            CHECK(!local->x_precision_lossy);
        }
        const auto after_local = session->stats();
        CHECK_U64(after_local.plot_builds, 2);

        // Local count clamped to the dataset end.
        state.range.start = 9990;
        state.range.count = 100;
        CHECK(session->set_plot_view_state(state, error));
        const PlotData *clamped = session->ensure_plot_data(error);
        CHECK(clamped != nullptr);
        if (clamped) {
            CHECK(clamped->state == ReadState::Success);
            CHECK_U64(clamped->source_start, 9990);
            CHECK_U64(clamped->source_count, 10);
            CHECK_U64(clamped->point_count(), 10);
        }

        // Invalid range: no HDF5 read and explicit InvalidRange state.
        auto before_invalid = session->stats();
        state.range.full = false;
        state.range.start = 20000;
        state.range.count = 10;
        CHECK(!session->set_plot_view_state(state, error));
        CHECK(error.find("超出范围") != std::string::npos);
        const PlotData *invalid = session->ensure_plot_data(error);
        CHECK(invalid != nullptr);
        if (invalid) {
            CHECK(invalid->state == ReadState::InvalidRange);
            CHECK(invalid->message.find("超出范围") != std::string::npos);
            CHECK_U64(invalid->point_count(), 0);
        }
        const auto after_invalid = session->stats();
        CHECK_U64(after_invalid.dataset_read_executions,
                  before_invalid.dataset_read_executions);
        // Invalid request result is cached separately; no reads either way.
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().dataset_read_executions,
                  before_invalid.dataset_read_executions);

        // Raw over budget: explicit error, no read, then Min-Max can proceed.
        auto before_over = session->stats();
        PlotViewState over;
        over.options.max_raw_points = 100;
        CHECK(!session->set_plot_view_state(over, error));
        const PlotData *over_data = session->ensure_plot_data(error);
        CHECK(over_data != nullptr);
        if (over_data) {
            CHECK(over_data->state == ReadState::OverBudget);
            CHECK(over_data->message.find("预算") != std::string::npos);
            CHECK(over_data->message.find("降采样") != std::string::npos);
            CHECK_U64(over_data->point_count(), 0);
        }
        CHECK_U64(session->stats().dataset_read_executions,
                  before_over.dataset_read_executions);

        PlotViewState mm;
        mm.options.minmax_enabled = true;
        mm.options.max_plot_points = 2000;
        mm.options.max_raw_points = 100;
        CHECK(session->set_plot_view_state(mm, error));
        const PlotData *mm_data = session->ensure_plot_data(error);
        CHECK(mm_data != nullptr);
        if (mm_data) {
            CHECK(mm_data->state == ReadState::Success);
            CHECK(mm_data->minmax);
            CHECK(mm_data->point_count() <= 2000);
            CHECK_U64(mm_data->source_count, 10000);
            CHECK_U64(mm_data->elements_scanned, 10000);
            CHECK_U64(mm_data->finite_count, 10000);
            // Monotone output x/indices.
            for (size_t i = 1; i < mm_data->source_indices.size(); ++i) {
                CHECK(mm_data->source_indices[i] > mm_data->source_indices[i - 1]);
            }
        }
    }

    // Peak sample Min-Max preserves narrow extremes at exact source indices.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_peak_2000_f32", error));
        PlotViewState mm;
        mm.options.minmax_enabled = true;
        mm.options.max_plot_points = 100;
        CHECK(session->set_plot_view_state(mm, error));
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr);
        if (data) {
            CHECK(data->state == ReadState::Success);
            CHECK(data->point_count() <= 100);
            bool saw123 = false, saw124 = false, saw501 = false, saw1999 = false;
            for (size_t i = 0; i < data->point_count(); ++i) {
                if (data->source_indices[i] == 123 && data->y[i] == 1000.0) saw123 = true;
                if (data->source_indices[i] == 124 && data->y[i] == -800.0) saw124 = true;
                if (data->source_indices[i] == 501 && data->y[i] == 650.0) saw501 = true;
                if (data->source_indices[i] == 1999 && data->y[i] == 42.0) saw1999 = true;
            }
            CHECK(saw123 && saw124 && saw501 && saw1999);
        }
    }

    // Non-finite sample: raw curve keeps flags/counts; Min-Max handles gaps.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_nan_inf_300_f64", error));
        PlotViewState raw;
        CHECK(session->set_plot_view_state(raw, error));
        const PlotData *data = session->ensure_plot_data(error);
        CHECK(data != nullptr);
        if (data) {
            CHECK(data->state == ReadState::Success);
            CHECK_U64(data->point_count(), 300);
            CHECK_U64(data->finite_count, 295);
            CHECK_U64(data->nan_count, 2);
            CHECK_U64(data->pos_inf_count, 2);
            CHECK_U64(data->neg_inf_count, 1);
            CHECK(data->point_flags[10] == static_cast<uint8_t>(PlotPointFlag::NaN));
            CHECK(data->point_flags[20] == static_cast<uint8_t>(PlotPointFlag::PosInf));
            CHECK(data->point_flags[21] == static_cast<uint8_t>(PlotPointFlag::NegInf));
            CHECK(std::isnan(data->y[10]));
            CHECK(std::isnan(data->y[20]));
            CHECK(std::isnan(data->y[21]));
            CHECK(data->y[0] == -30.0);
            // Index 299 is +Inf in the sample: mapped to a NaN gap in y.
            CHECK(std::isnan(data->y[299]));
            CHECK(data->point_flags[299] == static_cast<uint8_t>(PlotPointFlag::PosInf));
        }

        CHECK(session->navigate_to_path("/plot_all_nonfinite_64_f64", error));
        PlotViewState all_raw;
        CHECK(session->set_plot_view_state(all_raw, error));
        const PlotData *all = session->ensure_plot_data(error);
        CHECK(all != nullptr);
        if (all) {
            CHECK(all->state == ReadState::Success);
            CHECK_U64(all->finite_count, 0);
            CHECK_U64(all->nan_count, 61);
            CHECK_U64(all->pos_inf_count, 2);
            CHECK_U64(all->neg_inf_count, 1);
            CHECK_U64(all->point_count(), 64);
        }
        PlotViewState all_mm;
        all_mm.options.minmax_enabled = true;
        all_mm.options.max_plot_points = 10;
        CHECK(session->set_plot_view_state(all_mm, error));
        const PlotData *all_mm_data = session->ensure_plot_data(error);
        CHECK(all_mm_data != nullptr);
        if (all_mm_data) {
            CHECK(all_mm_data->state == ReadState::Success);
            CHECK(all_mm_data->point_count() <= 10);
            CHECK(all_mm_data->finite_count == 0);
            bool saw_pos = false, saw_neg = false, saw_nan_only = false;
            for (size_t i = data ? 0 : 0; i < all_mm_data->point_count(); ++i) {
                if (all_mm_data->point_flags[i] == static_cast<uint8_t>(PlotPointFlag::PosInf))
                    saw_pos = true;
                if (all_mm_data->point_flags[i] == static_cast<uint8_t>(PlotPointFlag::NegInf))
                    saw_neg = true;
                if (all_mm_data->point_flags[i] == static_cast<uint8_t>(PlotPointFlag::NaN))
                    saw_nan_only = true;
            }
            CHECK(saw_pos && saw_neg && saw_nan_only);
        }
    }

    // Precision, single point, chunked gzip and chunk read counts.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_int64_precision_8", error));
        PlotViewState raw;
        CHECK(session->set_plot_view_state(raw, error));
        const PlotData *prec = session->ensure_plot_data(error);
        CHECK(prec != nullptr);
        if (prec) {
            CHECK(prec->state == ReadState::Success);
            CHECK_U64(prec->point_count(), 8);
            CHECK(prec->y_precision_lossy);
            CHECK(!prec->x_precision_lossy);
            CHECK_U64(prec->source_indices[1], 1);
            CHECK_DOUBLE(prec->y[0], static_cast<double>(uint64_t{1} << 53));
            // 2^53 and 2^53+1 collapse in the double plot copy.
            CHECK_DOUBLE(prec->y[0], prec->y[1]);
        }
        PlotViewState mm;
        mm.options.minmax_enabled = true;
        mm.options.max_plot_points = 4;
        CHECK(session->set_plot_view_state(mm, error));
        const PlotData *prec_mm = session->ensure_plot_data(error);
        CHECK(prec_mm != nullptr);
        if (prec_mm) {
            CHECK(prec_mm->state == ReadState::Success);
            CHECK(prec_mm->y_precision_lossy);
            bool saw_max = false, saw_min = false;
            for (size_t i = 0; i < prec_mm->point_count(); ++i) {
                if (prec_mm->source_indices[i] == 3) saw_max = true;
                if (prec_mm->source_indices[i] == 5) saw_min = true;
            }
            CHECK(saw_max && saw_min);
        }

        CHECK(session->navigate_to_path("/plot_uint64_large_6", error));
        PlotViewState uraw;
        CHECK(session->set_plot_view_state(uraw, error));
        const PlotData *uprec = session->ensure_plot_data(error);
        CHECK(uprec != nullptr);
        if (uprec) {
            CHECK(uprec->state == ReadState::Success);
            CHECK(uprec->y_precision_lossy);
            CHECK_U64(uprec->point_count(), 6);
        }

        CHECK(session->navigate_to_path("/plot_single_point_f64", error));
        PlotViewState sraw;
        CHECK(session->set_plot_view_state(sraw, error));
        const PlotData *single = session->ensure_plot_data(error);
        CHECK(single != nullptr);
        if (single) {
            CHECK(single->state == ReadState::Success);
            CHECK_U64(single->point_count(), 1);
            CHECK_DOUBLE(single->x[0], 0.0);
            CHECK_DOUBLE(single->y[0], 42.5);
            const PlotBounds b = plot_bounds(*single);
            CHECK_DOUBLE(b.x_min, -0.5);
            CHECK_DOUBLE(b.x_max, 0.5);
        }

        CHECK(session->navigate_to_path("/plot_chunked_gzip_20k_f64", error));
        session->reset_stats();
        PlotViewState chunked;
        chunked.options.scan_chunk_elements = 4096;
        CHECK(session->set_plot_view_state(chunked, error));
        const PlotData *gz = session->ensure_plot_data(error);
        CHECK(gz != nullptr);
        if (gz) {
            CHECK(gz->state == ReadState::Success);
            CHECK_U64(gz->point_count(), 20000);
            CHECK_U64(gz->read_chunks, 5);
            CHECK_U64(gz->read_executions, 5);
            CHECK_DOUBLE(gz->y[1234], 900.0);
            CHECK_DOUBLE(gz->y[18000], -950.0);
        }
        PlotViewState gz_mm;
        gz_mm.options.scan_chunk_elements = 4096;
        gz_mm.options.minmax_enabled = true;
        gz_mm.options.max_plot_points = 1000;
        CHECK(session->set_plot_view_state(gz_mm, error));
        const PlotData *gz_mm_data = session->ensure_plot_data(error);
        CHECK(gz_mm_data != nullptr);
        if (gz_mm_data) {
            CHECK(gz_mm_data->state == ReadState::Success);
            CHECK(gz_mm_data->point_count() <= 1000);
            bool saw1234 = false, saw18000 = false;
            for (size_t i = 0; i < gz_mm_data->point_count(); ++i) {
                if (gz_mm_data->source_indices[i] == 1234 &&
                    gz_mm_data->y[i] == 900.0)
                    saw1234 = true;
                if (gz_mm_data->source_indices[i] == 18000 &&
                    gz_mm_data->y[i] == -950.0)
                    saw18000 = true;
            }
            CHECK(saw1234 && saw18000);
        }
    }

    // Unsupported datasets cannot enter curve mode.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_zero_len", error));
        CHECK(!session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(!error.empty());
        CHECK(session->dataset_view()->view_mode == DatasetViewMode::Table);
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        // Navigate away to non-curve-capable dataset (2D matrix) fails mode change but resets state.
        auto ranges = open_session_sample("ranges.h5");
        CHECK(ranges->navigate_to_path("/matrix_300x200", error));
        CHECK(!ranges->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(ranges->dataset_view()->view_mode == DatasetViewMode::Table);
        CHECK(ranges->dataset_view()->range.kind == RangeViewKind::Matrix2D);
    }

    // Refresh invalidates plot cache for the refreshed path only; unrelated
    // plot data stays cached; close releases HDF5 handles.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        const auto first_stats = session->stats();
        CHECK_U64(first_stats.plot_builds, 1);

        CHECK(session->navigate_to_path("/plot_peak_2000_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().plot_builds, 2);

        // Refresh peak dataset: view resets to Table/default, plot invalidated.
        auto before_refresh = session->stats();
        CHECK(session->refresh_location(error));
        CHECK(error.empty());
        CHECK(session->dataset_view()->view_mode == DatasetViewMode::Table);
        CHECK(session->dataset_view()->plot_state.range.full);
        CHECK(session->dataset_view()->plot_state.options.minmax_enabled == false);
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        const auto after_refresh = session->stats();
        CHECK_U64(after_refresh.plot_builds, before_refresh.plot_builds + 1);
        CHECK_U64(after_refresh.listing_calls, before_refresh.listing_calls + 1);

        // Unrelated plot dataset still cache hit without rebuild/read.
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        auto before_unrelated = session->stats();
        const PlotData *cached = session->ensure_plot_data(error);
        CHECK(cached != nullptr);
        const auto after_unrelated = session->stats();
        CHECK_U64(after_unrelated.plot_builds, before_unrelated.plot_builds);
        CHECK_U64(after_unrelated.plot_cache_hits, before_unrelated.plot_cache_hits + 1);
        CHECK_U64(after_unrelated.dataset_read_executions,
                  before_unrelated.dataset_read_executions);

        // Group refresh at root clears plot cache for subtree.
        CHECK(session->navigate_to_path("/", error));
        CHECK(session->refresh_location(error));
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        const auto before_rebuild = session->stats();
        CHECK(session->ensure_plot_data(error) != nullptr);
        // Root refresh invalidated the dataset view too, but plot data cache was cleared.
        CHECK(session->stats().plot_builds >= before_rebuild.plot_builds + 1);
        CHECK(session->stats().dataset_read_executions >
              before_rebuild.dataset_read_executions);
    }

    // Plot cache bounded by entry limit independent of read cache.
    {
        auto session = open_session_sample("plots.h5");
        CHECK(session->navigate_to_path("/plot_small_10k_f32", error));
        CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
        for (uint64_t i = 0; i < 30; ++i) {
            PlotViewState state;
            state.range.full = false;
            state.range.start = i;
            state.range.count = 10;
            CHECK(session->set_plot_view_state(state, error));
            const PlotData *entry = session->ensure_plot_data(error);
            CHECK(entry != nullptr);
            if (entry) CHECK_U64(entry->point_count(), 10);
        }
        CHECK(session->stats().plot_builds >= 30);
        CHECK(session->stats().plot_cache_evictions > 0);
        // Oldest ranges were evicted and rebuild; read cache may still hold
        // chunks, but plot rebuild count increases.
        const auto before_revisit = session->stats();
        PlotViewState old;
        old.range.full = false;
        old.range.start = 0;
        old.range.count = 10;
        CHECK(session->set_plot_view_state(old, error));
        CHECK(session->ensure_plot_data(error) != nullptr);
        CHECK_U64(session->stats().plot_builds, before_revisit.plot_builds + 1);
        // Most recent range remains cached.
        PlotViewState recent;
        recent.range.full = false;
        recent.range.start = 29;
        recent.range.count = 10;
        CHECK(session->set_plot_view_state(recent, error));
        const auto before_recent = session->stats();
        CHECK(session->ensure_plot_data(error) != nullptr);
        const auto after_recent = session->stats();
        CHECK_U64(after_recent.plot_builds, before_recent.plot_builds);
        CHECK_U64(after_recent.plot_cache_hits, before_recent.plot_cache_hits + 1);
    }

    // Plot byte budget: two large prepared curves exceed 16 MiB and evict LRU.
    {
        const std::string temp_path = "/tmp/h5b_h04_plot_bytes.h5";
        std::error_code ec;
        std::filesystem::remove(temp_path, ec);
        {
            hid_t file = H5Fcreate(temp_path.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT);
            CHECK(file >= 0);
            if (file >= 0) {
                hsize_t dims[1] = {400000};
                hid_t space = H5Screate_simple(1, dims, nullptr);
                hid_t dset = H5Dcreate2(file, "/curve", H5T_NATIVE_FLOAT, space, H5P_DEFAULT,
                                        H5P_DEFAULT, H5P_DEFAULT);
                if (dset >= 0) {
                    std::vector<float> values(400000);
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
            auto result = FileSession::open(temp_path);
            CHECK_MSG(result.ok(), "cannot open temp plot-byte file: " + result.error());
            if (result.ok()) {
                auto session = result.take();
                CHECK(session->navigate_to_path("/curve", error));
                PlotViewState a;
                a.range.full = false;
                a.range.start = 0;
                a.range.count = 390000; // ~14.3 MiB data copy? > 10 MiB each
                a.options.max_raw_points = 400000;
                CHECK(session->set_plot_view_state(a, error));
                const PlotData *first = session->ensure_plot_data(error);
                CHECK(first != nullptr);
                if (first) {
                    CHECK(first->state == ReadState::Success);
                    const uint64_t bytes = first->approximate_bytes();
                    CHECK(bytes > 8ull * 1024 * 1024);
                }
                PlotViewState b = a;
                b.range.start = 100;
                b.range.count = 390000;
                CHECK(session->set_plot_view_state(b, error));
                CHECK(session->ensure_plot_data(error) != nullptr);
                CHECK(session->stats().plot_cache_evictions > 0);
                // First entry evicted by byte budget -> rebuild.
                const auto before = session->stats();
                CHECK(session->set_plot_view_state(a, error));
                CHECK(session->ensure_plot_data(error) != nullptr);
                CHECK_U64(session->stats().plot_builds, before.plot_builds + 1);
            }
        }
        std::filesystem::remove(temp_path, ec);
    }

    // Closing session after building plot data releases all HDF5 handles.
    {
        auto count_open_objects = []() -> ssize_t {
            return H5Fget_obj_count(static_cast<hid_t>(H5F_OBJ_ALL), H5F_OBJ_ALL);
        };
        const ssize_t baseline = count_open_objects();
        {
            auto session = open_session_sample("plots.h5");
            CHECK(session->navigate_to_path("/plot_chunked_gzip_20k_f64", error));
            CHECK(session->set_dataset_view_mode(DatasetViewMode::Curve, error));
            PlotViewState mm;
            mm.options.minmax_enabled = true;
            mm.options.max_plot_points = 500;
            CHECK(session->set_plot_view_state(mm, error));
            CHECK(session->ensure_plot_data(error) != nullptr);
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
                             "plots.h5", "special.h5", "vds_source.h5"}) {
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
    test_content_plans();
    test_session_cache_retry_after_preview_budget();
    test_range_model();
    test_ranges_file_paging();
    test_ranges_file_matrix_and_slices();
    test_cache_invalidation_and_stats();
    test_selection_boundaries_and_resources();
    test_read_cache_lru_and_view_state_lru();
    test_plot_model();
    test_plot_session_and_cache();
    test_files_remain_readonly(snapshots);
    std::error_code ec;
    std::filesystem::remove("/tmp/h5b_test_not_hdf5.txt", ec);
    std::cout << (g_failures == 0 ? "PASSED " : "FAILED ") << g_checks << " checks, "
              << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
