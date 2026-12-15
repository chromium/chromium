// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT_MOJOM_TRAITS_H_
#define COMPONENTS_REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT_MOJOM_TRAITS_H_

#include <stdint.h>

#include <vector>

#include "base/component_export.h"
#include "base/files/file_path.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.mojom-shared.h"
#include "mojo/public/cpp/bindings/struct_traits.h"

namespace mojo {

template <>
struct COMPONENT_EXPORT(REMOTE_COCOA_FILE_PATH_WITH_ACCESS_GRANT_MOJOM)
    StructTraits<remote_cocoa::mojom::FilePathWithAccessGrantDataView,
                 remote_cocoa::FilePathWithAccessGrant> {
  static const base::FilePath& path(
      const remote_cocoa::FilePathWithAccessGrant& input) {
    return input.path_without_acquiring_access();
  }

  static const std::vector<uint8_t>& access_grant(
      const remote_cocoa::FilePathWithAccessGrant& input) {
    return input.access_grant();
  }

  static bool Read(remote_cocoa::mojom::FilePathWithAccessGrantDataView data,
                   remote_cocoa::FilePathWithAccessGrant* out);
};

}  // namespace mojo

#endif  // COMPONENTS_REMOTE_COCOA_COMMON_FILE_PATH_WITH_ACCESS_GRANT_MOJOM_TRAITS_H_
