#pragma once

#include <compare>
#include <cstddef>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

// Caller-assigned identity, independent of execution order or worker process.
class CandidateId {
public:
    explicit CandidateId(std::string value) : value_(std::move(value)) {
        if (value_.empty()) {
            throw std::invalid_argument("CandidateId must not be empty");
        }
    }

    const std::string& value() const noexcept { return value_; }

    friend bool operator==(const CandidateId&, const CandidateId&) noexcept = default;
    friend auto operator<=>(const CandidateId&, const CandidateId&) noexcept = default;

private:
    std::string value_;
};

template <>
struct std::hash<CandidateId> {
    std::size_t operator()(const CandidateId& id) const noexcept {
        return std::hash<std::string>{}(id.value());
    }
};
