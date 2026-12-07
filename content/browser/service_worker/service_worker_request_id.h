// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_SERVICE_WORKER_SERVICE_WORKER_REQUEST_ID_H_
#define CONTENT_BROWSER_SERVICE_WORKER_SERVICE_WORKER_REQUEST_ID_H_

#include "base/types/id_type.h"

namespace content {

// Opaque 64-bit identifier for an in-flight request tracked by a single
// ServiceWorkerVersion instance. Default-constructed values are null (0);
// generated IDs start at 1 and are unique within the owning version.
using ServiceWorkerRequestId = base::IdType64<class ServiceWorkerRequestIdTag>;

}  // namespace content

#endif  // CONTENT_BROWSER_SERVICE_WORKER_SERVICE_WORKER_REQUEST_ID_H_
