#pragma once

#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

// Fixed storage: T must be default-constructible and move-assignable. Only
// container storage is allocation-free after construction (T may allocate).
// Iteration is read-only and chronological; mutation invalidates iterators.
template<typename T>
class RingBuffer {
public:
    explicit RingBuffer(std::size_t capacity) : data_(checkedCapacity(capacity)) {}

    void push(T value) {
        if (full()) {
            data_[head_] = std::move(value);
            head_ = head_ + 1 == capacity() ? 0 : head_ + 1;
        } else {
            data_[physicalIndex(size_)] = std::move(value);
            ++size_;
        }
    }

    const T& at(std::size_t offset) const {
        if (offset >= size_) throw std::out_of_range("RingBuffer offset out of range");
        return data_[physicalIndex(offset)];
    }
    const T& oldest() const { return at(0); }
    const T& newest() const {
        if (empty()) throw std::out_of_range("RingBuffer is empty");
        return at(size_ - 1);
    }
    bool empty() const noexcept { return size_ == 0; }
    bool full() const noexcept { return size_ == capacity(); }
    std::size_t size() const noexcept { return size_; }
    std::size_t capacity() const noexcept { return data_.size(); }
    void clear() noexcept { head_ = 0; size_ = 0; }

    class const_iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = const T*;
        using reference = const T&;
        const_iterator() = default;
        const_iterator(const RingBuffer* buffer, std::size_t offset) : buffer_(buffer), offset_(offset) {}
        reference operator*() const { return buffer_->at(offset_); }
        pointer operator->() const { return &**this; }
        const_iterator& operator++() { ++offset_; return *this; }
        const_iterator operator++(int) { auto old = *this; ++*this; return old; }
        friend bool operator==(const const_iterator&, const const_iterator&) = default;
    private:
        const RingBuffer* buffer_ = nullptr;
        std::size_t offset_ = 0;
    };
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, size_}; }

private:
    static std::size_t checkedCapacity(std::size_t capacity) {
        if (capacity == 0) throw std::invalid_argument("RingBuffer capacity must be positive");
        return capacity;
    }
    std::size_t physicalIndex(std::size_t offset) const noexcept {
        const auto remaining = capacity() - head_;
        return offset >= remaining ? offset - remaining : head_ + offset;
    }
    std::vector<T> data_;
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};
