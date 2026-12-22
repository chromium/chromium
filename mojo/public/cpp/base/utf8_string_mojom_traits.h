// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BASE_UTF8_STRING_MOJOM_TRAITS_H_
#define MOJO_PUBLIC_CPP_BASE_UTF8_STRING_MOJOM_TRAITS_H_

#include <string>

#include "base/component_export.h"
#include "base/dcheck_is_on.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "mojo/public/mojom/base/utf8_string.mojom-shared.h"

namespace mojo {

template <>
struct COMPONENT_EXPORT(MOJO_BASE_TRAITS)
    StructTraits<mojo_base::mojom::Utf8StringDataView, std::string> {
#if DCHECK_IS_ON()
  static const std::string& data(const std::string& str);
#else
  static const std::string& data(const std::string& str) { return str; }
#endif

  static bool Read(mojo_base::mojom::Utf8StringDataView data, std::string* out);
};

}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BASE_UTF8_STRING_MOJOM_TRAITS_H_
