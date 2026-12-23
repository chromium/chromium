// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BOOKMARKS_ANDROID_BOOKMARK_BRIDGE_H_
#define CHROME_BROWSER_BOOKMARKS_ANDROID_BOOKMARK_BRIDGE_H_

#include <cstdint>
#include <memory>
#include <set>
#include <string>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "chrome/browser/bookmarks/android/jni_headers/BookmarkBridge_shared_jni.h"
#include "chrome/browser/partnerbookmarks/partner_bookmarks_shim.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/reading_list/android/reading_list_manager.h"
#include "chrome/browser/reading_list/android/reading_list_manager_impl.h"
#include "components/bookmarks/browser/base_bookmark_model_observer.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/scoped_group_bookmark_actions.h"
#include "components/bookmarks/common/android/bookmark_id.h"
#include "components/bookmarks/managed/managed_bookmark_service.h"
#include "components/power_bookmarks/core/power_bookmark_utils.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/reading_list/core/dual_reading_list_model.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/reading_list/core/reading_list_model_observer.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

class BookmarkBridgeTest;

namespace bookmarks {
struct BookmarkNodeData;
}  // namespace bookmarks

// Values for a bitmask used to refer to a collection of bookmark nodes.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.bookmarks
// GENERATED_JAVA_IS_FLAG: true
enum BookmarkNodeMaskBit {
  NONE = 0,

  // LINT.IfChange(IndividualBits)
  ACCOUNT_BOOKMARK_BAR = 1,
  ACCOUNT_MOBILE = 1 << 1,
  ACCOUNT_OTHER = 1 << 2,
  ACCOUNT_READING_LIST = 1 << 3,
  BOOKMARK_BAR = 1 << 4,
  MANAGED = 1 << 5,
  MOBILE = 1 << 6,
  OTHER = 1 << 7,
  READING_LIST = 1 << 8,
  // LINT.ThenChange(:AllBits)

  // LINT.IfChange(AllBits)
  ALL = ACCOUNT_BOOKMARK_BAR | ACCOUNT_MOBILE | ACCOUNT_OTHER |
        ACCOUNT_READING_LIST | BOOKMARK_BAR | MANAGED | MOBILE | OTHER |
        READING_LIST,
  // LINT.ThenChange(:IndividualBits)

  ACCOUNT_AND_LOCAL_BOOKMARK_BAR = ACCOUNT_BOOKMARK_BAR | BOOKMARK_BAR,
};

// The delegate to fetch bookmarks information for the Android native
// bookmark page. This fetches the bookmarks, title, urls, folder
// hierarchy.
// The life cycle of the bridge is controlled by the BookmarkModel through the
// user data pattern. Native side of the bridge owns its Java counterpart.
class BookmarkBridge : public ProfileObserver,
                       public bookmarks::BaseBookmarkModelObserver,
                       public PartnerBookmarksShim::Observer,
                       public reading_list::ReadingListManager::Observer,
                       public ReadingListModelObserver,
                       public signin::IdentityManager::Observer,
                       public base::SupportsUserData::Data {
 public:
  // All of the injected pointers must be non-null and must outlive `this`.
  BookmarkBridge(Profile* profile,
                 bookmarks::BookmarkModel* model,
                 bookmarks::ManagedBookmarkService* managed_bookmark_service,
                 reading_list::DualReadingListModel* dual_reading_list_model,
                 PartnerBookmarksShim* partner_bookmarks_shim,
                 signin::IdentityManager* identity_manager);

  BookmarkBridge(const BookmarkBridge&) = delete;
  BookmarkBridge& operator=(const BookmarkBridge&) = delete;
  ~BookmarkBridge() override;

  // Destroy the native object from Java.
  void Destroy();
  // Gets a reference to Java portion of the bridge.
  jni_zero::ScopedJavaLocalRef<JBookmarkModel> GetJavaBookmarkModel();
  int GetBookmarkType(const bookmarks::BookmarkNode* node);
  const bookmarks::BookmarkNode* GetParentNode(
      const bookmarks::BookmarkNode* node);

  bool AreAccountBookmarkFoldersActive();

  jni_zero::ScopedJavaLocalRef<JBookmarkId>
  GetMostRecentlyAddedUserBookmarkIdForUrl(JNIEnv* env, const GURL& url);
  const bookmarks::BookmarkNode* GetMostRecentlyAddedUserBookmarkIdForUrlImpl(
      const GURL& url);

  bool IsDoingExtensiveChanges();

  bool IsEditBookmarksEnabled() const;

  void LoadEmptyPartnerBookmarkShimForTesting();

  // Loads a fake partner bookmarks shim for testing.
  // This is used in BookmarkBridgeTest.java.
  void LoadFakePartnerBookmarkShimForTesting();

  jni_zero::ScopedJavaLocalRef<JBookmarkItem> GetBookmarkById(int64_t id,
                                                              int32_t type);

  void GetTopLevelFolderIds(JNIEnv* env,
                            int32_t j_force_visible_mask,
                            jni_zero::JavaRef<JList<JBookmarkId>> j_result_obj);
  std::vector<const bookmarks::BookmarkNode*> GetTopLevelFolderIdsImpl(
      BookmarkNodeMaskBit force_visible_mask);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetRootFolderId(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetMobileFolderId(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetOtherFolderId(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetDesktopFolderId(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetAccountMobileFolderId(
      JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetAccountOtherFolderId(
      JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetAccountDesktopFolderId(
      JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetPartnerFolderId(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetLocalOrSyncableReadingListFolder(
      JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetAccountReadingListFolder(
      JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetDefaultReadingListFolder(
      JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetDefaultBookmarkFolder(
      JNIEnv* env);

  std::string GetBookmarkGuidByIdForTesting(int64_t id, int32_t type);

  void GetChildIds(JNIEnv* env,
                   int64_t id,
                   int32_t type,
                   jni_zero::JavaRef<JList<JBookmarkId>> j_result_obj);
  std::vector<const bookmarks::BookmarkNode*> GetChildIdsImpl(
      const bookmarks::BookmarkNode* parent);

  int32_t GetChildCount(int64_t id, int32_t type);

  jni_zero::ScopedJavaLocalRef<JBookmarkId> GetChildAt(JNIEnv* env,
                                                       int64_t id,
                                                       int32_t type,
                                                       int32_t index);

  void ReorderChildren(JNIEnv* env,
                       jni_zero::JavaRef<JBookmarkId> j_bookmark_id_obj,
                       jni_zero::JavaRef<JArray<int64_t>> arr);

  // Get the number of bookmarks in the sub tree of the specified bookmark node.
  // The specified node must be of folder type.
  int32_t GetTotalBookmarkCount(int64_t id, int32_t type);

  void SetBookmarkTitle(int64_t id, int32_t type, const std::u16string& title);

  void SetBookmarkUrl(int64_t id, int32_t type, const GURL& url);

  void SetPowerBookmarkMeta(JNIEnv* env,
                            int64_t id,
                            int32_t type,
                            jni_zero::JavaRef<JArray<int8_t>> bytes);

  jni_zero::ScopedJavaLocalRef<JArray<int8_t>>
  GetPowerBookmarkMeta(JNIEnv* env, int64_t id, int32_t type);

  void DeletePowerBookmarkMeta(int64_t id, int32_t type);

  bool DoesBookmarkExist(int64_t id, int32_t type);

  bool IsFolderVisible(int64_t id, int32_t type);

  void SearchBookmarks(JNIEnv* env,
                       jni_zero::JavaRef<JList<JBookmarkId>> j_list,
                       const std::u16string& query,
                       jni_zero::JavaRef<JArray<jstring>> j_tags,
                       int32_t type,
                       int32_t max_results);
  std::vector<const bookmarks::BookmarkNode*> SearchBookmarksImpl(
      power_bookmarks::PowerBookmarkQueryFields& query,
      int max_results);

  void GetBookmarksOfType(JNIEnv* env,
                          jni_zero::JavaRef<JList<JBookmarkId>> j_list,
                          int32_t type);

  jni_zero::ScopedJavaLocalRef<JBookmarkId> AddFolder(
      JNIEnv* env,
      jni_zero::JavaRef<JBookmarkId> j_parent_id_obj,
      int32_t index,
      const std::u16string& title);

  void DeleteBookmark(JNIEnv* env,
                      jni_zero::JavaRef<JBookmarkId> j_bookmark_id_obj);

  void DeleteBookmarkImpl(const bookmarks::BookmarkNode* node, int type);

  void CopyToClipboard(JNIEnv* env,
                       jni_zero::JavaRef<JBookmarkId> j_bookmark_id_obj,
                       bool is_off_the_record);

  void CopyToClipboardImpl(const bookmarks::BookmarkNode* node,
                           bool is_off_the_record);

  void CutToClipboard(JNIEnv* env,
                      jni_zero::JavaRef<JBookmarkId> j_bookmark_id_obj,
                      bool is_off_the_record);

  void CutToClipboardImpl(const bookmarks::BookmarkNode* node,
                          bool is_off_the_record);

  // Checks whether clipboard metadata contains pasteable bookmark/URL formats
  // for `j_parent_id_obj`. Invokes `callback` synchronously with `false` when
  // the parent is null/missing, invalid, or non-writable (or the model is
  // unloaded), and otherwise runs `callback` synchronously or asynchronously
  // with the probe result (dropped if `BookmarkBridge` is destroyed first).
  void CanPasteFromClipboard(JNIEnv* env,
                             jni_zero::JavaRef<JBookmarkId> j_parent_id_obj,
                             base::OnceCallback<void(bool)> callback);

  // Checks whether clipboard metadata contains pasteable bookmark/URL formats
  // for `parent`. Invokes `callback` synchronously with `false` when `parent`
  // is null, invalid, or non-writable (or the model is unloaded), and otherwise
  // runs `callback` synchronously or asynchronously with the probe result
  // (dropped if `BookmarkBridge` is destroyed first).
  void CanPasteFromClipboardImpl(const bookmarks::BookmarkNode* parent,
                                 base::OnceCallback<void(bool)> callback);

  // Pastes bookmark or URL data from the clipboard into `j_parent_id_obj` at
  // `index` (negative appends; out-of-range clamps to the end). No-ops if the
  // target is invalid or non-writable.
  void PasteFromClipboard(JNIEnv* env,
                          jni_zero::JavaRef<JBookmarkId> j_parent_id_obj,
                          int32_t index);

  // Pastes bookmark or URL data from the clipboard into `parent` at `index`
  // (negative appends; out-of-range clamps to the end). `parent` may be null,
  // in which case this returns early without reading the clipboard.
  void PasteFromClipboardImpl(const bookmarks::BookmarkNode* parent,
                              int32_t index);

  void RemoveAllUserBookmarks();

  void MoveBookmark(JNIEnv* env,
                    jni_zero::JavaRef<JBookmarkId> j_bookmark_id_obj,
                    jni_zero::JavaRef<JBookmarkId> j_parent_id_obj,
                    int32_t j_index);

  void MoveBookmarkImpl(const bookmarks::BookmarkNode* node,
                        int type,
                        const bookmarks::BookmarkNode* new_parent_node,
                        int parent_type,
                        int index);

  jni_zero::ScopedJavaLocalRef<JBookmarkId> AddBookmark(
      JNIEnv* env,
      jni_zero::JavaRef<JBookmarkId> j_parent_id_obj,
      int32_t index,
      const std::u16string& title,
      const GURL& url);

  jni_zero::ScopedJavaLocalRef<JBookmarkId> AddToReadingList(
      JNIEnv* env,
      jni_zero::JavaRef<JBookmarkId> j_parent_id_obj,
      const std::string& title,
      const GURL& url);

  void SetReadStatus(JNIEnv* env,
                     jni_zero::JavaRef<JBookmarkId> j_id,
                     bool j_read);
  void SetReadStatusImpl(const GURL& url, bool read);

  int32_t GetUnreadCount(JNIEnv* env, jni_zero::JavaRef<JBookmarkId> j_id);

  bool IsAccountBookmark(JNIEnv* env, jni_zero::JavaRef<JBookmarkId> j_id);
  bool IsAccountBookmarkImpl(const bookmarks::BookmarkNode* node);

  void Undo();

  void StartGroupingUndos();

  void EndGroupingUndos();

  bool IsBookmarked(JNIEnv* env, const GURL& url);

  std::u16string GetTitle(const bookmarks::BookmarkNode* node) const;

  // ProfileObserver override
  void OnProfileWillBeDestroyed(Profile* profile) override;

  reading_list::ReadingListManager*
  GetLocalOrSyncableReadingListManagerForTesting();
  reading_list::ReadingListManager*
  GetAccountReadingListManagerIfAvailableForTesting();

  bool loading_notification_sent_for_testing() const {
    return loading_notification_sent_;
  }

 private:
  jni_zero::ScopedJavaLocalRef<JBookmarkItem> CreateJavaBookmark(
      const bookmarks::BookmarkNode* node);
  void ExtractBookmarkNodeInformation(
      const bookmarks::BookmarkNode* node,
      jni_zero::JavaRef<JList<JBookmarkItem>> j_result_obj);
  const bookmarks::BookmarkNode* GetNodeByID(int64_t node_id, int type);
  const bookmarks::BookmarkNode* GetFolderWithFallback(int64_t folder_id,
                                                       int type);
  void EditBookmarksEnabledChanged();
  // Returns whether |node| can be modified by the user.
  bool IsEditable(const bookmarks::BookmarkNode* node) const;
  // Returns whether |node| belongs to the normal bookmark tree (excluding
  // partner bookmarks and reading list nodes).
  bool IsNormalBookmarkNode(const bookmarks::BookmarkNode* node) const;
  // Returns the normal bookmark node for a Java BookmarkId, or nullptr if the
  // model is not loaded or the ID is null, non-normal, or missing.
  const bookmarks::BookmarkNode* GetNormalBookmarkNode(
      JNIEnv* env,
      jni_zero::JavaRef<JBookmarkId> j_bookmark_id_obj) const;
  // Returns whether bookmarks can be pasted into `parent`. `parent` may be
  // null, in which case this returns `false`.
  bool CanPasteIntoParent(const bookmarks::BookmarkNode* parent) const;
  // Returns whether |node| is a managed bookmark.
  bool IsManaged(const bookmarks::BookmarkNode* node) const;
  bool IsReachable(const bookmarks::BookmarkNode* node) const;
  bool IsLoaded() const;
  bool IsFolderAvailable(const bookmarks::BookmarkNode* folder) const;
  void NotifyIfDoneLoading();
  // Completes `PasteFromClipboardImpl()` after reading bookmark/URL clipboard
  // data, falling back to plain-text URLs when `bookmark_data` is null.
  void OnReadBookmarkDataForPaste(
      int64_t parent_id,
      int32_t index,
      std::unique_ptr<bookmarks::BookmarkNodeData> bookmark_data);
  // Completes `PasteFromClipboardImpl()` after reading plain-text clipboard
  // URLs; no-ops if `bookmark_data` is null or `parent_id` is no longer valid.
  void OnReadTextForPaste(
      int64_t parent_id,
      int32_t index,
      std::unique_ptr<bookmarks::BookmarkNodeData> bookmark_data);
  // Inserts `bookmark_data` into `parent` at `index` (negative appends;
  // out-of-range clamps). Both `parent` and `bookmark_data` must be non-null.
  // When `disambiguate_all_urls` is true, every URL element gets a unique
  // title; otherwise only a single-URL payload is disambiguated.
  void PasteBookmarkNodeData(
      const bookmarks::BookmarkNode* parent,
      int32_t index,
      std::unique_ptr<bookmarks::BookmarkNodeData> bookmark_data,
      bool disambiguate_all_urls);
  // Filters `nodes` on `IsReachable` and adds the result to the given
  // `j_result_obj`.
  void AddBookmarkNodesToBookmarkIdList(
      JNIEnv* env,
      jni_zero::JavaRef<JList<JBookmarkId>> j_result_obj,
      const std::vector<const bookmarks::BookmarkNode*>& nodes);
  void FilterUnreachableBookmarks(
      std::vector<const bookmarks::BookmarkNode*>* nodes);
  // Returns the correct `ReadingListManager` given the corresponding `node`
  // which is the root.
  reading_list::ReadingListManager* GetReadingListManagerFromParentNode(
      const bookmarks::BookmarkNode* node);
  // Moves `node` to be a child of `new_parent_node` which may require swapping
  // to/from ReadingListManager.
  void MoveNodeBetweenReadingListAndBookmarks(
      const bookmarks::BookmarkNode* node,
      int type,
      const bookmarks::BookmarkNode* new_parent_node,
      int parent_type,
      int index);
  bool IsPermanentFolderVisible(bool ignore_visibility,
                                const bookmarks::BookmarkNode* folder);
  const bookmarks::BookmarkNode* GetCorrespondingAccountFolder(
      const bookmarks::BookmarkNode* folder);

  // Override bookmarks::BaseBookmarkModelObserver.
  // Called when there are changes to the bookmark model that don't trigger
  // any of the other callback methods. For example, this is called when
  // partner bookmarks change.
  void BookmarkModelChanged() override;
  void BookmarkModelLoaded(bool ids_reassigned) override;
  void BookmarkModelBeingDeleted() override;
  void BookmarkNodeMoved(const bookmarks::BookmarkNode* old_parent,
                         size_t old_index,
                         const bookmarks::BookmarkNode* new_parent,
                         size_t new_index) override;
  void BookmarkNodeAdded(const bookmarks::BookmarkNode* parent,
                         size_t index,
                         bool added_by_user) override;
  void BookmarkNodeRemoved(const bookmarks::BookmarkNode* parent,
                           size_t old_index,
                           const bookmarks::BookmarkNode* node,
                           const std::set<GURL>& removed_urls,
                           const base::Location& location) override;
  void BookmarkAllUserNodesRemoved(const std::set<GURL>& removed_urls,
                                   const base::Location& location) override;
  void BookmarkNodeChanged(const bookmarks::BookmarkNode* node) override;
  void BookmarkNodeFaviconChanged(const bookmarks::BookmarkNode* node) override;
  void BookmarkNodeChildrenReordered(
      const bookmarks::BookmarkNode* node) override;
  void ExtensiveBookmarkChangesBeginning() override;
  void ExtensiveBookmarkChangesEnded() override;

  // Override PartnerBookmarksShim::Observer
  void PartnerShimChanged(PartnerBookmarksShim* shim) override;
  void PartnerShimLoaded(PartnerBookmarksShim* shim) override;
  void ShimBeingDeleted(PartnerBookmarksShim* shim) override;

  // Override ReadingListManager::Observer
  void ReadingListLoaded() override;
  void ReadingListChanged() override;

  // Override ReadingListModelObserver
  void ReadingListModelLoaded(const ReadingListModel* model) override;
  void ReadingListModelCompletedBatchUpdates(
      const ReadingListModel* model) override;

  // signin::IdentityManager::Observer implementation:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;

  void DestroyJavaObject();
  void CreateOrDestroyAccountReadingListManagerIfNeeded();

  const raw_ptr<Profile> profile_;  // weak
  jni_zero::ScopedJavaGlobalRef<JBookmarkModel> java_bookmark_model_;
  const raw_ptr<bookmarks::BookmarkModel> bookmark_model_;  // weak
  const raw_ptr<bookmarks::ManagedBookmarkService>
      managed_bookmark_service_;  // weak
  const raw_ptr<reading_list::DualReadingListModel>
      dual_reading_list_model_;  // weak
  const reading_list::ReadingListManagerImpl::IdGenerationFunction id_gen_func_;
  // Holds reading list data as an in-memory BookmarkNode tree.
  const std::unique_ptr<reading_list::ReadingListManager>
      local_or_syncable_reading_list_manager_;

  std::unique_ptr<bookmarks::ScopedGroupBookmarkActions>
      grouped_bookmark_actions_;
  PrefChangeRegistrar pref_change_registrar_;

  // Information about the Partner bookmarks (must check for IsLoaded()).
  // This is owned by profile.
  raw_ptr<PartnerBookmarksShim> partner_bookmarks_shim_;

  // Holds account reading list data, similar to above. Only non-null if the
  // account reading list is available.
  std::unique_ptr<reading_list::ReadingListManager>
      account_reading_list_manager_;

  raw_ptr<ReadingListModel> account_reading_list_model_;  // weak
  raw_ptr<signin::IdentityManager> identity_manager_;  // weak

  // Observes the profile destruction and creation.
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::ScopedObservation<bookmarks::BookmarkModel,
                          bookmarks::BaseBookmarkModelObserver>
      bookmark_model_observation_{this};
  base::ScopedObservation<PartnerBookmarksShim, PartnerBookmarksShim::Observer>
      partner_bookmarks_shim_observation_{this};
  base::ScopedMultiSourceObservation<reading_list::ReadingListManager,
                                     reading_list::ReadingListManager::Observer>
      reading_list_manager_observations_{this};
  base::ScopedObservation<reading_list::DualReadingListModel,
                          ReadingListModelObserver>
      dual_reading_list_model_observation_{this};
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  bool suppress_observer_notifications_ = false;
  base::TimeTicks load_start_time_;
  bool loading_notification_sent_ = false;

  // Weak pointers for creating callbacks that won't call into a destroyed
  // object.
  base::WeakPtrFactory<BookmarkBridge> weak_ptr_factory_;
};

#endif  // CHROME_BROWSER_BOOKMARKS_ANDROID_BOOKMARK_BRIDGE_H_
