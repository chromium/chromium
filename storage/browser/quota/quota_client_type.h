// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef STORAGE_BROWSER_QUOTA_QUOTA_CLIENT_TYPE_H_
#define STORAGE_BROWSER_QUOTA_QUOTA_CLIENT_TYPE_H_

#include "base/containers/enum_set.h"

namespace storage {

// Identifies storage features for browser data deletion.
//
// Values are not expected to be persisted or logged. Enum members may be added,
// removed, and reordered without warning, but values must remain contiguous
// (with kMinValue/kMaxValue updated accordingly) because this enum is used in a
// base::EnumSet.
enum class QuotaClientType {
  kFileSystem = 1,
  kMinValue = kFileSystem,
  kIndexedDatabase = 2,
  kServiceWorkerCache = 3,
  kServiceWorker = 4,
  kBackgroundFetch = 5,
  kMaxValue = kBackgroundFetch,
};

// Set of QuotaClientType values.
using QuotaClientTypes = base::EnumSet<QuotaClientType>;

}  // namespace storage

#endif  // STORAGE_BROWSER_QUOTA_QUOTA_CLIENT_TYPE_H_
