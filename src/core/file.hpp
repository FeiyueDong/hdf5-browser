#pragma once

#include "core/model.hpp"
#include "core/result.hpp"

#include <memory>
#include <string>

namespace h5b::core {

// Read-only HDF5 file session. All object access goes through a controlled
// resolver that never follows external links and blocks cycles/unsafe reads.
class File {
public:
    File(File &&) noexcept;
    File &operator=(File &&) noexcept;
    ~File();

    File(const File &) = delete;
    File &operator=(const File &) = delete;

    // Opens `utf8_path` read-only. The path is a local file system path in
    // UTF-8; conversion to the platform encoding expected by HDF5 happens here.
    static Result<File> open_readonly(const std::string &utf8_path);

    const std::string &path() const;
    uint64_t file_size() const;
    bool file_size_known() const;

    // Compares two object identities within this file session using the HDF5
    // token comparison routine.
    bool same_identity(const ObjectIdentity &a, const ObjectIdentity &b) const;

    // Direct children of a group. Does not recurse; follows internal soft
    // links in a bounded manner to describe direct children.
    Result<GroupListing> list_group(const std::string &path) const;

    // Describes a Group, Dataset or named datatype.
    Result<ObjectDescription> describe(const std::string &path) const;

    // Attributes attached to an object at `object_path`.
    Result<AttributeList> list_attributes(const std::string &object_path) const;

    // Reads a dataset selection. Never loads more than `limits` allows.
    Result<DataRead> read_dataset(const std::string &path, const DataSelection &selection,
                                  const ReadLimits &limits) const;

    // Reads one attribute value. Attribute reads are always full-value reads.
    Result<DataRead> read_attribute(const std::string &object_path,
                                    const std::string &attribute_name,
                                    const ReadLimits &limits) const;

    // Reads selected top-level members of a Compound Dataset or Attribute with
    // one H5Dread/H5Aread through a temporary memory Compound type. Scalar and
    // Rank 1 Datasets are supported; Rank 2+ Datasets and Attributes return
    // Unsupported (structure metadata only). All member offsets/layouts are
    // converted by HDF5 by member name, never by reinterpreting file bytes.
    Result<CompoundRead> read_compound(const std::string &path,
                                       const CompoundSelection &selection,
                                       const ReadLimits &limits) const;
    Result<CompoundRead> read_compound_attribute(const std::string &object_path,
                                                 const std::string &attribute_name,
                                                 const CompoundSelection &selection,
                                                 const ReadLimits &limits) const;

private:
    struct Impl;
    explicit File(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace h5b::core
