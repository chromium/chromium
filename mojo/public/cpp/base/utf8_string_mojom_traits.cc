// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/base/utf8_string_mojom_traits.h"

#include <string>
#include <string_view>

#include "base/dcheck_is_on.h"
#include "base/strings/string_util.h"
#include "mojo/public/cpp/bindings/string_traits_string_piece.h"
#include "mojo/public/mojom/base/utf8_string.mojom-shared.h"

#if DCHECK_IS_ON()
#include "base/check.h"
#endif

namespace mojo {

#if DCHECK_IS_ON()
// static
const std::string& StructTraits<mojo_base::mojom::Utf8StringDataView,
                                std::string>::data(const std::string& str) {
  DCHECK(base::IsStringUTF8AllowingNoncharacters(str));
  return str;
}
#endif

// static
bool StructTraits<mojo_base::mojom::Utf8StringDataView, std::string>::Read(
    mojo_base::mojom::Utf8StringDataView data,
    std::string* out) {
  std::string_view utf8;
  if (!data.ReadData(&utf8)) {
    return false;
  }
  if (!base::IsStringUTF8AllowingNoncharacters(utf8)) {
    return false;
  }
  out->assign(utf8);
  return true;
}

}  // namespace mojo
