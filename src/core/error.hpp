#pragma once

#include <string>

namespace h5b::core {

// Initializes the HDF5 library once: silences the default error stack printer,
// installs a compact thread-local error collector, and disables dynamic plugin
// loading (filters/VOL/VFD) so untrusted files cannot cause library loading.
void ensure_hdf5_initialized();

// Version string reported by the linked HDF5 library, e.g. "2.3.1".
const std::string &hdf5_version_string();

// Clears the per-thread captured HDF5 error records. Call before an operation.
void clear_hdf5_errors();

// Returns a concise description of the last captured HDF5 error stack (empty if
// no error was recorded). The collector is cleared afterwards.
std::string take_hdf5_error();

// Peeks without clearing.
std::string peek_hdf5_error();

// Convenience: returns `fallback` if no HDF5 error was captured, otherwise
// "fallback（details）".
std::string hdf5_error_or(const std::string &fallback);

} // namespace h5b::core
