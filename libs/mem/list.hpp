/**
 * @file mem/list.hpp
 * @brief mem::ListNode / List — навязчивый двусвязный список (sentinel).
 *
 * Память элементов — у владельца; список держит только sentinel.
 * Элемент одновременно — не более чем в одном списке (linked()).
 * Узел = два указателя; вне списка оба nullptr.
 * ~ListNode отцепляет себя (порядок уничтожения list/элемент не важен).
 *
 *   struct Job : mem::ListNode { ... };
 *   mem::List<Job> jobs;
 *   jobs.pushBack(job);
 *   job.unlink();                     // снять элемент, O(1)
 *
 * Вставка и takeAll — доверенные операции: узел свободен, получатель takeAll пуст.
 * Нарушение предусловия ловит assert. Обход — forEach.
 * true из callback останавливает обход. Текущий элемент можно снять.
 * Sentinel наружу не отдаётся.
 */

#pragma once

#include <cassert>
#include <type_traits>

#include "mem/visit.hpp"

namespace mem {

template <typename T>
class List;

/** База элемента списка. Копирование запрещено (адрес — идентичность). */
class ListNode {
public:
    ListNode() noexcept = default;

    /** Снять себя из списка, если ещё в нём (безопасный порядок уничтожения). */
    ~ListNode() noexcept { unlink(); }

    ListNode(const ListNode&) = delete;
    ListNode& operator=(const ListNode&) = delete;

    /** Элемент сейчас в каком-то списке. */
    [[nodiscard]] bool linked() const noexcept { return _next != nullptr; }

    /** O(1). Повторный вызов для уже снятого узла ничего не делает. */
    void unlink() noexcept
    {
        if (_next == nullptr) {
            assert(_prev == nullptr);
            return;
        }
        assert(_prev != nullptr);
        _prev->_next = _next;
        _next->_prev = _prev;
        _next = nullptr;
        _prev = nullptr;
    }

private:
    template <typename T>
    friend class List;

    /** Вставить этот свободный узел перед связанным @a pos. */
    void linkBefore(ListNode& pos) noexcept
    {
        assert(!linked());
        assert(_prev == nullptr);
        assert(pos.linked());
        assert(pos._prev != nullptr);
        _next = &pos;
        _prev = pos._prev;
        pos._prev->_next = this;
        pos._prev = this;
    }

    ListNode* _next = nullptr;
    ListNode* _prev = nullptr;
};

template <typename T>
class List {
    static_assert(std::is_base_of_v<ListNode, T>, "List: T must derive from ListNode");

public:
    using value_type = T;

    List() noexcept { resetSentinel(); }
    ~List() noexcept { clear(); }

    List(const List&) = delete;
    List& operator=(const List&) = delete;

    [[nodiscard]] bool empty() const noexcept { return _sen._next == &_sen; }

    [[nodiscard]] T* front() noexcept
    {
        return empty() ? nullptr : cast(_sen._next);
    }
    [[nodiscard]] const T* front() const noexcept
    {
        return empty() ? nullptr : cast(_sen._next);
    }
    [[nodiscard]] T* back() noexcept
    {
        return empty() ? nullptr : cast(_sen._prev);
    }
    [[nodiscard]] const T* back() const noexcept
    {
        return empty() ? nullptr : cast(_sen._prev);
    }

    /** O(1). Предусловие: @a item свободен. */
    void pushBack(T& item) noexcept
    {
        static_cast<ListNode&>(item).linkBefore(_sen);
    }

    /** O(1). Предусловие: @a item свободен. */
    void pushFront(T& item) noexcept
    {
        static_cast<ListNode&>(item).linkBefore(*_sen._next);
    }

    /**
     * O(1). Вставить @a item перед @a pos.
     * Предусловие: @a item свободен, @a pos принадлежит этому списку.
     * Принадлежность позиции проверяется только в Debug.
     */
    void insertBefore(T& pos, T& item) noexcept
    {
        assert(contains(pos));
        static_cast<ListNode&>(item).linkBefore(static_cast<ListNode&>(pos));
    }

    /** O(1). @return снятый элемент или nullptr. */
    T* popFront() noexcept
    {
        if (empty()) {
            return nullptr;
        }
        ListNode* const n = _sen._next;
        n->unlink();
        return cast(n);
    }

    /**
     * O(1). Перенести всю цепочку из @a source в этот пустой список.
     * Предусловие: это другой список и он пуст. Пустой source допустим.
     */
    void takeAll(List& source) noexcept
    {
        assert(this != &source);
        assert(empty());
        if (source.empty()) {
            return;
        }
        _sen._next = source._sen._next;
        _sen._prev = source._sen._prev;
        _sen._next->_prev = &_sen;
        _sen._prev->_next = &_sen;
        source.resetSentinel();
    }

    /** O(n). */
    [[nodiscard]] bool contains(const T& item) const noexcept
    {
        return containsNode(static_cast<const ListNode&>(item));
    }

    /** Снять все элементы (их память не трогается). */
    void clear() noexcept
    {
        while (popFront() != nullptr) {
        }
    }

    /**
     * Обход: fn(T&). Если fn → bool, true — остановить.
     * Текущий элемент можно снять (unlink / popFront) внутри fn.
     * Снимать / перекладывать другие элементы нельзя: обход оборвётся или уйдёт в чужой список.
     */
    template <typename Fn>
    void forEach(Fn&& fn)
    {
        each(*this, fn);
    }

    template <typename Fn>
    void forEach(Fn&& fn) const
    {
        each(*this, fn);
    }

private:
    void resetSentinel() noexcept
    {
        _sen._next = &_sen;
        _sen._prev = &_sen;
    }

    [[nodiscard]] bool containsNode(const ListNode& n) const noexcept
    {
        if (!n.linked()) {
            return false;
        }
        for (const ListNode* p = _sen._next; p != &_sen; p = p->_next) {
            if (p == &n) {
                return true;
            }
        }
        return false;
    }

    template <typename Self, typename Fn>
    static void each(Self& self, Fn& fn)
    {
        using E = std::conditional_t<std::is_const_v<Self>, const T, T>;
        ListNode* p = self._sen._next;
        while (p != &self._sen) {
            ListNode* const next = p->_next;
            E& e = *cast(p);
            if (detail::visit(fn, e)) {
                return;
            }
            p = next;
        }
    }

    [[nodiscard]] static T* cast(ListNode* n) noexcept { return static_cast<T*>(n); }
    [[nodiscard]] static const T* cast(const ListNode* n) noexcept
    {
        return static_cast<const T*>(n);
    }

    ListNode _sen;
};

namespace detail {
struct ListSizeProbe : ListNode {};
}

static_assert(!std::is_polymorphic<ListNode>::value, "ListNode");
static_assert(sizeof(ListNode) == 2u * sizeof(void*), "ListNode: next + prev");
static_assert(sizeof(List<detail::ListSizeProbe>) == sizeof(ListNode), "List is a sentinel");

} // namespace mem
