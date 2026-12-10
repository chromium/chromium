// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/logical_page_handle.h"

#include <utility>

#include "base/functional/callback.h"
#include "content/public/browser/page.h"

namespace page_content_annotations {

LogicalPageHandle::LogicalPageHandle(base::PassKey<PageContext>,
                                     content::Page& page)
    : page_(page) {}

LogicalPageHandle::~LogicalPageHandle() {
  will_invalidate_callbacks_.Notify();
}

base::CallbackListSubscription
LogicalPageHandle::RegisterWillInvalidateCallback(base::OnceClosure callback) {
  return will_invalidate_callbacks_.Add(std::move(callback));
}

}  // namespace page_content_annotations
