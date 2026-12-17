/*
 * Copyright (C) 2007, 2008 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Computer, Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_DEQUE_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_DEQUE_H_

// FIXME: Could move what Vector and Deque share into a separate file.
// Deque doesn't actually use Vector.

#include <iterator>

#include "base/check_op.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/construct_traits.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "third_party/blink/renderer/platform/wtf/type_traits.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
class DequeIteratorBase;
template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
class DequeIterator;
template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
class DequeConstIterator;

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
class Deque {
  USE_ALLOCATOR(Deque, Allocator);

 public:
  using iterator = DequeIterator<T, kInlineCapacity, Allocator>;
  using const_iterator = DequeConstIterator<T, kInlineCapacity, Allocator>;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  Deque();

  ~Deque()
    requires(!kVectorNeedsDestructor<T,
                                     INLINE_CAPACITY,
                                     Allocator::kIsGarbageCollected>)
  = default;
  ~Deque()
    requires(kVectorNeedsDestructor<T,
                                    INLINE_CAPACITY,
                                    Allocator::kIsGarbageCollected>);

  Deque(const Deque&);
  Deque& operator=(const Deque&);
  Deque(Deque&&);
  Deque& operator=(Deque&&);

  void Swap(Deque&);

  wtf_size_t size() const {
    return start_ <= end_ ? end_ - start_ : end_ + buffer_.capacity() - start_;
  }
  bool empty() const { return start_ == end_; }

  iterator begin() { return iterator(this, start_); }
  iterator end() { return iterator(this, end_); }
  const_iterator begin() const { return const_iterator(this, start_); }
  const_iterator end() const { return const_iterator(this, end_); }
  reverse_iterator rbegin() { return reverse_iterator(end()); }
  reverse_iterator rend() { return reverse_iterator(begin()); }
  const_reverse_iterator rbegin() const {
    return const_reverse_iterator(end());
  }
  const_reverse_iterator rend() const {
    return const_reverse_iterator(begin());
  }

  T& front() {
    DCHECK_NE(start_, end_);
    return UNSAFE_TODO(buffer_[start_]);
  }
  const T& front() const {
    DCHECK_NE(start_, end_);
    return UNSAFE_TODO(buffer_[start_]);
  }
  T TakeFirst();

  T& back() {
    DCHECK_NE(start_, end_);
    return *(--end());
  }
  const T& back() const {
    DCHECK_NE(start_, end_);
    return *(--end());
  }
  T TakeLast();

  T& at(wtf_size_t i) {
    CHECK_LT(i, size());
    wtf_size_t right = buffer_.capacity() - start_;
    // SAFETY: `i` CHECKED above.
    return UNSAFE_BUFFERS(i < right ? buffer_[start_ + i] : buffer_[i - right]);
  }
  const T& at(wtf_size_t i) const {
    CHECK_LT(i, size());
    wtf_size_t right = buffer_.capacity() - start_;
    // SAFETY: `i` CHECKED above.
    return UNSAFE_BUFFERS(i < right ? buffer_[start_ + i] : buffer_[i - right]);
  }

  T& operator[](wtf_size_t i) { return at(i); }
  const T& operator[](wtf_size_t i) const { return at(i); }

  template <typename U>
  void push_front(U&&);
  void erase(iterator&);
  void erase(const_iterator&);

  // STL compatibility.
  template <typename U>
  void push_back(U&&);
  void pop_back();
  void pop_front();
  template <typename... Args>
  void emplace_back(Args&&...);
  template <typename... Args>
  void emplace_front(Args&&...);

  void clear();

  void Trace(auto visitor) const
    requires Allocator::kIsGarbageCollected;

 protected:
  T** GetBufferSlot() { return buffer_.BufferSlot(); }
  const T* const* GetBufferSlot() const { return buffer_.BufferSlot(); }

 private:
  friend class DequeIteratorBase<T, kInlineCapacity, Allocator>;

  class BackingBuffer : public VectorBuffer<T, INLINE_CAPACITY, Allocator> {
   private:
    using Base = VectorBuffer<T, INLINE_CAPACITY, Allocator>;
    using Base::BufferSafe;
    using Base::size_;

    friend class Deque;

   public:
    BackingBuffer() = default;
    explicit BackingBuffer(wtf_size_t capacity) : Base(capacity) {}
    BackingBuffer(const BackingBuffer&) = delete;
    BackingBuffer& operator=(const BackingBuffer&) = delete;

    // PRECONDITIONS: Call sites must ensure `index` is valid.
    void SetSize(wtf_size_t size) { size_ = size; }
    UNSAFE_BUFFER_USAGE inline T& operator[](wtf_size_t index) {
      // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
      return UNSAFE_BUFFERS(Base::Buffer()[index]);
    }
    // PRECONDITIONS: Call sites must ensure `index` is valid.
    UNSAFE_BUFFER_USAGE inline const T& operator[](wtf_size_t index) const {
      // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
      return UNSAFE_BUFFERS(Base::Buffer()[index]);
    }
  };

  using TypeOperations = VectorTypeOperations<T, Allocator>;

  void erase(wtf_size_t position);
  void DestroyAll();
  void ExpandCapacityIfNeeded();
  void ExpandCapacity();

  void SwapForMove(Deque&&, VectorOperationOrigin this_origin);
  void SwapImpl(Deque&, VectorOperationOrigin this_origin);

  BackingBuffer buffer_;
  wtf_size_t start_ = 0;
  wtf_size_t end_ = 0;

  struct TypeConstraints {
    constexpr TypeConstraints() {
      static_assert((kInlineCapacity == 0) || !Allocator::kIsGarbageCollected,
                    "InlineCapacity not supported with garbage collection.");
      static_assert(!IsStackAllocatedTypeV<T>);
      static_assert(!std::is_polymorphic<T>::value ||
                        !VectorTraits<T>::kCanInitializeWithMemset,
                    "Cannot initialize with memset if there is a vtable");
      static_assert(Allocator::kIsGarbageCollected || !IsDisallowNew<T> ||
                        !IsTraceableV<T>,
                    "Cannot put DISALLOW_NEW objects that "
                    "have trace methods into an off-heap Deque");
      static_assert(
          Allocator::kIsGarbageCollected || !IsPointerToGarbageCollectedType<T>,
          "Cannot put raw pointers to garbage-collected classes into a "
          "Deque. Use HeapDeque<Member<T>> instead.");
    }
  };
  NO_UNIQUE_ADDRESS TypeConstraints type_constraints_;
};

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
class DequeIteratorBase {
  DISALLOW_NEW();

 protected:
  constexpr DequeIteratorBase() = default;
  DequeIteratorBase(const Deque<T, kInlineCapacity, Allocator>*, wtf_size_t);
  DequeIteratorBase(const DequeIteratorBase&);
  DequeIteratorBase& operator=(const DequeIteratorBase<T, 0, Allocator>&);
  ~DequeIteratorBase();

  void Assign(const DequeIteratorBase& other) { *this = other; }

  void Increment();
  void Decrement();

  T* Before() const;
  T* After() const;

  bool IsEqual(const DequeIteratorBase&) const;

 private:
  Deque<T, kInlineCapacity, Allocator>* deque_ = nullptr;
  wtf_size_t index_ = 0;

  friend class Deque<T, kInlineCapacity, Allocator>;
};

template <typename T,
          wtf_size_t kInlineCapacity = 0,
          typename Allocator = PartitionAllocator>
class DequeIterator : public DequeIteratorBase<T, kInlineCapacity, Allocator> {
 private:
  using Base = DequeIteratorBase<T, kInlineCapacity, Allocator>;
  using Iterator = DequeIterator<T, kInlineCapacity, Allocator>;

 public:
  using difference_type = ptrdiff_t;
  using value_type = T;
  using pointer = T*;
  using reference = T&;
  using iterator_category = std::bidirectional_iterator_tag;

  constexpr DequeIterator() = default;
  DequeIterator(Deque<T, kInlineCapacity, Allocator>* deque, wtf_size_t index)
      : Base(deque, index) {}

  DequeIterator(const Iterator& other) : Base(other) {}
  DequeIterator& operator=(const Iterator& other) {
    Base::Assign(other);
    return *this;
  }

  T& operator*() const { return *Base::After(); }
  T* operator->() const { return Base::After(); }

  bool operator==(const Iterator& other) const { return Base::IsEqual(other); }

  Iterator& operator++() {
    Base::Increment();
    return *this;
  }

  Iterator operator++(int) {
    Iterator tmp = *this;
    ++*this;
    return tmp;
  }

  Iterator& operator--() {
    Base::Decrement();
    return *this;
  }

  Iterator operator--(int) {
    Iterator tmp = *this;
    --*this;
    return tmp;
  }
};

template <typename T,
          wtf_size_t kInlineCapacity = 0,
          typename Allocator = PartitionAllocator>
class DequeConstIterator
    : public DequeIteratorBase<T, kInlineCapacity, Allocator> {
 private:
  using Base = DequeIteratorBase<T, kInlineCapacity, Allocator>;
  using Iterator = DequeConstIterator<T, kInlineCapacity, Allocator>;
  using NonConstIterator = DequeIterator<T, kInlineCapacity, Allocator>;

 public:
  using difference_type = ptrdiff_t;
  using value_type = T;
  using pointer = const T*;
  using reference = const T&;
  using iterator_category = std::bidirectional_iterator_tag;

  constexpr DequeConstIterator() = default;
  DequeConstIterator(const Deque<T, kInlineCapacity, Allocator>* deque,
                     wtf_size_t index)
      : Base(deque, index) {}

  DequeConstIterator(const Iterator& other) : Base(other) {}
  DequeConstIterator(const NonConstIterator& other) : Base(other) {}
  DequeConstIterator& operator=(const Iterator& other) {
    Base::Assign(other);
    return *this;
  }
  DequeConstIterator& operator=(const NonConstIterator& other) {
    Base::Assign(other);
    return *this;
  }

  const T& operator*() const { return *Base::After(); }
  const T* operator->() const { return Base::After(); }

  bool operator==(const Iterator& other) const { return Base::IsEqual(other); }

  Iterator& operator++() {
    Base::Increment();
    return *this;
  }

  Iterator operator++(int) {
    Iterator tmp = *this;
    ++*this;
    return tmp;
  }

  Iterator& operator--() {
    Base::Decrement();
    return *this;
  }

  Iterator operator--(int) {
    Iterator tmp = *this;
    --*this;
    return tmp;
  }
};

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline Deque<T, kInlineCapacity, Allocator>::Deque() = default;

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline Deque<T, kInlineCapacity, Allocator>::Deque(const Deque& other)
    : start_(other.start_), end_(other.end_) {
  const wtf_size_t other_capacity = other.buffer_.capacity();
  if (!other_capacity) {
    return;
  }
  const auto other_buffer = other.buffer_.BufferSpan();
  auto copy_into = [&](base::span<T> dst) {
    if (start_ <= end_) {
      TypeOperations::UninitializedCopy(
          other_buffer.subspan(start_, end_ - start_),
          dst.subspan(start_, end_ - start_),
          VectorOperationOrigin::kConstruction);
    } else {
      TypeOperations::UninitializedCopy(other_buffer.first(end_),
                                        dst.first(end_),
                                        VectorOperationOrigin::kConstruction);
      TypeOperations::UninitializedCopy(other_buffer.subspan(start_),
                                        dst.subspan(start_),
                                        VectorOperationOrigin::kConstruction);
    }
  };
  if constexpr (Allocator::kIsGarbageCollected) {
    static_assert(INLINE_CAPACITY == 0);
    auto temp_buffer = BackingBuffer::AllocateTemporaryBuffer(other_capacity);
    copy_into(temp_buffer.BufferSpan());
    buffer_.AcquireBuffer(std::move(temp_buffer));
  } else {
    if (other_capacity > INLINE_CAPACITY) {
      buffer_.AllocateBuffer(other_capacity,
                             VectorOperationOrigin::kConstruction);
    }
    copy_into(buffer_.BufferSpan());
  }
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline Deque<T, kInlineCapacity, Allocator>&
Deque<T, kInlineCapacity, Allocator>::operator=(const Deque& other) {
  Deque copy(other);
  Swap(copy);
  return *this;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline Deque<T, kInlineCapacity, Allocator>::Deque(Deque&& other) {
  static_assert(!Allocator::kIsGarbageCollected || INLINE_CAPACITY == 0);
  SwapForMove(std::move(other),
              Allocator::kIsGarbageCollected
                  ? VectorOperationOrigin::kRegularModification
                  : VectorOperationOrigin::kConstruction);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline Deque<T, kInlineCapacity, Allocator>&
Deque<T, kInlineCapacity, Allocator>::operator=(Deque&& other) {
  SwapForMove(std::move(other), VectorOperationOrigin::kRegularModification);
  return *this;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::DestroyAll() {
  T* begin = buffer_.Buffer();
  T* end = UNSAFE_TODO(begin + end_);
  if (start_ <= end_) {
    UNSAFE_TODO(begin += start_);
    TypeOperations::Destruct(begin, end);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(begin, end));
  } else {
    TypeOperations::Destruct(begin, end);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(begin, end));
    T* leading_begin = UNSAFE_TODO(begin + start_);
    T* leading_end = UNSAFE_TODO(begin + buffer_.capacity());
    TypeOperations::Destruct(leading_begin, leading_end);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(leading_begin, leading_end));
  }
}

// For design of the destructor, please refer to
// [here](https://docs.google.com/document/d/1AoGTvb3tNLx2tD1hNqAfLRLmyM59GM0O-7rCHTT_7_U/)
template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline Deque<T, kInlineCapacity, Allocator>::~Deque()
  requires(kVectorNeedsDestructor<T,
                                  INLINE_CAPACITY,
                                  Allocator::kIsGarbageCollected>)
{
  static_assert(!Allocator::kIsGarbageCollected || INLINE_CAPACITY,
                "GarbageCollected collections without inline capacity cannot "
                "be finalized.");
  if ((!INLINE_CAPACITY && !buffer_.Buffer()))
    return;
  if (!empty() &&
      !(Allocator::kIsGarbageCollected && buffer_.HasOutOfLineBuffer()))
    DestroyAll();

  // For garbage collected deque HeapAllocator::BackingFree() will bail out
  // during sweeping.
  buffer_.Destruct();
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::Swap(Deque& other) {
  return SwapImpl(other, VectorOperationOrigin::kRegularModification);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::SwapForMove(
    Deque&& other,
    VectorOperationOrigin this_origin) {
  return SwapImpl(other, this_origin);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::SwapImpl(
    Deque& other,
    VectorOperationOrigin this_origin) {
  typename BackingBuffer::OffsetRange this_hole;
  if (start_ <= end_) {
    buffer_.SetSize(end_);
    this_hole.begin = 0;
    this_hole.end = start_;
  } else {
    buffer_.SetSize(buffer_.capacity());
    this_hole.begin = end_;
    this_hole.end = start_;
  }
  typename BackingBuffer::OffsetRange other_hole;
  if (other.start_ <= other.end_) {
    other.buffer_.SetSize(other.end_);
    other_hole.begin = 0;
    other_hole.end = other.start_;
  } else {
    other.buffer_.SetSize(other.buffer_.capacity());
    other_hole.begin = other.end_;
    other_hole.end = other.start_;
  }

  buffer_.SwapVectorBuffer(other.buffer_, this_hole, other_hole, this_origin);

  std::swap(start_, other.start_);
  std::swap(end_, other.end_);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::clear() {
  DestroyAll();
  start_ = 0;
  end_ = 0;
  buffer_.DeallocateBuffer(buffer_.Buffer());
  buffer_.ResetBufferPointer();
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::ExpandCapacityIfNeeded() {
  if (start_) {
    if (end_ + 1 != start_)
      return;
  } else if (end_) {
    if (end_ != buffer_.capacity() - 1)
      return;
  } else if (buffer_.capacity()) {
    return;
  }

  ExpandCapacity();
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
void Deque<T, kInlineCapacity, Allocator>::ExpandCapacity() {
  wtf_size_t old_capacity = buffer_.capacity();
  T* old_buffer = buffer_.Buffer();
  wtf_size_t new_capacity = std::max(16u, old_capacity + old_capacity / 4 + 1);
  if (buffer_.ExpandBuffer(new_capacity)) {
    if (start_ <= end_) {
      // No adjustments to be done.
    } else {
      wtf_size_t new_start = buffer_.capacity() - (old_capacity - start_);
      TypeOperations::MoveOverlapping(
          UNSAFE_TODO(old_buffer + start_),
          UNSAFE_TODO(old_buffer + old_capacity),
          UNSAFE_TODO(buffer_.Buffer() + new_start),
          VectorOperationOrigin::kRegularModification);
      UNSAFE_TODO(buffer_.ClearUnusedSlots(
          old_buffer + start_, old_buffer + std::min(old_capacity, new_start)));
      start_ = new_start;
    }
    return;
  }
  buffer_.AllocateBuffer(new_capacity,
                         VectorOperationOrigin::kRegularModification);
  T* old_begin = UNSAFE_TODO(old_buffer + start_);
  T* old_end = UNSAFE_TODO(old_buffer + end_);
  if (start_ <= end_) {
    TypeOperations::Move(old_begin, old_end,
                         UNSAFE_TODO(buffer_.Buffer() + start_),
                         VectorOperationOrigin::kRegularModification);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(old_begin, old_end));
  } else {
    TypeOperations::Move(old_buffer, old_end, buffer_.Buffer(),
                         VectorOperationOrigin::kRegularModification);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(old_buffer, old_end));
    T* old_buffer_end = UNSAFE_TODO(old_buffer + old_capacity);
    wtf_size_t new_start = buffer_.capacity() - (old_capacity - start_);
    TypeOperations::Move(old_begin, old_buffer_end,
                         UNSAFE_TODO(buffer_.Buffer() + new_start),
                         VectorOperationOrigin::kRegularModification);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(old_begin, old_buffer_end));
    start_ = new_start;
  }
  buffer_.DeallocateBuffer(old_buffer);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline T Deque<T, kInlineCapacity, Allocator>::TakeFirst() {
  T old_first = std::move(front());
  pop_front();
  return old_first;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline T Deque<T, kInlineCapacity, Allocator>::TakeLast() {
  T old_last = std::move(back());
  pop_back();
  return old_last;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
template <typename U>
inline void Deque<T, kInlineCapacity, Allocator>::push_back(U&& value) {
  ExpandCapacityIfNeeded();
  T* new_element = UNSAFE_TODO(&buffer_[end_]);
  if (end_ == buffer_.capacity() - 1)
    end_ = 0;
  else
    ++end_;
  ConstructTraits<T, VectorTraits<T>, Allocator>::ConstructAndNotifyElement(
      new_element, std::forward<U>(value));
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
template <typename U>
inline void Deque<T, kInlineCapacity, Allocator>::push_front(U&& value) {
  ExpandCapacityIfNeeded();
  if (!start_)
    start_ = buffer_.capacity() - 1;
  else
    --start_;
  ConstructTraits<T, VectorTraits<T>, Allocator>::ConstructAndNotifyElement(
      UNSAFE_TODO(&buffer_[start_]), std::forward<U>(value));
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
template <typename... Args>
inline void Deque<T, kInlineCapacity, Allocator>::emplace_back(Args&&... args) {
  ExpandCapacityIfNeeded();
  T* new_element = UNSAFE_TODO(&buffer_[end_]);
  if (end_ == buffer_.capacity() - 1)
    end_ = 0;
  else
    ++end_;
  ConstructTraits<T, VectorTraits<T>, Allocator>::ConstructAndNotifyElement(
      new_element, std::forward<Args>(args)...);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
template <typename... Args>
inline void Deque<T, kInlineCapacity, Allocator>::emplace_front(
    Args&&... args) {
  ExpandCapacityIfNeeded();
  if (!start_)
    start_ = buffer_.capacity() - 1;
  else
    --start_;
  ConstructTraits<T, VectorTraits<T>, Allocator>::ConstructAndNotifyElement(
      UNSAFE_TODO(&buffer_[start_]), std::forward<Args>(args)...);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::pop_front() {
  DCHECK(!empty());
  T* begin = UNSAFE_TODO(&buffer_[start_]);
  T* end = UNSAFE_TODO(begin + 1);
  TypeOperations::Destruct(begin, end);
  UNSAFE_TODO(buffer_.ClearUnusedSlots(begin, end));
  if (start_ == buffer_.capacity() - 1)
    start_ = 0;
  else
    ++start_;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::pop_back() {
  DCHECK(!empty());
  if (!end_)
    end_ = buffer_.capacity() - 1;
  else
    --end_;
  T* begin = UNSAFE_TODO(&buffer_[end_]);
  T* end = UNSAFE_TODO(begin + 1);
  TypeOperations::Destruct(begin, end);
  UNSAFE_TODO(buffer_.ClearUnusedSlots(begin, end));
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::erase(iterator& it) {
  erase(it.index_);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::erase(const_iterator& it) {
  erase(it.index_);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void Deque<T, kInlineCapacity, Allocator>::erase(wtf_size_t position) {
  if (position == end_)
    return;

  T* buffer = buffer_.Buffer();
  TypeOperations::Destruct(&UNSAFE_TODO(buffer[position]),
                           &UNSAFE_TODO(buffer[position + 1]));

  // Find which segment of the circular buffer contained the remove element,
  // and only move elements in that part.
  if (position >= start_) {
    T* source_begin = UNSAFE_TODO(buffer + start_);
    T* destination_begin = UNSAFE_TODO(source_begin + 1);
    TypeOperations::MoveOverlapping(
        source_begin, UNSAFE_TODO(buffer + position), destination_begin,
        VectorOperationOrigin::kRegularModification);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(source_begin, destination_begin));
    start_ = (start_ + 1) % buffer_.capacity();
  } else {
    T* source_end = UNSAFE_TODO(buffer + end_);
    T* destination_begin = UNSAFE_TODO(buffer + position);
    TypeOperations::MoveOverlapping(
        UNSAFE_TODO(destination_begin + 1), source_end, destination_begin,
        VectorOperationOrigin::kRegularModification);
    UNSAFE_TODO(buffer_.ClearUnusedSlots(source_end - 1, source_end));
    end_ = (end_ - 1 + buffer_.capacity()) % buffer_.capacity();
  }
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline DequeIteratorBase<T, kInlineCapacity, Allocator>::DequeIteratorBase(
    const Deque<T, kInlineCapacity, Allocator>* deque,
    wtf_size_t index)
    : deque_(const_cast<Deque<T, kInlineCapacity, Allocator>*>(deque)),
      index_(index) {}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline DequeIteratorBase<T, kInlineCapacity, Allocator>::DequeIteratorBase(
    const DequeIteratorBase& other)
    : deque_(other.deque_), index_(other.index_) {}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline DequeIteratorBase<T, kInlineCapacity, Allocator>&
DequeIteratorBase<T, kInlineCapacity, Allocator>::operator=(
    const DequeIteratorBase<T, 0, Allocator>& other) {
  deque_ = other.deque_;
  index_ = other.index_;
  return *this;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline DequeIteratorBase<T, kInlineCapacity, Allocator>::~DequeIteratorBase() =
    default;

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline bool DequeIteratorBase<T, kInlineCapacity, Allocator>::IsEqual(
    const DequeIteratorBase& other) const {
  return index_ == other.index_;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void DequeIteratorBase<T, kInlineCapacity, Allocator>::Increment() {
  DCHECK_NE(index_, deque_->end_);
  DCHECK(deque_->buffer_.capacity());
  if (index_ == deque_->buffer_.capacity() - 1)
    index_ = 0;
  else
    ++index_;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void DequeIteratorBase<T, kInlineCapacity, Allocator>::Decrement() {
  DCHECK_NE(index_, deque_->start_);
  DCHECK(deque_->buffer_.capacity());
  if (!index_)
    index_ = deque_->buffer_.capacity() - 1;
  else
    --index_;
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline T* DequeIteratorBase<T, kInlineCapacity, Allocator>::After() const {
  CHECK_NE(index_, deque_->end_);
  // SAFETY: `index_` checked on previous line.
  return UNSAFE_BUFFERS(&deque_->buffer_[index_]);
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline T* DequeIteratorBase<T, kInlineCapacity, Allocator>::Before() const {
  CHECK_NE(index_, deque_->start_);
  // SAFETY: `index_` checked on previous line.
  if (!index_) {
    return UNSAFE_BUFFERS(&deque_->buffer_[deque_->buffer_.capacity() - 1]);
  }
  return UNSAFE_BUFFERS(&deque_->buffer_[index_ - 1]);
}

// This is only defined if the allocator is a HeapAllocator. It is used when
// visiting during a tracing GC.
template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
void Deque<T, kInlineCapacity, Allocator>::Trace(auto visitor) const
  requires Allocator::kIsGarbageCollected
{
  static_assert(kInlineCapacity == 0,
                "Heap allocated Deque should not use inline buffer");
  static_assert(Allocator::kIsGarbageCollected,
                "Garbage collector must be enabled.");
  const T* buffer = buffer_.BufferSafe();

  DCHECK(!buffer || buffer_.IsOutOfLineBuffer(buffer));
  Allocator::TraceVectorBacking(visitor, buffer, buffer_.BufferSlot());
}

template <typename T, wtf_size_t kInlineCapacity, typename Allocator>
inline void swap(Deque<T, kInlineCapacity, Allocator>& a,
                 Deque<T, kInlineCapacity, Allocator>& b) {
  a.Swap(b);
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_DEQUE_H_
