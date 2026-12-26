#pragma once

#include <utility>
#include <optional>
#include <string>

namespace h5b::core {

template <typename T>
class Result {
public:
    static Result success(T value) {
        Result result;
        result.value_.emplace(std::move(value));
        return result;
    }

    static Result failure(std::string error) {
        Result result;
        result.error_ = std::move(error);
        return result;
    }

    bool ok() const { return value_.has_value(); }
    explicit operator bool() const { return ok(); }

    T &value() { return *value_; }
    const T &value() const { return *value_; }
    T take() { return std::move(*value_); }

    const std::string &error() const { return error_; }

private:
    Result() = default;
    std::optional<T> value_;
    std::string error_;
};

} // namespace h5b::core
