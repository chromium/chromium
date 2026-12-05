// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/test/integration/web_apps/web_apps_sync_test_base.h"

#include "chrome/browser/ui/ui_features.h"

namespace web_app {

WebAppsSyncTestBase::WebAppsSyncTestBase(TestType test_type)
    : SyncTest(test_type) {
  // Disable preloading Top Chrome WebUIs (e.g. Tab Search) for each browser
  // window, which otherwise spawns and destroys extra WebContents/renderers
  // across the multiple profiles created in sync integration tests.
  scoped_feature_list_.InitAndDisableFeature(features::kPreloadTopChromeWebUI);
}

WebAppsSyncTestBase::~WebAppsSyncTestBase() = default;

}  // namespace web_app
