// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/history/chrome_history_client.h"

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/time/time.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/history/chrome_history_backend_client.h"
#include "chrome/browser/history/history_utils.h"
#include "chrome/browser/profiles/sql_init_error_message_ids.h"
#include "chrome/browser/ui/profiles/profile_error_dialog.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/model_loader.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_service.h"

ChromeHistoryClient::ChromeHistoryClient(
    bookmarks::BookmarkModel* bookmark_model) {
  if (bookmark_model) {
    bookmark_model_observation_.Observe(bookmark_model);
  }
}

ChromeHistoryClient::~ChromeHistoryClient() = default;

void ChromeHistoryClient::OnHistoryServiceCreated(
    history::HistoryService* history_service) {
  if (base::FeatureList::IsEnabled(history::kDeferHistoryBackendInit)) {
    // If history backend initialization was deferred during startup, schedule
    // it once browser startup tasks have completed. This is the fallback for
    // profiles with no browser window presenting during startup; see
    // `HistoryServiceFactory::OnBrowserWindowPresented()`.
    AfterStartupTaskUtils::PostTask(
        FROM_HERE, base::SequencedTaskRunner::GetCurrentDefault(),
        base::BindOnce(&history::HistoryService::EnsureBackendInitScheduled,
                       history_service->AsWeakPtr()));
  }
  if (bookmarks::BookmarkModel* bookmark_model =
          bookmark_model_observation_.GetSource()) {
    on_bookmarks_removed_ =
        base::BindRepeating(&history::HistoryService::URLsNoLongerBookmarked,
                            base::Unretained(history_service));
    favicons_changed_subscription_ =
        history_service->AddFaviconsChangedCallback(
            base::BindRepeating(&bookmarks::BookmarkModel::OnFaviconsChanged,
                                base::Unretained(bookmark_model)));
  }
}

bool ChromeHistoryClient::CanDeferBackendInit() const {
  return !AfterStartupTaskUtils::IsBrowserStartupComplete() &&
         base::FeatureList::IsEnabled(history::kDeferHistoryBackendInit);
}

void ChromeHistoryClient::Shutdown() {
  favicons_changed_subscription_ = {};
  bookmark_model_observation_.Reset();
}

history::CanAddURLCallback ChromeHistoryClient::GetThreadSafeCanAddURLCallback()
    const {
  return base::BindRepeating(&CanAddURLToHistory);
}

void ChromeHistoryClient::NotifyProfileError(sql::InitStatus init_status,
                                             const std::string& diagnostics) {
  ShowProfileErrorDialog(ProfileErrorType::HISTORY,
                         SqlInitStatusToMessageId(init_status), diagnostics);
}

std::unique_ptr<history::HistoryBackendClient>
ChromeHistoryClient::CreateBackendClient() {
  bookmarks::BookmarkModel* bookmark_model =
      bookmark_model_observation_.GetSource();
  return std::make_unique<ChromeHistoryBackendClient>(
      bookmark_model ? bookmark_model->model_loader() : nullptr);
}

void ChromeHistoryClient::UpdateBookmarkLastUsedTime(int64_t bookmark_node_id,
                                                     base::Time time) {
  bookmarks::BookmarkModel* bookmark_model =
      bookmark_model_observation_.GetSource();
  if (!bookmark_model) {
    return;
  }
  const bookmarks::BookmarkNode* node =
      bookmark_model->GetNodeById(bookmark_node_id);
  // This call is async so the BookmarkNode could have already been deleted.
  if (!node) {
    return;
  }
  bookmark_model->UpdateLastUsedTime(node, time, /*just_opened=*/true);
}

void ChromeHistoryClient::BookmarkModelChanged() {
}

void ChromeHistoryClient::BookmarkModelBeingDeleted() {
  bookmark_model_observation_.Reset();
}

void ChromeHistoryClient::BookmarkNodeRemoved(
    const bookmarks::BookmarkNode* parent,
    size_t old_index,
    const bookmarks::BookmarkNode* node,
    const std::set<GURL>& removed_urls,
    const base::Location& location) {
  BaseBookmarkModelObserver::BookmarkNodeRemoved(parent, old_index, node,
                                                 removed_urls, location);
  if (on_bookmarks_removed_)
    on_bookmarks_removed_.Run(removed_urls);
}

void ChromeHistoryClient::BookmarkAllUserNodesRemoved(
    const std::set<GURL>& removed_urls,
    const base::Location& location) {
  BaseBookmarkModelObserver::BookmarkAllUserNodesRemoved(removed_urls,
                                                         location);
  if (on_bookmarks_removed_)
    on_bookmarks_removed_.Run(removed_urls);
}
