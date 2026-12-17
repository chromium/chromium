// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_INTERNAL_COMMON_DOWNLOAD_UTILS_INTERNAL_H_
#define COMPONENTS_DOWNLOAD_INTERNAL_COMMON_DOWNLOAD_UTILS_INTERNAL_H_

#include "build/build_config.h"
#include "components/download/public/common/download_export.h"

namespace base {
class FilePath;
}  // namespace base

namespace download {

#if BUILDFLAG(IS_ANDROID)
// Selects the `file_name` to return from `CreateIntermediateUri()` for a
// non-empty intermediate `content_path`. Prefers `queried_display_name` when
// available; otherwise falls back to `suggested_name` only when `current_path`
// was not already a content URI, so an unverified prior URI's reported name is
// never echoed back as an authoritative provider display name.
COMPONENTS_DOWNLOAD_EXPORT base::FilePath SelectIntermediateUriDisplayName(
    const base::FilePath& current_path,
    const base::FilePath& queried_display_name,
    const base::FilePath& suggested_name);
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_INTERNAL_COMMON_DOWNLOAD_UTILS_INTERNAL_H_
