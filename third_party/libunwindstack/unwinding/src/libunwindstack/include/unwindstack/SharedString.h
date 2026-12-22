/*
 * Copyright (C) 2021 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <compare>
#include <concepts>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

namespace unwindstack {

// Ref-counted read-only string. Used to avoid string allocations/copies.
// It is intended to be transparent std::string replacement in most cases.
class SharedString {
 public:
  ~SharedString() = default;
  SharedString() = default;
  SharedString(const SharedString&) = default;
  SharedString(SharedString&& other) noexcept : data_(std::move(other.data_)) {
    other.data_ = GetEmptyString();
  }

  SharedString(std::string&& s) {
    if (s.empty()) {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(std::move(s));
    }
  }

  SharedString(const std::string& s) {
    if (s.empty()) {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(s);
    }
  }

  SharedString(std::string_view sv) {
    if (sv.empty()) {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(sv);
    }
  }

  SharedString(const char* s) {
    if (s == nullptr || s[0] == '\0') {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(s);
    }
  }

  SharedString(std::nullptr_t) noexcept : SharedString() {}

  SharedString& operator=(const SharedString&) = default;
  SharedString& operator=(SharedString&& other) noexcept {
    if (this != &other) {
      data_ = std::move(other.data_);
      other.data_ = GetEmptyString();
    }
    return *this;
  }

  SharedString& operator=(const std::string& s) {
    if (s.empty()) {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(s);
    }
    return *this;
  }

  SharedString& operator=(std::string&& s) {
    if (s.empty()) {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(std::move(s));
    }
    return *this;
  }

  SharedString& operator=(std::string_view s) {
    if (s.empty()) {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(s);
    }
    return *this;
  }

  SharedString& operator=(const char* s) {
    if (s == nullptr || s[0] == '\0') {
      data_ = GetEmptyString();
    } else {
      data_ = std::make_shared<const std::string>(s);
    }
    return *this;
  }

  SharedString& operator=(std::nullptr_t) noexcept {
    clear();
    return *this;
  }

  void clear() noexcept { data_ = GetEmptyString(); }
  [[nodiscard]] bool empty() const noexcept { return data_->empty(); }
  [[nodiscard]] size_t size() const noexcept { return data_->size(); }
  [[gnu::returns_nonnull]] [[nodiscard]] const char* c_str() const noexcept
      [[clang::lifetimebound]] {
    return data_->c_str();
  }
  operator const std::string&() const [[clang::lifetimebound]] { return *data_; }

  operator std::string_view() const noexcept [[clang::lifetimebound]] {
    return std::string_view(*data_);
  }

 private:
  static std::shared_ptr<const std::string> GetEmptyString() {
    [[clang::no_destroy]] static const auto empty = std::make_shared<const std::string>();
    return empty;
  }

  // Must never be nullptr.
  std::shared_ptr<const std::string> data_ = GetEmptyString();
};

// Comparisons
template <typename T>
  requires std::same_as<T, SharedString>
inline bool operator==(const T& a, const T& b) noexcept {
  return static_cast<std::string_view>(a) == static_cast<std::string_view>(b);
}

inline bool operator==(const SharedString& a, std::string_view b) noexcept {
  return static_cast<std::string_view>(a) == b;
}

inline bool operator==(std::string_view a, const SharedString& b) noexcept {
  return a == static_cast<std::string_view>(b);
}

template <typename T>
  requires std::same_as<T, SharedString>
inline std::strong_ordering operator<=>(const T& a, const T& b) noexcept {
  return static_cast<std::string_view>(a) <=> static_cast<std::string_view>(b);
}

inline std::strong_ordering operator<=>(const SharedString& a, std::string_view b) noexcept {
  return static_cast<std::string_view>(a) <=> b;
}

inline std::strong_ordering operator<=>(std::string_view a, const SharedString& b) noexcept {
  return a <=> static_cast<std::string_view>(b);
}

// Concatenation
inline std::string operator+(const SharedString& a, std::string_view b) {
  std::string result;
  std::string_view sv_a = a;
  result.reserve(sv_a.size() + b.size());
  result.append(sv_a);
  result.append(b);
  return result;
}

inline std::string operator+(std::string_view a, const SharedString& b) {
  std::string result;
  std::string_view sv_b = b;
  result.reserve(a.size() + sv_b.size());
  result.append(a);
  result.append(sv_b);
  return result;
}

}  // namespace unwindstack

namespace std {
template <>
struct hash<unwindstack::SharedString> {
  size_t operator()(const unwindstack::SharedString& s) const noexcept {
    return hash<std::string_view>{}(static_cast<std::string_view>(s));
  }
};
}  // namespace std
