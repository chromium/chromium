// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_TEST_SCOPED_VIEWS_TEST_HELPER_H_
#define UI_VIEWS_TEST_SCOPED_VIEWS_TEST_HELPER_H_

#include <memory>

#include "ui/gfx/native_ui_types.h"
#include "ui/views/test/test_views_delegate.h"
#include "ui/views/test/views_test_helper.h"

namespace views {

// Deprecated wrapper around `ViewsTestHelper`.
// TODO(crbug.com/592382060): Remove once callers migrate to
// `ViewsTestHelper::Create()`.
class ScopedViewsTestHelper {
 public:
  explicit ScopedViewsTestHelper(
      std::unique_ptr<TestViewsDelegate> views_delegate = nullptr);
  ScopedViewsTestHelper(const ScopedViewsTestHelper&) = delete;
  ScopedViewsTestHelper& operator=(const ScopedViewsTestHelper&) = delete;
  ~ScopedViewsTestHelper();

  gfx::NativeWindow GetContext() { return test_helper_->GetContext(); }

  TestViewsDelegate* test_views_delegate() {
    return test_helper_->test_views_delegate();
  }

 private:
  std::unique_ptr<ViewsTestHelper> test_helper_;
};

}  // namespace views

#endif  // UI_VIEWS_TEST_SCOPED_VIEWS_TEST_HELPER_H_
