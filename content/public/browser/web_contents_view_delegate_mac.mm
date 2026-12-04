// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/web_contents_view_delegate.h"

#include <memory>

namespace content {

struct OwnedRWHVMacDelegate::ObjCStorage {
  NSObject<RenderWidgetHostViewMacDelegate>* __strong delegate;
};

OwnedRWHVMacDelegate::OwnedRWHVMacDelegate(
    NSObject<RenderWidgetHostViewMacDelegate>* delegate)
    : objc_storage_(std::make_unique<ObjCStorage>()) {
  objc_storage_->delegate = delegate;
}

OwnedRWHVMacDelegate::OwnedRWHVMacDelegate(OwnedRWHVMacDelegate&&) = default;

OwnedRWHVMacDelegate& OwnedRWHVMacDelegate::operator=(OwnedRWHVMacDelegate&&) =
    default;

OwnedRWHVMacDelegate::~OwnedRWHVMacDelegate() = default;

NSObject<RenderWidgetHostViewMacDelegate>* OwnedRWHVMacDelegate::Get() const {
  return objc_storage_->delegate;
}

OwnedRWHVMacDelegate WebContentsViewDelegate::GetDelegateForHost(
    RenderWidgetHost* render_widget_host,
    bool is_popup) {
  return OwnedRWHVMacDelegate(nil);
}

}  // namespace content
