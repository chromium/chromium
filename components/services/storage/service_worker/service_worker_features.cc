// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/services/storage/service_worker/service_worker_features.h"

#include "base/feature_list.h"

namespace storage {

BASE_FEATURE(kServiceWorkerPersistConnectionAllowlists,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace storage
