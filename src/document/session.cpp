#include "document/session.hpp"

#include "core/path.hpp"
#include "platform/path.hpp"
#include "viewer/array_view.hpp"
#include "viewer/compound_view.hpp"
#include "viewer/content.hpp"
#include "viewer/format.hpp"
#include "viewer/heatmap_view.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <limits>

namespace h5b::doc {
namespace {

int next_session_id() {
    static int counter = 0;
    return ++counter;
}

std::string ascii_lower(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        out.push_back(c < 0x80 ? static_cast<char>(std::tolower(c)) : static_cast<char>(c));
    }
    return out;
}

int kind_rank(core::ObjectKind kind) {
    switch (kind) {
        case core::ObjectKind::Group: return 0;
        case core::ObjectKind::Dataset: return 1;
        case core::ObjectKind::NamedDatatype: return 2;
        case core::ObjectKind::Other: return 3;
        case core::ObjectKind::Unresolved: return 4;
    }
    return 5;
}

std::string dataset_cache_key(const std::string &path, const core::DataSelection &selection) {
    std::string key = "D|";
    key += std::to_string(path.size());
    key += ':';
    key += path;
    key += '|';
    for (uint64_t v : selection.start) {
        key += std::to_string(v);
        key += ',';
    }
    key += '|';
    for (uint64_t v : selection.count) {
        key += std::to_string(v);
        key += ',';
    }
    return key;
}

std::string attribute_cache_key(const std::string &path, const std::string &name) {
    std::string key = "A|";
    key += std::to_string(path.size());
    key += ':';
    key += path;
    key += '|';
    key += name;
    return key;
}

std::string compound_cache_key(const char *prefix, const std::string &path,
                               const std::string &attr_name,
                               const core::CompoundSelection &selection,
                               const core::TypeInfo &type) {
    std::string key = prefix;
    key += '|';
    key += std::to_string(path.size());
    key += ':';
    key += path;
    key += '|';
    key += std::to_string(attr_name.size());
    key += ':';
    key += attr_name;
    key += "|s" + std::to_string(selection.start);
    key += "|c" + std::to_string(selection.count);
    key += "|f";
    key += viewer::canonical_compound_fields(selection.fields);
    key += "|t";
    key += viewer::compound_type_signature(type);
    return key;
}

std::string array_cache_key(const char *prefix, const std::string &path,
                            const std::string &attr_name, const core::DataSelection &selection,
                            const core::TypeInfo &type) {
    std::string key = prefix;
    key += '|';
    key += std::to_string(path.size());
    key += ':';
    key += path;
    key += '|';
    key += std::to_string(attr_name.size());
    key += ':';
    key += attr_name;
    key += "|st";
    for (uint64_t v : selection.start) {
        key += std::to_string(v);
        key += ',';
    }
    key += "|co";
    for (uint64_t v : selection.count) {
        key += std::to_string(v);
        key += ',';
    }
    key += "|t";
    key += viewer::type_signature(type);
    return key;
}

std::string compound_attr_view_key(const std::string &object_path, const std::string &attr_name) {
    std::string key;
    key += std::to_string(object_path.size());
    key += ':';
    key += object_path;
    key += '\x1f';
    key += attr_name;
    return key;
}

uint64_t compound_read_bytes(const core::CompoundRead &read) {
    uint64_t bytes = 0;
    for (const auto &field : read.fields) {
        bytes += static_cast<uint64_t>(field.data.approximate_bytes());
        bytes += field.name.size();
    }
    return bytes;
}

std::string preview_cache_key(const std::string &path) { return "P|" + path; }

std::string attribute_preview_key(const std::string &path, const std::string &name) {
    std::string key = "AP|";
    key += std::to_string(path.size());
    key += ':';
    key += path;
    key += '\x1f';
    key += name;
    return key;
}

bool is_variable_length_string(const core::TypeInfo &type, core::ValueKind kind) {
    return kind == core::ValueKind::String && type.variable_length;
}

bool path_in_scope(const std::string &path, const std::string &root, bool subtree) {
    if (path == root) return true;
    if (!subtree) return false;
    if (root == "/") return !path.empty() && path[0] == '/';
    return path.size() > root.size() && path.compare(0, root.size(), root) == 0 &&
           path[root.size()] == '/';
}

std::string limits_signature(const core::ReadLimits &limits) {
    return std::to_string(limits.max_elements) + ":" + std::to_string(limits.max_bytes) + ":" +
           std::to_string(limits.max_vlen_alloc_bytes) + ":" +
           (limits.allow_unbounded_vlen ? "1" : "0");
}

} // namespace

std::vector<const core::ObjectEntry *> filter_and_sort_entries(
    const core::GroupListing &listing, const std::string &filter, GroupSortMode mode) {
    std::vector<const core::ObjectEntry *> result;
    const std::string needle = ascii_lower(filter);
    result.reserve(listing.entries.size());
    for (const auto &entry : listing.entries) {
        if (!needle.empty()) {
            const std::string hay = ascii_lower(entry.name);
            if (hay.find(needle) == std::string::npos) continue;
        }
        result.push_back(&entry);
    }
    switch (mode) {
        case GroupSortMode::KindThenName:
            std::sort(result.begin(), result.end(),
                      [](const core::ObjectEntry *a, const core::ObjectEntry *b) {
                          const int ra = kind_rank(a->kind);
                          const int rb = kind_rank(b->kind);
                          if (ra != rb) return ra < rb;
                          return a->name < b->name;
                      });
            break;
        case GroupSortMode::NameAscending:
            std::sort(result.begin(), result.end(),
                      [](const core::ObjectEntry *a, const core::ObjectEntry *b) {
                          return a->name < b->name;
                      });
            break;
        case GroupSortMode::NameDescending:
            std::sort(result.begin(), result.end(),
                      [](const core::ObjectEntry *a, const core::ObjectEntry *b) {
                          return a->name > b->name;
                      });
            break;
    }
    return result;
}

core::Result<std::unique_ptr<FileSession>> FileSession::open(
    const std::string &path, const viewer::AppSettings &settings) {
    std::string canonical = platform::canonical_file_path(path);
    const std::string open_path = canonical.empty() ? path : canonical;
    auto opened = core::File::open_readonly(open_path);
    if (!opened.ok()) {
        return core::Result<std::unique_ptr<FileSession>>::failure(opened.error());
    }
    std::string display_name;
    {
        std::error_code ec;
        const auto fs_path = platform::path_from_utf8(open_path);
        display_name = platform::path_to_utf8(fs_path.filename());
        if (display_name.empty()) display_name = open_path;
    }
    auto session = std::unique_ptr<FileSession>(
        new FileSession(std::make_unique<core::File>(opened.take()), open_path, display_name,
                        next_session_id(), settings));
    std::string error;
    if (!session->initialize(error)) {
        return core::Result<std::unique_ptr<FileSession>>::failure(error);
    }
    return core::Result<std::unique_ptr<FileSession>>::success(std::move(session));
}

FileSession::FileSession(std::unique_ptr<core::File> file, std::string file_path,
                         std::string display_name, int id, const viewer::AppSettings &settings)
    : id_(id), settings_(viewer::normalize_settings(settings)), file_(std::move(file)),
      file_path_(std::move(file_path)), display_name_(std::move(display_name)) {}

FileSession::~FileSession() = default;

bool FileSession::initialize(std::string &error) {
    Location root;
    root.path = "/";
    root.kind = core::ObjectKind::Group;
    root.name = "/";
    HistoryEntry entry;
    entry.location = root;
    if (!apply_location(root, &entry, error)) return false;
    history_.clear();
    history_.push_back(entry);
    history_index_ = 0;

    ensure_tree_children("/");
    if (auto *node = find_tree_node("/")) {
        node->expanded = true;
    }
    sync_tree_to_location();
    return true;
}

void FileSession::apply_settings(const viewer::AppSettings &settings) {
    settings_ = viewer::normalize_settings(settings);
    // Budget-dependent caches are cleared; raw successful reads are also
    // cleared to keep revalidation deterministic and avoid stale failures.
    read_cache_.clear();
    read_cache_bytes_ = 0;
    read_cache_stamp_ = 0;
    plot_cache_.clear();
    plot_cache_bytes_ = 0;
    plot_cache_stamp_ = 0;
    heatmap_cache_.clear();
    heatmap_cache_bytes_ = 0;
    heatmap_cache_stamp_ = 0;
    preview_cache_.clear();
    attribute_preview_cache_.clear();
    for (auto &item : dataset_views_) {
        if (item.second) item.second->plan_dirty = true;
    }
    if (dataset_view_ && location_.kind == core::ObjectKind::Dataset) {
        revalidate_dataset_view(*dataset_view_, location_.path);
        // Refresh the preview cache entry based on the newly revalidated view.
        if (current_listing_) {
            for (const auto &entry : current_listing_->entries) {
                if (entry.path == location_.path &&
                    entry.kind == core::ObjectKind::Dataset) {
                    put_preview_cache(entry.path,
                                      build_preview_for_entry(entry, true));
                    break;
                }
            }
        }
        evict_dataset_views(location_.path);
    }
}

bool FileSession::can_go_up() const {
    return !(location_.kind == core::ObjectKind::Group && location_.path == "/");
}

void FileSession::put_listing_cache(const std::string &path,
                                    std::shared_ptr<core::GroupListing> listing) {
    listing_cache_[path] = listing;
    listing_lru_.remove(path);
    listing_lru_.push_front(path);
    const uint64_t listing_limit = settings_.resource.listing_cache_entries;
    while (listing_limit != 0 && listing_lru_.size() > listing_limit) {
        auto victim = listing_lru_.end();
        for (auto it = listing_lru_.rbegin(); it != listing_lru_.rend(); ++it) {
            if (*it == location_.path || *it == "/") continue;
            victim = std::prev(it.base());
            break;
        }
        if (victim == listing_lru_.end()) break;
        const std::string victim_path = *victim;
        listing_lru_.erase(victim);
        listing_cache_.erase(victim_path);
    }
}

std::shared_ptr<core::GroupListing> FileSession::find_cached_listing(
    const std::string &path) const {
    const auto it = listing_cache_.find(path);
    return it == listing_cache_.end() ? nullptr : it->second;
}

std::shared_ptr<core::GroupListing> FileSession::load_listing(const std::string &path,
                                                              std::string &error) {
    const std::string normalized = core::normalize_hdf5_path(path);
    if (normalized.empty()) {
        error = "无效的 HDF5 路径：" + path;
        return nullptr;
    }
    if (auto cached = find_cached_listing(normalized)) {
        listing_lru_.remove(normalized);
        listing_lru_.push_front(normalized);
        return cached;
    }
    ++stats_.listing_calls;
    auto result = file_->list_group(normalized);
    if (!result.ok()) {
        error = result.error();
        return nullptr;
    }
    auto listing = std::make_shared<core::GroupListing>(result.take());
    put_listing_cache(normalized, listing);
    return listing;
}

void FileSession::touch_dataset_view_lru(const std::string &path) {
    dataset_view_lru_.remove(path);
    dataset_view_lru_.push_front(path);
}

void FileSession::erase_dataset_view(const std::string &path) {
    dataset_views_.erase(path);
    dataset_view_lru_.remove(path);
}

void FileSession::evict_dataset_views(const std::string &protected_path) {
    const uint64_t view_limit = settings_.resource.view_state_cache_entries;
    while (view_limit != 0 && dataset_views_.size() > view_limit) {
        auto victim = dataset_view_lru_.end();
        for (auto it = dataset_view_lru_.rbegin(); it != dataset_view_lru_.rend(); ++it) {
            if (*it == protected_path || *it == location_.path) continue;
            victim = std::prev(it.base());
            break;
        }
        if (victim == dataset_view_lru_.end()) break;
        const std::string victim_path = *victim;
        dataset_view_lru_.erase(victim);
        dataset_views_.erase(victim_path);
    }
}

void FileSession::revalidate_dataset_view(DatasetViewState &view, const std::string &path) {
    view.plan_dirty = false;
    view.read_attempted = false;
    view.read = core::DataRead{};
    view.compound_read = core::CompoundRead{};
    view.compound_plan = viewer::CompoundPlan{};
    view.array_read = core::DataRead{};
    view.array_plan = viewer::ArrayPlan{};
    view.array_read_attempted = false;
    view.error.clear();
    if (!view.info) {
        view.plan = viewer::ContentPlan{};
        return;
    }
    if (view.info->type.type_class == core::TypeClass::Array) {
        view.plan = viewer::ContentPlan{};
        view.array_plan = viewer::plan_array_dataset(*view.info, view.array, settings_);
        if (view.array_plan.state == core::ReadState::Success &&
            view.array_plan.read_allowed) {
            const ReadCacheEntry &cached =
                read_array_dataset_cached(path, view.array_plan.selection, view.array_plan.limits);
            view.array_read_attempted = true;
            if (cached.result_ok) {
                view.array_read = cached.read;
            } else {
                view.error = cached.error;
            }
        }
        return;
    }
    if (view.info->type.type_class == core::TypeClass::Compound) {
        view.compound_plan =
            viewer::plan_compound_dataset(*view.info, view.compound, settings_);
        if (view.compound_plan.state == core::ReadState::Success &&
            view.compound_plan.read_allowed) {
            core::CompoundSelection selection;
            selection.start = view.compound_plan.start;
            selection.count = view.compound_plan.count;
            selection.fields = view.compound_plan.fields;
            const ReadCacheEntry &cached =
                read_compound_dataset_cached(path, selection, view.compound_plan.limits);
            view.read_attempted = true;
            if (cached.result_ok) {
                view.compound_read = cached.compound;
            } else {
                view.error = cached.error;
            }
        }
        return;
    }
    if (view.view_mode == viewer::DatasetViewMode::Heatmap &&
        viewer::supports_heatmap_view(*view.info)) {
        view.plan = viewer::plan_heatmap_window(*view.info, view.range, settings_);
        return;
    }
    if (view.range.kind != viewer::RangeViewKind::None) {
        view.plan = viewer::plan_dataset_range(*view.info, view.range, settings_);
    } else {
        view.plan = viewer::plan_dataset_content(*view.info, settings_);
    }
    if (view.plan.pre_state == core::ReadState::Success && view.plan.read_allowed) {
        const ReadCacheEntry &cached =
            read_dataset_cached(path, view.plan.selection, view.plan.limits);
        view.read_attempted = true;
        if (cached.result_ok) {
            view.read = cached.read;
        } else {
            view.error = cached.error;
        }
    }
}

std::shared_ptr<DatasetViewState> FileSession::prepare_dataset_view(
    const std::shared_ptr<core::DatasetInfo> &info, const std::string &path) {
    if (info) {
        const auto cached = dataset_views_.find(path);
        if (cached != dataset_views_.end()) {
            if (cached->second && cached->second->plan_dirty) {
                revalidate_dataset_view(*cached->second, path);
            }
            touch_dataset_view_lru(path);
            return cached->second;
        }
    }
    auto view = std::make_shared<DatasetViewState>();
    view->info = info;
    if (!info) return view;
    view->range = viewer::default_range_state(*info, settings_);
    view->plot_state = viewer::default_plot_state(*info);
    view->heatmap = viewer::default_heatmap_state();
    if (info->type.type_class == core::TypeClass::Compound) {
        view->compound = viewer::default_compound_view_state(info->type, settings_);
    }
    if (info->type.type_class == core::TypeClass::Array) {
        view->array = viewer::default_array_view_state(settings_);
    }
    view->plan_dirty = true;
    revalidate_dataset_view(*view, path);
    // Once the main view has read a scalar / text / small fully selected
    // value, refresh the cached preview so the preview panel and Group list
    // reflect the actual main-view result. Range views keep their compact
    // 8-element preview instead of joining a whole page/window.
    if (info->type.type_class != core::TypeClass::Compound &&
        info->type.type_class != core::TypeClass::Array &&
        view->plan.pre_state == core::ReadState::Success && view->plan.read_allowed &&
        view->plan.range_kind == viewer::RangeViewKind::None &&
        (view->plan.presentation == viewer::ContentPresentation::Scalar ||
         view->plan.presentation == viewer::ContentPresentation::Text ||
         (!view->plan.selection_is_partial &&
          !viewer::budget_exceeded(view->plan.expected_elements,
                                   settings_.resource.list_elements)))) {
        viewer::ObjectPreview refreshed;
        if (!view->error.empty()) {
            refreshed = viewer::make_state_preview(viewer::PreviewKind::Error, "读取失败",
                                                   view->error, true);
        } else if (view->read.state != core::ReadState::Success) {
            refreshed = viewer::make_state_preview(view->read.state, view->read.message);
        } else {
            refreshed = viewer::make_value_preview(info->type, info->space, view->read,
                                                   settings_);
        }
        put_preview_cache(path, refreshed);
    }
    dataset_views_[path] = view;
    touch_dataset_view_lru(path);
    evict_dataset_views(path);
    return view;
}

bool FileSession::apply_location(const Location &loc, const HistoryEntry *entry,
                                 std::string &error) {
    std::shared_ptr<core::GroupListing> new_listing;
    core::ObjectDescription new_description;
    std::shared_ptr<DatasetViewState> new_view;

    if (loc.kind == core::ObjectKind::Group) {
        new_listing = load_listing(loc.path, error);
        if (!new_listing) return false;
        new_description.path = loc.path;
        new_description.kind = core::ObjectKind::Group;
        new_description.identity = new_listing->identity;
        new_description.num_attrs = new_listing->num_attrs;
    } else if (loc.kind == core::ObjectKind::Dataset ||
               loc.kind == core::ObjectKind::NamedDatatype) {
        auto desc_result = file_->describe(loc.path);
        if (!desc_result.ok()) {
            error = desc_result.error();
            return false;
        }
        new_description = desc_result.take();
        if (loc.kind == core::ObjectKind::Dataset) {
            if (!new_description.dataset) {
                error = "缺少 Dataset 元数据：" + loc.path;
                return false;
            }
            new_view = prepare_dataset_view(new_description.dataset, loc.path);
        }
    } else {
        error = "无法访问该对象类别：" + loc.path;
        return false;
    }

    location_ = loc;
    selection_path_ = entry ? entry->selection_path : std::string();
    filter_ = entry ? entry->filter : std::string();
    current_listing_ = new_listing;
    current_description_ = new_description;
    dataset_view_ = new_view;

    if (location_.kind == core::ObjectKind::Group && !selection_path_.empty()) {
        bool found = false;
        for (const auto &child : current_listing_->entries) {
            if (child.path == selection_path_) {
                found = true;
                break;
            }
        }
        if (!found) selection_path_.clear();
    }
    return true;
}

bool FileSession::commit_new_location(const Location &location, std::string &error) {
    if (location.path == location_.path && location.kind == location_.kind) {
        return true;
    }
    HistoryEntry current = history_[history_index_];
    current.selection_path = selection_path_;
    current.filter = filter_;
    history_[history_index_] = current;

    HistoryEntry fresh;
    fresh.location = location;
    if (!apply_location(location, &fresh, error)) return false;
    history_.resize(history_index_ + 1);
    history_.push_back(fresh);
    history_index_ = history_.size() - 1;
    sync_tree_to_location();
    return true;
}

bool FileSession::navigate_to_path(const std::string &raw_path, std::string &error) {
    error.clear();
    if (!core::is_hdf5_absolute_path(raw_path)) {
        error = "请输入以 / 开头的 HDF5 绝对路径（例如 /metadata/rate）";
        return false;
    }
    const std::string normalized = core::normalize_hdf5_path(raw_path);
    if (normalized.empty()) {
        error = "无效的 HDF5 绝对路径：" + raw_path;
        return false;
    }
    if (normalized == location_.path) {
        return true;
    }

    auto described = file_->describe(normalized);
    if (!described.ok()) {
        error = described.error();
        return false;
    }
    const auto &desc = described.value();
    Location target;
    target.path = normalized;
    target.kind = desc.kind;
    target.name = normalized == "/" ? "/" : core::hdf5_basename(normalized);

    if (desc.kind == core::ObjectKind::Group) {
        std::string listing_error;
        if (!load_listing(normalized, listing_error)) {
            error = listing_error;
            return false;
        }
    } else if (desc.kind != core::ObjectKind::Dataset &&
               desc.kind != core::ObjectKind::NamedDatatype) {
        error = "无法访问该对象类别：" + normalized;
        return false;
    }
    return commit_new_location(target, error);
}

bool FileSession::go_back(std::string &error) {
    error.clear();
    if (!can_go_back()) return false;
    const size_t target_index = history_index_ - 1;
    // Current selection/filter are kept up-to-date in history_[history_index_].
    const HistoryEntry entry = history_[target_index];
    if (!apply_location(entry.location, &entry, error)) return false;
    history_index_ = target_index;
    sync_tree_to_location();
    return true;
}

bool FileSession::go_forward(std::string &error) {
    error.clear();
    if (!can_go_forward()) return false;
    const size_t target_index = history_index_ + 1;
    const HistoryEntry entry = history_[target_index];
    if (!apply_location(entry.location, &entry, error)) return false;
    history_index_ = target_index;
    sync_tree_to_location();
    return true;
}

bool FileSession::go_up(std::string &error) {
    error.clear();
    if (!can_go_up()) return false;
    const std::string parent = core::hdf5_parent_path(location_.path);
    const std::string target = parent.empty() ? "/" : parent;
    return navigate_to_path(target, error);
}

void FileSession::invalidate_attribute_caches(const std::string &object_path) {
    attribute_states_.erase(object_path);
    const std::string view_prefix =
        std::to_string(object_path.size()) + ":" + object_path + std::string(1, '\x1f');
    for (auto it = compound_attr_views_.begin(); it != compound_attr_views_.end();) {
        if (it->first.compare(0, view_prefix.size(), view_prefix) == 0)
            it = compound_attr_views_.erase(it);
        else
            ++it;
    }
    for (auto it = array_attr_views_.begin(); it != array_attr_views_.end();) {
        if (it->first.compare(0, view_prefix.size(), view_prefix) == 0)
            it = array_attr_views_.erase(it);
        else
            ++it;
    }
    for (auto it = attribute_preview_cache_.begin(); it != attribute_preview_cache_.end();) {
        if (it->second.path == object_path)
            it = attribute_preview_cache_.erase(it);
        else
            ++it;
    }
    for (auto it = read_cache_.begin(); it != read_cache_.end();) {
        if (it->second.is_attribute && it->second.object_path == object_path) {
            read_cache_bytes_ = read_cache_bytes_ >= it->second.bytes
                                    ? read_cache_bytes_ - it->second.bytes
                                    : 0;
            it = read_cache_.erase(it);
        } else {
            ++it;
        }
    }
}

void FileSession::invalidate_object_caches(const std::string &path) {
    for (auto it = preview_cache_.begin(); it != preview_cache_.end();) {
        if (it->second.path == path)
            it = preview_cache_.erase(it);
        else
            ++it;
    }
    for (auto it = read_cache_.begin(); it != read_cache_.end();) {
        if (it->second.object_path == path) {
            read_cache_bytes_ = read_cache_bytes_ >= it->second.bytes
                                    ? read_cache_bytes_ - it->second.bytes
                                    : 0;
            it = read_cache_.erase(it);
        } else {
            ++it;
        }
    }
    erase_dataset_view(path);
    invalidate_plot_caches_for_path(path);
    invalidate_heatmap_caches_for_path(path);
    invalidate_attribute_caches(path);
}

void FileSession::invalidate_group_refresh(const std::string &root) {
    // Listings and tree nodes in the refreshed subtree only.
    for (auto it = listing_cache_.begin(); it != listing_cache_.end();) {
        if (path_in_scope(it->first, root, true))
            it = listing_cache_.erase(it);
        else
            ++it;
    }
    for (auto it = listing_lru_.begin(); it != listing_lru_.end();) {
        if (path_in_scope(*it, root, true))
            it = listing_lru_.erase(it);
        else
            ++it;
    }
    for (auto &item : tree_nodes_) {
        if (!path_in_scope(item.first, root, true)) continue;
        item.second.loaded = false;
        item.second.listing.reset();
        item.second.error.clear();
        if (item.first != root) item.second.expanded = false;
    }
    // Previews, reads, views and attribute caches in the subtree.
    for (auto it = preview_cache_.begin(); it != preview_cache_.end();) {
        if (path_in_scope(it->second.path, root, true))
            it = preview_cache_.erase(it);
        else
            ++it;
    }
    for (auto it = read_cache_.begin(); it != read_cache_.end();) {
        if (path_in_scope(it->second.object_path, root, true)) {
            read_cache_bytes_ = read_cache_bytes_ >= it->second.bytes
                                    ? read_cache_bytes_ - it->second.bytes
                                    : 0;
            it = read_cache_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = dataset_views_.begin(); it != dataset_views_.end();) {
        if (path_in_scope(it->first, root, true))
            it = dataset_views_.erase(it);
        else
            ++it;
    }
    for (auto it = dataset_view_lru_.begin(); it != dataset_view_lru_.end();) {
        if (path_in_scope(*it, root, true))
            it = dataset_view_lru_.erase(it);
        else
            ++it;
    }
    for (auto it = attribute_states_.begin(); it != attribute_states_.end();) {
        if (path_in_scope(it->first, root, true))
            it = attribute_states_.erase(it);
        else
            ++it;
    }
    for (auto it = compound_attr_views_.begin(); it != compound_attr_views_.end();) {
        const size_t colon = it->first.find(':');
        bool erase = false;
        if (colon != std::string::npos) {
            size_t len = 0;
            try {
                len = static_cast<size_t>(std::stoull(it->first.substr(0, colon)));
            } catch (...) {
                len = 0;
            }
            if (colon + 1 + len <= it->first.size()) {
                const std::string path = it->first.substr(colon + 1, len);
                erase = path_in_scope(path, root, true);
            }
        }
        if (erase)
            it = compound_attr_views_.erase(it);
        else
            ++it;
    }
    for (auto it = array_attr_views_.begin(); it != array_attr_views_.end();) {
        const size_t colon = it->first.find(':');
        bool erase = false;
        if (colon != std::string::npos) {
            size_t len = 0;
            try {
                len = static_cast<size_t>(std::stoull(it->first.substr(0, colon)));
            } catch (...) {
                len = 0;
            }
            if (colon + 1 + len <= it->first.size()) {
                const std::string path = it->first.substr(colon + 1, len);
                erase = path_in_scope(path, root, true);
            }
        }
        if (erase)
            it = array_attr_views_.erase(it);
        else
            ++it;
    }
    for (auto it = attribute_preview_cache_.begin(); it != attribute_preview_cache_.end();) {
        if (path_in_scope(it->second.path, root, true))
            it = attribute_preview_cache_.erase(it);
        else
            ++it;
    }
    for (auto it = plot_cache_.begin(); it != plot_cache_.end();) {
        if (path_in_scope(it->second.object_path, root, true)) {
            plot_cache_bytes_ = plot_cache_bytes_ >= it->second.bytes
                                    ? plot_cache_bytes_ - it->second.bytes
                                    : 0;
            it = plot_cache_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = heatmap_cache_.begin(); it != heatmap_cache_.end();) {
        if (path_in_scope(it->second.object_path, root, true)) {
            heatmap_cache_bytes_ = heatmap_cache_bytes_ >= it->second.bytes
                                       ? heatmap_cache_bytes_ - it->second.bytes
                                       : 0;
            it = heatmap_cache_.erase(it);
        } else {
            ++it;
        }
    }
}

bool FileSession::reload_parent_listing_after_object_refresh(const std::string &object_path,
                                                             std::string &error) {
    error.clear();
    const std::string parent = core::hdf5_parent_path(object_path);
    if (parent.empty()) return true;
    listing_cache_.erase(parent);
    listing_lru_.remove(parent);
    std::string load_error;
    auto fresh = load_listing(parent, load_error);
    if (!fresh) {
        error = load_error;
        return false;
    }
    auto node = tree_nodes_.find(parent);
    if (node != tree_nodes_.end()) {
        node->second.listing = fresh;
        node->second.loaded = true;
        node->second.error.clear();
    }
    preview_cache_.erase(preview_cache_key(parent));
    return true;
}

bool FileSession::refresh_location(std::string &error) {
    error.clear();
    HistoryEntry entry;
    entry.location = location_;
    entry.selection_path = selection_path_;
    entry.filter = filter_;

    if (location_.kind == core::ObjectKind::Group) {
        // Refresh the current Group subtree: group listing, previews, reads,
        // attribute caches and loaded tree nodes under it. Caches of unrelated
        // branches remain intact.
        invalidate_group_refresh(location_.path);
        if (!apply_location(location_, &entry, error)) return false;
        TreeNodeState &node = tree_nodes_[location_.path];
        node.listing = current_listing_;
        node.loaded = current_listing_ != nullptr;
        node.error.clear();
        sync_tree_to_location();
        return true;
    }
    if (location_.kind == core::ObjectKind::Dataset ||
        location_.kind == core::ObjectKind::NamedDatatype) {
        const std::string path = location_.path;
        invalidate_object_caches(path);
        if (!apply_location(location_, &entry, error)) return false;
        std::string parent_error;
        if (!reload_parent_listing_after_object_refresh(path, parent_error)) {
            error = parent_error;
            return false;
        }
        sync_tree_to_location();
        return true;
    }
    error = "无法刷新该对象类型：" + location_.path;
    return false;
}

bool FileSession::refresh_attributes(const std::string &object_path, std::string &error) {
    error.clear();
    const std::string normalized = core::normalize_hdf5_path(object_path);
    if (normalized.empty()) {
        error = "无效的 HDF5 路径：" + object_path;
        return false;
    }
    invalidate_attribute_caches(normalized);
    const AttributeState &state = ensure_attributes(normalized);
    if (state.failed) {
        error = state.error;
        return false;
    }
    return true;
}

bool FileSession::set_dataset_range(const viewer::RangeViewState &requested,
                                    std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法更新读取范围。";
        return false;
    }
    DatasetViewState &view = *dataset_view_;
    if (view.info->type.type_class == core::TypeClass::Array) {
        error = "Array 数组数据集使用独立 Array Viewer，不支持普通数值范围读取。";
        return false;
    }
    const bool heatmap_mode = view.view_mode == viewer::DatasetViewMode::Heatmap &&
                              viewer::supports_heatmap_view(*view.info);
    viewer::ContentPlan plan = heatmap_mode
                                   ? viewer::plan_heatmap_window(*view.info, requested, settings_)
                                   : viewer::plan_dataset_range(*view.info, requested, settings_);
    view.range = requested;
    view.plan = std::move(plan);
    view.read_attempted = false;
    view.read = core::DataRead{};
    view.error.clear();
    if (view.plan.pre_state != core::ReadState::Success) {
        error = view.plan.note;
        return false;
    }
    if (!heatmap_mode && view.plan.read_allowed) {
        const ReadCacheEntry &cached =
            read_dataset_cached(location_.path, view.plan.selection, view.plan.limits);
        view.read_attempted = true;
        if (cached.result_ok) {
            view.read = cached.read;
        } else {
            view.error = cached.error;
        }
    }
    if (!view.error.empty()) {
        error = view.error;
        return false;
    }
    if (view.read_attempted && view.read.state != core::ReadState::Success) {
        error = view.read.message.empty() ? "读取失败" : view.read.message;
        return false;
    }
    return true;
}

bool FileSession::set_compound_view_state(const viewer::CompoundViewState &requested,
                                          std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法更新 Compound 视图状态。";
        return false;
    }
    DatasetViewState &view = *dataset_view_;
    if (view.info->type.type_class != core::TypeClass::Compound) {
        error = "当前 Dataset 不是 Compound 类型。";
        return false;
    }
    std::string validation;
    if (!viewer::validate_compound_fields(view.info->type, requested.fields, validation)) {
        error = validation;
        return false;
    }
    view.compound = requested;
    revalidate_dataset_view(view, location_.path);
    if (!view.error.empty()) {
        error = view.error;
        return false;
    }
    if (view.compound_plan.state != core::ReadState::Success) {
        error = view.compound_plan.note;
        return false;
    }
    if (view.read_attempted && view.compound_read.state != core::ReadState::Success) {
        error = view.compound_read.message.empty() ? "Compound 读取失败"
                                                   : view.compound_read.message;
        return false;
    }
    return true;
}

const viewer::CompoundViewState &FileSession::compound_attribute_view(
    const std::string &object_path, const core::AttributeInfo &attr) {
    const std::string key = compound_attr_view_key(object_path, attr.name);
    auto it = compound_attr_views_.find(key);
    if (it == compound_attr_views_.end()) {
        viewer::CompoundViewState state =
            viewer::default_compound_view_state(attr.type, settings_);
        it = compound_attr_views_.emplace(key, std::move(state)).first;
    }
    return it->second;
}

bool FileSession::set_compound_attribute_view_state(const std::string &object_path,
                                                    const core::AttributeInfo &attr,
                                                    const viewer::CompoundViewState &requested,
                                                    std::string &error) {
    error.clear();
    std::string validation;
    if (!viewer::validate_compound_fields(attr.type, requested.fields, validation)) {
        error = validation;
        return false;
    }
    compound_attr_views_[compound_attr_view_key(object_path, attr.name)] = requested;
    return true;
}

bool FileSession::set_array_view_state(const viewer::ArrayViewState &requested,
                                       std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法更新 Array 视图状态。";
        return false;
    }
    DatasetViewState &view = *dataset_view_;
    if (view.info->type.type_class != core::TypeClass::Array) {
        error = "当前 Dataset 不是 Array 类型。";
        return false;
    }
    view.array = requested;
    revalidate_dataset_view(view, location_.path);
    if (!view.error.empty()) {
        error = view.error;
        return false;
    }
    if (view.array_plan.state != core::ReadState::Success) {
        error = view.array_plan.note;
        return false;
    }
    if (view.array_read_attempted && view.array_read.state != core::ReadState::Success) {
        error = view.array_read.message.empty() ? "Array 读取失败" : view.array_read.message;
        return false;
    }
    return true;
}

const viewer::ArrayAttributeViewState &FileSession::array_attribute_view(
    const std::string &object_path, const core::AttributeInfo &attr) {
    const std::string key = compound_attr_view_key(object_path, attr.name);
    auto it = array_attr_views_.find(key);
    if (it == array_attr_views_.end()) {
        it = array_attr_views_.emplace(key, viewer::ArrayAttributeViewState{}).first;
    }
    return it->second;
}

bool FileSession::set_array_attribute_view_state(
    const std::string &object_path, const core::AttributeInfo &attr,
    const viewer::ArrayAttributeViewState &requested, std::string &error) {
    error.clear();
    if (attr.type.type_class != core::TypeClass::Array) {
        error = "该属性不是 Array 类型。";
        return false;
    }
    array_attr_views_[compound_attr_view_key(object_path, attr.name)] = requested;
    return true;
}

bool FileSession::set_dataset_view_mode(viewer::DatasetViewMode mode, std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法切换表格/曲线视图。";
        return false;
    }
    if (dataset_view_->info->type.type_class == core::TypeClass::Compound &&
        mode != viewer::DatasetViewMode::Table) {
        error = "Compound 复合数据不支持曲线和热图视图（请使用独立 Compound 记录表格）。";
        return false;
    }
    if (dataset_view_->info->type.type_class == core::TypeClass::Array &&
        mode != viewer::DatasetViewMode::Table) {
        error = "Array 数组数据不支持曲线和热图视图（请使用独立 Array Viewer）。";
        return false;
    }
    if (mode == viewer::DatasetViewMode::Curve &&
        !viewer::supports_plot_view(*dataset_view_->info)) {
        error = "当前 Dataset 不支持曲线视图（仅标准数值 Dataset 支持）。";
        return false;
    }
    if (mode == viewer::DatasetViewMode::Heatmap &&
        !viewer::supports_heatmap_view(*dataset_view_->info)) {
        error = "当前 Dataset 不支持热图视图（仅 Rank >= 2 的标准数值 Dataset 支持）。";
        return false;
    }
    dataset_view_->view_mode = mode;
    if (mode == viewer::DatasetViewMode::Table ||
        mode == viewer::DatasetViewMode::Heatmap) {
        revalidate_dataset_view(*dataset_view_, location_.path);
    }
    return true;
}

bool FileSession::set_plot_view_state(const viewer::PlotViewState &requested,
                                      std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法设置曲线范围或绘图选项。";
        return false;
    }
    DatasetViewState &view = *dataset_view_;
    view.plot_state = requested;
    const viewer::PlotPlan plan = viewer::plan_plot_data(*view.info, requested, settings_);
    if (plan.state != core::ReadState::Success) {
        error = plan.message.empty() ? "曲线请求无效。" : plan.message;
        return false;
    }
    return true;
}

const viewer::PlotData *FileSession::ensure_plot_data(std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法准备曲线数据。";
        return nullptr;
    }
    const DatasetViewState &view = *dataset_view_;
    const std::string key =
        "PL|" + std::to_string(location_.path.size()) + ':' + location_.path + '|' +
        viewer::plot_state_signature(view.plot_state) + '|' +
        viewer::settings_signature(settings_);
    if (auto hit = plot_cache_.find(key); hit != plot_cache_.end()) {
        ++stats_.plot_cache_hits;
        hit->second.stamp = ++plot_cache_stamp_;
        const viewer::PlotData &data = hit->second.data;
        if (data.state != core::ReadState::Success) {
            error = data.message.empty() ? "无法准备绘图数据。" : data.message;
        }
        return &data;
    }

    const viewer::PlotPlan plan =
        viewer::plan_plot_data(*view.info, view.plot_state, settings_);
    ++stats_.plot_builds;
    viewer::PlotData data;
    if (plan.state != core::ReadState::Success) {
        data.state = plan.state;
        data.message = plan.message;
        data.minmax = plan.minmax;
        data.kind = plan.kind;
        data.source_start = plan.source_start;
        data.source_count = plan.source_count;
        data.range_full = plan.range_full;
        data.plot_budget = plan.plot_budget;
    } else {
        data = compute_plot_data(location_.path, *view.info, view.plot_state, plan);
    }
    const PlotCacheEntry &stored = store_plot_cache(key, location_.path, std::move(data));
    const viewer::PlotData &result = stored.data;
    if (result.state != core::ReadState::Success) {
        error = result.message.empty() ? "无法准备绘图数据。" : result.message;
    }
    return &result;
}

viewer::PlotData FileSession::compute_plot_data(const std::string &path,
                                                const core::DatasetInfo &info,
                                                const viewer::PlotViewState &state,
                                                const viewer::PlotPlan &plan) {
    (void)info;
    (void)state;
    using Clock = std::chrono::steady_clock;
    auto elapsed_ms = [](Clock::time_point a, Clock::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    const auto total_start = Clock::now();

    viewer::PlotData data_base;
    data_base.minmax = plan.minmax;
    data_base.kind = plan.kind;
    data_base.rank = plan.rank;
    data_base.x_axis = plan.x_axis;
    data_base.series_axis = plan.series_axis;
    data_base.shape = plan.shape;
    data_base.fixed = plan.fixed;
    data_base.source_start = plan.source_start;
    data_base.source_count = plan.source_count;
    data_base.range_full = plan.range_full;
    data_base.series_total = plan.series_total;
    data_base.series_start = plan.series_start;
    data_base.series_count = plan.series_count;
    data_base.plot_budget = plan.plot_budget;

    core::ReadLimits limits;
    const auto &res = settings_.resource;
    limits.max_elements = res.max_read_elements;
    limits.max_bytes = res.max_read_bytes;
    limits.max_vlen_alloc_bytes = res.max_vlen_alloc_bytes;
    limits.allow_vlen = false;
    limits.allow_unbounded_vlen = false;

    viewer::PlotDataBuilder builder(plan, plan.kind);
    uint64_t read_chunks = 0;
    uint64_t read_executions = 0;
    double read_ms = 0.0;
    double process_ms = 0.0;
    uint64_t offset = 0;
    while (offset < plan.source_count) {
        const uint64_t remaining = plan.source_count - offset;
        const uint64_t chunk = plan.chunk_elements == 0
                                   ? remaining
                                   : std::min(plan.chunk_elements, remaining);
        core::DataSelection selection;
        if (plan.rank == 1) {
            selection.start = {plan.source_start + offset};
            selection.count = {chunk};
        } else {
            selection.start.assign(static_cast<size_t>(plan.rank), 0);
            selection.count.assign(static_cast<size_t>(plan.rank), 1);
            for (int i = 0; i < plan.rank; ++i) {
                const size_t k = static_cast<size_t>(i);
                if (i == plan.x_axis) {
                    selection.start[k] = plan.source_start + offset;
                    selection.count[k] = chunk;
                } else if (i == plan.series_axis) {
                    selection.start[k] = plan.series_start;
                    selection.count[k] = plan.series_count;
                } else {
                    selection.start[k] = plan.fixed[k];
                    selection.count[k] = 1;
                }
            }
        }
        const uint64_t exec_before = stats_.dataset_read_executions;
        const auto read_start = Clock::now();
        const ReadCacheEntry &cached = read_dataset_cached(path, selection, limits);
        const auto read_end = Clock::now();
        read_ms += elapsed_ms(read_start, read_end);
        ++read_chunks;
        read_executions += stats_.dataset_read_executions - exec_before;

        viewer::PlotData failed = data_base;
        failed.read_chunks = read_chunks;
        failed.read_executions = read_executions;
        failed.read_ms = read_ms;
        failed.process_ms = process_ms;
        failed.total_ms = elapsed_ms(total_start, Clock::now());
        if (!cached.result_ok) {
            failed.state = core::ReadState::Error;
            failed.message = cached.error.empty() ? "读取曲线数据失败。" : cached.error;
            return failed;
        }
        if (cached.read.state != core::ReadState::Success) {
            failed.state = cached.read.state;
            failed.message = cached.read.message.empty() ? "读取曲线数据失败。"
                                                         : cached.read.message;
            return failed;
        }
        const auto process_start = Clock::now();
        std::string feed_error;
        if (!builder.feed_chunk(cached.read.data, chunk, feed_error)) {
            failed.state = core::ReadState::Error;
            failed.message = feed_error.empty() ? "处理曲线数据块失败。" : feed_error;
            return failed;
        }
        const auto process_end = Clock::now();
        process_ms += elapsed_ms(process_start, process_end);
        offset += chunk;
    }

    viewer::PlotData built = builder.finish();
    built.read_chunks = read_chunks;
    built.read_executions = read_executions;
    built.read_ms = read_ms;
    built.process_ms = process_ms;
    built.total_ms = elapsed_ms(total_start, Clock::now());
    return built;
}

bool FileSession::set_heatmap_view_state(const viewer::HeatmapViewState &requested,
                                         std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法设置热图选项。";
        return false;
    }
    if (!viewer::is_valid_heatmap_colormap(requested.colormap)) {
        error = "不支持的热图色标编号。";
        return false;
    }
    if (!requested.auto_color_range) {
        if (!std::isfinite(requested.color_min) || !std::isfinite(requested.color_max)) {
            error = "手动颜色范围必须为有限数值。";
            return false;
        }
        if (requested.color_min >= requested.color_max) {
            error = "手动颜色范围最小值必须小于最大值。";
            return false;
        }
    }
    dataset_view_->heatmap = requested;
    return true;
}

const viewer::HeatmapData *FileSession::ensure_heatmap_data(std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Dataset || !dataset_view_ || !dataset_view_->info) {
        error = "当前未打开 Dataset，无法准备热图数据。";
        return nullptr;
    }
    const DatasetViewState &view = *dataset_view_;
    const std::string key =
        "HM|" + std::to_string(location_.path.size()) + ':' + location_.path + '|' +
        viewer::heatmap_range_signature(view.range) + '|' +
        viewer::settings_signature(settings_);
    if (auto hit = heatmap_cache_.find(key); hit != heatmap_cache_.end()) {
        ++stats_.heatmap_cache_hits;
        hit->second.stamp = ++heatmap_cache_stamp_;
        const viewer::HeatmapData &data = hit->second.data;
        if (data.state != core::ReadState::Success) {
            error = data.message.empty() ? "无法准备热图数据。" : data.message;
        }
        return &data;
    }
    const viewer::HeatmapPlan plan =
        viewer::plan_heatmap_data(*view.info, view.range, settings_);
    ++stats_.heatmap_builds;
    viewer::HeatmapData data;
    if (plan.state != core::ReadState::Success) {
        data.state = plan.state;
        data.message = plan.message;
        data.kind = plan.kind;
        data.rank = plan.rank;
        data.x_axis = plan.x_axis;
        data.y_axis = plan.y_axis;
        data.shape = plan.shape;
        data.fixed = plan.fixed;
        data.row_start = plan.row_start;
        data.row_count = plan.row_count;
        data.total_rows = plan.total_rows;
        data.col_start = plan.col_start;
        data.col_count = plan.col_count;
        data.total_cols = plan.total_cols;
        data.display_rows = plan.display_rows;
        data.display_cols = plan.display_cols;
        data.source_cells = plan.source_cells;
    } else {
        try {
            data = compute_heatmap_data(location_.path, *view.info, view.range, plan);
        } catch (const std::bad_alloc &) {
            data.state = core::ReadState::Error;
            data.message = "热图数据准备内存分配失败。";
        }
    }
    const HeatmapCacheEntry &stored =
        store_heatmap_cache(key, location_.path, std::move(data));
    const viewer::HeatmapData &result = stored.data;
    if (result.state != core::ReadState::Success) {
        error = result.message.empty() ? "无法准备热图数据。" : result.message;
    }
    return &result;
}

viewer::HeatmapData FileSession::compute_heatmap_data(const std::string &path,
                                                      const core::DatasetInfo &info,
                                                      const viewer::RangeViewState &range,
                                                      const viewer::HeatmapPlan &plan) {
    (void)info;
    (void)range;
    using Clock = std::chrono::steady_clock;
    auto elapsed_ms = [](Clock::time_point a, Clock::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    const auto total_start = Clock::now();
    viewer::HeatmapData base;
    base.kind = plan.kind;
    base.rank = plan.rank;
    base.x_axis = plan.x_axis;
    base.y_axis = plan.y_axis;
    base.shape = plan.shape;
    base.fixed = plan.fixed;
    base.row_start = plan.row_start;
    base.row_count = plan.row_count;
    base.total_rows = plan.total_rows;
    base.col_start = plan.col_start;
    base.col_count = plan.col_count;
    base.total_cols = plan.total_cols;
    base.display_rows = plan.display_rows;
    base.display_cols = plan.display_cols;
    base.source_cells = plan.source_cells;

    core::ReadLimits limits;
    const auto &res = settings_.resource;
    limits.max_elements = res.max_read_elements;
    limits.max_bytes = res.max_read_bytes;
    limits.max_vlen_alloc_bytes = res.max_vlen_alloc_bytes;
    limits.allow_vlen = false;
    limits.allow_unbounded_vlen = false;

    viewer::HeatmapDataBuilder builder(plan, plan.kind);
    uint64_t read_chunks = 0;
    uint64_t read_executions = 0;
    double read_ms = 0.0;
    double process_ms = 0.0;
    const uint64_t tile_rows = std::max<uint64_t>(1, plan.tile_rows);
    const uint64_t tile_cols = std::max<uint64_t>(1, plan.tile_cols);
    for (uint64_t ro = 0; ro < plan.row_count; ro += tile_rows) {
        const uint64_t tr = std::min(tile_rows, plan.row_count - ro);
        for (uint64_t co = 0; co < plan.col_count; co += tile_cols) {
            const uint64_t tc = std::min(tile_cols, plan.col_count - co);
            core::DataSelection selection;
            selection.start.assign(static_cast<size_t>(plan.rank), 0);
            selection.count.assign(static_cast<size_t>(plan.rank), 1);
            for (int i = 0; i < plan.rank; ++i) {
                const size_t k = static_cast<size_t>(i);
                if (i == plan.x_axis) {
                    selection.start[k] = plan.col_start + co;
                    selection.count[k] = tc;
                } else if (i == plan.y_axis) {
                    selection.start[k] = plan.row_start + ro;
                    selection.count[k] = tr;
                } else {
                    selection.start[k] = k < plan.fixed.size() ? plan.fixed[k] : 0;
                    selection.count[k] = 1;
                }
            }
            const uint64_t exec_before = stats_.dataset_read_executions;
            const auto read_start = Clock::now();
            const ReadCacheEntry &cached = read_dataset_cached(path, selection, limits);
            const auto read_end = Clock::now();
            read_ms += elapsed_ms(read_start, read_end);
            ++read_chunks;
            read_executions += stats_.dataset_read_executions - exec_before;

            viewer::HeatmapData failed = base;
            failed.read_chunks = read_chunks;
            failed.read_executions = read_executions;
            failed.read_ms = read_ms;
            failed.process_ms = process_ms;
            failed.total_ms = elapsed_ms(total_start, Clock::now());
            if (!cached.result_ok) {
                failed.state = core::ReadState::Error;
                failed.message = cached.error.empty() ? "读取热图数据失败。" : cached.error;
                return failed;
            }
            if (cached.read.state != core::ReadState::Success) {
                failed.state = cached.read.state;
                failed.message = cached.read.message.empty() ? "读取热图数据失败。"
                                                             : cached.read.message;
                return failed;
            }
            const auto process_start = Clock::now();
            std::string feed_error;
            if (!builder.feed_chunk(cached.read.data, ro, co, tr, tc, feed_error)) {
                failed.state = core::ReadState::Error;
                failed.message = feed_error.empty() ? "处理热图数据块失败。" : feed_error;
                return failed;
            }
            const auto process_end = Clock::now();
            process_ms += elapsed_ms(process_start, process_end);
        }
    }
    viewer::HeatmapData built = builder.finish();
    built.read_chunks = read_chunks;
    built.read_executions = read_executions;
    built.read_ms = read_ms;
    built.process_ms = process_ms;
    built.total_ms = elapsed_ms(total_start, Clock::now());
    return built;
}

bool FileSession::find_entry(const std::string &path, const core::ObjectEntry *&out) const {
    out = nullptr;
    if (!current_listing_) return false;
    for (const auto &entry : current_listing_->entries) {
        if (entry.path == path) {
            out = &entry;
            return true;
        }
    }
    return false;
}

const core::ObjectEntry *FileSession::selected_entry() const {
    const core::ObjectEntry *entry = nullptr;
    if (find_entry(selection_path_, entry)) return entry;
    return nullptr;
}

bool FileSession::select_entry(const std::string &path, std::string &error) {
    error.clear();
    if (location_.kind != core::ObjectKind::Group || !current_listing_) {
        error = "只能在当前 Group 中选择子对象";
        return false;
    }
    const core::ObjectEntry *entry = nullptr;
    if (!find_entry(path, entry)) {
        error = "对象不在当前 Group 中：" + path;
        return false;
    }
    selection_path_ = path;
    history_[history_index_].selection_path = path;
    (void)preview_for_entry(*entry, true);
    return true;
}

void FileSession::clear_selection() {
    selection_path_.clear();
    if (history_index_ < history_.size()) history_[history_index_].selection_path.clear();
}

void FileSession::set_filter(const std::string &filter) {
    filter_ = filter;
    if (history_index_ < history_.size()) history_[history_index_].filter = filter;
}

// ---------------------------------------------------------------------------
// Tree
// ---------------------------------------------------------------------------

TreeNodeState *FileSession::find_tree_node(const std::string &path) {
    const auto it = tree_nodes_.find(path);
    return it == tree_nodes_.end() ? nullptr : &it->second;
}

void FileSession::ensure_tree_children(const std::string &path) {
    TreeNodeState &node = tree_nodes_[path];
    if (node.loaded) return;
    std::string error;
    auto listing = load_listing(path, error);
    if (listing) {
        node.listing = std::move(listing);
        node.loaded = true;
        node.error.clear();
    } else {
        node.listing.reset();
        node.loaded = false;
        node.error = error;
    }
}

void FileSession::toggle_tree_node(const std::string &path) {
    TreeNodeState &node = tree_nodes_[path];
    if (!node.expanded) {
        node.expanded = true;
        ensure_tree_children(path);
    } else {
        node.expanded = false;
    }
}

void FileSession::sync_tree_to_location() {
    ensure_tree_children("/");
    if (location_.path != "/") {
        std::vector<std::string> ancestors;
        std::string parent = core::hdf5_parent_path(location_.path);
        while (!parent.empty()) {
            ancestors.push_back(parent);
            if (parent == "/") break;
            parent = core::hdf5_parent_path(parent);
        }
        std::reverse(ancestors.begin(), ancestors.end());
        for (const auto &ancestor : ancestors) {
            ensure_tree_children(ancestor);
            if (auto *node = find_tree_node(ancestor)) node->expanded = true;
        }
    }
}

// ---------------------------------------------------------------------------
// Previews
// ---------------------------------------------------------------------------

void FileSession::begin_ui_frame() {
    frame_auto_previews_ = 0;
    frame_auto_preview_bytes_ = 0;
    frame_auto_attributes_ = 0;
    frame_auto_attribute_bytes_ = 0;
}

void FileSession::put_preview_cache(const std::string &path,
                                    const viewer::ObjectPreview &preview) {
    const uint64_t limit = settings_.resource.preview_cache_entries;
    if (limit != 0 && preview_cache_.size() >= limit) preview_cache_.clear();
    preview_cache_[preview_cache_key(path)] = PreviewCacheEntry{path, preview};
}

bool FileSession::can_spend_auto_preview_bytes(uint64_t estimate) const {
    const auto &res = settings_.resource;
    const uint64_t object_limit = res.auto_preview_objects_per_frame;
    if (object_limit != 0 && static_cast<uint64_t>(frame_auto_previews_) >= object_limit)
        return false;
    if (frame_auto_previews_ == 0) return true;
    const uint64_t byte_limit = res.auto_preview_bytes_per_frame;
    if (byte_limit == 0) return true;
    if (estimate > byte_limit) return false;
    return frame_auto_preview_bytes_ + estimate <= byte_limit;
}

void FileSession::spend_auto_preview(uint64_t bytes) {
    ++frame_auto_previews_;
    frame_auto_preview_bytes_ += bytes;
}

bool FileSession::can_spend_auto_attribute_bytes(uint64_t estimate) const {
    const auto &res = settings_.resource;
    const uint64_t read_limit = res.auto_attribute_reads_per_frame;
    if (read_limit != 0 && static_cast<uint64_t>(frame_auto_attributes_) >= read_limit)
        return false;
    if (frame_auto_attributes_ == 0) return true;
    const uint64_t byte_limit = res.auto_attribute_bytes_per_frame;
    if (byte_limit == 0) return true;
    if (estimate > byte_limit) return false;
    return frame_auto_attribute_bytes_ + estimate <= byte_limit;
}

void FileSession::spend_auto_attribute(uint64_t bytes) {
    ++frame_auto_attributes_;
    frame_auto_attribute_bytes_ += bytes;
}

viewer::ObjectPreview FileSession::compute_dataset_preview(
    const std::string &path, const std::shared_ptr<core::DatasetInfo> &info, bool on_demand) {
    using namespace viewer;
    if (!info) {
        return make_state_preview(PreviewKind::Error, "缺少 Dataset 元数据", path, true);
    }
    if (info->type.type_class == core::TypeClass::Array) {
        ArrayViewState state = default_array_view_state(settings_);
        if (info->space.space_class == core::SpaceClass::Simple && info->space.rank == 1 &&
            !info->space.dims.empty()) {
            const uint64_t total = info->space.dims[0];
            const uint64_t list_budget = settings_.resource.list_elements;
            const core::ArraySupport support = core::analyze_array_type(info->type);
            if (list_budget == 0) {
                state.page_size = total;
            } else if (support.values_per_element > 0) {
                const uint64_t per_page =
                    std::max<uint64_t>(1, list_budget / support.values_per_element);
                state.page_size = std::min<uint64_t>(total, per_page);
            } else {
                state.page_size = std::min<uint64_t>(total, list_budget);
            }
        }
        AppSettings preview_cfg = settings_;
        preview_cfg.resource.max_read_elements = settings_.resource.list_elements;
        preview_cfg.resource.max_read_bytes = settings_.resource.list_read_bytes;
        const ArrayPlan plan = plan_array_dataset(*info, state, preview_cfg);
        if (plan.state != core::ReadState::Success) {
            return make_state_preview(plan.state, plan.note);
        }
        if (!plan.read_allowed) {
            return make_state_preview(plan.state, plan.note);
        }
        if (!on_demand && !can_spend_auto_preview_bytes(plan.total_bytes)) {
            return make_pending_preview();
        }
        const ReadCacheEntry &cached =
            read_array_dataset_cached(path, plan.selection, plan.limits);
        ObjectPreview preview;
        if (!cached.result_ok) {
            preview = make_state_preview(PreviewKind::Error, "读取失败", cached.error, true);
        } else {
            preview = make_array_preview(info->type, info->space, cached.read, settings_);
        }
        if (!on_demand) spend_auto_preview(cached.bytes);
        return preview;
    }
    if (info->type.type_class == core::TypeClass::Compound) {
        CompoundViewState state = default_compound_view_state(info->type, settings_);
        if (!info->space.is_scalar() && info->space.rank == 1) {
            const uint64_t list_budget = settings_.resource.list_elements;
            if (list_budget == 0) {
                state.page_size = info->space.dims[0];
            } else {
                uint64_t max_vpr = 1;
                for (const std::string &name : state.fields) {
                    for (const auto &member : info->type.members) {
                        if (member.name != name || !member.type) continue;
                        const auto support = core::analyze_compound_member(*member.type);
                        if (support.is_array && support.values_per_record > max_vpr)
                            max_vpr = support.values_per_record;
                    }
                }
                const uint64_t per_page = std::max<uint64_t>(1, list_budget / max_vpr);
                state.page_size = std::min<uint64_t>(info->space.dims[0], per_page);
            }
        }
        AppSettings preview_cfg = settings_;
        preview_cfg.resource.max_read_elements = settings_.resource.list_elements;
        preview_cfg.resource.max_read_bytes = settings_.resource.list_read_bytes;
        const CompoundPlan plan = plan_compound_dataset(*info, state, preview_cfg);
        if (plan.state != core::ReadState::Success) {
            return make_state_preview(plan.state, plan.note);
        }
        if (!plan.read_allowed) {
            return make_state_preview(
                PreviewKind::Compound,
                "Compound（" + std::to_string(info->type.members.size()) + " 成员）",
                plan.note.empty() ? "无可读取字段" : plan.note, false);
        }
        if (!on_demand && !can_spend_auto_preview_bytes(plan.total_bytes)) {
            return make_pending_preview();
        }
        core::CompoundSelection selection;
        selection.start = plan.start;
        selection.count = plan.count;
        selection.fields = plan.fields;
        const ReadCacheEntry &cached =
            read_compound_dataset_cached(path, selection, plan.limits);
        ObjectPreview preview;
        if (!cached.result_ok) {
            preview = make_state_preview(PreviewKind::Error, "读取失败", cached.error, true);
        } else {
            preview = make_compound_preview(info->type, info->space, cached.compound, settings_);
        }
        if (!on_demand) spend_auto_preview(cached.bytes);
        return preview;
    }
    const ContentPlan plan = plan_dataset_preview(*info, settings_);
    if (plan.pre_state != core::ReadState::Success) {
        return make_state_preview(plan.pre_state, plan.note);
    }
    if (!plan.read_allowed) {
        return make_state_preview(PreviewKind::Error, "预览不可用",
                                  plan.note.empty() ? "无法读取数据" : plan.note, true);
    }

    const auto value_kind = core::supported_value_kind(info->type);
    const bool vlen = value_kind && is_variable_length_string(info->type, *value_kind);
    const core::TypeInfo *base_type = core::value_base_type(info->type);
    uint64_t estimate = 1;
    if (!vlen) {
        const size_t size = base_type ? (base_type->size_known ? base_type->size : 8)
                                      : (info->type.size_known ? info->type.size : 8);
        estimate = plan.expected_elements * size;
    } else {
        estimate = plan.expected_elements * 1024;
    }
    if (settings_.resource.list_vlen_alloc_bytes != 0) {
        estimate = std::min<uint64_t>(estimate, settings_.resource.list_vlen_alloc_bytes);
    }

    if (!on_demand && !can_spend_auto_preview_bytes(estimate)) {
        return make_pending_preview();
    }
    const ReadCacheEntry &cached = read_dataset_cached(path, plan.selection, plan.limits);
    ObjectPreview preview;
    if (!cached.result_ok) {
        preview = make_state_preview(PreviewKind::Error, "读取失败", cached.error, true);
    } else {
        preview = make_value_preview(info->type, info->space, cached.read);
    }
    if (!on_demand) spend_auto_preview(cached.bytes);
    return preview;
}

viewer::ObjectPreview FileSession::build_preview_for_entry(const core::ObjectEntry &entry,
                                                           bool on_demand) {
    using namespace viewer;
    (void)on_demand;
    if (entry.cycle) {
        return make_state_preview(PreviewKind::Link, "循环引用",
                                  entry.link_error.empty() ? "目标 Group 是访问路径上的祖先"
                                                           : entry.link_error,
                                  true);
    }
    if (!entry.resolved) {
        std::string text = link_kind_label(entry.link_kind);
        if (!entry.link_target.empty()) text += " → " + entry.link_target;
        return make_state_preview(PreviewKind::Link, text,
                                  entry.link_error.empty() ? "链接不可访问" : entry.link_error, true);
    }
    switch (entry.kind) {
        case core::ObjectKind::Group: {
            ObjectPreview preview;
            preview.kind = PreviewKind::Group;
            preview.text = "Group";
            preview.detail = format_count(entry.num_attrs) + " 个属性";
            if (entry.link_kind == core::LinkKind::Soft) {
                preview.detail = "软链接 → " + entry.link_target + "；" + preview.detail;
            }
            return preview;
        }
        case core::ObjectKind::NamedDatatype: {
            ObjectPreview preview;
            preview.kind = PreviewKind::NamedType;
            preview.text = entry.named_type ? type_name_short(*entry.named_type) : "Named Datatype";
            preview.detail = "命名类型 · " + format_count(entry.num_attrs) + " 个属性";
            return preview;
        }
        case core::ObjectKind::Dataset: {
            if (!entry.dataset) {
                return make_state_preview(PreviewKind::Error, "无法读取元数据",
                                          "Dataset 元数据不可用", true);
            }
            ObjectPreview preview = compute_dataset_preview(entry.path, entry.dataset, on_demand);
            if (preview.kind != PreviewKind::Pending && preview.kind != PreviewKind::Error &&
                entry.link_kind == core::LinkKind::Soft) {
                std::string extra = "软链接 → " + entry.link_target;
                if (!preview.detail.empty()) extra += "；" + preview.detail;
                preview.detail = std::move(extra);
            }
            return preview;
        }
        default:
            return make_state_preview(PreviewKind::Error, "无法预览", "不支持的对象类别", true);
    }
}

viewer::ObjectPreview FileSession::preview_for_entry(const core::ObjectEntry &entry,
                                                     bool on_demand) {
    const std::string key = preview_cache_key(entry.path);
    const auto it = preview_cache_.find(key);
    if (it != preview_cache_.end()) {
        ++stats_.preview_cache_hits;
        return it->second.preview;
    }

    ++stats_.preview_cache_misses;
    viewer::ObjectPreview preview = build_preview_for_entry(entry, on_demand);
    if (preview.kind != viewer::PreviewKind::Pending) {
        put_preview_cache(entry.path, preview);
    }
    return preview;
}

viewer::ObjectPreview FileSession::preview_for_dataset_info(
    const std::string &path, const std::shared_ptr<core::DatasetInfo> &info, bool on_demand) {
    const std::string key = preview_cache_key(path);
    const auto it = preview_cache_.find(key);
    if (it != preview_cache_.end()) {
        ++stats_.preview_cache_hits;
        return it->second.preview;
    }
    ++stats_.preview_cache_misses;
    viewer::ObjectPreview preview = compute_dataset_preview(path, info, on_demand);
    if (preview.kind != viewer::PreviewKind::Pending) put_preview_cache(path, preview);
    return preview;
}

viewer::ObjectPreview FileSession::preview_for_location(bool on_demand) {
    using namespace viewer;
    const std::string key = preview_cache_key(location_.path);
    if (location_.kind == core::ObjectKind::Group) {
        const auto it = preview_cache_.find(key);
        if (it != preview_cache_.end()) {
            ++stats_.preview_cache_hits;
            return it->second.preview;
        }
        ++stats_.preview_cache_misses;
        ObjectPreview preview;
        preview.kind = PreviewKind::Group;
        preview.text = "Group";
        const uint64_t children = current_listing_ ? current_listing_->entries.size() : 0;
        const uint64_t attrs = current_listing_ ? current_listing_->num_attrs : 0;
        preview.detail = format_count(children) + " 个子项 · " + format_count(attrs) + " 个属性";
        put_preview_cache(location_.path, preview);
        return preview;
    }
    if (location_.kind == core::ObjectKind::Dataset) {
        if (dataset_view_ && dataset_view_->info) {
            return preview_for_dataset_info(location_.path, dataset_view_->info, on_demand);
        }
        return make_state_preview(PreviewKind::Error, "无法预览", "缺少 Dataset 元数据", true);
    }
    const auto it = preview_cache_.find(key);
    if (it != preview_cache_.end()) {
        ++stats_.preview_cache_hits;
        return it->second.preview;
    }
    ++stats_.preview_cache_misses;
    ObjectPreview preview;
    if (location_.kind == core::ObjectKind::NamedDatatype &&
        current_description_.named_type) {
        preview.kind = PreviewKind::NamedType;
        preview.text = type_name_short(*current_description_.named_type);
        preview.detail = "命名类型 · " + format_count(current_description_.num_attrs) + " 个属性";
    } else {
        preview = make_state_preview(PreviewKind::Error, "无法预览", "不支持的对象类别", true);
    }
    put_preview_cache(location_.path, preview);
    return preview;
}

// ---------------------------------------------------------------------------
// Attributes
// ---------------------------------------------------------------------------

const AttributeState &FileSession::ensure_attributes(const std::string &object_path) {
    auto &state = attribute_states_[object_path];
    if (state.loaded || state.failed) return state;
    auto result = file_->list_attributes(object_path);
    if (!result.ok()) {
        state.failed = true;
        state.error = result.error();
        return state;
    }
    state.list = result.take();
    state.loaded = true;
    state.failed = false;
    state.error.clear();
    return state;
}

viewer::ObjectPreview FileSession::attribute_preview(const std::string &object_path,
                                                     const core::AttributeInfo &attr,
                                                     bool on_demand) {
    using namespace viewer;
    const std::string key = attribute_preview_key(object_path, attr.name);
    const auto it = attribute_preview_cache_.find(key);
    if (it != attribute_preview_cache_.end()) return it->second.preview;

    auto store_preview = [&](const ObjectPreview &preview) {
        const uint64_t attr_preview_limit = settings_.resource.attribute_preview_cache_entries;
        if (attr_preview_limit != 0 && attribute_preview_cache_.size() >= attr_preview_limit)
            attribute_preview_cache_.clear();
        attribute_preview_cache_[key] =
            AttributePreviewCacheEntry{object_path, attr.name, preview};
        return preview;
    };

    if (attr.type.type_class == core::TypeClass::Array) {
        const ArrayPlan plan = plan_array_attribute(attr, false, settings_);
        if (plan.state != core::ReadState::Success) {
            return store_preview(make_state_preview(plan.state, plan.note));
        }
        if (!plan.read_allowed) {
            return store_preview(make_state_preview(plan.state, plan.note));
        }
        if (!on_demand && !can_spend_auto_attribute_bytes(plan.total_bytes)) {
            return make_pending_preview();
        }
        const ReadCacheEntry &cached =
            read_array_attribute_cached(object_path, attr.name, plan.limits);
        ObjectPreview preview;
        if (!cached.result_ok) {
            preview = make_state_preview(PreviewKind::Error, "读取失败", cached.error, true);
        } else {
            preview = make_array_preview(attr.type, attr.space, cached.read, settings_);
        }
        if (!on_demand) spend_auto_attribute(cached.bytes);
        return store_preview(preview);
    }
    if (attr.type.type_class == core::TypeClass::Compound) {
        const CompoundViewState state =
            default_compound_view_state(attr.type, settings_);
        const CompoundPlan plan = plan_compound_attribute(attr, state, false, settings_);
        if (plan.state != core::ReadState::Success) {
            return store_preview(make_state_preview(plan.state, plan.note));
        }
        if (!plan.read_allowed) {
            return store_preview(make_state_preview(
                PreviewKind::Compound,
                "Compound（" + std::to_string(attr.type.members.size()) + " 成员）",
                plan.note.empty() ? "无可读取字段" : plan.note, false));
        }
        if (!on_demand && !can_spend_auto_attribute_bytes(plan.total_bytes)) {
            return make_pending_preview();
        }
        core::CompoundSelection selection;
        selection.fields = plan.fields;
        const ReadCacheEntry &cached =
            read_compound_attribute_cached(object_path, attr.name, selection, plan.limits);
        ObjectPreview preview;
        if (!cached.result_ok) {
            preview = make_state_preview(PreviewKind::Error, "读取失败", cached.error, true);
        } else {
            preview = make_compound_preview(attr.type, attr.space, cached.compound, settings_);
        }
        if (!on_demand) spend_auto_attribute(cached.bytes);
        return store_preview(preview);
    }

    const ContentPlan plan = plan_attribute_content(attr, false, settings_);
    if (plan.pre_state != core::ReadState::Success) {
        ObjectPreview preview = make_state_preview(plan.pre_state, plan.note);
        attribute_preview_cache_[key] = AttributePreviewCacheEntry{object_path, attr.name, preview};
        return preview;
    }
    if (!plan.read_allowed) {
        ObjectPreview preview = make_state_preview(PreviewKind::Error, "无法读取属性",
                                                   plan.note.empty() ? "读取不可用" : plan.note,
                                                   true);
        attribute_preview_cache_[key] = AttributePreviewCacheEntry{object_path, attr.name, preview};
        return preview;
    }

    const core::TypeInfo *base_type = core::value_base_type(attr.type);
    const size_t element_size =
        base_type ? (base_type->size_known ? base_type->size : 8)
                  : (attr.type.size_known ? attr.type.size : 8);
    uint64_t estimate = plan.expected_elements * element_size;
    if (!on_demand && !can_spend_auto_attribute_bytes(estimate)) {
        return make_pending_preview();
    }
    const ReadCacheEntry &cached = read_attribute_cached(object_path, attr.name, plan.limits);
    ObjectPreview preview;
    if (!cached.result_ok) {
        preview = make_state_preview(PreviewKind::Error, "读取失败", cached.error, true);
    } else {
        preview = make_value_preview(attr.type, attr.space, cached.read);
    }
    if (!on_demand) spend_auto_attribute(cached.bytes);
    const uint64_t attr_preview_limit = settings_.resource.attribute_preview_cache_entries;
    if (attr_preview_limit != 0 && attribute_preview_cache_.size() >= attr_preview_limit)
        attribute_preview_cache_.clear();
    attribute_preview_cache_[key] = AttributePreviewCacheEntry{object_path, attr.name, preview};
    return preview;
}

// ---------------------------------------------------------------------------
// Read cache
// ---------------------------------------------------------------------------

void FileSession::evict_read_cache(const std::string &protected_key) {
    const uint64_t entry_limit = settings_.resource.read_cache_entries;
    const uint64_t byte_limit = settings_.resource.read_cache_bytes;
    while ((entry_limit != 0 && read_cache_.size() > entry_limit) ||
           (byte_limit != 0 && read_cache_bytes_ > byte_limit)) {
        if (read_cache_.size() <= 1) break;
        auto victim = read_cache_.end();
        for (auto iter = read_cache_.begin(); iter != read_cache_.end(); ++iter) {
            if (iter->first == protected_key) continue;
            if (victim == read_cache_.end() || iter->second.stamp < victim->second.stamp)
                victim = iter;
        }
        if (victim == read_cache_.end()) break;
        read_cache_bytes_ = read_cache_bytes_ >= victim->second.bytes
                                ? read_cache_bytes_ - victim->second.bytes
                                : 0;
        read_cache_.erase(victim);
        ++stats_.cache_evictions;
    }
}

const ReadCacheEntry &FileSession::store_read_cache(const std::string &store_key,
                                                    ReadCacheEntry entry) {
    entry.stamp = ++read_cache_stamp_;
    if (const auto existing = read_cache_.find(store_key); existing != read_cache_.end()) {
        read_cache_bytes_ = read_cache_bytes_ >= existing->second.bytes
                                ? read_cache_bytes_ - existing->second.bytes
                                : 0;
        read_cache_.erase(existing);
    }
    auto [it, inserted] = read_cache_.emplace(store_key, std::move(entry));
    (void)inserted;
    read_cache_bytes_ += it->second.bytes;
    evict_read_cache(store_key);
    return read_cache_.find(store_key)->second;
}

const ReadCacheEntry &FileSession::read_dataset_cached(const std::string &path,
                                                       const core::DataSelection &selection,
                                                       const core::ReadLimits &limits) {
    ++stats_.dataset_read_requests;
    const std::string base = dataset_cache_key(path, selection);
    // Successful reads of a selection are limit-independent; failures caused by
    // budgets/explicit-read policy are cached per limit signature so a larger
    // main-view budget can retry after a small preview budget failed.
    const std::string ok_key = base + "|ok";
    if (auto ok = read_cache_.find(ok_key); ok != read_cache_.end()) {
        ++stats_.dataset_cache_hits;
        ok->second.stamp = ++read_cache_stamp_; // strict LRU: hits refresh recency
        return ok->second;
    }
    const std::string fail_key = base + "|lim:" + limits_signature(limits);
    if (auto failed = read_cache_.find(fail_key); failed != read_cache_.end()) {
        ++stats_.dataset_cache_hits;
        failed->second.stamp = ++read_cache_stamp_;
        return failed->second;
    }

    ++stats_.dataset_read_executions;
    ReadCacheEntry entry;
    entry.object_path = path;
    entry.is_attribute = false;
    auto result = file_->read_dataset(path, selection, limits);
    if (!result.ok()) {
        entry.result_ok = false;
        entry.error = result.error();
    } else {
        entry.result_ok = true;
        entry.read = result.take();
        entry.bytes = entry.read.data.approximate_bytes();
    }
    const bool success =
        entry.result_ok && entry.read.state == core::ReadState::Success;
    return store_read_cache(success ? ok_key : fail_key, std::move(entry));
}

const ReadCacheEntry &FileSession::read_attribute_cached(const std::string &object_path,
                                                         const std::string &attribute_name,
                                                         const core::ReadLimits &limits) {
    ++stats_.attribute_read_requests;
    const std::string base = attribute_cache_key(object_path, attribute_name);
    const std::string ok_key = base + "|ok";
    if (auto ok = read_cache_.find(ok_key); ok != read_cache_.end()) {
        ++stats_.attribute_cache_hits;
        ok->second.stamp = ++read_cache_stamp_;
        return ok->second;
    }
    const std::string fail_key = base + "|lim:" + limits_signature(limits);
    if (auto failed = read_cache_.find(fail_key); failed != read_cache_.end()) {
        ++stats_.attribute_cache_hits;
        failed->second.stamp = ++read_cache_stamp_;
        return failed->second;
    }

    ++stats_.attribute_read_executions;
    ReadCacheEntry entry;
    entry.object_path = object_path;
    entry.is_attribute = true;
    auto result = file_->read_attribute(object_path, attribute_name, limits);
    if (!result.ok()) {
        entry.result_ok = false;
        entry.error = result.error();
    } else {
        entry.result_ok = true;
        entry.read = result.take();
        entry.bytes = entry.read.data.approximate_bytes();
    }
    const bool success =
        entry.result_ok && entry.read.state == core::ReadState::Success;
    return store_read_cache(success ? ok_key : fail_key, std::move(entry));
}

const ReadCacheEntry &FileSession::read_array_dataset_cached(
    const std::string &path, const core::DataSelection &selection,
    const core::ReadLimits &limits) {
    ++stats_.dataset_read_requests;
    core::TypeInfo type_info;
    if (dataset_view_ && location_.kind == core::ObjectKind::Dataset &&
        location_.path == path && dataset_view_->info) {
        type_info = dataset_view_->info->type;
    } else {
        auto described = file_->describe(path);
        if (described.ok() && described.value().dataset) {
            type_info = described.value().dataset->type;
        }
    }
    const std::string base = array_cache_key("AD", path, "", selection, type_info);
    const std::string ok_key = base + "|ok";
    if (auto ok = read_cache_.find(ok_key); ok != read_cache_.end()) {
        ++stats_.dataset_cache_hits;
        ok->second.stamp = ++read_cache_stamp_;
        return ok->second;
    }
    const std::string fail_key = base + "|lim:" + limits_signature(limits);
    if (auto failed = read_cache_.find(fail_key); failed != read_cache_.end()) {
        ++stats_.dataset_cache_hits;
        failed->second.stamp = ++read_cache_stamp_;
        return failed->second;
    }

    ++stats_.dataset_read_executions;
    ReadCacheEntry entry;
    entry.object_path = path;
    entry.is_attribute = false;
    auto result = file_->read_dataset(path, selection, limits);
    if (!result.ok()) {
        entry.result_ok = false;
        entry.error = result.error();
    } else {
        entry.result_ok = true;
        entry.read = result.take();
        entry.bytes = entry.read.data.approximate_bytes();
    }
    const bool success = entry.result_ok && entry.read.state == core::ReadState::Success;
    return store_read_cache(success ? ok_key : fail_key, std::move(entry));
}

const ReadCacheEntry &FileSession::read_array_attribute_cached(
    const std::string &object_path, const std::string &attribute_name,
    const core::ReadLimits &limits) {
    ++stats_.attribute_read_requests;
    core::TypeInfo type_info;
    auto &attrs = attribute_states_[object_path];
    if (!attrs.loaded && !attrs.failed) ensure_attributes(object_path);
    for (const auto &attr : attrs.list.attributes) {
        if (attr.name == attribute_name) {
            type_info = attr.type;
            break;
        }
    }
    core::DataSelection empty_selection;
    const std::string base =
        array_cache_key("AA", object_path, attribute_name, empty_selection, type_info);
    const std::string ok_key = base + "|ok";
    if (auto ok = read_cache_.find(ok_key); ok != read_cache_.end()) {
        ++stats_.attribute_cache_hits;
        ok->second.stamp = ++read_cache_stamp_;
        return ok->second;
    }
    const std::string fail_key = base + "|lim:" + limits_signature(limits);
    if (auto failed = read_cache_.find(fail_key); failed != read_cache_.end()) {
        ++stats_.attribute_cache_hits;
        failed->second.stamp = ++read_cache_stamp_;
        return failed->second;
    }

    ++stats_.attribute_read_executions;
    ReadCacheEntry entry;
    entry.object_path = object_path;
    entry.is_attribute = true;
    auto result = file_->read_attribute(object_path, attribute_name, limits);
    if (!result.ok()) {
        entry.result_ok = false;
        entry.error = result.error();
    } else {
        entry.result_ok = true;
        entry.read = result.take();
        entry.bytes = entry.read.data.approximate_bytes();
    }
    const bool success = entry.result_ok && entry.read.state == core::ReadState::Success;
    return store_read_cache(success ? ok_key : fail_key, std::move(entry));
}

const ReadCacheEntry &FileSession::read_compound_dataset_cached(
    const std::string &path, const core::CompoundSelection &selection,
    const core::ReadLimits &limits) {
    ++stats_.dataset_read_requests;
    core::TypeInfo type_info;
    if (dataset_view_ && location_.kind == core::ObjectKind::Dataset &&
        location_.path == path && dataset_view_->info) {
        type_info = dataset_view_->info->type;
    } else {
        auto described = file_->describe(path);
        if (described.ok() && described.value().dataset) {
            type_info = described.value().dataset->type;
        }
    }
    const std::string base = compound_cache_key("CD", path, "", selection, type_info);
    const std::string ok_key = base + "|ok";
    if (auto ok = read_cache_.find(ok_key); ok != read_cache_.end()) {
        ++stats_.dataset_cache_hits;
        ok->second.stamp = ++read_cache_stamp_;
        return ok->second;
    }
    const std::string fail_key = base + "|lim:" + limits_signature(limits);
    if (auto failed = read_cache_.find(fail_key); failed != read_cache_.end()) {
        ++stats_.dataset_cache_hits;
        failed->second.stamp = ++read_cache_stamp_;
        return failed->second;
    }

    ++stats_.dataset_read_executions;
    ReadCacheEntry entry;
    entry.object_path = path;
    entry.is_attribute = false;
    entry.is_compound = true;
    auto result = file_->read_compound(path, selection, limits);
    if (!result.ok()) {
        entry.result_ok = false;
        entry.error = result.error();
    } else {
        entry.result_ok = true;
        entry.compound = result.take();
        entry.bytes = compound_read_bytes(entry.compound);
    }
    const bool success =
        entry.result_ok && entry.compound.state == core::ReadState::Success;
    return store_read_cache(success ? ok_key : fail_key, std::move(entry));
}

const ReadCacheEntry &FileSession::read_compound_attribute_cached(
    const std::string &object_path, const std::string &attribute_name,
    const core::CompoundSelection &selection, const core::ReadLimits &limits) {
    ++stats_.attribute_read_requests;
    core::TypeInfo type_info;
    auto &attrs = attribute_states_[object_path];
    if (!attrs.loaded && !attrs.failed) {
        ensure_attributes(object_path);
    }
    for (const auto &attr : attrs.list.attributes) {
        if (attr.name == attribute_name) {
            type_info = attr.type;
            break;
        }
    }
    const std::string base =
        compound_cache_key("CA", object_path, attribute_name, selection, type_info);
    const std::string ok_key = base + "|ok";
    if (auto ok = read_cache_.find(ok_key); ok != read_cache_.end()) {
        ++stats_.attribute_cache_hits;
        ok->second.stamp = ++read_cache_stamp_;
        return ok->second;
    }
    const std::string fail_key = base + "|lim:" + limits_signature(limits);
    if (auto failed = read_cache_.find(fail_key); failed != read_cache_.end()) {
        ++stats_.attribute_cache_hits;
        failed->second.stamp = ++read_cache_stamp_;
        return failed->second;
    }

    ++stats_.attribute_read_executions;
    ReadCacheEntry entry;
    entry.object_path = object_path;
    entry.is_attribute = true;
    entry.is_compound = true;
    auto result = file_->read_compound_attribute(object_path, attribute_name, selection, limits);
    if (!result.ok()) {
        entry.result_ok = false;
        entry.error = result.error();
    } else {
        entry.result_ok = true;
        entry.compound = result.take();
        entry.bytes = compound_read_bytes(entry.compound);
    }
    const bool success =
        entry.result_ok && entry.compound.state == core::ReadState::Success;
    return store_read_cache(success ? ok_key : fail_key, std::move(entry));
}

// ---------------------------------------------------------------------------
// Plot cache
// ---------------------------------------------------------------------------

void FileSession::invalidate_plot_caches_for_path(const std::string &path) {
    for (auto it = plot_cache_.begin(); it != plot_cache_.end();) {
        if (it->second.object_path == path) {
            plot_cache_bytes_ = plot_cache_bytes_ >= it->second.bytes
                                    ? plot_cache_bytes_ - it->second.bytes
                                    : 0;
            it = plot_cache_.erase(it);
        } else {
            ++it;
        }
    }
}

void FileSession::evict_plot_cache(const std::string &protected_key) {
    const uint64_t entry_limit = settings_.plot.plot_cache_entries;
    const uint64_t byte_limit = settings_.plot.plot_cache_bytes;
    while ((entry_limit != 0 && plot_cache_.size() > entry_limit) ||
           (byte_limit != 0 && plot_cache_bytes_ > byte_limit)) {
        if (plot_cache_.size() <= 1) break;
        auto victim = plot_cache_.end();
        for (auto iter = plot_cache_.begin(); iter != plot_cache_.end(); ++iter) {
            if (iter->first == protected_key) continue;
            if (victim == plot_cache_.end() || iter->second.stamp < victim->second.stamp)
                victim = iter;
        }
        if (victim == plot_cache_.end()) break;
        plot_cache_bytes_ = plot_cache_bytes_ >= victim->second.bytes
                                ? plot_cache_bytes_ - victim->second.bytes
                                : 0;
        plot_cache_.erase(victim);
        ++stats_.plot_cache_evictions;
    }
}

const PlotCacheEntry &FileSession::store_plot_cache(const std::string &key,
                                                    const std::string &path,
                                                    viewer::PlotData data) {
    if (const auto existing = plot_cache_.find(key); existing != plot_cache_.end()) {
        plot_cache_bytes_ = plot_cache_bytes_ >= existing->second.bytes
                                ? plot_cache_bytes_ - existing->second.bytes
                                : 0;
        plot_cache_.erase(existing);
    }
    PlotCacheEntry entry;
    entry.object_path = path;
    entry.data = std::move(data);
    entry.bytes = entry.data.approximate_bytes();
    entry.stamp = ++plot_cache_stamp_;
    auto [it, inserted] = plot_cache_.emplace(key, std::move(entry));
    (void)inserted;
    plot_cache_bytes_ += it->second.bytes;
    evict_plot_cache(key);
    return plot_cache_.find(key)->second;
}

void FileSession::invalidate_heatmap_caches_for_path(const std::string &path) {
    for (auto it = heatmap_cache_.begin(); it != heatmap_cache_.end();) {
        if (it->second.object_path == path) {
            heatmap_cache_bytes_ = heatmap_cache_bytes_ >= it->second.bytes
                                       ? heatmap_cache_bytes_ - it->second.bytes
                                       : 0;
            it = heatmap_cache_.erase(it);
        } else {
            ++it;
        }
    }
}

void FileSession::evict_heatmap_cache(const std::string &protected_key) {
    const uint64_t entry_limit = settings_.plot.plot_cache_entries;
    const uint64_t byte_limit = settings_.plot.plot_cache_bytes;
    while ((entry_limit != 0 && heatmap_cache_.size() > entry_limit) ||
           (byte_limit != 0 && heatmap_cache_bytes_ > byte_limit)) {
        if (heatmap_cache_.size() <= 1) break;
        auto victim = heatmap_cache_.end();
        for (auto iter = heatmap_cache_.begin(); iter != heatmap_cache_.end(); ++iter) {
            if (iter->first == protected_key) continue;
            if (victim == heatmap_cache_.end() || iter->second.stamp < victim->second.stamp)
                victim = iter;
        }
        if (victim == heatmap_cache_.end()) break;
        heatmap_cache_bytes_ = heatmap_cache_bytes_ >= victim->second.bytes
                                   ? heatmap_cache_bytes_ - victim->second.bytes
                                   : 0;
        heatmap_cache_.erase(victim);
        ++stats_.heatmap_cache_evictions;
    }
}

const HeatmapCacheEntry &FileSession::store_heatmap_cache(const std::string &key,
                                                          const std::string &path,
                                                          viewer::HeatmapData data) {
    if (const auto existing = heatmap_cache_.find(key); existing != heatmap_cache_.end()) {
        heatmap_cache_bytes_ = heatmap_cache_bytes_ >= existing->second.bytes
                                   ? heatmap_cache_bytes_ - existing->second.bytes
                                   : 0;
        heatmap_cache_.erase(existing);
    }
    HeatmapCacheEntry entry;
    entry.object_path = path;
    entry.data = std::move(data);
    entry.bytes = entry.data.approximate_bytes();
    entry.stamp = ++heatmap_cache_stamp_;
    auto [it, inserted] = heatmap_cache_.emplace(key, std::move(entry));
    (void)inserted;
    heatmap_cache_bytes_ += it->second.bytes;
    evict_heatmap_cache(key);
    return heatmap_cache_.find(key)->second;
}

} // namespace h5b::doc
