// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dino/dino_bookmark_metrics_service.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "chrome/browser/dino/dino_metrics.h"
#include "chrome/browser/dino/dino_prefs.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_model_load_waiter.h"
#include "components/prefs/pref_service.h"
#include "url/gurl.h"

namespace dino {

namespace {

constexpr base::TimeDelta kRetentionWindow = base::Days(28);

}  // namespace

DinoBookmarkMetricsService::DinoBookmarkMetricsService(
    bookmarks::BookmarkModel* model,
    PrefService* pref_service)
    : model_(model), pref_service_(pref_service) {
  CHECK(model_);
  CHECK(pref_service_);
  bookmarks::ScheduleCallbackOnBookmarkModelLoad(
      *model_, base::BindOnce(&DinoBookmarkMetricsService::RecordMetrics,
                              weak_ptr_factory_.GetWeakPtr()));
}

DinoBookmarkMetricsService::~DinoBookmarkMetricsService() = default;

void DinoBookmarkMetricsService::Shutdown() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  model_ = nullptr;
  pref_service_ = nullptr;
}

void DinoBookmarkMetricsService::RecordMetrics() {
  const bool has_bookmark = model_->IsBookmarked(GURL("chrome://dino/"));
  RecordDinoHasBookmark(has_bookmark);

  if (!pref_service_->GetBoolean(prefs::kDinoGameBookmarkedFromIph) ||
      pref_service_->GetBoolean(prefs::kDinoGameBookmarkRetained28dLogged)) {
    return;
  }

  const base::Time save_time =
      pref_service_->GetTime(prefs::kDinoGameBookmarkSaveTimestamp);
  if (save_time.is_null() || base::Time::Now() - save_time < kRetentionWindow) {
    return;
  }

  RecordDinoSaverBookmarkRetained28d(has_bookmark);
  pref_service_->SetBoolean(prefs::kDinoGameBookmarkRetained28dLogged, true);
}

}  // namespace dino
