#pragma once

#include "core/file.hpp"
#include "core/model.hpp"
#include "viewer/array_view.hpp"
#include "viewer/compound_view.hpp"
#include "viewer/content.hpp"
#include "viewer/heatmap_view.hpp"
#include "viewer/plot_view.hpp"
#include "viewer/range_view.hpp"

#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace h5b::doc {

struct Location {
    std::string path;
    core::ObjectKind kind = core::ObjectKind::Group;
    std::string name;
};

struct HistoryEntry {
    Location location;
    std::string selection_path;
    std::string filter;
};

enum class GroupSortMode { KindThenName, NameAscending, NameDescending };

// Row pointers are rebuilt when their owning listing or the query changes.
class GroupRows {
public:
    const std::vector<const core::ObjectEntry *> &get(
        const std::shared_ptr<core::GroupListing> &listing, const std::string &filter,
        GroupSortMode sort);

private:
    std::weak_ptr<core::GroupListing> listing_;
    std::string filter_;
    GroupSortMode sort_ = GroupSortMode::KindThenName;
    std::vector<const core::ObjectEntry *> rows_;
};

struct TreeNodeState {
    GroupRows children;
    bool expanded = false;
    bool loaded = false;
    std::shared_ptr<core::GroupListing> listing;
    std::string error;
};

struct AttributeState {
    bool loaded = false;
    bool failed = false;
    std::string error;
    core::AttributeList list;
};

struct ReadCacheEntry {
    bool result_ok = false;
    bool is_attribute = false;
    bool is_compound = false;
    std::string object_path;
    core::DataRead read;
    core::CompoundRead compound;
    std::string error;
    uint64_t bytes = 0;
    uint64_t stamp = 0;
};

struct PreviewCacheEntry {
    std::string path;
    viewer::ObjectPreview preview;
};

struct AttributePreviewCacheEntry {
    std::string path;
    std::string name;
    viewer::ObjectPreview preview;
};

struct DatasetViewState {
    std::shared_ptr<core::DatasetInfo> info;
    bool plan_dirty = false;
    viewer::ContentPlan plan;
    viewer::RangeViewState range; // interactive range state (kind None when not applicable)
    bool read_attempted = false;
    core::DataRead read;
    std::string error;
    // H04-1 curve view request state. Prepared plot payloads live in a
    // separate bounded plot cache, not in the raw read cache.
    viewer::DatasetViewMode view_mode = viewer::DatasetViewMode::Table;
    viewer::PlotViewState plot_state;
    viewer::HeatmapViewState heatmap;
    // H04-4 Compound view state and latest plan/read result.
    viewer::CompoundViewState compound;
    viewer::CompoundPlan compound_plan;
    core::CompoundRead compound_read;
    // H04-5 independent Array view state and latest plan/read result.
    viewer::ArrayViewState array;
    viewer::ArrayPlan array_plan;
    core::DataRead array_read;
    bool array_read_attempted = false;
};

struct PlotCacheEntry {
    std::string object_path;
    viewer::PlotData data;
    uint64_t bytes = 0;
    uint64_t stamp = 0;
};

struct HeatmapCacheEntry {
    std::string object_path;
    viewer::HeatmapData data;
    uint64_t bytes = 0;
    uint64_t stamp = 0;
};

// Small observability counters for tests / diagnostics (no HDF5/content is
// logged). Useful to confirm cache hits, page revisits and refresh behavior.
struct SessionStats {
    uint64_t listing_calls = 0;
    uint64_t dataset_read_requests = 0;
    uint64_t dataset_read_executions = 0;
    uint64_t dataset_cache_hits = 0;
    uint64_t attribute_read_requests = 0;
    uint64_t attribute_read_executions = 0;
    uint64_t attribute_cache_hits = 0;
    uint64_t cache_evictions = 0;
    uint64_t preview_cache_hits = 0;
    uint64_t preview_cache_misses = 0;
    uint64_t plot_builds = 0;
    uint64_t plot_cache_hits = 0;
    uint64_t plot_cache_evictions = 0;
    uint64_t heatmap_builds = 0;
    uint64_t heatmap_cache_hits = 0;
    uint64_t heatmap_cache_evictions = 0;
};

// Result of filtering and sorting a group listing. Pointers remain valid while
// the owning GroupListing is alive.
std::vector<const core::ObjectEntry *> filter_and_sort_entries(
    const core::GroupListing &listing, const std::string &filter, GroupSortMode mode);

// One independent HDF5 file tab: owns the read-only File session, navigation
// location/history, selection, tree state, bounded caches and lazy previews.
class FileSession {
public:
    static core::Result<std::unique_ptr<FileSession>> open(
        const std::string &path, const viewer::AppSettings &settings = viewer::default_settings());

    FileSession(FileSession &&) = delete;
    FileSession &operator=(FileSession &&) = delete;
    FileSession(const FileSession &) = delete;
    FileSession &operator=(const FileSession &) = delete;
    ~FileSession();

    int id() const { return id_; }
    const std::string &file_path() const { return file_path_; }
    const std::string &display_name() const { return display_name_; }
    const core::File &file() const { return *file_; }
    const viewer::AppSettings &settings() const { return settings_; }
    // Updates runtime budget/config, preserves local view state (ranges,
    // matrices, directions, curve selections) and revalidates affected plans
    // and caches.
    void apply_settings(const viewer::AppSettings &settings);

    const Location &location() const { return location_; }
    const std::vector<HistoryEntry> &history() const { return history_; }
    size_t history_index() const { return history_index_; }
    bool can_go_back() const { return history_index_ > 0; }
    bool can_go_forward() const { return history_index_ + 1 < history_.size(); }
    bool can_go_up() const;

    // Navigation. Failures keep the current location and selection intact.
    bool navigate_to_path(const std::string &raw_path, std::string &error);
    bool go_back(std::string &error);
    bool go_forward(std::string &error);
    bool go_up(std::string &error);
    bool refresh_location(std::string &error);
    // Re-fetches attribute metadata and previews for one object only.
    bool refresh_attributes(const std::string &object_path, std::string &error);

    // Applies a validated range state to the current Dataset location. On an
    // invalid / over-budget request the view keeps the requested state and its
    // plan error state (no HDF5 read is performed) and returns false.
    bool set_dataset_range(const viewer::RangeViewState &requested, std::string &error);

    // H04-4 Compound view state. Revalidates/reads through the shared read
    // cache; changing display order with the same field set reuses cache.
    bool set_compound_view_state(const viewer::CompoundViewState &requested,
                                 std::string &error);
    const viewer::CompoundViewState &compound_attribute_view(
        const std::string &object_path, const core::AttributeInfo &attr);
    bool set_compound_attribute_view_state(const std::string &object_path,
                                           const core::AttributeInfo &attr,
                                           const viewer::CompoundViewState &requested,
                                           std::string &error);

    // H04-5 independent Array view state. Reuses the shared read cache; page
    // state (page_size/record_start) lives in the Dataset view LRU.
    bool set_array_view_state(const viewer::ArrayViewState &requested, std::string &error);
    const viewer::ArrayAttributeViewState &array_attribute_view(
        const std::string &object_path, const core::AttributeInfo &attr);
    bool set_array_attribute_view_state(const std::string &object_path,
                                        const core::AttributeInfo &attr,
                                        const viewer::ArrayAttributeViewState &requested,
                                        std::string &error);

    // H04-1 curve view. Mode/request updates never read HDF5; plot data is
    // built lazily by ensure_plot_data and cached separately from read data.
    bool set_dataset_view_mode(viewer::DatasetViewMode mode, std::string &error);
    bool set_plot_view_state(const viewer::PlotViewState &requested, std::string &error);
    const viewer::PlotData *ensure_plot_data(std::string &error);

    bool set_heatmap_view_state(const viewer::HeatmapViewState &requested, std::string &error);
    const viewer::HeatmapData *ensure_heatmap_data(std::string &error);

    const SessionStats &stats() const { return stats_; }
    void reset_stats() { stats_ = SessionStats{}; }

    // Selection inside the current Group.
    bool select_entry(const std::string &path, std::string &error);
    void clear_selection();
    const std::string &selection_path() const { return selection_path_; }
    const core::ObjectEntry *selected_entry() const;

    void set_filter(const std::string &filter);
    const std::string &filter() const { return filter_; }
    void set_sort_mode(GroupSortMode mode) { sort_mode_ = mode; }
    GroupSortMode sort_mode() const { return sort_mode_; }
    const auto &visible_entries() { return visible_rows_.get(current_listing_, filter_, sort_mode_); }

    const std::shared_ptr<core::GroupListing> &current_listing() const {
        return current_listing_;
    }
    const core::ObjectDescription &current_description() const { return current_description_; }
    const std::shared_ptr<DatasetViewState> &dataset_view() const { return dataset_view_; }

    // Listing cache (used by the navigation tree).
    std::shared_ptr<core::GroupListing> find_cached_listing(const std::string &path) const;
    std::shared_ptr<core::GroupListing> load_listing(const std::string &path, std::string &error);

    // Navigation tree state.
    const std::unordered_map<std::string, TreeNodeState> &tree_nodes() const {
        return tree_nodes_;
    }
    TreeNodeState *find_tree_node(const std::string &path);
    void toggle_tree_node(const std::string &path);
    void ensure_tree_children(const std::string &path);
    void sync_tree_to_location();

    // Bounded previews. `on_demand` bypasses per-frame automatic budgets.
    void begin_ui_frame();
    viewer::ObjectPreview preview_for_entry(const core::ObjectEntry &entry, bool on_demand);
    viewer::ObjectPreview preview_for_location(bool on_demand);
    viewer::ObjectPreview preview_for_dataset_info(const std::string &path,
                                                   const std::shared_ptr<core::DatasetInfo> &info,
                                                   bool on_demand);

    // Attributes of an object (cached metadata).
    const AttributeState &ensure_attributes(const std::string &object_path);
    viewer::ObjectPreview attribute_preview(const std::string &object_path,
                                            const core::AttributeInfo &attr, bool on_demand);

    // Cached data reads. Entries remain valid until evicted by later reads.
    const ReadCacheEntry &read_dataset_cached(const std::string &path,
                                              const core::DataSelection &selection,
                                              const core::ReadLimits &limits);
    const ReadCacheEntry &read_attribute_cached(const std::string &object_path,
                                                const std::string &attribute_name,
                                                const core::ReadLimits &limits);
    const ReadCacheEntry &read_compound_dataset_cached(const std::string &path,
                                                       const core::CompoundSelection &selection,
                                                       const core::ReadLimits &limits);
    const ReadCacheEntry &read_compound_attribute_cached(
        const std::string &object_path, const std::string &attribute_name,
        const core::CompoundSelection &selection, const core::ReadLimits &limits);
    const ReadCacheEntry &read_array_dataset_cached(const std::string &path,
                                                    const core::DataSelection &selection,
                                                    const core::ReadLimits &limits);
    const ReadCacheEntry &read_array_attribute_cached(const std::string &object_path,
                                                      const std::string &attribute_name,
                                                      const core::ReadLimits &limits);

private:
    FileSession(std::unique_ptr<core::File> file, std::string file_path,
                std::string display_name, int id, const viewer::AppSettings &settings);

    bool initialize(std::string &error);
    bool apply_location(const Location &location, const HistoryEntry *entry, std::string &error);
    void revalidate_dataset_view(DatasetViewState &view, const std::string &path);
    bool commit_new_location(const Location &location, std::string &error);
    std::shared_ptr<DatasetViewState> prepare_dataset_view(
        const std::shared_ptr<core::DatasetInfo> &info, const std::string &path);
    viewer::ObjectPreview build_preview_for_entry(const core::ObjectEntry &entry, bool on_demand);
    viewer::ObjectPreview compute_dataset_preview(const std::string &path,
                                                  const std::shared_ptr<core::DatasetInfo> &info,
                                                  bool on_demand);
    void trim_listing_cache();
    void put_listing_cache(const std::string &path, std::shared_ptr<core::GroupListing> listing);
    void put_preview_cache(const std::string &path, const viewer::ObjectPreview &preview);
    bool find_entry(const std::string &path, const core::ObjectEntry *&out) const;
    void invalidate_group_refresh(const std::string &root);
    void invalidate_object_caches(const std::string &path);
    void invalidate_attribute_caches(const std::string &object_path);
    void touch_dataset_view_lru(const std::string &path);
    void erase_dataset_view(const std::string &path);
    void evict_dataset_views(const std::string &protected_path);
    bool reload_parent_listing_after_object_refresh(const std::string &object_path,
                                                   std::string &error);
    bool can_spend_auto_preview_bytes(uint64_t estimate) const;
    void spend_auto_preview(uint64_t bytes);
    bool can_spend_auto_attribute_bytes(uint64_t estimate) const;
    void spend_auto_attribute(uint64_t bytes);
    const ReadCacheEntry &store_read_cache(const std::string &store_key, ReadCacheEntry entry);
    void evict_read_cache(const std::string &protected_key);
    const PlotCacheEntry &store_plot_cache(const std::string &key, const std::string &path,
                                           viewer::PlotData data);
    void evict_plot_cache(const std::string &protected_key);
    void invalidate_plot_caches_for_path(const std::string &path);
    viewer::PlotData compute_plot_data(const std::string &path,
                                       const core::DatasetInfo &info,
                                       const viewer::PlotViewState &state,
                                       const viewer::PlotPlan &plan);
    const HeatmapCacheEntry &store_heatmap_cache(const std::string &key,
                                                 const std::string &path,
                                                 viewer::HeatmapData data);
    void evict_heatmap_cache(const std::string &protected_key);
    void invalidate_heatmap_caches_for_path(const std::string &path);
    viewer::HeatmapData compute_heatmap_data(const std::string &path,
                                             const core::DatasetInfo &info,
                                             const viewer::RangeViewState &range,
                                             const viewer::HeatmapPlan &plan);

    int id_ = 0;
    viewer::AppSettings settings_;
    std::unique_ptr<core::File> file_;
    std::string file_path_;
    std::string display_name_;

    Location location_;
    std::vector<HistoryEntry> history_;
    size_t history_index_ = 0;
    std::string selection_path_;
    std::string filter_;
    GroupRows visible_rows_;
    GroupSortMode sort_mode_ = GroupSortMode::KindThenName;

    std::shared_ptr<core::GroupListing> current_listing_;
    core::ObjectDescription current_description_;
    std::shared_ptr<DatasetViewState> dataset_view_;

    // Listing cache (small LRU).
    std::unordered_map<std::string, std::shared_ptr<core::GroupListing>> listing_cache_;
    std::list<std::string> listing_lru_;
    std::unordered_map<std::string, std::shared_ptr<DatasetViewState>> dataset_views_;
    std::list<std::string> dataset_view_lru_; // front = most recently used

    std::unordered_map<std::string, TreeNodeState> tree_nodes_;
    std::unordered_map<std::string, PreviewCacheEntry> preview_cache_;
    std::unordered_map<std::string, AttributePreviewCacheEntry> attribute_preview_cache_;
    std::unordered_map<std::string, AttributeState> attribute_states_;
    std::unordered_map<std::string, viewer::CompoundViewState> compound_attr_views_;
    std::unordered_map<std::string, viewer::ArrayAttributeViewState> array_attr_views_;
    SessionStats stats_;

    // Data read cache.
    std::unordered_map<std::string, ReadCacheEntry> read_cache_;
    uint64_t read_cache_bytes_ = 0;
    uint64_t read_cache_stamp_ = 0;

    // Prepared plot data cache (separate from raw read cache and bounded by
    // PlotSettings).
    std::unordered_map<std::string, PlotCacheEntry> plot_cache_;
    uint64_t plot_cache_bytes_ = 0;
    uint64_t plot_cache_stamp_ = 0;

    // Prepared heatmap data cache (separate from raw read cache and bounded
    // by PlotSettings cache budgets).
    std::unordered_map<std::string, HeatmapCacheEntry> heatmap_cache_;
    uint64_t heatmap_cache_bytes_ = 0;
    uint64_t heatmap_cache_stamp_ = 0;

    // Per-frame automatic preview budgets.
    int frame_auto_previews_ = 0;
    uint64_t frame_auto_preview_bytes_ = 0;
    int frame_auto_attributes_ = 0;
    uint64_t frame_auto_attribute_bytes_ = 0;
};

} // namespace h5b::doc
