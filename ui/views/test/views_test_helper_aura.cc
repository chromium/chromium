// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/test/views_test_helper_aura.h"

#include <memory>

#include "base/check.h"

namespace views {

// static
std::unique_ptr<ViewsTestHelper> ViewsTestHelper::Create() {
  return std::make_unique<ViewsTestHelperAura>();
}

ViewsTestHelperAura::ViewsTestHelperAura() = default;

ViewsTestHelperAura::~ViewsTestHelperAura() {
  CHECK(!is_set_up_);
}

void ViewsTestHelperAura::SetUp() {
  CHECK(!is_set_up_);
  is_set_up_ = true;
  aura_test_helper_.SetUp();
}

void ViewsTestHelperAura::TearDown() {
  CHECK(is_set_up_);
  is_set_up_ = false;
  aura_test_helper_.TearDown();
}

gfx::NativeWindow ViewsTestHelperAura::GetContext() {
  return aura_test_helper_.GetContext();
}

}  // namespace views
