#pragma once

#include <hdf5.h>

#include <utility>

namespace h5b::core {

// Move-only RAII wrapper for an owned HDF5 identifier. The close function is
// part of the type, so a handle can never be closed with the wrong routine.
template <herr_t (*CloseFn)(hid_t)>
class OwnedHandle {
public:
    OwnedHandle() = default;
    explicit OwnedHandle(hid_t id) : id_(id) {}

    ~OwnedHandle() { reset(); }

    OwnedHandle(const OwnedHandle &) = delete;
    OwnedHandle &operator=(const OwnedHandle &) = delete;

    OwnedHandle(OwnedHandle &&other) noexcept : id_(other.id_) { other.id_ = -1; }

    OwnedHandle &operator=(OwnedHandle &&other) noexcept {
        if (this != &other) {
            reset();
            id_ = other.id_;
            other.id_ = -1;
        }
        return *this;
    }

    void reset(hid_t id = -1) {
        if (id_ >= 0) {
            (void)CloseFn(id_);
        }
        id_ = id;
    }

    hid_t release() {
        const hid_t id = id_;
        id_ = -1;
        return id;
    }

    hid_t get() const { return id_; }
    bool valid() const { return id_ >= 0; }
    explicit operator bool() const { return id_ >= 0; }

private:
    hid_t id_ = -1;
};

using FileHandle = OwnedHandle<H5Fclose>;
using GroupHandle = OwnedHandle<H5Gclose>;
using DatasetHandle = OwnedHandle<H5Dclose>;
using DatatypeHandle = OwnedHandle<H5Tclose>;
using DataspaceHandle = OwnedHandle<H5Sclose>;
using PlistHandle = OwnedHandle<H5Pclose>;
using AttributeHandle = OwnedHandle<H5Aclose>;

} // namespace h5b::core
