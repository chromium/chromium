// Copyright 2017 The Abseil Authors.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "absl/strings/str_split.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "absl/base/config.h"
#include "absl/base/internal/raw_logging.h"
#include "absl/strings/internal/string_search.h"

namespace absl {
ABSL_NAMESPACE_BEGIN

namespace {

// This GenericFind() template function encapsulates the finding algorithm
// shared between the ByString and ByAnyChar delimiters. The FindPolicy
// template parameter allows each delimiter to customize the actual find
// function to use and the length of the found delimiter.
template <typename FindPolicy>
std::string_view GenericFind(std::string_view text, std::string_view delimiter,
                             size_t pos, FindPolicy find_policy) {
  if (delimiter.empty() && pos < text.length()) {
    // Special case for empty string delimiters: always return a zero-length
    // std::string_view referring to the item at position 1 past pos.
    return text.substr(pos + 1, 0);
  }
  size_t found_pos = std::string_view::npos;
  std::string_view found =
      text.substr(text.size(), 0);  // By default, not found
  found_pos = find_policy.Find(text, delimiter, pos);
  if (found_pos != std::string_view::npos) {
    found = text.substr(found_pos, find_policy.Length(delimiter));
  }
  return found;
}

// Finds using strings_internal::FindSubstring(), therefore the length of the
// found delimiter is delimiter.length().
struct LiteralPolicy {
  static size_t Find(std::string_view text, std::string_view delimiter,
                     size_t pos) {
    return strings_internal::FindSubstring(text, delimiter, pos);
  }
  static size_t Length(std::string_view delimiter) {
    return delimiter.length();
  }
};

// Finds using std::string_view::find_first_of(), therefore the length of the
// found delimiter is 1.
struct AnyOfPolicy {
  static size_t Find(std::string_view text, std::string_view delimiter,
                     size_t pos) {
    return text.find_first_of(delimiter, pos);
  }
  static size_t Length(std::string_view /* delimiter */) { return 1; }
};

}  // namespace

//
// ByString
//

ByString::ByString(std::string_view sp) : delimiter_(sp) {}

std::string_view ByString::Find(std::string_view text, size_t pos) const {
  if (delimiter_.length() == 1) {
    // Much faster to call find on a single character than on an
    // std::string_view.
    size_t found_pos = text.find(delimiter_[0], pos);
    if (found_pos == std::string_view::npos) return text.substr(text.size(), 0);
    return text.substr(found_pos, 1);
  }
  return GenericFind(text, delimiter_, pos, LiteralPolicy());
}

std::string_view ByAsciiWhitespace::Find(std::string_view text,
                                         size_t pos) const {
  return GenericFind(text, " \t\v\f\r\n", pos, AnyOfPolicy());
}

//
// ByChar
//

std::string_view ByChar::Find(std::string_view text, size_t pos) const {
  size_t found_pos = text.find(c_, pos);
  if (found_pos == std::string_view::npos) return text.substr(text.size(), 0);
  return text.substr(found_pos, 1);
}

//
// ByAnyChar
//

ByAnyChar::ByAnyChar(std::string_view sp) : delimiters_(sp) {}

std::string_view ByAnyChar::Find(std::string_view text, size_t pos) const {
  return GenericFind(text, delimiters_, pos, AnyOfPolicy());
}

//
// ByLength
//
ByLength::ByLength(ptrdiff_t length) : length_(length) {
  ABSL_RAW_CHECK(length > 0, "");
}

std::string_view ByLength::Find(std::string_view text, size_t pos) const {
  pos = std::min(pos, text.size());  // truncate `pos`
  std::string_view substr = text.substr(pos);
  // If the string is shorter than the chunk size we say we
  // "can't find the delimiter" so this will be the last chunk.
  if (substr.length() <= static_cast<size_t>(length_))
    return text.substr(text.size(), 0);

  return substr.substr(static_cast<size_t>(length_), 0);
}

ABSL_NAMESPACE_END
}  // namespace absl
