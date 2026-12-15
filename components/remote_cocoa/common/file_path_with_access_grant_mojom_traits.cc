// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/remote_cocoa/common/file_path_with_access_grant_mojom_traits.h"

#include <stdint.h>

#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/files/file_path.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.mojom.h"

namespace mojo {

// static
bool StructTraits<remote_cocoa::mojom::FilePathWithAccessGrantDataView,
                  remote_cocoa::FilePathWithAccessGrant>::
    Read(remote_cocoa::mojom::FilePathWithAccessGrantDataView data,
         remote_cocoa::FilePathWithAccessGrant* out) {
  base::FilePath path;
  if (!data.ReadPath(&path)) {
    return false;
  }

  std::vector<uint8_t> access_grant;
  if (!data.ReadAccessGrant(&access_grant)) {
    return false;
  }

  if (access_grant.size() > remote_cocoa::kMaxFileAccessGrantSize.InBytes()) {
    return false;
  }

  if (!access_grant.empty() && (path.empty() || !path.IsAbsolute())) {
    return false;
  }

  *out = remote_cocoa::FilePathWithAccessGrant(std::move(path),
                                               std::move(access_grant));
  return true;
}

}  // namespace mojo
