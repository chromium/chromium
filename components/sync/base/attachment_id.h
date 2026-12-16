// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_BASE_ATTACHMENT_ID_H_
#define COMPONENTS_SYNC_BASE_ATTACHMENT_ID_H_

#include <string>

#include "base/types/strong_alias.h"

namespace syncer {

// Server-generated opaque identifier for a committed Sync blob attachment.
using AttachmentId = base::StrongAlias<class AttachmentIdTag, std::string>;

}  // namespace syncer

#endif  // COMPONENTS_SYNC_BASE_ATTACHMENT_ID_H_
