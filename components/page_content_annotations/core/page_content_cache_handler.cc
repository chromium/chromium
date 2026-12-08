// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/page_content_cache_handler.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/page_content_annotations/core/page_content_cache.h"
#include "components/page_content_annotations/core/web_state_wrapper.h"

namespace page_content_annotations {

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// Keep in sync with PageContentExtractionAndCachingStatus in enums.xml.
// LINT.IfChange(PageContentExtractionAndCachingStatus)
enum class PageContentExtractionAndCachingStatus {
  kUnknown = 0,
  kExtractionObservedInForeground = 1,
  kExtractionObservedInBackground = 2,
  kContentsAvailableWhenBackgrounded = 3,
  kContentsNotAvailableWhenBackgrounded = 4,
  kContentsDeletedOnTabClose = 5,
  kContentsDeletedOnTabUpdate = 6,
  kMaxValue = kContentsDeletedOnTabUpdate,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/optimization/enums.xml:PageContentExtractionAndCachingStatus)

void RecordExtractionAndCachingStatus(
    PageContentExtractionAndCachingStatus status) {
  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentCache.ExtractionAndCachingStatus", status);
}

}  // namespace

PageContentCacheHandler::PageContentCacheHandler(
    os_crypt_async::OSCryptAsync* os_crypt_async,
    const base::FilePath& profile_path,
    base::TimeDelta max_context_age)
    : page_content_cache_(std::make_unique<PageContentCache>(os_crypt_async,
                                                             profile_path,
                                                             max_context_age)) {
}

PageContentCacheHandler::~PageContentCacheHandler() = default;

void PageContentCacheHandler::OnTabClosed(int64_t tab_id) {
  closed_tabs_.insert(tab_id);
  last_extraction_times_.erase(tab_id);
  RecordExtractionAndCachingStatus(
      PageContentExtractionAndCachingStatus::kContentsDeletedOnTabClose);
  page_content_cache_->RemovePageContentForTab(tab_id);
}

void PageContentCacheHandler::OnTabCloseUndone(int64_t tab_id) {
  // TODO(haileywang): It would be nice to also restore the deleted page
  // contents.
  closed_tabs_.erase(tab_id);
}

void PageContentCacheHandler::UpdateTabId(int64_t old_tab_id,
                                          int64_t new_tab_id) {
  page_content_cache_->UpdateTabId(old_tab_id, new_tab_id);
  if (old_tab_id == new_tab_id) {
    return;
  }
  if (auto it = last_extraction_times_.find(old_tab_id);
      it != last_extraction_times_.end()) {
    const base::Time extraction_time = it->second;
    last_extraction_times_.erase(it);
    last_extraction_times_[new_tab_id] = extraction_time;
  } else {
    last_extraction_times_.erase(new_tab_id);
  }
}

void PageContentCacheHandler::OnVisibilityChanged(
    std::optional<int64_t> tab_id,
    const WebStateWrapper& web_state,
    std::optional<optimization_guide::proto::PageContext> page_context,
    const base::Time& extraction_time) {
  if (!ShouldCachePageContent(tab_id, web_state, extraction_time)) {
    return;
  }
  if (!page_context) {
    RecordExtractionAndCachingStatus(PageContentExtractionAndCachingStatus::
                                         kContentsNotAvailableWhenBackgrounded);
    return;
  }
  last_extraction_times_[*tab_id] = extraction_time;
  // Even if background trigger is enabled, update the cache with available page
  // contents. This is to avoid losing context if tab was killed as soon as it
  // was hidden. If extraction succeeds, then cache would be updated again in
  // ProcessPageContentExtraction().

  page_content_cache_->CachePageContent(
      *tab_id, web_state.last_committed_url, web_state.navigation_timestamp,
      extraction_time, std::move(*page_context));
  RecordExtractionAndCachingStatus(PageContentExtractionAndCachingStatus::
                                       kContentsAvailableWhenBackgrounded);
}

void PageContentCacheHandler::OnNewNavigation(
    std::optional<int64_t> tab_id,
    const WebStateWrapper& web_state) {
  if (!tab_id || web_state.is_off_the_record) {
    return;
  }
  last_extraction_times_.erase(*tab_id);
  RecordExtractionAndCachingStatus(
      PageContentExtractionAndCachingStatus::kContentsDeletedOnTabUpdate);
  // Delete cached contents for the tab_id when page is updated.
  page_content_cache_->RemovePageContentForTab(*tab_id);
}

void PageContentCacheHandler::ProcessPageContentExtraction(
    std::optional<int64_t> tab_id,
    const WebStateWrapper& web_state,
    std::optional<optimization_guide::proto::PageContext> page_context,
    const base::Time& extraction_time) {
  if (!tab_id || web_state.is_off_the_record || IsTabClosed(tab_id.value())) {
    CHECK(!ShouldCachePageContent(tab_id, web_state));
    return;
  }

  // This method only handles the case when extraction finishes when tab is
  // already backgrounded. We do not cache contents for active tab since it can
  // be extracted on demand.
  CHECK_EQ(web_state.visibility == PageContentVisibility::kHidden,
           ShouldCachePageContent(tab_id, web_state));
  if (web_state.visibility == PageContentVisibility::kHidden) {
    CHECK(page_context);
    RecordExtractionAndCachingStatus(
        PageContentExtractionAndCachingStatus::kExtractionObservedInBackground);
    last_extraction_times_[*tab_id] = extraction_time;
    page_content_cache_->CachePageContent(
        *tab_id, web_state.last_committed_url, web_state.navigation_timestamp,
        extraction_time, std::move(*page_context));
  } else {
    last_extraction_times_.erase(*tab_id);
    RecordExtractionAndCachingStatus(
        PageContentExtractionAndCachingStatus::kExtractionObservedInForeground);
  }
}

bool PageContentCacheHandler::ShouldCachePageContent(
    std::optional<int64_t> tab_id,
    const WebStateWrapper& web_state,
    base::Time extraction_time) const {
  if (!tab_id || web_state.is_off_the_record ||
      web_state.visibility != PageContentVisibility::kHidden ||
      IsTabClosed(*tab_id)) {
    return false;
  }
  if (!extraction_time.is_null()) {
    if (auto it = last_extraction_times_.find(*tab_id);
        it != last_extraction_times_.end() && it->second == extraction_time) {
      return false;
    }
  }
  return true;
}

bool PageContentCacheHandler::IsTabClosed(int64_t tab_id) const {
  return closed_tabs_.count(tab_id) > 0;
}

}  // namespace page_content_annotations
