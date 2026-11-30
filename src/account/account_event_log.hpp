#pragma once
#include "account/account_event.hpp"
#include <span>
#include <vector>

class AccountEventLog {
public:
    void record(const AccountEvent& event) { events_.push_back(event); }
    std::span<const AccountEvent> events() const noexcept { return events_; }
private:
    std::vector<AccountEvent> events_;
};
