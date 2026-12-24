// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_spare_test_base.h"

#include "base/test/run_until.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

content::WebContents* WaitForLoadedSpare(OmniboxPopupWebUIPool* pool,
                                         OmniboxPopupState state,
                                         content::WebContents* exclude) {
  if (!base::test::RunUntil(
          [&] { return pool->HasParkedWebUIContentForTesting(state); })) {
    ADD_FAILURE() << "No spare parked";
    return nullptr;
  }
  content::WebContents* spare = pool->GetParkedWebContentsForTesting(state);
  if (!spare || spare == exclude || !content::WaitForLoadStop(spare)) {
    ADD_FAILURE() << "Spare missing, not new, or failed to load";
    return nullptr;
  }
  return spare;
}
