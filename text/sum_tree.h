#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace text {

// A monoid: S{} is the identity and + is associative, neither of which the compiler can check.
// == lets check_invariants compare a stored summary with a recomputed one.
template <typename S>
concept Summary = std::default_initializable<S> && std::equality_comparable<S> &&
                  requires(const S& a, const S& b) {
                      { a + b } -> std::same_as<S>;
                  };

// An item that measures itself: summary() returns its Summary by value.
template <typename Item>
concept Measured = requires(const Item& item) {
    { item.summary() } -> Summary;
};

// A B+ tree over a sequence. Each entry measures one item (in a leaf) or one
// child subtree. The extra slot lets an insertion overflow before it splits.
// Pass void for CacheEntry when the tree only needs item summaries.
template <Measured Item, int min_degree, typename CacheEntry>
class SumTree {
    static_assert(min_degree >= 2);
    static constexpr int capacity = 2 * min_degree;
    static constexpr bool has_cache = !std::is_void_v<CacheEntry>;
    using Cache = std::
        conditional_t<has_cache, std::vector<std::array<CacheEntry, capacity>>, std::monostate>;

public:
    using S = decltype(std::declval<const Item&>().summary());

    struct Node {
        Node* parent = nullptr;
        int parent_slot = 0;
        bool leaf = true;
        int count = 0;
        std::array<S, capacity> summaries;
        std::array<Item, capacity> items;
        std::array<std::unique_ptr<Node>, capacity> children;

        // Optional derived data. Rope keeps one array per view here. An edit invalidates its slot
        // and the slot for its subtree in each ancestor. Cached measurements travel with their
        // entries when nodes rebalance.
        [[no_unique_address]] mutable Cache cache;

        S total() const {
            S result{};
            for (int i = 0; i < count; ++i) result = result + summaries[i];
            return result;
        }

        void set_child(int slot, std::unique_ptr<Node> child) {
            child->parent = this;
            child->parent_slot = slot;
            children[slot] = std::move(child);
        }

        void invalidate(int slot) {
            if constexpr (has_cache) {
                for (auto& entries : cache) entries[slot] = {};
            }
        }

        void move_entry(int to, Node& source, int from) {
            if constexpr (has_cache) {
                for (size_t k = 0; k < cache.size(); ++k) {
                    cache[k][to] =
                        k < source.cache.size() ? std::move(source.cache[k][from]) : CacheEntry{};
                }
            }
            summaries[to] = source.summaries[from];
            if (leaf) {
                items[to] = std::move(source.items[from]);
            } else {
                set_child(to, std::move(source.children[from]));
            }
        }

        void open_slots(int at, int amount) {
            for (int i = count; i > at; --i) move_entry(i - 1 + amount, *this, i - 1);
            for (int i = at; i < at + amount; ++i) invalidate(i);
            count += amount;
        }

        void erase_slot(int at) {
            --count;
            for (int i = at; i < count; ++i) move_entry(i, *this, i + 1);
            if (leaf) {
                items[count] = {};
            } else {
                children[count].reset();
            }
        }
    };

    // start() is the summary before this item. end() has a null leaf and the summary of the whole
    // sequence. Structural edits invalidate iterators.
    class iterator {
    public:
        using value_type = Item;
        using difference_type = std::ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;

        iterator() = default;
        const S& start() const { return start_; }
        const Item& operator*() const { return node_->items[slot_]; }
        const Item* operator->() const { return &**this; }
        const auto& cached(size_t view) const
            requires has_cache
        {
            return node_->cache[view][slot_];
        }

        iterator& operator++() {
            start_ = start_ + node_->summaries[slot_];
            ++slot_;
            if (slot_ == node_->count) next_leaf();
            return *this;
        }
        iterator operator++(int) {
            iterator old = *this;
            ++*this;
            return old;
        }
        bool operator==(const iterator& other) const {
            return node_ == other.node_ && slot_ == other.slot_;
        }

    private:
        friend class SumTree;
        iterator(Node* leaf, int slot, S start) : node_(leaf), slot_(slot), start_(start) {}

        void next_leaf() {
            Node* child = node_;
            slot_ = 0;
            while (Node* parent = child->parent) {
                if (child->parent_slot + 1 < parent->count) {
                    node_ = parent->children[child->parent_slot + 1].get();
                    while (!node_->leaf) node_ = node_->children[0].get();
                    return;
                }
                child = parent;
            }
            node_ = nullptr;
        }

        Node* node_ = nullptr;
        int slot_ = 0;
        S start_{};
    };
    using const_iterator = iterator;

    SumTree() : root_{std::make_unique<Node>()} {}
    explicit SumTree(std::unique_ptr<Node> root)
        : root_{std::move(root)}, summary_{root_->total()} {
        link_children(*root_);
    }

    // Pack each level as evenly as possible. Only the root may be underfull.
    explicit SumTree(std::vector<Item> items) {
        std::vector<std::unique_ptr<Node>> level;
        size_t next = 0;
        for (size_t left = nodes_for(items.size()); left > 0; --left) {
            auto node = std::make_unique<Node>();
            node->count = static_cast<int>((items.size() - next) / left);
            for (int i = 0; i < node->count; ++i, ++next) {
                node->summaries[i] = items[next].summary();
                node->items[i] = std::move(items[next]);
            }
            level.push_back(std::move(node));
        }
        while (level.size() > 1) {
            std::vector<std::unique_ptr<Node>> parents;
            next = 0;
            for (size_t left = nodes_for(level.size()); left > 0; --left) {
                auto node = std::make_unique<Node>();
                node->leaf = false;
                node->count = static_cast<int>((level.size() - next) / left);
                for (int i = 0; i < node->count; ++i, ++next) {
                    node->summaries[i] = level[next]->total();
                    node->set_child(i, std::move(level[next]));
                }
                parents.push_back(std::move(node));
            }
            level = std::move(parents);
        }
        root_ = std::move(level.front());
        summary_ = root_->total();
    }

    bool empty() const { return root_->count == 0; }
    S summary() const { return summary_; }
    const Node* root() const { return root_.get(); }

    iterator begin() const {
        if (empty()) return end();
        Node* node = root_.get();
        while (!node->leaf) node = node->children[0].get();
        return {node, 0, {}};
    }
    iterator end() const { return {nullptr, 0, summary_}; }

    // The first item whose inclusive prefix satisfies the monotone predicate.
    template <std::predicate<const S&> Pred>
    iterator seek(Pred pred) const {
        Node* node = root_.get();
        S prefix{};
        while (true) {
            int i = 0;
            for (; i < node->count; ++i) {
                S through = prefix + node->summaries[i];
                if (pred(through)) break;
                prefix = through;
            }
            if (i == node->count) return end();
            if (node->leaf) return {node, i, prefix};
            node = node->children[i].get();
        }
    }

    // Insert before the position. A single insert returns the inserted item,
    // a range insert returns the item following the range.
    iterator insert(iterator at, Item item) {
        if (!at.node_) at = append_position();
        Node& leaf = *at.node_;
        leaf.open_slots(at.slot_, 1);
        leaf.summaries[at.slot_] = item.summary();
        leaf.items[at.slot_] = std::move(item);
        finish_insert(leaf, at);
        return at;
    }
    iterator push_back(Item item) { return insert(end(), std::move(item)); }

    template <std::forward_iterator It>
    iterator insert(iterator at, It first, It last) {
        while (first != last) {
            if (!at.node_) at = append_position();
            Node& leaf = *at.node_;
            It stop = std::ranges::next(first, capacity - leaf.count, last);
            int count = static_cast<int>(std::distance(first, stop));
            leaf.open_slots(at.slot_, count);
            for (; first != stop; ++first, ++at.slot_) {
                leaf.items[at.slot_] = *first;
                leaf.summaries[at.slot_] = leaf.items[at.slot_].summary();
                at.start_ = at.start_ + leaf.summaries[at.slot_];
            }
            finish_insert(leaf, at);
            if (at.slot_ == at.node_->count) at.next_leaf();
        }
        return at;
    }

    // The iterator at the replaced item remains valid. Later prefixes may change.
    void replace(const iterator& at, Item item) {
        Node& leaf = *at.node_;
        leaf.summaries[at.slot_] = item.summary();
        leaf.items[at.slot_] = std::move(item);
        leaf.invalidate(at.slot_);
        refresh(leaf);
    }

    // Return the successor, tracking its leaf slot as entries are redistributed.
    iterator erase(iterator at) {
        Node* node = at.node_;
        node->erase_slot(at.slot_);
        while (node->parent && node->count < min_degree) {
            Node* parent = node->parent;
            int i = std::max(0, node->parent_slot - 1);
            Node& left = *parent->children[i];
            Node& right = *parent->children[i + 1];
            if (&left != node && left.count > min_degree) {
                right.open_slots(0, 1);
                right.move_entry(0, left, left.count - 1);
                left.erase_slot(left.count - 1);
                if (at.node_ == &right) ++at.slot_;
            } else if (&right != node && right.count > min_degree) {
                left.open_slots(left.count, 1);
                left.move_entry(left.count - 1, right, 0);
                right.erase_slot(0);
            } else {
                if (at.node_ == &right) {
                    at.node_ = &left;
                    at.slot_ += left.count;
                }
                int join = left.count;
                left.open_slots(join, right.count);
                for (int j = 0; j < right.count; ++j) left.move_entry(join + j, right, j);
                parent->summaries[i] = left.total();
                parent->invalidate(i);
                parent->erase_slot(i + 1);
                node = parent;
                continue;
            }
            parent->invalidate(i);
            parent->invalidate(i + 1);
            parent->summaries[i] = left.total();
            parent->summaries[i + 1] = right.total();
            node = parent;
            break;
        }
        if (!root_->leaf && root_->count == 1) {
            auto child = std::move(root_->children[0]);
            child->parent = nullptr;
            child->parent_slot = 0;
            root_ = std::move(child);
            node = root_.get();
        }
        refresh(*node);
        if (at.slot_ == at.node_->count) at.next_leaf();
        return at;
    }

    std::vector<Item> items() const { return {begin(), end()}; }
    bool check_invariants() const {
        return !root_->parent && check_subtree(*root_) >= 0 && root_->total() == summary_;
    }

private:
    static size_t nodes_for(size_t entries) {
        return entries == 0 ? 1 : 1 + (entries - 1) / (capacity - 1);
    }

    // Adopt the child links of a hand-built tree.
    static void link_children(Node& node) {
        if (node.leaf) return;
        for (int i = 0; i < node.count; ++i) {
            if (Node* child = node.children[i].get()) {
                child->parent = &node;
                child->parent_slot = i;
                link_children(*child);
            }
        }
    }

    iterator append_position() const {
        Node* node = root_.get();
        while (!node->leaf) node = node->children[node->count - 1].get();
        return {node, node->count, summary_};
    }

    void refresh(Node& edited) {
        Node* node = &edited;
        while (Node* parent = node->parent) {
            parent->summaries[node->parent_slot] = node->total();
            parent->invalidate(node->parent_slot);
            node = parent;
        }
        summary_ = node->total();
    }

    void finish_insert(Node& leaf, iterator& at) {
        Node* node = &leaf;
        while (node->count == capacity) {
            auto right = std::make_unique<Node>();
            right->leaf = node->leaf;
            if constexpr (has_cache) right->cache.resize(node->cache.size());
            right->count = min_degree;
            for (int i = 0; i < min_degree; ++i) right->move_entry(i, *node, min_degree + i);
            node->count = min_degree;
            if (at.node_ == node && at.slot_ >= min_degree) {
                at.node_ = right.get();
                at.slot_ -= min_degree;
            }
            if (!node->parent) {
                auto root = std::make_unique<Node>();
                root->leaf = false;
                root->count = 1;
                root->set_child(0, std::move(root_));
                root_ = std::move(root);
            }
            Node* parent = node->parent;
            int i = node->parent_slot;
            parent->open_slots(i + 1, 1);
            parent->invalidate(i);
            parent->summaries[i] = node->total();
            parent->summaries[i + 1] = right->total();
            parent->set_child(i + 1, std::move(right));
            node = parent;
        }
        refresh(*node);
    }

    // Return the common leaf depth, or -1 for an invalid subtree.
    static int check_subtree(const Node& node) {
        int minimum = node.parent ? min_degree : (node.leaf ? 0 : 2);
        if (node.count < minimum || node.count >= capacity) return -1;
        int height = 0;
        for (int i = 0; i < node.count; ++i) {
            if (node.leaf) {
                if (node.summaries[i] != node.items[i].summary()) return -1;
            } else {
                const Node* child = node.children[i].get();
                if (!child || child->parent != &node || child->parent_slot != i) return -1;
                int depth = check_subtree(*child);
                if (depth < 0 || (i > 0 && depth + 1 != height)) return -1;
                if (node.summaries[i] != child->total()) return -1;
                height = depth + 1;
            }
        }
        for (int i = node.leaf ? 0 : node.count; i < capacity; ++i) {
            if (node.children[i]) return -1;
        }
        return height;
    }

    std::unique_ptr<Node> root_;
    S summary_{};
};

}  // namespace text

// Prints the tree's shape, one node per line indented by depth, for std::println("{}", tree): a
// nonleaf node's entries are its children's summaries, a leaf's are its items, and both print
// through their own std::formatter. The empty tree prints as its empty root leaf, leaf [].
template <text::Measured Item, int min_degree, typename CacheEntry>
    requires std::formattable<Item, char> &&
             std::formattable<typename text::SumTree<Item, min_degree, CacheEntry>::S, char>
struct std::formatter<text::SumTree<Item, min_degree, CacheEntry>, char> {
    constexpr auto parse(std::format_parse_context& ctx) { return ctx.begin(); }

    auto format(const text::SumTree<Item, min_degree, CacheEntry>& tree, auto& ctx) const {
        return write(*tree.root(), 0, ctx.out());
    }

private:
    using Node = typename text::SumTree<Item, min_degree, CacheEntry>::Node;

    template <typename Out>
    static Out write(const Node& x, int depth, Out out) {
        if (depth > 0) *out++ = '\n';
        out = std::fill_n(out, 2 * depth, ' ');
        if (x.leaf) out = std::format_to(out, "leaf ");
        *out++ = '[';
        for (int i = 0; i < x.count; i++) {
            if (i > 0) *out++ = ' ';
            if (x.leaf) {
                out = std::format_to(out, "{}", x.items[i]);
            } else {
                out = std::format_to(out, "{}", x.summaries[i]);
            }
        }
        *out++ = ']';
        if (!x.leaf) {
            for (int i = 0; i < x.count; i++) out = write(*x.children[i], depth + 1, out);
        }
        return out;
    }
};
