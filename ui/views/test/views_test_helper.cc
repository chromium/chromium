// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/test/views_test_helper.h"

#include <memory>
#include <utility>

#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/views/test/test_views_delegate.h"

namespace views {

ViewsTestHelper::ViewsTestHelper(
    std::unique_ptr<TestViewsDelegate> views_delegate)
    : test_views_delegate_(views_delegate
                               ? std::move(views_delegate)
                               : std::make_unique<TestViewsDelegate>()) {
  // OS clipboard is a global resource, which causes flakiness when unit tests
  // run in parallel. So, use a per-instance test clipboard.
  ui::TestClipboard::CreateForCurrentThread();
}

ViewsTestHelper::~ViewsTestHelper() {
  ui::Clipboard::DestroyClipboardForCurrentThread();
}

gfx::NativeWindow ViewsTestHelper::GetContext() {
  return gfx::NativeWindow();
}

}  // namespace views
