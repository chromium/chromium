// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/geometry/bfc_rect.h"

#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

String BfcRect::ToString() const {
  return StrCat({start_offset.ToString(), "+", end_offset.ToString()});
}

std::ostream& operator<<(std::ostream& os, const BfcRect& value) {
  return os << value.ToString();
}

}  // namespace blink
