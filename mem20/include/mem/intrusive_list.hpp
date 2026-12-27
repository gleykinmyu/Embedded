#pragma once

#include "detail/visit.hpp"

#include <cstddef>
#include <iterator>
#include <type_traits>

namespace mem {

template<class T>
class IntrusiveList;

// One hook per object. Detached nodes have two null links.
class ListNode {
public:
    ListNode() noexcept = default;
    ~ListNode() noexcept { unlink(); }

    ListNode(const ListNode&) = delete;
    ListNode& operator=(const ListNode&) = delete;
    ListNode(ListNode&&) = delete;
    ListNode& operator=(ListNode&&) = delete;

    [[nodiscard]] bool linked() const noexcept { return next_ != nullptr; }

private:
    template<class> friend class IntrusiveList;

    void unlink() noexcept
    {
        if (!linked())
            return;
        prev_->next_ = next_;
        next_->prev_ = prev_;
        next_ = prev_ = nullptr;
    }

    ListNode* next_{};
    ListNode* prev_{};
};

// Non-owning circular list. T may grant friendship for private ListNode inheritance.
template<class T>
class IntrusiveList {
    static_assert(std::is_base_of_v<ListNode, T> && !std::is_const_v<T>);

    static T* cast(ListNode* node) noexcept { return static_cast<T*>(node); }
    static const T* cast(const ListNode* node) noexcept { return static_cast<const T*>(node); }

    template<bool Const>
    class Iterator {
        friend class IntrusiveList;
        template<bool> friend class Iterator;
        using Node = std::conditional_t<Const, const ListNode, ListNode>;
        Node* node_{};

        explicit Iterator(Node* node) noexcept : node_(node) {}

    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using difference_type = std::ptrdiff_t;
        using value_type = T;
        using reference = std::conditional_t<Const, const T&, T&>;
        using pointer = std::conditional_t<Const, const T*, T*>;

        Iterator() noexcept = default;
        template<bool Other> requires (Const && !Other)
        Iterator(Iterator<Other> other) noexcept : node_(other.node_) {}

        reference operator*() const noexcept { return *cast(node_); }
        pointer operator->() const noexcept { return cast(node_); }
        Iterator& operator++() noexcept
        {
            node_ = node_->next_;
            return *this;
        }
        Iterator& operator--() noexcept
        {
            node_ = node_->prev_;
            return *this;
        }
        Iterator operator++(int) noexcept
        {
            auto old = *this;
            ++*this;
            return old;
        }
        Iterator operator--(int) noexcept
        {
            auto old = *this;
            --*this;
            return old;
        }
        bool operator==(const Iterator&) const = default;
    };

public:
    using value_type = T;
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    IntrusiveList() noexcept { reset(); }
    ~IntrusiveList() noexcept { clear(); }

    IntrusiveList(const IntrusiveList&) = delete;
    IntrusiveList& operator=(const IntrusiveList&) = delete;
    IntrusiveList(IntrusiveList&&) = delete;
    IntrusiveList& operator=(IntrusiveList&&) = delete;

    [[nodiscard]] bool empty() const noexcept { return sentinel_.next_ == &sentinel_; }

    [[nodiscard]] bool contains(const T& item) const noexcept
    {
        const ListNode& node = item;
        if (!node.linked())
            return false;
        for (auto* p = sentinel_.next_; p != &sentinel_; p = p->next_)
            if (p == &node)
                return true;
        return false;
    }

    [[nodiscard]] T* front() noexcept { return empty() ? nullptr : cast(sentinel_.next_); }
    [[nodiscard]] const T* front() const noexcept { return empty() ? nullptr : cast(sentinel_.next_); }
    [[nodiscard]] T* back() noexcept { return empty() ? nullptr : cast(sentinel_.prev_); }
    [[nodiscard]] const T* back() const noexcept { return empty() ? nullptr : cast(sentinel_.prev_); }

    [[nodiscard]] bool pushFront(T& item) noexcept { return insertBefore(*sentinel_.next_, item); }
    [[nodiscard]] bool pushBack(T& item) noexcept { return insertBefore(sentinel_, item); }

    T* popFront() noexcept { return pop(sentinel_.next_); }
    T* popBack() noexcept { return pop(sentinel_.prev_); }

    // O(N): an object may belong to another list.
    bool remove(T& item) noexcept
    {
        if (!contains(item))
            return false;
        static_cast<ListNode&>(item).unlink();
        return true;
    }

    // O(1): position must be a dereferenceable iterator into this list.
    iterator erase(iterator position) noexcept
    {
        auto* node = position.node_;
        ++position;
        node->unlink();
        return position;
    }

    void clear() noexcept
    {
        while (!empty())
            sentinel_.next_->unlink();
    }

    void spliceFront(IntrusiveList& source) noexcept { spliceBefore(*sentinel_.next_, source); }
    void spliceBack(IntrusiveList& source) noexcept { spliceBefore(sentinel_, source); }

    iterator begin() noexcept { return iterator{sentinel_.next_}; }
    iterator end() noexcept { return iterator{&sentinel_}; }
    const_iterator begin() const noexcept { return const_iterator{sentinel_.next_}; }
    const_iterator end() const noexcept { return const_iterator{&sentinel_}; }

    template<class Fn>
    void forEach(Fn&& fn) { visit(*this, fn); }
    template<class Fn>
    void forEach(Fn&& fn) const { visit(*this, fn); }

private:
    void reset() noexcept { sentinel_.next_ = sentinel_.prev_ = &sentinel_; }

    static void join(ListNode* left, ListNode* right) noexcept
    {
        left->next_ = right;
        right->prev_ = left;
    }

    static bool insertBefore(ListNode& pos, ListNode& node) noexcept
    {
        if (node.linked())
            return false;
        join(pos.prev_, &node);
        join(&node, &pos);
        return true;
    }

    T* pop(ListNode* node) noexcept
    {
        if (node == &sentinel_)
            return nullptr;
        node->unlink();
        return cast(node);
    }

    void spliceBefore(ListNode& pos, IntrusiveList& source) noexcept
    {
        if (&source == this || source.empty())
            return;
        join(pos.prev_, source.sentinel_.next_);
        join(source.sentinel_.prev_, &pos);
        source.reset();
    }

    template<class Self, class Fn>
    static void visit(Self& self, Fn& fn)
    {
        for (auto it = self.begin(); it != self.end();) {
            // Only the current node may leave this list during the callback.
            auto current = it++;
            if (detail::visit(fn, *current))
                break;
        }
    }

    ListNode sentinel_;
};

} // namespace mem
