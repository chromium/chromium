// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feedback/report_unsafe_site_dialog.h"

namespace feedback {

// ReportUnsafeSiteDialog implementation for builds without Safe Browsing
// (safe_browsing_mode=0). Reporting unsafe sites goes through client-side
// detection, which is only built with Safe Browsing, so the dialog is never
// enabled here.

// static
bool ReportUnsafeSiteDialog::IsEnabled(const Profile& profile) {
  return false;
}

// static
void ReportUnsafeSiteDialog::Show(BrowserWindowInterface* browser) {}

}  // namespace feedback
