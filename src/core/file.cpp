#include "core/file.hpp"

#include "core/error.hpp"
#include "core/handle.hpp"
#include "core/path.hpp"
#include "platform/path.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <new>
#include <set>
#include <sstream>
#include <utility>

namespace h5b::core {
namespace {

constexpr int kMaxSoftDepth = 16;

struct RawLink {
    LinkKind kind = LinkKind::Unknown;
    H5L_type_t raw_type = H5L_TYPE_ERROR;
    bool user_defined = false;
    H5O_token_t token{};
    std::string target; // soft target / "file::path" for external
};

std::string detail_suffix(const std::string &detail) {
    return detail.empty() ? std::string() : "（" + detail + "）";
}

bool read_link_value_bytes(hid_t group, const std::string &name, size_t val_size,
                           std::vector<char> &buffer, std::string &error) {
    buffer.assign(val_size + 1, '\0');
    clear_hdf5_errors();
    if (val_size > 0 &&
        H5Lget_val(group, name.c_str(), buffer.data(), buffer.size(), H5P_DEFAULT) < 0) {
        error = "无法读取链接值" + detail_suffix(take_hdf5_error());
        return false;
    }
    return true;
}

bool read_link_info(hid_t group, const std::string &name, RawLink &out, std::string &error) {
    clear_hdf5_errors();
    const htri_t exists = H5Lexists(group, name.c_str(), H5P_DEFAULT);
    if (exists == 0) {
        (void)take_hdf5_error();
        error = "对象不存在";
        return false;
    }
    clear_hdf5_errors();
    H5L_info2_t linfo{};
    if (H5Lget_info2(group, name.c_str(), &linfo, H5P_DEFAULT) < 0) {
        error = "无法读取链接信息" + detail_suffix(take_hdf5_error());
        return false;
    }
    out = RawLink{};
    out.raw_type = linfo.type;
    switch (linfo.type) {
        case H5L_TYPE_HARD:
            out.kind = LinkKind::Hard;
            out.token = linfo.u.token;
            return true;
        case H5L_TYPE_SOFT: {
            out.kind = LinkKind::Soft;
            std::vector<char> buffer;
            if (!read_link_value_bytes(group, name, linfo.u.val_size, buffer, error))
                return false;
            out.target = std::string(buffer.data());
            return true;
        }
        case H5L_TYPE_EXTERNAL: {
            out.kind = LinkKind::External;
            out.user_defined = true;
            std::vector<char> buffer;
            if (!read_link_value_bytes(group, name, linfo.u.val_size, buffer, error))
                return false;
            unsigned flags = 0;
            const char *filename = nullptr;
            const char *obj_path = nullptr;
            if (H5Lunpack_elink_val(buffer.data(), linfo.u.val_size, &flags, &filename, &obj_path) <
                0) {
                error = "无法解析外部链接" + detail_suffix(take_hdf5_error());
                return false;
            }
            out.target = std::string(filename ? filename : "") + "::" +
                         std::string(obj_path ? obj_path : "");
            return true;
        }
        default:
            out.kind = LinkKind::UserDefined;
            out.user_defined = true;
            if (linfo.type >= H5L_TYPE_UD_MIN) {
                out.target = "用户定义链接类型 " + std::to_string(static_cast<int>(linfo.type));
            } else {
                out.target = "未知链接类型 " + std::to_string(static_cast<int>(linfo.type));
            }
            return true;
    }
}

ObjectKind map_object_type(H5O_type_t type) {
    switch (type) {
        case H5O_TYPE_GROUP: return ObjectKind::Group;
        case H5O_TYPE_DATASET: return ObjectKind::Dataset;
        case H5O_TYPE_NAMED_DATATYPE: return ObjectKind::NamedDatatype;
        default: return ObjectKind::Other;
    }
}

ObjectIdentity identity_from_info(const H5O_info2_t &info) {
    ObjectIdentity id;
    id.token = info.token;
    id.valid = true;
    return id;
}

struct OpenedObject {
    ObjectKind kind = ObjectKind::Unresolved;
    GroupHandle group;
    DatasetHandle dataset;
    DatatypeHandle datatype;
    ObjectIdentity identity;
    uint64_t num_attrs = 0;
    LinkKind last_link_kind = LinkKind::Hard;
    std::string last_link_target;
    bool last_link_user_defined = false;

    hid_t object_id() const {
        switch (kind) {
            case ObjectKind::Group: return group.get();
            case ObjectKind::Dataset: return dataset.get();
            case ObjectKind::NamedDatatype: return datatype.get();
            default: return -1;
        }
    }
};

Result<OpenedObject> resolve_absolute(hid_t file, const std::string &abs_path, int soft_depth,
                                      std::set<std::string> &active_targets,
                                      std::vector<ObjectIdentity> *prefix_identities);

Result<OpenedObject> make_opened_from_info(hid_t parent_group, const std::string &name,
                                           const H5O_info2_t &oinfo, const std::string &access_path,
                                           std::string &error) {
    OpenedObject obj;
    obj.kind = map_object_type(oinfo.type);
    obj.identity = identity_from_info(oinfo);
    obj.num_attrs = static_cast<uint64_t>(oinfo.num_attrs);
    switch (oinfo.type) {
        case H5O_TYPE_GROUP: {
            clear_hdf5_errors();
            obj.group.reset(H5Gopen2(parent_group, name.c_str(), H5P_DEFAULT));
            if (!obj.group) {
                error = "无法打开 Group '" + access_path + "'" + detail_suffix(take_hdf5_error());
                return Result<OpenedObject>::failure(error);
            }
            return Result<OpenedObject>::success(std::move(obj));
        }
        case H5O_TYPE_DATASET: {
            clear_hdf5_errors();
            obj.dataset.reset(H5Dopen2(parent_group, name.c_str(), H5P_DEFAULT));
            if (!obj.dataset) {
                error = "无法打开 Dataset '" + access_path + "'" + detail_suffix(take_hdf5_error());
                return Result<OpenedObject>::failure(error);
            }
            return Result<OpenedObject>::success(std::move(obj));
        }
        case H5O_TYPE_NAMED_DATATYPE: {
            clear_hdf5_errors();
            obj.datatype.reset(H5Topen2(parent_group, name.c_str(), H5P_DEFAULT));
            if (!obj.datatype) {
                error = "无法打开命名类型 '" + access_path + "'" + detail_suffix(take_hdf5_error());
                return Result<OpenedObject>::failure(error);
            }
            return Result<OpenedObject>::success(std::move(obj));
        }
        default:
            error = "无法访问的对象类别 '" + access_path + "'";
            return Result<OpenedObject>::failure(error);
    }
}

Result<OpenedObject> resolve_absolute(hid_t file, const std::string &abs_path, int soft_depth,
                                      std::set<std::string> &active_targets,
                                      std::vector<ObjectIdentity> *prefix_identities) {
    if (!is_hdf5_absolute_path(abs_path)) {
        return Result<OpenedObject>::failure("无效的 HDF5 绝对路径：" + abs_path);
    }
    const std::string normalized = normalize_hdf5_path(abs_path);
    const auto components = split_hdf5_path(normalized);

    clear_hdf5_errors();
    GroupHandle current(H5Gopen2(file, "/", H5P_DEFAULT));
    if (!current) {
        return Result<OpenedObject>::failure("无法打开根 Group" + detail_suffix(take_hdf5_error()));
    }
    H5O_info2_t root_info{};
    clear_hdf5_errors();
    if (H5Oget_info3(current.get(), &root_info, H5O_INFO_BASIC | H5O_INFO_NUM_ATTRS) < 0) {
        return Result<OpenedObject>::failure("无法读取根 Group 信息" +
                                             detail_suffix(take_hdf5_error()));
    }
    if (prefix_identities) prefix_identities->push_back(identity_from_info(root_info));

    if (components.empty()) {
        OpenedObject root;
        root.kind = ObjectKind::Group;
        root.group = std::move(current);
        root.identity = identity_from_info(root_info);
        root.num_attrs = static_cast<uint64_t>(root_info.num_attrs);
        return Result<OpenedObject>::success(std::move(root));
    }

    std::string base_path = "/";

    for (size_t i = 0; i < components.size(); ++i) {
        const std::string &component = components[i];
        const bool is_last = (i + 1 == components.size());
        RawLink link;
        std::string link_error;
        if (!read_link_info(current.get(), component, link, link_error)) {
            return Result<OpenedObject>::failure(
                "无法解析路径 '" + normalized + "' 的组成部分 '" + component + "'：" + link_error);
        }

        if (link.kind == LinkKind::Hard) {
            H5O_info2_t oinfo{};
            clear_hdf5_errors();
            if (H5Oget_info_by_name3(current.get(), component.c_str(), &oinfo,
                                     H5O_INFO_BASIC | H5O_INFO_NUM_ATTRS, H5P_DEFAULT) < 0) {
                return Result<OpenedObject>::failure(
                    "无法读取对象 '" + component + "' 的信息" + detail_suffix(take_hdf5_error()));
            }
            if (oinfo.type != H5O_TYPE_GROUP && !is_last) {
                return Result<OpenedObject>::failure(
                    "路径组成部分 '" + component + "' 不是 Group，无法继续解析：" + normalized);
            }
            std::string open_error;
            auto opened = make_opened_from_info(current.get(), component, oinfo, normalized, open_error);
            if (!opened.ok()) return opened;
            OpenedObject obj = opened.take();
            if (obj.kind == ObjectKind::Group) {
                if (prefix_identities) prefix_identities->push_back(obj.identity);
            }
            if (is_last) {
                obj.last_link_kind = LinkKind::Hard;
                return Result<OpenedObject>::success(std::move(obj));
            }
            base_path = join_hdf5_path(base_path, component);
            current = std::move(obj.group);
            continue;
        }

        if (link.kind == LinkKind::Soft) {
            if (link.target.empty()) {
                return Result<OpenedObject>::failure(
                    "悬空软链接：'" + normalized + "' 中的 '" + component + "' 目标为空");
            }
            const std::string target_abs = resolve_soft_target_path(base_path, link.target);
            if (target_abs.empty()) {
                return Result<OpenedObject>::failure(
                    "悬空软链接：'" + normalized + "' 中的 '" + component + "' 目标无效");
            }
            if (soft_depth + 1 > kMaxSoftDepth) {
                return Result<OpenedObject>::failure(
                    "软链接嵌套超过上限（可能形成循环）：'" + normalized + "'");
            }
            if (active_targets.count(target_abs) != 0) {
                return Result<OpenedObject>::failure(
                    "软链接循环：'" + normalized + "' -> '" + link.target + "'");
            }
            active_targets.insert(target_abs);
            auto target_result = resolve_absolute(file, target_abs, soft_depth + 1, active_targets, nullptr);
            active_targets.erase(target_abs);
            if (!target_result.ok()) {
                return Result<OpenedObject>::failure(
                    "软链接 '" + component + "'（目标 '" + link.target + "'）无法解析：" +
                    target_result.error());
            }
            OpenedObject obj = target_result.take();
            if (!is_last && obj.kind != ObjectKind::Group) {
                return Result<OpenedObject>::failure(
                    "路径组成部分 '" + component + "' 是软链接且目标不是 Group，无法继续解析：" +
                    normalized);
            }
            if (prefix_identities && obj.kind == ObjectKind::Group) {
                prefix_identities->push_back(obj.identity);
            }
            if (is_last) {
                obj.last_link_kind = LinkKind::Soft;
                obj.last_link_target = link.target;
                return Result<OpenedObject>::success(std::move(obj));
            }
            base_path = target_abs;
            current = std::move(obj.group);
            continue;
        }

        if (link.kind == LinkKind::External) {
            return Result<OpenedObject>::failure("外部链接默认不跟随：" + link.target);
        }
        return Result<OpenedObject>::failure(
            "不支持的链接类型（" + link.target + "）：路径 '" + normalized + "' 的组成部分 '" +
            component + "'");
    }

    return Result<OpenedObject>::failure("无法解析路径：" + normalized);
}

bool same_token(hid_t file, const ObjectIdentity &a, const ObjectIdentity &b, bool &equal) {
    equal = false;
    if (!a.valid || !b.valid) return false;
    int cmp = 0;
    clear_hdf5_errors();
    if (H5Otoken_cmp(file, &a.token, &b.token, &cmp) < 0) {
        (void)take_hdf5_error();
        return false;
    }
    equal = (cmp == 0);
    return true;
}

bool has_duplicate_group_identity(hid_t file, const std::vector<ObjectIdentity> &prefixes) {
    for (size_t i = 0; i < prefixes.size(); ++i) {
        for (size_t j = i + 1; j < prefixes.size(); ++j) {
            bool equal = false;
            if (same_token(file, prefixes[i], prefixes[j], equal) && equal) return true;
        }
    }
    return false;
}

bool identity_in_list(hid_t file, const ObjectIdentity &id,
                      const std::vector<ObjectIdentity> &list) {
    for (const auto &other : list) {
        bool equal = false;
        if (same_token(file, id, other, equal) && equal) return true;
    }
    return false;
}

const char *builtin_filter_name(uint32_t id) {
    switch (id) {
        case H5Z_FILTER_DEFLATE: return "deflate (gzip)";
        case H5Z_FILTER_SHUFFLE: return "shuffle";
        case H5Z_FILTER_FLETCHER32: return "fletcher32";
        case H5Z_FILTER_SZIP: return "szip";
        case H5Z_FILTER_NBIT: return "nbit";
        case H5Z_FILTER_SCALEOFFSET: return "scaleoffset";
        default: return nullptr;
    }
}

std::shared_ptr<DatasetInfo> build_dataset_info(hid_t dataset_id) {
    auto info = std::make_shared<DatasetInfo>();
    DatatypeHandle type(H5Dget_type(dataset_id));
    if (type) info->type = describe_type_id(type.get());
    DataspaceHandle space(H5Dget_space(dataset_id));
    if (space) info->space = describe_space_id(space.get());

    if (!info->space.count_overflow && !type_is_variable_size(info->type) &&
        info->type.size_known) {
        uint64_t bytes = 0;
        if (checked_mul_u64(info->space.element_count, info->type.size, bytes)) {
            info->logical_size_known = true;
            info->logical_size_bytes = bytes;
        }
    }

    PlistHandle dcpl(H5Dget_create_plist(dataset_id));
    if (dcpl) {
        const H5D_layout_t layout = H5Pget_layout(dcpl.get());
        switch (layout) {
            case H5D_COMPACT: info->layout = DatasetLayout::Compact; break;
            case H5D_CONTIGUOUS: info->layout = DatasetLayout::Contiguous; break;
            case H5D_CHUNKED: info->layout = DatasetLayout::Chunked; break;
            case H5D_VIRTUAL: info->layout = DatasetLayout::Virtual; break;
            default: info->layout = DatasetLayout::Unknown; break;
        }

        auto add_block_reason = [&info](const std::string &reason) {
            if (!info->content_block_reason.empty()) info->content_block_reason += "；";
            info->content_block_reason += reason;
            info->content_read_blocked = true;
        };

        if (info->layout == DatasetLayout::Chunked && info->space.rank > 0) {
            const int rank = std::min(info->space.rank, static_cast<int>(H5S_MAX_RANK));
            std::vector<hsize_t> chunk(static_cast<size_t>(rank), 0);
            clear_hdf5_errors();
            const int ndims = H5Pget_chunk(dcpl.get(), rank, chunk.data());
            if (ndims > 0) {
                info->chunk_dims.reserve(static_cast<size_t>(ndims));
                for (int i = 0; i < ndims; ++i) {
                    info->chunk_dims.push_back(static_cast<uint64_t>(chunk[static_cast<size_t>(i)]));
                }
            } else {
                (void)take_hdf5_error();
            }
        }

        clear_hdf5_errors();
        const int nfilters = H5Pget_nfilters(dcpl.get());
        if (nfilters > 0) {
            std::string unknown_ids;
            for (int i = 0; i < nfilters && i < 64; ++i) {
                unsigned flags = 0;
                size_t cd_nelmts = 64;
                unsigned cd_values[64] = {};
                char filter_name[256] = {};
                unsigned filter_config = 0;
                clear_hdf5_errors();
                const H5Z_filter_t filter_id =
                    H5Pget_filter2(dcpl.get(), static_cast<unsigned>(i), &flags, &cd_nelmts,
                                   cd_values, sizeof(filter_name), filter_name, &filter_config);
                if (filter_id < 0) {
                    (void)take_hdf5_error();
                    continue;
                }
                FilterInfo fi;
                fi.id = static_cast<uint32_t>(filter_id);
                fi.flags = flags;
                const char *builtin = builtin_filter_name(fi.id);
                fi.builtin = builtin != nullptr;
                if (fi.builtin) {
                    fi.name = builtin;
                } else {
                    fi.name = filter_name[0] ? filter_name
                                             : ("过滤器 id " + std::to_string(fi.id));
                    if (!unknown_ids.empty()) unknown_ids += ", ";
                    unknown_ids += std::to_string(fi.id);
                }
                info->filters.push_back(std::move(fi));
            }
            if (!unknown_ids.empty()) {
                add_block_reason("包含第三方或未知过滤器（" + unknown_ids +
                                 "），默认仅展示元数据");
            }
        }

        if (info->layout == DatasetLayout::Virtual) {
            info->is_virtual = true;
            size_t count = 0;
            clear_hdf5_errors();
            if (H5Pget_virtual_count(dcpl.get(), &count) >= 0) {
                info->virtual_source_count = static_cast<uint64_t>(count);
            } else {
                (void)take_hdf5_error();
            }
            add_block_reason("虚拟数据集（Virtual Dataset）默认仅展示元数据");
        }

        clear_hdf5_errors();
        const int external_count = H5Pget_external_count(dcpl.get());
        if (external_count > 0) {
            info->has_external_storage = true;
            info->external_file_count = external_count;
            add_block_reason("原始数据存储位于外部文件，默认不读取内容");
        } else if (external_count < 0) {
            (void)take_hdf5_error();
        }
    }

    if (info->layout != DatasetLayout::Virtual) {
        clear_hdf5_errors();
        info->storage_size_bytes = static_cast<uint64_t>(H5Dget_storage_size(dataset_id));
        info->storage_size_known = true;
    }
    return info;
}

} // namespace

struct File::Impl {
    FileHandle file;
    std::string display_path;     // UTF-8 path as provided/canonicalized
    std::string hdf5_path;        // platform encoding path
    uint64_t file_size = 0;
    bool file_size_known = false;
};

File::File(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
File::File(File &&) noexcept = default;
File &File::operator=(File &&) noexcept = default;
File::~File() = default;

Result<File> File::open_readonly(const std::string &utf8_path) {
    ensure_hdf5_initialized();
    if (utf8_path.empty()) return Result<File>::failure("文件路径为空");
    std::vector<std::string> candidates;
    std::string encode_error;
    if (!platform::hdf5_file_path_candidates(utf8_path, candidates, encode_error) ||
        candidates.empty()) {
        return Result<File>::failure(encode_error.empty() ? "文件路径编码转换失败：" + utf8_path
                                                          : encode_error + "：" + utf8_path);
    }

    std::error_code ec;
    const auto fs_path = platform::path_from_utf8(utf8_path);
    const bool exists = std::filesystem::exists(fs_path, ec);
    if (ec || !exists) {
        return Result<File>::failure("文件不存在或无法访问：" + utf8_path);
    }
    if (!std::filesystem::is_regular_file(fs_path, ec) || ec) {
        return Result<File>::failure("路径不是普通文件：" + utf8_path);
    }

    FileHandle file;
    std::string hdf5_path;
    std::string last_detail;
    bool accessible_any = false;
    for (const std::string &candidate : candidates) {
        clear_hdf5_errors();
        const htri_t accessible = H5Fis_accessible(candidate.c_str(), H5P_DEFAULT);
        if (accessible <= 0) {
            (void)take_hdf5_error();
            continue;
        }
        accessible_any = true;
        clear_hdf5_errors();
        file.reset(H5Fopen(candidate.c_str(), H5F_ACC_RDONLY, H5P_DEFAULT));
        if (file) {
            hdf5_path = candidate;
            break;
        }
        last_detail = take_hdf5_error();
    }
    if (!file) {
        if (!accessible_any) {
            return Result<File>::failure("不是可访问的 HDF5 文件：" + utf8_path);
        }
        return Result<File>::failure("无法以只读方式打开 HDF5 文件：" + utf8_path +
                                     detail_suffix(last_detail));
    }

    auto impl = std::make_unique<Impl>();
    impl->file = std::move(file);
    impl->display_path = utf8_path;
    impl->hdf5_path = hdf5_path;
    clear_hdf5_errors();
    hsize_t h5_size = 0;
    if (H5Fget_filesize(impl->file.get(), &h5_size) >= 0) {
        impl->file_size = static_cast<uint64_t>(h5_size);
        impl->file_size_known = true;
    } else {
        (void)take_hdf5_error();
        ec.clear();
        const auto size = std::filesystem::file_size(fs_path, ec);
        if (!ec) {
            impl->file_size = static_cast<uint64_t>(size);
            impl->file_size_known = true;
        }
    }
    return Result<File>::success(File(std::move(impl)));
}

const std::string &File::path() const { return impl_->display_path; }
uint64_t File::file_size() const { return impl_->file_size; }
bool File::file_size_known() const { return impl_->file_size_known; }

bool File::same_identity(const ObjectIdentity &a, const ObjectIdentity &b) const {
    bool equal = false;
    if (!same_token(impl_->file.get(), a, b, equal)) return false;
    return equal;
}

Result<GroupListing> File::list_group(const std::string &path) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<GroupListing>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(path);
    if (normalized.empty()) {
        return Result<GroupListing>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" + path);
    }

    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<GroupListing>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<GroupListing>::failure(
            "检测到循环引用：访问路径重复经过同一 Group，已停止加载：" + normalized);
    }
    OpenedObject root_obj = resolved.take();
    if (root_obj.kind != ObjectKind::Group) {
        return Result<GroupListing>::failure("对象不是 Group：" + normalized);
    }

    GroupListing listing;
    listing.path = normalized;
    listing.identity = root_obj.identity;
    listing.num_attrs = root_obj.num_attrs;
    listing.group_prefix_identities = prefixes;

    std::vector<std::string> names;
    struct IterCtx {
        std::vector<std::string> *names;
    } ctx{&names};
    auto callback = [](hid_t /*group*/, const char *name, const H5L_info2_t * /*info*/,
                       void *op_data) -> herr_t {
        auto *c = static_cast<IterCtx *>(op_data);
        if (name && c && c->names) c->names->emplace_back(name);
        return 0;
    };
    hsize_t idx = 0;
    clear_hdf5_errors();
    if (H5Literate2(root_obj.group.get(), H5_INDEX_NAME, H5_ITER_INC, &idx, callback, &ctx) < 0) {
        return Result<GroupListing>::failure("枚举 Group 子项失败：" + normalized +
                                             detail_suffix(take_hdf5_error()));
    }

    const hid_t file_id = impl_->file.get();
    listing.entries.reserve(names.size());
    for (const std::string &name : names) {
        ObjectEntry entry;
        entry.name = name;
        entry.path = join_hdf5_path(normalized, name);

        RawLink link;
        std::string link_error;
        if (!read_link_info(root_obj.group.get(), name, link, link_error)) {
            entry.resolved = false;
            entry.kind = ObjectKind::Unresolved;
            entry.link_error = link_error;
            listing.entries.push_back(std::move(entry));
            continue;
        }
        entry.link_kind = link.kind;
        entry.link_user_defined = link.user_defined;

        if (link.kind == LinkKind::Hard) {
            H5O_info2_t oinfo{};
            clear_hdf5_errors();
            if (H5Oget_info_by_name3(root_obj.group.get(), name.c_str(), &oinfo,
                                     H5O_INFO_BASIC | H5O_INFO_NUM_ATTRS, H5P_DEFAULT) < 0) {
                entry.resolved = false;
                entry.link_error =
                    "无法读取对象信息" + detail_suffix(take_hdf5_error());
                listing.entries.push_back(std::move(entry));
                continue;
            }
            entry.resolved = true;
            entry.kind = map_object_type(oinfo.type);
            entry.identity = identity_from_info(oinfo);
            entry.num_attrs = static_cast<uint64_t>(oinfo.num_attrs);
            switch (oinfo.type) {
                case H5O_TYPE_GROUP:
                    if (identity_in_list(file_id, entry.identity, prefixes)) {
                        entry.cycle = true;
                        entry.link_error = "循环引用：指向访问路径上的祖先 Group";
                    }
                    break;
                case H5O_TYPE_DATASET: {
                    clear_hdf5_errors();
                    DatasetHandle ds(H5Dopen2(root_obj.group.get(), name.c_str(), H5P_DEFAULT));
                    if (ds) {
                        entry.dataset = build_dataset_info(ds.get());
                    } else {
                        entry.resolved = false;
                        entry.link_error = "无法打开 Dataset" + detail_suffix(take_hdf5_error());
                    }
                    break;
                }
                case H5O_TYPE_NAMED_DATATYPE: {
                    clear_hdf5_errors();
                    DatatypeHandle dt(H5Topen2(root_obj.group.get(), name.c_str(), H5P_DEFAULT));
                    if (dt) {
                        entry.named_type = std::make_shared<TypeInfo>(describe_type_id(dt.get()));
                    } else {
                        entry.resolved = false;
                        entry.link_error = "无法打开命名类型" + detail_suffix(take_hdf5_error());
                    }
                    break;
                }
                default:
                    break;
            }
            listing.entries.push_back(std::move(entry));
            continue;
        }

        if (link.kind == LinkKind::Soft) {
            entry.link_target = link.target;
            std::set<std::string> target_active;
            std::vector<ObjectIdentity> child_prefixes;
            auto target_result = resolve_absolute(file_id, entry.path, 0, target_active, &child_prefixes);
            if (!target_result.ok()) {
                entry.resolved = false;
                entry.kind = ObjectKind::Unresolved;
                entry.link_error = "软链接无法解析：" + target_result.error();
                listing.entries.push_back(std::move(entry));
                continue;
            }
            OpenedObject obj = target_result.take();
            entry.resolved = true;
            entry.kind = obj.kind;
            entry.identity = obj.identity;
            entry.num_attrs = obj.num_attrs;
            if (obj.kind == ObjectKind::Group &&
                identity_in_list(file_id, entry.identity, prefixes)) {
                entry.cycle = true;
                entry.link_error = "循环引用：软链接指向访问路径上的祖先 Group";
            }
            if (obj.kind == ObjectKind::Dataset && obj.dataset) {
                entry.dataset = build_dataset_info(obj.dataset.get());
            } else if (obj.kind == ObjectKind::NamedDatatype && obj.datatype) {
                entry.named_type = std::make_shared<TypeInfo>(describe_type_id(obj.datatype.get()));
            }
            listing.entries.push_back(std::move(entry));
            continue;
        }

        // External and user-defined links are never followed.
        entry.resolved = false;
        entry.kind = ObjectKind::Unresolved;
        entry.link_target = link.target;
        if (link.kind == LinkKind::External) {
            entry.link_error = "外部链接默认不跟随：" + link.target;
        } else {
            entry.link_error = "不支持的链接类型：" + link.target;
        }
        listing.entries.push_back(std::move(entry));
    }
    return Result<GroupListing>::success(std::move(listing));
}

Result<ObjectDescription> File::describe(const std::string &path) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<ObjectDescription>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(path);
    if (normalized.empty()) {
        return Result<ObjectDescription>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" + path);
    }
    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<ObjectDescription>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<ObjectDescription>::failure(
            "检测到循环引用：访问路径重复经过同一 Group：" + normalized);
    }
    OpenedObject obj = resolved.take();
    ObjectDescription desc;
    desc.path = normalized;
    desc.kind = obj.kind;
    desc.identity = obj.identity;
    desc.num_attrs = obj.num_attrs;
    desc.incoming_link_kind = obj.last_link_kind;
    desc.incoming_link_target = obj.last_link_target;
    if (obj.kind == ObjectKind::Dataset && obj.dataset) {
        desc.dataset = build_dataset_info(obj.dataset.get());
    } else if (obj.kind == ObjectKind::NamedDatatype && obj.datatype) {
        desc.named_type = std::make_shared<TypeInfo>(describe_type_id(obj.datatype.get()));
    }
    return Result<ObjectDescription>::success(std::move(desc));
}

Result<AttributeList> File::list_attributes(const std::string &object_path) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<AttributeList>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(object_path);
    if (normalized.empty()) {
        return Result<AttributeList>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" + object_path);
    }
    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<AttributeList>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<AttributeList>::failure(
            "检测到循环引用：访问路径重复经过同一 Group：" + normalized);
    }
    OpenedObject obj = resolved.take();
    const hid_t loc = obj.object_id();
    if (loc < 0) return Result<AttributeList>::failure("对象不可读取：" + normalized);

    H5O_info2_t oinfo{};
    clear_hdf5_errors();
    if (H5Oget_info3(loc, &oinfo, H5O_INFO_BASIC | H5O_INFO_NUM_ATTRS) < 0) {
        return Result<AttributeList>::failure("无法读取对象属性数量：" + normalized +
                                             detail_suffix(take_hdf5_error()));
    }
    const uint64_t count = static_cast<uint64_t>(oinfo.num_attrs);
    if (count > 100000) {
        return Result<AttributeList>::failure("对象属性数量异常（" + std::to_string(count) +
                                             "），拒绝枚举：" + normalized);
    }

    AttributeList list;
    list.path = normalized;
    list.owner_kind = obj.kind;
    list.attributes.reserve(static_cast<size_t>(count));
    for (uint64_t i = 0; i < count; ++i) {
        clear_hdf5_errors();
        AttributeHandle attr(H5Aopen_idx(loc, static_cast<unsigned>(i)));
        if (!attr) {
            (void)take_hdf5_error();
            continue;
        }
        clear_hdf5_errors();
        const ssize_t name_len = H5Aget_name(attr.get(), 0, nullptr);
        if (name_len < 0) {
            (void)take_hdf5_error();
            continue;
        }
        std::string name(static_cast<size_t>(name_len) + 1, '\0');
        clear_hdf5_errors();
        if (H5Aget_name(attr.get(), name.size(), name.data()) < 0) {
            (void)take_hdf5_error();
            continue;
        }
        name.resize(static_cast<size_t>(name_len));

        AttributeInfo info;
        info.name = std::move(name);
        DatatypeHandle type(H5Aget_type(attr.get()));
        DataspaceHandle space(H5Aget_space(attr.get()));
        if (type) info.type = describe_type_id(type.get());
        if (space) info.space = describe_space_id(space.get());
        clear_hdf5_errors();
        info.storage_size_bytes = static_cast<uint64_t>(H5Aget_storage_size(attr.get()));
        info.storage_size_known = true;
        if (!info.space.count_overflow && !type_is_variable_size(info.type) &&
            info.type.size_known) {
            uint64_t bytes = 0;
            if (checked_mul_u64(info.space.element_count, info.type.size, bytes)) {
                info.logical_size_known = true;
                info.logical_size_bytes = bytes;
            }
        }
        list.attributes.push_back(std::move(info));
    }
    std::sort(list.attributes.begin(), list.attributes.end(),
              [](const AttributeInfo &a, const AttributeInfo &b) { return a.name < b.name; });
    return Result<AttributeList>::success(std::move(list));
}

namespace {

struct VlenAllocContext {
    uint64_t budget = 0;
    uint64_t used = 0;
    bool exceeded = false;
    std::vector<std::pair<void *, size_t>> allocations;

    void *allocate(size_t size) {
        if (size > std::numeric_limits<uint64_t>::max() - used ||
            (budget != 0 && used + size > budget)) {
            exceeded = true;
            return nullptr;
        }
        void *ptr = std::malloc(size == 0 ? 1 : size);
        if (!ptr) {
            exceeded = true;
            return nullptr;
        }
        used += size;
        allocations.emplace_back(ptr, size);
        return ptr;
    }

    void deallocate(void *ptr) {
        if (!ptr) return;
        for (auto it = allocations.begin(); it != allocations.end(); ++it) {
            if (it->first == ptr) {
                used -= it->second;
                allocations.erase(it);
                break;
            }
        }
        std::free(ptr);
    }

    void release_remaining() {
        for (auto &item : allocations) std::free(item.first);
        allocations.clear();
        used = 0;
    }
};

void *vlen_alloc_callback(size_t size, void *info) {
    return static_cast<VlenAllocContext *>(info)->allocate(size);
}

void vlen_free_callback(void *mem, void *info) {
    static_cast<VlenAllocContext *>(info)->deallocate(mem);
}

std::string read_error_with_detail(const std::string &prefix, const std::string &detail) {
    if (detail.empty()) return prefix;
    return prefix + "：" + detail;
}

} // namespace

namespace {

hid_t native_integer_type(IntSign sign, size_t size);

bool build_array_memory_type(hid_t file_array_type, const TypeInfo &array_type,
                             const ArraySupport &support, DatatypeHandle &out,
                             std::string &error) {
    out.reset();
    if (!array_type.super) {
        error = "Array 基础类型无效";
        return false;
    }
    const TypeInfo &super = *array_type.super;
    DatatypeHandle string_super;
    DatatypeHandle enum_native_type;
    DatatypeHandle enum_native_base;
    hid_t element_mem = -1;
    switch (super.type_class) {
        case TypeClass::Integer: {
            element_mem = native_integer_type(super.sign, super.size);
            if (element_mem < 0) {
                error = "无法确定 Array 整数内存类型";
                return false;
            }
            break;
        }
        case TypeClass::Float: {
            if (support.kind == ValueKind::Float32) {
                element_mem = H5T_NATIVE_FLOAT;
            } else if (support.kind == ValueKind::Float64) {
                element_mem = H5T_NATIVE_DOUBLE;
            } else {
                error = "无法确定 Array 浮点内存类型";
                return false;
            }
            break;
        }
        case TypeClass::Enum: {
            const TypeInfo *base = super.super.get();
            if (!base || base->type_class != TypeClass::Integer || !base->size_known) {
                error = "Array Enum 基础整数类型无效";
                return false;
            }
            // Prefer the native integer base type corresponding to the file
            // Enum super type; fall back to the matching H5T_NATIVE_* type.
            bool native_ok = false;
            clear_hdf5_errors();
            DatatypeHandle file_enum(H5Tget_super(file_array_type));
            if (file_enum) {
                clear_hdf5_errors();
                enum_native_type.reset(H5Tget_native_type(file_enum.get(), H5T_DIR_ASCEND));
                if (!enum_native_type) (void)take_hdf5_error();
            } else {
                (void)take_hdf5_error();
            }
            if (enum_native_type) {
                const H5T_class_t cls = H5Tget_class(enum_native_type.get());
                if (cls == H5T_ENUM) {
                    clear_hdf5_errors();
                    enum_native_base.reset(H5Tget_super(enum_native_type.get()));
                    if (!enum_native_base) (void)take_hdf5_error();
                } else if (cls == H5T_INTEGER) {
                    enum_native_base.reset(H5Tcopy(enum_native_type.get()));
                }
            }
            if (enum_native_base &&
                H5Tget_class(enum_native_base.get()) == H5T_INTEGER &&
                static_cast<size_t>(H5Tget_size(enum_native_base.get())) == base->size &&
                ((base->sign == IntSign::Signed &&
                  H5Tget_sign(enum_native_base.get()) == H5T_SGN_2) ||
                 (base->sign == IntSign::Unsigned &&
                  H5Tget_sign(enum_native_base.get()) == H5T_SGN_NONE))) {
                element_mem = enum_native_base.get();
                native_ok = true;
            }
            if (!native_ok) {
                enum_native_type.reset();
                enum_native_base.reset();
                element_mem = native_integer_type(base->sign, base->size);
            }
            if (element_mem < 0) {
                error = "无法确定 Array Enum 原生基础整数内存类型";
                return false;
            }
            break;
        }
        case TypeClass::String: {
            clear_hdf5_errors();
            DatatypeHandle file_super(H5Tget_super(file_array_type));
            if (!file_super) {
                error = "无法读取 Array 字符串基础类型" + detail_suffix(take_hdf5_error());
                return false;
            }
            clear_hdf5_errors();
            string_super.reset(H5Tcopy(file_super.get()));
            if (!string_super) {
                error = "无法创建 Array 字符串内存基础类型" + detail_suffix(take_hdf5_error());
                return false;
            }
            element_mem = string_super.get();
            break;
        }
        default:
            error = "不支持的 Array 基础类型";
            return false;
    }
    std::vector<hsize_t> dims;
    dims.reserve(array_type.array_dims.size());
    for (uint64_t dim : array_type.array_dims) {
        if (dim > static_cast<uint64_t>(std::numeric_limits<hsize_t>::max())) {
            error = "Array 内部维度超出 HDF5 范围";
            return false;
        }
        dims.push_back(static_cast<hsize_t>(dim));
    }
    clear_hdf5_errors();
    DatatypeHandle array_mem(
        H5Tarray_create2(element_mem, static_cast<int>(dims.size()), dims.data()));
    if (!array_mem) {
        error = "无法创建内存 Array 类型" + detail_suffix(take_hdf5_error());
        return false;
    }
    out = std::move(array_mem);
    return true;
}

DataRead read_array_values(bool is_attribute, hid_t object_id, hid_t type_id, hid_t space_id,
                           const TypeInfo &ti, const SpaceInfo &sp,
                           const DataSelection &requested, const ReadLimits &limits) {
    using core::DataRead;
    using core::ReadState;

    const ArraySupport support = analyze_array_type(ti);
    if (!support.readable) {
        return DataRead::failure(ReadState::Unsupported,
                                 "暂不支持读取该 Array 类型的内容：" + support.reason);
    }
    if (sp.space_class == SpaceClass::Unknown) {
        return DataRead::failure(ReadState::Error, "数据空间信息无效");
    }
    if (sp.count_overflow) {
        return DataRead::failure(ReadState::Unsupported, "数据空间元素数量超出可计算范围");
    }
    if (sp.is_null()) {
        return DataRead::failure(ReadState::Empty, "Null Dataspace：对象没有数据空间");
    }
    if (sp.is_simple() && sp.element_count == 0) {
        return DataRead::failure(ReadState::Empty, "空数组：元素数量为 0");
    }
    const bool scalar_space = sp.is_scalar();
    if (!scalar_space) {
        if (sp.space_class != SpaceClass::Simple) {
            return DataRead::failure(ReadState::Unsupported, "无法识别的数据空间类别");
        }
        if (sp.rank != 1 || sp.dims.size() != 1) {
            return DataRead::failure(
                ReadState::Unsupported,
                is_attribute
                    ? "Rank 2+ Array Attribute 仅展示完整类型结构与 Shape，暂不读取内容"
                    : "Rank 2+ Array Dataset 仅展示完整类型结构与 Shape，不提供内容表格");
        }
    }

    DataSelection selection;
    if (is_attribute) {
        selection = scalar_space ? DataSelection{} : full_selection(sp);
    } else if (scalar_space) {
        if (!requested.empty()) {
            return DataRead::failure(ReadState::Error, "标量数据不接受切片选择");
        }
        selection = {};
    } else {
        if (requested.start.size() != 1 || requested.count.size() != 1) {
            return DataRead::failure(ReadState::Error, "读取范围维度与数据空间不一致");
        }
        const uint64_t dim = sp.dims[0];
        if (requested.start[0] > dim || requested.count[0] > dim - requested.start[0]) {
            return DataRead::failure(ReadState::Error, "读取范围超出数据空间边界");
        }
        selection = requested;
    }

    uint64_t element_count = 1;
    if (scalar_space) {
        element_count = 1;
    } else if (!selection_element_count(selection, element_count)) {
        return DataRead::failure(ReadState::Error, "读取范围元素数量计算溢出");
    }
    if (element_count == 0) {
        return DataRead::failure(ReadState::Empty, "读取范围为空（0 个元素）");
    }
    uint64_t total_values = 0;
    if (!checked_mul_u64(element_count, support.values_per_element, total_values)) {
        return DataRead::failure(ReadState::OverBudget, "Array 基础元素数量计算溢出");
    }
    if (limits.max_elements != 0 && element_count > limits.max_elements) {
        return DataRead::failure(
            ReadState::OverBudget,
            "读取元素数量 " + std::to_string(element_count) + " 超过单次上限 " +
                std::to_string(limits.max_elements));
    }
    if (limits.max_elements != 0 && total_values > limits.max_elements) {
        return DataRead::failure(
            ReadState::OverBudget,
            "Array 基础元素数量 " + std::to_string(total_values) +
                "（外部元素 " + std::to_string(element_count) + " × 每个 Array " +
                std::to_string(support.values_per_element) + "）超过单次上限 " +
                std::to_string(limits.max_elements));
    }
    if (element_count > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
        total_values > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return DataRead::failure(ReadState::OverBudget, "Array 读取元素数量超出平台索引范围");
    }
    if (support.memory_element_size == 0 || support.result_slot_size == 0) {
        return DataRead::failure(ReadState::Error, "Array 数据类型大小无效");
    }
    uint64_t temporary_bytes = 0;
    uint64_t final_bytes = 0;
    uint64_t total_bytes = 0;
    if (!checked_mul_u64(total_values, support.memory_element_size, temporary_bytes) ||
        !checked_mul_u64(total_values, support.result_slot_size, final_bytes) ||
        temporary_bytes > std::numeric_limits<uint64_t>::max() - final_bytes) {
        return DataRead::failure(ReadState::OverBudget, "Array 读取字节数计算溢出");
    }
    total_bytes = temporary_bytes + final_bytes;
    if (limits.max_bytes != 0 && total_bytes > limits.max_bytes) {
        return DataRead::failure(
            ReadState::OverBudget,
            "Array 读取需要 " + std::to_string(total_bytes) + " 字节（临时数组缓冲 " +
                std::to_string(temporary_bytes) + " 字节 + 结果缓冲 " +
                std::to_string(final_bytes) + " 字节），超过上限 " +
                std::to_string(limits.max_bytes) + " 字节");
    }
    if (temporary_bytes > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
        final_bytes > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return DataRead::failure(ReadState::Error, "Array 读取缓冲大小超出平台范围");
    }

    DatatypeHandle mem_type;
    std::string type_error;
    if (!build_array_memory_type(type_id, ti, support, mem_type, type_error)) {
        return DataRead::failure(ReadState::Error, type_error);
    }

    DataspaceHandle mem_space;
    DataspaceHandle file_space;
    if (scalar_space) {
        mem_space.reset(H5Screate(H5S_SCALAR));
    } else {
        const hsize_t dims[1] = {static_cast<hsize_t>(element_count)};
        mem_space.reset(H5Screate_simple(1, dims, nullptr));
    }
    if (!mem_space) {
        return DataRead::failure(ReadState::Error,
                                 "无法创建内存数据空间" + detail_suffix(take_hdf5_error()));
    }
    if (!is_attribute) {
        clear_hdf5_errors();
        file_space.reset(H5Scopy(space_id));
        if (!file_space) {
            return DataRead::failure(ReadState::Error,
                                     "无法复制文件数据空间" + detail_suffix(take_hdf5_error()));
        }
        if (!scalar_space) {
            const hsize_t hstart[1] = {static_cast<hsize_t>(selection.start[0])};
            const hsize_t hcount[1] = {static_cast<hsize_t>(selection.count[0])};
            clear_hdf5_errors();
            if (H5Sselect_hyperslab(file_space.get(), H5S_SELECT_SET, hstart, nullptr, hcount,
                                    nullptr) < 0) {
                return DataRead::failure(ReadState::Error,
                                         "选择数据范围失败" + detail_suffix(take_hdf5_error()));
            }
        }
    }

    try {
        std::vector<unsigned char> temp(static_cast<size_t>(temporary_bytes), 0);
        clear_hdf5_errors();
        herr_t rc = 0;
        if (is_attribute) {
            rc = H5Aread(object_id, mem_type.get(), temp.data());
        } else {
            rc = H5Dread(object_id, mem_type.get(), mem_space.get(), file_space.get(),
                         H5P_DEFAULT, temp.data());
        }
        if (rc < 0) {
            const std::string detail = take_hdf5_error();
            return DataRead::failure(ReadState::Error,
                                     read_error_with_detail("读取 Array 数据失败", detail));
        }

        DataRead out;
        out.state = ReadState::Success;
        out.scalar_space = scalar_space;
        out.total_elements = sp.element_count;
        out.data.kind = support.kind;
        out.data.scalar = scalar_space;
        out.selection_start = selection.start;
        out.selection_count = selection.count;
        if (scalar_space) {
            out.selection_is_full = true;
        } else if (is_attribute) {
            out.selection_is_full = true;
            out.selection_count = sp.dims;
        } else {
            out.selection_is_full =
                (selection.start.size() == 1 && selection.start[0] == 0 &&
                 selection.count.size() == 1 && selection.count[0] == sp.dims[0]);
        }
        if (!scalar_space) out.data.selection_dims = out.selection_count;

        const size_t n = static_cast<size_t>(total_values);
        const size_t stride = static_cast<size_t>(support.memory_element_size);
        if (support.kind == ValueKind::Int64) {
            out.data.i64.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const unsigned char *src = temp.data() + i * stride;
                int64_t value = 0;
                switch (stride) {
                    case 1: { int8_t v = 0; std::memcpy(&v, src, 1); value = v; break; }
                    case 2: { int16_t v = 0; std::memcpy(&v, src, 2); value = v; break; }
                    case 4: { int32_t v = 0; std::memcpy(&v, src, 4); value = v; break; }
                    case 8: std::memcpy(&value, src, 8); break;
                    default:
                        return DataRead::failure(ReadState::Error,
                                                 "不支持的 Array 整数内存宽度");
                }
                out.data.i64[i] = value;
            }
        } else if (support.kind == ValueKind::UInt64) {
            out.data.u64.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const unsigned char *src = temp.data() + i * stride;
                uint64_t value = 0;
                switch (stride) {
                    case 1: { uint8_t v = 0; std::memcpy(&v, src, 1); value = v; break; }
                    case 2: { uint16_t v = 0; std::memcpy(&v, src, 2); value = v; break; }
                    case 4: { uint32_t v = 0; std::memcpy(&v, src, 4); value = v; break; }
                    case 8: std::memcpy(&value, src, 8); break;
                    default:
                        return DataRead::failure(ReadState::Error,
                                                 "不支持的 Array 整数内存宽度");
                }
                out.data.u64[i] = value;
            }
        } else if (support.kind == ValueKind::Float32) {
            out.data.f32.resize(n);
            for (size_t i = 0; i < n; ++i) {
                float value = 0.0f;
                std::memcpy(&value, temp.data() + i * stride, sizeof(float));
                out.data.f32[i] = value;
            }
        } else if (support.kind == ValueKind::Float64) {
            out.data.f64.resize(n);
            for (size_t i = 0; i < n; ++i) {
                double value = 0.0;
                std::memcpy(&value, temp.data() + i * stride, sizeof(double));
                out.data.f64[i] = value;
            }
        } else if (support.kind == ValueKind::String) {
            const size_t str_size = static_cast<size_t>(support.string_element_size);
            out.data.strings.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const unsigned char *src = temp.data() + i * stride;
                out.data.strings[i].assign(reinterpret_cast<const char *>(src), str_size);
            }
        } else {
            return DataRead::failure(ReadState::Unsupported, "不支持的 Array 元素类型");
        }
        return out;
    } catch (const std::bad_alloc &) {
        return DataRead::failure(ReadState::Error, "Array 读取内存分配失败");
    }
}

DataRead read_values(bool is_attribute, hid_t object_id, hid_t type_id, hid_t space_id,
                     const TypeInfo &ti, const SpaceInfo &sp, const DataSelection &requested,
                     const ReadLimits &limits) {
    using core::DataRead;
    using core::ReadState;

    if (ti.type_class == TypeClass::Array) {
        return read_array_values(is_attribute, object_id, type_id, space_id, ti, sp, requested,
                                 limits);
    }

    const auto value_kind = supported_value_kind(ti);
    if (!value_kind) {
        return DataRead::failure(ReadState::Unsupported,
                                 "暂不支持读取该数据类型的内容（仅展示结构描述）");
    }
    const ValueKind vk = *value_kind;

    if (sp.space_class == SpaceClass::Unknown) {
        return DataRead::failure(ReadState::Error, "数据空间信息无效");
    }
    if (sp.count_overflow) {
        return DataRead::failure(ReadState::Unsupported, "数据空间元素数量超出可计算范围");
    }
    if (sp.is_null()) {
        return DataRead::failure(ReadState::Empty, "Null Dataspace：对象没有数据空间");
    }
    if (sp.is_simple() && sp.element_count == 0) {
        return DataRead::failure(ReadState::Empty, "空数组：元素数量为 0");
    }

    const bool scalar_space = sp.is_scalar();
    DataSelection selection;
    if (is_attribute) {
        if (scalar_space) {
            selection = {};
        } else {
            selection = full_selection(sp);
        }
    } else if (scalar_space) {
        if (!requested.empty()) {
            return DataRead::failure(ReadState::Error, "标量数据不接受切片选择");
        }
        selection = {};
    } else {
        if (requested.start.size() != static_cast<size_t>(sp.rank) ||
            requested.count.size() != static_cast<size_t>(sp.rank)) {
            return DataRead::failure(ReadState::Error, "读取范围维度与数据空间不一致");
        }
        for (int i = 0; i < sp.rank; ++i) {
            const size_t k = static_cast<size_t>(i);
            const uint64_t dim = sp.dims[k];
            if (requested.start[k] > dim || requested.count[k] > dim - requested.start[k]) {
                return DataRead::failure(ReadState::Error, "读取范围超出数据空间边界");
            }
        }
        selection = requested;
    }

    uint64_t element_count = 1;
    if (scalar_space) {
        element_count = 1;
    } else if (!selection_element_count(selection, element_count)) {
        return DataRead::failure(ReadState::Error, "读取范围元素数量计算溢出");
    }
    if (element_count == 0) {
        return DataRead::failure(ReadState::Empty, "读取范围为空（0 个元素）");
    }
    if (limits.max_elements != 0 && element_count > limits.max_elements) {
        return DataRead::failure(ReadState::OverBudget,
                                 "读取元素数量 " + std::to_string(element_count) +
                                     " 超过单次上限 " + std::to_string(limits.max_elements));
    }
    if (element_count > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return DataRead::failure(ReadState::OverBudget, "读取元素数量超出平台索引范围");
    }

    const bool is_enum = (ti.type_class == TypeClass::Enum);
    // Enum content is materialized through its standard integer base type,
    // never through the Enum type's own conversion path. Budgets and buffers
    // therefore use the base integer width/sign/order.
    const TypeInfo *base_type = is_enum ? value_base_type(ti) : &ti;
    if (is_enum && (!base_type || base_type->type_class != TypeClass::Integer)) {
        return DataRead::failure(ReadState::Unsupported,
                                 "Enum 基础整数类型无效，无法读取内容");
    }
    const size_t element_size = base_type ? base_type->size : ti.size;
    const bool is_string = (vk == ValueKind::String);
    const bool vlen_string = is_string && ti.variable_length;
    if (is_string && vlen_string && is_attribute && !limits.allow_unbounded_vlen) {
        return DataRead::failure(
            ReadState::NeedsExplicit,
            "可变长度属性内容默认不自动读取，请显式请求读取（大小无法预先严格限制）");
    }

    const size_t n = static_cast<size_t>(element_count);
    if (!vlen_string) {
        uint64_t bytes = 0;
        if (!checked_mul_u64(element_count, static_cast<uint64_t>(element_size), bytes)) {
            return DataRead::failure(ReadState::OverBudget, "读取数据字节数计算溢出");
        }
        if (limits.max_bytes != 0 && bytes > limits.max_bytes) {
            return DataRead::failure(
                ReadState::OverBudget,
                "读取数据需要 " + std::to_string(bytes) + " 字节，超过上限 " +
                    std::to_string(limits.max_bytes) + " 字节");
        }
        if (element_size == 0 ||
            bytes > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return DataRead::failure(ReadState::Error, "数据类型大小无效");
        }
    }

    DataRead out;
    out.state = ReadState::Success;
    out.scalar_space = scalar_space;
    out.total_elements = sp.element_count;
    out.data.kind = vk;
    out.data.scalar = scalar_space;
    out.selection_start = selection.start;
    out.selection_count = selection.count;
    if (scalar_space) {
        out.selection_is_full = true;
    } else if (is_attribute) {
        out.selection_is_full = true;
        out.selection_start.assign(static_cast<size_t>(sp.rank), 0);
        out.selection_count = sp.dims;
    } else {
        out.selection_is_full = (selection.start == std::vector<uint64_t>(sp.dims.size(), 0) &&
                                 selection.count == sp.dims);
    }
    if (!scalar_space) out.data.selection_dims = out.selection_count;

    DataspaceHandle mem_space;
    DataspaceHandle file_space;
    if (scalar_space) {
        mem_space.reset(H5Screate(H5S_SCALAR));
    } else {
        std::vector<hsize_t> dims;
        dims.reserve(out.selection_count.size());
        for (uint64_t d : out.selection_count) dims.push_back(static_cast<hsize_t>(d));
        mem_space.reset(H5Screate_simple(static_cast<int>(dims.size()), dims.data(), nullptr));
    }
    if (!mem_space) {
        return DataRead::failure(ReadState::Error,
                                 "无法创建内存数据空间" + detail_suffix(take_hdf5_error()));
    }
    if (!is_attribute) {
        clear_hdf5_errors();
        file_space.reset(H5Scopy(space_id));
        if (!file_space) {
            return DataRead::failure(ReadState::Error,
                                     "无法复制文件数据空间" + detail_suffix(take_hdf5_error()));
        }
        if (!scalar_space) {
            std::vector<hsize_t> start_h;
            std::vector<hsize_t> count_h;
            start_h.reserve(selection.start.size());
            count_h.reserve(selection.count.size());
            for (uint64_t v : selection.start) start_h.push_back(static_cast<hsize_t>(v));
            for (uint64_t v : selection.count) count_h.push_back(static_cast<hsize_t>(v));
            clear_hdf5_errors();
            if (H5Sselect_hyperslab(file_space.get(), H5S_SELECT_SET, start_h.data(), nullptr,
                                    count_h.data(), nullptr) < 0) {
                return DataRead::failure(ReadState::Error,
                                         "选择数据范围失败" + detail_suffix(take_hdf5_error()));
            }
        }
    }

    auto do_read = [&](hid_t mem_type, void *buffer, std::string &detail) -> bool {
        clear_hdf5_errors();
        herr_t rc = 0;
        if (is_attribute) {
            rc = H5Aread(object_id, mem_type, buffer);
        } else {
            rc = H5Dread(object_id, mem_type, mem_space.get(), file_space.get(), H5P_DEFAULT,
                         buffer);
        }
        if (rc < 0) {
            detail = take_hdf5_error();
            return false;
        }
        return true;
    };

    // For Enum, prefer the native base type returned by H5Tget_native_type()
    // (its integer super type) and fall back to the matching H5T_NATIVE_*
    // type. All temporary HDF5 datatype handles are owned by RAII wrappers.
    DatatypeHandle enum_native_type;
    DatatypeHandle enum_native_base;
    auto integer_mem_type = [&](bool is_signed, size_t width, hid_t fallback) -> hid_t {
        if (!is_enum) return fallback;
        clear_hdf5_errors();
        enum_native_type.reset(H5Tget_native_type(type_id, H5T_DIR_ASCEND));
        if (!enum_native_type) {
            (void)take_hdf5_error();
            return fallback;
        }
        const H5T_class_t native_class = H5Tget_class(enum_native_type.get());
        if (native_class == H5T_ENUM) {
            clear_hdf5_errors();
            enum_native_base.reset(H5Tget_super(enum_native_type.get()));
            if (!enum_native_base) (void)take_hdf5_error();
        } else if (native_class == H5T_INTEGER) {
            enum_native_base.reset(H5Tcopy(enum_native_type.get()));
        } else {
            enum_native_base.reset();
        }
        if (enum_native_base && H5Tget_class(enum_native_base.get()) == H5T_INTEGER &&
            static_cast<size_t>(H5Tget_size(enum_native_base.get())) == width &&
            ((is_signed && H5Tget_sign(enum_native_base.get()) == H5T_SGN_2) ||
             (!is_signed && H5Tget_sign(enum_native_base.get()) == H5T_SGN_NONE))) {
            return enum_native_base.get();
        }
        enum_native_type.reset();
        enum_native_base.reset();
        clear_hdf5_errors();
        return fallback;
    };

    // Reading Enum data through its native base integer type performs the file
    // byte-order conversion in HDF5 and copies values not present in the enum
    // unchanged into the integer buffer (verified by the Enum tests).
    if (vk == ValueKind::Int64) {
        std::string detail;
        switch (element_size) {
            case 1: {
                std::vector<int8_t> tmp(n);
                if (!do_read(integer_mem_type(true, 1, H5T_NATIVE_INT8), tmp.data(), detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                out.data.i64.assign(tmp.begin(), tmp.end());
                break;
            }
            case 2: {
                std::vector<int16_t> tmp(n);
                if (!do_read(integer_mem_type(true, 2, H5T_NATIVE_INT16), tmp.data(), detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                out.data.i64.assign(tmp.begin(), tmp.end());
                break;
            }
            case 4: {
                std::vector<int32_t> tmp(n);
                if (!do_read(integer_mem_type(true, 4, H5T_NATIVE_INT32), tmp.data(), detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                out.data.i64.assign(tmp.begin(), tmp.end());
                break;
            }
            case 8:
                out.data.i64.resize(n);
                if (!do_read(integer_mem_type(true, 8, H5T_NATIVE_INT64), out.data.i64.data(),
                             detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                break;
            default:
                return DataRead::failure(ReadState::Unsupported, "不支持的整数宽度");
        }
        return out;
    }

    if (vk == ValueKind::UInt64) {
        std::string detail;
        switch (element_size) {
            case 1: {
                std::vector<uint8_t> tmp(n);
                if (!do_read(integer_mem_type(false, 1, H5T_NATIVE_UINT8), tmp.data(), detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                out.data.u64.assign(tmp.begin(), tmp.end());
                break;
            }
            case 2: {
                std::vector<uint16_t> tmp(n);
                if (!do_read(integer_mem_type(false, 2, H5T_NATIVE_UINT16), tmp.data(), detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                out.data.u64.assign(tmp.begin(), tmp.end());
                break;
            }
            case 4: {
                std::vector<uint32_t> tmp(n);
                if (!do_read(integer_mem_type(false, 4, H5T_NATIVE_UINT32), tmp.data(), detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                out.data.u64.assign(tmp.begin(), tmp.end());
                break;
            }
            case 8:
                out.data.u64.resize(n);
                if (!do_read(integer_mem_type(false, 8, H5T_NATIVE_UINT64), out.data.u64.data(),
                             detail))
                    return DataRead::failure(ReadState::Error,
                                             read_error_with_detail("读取数据失败", detail));
                break;
            default:
                return DataRead::failure(ReadState::Unsupported, "不支持的整数宽度");
        }
        return out;
    }

    if (vk == ValueKind::Float32) {
        out.data.f32.resize(n);
        std::string detail;
        if (!do_read(H5T_NATIVE_FLOAT, out.data.f32.data(), detail)) {
            return DataRead::failure(ReadState::Error,
                                     read_error_with_detail("读取数据失败", detail));
        }
        return out;
    }

    if (vk == ValueKind::Float64) {
        out.data.f64.resize(n);
        std::string detail;
        if (!do_read(H5T_NATIVE_DOUBLE, out.data.f64.data(), detail)) {
            return DataRead::failure(ReadState::Error,
                                     read_error_with_detail("读取数据失败", detail));
        }
        return out;
    }

    // Strings.
    if (!vlen_string) {
        DatatypeHandle mem_type(H5Tcopy(type_id));
        if (!mem_type) {
            return DataRead::failure(ReadState::Error,
                                     "无法创建字符串内存类型" + detail_suffix(take_hdf5_error()));
        }
        const size_t total_bytes = n * ti.size;
        std::vector<char> raw(total_bytes, '\0');
        std::string detail;
        if (!do_read(mem_type.get(), raw.data(), detail)) {
            return DataRead::failure(ReadState::Error,
                                     read_error_with_detail("读取字符串失败", detail));
        }
        out.data.strings.resize(n);
        for (size_t i = 0; i < n; ++i) {
            out.data.strings[i].assign(raw.data() + i * ti.size, ti.size);
        }
        return out;
    }

    // Variable-length strings.
    DatatypeHandle mem_type(H5Tcopy(H5T_C_S1));
    if (!mem_type) {
        return DataRead::failure(ReadState::Error,
                                 "无法创建可变长度字符串内存类型" + detail_suffix(take_hdf5_error()));
    }
    if (H5Tset_size(mem_type.get(), H5T_VARIABLE) < 0) {
        return DataRead::failure(ReadState::Error,
                                 "无法设置可变长度字符串类型" + detail_suffix(take_hdf5_error()));
    }
    const H5T_cset_t cset = (ti.cset == StringCset::Utf8) ? H5T_CSET_UTF8 : H5T_CSET_ASCII;
    if (H5Tset_cset(mem_type.get(), cset) < 0) {
        return DataRead::failure(ReadState::Error,
                                 "无法设置字符串字符集" + detail_suffix(take_hdf5_error()));
    }

    if (is_attribute) {
        std::vector<char *> pointers(n, nullptr);
        clear_hdf5_errors();
        const herr_t rc = H5Aread(object_id, mem_type.get(), pointers.data());
        if (rc < 0) {
            const std::string detail = take_hdf5_error();
            return DataRead::failure(ReadState::Error,
                                     read_error_with_detail("读取可变长度字符串属性失败", detail));
        }
        out.data.strings.resize(n);
        uint64_t total_string_bytes = 0;
        for (size_t i = 0; i < n; ++i) {
            if (pointers[i]) {
                const size_t len = std::strlen(pointers[i]);
                out.data.strings[i].assign(pointers[i], len);
                total_string_bytes += len;
            } else {
                out.data.strings[i].clear();
            }
        }
        clear_hdf5_errors();
        if (H5Dvlen_reclaim(mem_type.get(), space_id, H5P_DEFAULT, pointers.data()) < 0) {
            (void)take_hdf5_error();
        }
        if (limits.max_bytes != 0 && total_string_bytes > limits.max_bytes) {
            return DataRead::failure(
                ReadState::OverBudget,
                "属性文本内容合计 " + std::to_string(total_string_bytes) + " 字节，超过上限 " +
                    std::to_string(limits.max_bytes) + " 字节");
        }
        return out;
    }

    PlistHandle dxpl(H5Pcreate(H5P_DATASET_XFER));
    if (!dxpl) {
        return DataRead::failure(ReadState::Error,
                                 "无法创建数据传输属性列表" + detail_suffix(take_hdf5_error()));
    }
    VlenAllocContext ctx;
    ctx.budget = limits.max_vlen_alloc_bytes;
    if (H5Pset_vlen_mem_manager(dxpl.get(), vlen_alloc_callback, &ctx, vlen_free_callback, &ctx) <
        0) {
        return DataRead::failure(ReadState::Error,
                                 "无法设置可变长度分配限制" + detail_suffix(take_hdf5_error()));
    }
    std::vector<char *> pointers(n, nullptr);
    clear_hdf5_errors();
    const herr_t rc =
        H5Dread(object_id, mem_type.get(), mem_space.get(), file_space.get(), dxpl.get(),
                pointers.data());
    if (rc < 0) {
        const std::string detail = take_hdf5_error();
        ctx.release_remaining();
        if (ctx.exceeded) {
            return DataRead::failure(
                ReadState::OverBudget,
                "可变长度字符串内容超过单次内存预算 " +
                    std::to_string(limits.max_vlen_alloc_bytes) + " 字节");
        }
        return DataRead::failure(ReadState::Error,
                                 read_error_with_detail("读取可变长度字符串失败", detail));
    }
    out.data.strings.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (pointers[i]) {
            out.data.strings[i].assign(pointers[i], std::strlen(pointers[i]));
        }
    }
    clear_hdf5_errors();
    if (H5Dvlen_reclaim(mem_type.get(), mem_space.get(), dxpl.get(), pointers.data()) < 0) {
        (void)take_hdf5_error();
    }
    ctx.release_remaining();
    return out;
}

hid_t native_integer_type(IntSign sign, size_t size) {
    const bool is_signed = sign == IntSign::Signed;
    switch (size) {
        case 1: return is_signed ? H5T_NATIVE_INT8 : H5T_NATIVE_UINT8;
        case 2: return is_signed ? H5T_NATIVE_INT16 : H5T_NATIVE_UINT16;
        case 4: return is_signed ? H5T_NATIVE_INT32 : H5T_NATIVE_UINT32;
        case 8: return is_signed ? H5T_NATIVE_INT64 : H5T_NATIVE_UINT64;
        default: return -1;
    }
}

std::string compound_field_reason(const std::string &name, const std::string &reason) {
    return "字段 '" + name + "' 不可读取：" + reason;
}

CompoundRead read_compound_values(bool is_attribute, hid_t object_id, hid_t type_id,
                                  hid_t space_id, const TypeInfo &ti, const SpaceInfo &sp,
                                  const CompoundSelection &selection, const ReadLimits &limits) {
    using core::CompoundFieldBuffer;
    using core::CompoundRead;
    using core::ReadState;

    if (ti.type_class != TypeClass::Compound) {
        return CompoundRead::failure(ReadState::Unsupported, "对象不是 Compound 类型");
    }
    if (sp.space_class == SpaceClass::Unknown) {
        return CompoundRead::failure(ReadState::Error, "数据空间信息无效");
    }
    if (sp.count_overflow) {
        return CompoundRead::failure(ReadState::Unsupported, "数据空间元素数量超出可计算范围");
    }
    if (sp.is_null()) {
        return CompoundRead::failure(ReadState::Empty, "Null Dataspace：对象没有数据空间");
    }
    if (sp.is_simple() && sp.element_count == 0) {
        return CompoundRead::failure(ReadState::Empty, "空数组：元素数量为 0");
    }
    if (sp.space_class != SpaceClass::Scalar && sp.space_class != SpaceClass::Simple) {
        return CompoundRead::failure(ReadState::Unsupported, "无法识别的数据空间类别");
    }
    const bool scalar_space = sp.is_scalar();
    if (!scalar_space && (sp.rank != 1 || sp.dims.size() != 1)) {
        return CompoundRead::failure(
            ReadState::Unsupported,
            "仅支持 Scalar 或 Rank 1 的 Compound 记录读取（Rank 2+ 仅展示完整结构与 Shape）");
    }
    const uint64_t total_records = scalar_space ? 1 : sp.dims[0];

    // Validate fields: reject duplicates, unknown names and unsupported types.
    // The complete type structure is preserved separately in TypeInfo.
    struct SelectedField {
        const TypeMember *member = nullptr;
        CompoundMemberSupport support;
        uint64_t mem_offset = 0;
        int h5_index = -1;
    };
    std::vector<SelectedField> selected;
    selected.reserve(selection.fields.size());
    std::set<std::string> seen;
    for (const std::string &name : selection.fields) {
        if (!seen.insert(name).second) {
            return CompoundRead::failure(ReadState::Error, "选择字段重复：" + name);
        }
        const TypeMember *found = nullptr;
        for (const auto &member : ti.members) {
            if (member.name == name) {
                found = &member;
                break;
            }
        }
        if (!found) {
            return CompoundRead::failure(ReadState::Error, "未知字段：" + name);
        }
        if (!found->type) {
            return CompoundRead::failure(ReadState::Unsupported,
                                         compound_field_reason(name, "成员类型描述缺失"));
        }
        CompoundMemberSupport support = analyze_compound_member(*found->type);
        if (!support.readable) {
            return CompoundRead::failure(ReadState::Unsupported,
                                         compound_field_reason(name, support.reason));
        }
        SelectedField field;
        field.member = found;
        field.support = support;
        clear_hdf5_errors();
        field.h5_index = H5Tget_member_index(type_id, name.c_str());
        if (field.h5_index < 0) {
            (void)take_hdf5_error();
            return CompoundRead::failure(ReadState::Error,
                                         "无法在文件类型中按名称匹配成员 '" + name + "'");
        }
        selected.push_back(field);
    }

    // Empty field selection is valid and never issues an HDF5 read.
    if (selected.empty()) {
        CompoundRead out;
        out.state = ReadState::Success;
        out.total_records = total_records;
        out.start = 0;
        out.count = 0;
        out.scalar_space = scalar_space;
        return out;
    }

    uint64_t start = 0;
    uint64_t count = 0;
    if (is_attribute) {
        if (selection.start != 0 ||
            (selection.count != 0 && selection.count != total_records)) {
            return CompoundRead::failure(ReadState::Error, "Attribute 不支持局部范围读取");
        }
        start = 0;
        count = total_records;
    } else if (scalar_space) {
        if (selection.start != 0 || selection.count > 1) {
            return CompoundRead::failure(ReadState::Error, "标量 Compound 不接受该切片选择");
        }
        start = 0;
        count = 1;
    } else {
        if (selection.start > total_records ||
            selection.count > total_records - selection.start) {
            return CompoundRead::failure(ReadState::Error, "读取范围超出数据空间边界");
        }
        if (selection.count == 0) {
            return CompoundRead::failure(ReadState::Empty, "读取范围为空（0 个元素）");
        }
        start = selection.start;
        count = selection.count;
    }
    if (count == 0) {
        return CompoundRead::failure(ReadState::Empty, "读取范围为空（0 个元素）");
    }

    std::vector<size_t> memory_sizes;
    std::vector<size_t> result_sizes;
    memory_sizes.reserve(selected.size());
    result_sizes.reserve(selected.size());
    for (const auto &field : selected) {
        memory_sizes.push_back(field.support.memory_size);
        result_sizes.push_back(field.support.result_size);
    }
    CompoundMemoryLayout layout;
    if (!compute_compound_memory_layout(memory_sizes, result_sizes, count, layout)) {
        return CompoundRead::failure(ReadState::OverBudget, "Compound 读取内存大小计算溢出");
    }
    if (limits.max_elements != 0 && count > limits.max_elements) {
        return CompoundRead::failure(
            ReadState::OverBudget,
            "Compound 读取记录数量 " + std::to_string(count) + " 超过单次上限 " +
                std::to_string(limits.max_elements));
    }
    // Array members also constrain their internal flattened element count
    // (records * values_per_record), not only the external record count.
    for (const auto &field : selected) {
        if (!field.support.is_array || field.support.values_per_record <= 1) continue;
        uint64_t internal_values = 0;
        if (!checked_mul_u64(count, field.support.values_per_record, internal_values)) {
            return CompoundRead::failure(ReadState::OverBudget,
                                         "Compound Array 成员基础元素数量计算溢出");
        }
        if (limits.max_elements != 0 && internal_values > limits.max_elements) {
            return CompoundRead::failure(
                ReadState::OverBudget,
                "Compound Array 成员 '" + field.member->name + "' 基础元素数量 " +
                    std::to_string(internal_values) + "（记录 " + std::to_string(count) +
                    " × 每个 Array " + std::to_string(field.support.values_per_record) +
                    "）超过单次上限 " + std::to_string(limits.max_elements));
        }
    }
    if (limits.max_bytes != 0 && layout.total_bytes > limits.max_bytes) {
        return CompoundRead::failure(
            ReadState::OverBudget,
            "Compound 读取需要 " + std::to_string(layout.total_bytes) +
                " 字节（临时记录缓冲 " + std::to_string(layout.temporary_bytes) +
                " 字节 + 字段结果缓冲 " + std::to_string(layout.final_bytes) +
                " 字节），超过上限 " + std::to_string(limits.max_bytes) + " 字节");
    }
    if (layout.record_size == 0 ||
        layout.record_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
        layout.temporary_bytes > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
        count > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return CompoundRead::failure(ReadState::Error, "Compound 读取大小超出平台索引范围");
    }

    // Compute memory offsets and build a temporary memory Compound type.
    DatatypeHandle mem_type(H5Tcreate(H5T_COMPOUND, static_cast<size_t>(layout.record_size)));
    if (!mem_type) {
        return CompoundRead::failure(ReadState::Error,
                                     read_error_with_detail("无法创建内存 Compound 类型",
                                                            take_hdf5_error()));
    }
    uint64_t offset = 0;
    for (auto &field : selected) {
        field.mem_offset = offset;
        uint64_t next_offset = 0;
        if (!checked_add_u64(offset, static_cast<uint64_t>(field.support.memory_size),
                             next_offset)) {
            return CompoundRead::failure(ReadState::Error, "Compound 内存成员偏移计算溢出");
        }
        offset = next_offset;

        clear_hdf5_errors();
        DatatypeHandle file_member(H5Tget_member_type(type_id,
                                                      static_cast<unsigned>(field.h5_index)));
        if (!file_member) {
            return CompoundRead::failure(ReadState::Error,
                                         read_error_with_detail("无法读取文件成员类型",
                                                                take_hdf5_error()));
        }
        DatatypeHandle owned_mem_member;
        hid_t mem_member = -1;
        const TypeInfo &member_type = *field.member->type;
        if (member_type.type_class == TypeClass::Array) {
            const ArraySupport array_support = analyze_array_type(member_type);
            if (!array_support.readable) {
                return CompoundRead::failure(
                    ReadState::Unsupported,
                    compound_field_reason(field.member->name, array_support.reason));
            }
            std::string type_error;
            if (!build_array_memory_type(file_member.get(), member_type, array_support,
                                         owned_mem_member, type_error)) {
                return CompoundRead::failure(ReadState::Error,
                                             read_error_with_detail("构建内存 Array 成员类型失败",
                                                                    type_error));
            }
            mem_member = owned_mem_member.get();
        } else if (field.support.kind == ValueKind::String) {
            owned_mem_member.reset(H5Tcopy(file_member.get()));
            if (!owned_mem_member) {
                return CompoundRead::failure(ReadState::Error,
                                             read_error_with_detail("无法创建固定字符串内存类型",
                                                                    take_hdf5_error()));
            }
            mem_member = owned_mem_member.get();
        } else if (field.support.kind == ValueKind::Float32) {
            mem_member = H5T_NATIVE_FLOAT;
        } else if (field.support.kind == ValueKind::Float64) {
            mem_member = H5T_NATIVE_DOUBLE;
        } else if (field.support.kind == ValueKind::Int64 ||
                   field.support.kind == ValueKind::UInt64) {
            const TypeInfo *base = member_type.type_class == TypeClass::Enum
                                       ? (member_type.super ? member_type.super.get() : nullptr)
                                       : &member_type;
            if (!base) {
                return CompoundRead::failure(ReadState::Error, "Enum 基础类型无效");
            }
            mem_member = native_integer_type(base->sign, base->size);
            if (mem_member < 0) {
                return CompoundRead::failure(ReadState::Error, "无法确定原生整数内存类型");
            }
        } else {
            return CompoundRead::failure(ReadState::Unsupported, "不支持的 Compound 成员类型");
        }
        clear_hdf5_errors();
        if (H5Tinsert(mem_type.get(), field.member->name.c_str(),
                      static_cast<size_t>(field.mem_offset), mem_member) < 0) {
            return CompoundRead::failure(ReadState::Error,
                                         read_error_with_detail("构建内存 Compound 成员失败",
                                                                take_hdf5_error()));
        }
    }

    DataspaceHandle mem_space;
    DataspaceHandle file_space;
    if (scalar_space) {
        mem_space.reset(H5Screate(H5S_SCALAR));
    } else {
        const hsize_t dims[1] = {static_cast<hsize_t>(count)};
        mem_space.reset(H5Screate_simple(1, dims, nullptr));
    }
    if (!mem_space) {
        return CompoundRead::failure(ReadState::Error,
                                     read_error_with_detail("无法创建内存数据空间",
                                                            take_hdf5_error()));
    }
    if (!is_attribute) {
        clear_hdf5_errors();
        file_space.reset(H5Scopy(space_id));
        if (!file_space) {
            return CompoundRead::failure(ReadState::Error,
                                         read_error_with_detail("无法复制文件数据空间",
                                                                take_hdf5_error()));
        }
        if (!scalar_space) {
            const hsize_t hstart[1] = {static_cast<hsize_t>(start)};
            const hsize_t hcount[1] = {static_cast<hsize_t>(count)};
            clear_hdf5_errors();
            if (H5Sselect_hyperslab(file_space.get(), H5S_SELECT_SET, hstart, nullptr, hcount,
                                    nullptr) < 0) {
                return CompoundRead::failure(ReadState::Error,
                                             read_error_with_detail("选择 Compound 数据范围失败",
                                                                    take_hdf5_error()));
            }
        }
    }

    CompoundRead out;
    out.state = ReadState::Success;
    out.total_records = total_records;
    out.start = start;
    out.count = count;
    out.scalar_space = scalar_space;

    try {
        std::vector<unsigned char> temp(static_cast<size_t>(layout.temporary_bytes), 0);
        clear_hdf5_errors();
        herr_t rc = -1;
        if (is_attribute) {
            rc = H5Aread(object_id, mem_type.get(), temp.data());
        } else {
            rc = H5Dread(object_id, mem_type.get(), mem_space.get(), file_space.get(),
                         H5P_DEFAULT, temp.data());
        }
        if (rc < 0) {
            const std::string detail = take_hdf5_error();
            return CompoundRead::failure(
                ReadState::Error, read_error_with_detail("读取 Compound 数据失败", detail));
        }

        out.fields.reserve(selected.size());
        const size_t n = static_cast<size_t>(count);
        const size_t record_size = static_cast<size_t>(layout.record_size);
        for (const auto &field : selected) {
            CompoundFieldBuffer buffer;
            buffer.name = field.member->name;
            buffer.type = *field.member->type;
            buffer.data.kind = field.support.kind;
            buffer.data.scalar = scalar_space;
            if (!scalar_space) buffer.data.selection_dims = {count};
            const unsigned char *base = temp.data() + static_cast<size_t>(field.mem_offset);

            if (field.support.is_array) {
                uint64_t total_values = 0;
                if (!checked_mul_u64(n, field.support.values_per_record, total_values) ||
                    total_values > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                    return CompoundRead::failure(ReadState::Error,
                                                 "Compound Array 成员元素数量计算溢出");
                }
                const size_t values = static_cast<size_t>(total_values);
                const size_t record_size = static_cast<size_t>(layout.record_size);
                const size_t value_stride = static_cast<size_t>(field.support.memory_element_size);
                const size_t vpr = static_cast<size_t>(field.support.values_per_record);
                if (field.support.kind == ValueKind::String) {
                    const size_t str_size =
                        static_cast<size_t>(field.member->type->super->size);
                    buffer.data.strings.resize(values);
                    for (size_t i = 0; i < values; ++i) {
                        const size_t record = i / vpr;
                        const size_t slot = i % vpr;
                        const unsigned char *src = base + record * record_size +
                                                   slot * value_stride;
                        std::string raw(str_size, '\0');
                        std::memcpy(raw.data(), src, str_size);
                        buffer.data.strings[i] = std::move(raw);
                    }
                } else if (field.support.kind == ValueKind::Int64) {
                    buffer.data.i64.resize(values);
                    for (size_t i = 0; i < values; ++i) {
                        const size_t record = i / vpr;
                        const size_t slot = i % vpr;
                        const unsigned char *src = base + record * record_size +
                                                   slot * value_stride;
                        int64_t value = 0;
                        switch (value_stride) {
                            case 1: { int8_t v = 0; std::memcpy(&v, src, 1); value = v; break; }
                            case 2: { int16_t v = 0; std::memcpy(&v, src, 2); value = v; break; }
                            case 4: { int32_t v = 0; std::memcpy(&v, src, 4); value = v; break; }
                            case 8: std::memcpy(&value, src, 8); break;
                            default:
                                return CompoundRead::failure(ReadState::Error,
                                                               "不支持的 Array 整数内存宽度");
                        }
                        buffer.data.i64[i] = value;
                    }
                } else if (field.support.kind == ValueKind::UInt64) {
                    buffer.data.u64.resize(values);
                    for (size_t i = 0; i < values; ++i) {
                        const size_t record = i / vpr;
                        const size_t slot = i % vpr;
                        const unsigned char *src = base + record * record_size +
                                                   slot * value_stride;
                        uint64_t value = 0;
                        switch (value_stride) {
                            case 1: { uint8_t v = 0; std::memcpy(&v, src, 1); value = v; break; }
                            case 2: { uint16_t v = 0; std::memcpy(&v, src, 2); value = v; break; }
                            case 4: { uint32_t v = 0; std::memcpy(&v, src, 4); value = v; break; }
                            case 8: std::memcpy(&value, src, 8); break;
                            default:
                                return CompoundRead::failure(ReadState::Error,
                                                               "不支持的 Array 整数内存宽度");
                        }
                        buffer.data.u64[i] = value;
                    }
                } else if (field.support.kind == ValueKind::Float32) {
                    buffer.data.f32.resize(values);
                    for (size_t i = 0; i < values; ++i) {
                        const size_t record = i / vpr;
                        const size_t slot = i % vpr;
                        const unsigned char *src = base + record * record_size +
                                                   slot * value_stride;
                        float value = 0.0f;
                        std::memcpy(&value, src, sizeof(float));
                        buffer.data.f32[i] = value;
                    }
                } else if (field.support.kind == ValueKind::Float64) {
                    buffer.data.f64.resize(values);
                    for (size_t i = 0; i < values; ++i) {
                        const size_t record = i / vpr;
                        const size_t slot = i % vpr;
                        const unsigned char *src = base + record * record_size +
                                                   slot * value_stride;
                        double value = 0.0;
                        std::memcpy(&value, src, sizeof(double));
                        buffer.data.f64[i] = value;
                    }
                } else {
                    return CompoundRead::failure(ReadState::Unsupported,
                                                 "不支持的 Compound Array 成员类型");
                }
            } else if (field.support.kind == ValueKind::String) {
                const size_t size = field.member->type->size;
                buffer.data.strings.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    const unsigned char *src = base + i * record_size;
                    std::string raw(size, '\0');
                    std::memcpy(raw.data(), src, size);
                    buffer.data.strings[i] = std::move(raw);
                }
            } else if (field.support.kind == ValueKind::Int64) {
                buffer.data.i64.resize(n);
                const size_t size = field.support.memory_size;
                for (size_t i = 0; i < n; ++i) {
                    const unsigned char *src = base + i * record_size;
                    int64_t value = 0;
                    switch (size) {
                        case 1: { int8_t v = 0; std::memcpy(&v, src, 1); value = v; break; }
                        case 2: { int16_t v = 0; std::memcpy(&v, src, 2); value = v; break; }
                        case 4: { int32_t v = 0; std::memcpy(&v, src, 4); value = v; break; }
                        case 8: { std::memcpy(&value, src, 8); break; }
                        default: return CompoundRead::failure(ReadState::Error,
                                                               "不支持的整数内存宽度");
                    }
                    buffer.data.i64[i] = value;
                }
            } else if (field.support.kind == ValueKind::UInt64) {
                buffer.data.u64.resize(n);
                const size_t size = field.support.memory_size;
                for (size_t i = 0; i < n; ++i) {
                    const unsigned char *src = base + i * record_size;
                    uint64_t value = 0;
                    switch (size) {
                        case 1: { uint8_t v = 0; std::memcpy(&v, src, 1); value = v; break; }
                        case 2: { uint16_t v = 0; std::memcpy(&v, src, 2); value = v; break; }
                        case 4: { uint32_t v = 0; std::memcpy(&v, src, 4); value = v; break; }
                        case 8: { std::memcpy(&value, src, 8); break; }
                        default: return CompoundRead::failure(ReadState::Error,
                                                               "不支持的整数内存宽度");
                    }
                    buffer.data.u64[i] = value;
                }
            } else if (field.support.kind == ValueKind::Float32) {
                buffer.data.f32.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    float value = 0.0f;
                    std::memcpy(&value, base + i * record_size, sizeof(float));
                    buffer.data.f32[i] = value;
                }
            } else if (field.support.kind == ValueKind::Float64) {
                buffer.data.f64.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    double value = 0.0;
                    std::memcpy(&value, base + i * record_size, sizeof(double));
                    buffer.data.f64[i] = value;
                }
            } else {
                return CompoundRead::failure(ReadState::Unsupported,
                                             "不支持的 Compound 成员类型");
            }
            out.fields.push_back(std::move(buffer));
        }
    } catch (const std::bad_alloc &) {
        return CompoundRead::failure(ReadState::Error, "Compound 读取内存分配失败");
    }
    return out;
}

} // namespace

Result<DataRead> File::read_dataset(const std::string &path, const DataSelection &selection,
                                    const ReadLimits &limits) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<DataRead>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(path);
    if (normalized.empty()) {
        return Result<DataRead>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" + path);
    }
    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<DataRead>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<DataRead>::failure(
            "检测到循环引用：访问路径重复经过同一 Group：" + normalized);
    }
    OpenedObject obj = resolved.take();
    if (obj.kind != ObjectKind::Dataset || !obj.dataset) {
        return Result<DataRead>::failure("对象不是 Dataset：" + normalized);
    }

    DatatypeHandle type(H5Dget_type(obj.dataset.get()));
    DataspaceHandle space(H5Dget_space(obj.dataset.get()));
    if (!type || !space) {
        return Result<DataRead>::failure("无法读取 Dataset 类型或数据空间：" + normalized +
                                         detail_suffix(take_hdf5_error()));
    }
    TypeInfo ti = describe_type_id(type.get());
    SpaceInfo sp = describe_space_id(space.get());

    // Access policy checks (external storage / virtual datasets / unknown
    // third-party filters) are evaluated before any raw data is touched.
    PlistHandle dcpl(H5Dget_create_plist(obj.dataset.get()));
    if (dcpl) {
        const H5D_layout_t layout = H5Pget_layout(dcpl.get());
        if (layout == H5D_VIRTUAL) {
            return Result<DataRead>::success(DataRead::failure(
                ReadState::Blocked, "虚拟数据集（Virtual Dataset）默认仅展示元数据"));
        }
        clear_hdf5_errors();
        if (H5Pget_external_count(dcpl.get()) > 0) {
            return Result<DataRead>::success(DataRead::failure(
                ReadState::Blocked, "原始数据存储位于外部文件，默认不读取内容"));
        }
        clear_hdf5_errors();
        const int nfilters = H5Pget_nfilters(dcpl.get());
        for (int i = 0; i < nfilters && i < 64; ++i) {
            unsigned flags = 0;
            size_t cd_nelmts = 64;
            unsigned cd_values[64] = {};
            char filter_name[256] = {};
            unsigned filter_config = 0;
            clear_hdf5_errors();
            const H5Z_filter_t fid =
                H5Pget_filter2(dcpl.get(), static_cast<unsigned>(i), &flags, &cd_nelmts, cd_values,
                               sizeof(filter_name), filter_name, &filter_config);
            if (fid < 0) {
                (void)take_hdf5_error();
                continue;
            }
            if (builtin_filter_name(static_cast<uint32_t>(fid)) == nullptr) {
                return Result<DataRead>::success(DataRead::failure(
                    ReadState::Blocked,
                    "包含第三方或未知过滤器（" + std::to_string(static_cast<int>(fid)) +
                        "），默认仅展示元数据"));
            }
        }
    }

    return Result<DataRead>::success(
        read_values(false, obj.dataset.get(), type.get(), space.get(), ti, sp, selection, limits));
}

Result<DataRead> File::read_attribute(const std::string &object_path,
                                      const std::string &attribute_name,
                                      const ReadLimits &limits) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<DataRead>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(object_path);
    if (normalized.empty()) {
        return Result<DataRead>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" + object_path);
    }
    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<DataRead>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<DataRead>::failure(
            "检测到循环引用：访问路径重复经过同一 Group：" + normalized);
    }
    OpenedObject obj = resolved.take();
    const hid_t loc = obj.object_id();
    if (loc < 0) return Result<DataRead>::failure("对象不可读取：" + normalized);

    clear_hdf5_errors();
    AttributeHandle attr(H5Aopen(loc, attribute_name.c_str(), H5P_DEFAULT));
    if (!attr) {
        return Result<DataRead>::failure("无法打开属性 '" + attribute_name + "'：" + normalized +
                                         detail_suffix(take_hdf5_error()));
    }
    DatatypeHandle type(H5Aget_type(attr.get()));
    DataspaceHandle space(H5Aget_space(attr.get()));
    if (!type || !space) {
        return Result<DataRead>::failure("无法读取属性类型或数据空间：" + attribute_name +
                                         detail_suffix(take_hdf5_error()));
    }
    const TypeInfo ti = describe_type_id(type.get());
    const SpaceInfo sp = describe_space_id(space.get());
    DataSelection selection = full_selection(sp);
    return Result<DataRead>::success(
        read_values(true, attr.get(), type.get(), space.get(), ti, sp, selection, limits));
}

Result<CompoundRead> File::read_compound(const std::string &path,
                                         const CompoundSelection &selection,
                                         const ReadLimits &limits) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<CompoundRead>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(path);
    if (normalized.empty()) {
        return Result<CompoundRead>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" + path);
    }
    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<CompoundRead>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<CompoundRead>::failure(
            "检测到循环引用：访问路径重复经过同一 Group：" + normalized);
    }
    OpenedObject obj = resolved.take();
    if (obj.kind != ObjectKind::Dataset || !obj.dataset) {
        return Result<CompoundRead>::failure("对象不是 Dataset：" + normalized);
    }

    DatatypeHandle type(H5Dget_type(obj.dataset.get()));
    DataspaceHandle space(H5Dget_space(obj.dataset.get()));
    if (!type || !space) {
        return Result<CompoundRead>::failure("无法读取 Dataset 类型或数据空间：" + normalized +
                                             detail_suffix(take_hdf5_error()));
    }
    TypeInfo ti = describe_type_id(type.get());
    SpaceInfo sp = describe_space_id(space.get());
    if (ti.type_class != TypeClass::Compound) {
        return Result<CompoundRead>::success(
            CompoundRead::failure(ReadState::Unsupported, "对象不是 Compound 类型：" + normalized));
    }

    PlistHandle dcpl(H5Dget_create_plist(obj.dataset.get()));
    if (dcpl) {
        const H5D_layout_t layout = H5Pget_layout(dcpl.get());
        if (layout == H5D_VIRTUAL) {
            return Result<CompoundRead>::success(CompoundRead::failure(
                ReadState::Blocked, "虚拟数据集（Virtual Dataset）默认仅展示元数据"));
        }
        clear_hdf5_errors();
        if (H5Pget_external_count(dcpl.get()) > 0) {
            return Result<CompoundRead>::success(CompoundRead::failure(
                ReadState::Blocked, "原始数据存储位于外部文件，默认不读取内容"));
        }
        clear_hdf5_errors();
        const int nfilters = H5Pget_nfilters(dcpl.get());
        for (int i = 0; i < nfilters && i < 64; ++i) {
            unsigned flags = 0;
            size_t cd_nelmts = 64;
            unsigned cd_values[64] = {};
            char filter_name[256] = {};
            unsigned filter_config = 0;
            clear_hdf5_errors();
            const H5Z_filter_t fid =
                H5Pget_filter2(dcpl.get(), static_cast<unsigned>(i), &flags, &cd_nelmts,
                               cd_values, sizeof(filter_name), filter_name, &filter_config);
            if (fid < 0) {
                (void)take_hdf5_error();
                continue;
            }
            if (builtin_filter_name(static_cast<uint32_t>(fid)) == nullptr) {
                return Result<CompoundRead>::success(CompoundRead::failure(
                    ReadState::Blocked,
                    "包含第三方或未知过滤器（" + std::to_string(static_cast<int>(fid)) +
                        "），默认仅展示元数据"));
            }
        }
    }

    return Result<CompoundRead>::success(read_compound_values(
        false, obj.dataset.get(), type.get(), space.get(), ti, sp, selection, limits));
}

Result<CompoundRead> File::read_compound_attribute(const std::string &object_path,
                                                   const std::string &attribute_name,
                                                   const CompoundSelection &selection,
                                                   const ReadLimits &limits) const {
    ensure_hdf5_initialized();
    if (!impl_ || !impl_->file) return Result<CompoundRead>::failure("文件会话无效");
    const std::string normalized = normalize_hdf5_path(object_path);
    if (normalized.empty()) {
        return Result<CompoundRead>::failure("无效的 HDF5 绝对路径（必须以 / 开头）：" +
                                             object_path);
    }
    std::set<std::string> active;
    std::vector<ObjectIdentity> prefixes;
    auto resolved = resolve_absolute(impl_->file.get(), normalized, 0, active, &prefixes);
    if (!resolved.ok()) return Result<CompoundRead>::failure(resolved.error());
    if (has_duplicate_group_identity(impl_->file.get(), prefixes)) {
        return Result<CompoundRead>::failure(
            "检测到循环引用：访问路径重复经过同一 Group：" + normalized);
    }
    OpenedObject obj = resolved.take();
    const hid_t loc = obj.object_id();
    if (loc < 0) return Result<CompoundRead>::failure("对象不可读取：" + normalized);

    clear_hdf5_errors();
    AttributeHandle attr(H5Aopen(loc, attribute_name.c_str(), H5P_DEFAULT));
    if (!attr) {
        return Result<CompoundRead>::failure("无法打开属性 '" + attribute_name + "'：" +
                                             normalized + detail_suffix(take_hdf5_error()));
    }
    DatatypeHandle type(H5Aget_type(attr.get()));
    DataspaceHandle space(H5Aget_space(attr.get()));
    if (!type || !space) {
        return Result<CompoundRead>::failure("无法读取属性类型或数据空间：" + attribute_name +
                                             detail_suffix(take_hdf5_error()));
    }
    const TypeInfo ti = describe_type_id(type.get());
    const SpaceInfo sp = describe_space_id(space.get());
    if (ti.type_class != TypeClass::Compound) {
        return Result<CompoundRead>::success(CompoundRead::failure(
            ReadState::Unsupported, "属性不是 Compound 类型：" + attribute_name));
    }
    return Result<CompoundRead>::success(read_compound_values(
        true, attr.get(), type.get(), space.get(), ti, sp, selection, limits));
}

} // namespace h5b::core
