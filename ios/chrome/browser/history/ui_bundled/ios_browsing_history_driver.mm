// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/history/ui_bundled/ios_browsing_history_driver.h"

#import <utility>

#import "base/check.h"
#import "base/strings/utf_string_conversions.h"
#import "components/browsing_data/core/history_notice_utils.h"
#import "components/history/core/common/pref_names.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/crash_report/model/crash_helper.h"
#import "ios/chrome/browser/history/model/history_utils.h"
#import "ios/chrome/browser/history/ui_bundled/history_consumer.h"
#import "ios/chrome/browser/history/ui_bundled/ios_browsing_history_driver_delegate.h"

using history::BrowsingHistoryService;

#pragma mark - IOSBrowsingHistoryDriver

IOSBrowsingHistoryDriver::IOSBrowsingHistoryDriver(
    PrefService* prefs,
    IOSBrowsingHistoryDriverDelegate* delegate)
    : prefs_(prefs), delegate_(delegate) {
  CHECK(prefs_);
  CHECK(delegate_);
}

IOSBrowsingHistoryDriver::~IOSBrowsingHistoryDriver() = default;

#pragma mark - Private methods

void IOSBrowsingHistoryDriver::OnQueryComplete(
    const std::vector<BrowsingHistoryService::HistoryEntry>& results,
    const BrowsingHistoryService::QueryResultsInfo& query_results_info,
    base::OnceClosure continuation_closure) {
  delegate_->HistoryQueryCompleted(results, query_results_info,
                                   std::move(continuation_closure));
}

void IOSBrowsingHistoryDriver::OnRemoveVisitsComplete() {
  // Ignored.
}

void IOSBrowsingHistoryDriver::OnRemoveVisitsFailed() {
  // Ignored.
}

void IOSBrowsingHistoryDriver::OnRemoveVisits(
    const std::vector<history::ExpireHistoryArgs>& expire_list) {
  if (expire_list.empty()) {
    return;
  }
  // The URL saved in PreviousSessionInfo may be one of the deleted entries. It
  // is a single recent URL, so clear it without comparing.
  crash_helper::ClearPreviousSessionURL();
}

void IOSBrowsingHistoryDriver::HistoryDeleted() {
  delegate_->HistoryWasDeleted();
}

void IOSBrowsingHistoryDriver::HasOtherFormsOfBrowsingHistory(
    bool has_other_forms,
    bool has_synced_results) {
  delegate_->ShowNoticeAboutOtherFormsOfBrowsingHistory(has_other_forms);
}

bool IOSBrowsingHistoryDriver::AllowHistoryDeletions() {
  return prefs_->GetBoolean(prefs::kAllowDeletingBrowserHistory);
}

bool IOSBrowsingHistoryDriver::ShouldHideWebHistoryUrl(const GURL& url) {
  return !ios::CanAddURLToHistory(url);
}

void IOSBrowsingHistoryDriver::ShouldShowNoticeAboutOtherFormsOfBrowsingHistory(
    const syncer::SyncService* sync_service,
    history::WebHistoryService* history_service,
    base::OnceCallback<void(bool)> callback) {
  browsing_data::ShouldShowNoticeAboutOtherFormsOfBrowsingHistory(
      sync_service, history_service, std::move(callback));
}
