// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SERVICES_STORAGE_SERVICE_WORKER_SERVICE_WORKER_FEATURES_H_
#define COMPONENTS_SERVICES_STORAGE_SERVICE_WORKER_SERVICE_WORKER_FEATURES_H_

#include "base/component_export.h"
#include "base/feature_list.h"

namespace storage {

// Kill-switch controlling persistence of Service Worker Connection-Allowlist
// policies in `ServiceWorkerDatabase`.
COMPONENT_EXPORT(STORAGE_FEATURES)
BASE_DECLARE_FEATURE(kServiceWorkerPersistConnectionAllowlists);

}  // namespace storage

#endif  // COMPONENTS_SERVICES_STORAGE_SERVICE_WORKER_SERVICE_WORKER_FEATURES_H_
