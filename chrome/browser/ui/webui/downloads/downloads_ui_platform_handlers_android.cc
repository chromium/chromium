// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/downloads/downloads_ui_platform_handlers.h"

#include <memory>

#include "base/check.h"
#include "chrome/browser/download/download_item_warning_data.h"

namespace downloads {

std::unique_ptr<CujTracker> CreateCujTracker() {
  // Android has no desktop browser window CUJ events; use the no-op base class.
  return std::make_unique<CujTracker>();
}

void DragDownload(const download::DownloadItem* item,
                  content::WebContents* web_contents,
                  bool from_touch) {
  CHECK(item);
  CHECK(web_contents);
  // Dragging a download out of the page is not supported on Android.
}

bool ShowEsbSettings(content::WebContents* web_contents) {
  // Returns false so the caller records no click; Android has no desktop
  // Enhanced Safe Browsing settings page with IPH.
  return false;
}

void PromptForScanningPassword(download::DownloadItem* item,
                               content::WebContents* web_contents) {
  CHECK(item);
  // Android has no download bubble for local password prompts.
}

void StartDeepScan(download::DownloadItem* item) {
  CHECK(item);
  // The downloads page never offers a deep scan prompt on Android.
}

void BypassDeepScan(download::DownloadItem* item) {
  CHECK(item);
  // The downloads page never offers a deep scan prompt on Android.
}

void MaybeTriggerDownloadWarningHatsSurvey(download::DownloadItem* item,
                                           Profile* profile,
                                           WarningSurveyType survey_type,
                                           int num_page_warnings) {
  CHECK(item);
  CHECK(profile);
  // Desktop download warning HaTS surveys are not used on Android.
}

void MaybeTriggerTrustSafetySurvey(
    download::DownloadItem* item,
    DownloadItemWarningData::WarningSurface surface,
    DownloadItemWarningData::WarningAction action) {
  CHECK(item);
  CHECK(surface == DownloadItemWarningData::WarningSurface::DOWNLOADS_PAGE ||
        surface == DownloadItemWarningData::WarningSurface::DOWNLOAD_PROMPT);
  CHECK(action == DownloadItemWarningData::WarningAction::PROCEED ||
        action == DownloadItemWarningData::WarningAction::DISCARD);
  // TrustSafetySentimentService is not used on Android.
}

void RegisterFileIconSource(Profile* profile) {
  CHECK(profile);
  // chrome://fileicon is not built on Android.
}

}  // namespace downloads
