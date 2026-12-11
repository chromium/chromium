// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/test/scoped_views_test_helper.h"

#include <memory>
#include <utility>

namespace views {

ScopedViewsTestHelper::ScopedViewsTestHelper(
    std::unique_ptr<TestViewsDelegate> views_delegate)
    : test_helper_(ViewsTestHelper::Create(std::move(views_delegate))) {}

ScopedViewsTestHelper::~ScopedViewsTestHelper() = default;

}  // namespace views
