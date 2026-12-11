// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_CONTAINERS_MAP_UTIL_H_
#define BASE_CONTAINERS_MAP_UTIL_H_

#include <stddef.h>

#include <concepts>
#include <memory>
#include <tuple>
#include <utility>

#include "base/types/to_address.h"

namespace base {

namespace internal {

template <typename Map>
using MappedType = typename Map::mapped_type;

}  // namespace internal

// Returns a pointer to the const value associated with the given key if it
// exists, or null otherwise.
template <typename Map, typename Key = Map::key_type>
[[nodiscard]] constexpr const internal::MappedType<Map>* FindOrNull(
    const Map& map,
    const Key& key) {
  auto it = map.find(key);
  return it != map.end() ? &it->second : nullptr;
}

// Returns a pointer to the value associated with the given key if it exists, or
// null otherwise.
template <typename Map, typename Key = Map::key_type>
[[nodiscard]] constexpr internal::MappedType<Map>* FindOrNull(Map& map,
                                                              const Key& key) {
  auto it = map.find(key);
  return it != map.end() ? &it->second : nullptr;
}

// Returns the pointer value associated with the given key. If none is found,
// null is returned. The function is designed to be used with a map of keys to
// pointers or smart pointers.
//
// This function does not distinguish between a missing key and a key mapped
// to a null value.
template <typename Map,
          typename Key = Map::key_type,
          typename MappedElementType =
              std::pointer_traits<internal::MappedType<Map>>::element_type>
[[nodiscard]] constexpr MappedElementType* FindPtrOrNull(const Map& map,
                                                         const Key& key) {
  auto it = map.find(key);
  return it != map.end() ? base::to_address(it->second) : nullptr;
}

// Insert or assign into a map type. This has semantics very similar to the
// following statements:
//
//    map[key] = Element(params...)
//    map[key] = element;
//    map[key] = std::move(element);
//    map.insert_or_assign(key, element);
//
// Where key can be any heterogeneous comparable overload of the key_type for
// map. In particular, there is no need to construct a temporary `key` of the
// type stored in the map as long as `key` is comparable with the
// `Map::key_type`.
//
// The `element` is copied or moved into the map, depending on whether it is
// passed by lvalue or rvalue reference.
//
// TODO(crbug.com/376532871): This can be removed once map::operator[] and
// map::insert_or_assign support heterogenous key overloads, in C++26.
template <typename Map,
          typename Key = Map::key_type,
          typename MappedElementType =
              std::pointer_traits<internal::MappedType<Map>>::element_type>
Map::iterator InsertOrAssign(Map& map,
                             const Key& key,
                             MappedElementType&& element) {
  auto it = map.lower_bound(key);
  if (it == map.end() || it->first != key) {
    it = map.emplace_hint(it, key, std::forward<MappedElementType>(element));
  } else {
    it->second = std::forward<MappedElementType>(element);
  }
  return it;
}

// Returns a reference to the value associated with the given key if it exists,
// or inserts a new value created by invoking `factory` and returns a reference
// to it otherwise. `factory` is only invoked when `key` is not found.
//
// `key` can be any heterogeneous comparable overload of the `key_type` for
// `map`. In particular, there is no need to construct a temporary `key` of the
// type stored in the map as long as `key` is comparable with the
// `Map::key_type`.
template <typename Map, typename Key = Map::key_type, typename Factory>
  requires(std::invocable<Factory>)
internal::MappedType<Map>& GetOrCreate(Map& map, Key&& key, Factory&& factory) {
  auto it = map.lower_bound(key);
  if (it == map.end() || map.key_comp()(key, it->first)) {
    it = map.emplace_hint(it, std::forward<Key>(key),
                          std::forward<Factory>(factory)());
  }
  return it->second;
}

// Same as above, except that a default-constructed value is inserted when
// `key` is not found.
//
// TODO(crbug.com/376532871): Can be removed once map::operator[] and
// map::try_emplace support heterogenous key overloads, in C++26.
template <typename Map, typename Key = Map::key_type>
internal::MappedType<Map>& GetOrCreate(Map& map, Key&& key) {
  auto it = map.lower_bound(key);
  if (it == map.end() || map.key_comp()(key, it->first)) {
    it = map.emplace_hint(it, std::piecewise_construct,
                          std::forward_as_tuple(std::forward<Key>(key)),
                          std::forward_as_tuple());
  }
  return it->second;
}

// Erases the element matching `key` from a unique-key associative container,
// returning the number of elements removed (0 or 1).
//
// Useful for standard associative containers with transparent
// comparators/hashers:
// - `std::map`
// - `std::set`
// - `std::unordered_map`
// - `std::unordered_set`
//
// Unlike `container.erase(key)`, this performs a heterogeneous lookup without
// constructing a temporary `key_type`. For example, given a
// `std::set<std::unique_ptr<T>, ...>` container, `container.erase(t)` wouldn't
// work today because it would require building a new `std::unique_ptr` to
// remove it.
//
// Prefer `container.erase(key)` directly when the container already supports
// heterogeneous erase (such as `base::flat_map` or `absl::flat_hash_map`).
//
// TODO(crbug.com/501142609): Remove once libc++ implements C++23 P2077R3:
// https://github.com/llvm/llvm-project/issues/105165.
template <typename Container, typename Key = Container::key_type>
  requires requires(Container& container,
                    typename Container::value_type&& value) {
    // Reject multi-key containers (whose `insert()` returns `iterator` instead
    // of `std::pair<iterator, bool>`), where `find()` + `erase()` would
    // silently erase only one matching element.
    {
      container.insert(std::move(value))
    } -> std::same_as<std::pair<typename Container::iterator, bool>>;
  }
constexpr size_t EraseKey(Container& container, const Key& key) {
  if (auto it = container.find(key); it != container.end()) {
    container.erase(it);
    return 1;
  }
  return 0;
}

}  // namespace base

#endif  // BASE_CONTAINERS_MAP_UTIL_H_
