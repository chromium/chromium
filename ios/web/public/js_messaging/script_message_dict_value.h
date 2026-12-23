// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_JS_MESSAGING_SCRIPT_MESSAGE_DICT_VALUE_H_
#define IOS_WEB_PUBLIC_JS_MESSAGING_SCRIPT_MESSAGE_DICT_VALUE_H_

#include <Foundation/Foundation.h>

#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/types/pass_key.h"
#include "base/values.h"

namespace web {
class ScriptMessageDictValue;
class ScriptMessageValue;
class ScriptMessageListValue;

// An iterator that traverses key-value pairs in a `ScriptMessageDictValue`.
class ScriptMessageDictIterator {
 public:
  using PassKey = base::PassKey<ScriptMessageDictValue>;

  using iterator_concept = std::forward_iterator_tag;
  using iterator_category = std::input_iterator_tag;
  using value_type = std::pair<std::string, ScriptMessageValue>;
  using difference_type = std::ptrdiff_t;
  using reference = value_type;
  using pointer = void;

  ScriptMessageDictIterator();
  ScriptMessageDictIterator(PassKey,
                            NSDictionary* data,
                            NSArray<NSString*>* keys,
                            size_t index);
  ScriptMessageDictIterator(const ScriptMessageDictIterator&);
  ScriptMessageDictIterator& operator=(const ScriptMessageDictIterator&);
  ScriptMessageDictIterator(ScriptMessageDictIterator&&) noexcept;
  ScriptMessageDictIterator& operator=(ScriptMessageDictIterator&&) noexcept;
  ~ScriptMessageDictIterator();

  // Dereferences the current key-value pair.
  value_type operator*() const;

  // Advances the iterator to the next entry (prefix and postfix).
  ScriptMessageDictIterator& operator++();
  ScriptMessageDictIterator operator++(int);

  friend bool operator==(const ScriptMessageDictIterator& a,
                         const ScriptMessageDictIterator& b);

 private:
  // The dictionary over which the iterator traverses.
  NSDictionary* data_ = nil;
  // Snapshot of string keys in `data_` defining the traversal order, or `nil`
  // for an end or default-constructed iterator.
  NSArray<NSString*>* keys_ = nil;
  // The current index of the iterator with respect to `keys_`.
  size_t index_ = 0;
};

class ScriptMessageDictValue {
 public:
  using iterator = ScriptMessageDictIterator;

  ScriptMessageDictValue(ScriptMessageDictValue&&);
  ScriptMessageDictValue& operator=(ScriptMessageDictValue&&);

  // Deleted to prevent accidental copying.
  ScriptMessageDictValue(const ScriptMessageDictValue&) = delete;
  ScriptMessageDictValue& operator=(const ScriptMessageDictValue&) = delete;

  // Creates a dictionary wrapping `value`, ignoring any non-`NSString` keys.
  explicit ScriptMessageDictValue(NSDictionary* value);
  ~ScriptMessageDictValue();

  // Creates a copy of this dictionary.
  ScriptMessageDictValue Clone() const;

  // Returns true if there are no values in this dict and false otherwise.
  bool empty() const;
  // Returns the number of values in this dict.
  size_t size() const;

  // Returns true if `key` is an entry in this dictionary.
  bool contains(std::string_view key) const;

  // Returns an iterator to the beginning of the dictionary.
  iterator begin() const;

  // Returns an iterator past the end of the dictionary.
  iterator end() const;

  // Return the underlying `data_` property.
  // TODO(crbug.com/514993435): Remove once all JavaScriptFeature callsites
  // migrate to using JavaScriptMessage.
  const NSDictionary* data() const { return data_; }

  // Finds the entry corresponding to `key` in this dictionary. Returns
  // `std::nullopt` if there is no such entry.
  std::optional<ScriptMessageValue> Find(std::string_view key);

  // Similar to `Find()` above, but returns `std::nullopt` if the type/ of the
  // entry does not match.
  std::optional<bool> FindBool(std::string_view key) const;
  std::optional<int> FindInt(std::string_view key) const;
  // Returns a non-null value for both `Value::Type::DOUBLE` and
  // `Value::Type::INT`, converting the latter to a double.
  std::optional<double> FindDouble(std::string_view key) const;
  std::optional<std::string> FindString(std::string_view key) const;
  std::optional<ScriptMessageDictValue> FindDict(std::string_view key) const;
  std::optional<ScriptMessageListValue> FindList(std::string_view key) const;

 private:
  NSDictionary* data_;
};

}  // namespace web

#endif  // IOS_WEB_PUBLIC_JS_MESSAGING_SCRIPT_MESSAGE_DICT_VALUE_H_
