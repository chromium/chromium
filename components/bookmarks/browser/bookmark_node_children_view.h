// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BOOKMARKS_BROWSER_BOOKMARK_NODE_CHILDREN_VIEW_H_
#define COMPONENTS_BOOKMARKS_BROWSER_BOOKMARK_NODE_CHILDREN_VIEW_H_

#include <stddef.h>

#include <compare>
#include <iterator>
#include <memory>
#include <ranges>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"

namespace bookmarks {

class BookmarkNode;

// Non-owning random-access view over a `BookmarkNode`'s direct children as
// `const BookmarkNode*` pointers.
//
// This class exists to enforce logical const-correctness: `BookmarkNode` owns
// its children via `std::vector<std::unique_ptr<BookmarkNode>>`, so exposing a
// `const` reference to that vector would still allow callers holding a
// `const BookmarkNode*` to obtain mutable `BookmarkNode*` child pointers (via
// `unique_ptr::get()`, `operator->()`, or `operator*()`), bypassing
// `BookmarkModel`. Returning this view instead guarantees that read-only access
// yields `const BookmarkNode*`, while also hiding the underlying smart-pointer
// container representation.
//
// Lifetime & invalidation: This view snapshots the parent node's child vector
// iterators at construction. The parent `BookmarkNode` must outlive the view
// and its iterators, and any structural mutation of the parent's children
// (`Add`, `Remove`, `DeleteAll`, `ReorderChildren`, `SortChildren`) invalidates
// any previously obtained view and its iterators.
class BookmarkNodeChildrenView {
 private:
  using NodeVector = std::vector<std::unique_ptr<BookmarkNode>>;

 public:
  class Iterator {
   public:
    using iterator_concept = std::random_access_iterator_tag;
    using iterator_category = std::random_access_iterator_tag;
    using value_type = const BookmarkNode*;
    using difference_type = ptrdiff_t;
    using pointer = void;
    using reference = const BookmarkNode*;

    Iterator() = default;
    Iterator(const Iterator&) = default;
    Iterator& operator=(const Iterator&) = default;

    value_type operator*() const { return it_->get(); }
    value_type operator[](difference_type n) const { return it_[n].get(); }

    Iterator& operator++() {
      ++it_;
      return *this;
    }
    Iterator operator++(int) {
      Iterator tmp = *this;
      ++it_;
      return tmp;
    }
    Iterator& operator--() {
      --it_;
      return *this;
    }
    Iterator operator--(int) {
      Iterator tmp = *this;
      --it_;
      return tmp;
    }
    Iterator& operator+=(difference_type n) {
      it_ += n;
      return *this;
    }
    Iterator& operator-=(difference_type n) {
      it_ -= n;
      return *this;
    }

    friend Iterator operator+(Iterator it, difference_type n) {
      it += n;
      return it;
    }
    friend Iterator operator+(difference_type n, Iterator it) {
      it += n;
      return it;
    }
    friend Iterator operator-(Iterator it, difference_type n) {
      it -= n;
      return it;
    }
    friend difference_type operator-(const Iterator& lhs, const Iterator& rhs) {
      return lhs.it_ - rhs.it_;
    }
    friend bool operator==(const Iterator&, const Iterator&) = default;
    friend auto operator<=>(const Iterator&, const Iterator&) = default;

   private:
    friend class BookmarkNodeChildrenView;
    explicit Iterator(NodeVector::const_iterator it) : it_(it) {}

    NodeVector::const_iterator it_;
  };

  using value_type = const BookmarkNode*;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = const BookmarkNode*;
  using const_reference = const BookmarkNode*;
  using iterator = Iterator;
  using const_iterator = Iterator;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  BookmarkNodeChildrenView() = default;
  BookmarkNodeChildrenView(const BookmarkNodeChildrenView&) = default;
  BookmarkNodeChildrenView& operator=(const BookmarkNodeChildrenView&) =
      default;
  ~BookmarkNodeChildrenView() = default;

  iterator begin() const { return Iterator(begin_); }
  iterator end() const { return Iterator(end_); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }
  reverse_iterator rbegin() const { return reverse_iterator(end()); }
  reverse_iterator rend() const { return reverse_iterator(begin()); }
  const_reverse_iterator crbegin() const { return rbegin(); }
  const_reverse_iterator crend() const { return rend(); }

  bool empty() const { return begin_ == end_; }
  size_t size() const { return static_cast<size_t>(end_ - begin_); }

  value_type operator[](size_t index) const {
    CHECK_LT(index, size());
    return begin_[static_cast<difference_type>(index)].get();
  }
  value_type at(size_t index) const { return (*this)[index]; }

  value_type front() const {
    CHECK(!empty());
    return begin_->get();
  }
  value_type back() const {
    CHECK(!empty());
    return std::prev(end_)->get();
  }

 private:
  friend class BookmarkNode;
  explicit BookmarkNodeChildrenView(const NodeVector& children)
      : begin_(children.begin()), end_(children.end()) {}

  NodeVector::const_iterator begin_;
  NodeVector::const_iterator end_;
};

}  // namespace bookmarks

template <>
inline constexpr bool
    std::ranges::enable_view<bookmarks::BookmarkNodeChildrenView> = true;

template <>
inline constexpr bool
    std::ranges::enable_borrowed_range<bookmarks::BookmarkNodeChildrenView> =
        true;

#endif  // COMPONENTS_BOOKMARKS_BROWSER_BOOKMARK_NODE_CHILDREN_VIEW_H_
