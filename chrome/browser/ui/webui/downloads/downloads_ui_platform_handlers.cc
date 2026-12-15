// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/downloads/downloads_ui_platform_handlers.h"

namespace downloads {

CujTracker::CujTracker() = default;

CujTracker::~CujTracker() = default;

void CujTracker::MaybeCacheHostWindow(content::WebContents* web_contents) {}

void CujTracker::OnFileOpened() {}

void CujTracker::OnPageDismissed() {}

}  // namespace downloads
