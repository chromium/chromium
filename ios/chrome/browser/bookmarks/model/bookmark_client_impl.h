// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_BOOKMARKS_MODEL_BOOKMARK_CLIENT_IMPL_H_
#define IOS_CHROME_BROWSER_BOOKMARKS_MODEL_BOOKMARK_CLIENT_IMPL_H_

#import <stddef.h>
#import <stdint.h>

#import <map>
#import <memory>
#import <string>

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "components/power_bookmarks/core/bookmark_client_base.h"

class BookmarkUndoService;
class GURL;
class PrefService;

namespace bookmarks {
class BookmarkModel;
class ManagedBookmarkService;
}  // namespace bookmarks

namespace favicon {
class FaviconService;
}  // namespace favicon

namespace history {
class HistoryService;
}  // namespace history

namespace sync_bookmarks {
class BookmarkSyncService;
}  // namespace sync_bookmarks

class BookmarkClientImpl : public power_bookmarks::BookmarkClientBase {
 public:
  using FaviconServiceGetter =
      base::RepeatingCallback<favicon::FaviconService*()>;
  using HistoryServiceGetter =
      base::RepeatingCallback<history::HistoryService*()>;

  // `prefs`, `favicon_service_getter`, and `history_service_getter` must be
  // non-null.
  BookmarkClientImpl(
      PrefService* prefs,
      bookmarks::ManagedBookmarkService* managed_bookmark_service,
      sync_bookmarks::BookmarkSyncService*
          local_or_syncable_bookmark_sync_service,
      sync_bookmarks::BookmarkSyncService* account_bookmark_sync_service,
      BookmarkUndoService* bookmark_undo_service,
      FaviconServiceGetter favicon_service_getter,
      HistoryServiceGetter history_service_getter);

  BookmarkClientImpl(const BookmarkClientImpl&) = delete;
  BookmarkClientImpl& operator=(const BookmarkClientImpl&) = delete;

  ~BookmarkClientImpl() override;

  // bookmarks::BookmarkClient:
  void Init(bookmarks::BookmarkModel* model) override;
  void RequiredRecoveryToLoad(
      const std::multimap<int64_t, int64_t>&
          local_or_syncable_reassigned_ids_per_old_id) override;
  base::CancelableTaskTracker::TaskId GetFaviconImageForPageURL(
      const GURL& page_url,
      favicon_base::FaviconImageCallback callback,
      base::CancelableTaskTracker* tracker) override;
  bool SupportsTypedCountForUrls() override;
  void GetTypedCountForUrls(UrlTypedCountMap* url_typed_count_map) override;
  bookmarks::LoadManagedNodeCallback GetLoadManagedNodeCallback() override;
  bool IsSyncFeatureEnabledIncludingBookmarks() override;
  bool CanSetPermanentNodeTitle(
      const bookmarks::BookmarkNode* permanent_node) override;
  bool IsNodeManaged(const bookmarks::BookmarkNode* node) override;
  bookmarks::BookmarkFormFactor GetBookmarkFormFactor() override;
  std::string EncodeLocalOrSyncableBookmarkSyncMetadata() override;
  std::string EncodeAccountBookmarkSyncMetadata() override;
  void DecodeLocalOrSyncableBookmarkSyncMetadata(
      const std::string& metadata_str,
      const base::RepeatingClosure& schedule_save_closure) override;
  DecodeAccountBookmarkSyncMetadataResult DecodeAccountBookmarkSyncMetadata(
      const std::string& metadata_str,
      const base::RepeatingClosure& schedule_save_closure) override;
  void OnBookmarkNodeRemovedUndoable(
      const bookmarks::BookmarkNode* parent,
      size_t index,
      std::unique_ptr<bookmarks::BookmarkNode> node) override;
  void SchedulePersistentTimerForDailyMetrics(
      base::RepeatingClosure metrics_callback) override;
  void GetEncryptor(base::OnceCallback<
                    void(scoped_refptr<os_crypt_async::Encryptor> encryptor)>
                        callback) override;

 private:
  // Pointer to the PrefService. Must outlive `BookmarkClientImpl`.
  const raw_ptr<PrefService> prefs_;

  // Pointer to the ManagedBookmarkService responsible for bookmark policy. May
  // be null during testing.
  const raw_ptr<bookmarks::ManagedBookmarkService> managed_bookmark_service_;

  // Pointers to the two BookmarkSyncService instances responsible for encoding
  // and decoding sync metadata persisted together with the bookmarks model.
  const raw_ptr<sync_bookmarks::BookmarkSyncService>
      local_or_syncable_bookmark_sync_service_;
  const raw_ptr<sync_bookmarks::BookmarkSyncService>
      account_bookmark_sync_service_;

  // Pointer to BookmarkUndoService, responsible for making operations undoable.
  const raw_ptr<BookmarkUndoService> bookmark_undo_service_;

  // Callbacks to lazily retrieve `FaviconService` and `HistoryService`,
  // avoiding a circular `KeyedService` factory dependency with
  // `HistoryServiceFactory` (which depends on `BookmarkModelFactory`).
  FaviconServiceGetter favicon_service_getter_;
  HistoryServiceGetter history_service_getter_;

  raw_ptr<bookmarks::BookmarkModel> model_ = nullptr;
};

#endif  // IOS_CHROME_BROWSER_BOOKMARKS_MODEL_BOOKMARK_CLIENT_IMPL_H_
