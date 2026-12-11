// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "ui/aura/test/aura_test_helper.h"
#include "ui/views/test/views_test_helper.h"

namespace views {

namespace {

class ViewsTestHelperAura final : public ViewsTestHelper {
 public:
  explicit ViewsTestHelperAura(
      std::unique_ptr<TestViewsDelegate> views_delegate)
      : ViewsTestHelper(std::move(views_delegate)) {
    aura_test_helper_.SetUp();
  }
  ViewsTestHelperAura(const ViewsTestHelperAura&) = delete;
  ViewsTestHelperAura& operator=(const ViewsTestHelperAura&) = delete;
  ~ViewsTestHelperAura() override { aura_test_helper_.TearDown(); }

  // ViewsTestHelper:
  gfx::NativeWindow GetContext() override {
    return aura_test_helper_.GetContext();
  }

 private:
  aura::test::AuraTestHelper aura_test_helper_;
};

}  // namespace

// static
std::unique_ptr<ViewsTestHelper> ViewsTestHelper::Create(
    std::unique_ptr<TestViewsDelegate> views_delegate) {
  return std::make_unique<ViewsTestHelperAura>(std::move(views_delegate));
}

}  // namespace views
