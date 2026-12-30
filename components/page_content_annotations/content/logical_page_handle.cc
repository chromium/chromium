// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/logical_page_handle.h"

#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/page.h"

namespace page_content_annotations {

LogicalPageHandle::LogicalPageHandle(base::PassKey<PageContext>,
                                     content::Page& page)
    : page_(page) {}

LogicalPageHandle::~LogicalPageHandle() {
  is_invalidated_ = true;
  weak_ptr_factory_.InvalidateWeakPtrs();
  invalidated_callbacks_.Notify();
}

base::WeakPtr<LogicalPageHandle> LogicalPageHandle::GetWeakPtr() {
  CHECK(!is_invalidated_);
  return weak_ptr_factory_.GetWeakPtr();
}

base::CallbackListSubscription LogicalPageHandle::RegisterInvalidatedCallback(
    base::OnceClosure callback) {
  CHECK(!is_invalidated_);
  return invalidated_callbacks_.Add(std::move(callback));
}

}  // namespace page_content_annotations
