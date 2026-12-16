// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_BUCKETS_BUCKET_UTILS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_BUCKETS_BUCKET_UTILS_H_

#include <string_view>

#include "third_party/blink/public/common/common_export.h"

namespace blink {

// Returns true if `name` is a valid custom (non-default) storage bucket name.
// Details on bucket name validation are specified in [1].
//
// [1]: https://wicg.github.io/storage-buckets/#validate-a-bucket-name
BLINK_COMMON_EXPORT bool IsValidCustomBucketName(std::string_view name);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_BUCKETS_BUCKET_UTILS_H_
