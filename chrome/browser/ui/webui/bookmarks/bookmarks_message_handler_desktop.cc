// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_desktop.h"

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_account_storage_move_dialog.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/managed/managed_bookmark_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/service/sync_service.h"
#include "components/tabs/public/tab_interface.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "components/signin/public/base/signin_pref_names.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

BookmarksMessageHandlerDesktop::BookmarksMessageHandlerDesktop() = default;

BookmarksMessageHandlerDesktop::~BookmarksMessageHandlerDesktop() = default;

void BookmarksMessageHandlerDesktop::RegisterMessages() {
  BookmarksMessageHandler::RegisterMessages();
  web_ui()->RegisterMessageCallback(
      "getCanUploadBookmarkToAccountStorage",
      base::BindRepeating(&BookmarksMessageHandlerDesktop::
                              HandleGetCanUploadBookmarkToAccountStorage,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "onSingleBookmarkUploadClicked",
      base::BindRepeating(
          &BookmarksMessageHandlerDesktop::HandleSingleUploadClicked,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getPromoData",
      base::BindRepeating(&BookmarksMessageHandlerDesktop::HandleGetPromoData,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "onPromoShown",
      base::BindRepeating(&BookmarksMessageHandlerDesktop::HandleOnPromoShown,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "onPromoClicked",
      base::BindRepeating(&BookmarksMessageHandlerDesktop::HandleOnPromoClicked,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "onPromoDismissed",
      base::BindRepeating(
          &BookmarksMessageHandlerDesktop::HandleOnPromoDismissed,
          base::Unretained(this)));
}

void BookmarksMessageHandlerDesktop::OnJavascriptAllowed() {
  BookmarksMessageHandler::OnJavascriptAllowed();
  Profile* profile = Profile::FromWebUI(web_ui());
  EnsurePromoDelegatesInitialized();

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  promo_pref_change_registrar_.Init(profile->GetPrefs());
  promo_pref_change_registrar_.Add(
      prefs::kAccountPreviewPreference,
      base::BindRepeating(
          &BookmarksMessageHandlerDesktop::RequestPromoDataUpdate,
          base::Unretained(this)));
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  // Identity manager is null in incognito mode.
  if (auto* identity_manager = IdentityManagerFactory::GetForProfile(profile)) {
    identity_manager_observation_.Observe(identity_manager);
  }
  // Sync Service is null in incognito mode.
  if (auto* sync_service = SyncServiceFactory::GetForProfile(profile)) {
    sync_service_observation_.Observe(sync_service);
  }
  bookmark_model_observation_.Observe(
      BookmarkModelFactory::GetForBrowserContext(profile));
}

void BookmarksMessageHandlerDesktop::OnJavascriptDisallowed() {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  promo_pref_change_registrar_.RemoveAll();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  identity_manager_observation_.Reset();
  sync_service_observation_.Reset();
  bookmark_model_observation_.Reset();
  active_promo_delegate_ = nullptr;
  promo_delegates_.clear();
  weak_ptr_factory_.InvalidateWeakPtrs();
  BookmarksMessageHandler::OnJavascriptDisallowed();
}

void BookmarksMessageHandlerDesktop::UpdateCanEditBookmarks() {
  BookmarksMessageHandler::UpdateCanEditBookmarks();
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::OpenBookmarks(
    Profile* profile,
    const std::vector<raw_ptr<const bookmarks::BookmarkNode>>& nodes,
    ui::mojom::WindowOpenDisposition disposition,
    OpenAllBookmarksContext context) {
  static_assert(
      static_cast<int>(OpenAllBookmarksContext::kMaxValue) ==
      static_cast<int>(bookmarks::OpenAllBookmarksContext::kMaxValue));
  bookmarks::OpenAllBookmarksContext open_context =
      bookmarks::OpenAllBookmarksContext::kNone;
  switch (context) {
    case OpenAllBookmarksContext::kNone:
      open_context = bookmarks::OpenAllBookmarksContext::kNone;
      break;
    case OpenAllBookmarksContext::kInGroup:
      open_context = bookmarks::OpenAllBookmarksContext::kInGroup;
      break;
    case OpenAllBookmarksContext::kInSplit:
      open_context = bookmarks::OpenAllBookmarksContext::kInSplit;
      break;
  }
  auto* tab =
      tabs::TabInterface::MaybeGetFromContents(web_ui()->GetWebContents());
  if (!tab) {
    return;
  }
  auto* browser_window = tab->GetBrowserWindowInterface();
  if (!browser_window) {
    return;
  }

  std::vector<const bookmarks::BookmarkNode*> open_nodes(nodes.begin(),
                                                         nodes.end());
  bookmarks::OpenAllIfAllowed(browser_window, open_nodes, disposition,
                              open_context);
}

void BookmarksMessageHandlerDesktop::EnsurePromoDelegatesInitialized() {
  if (!promo_delegates_.empty()) {
    return;
  }
  // Currently, the registered promo delegates are mutually exclusive (e.g., by
  // sign-in state). If non-mutually-exclusive promos are added in the future,
  // a sequential fallback mechanism (evaluating the next delegate when an
  // earlier delegate asynchronously resolves `can_show` to false) will be
  // needed to enforce promo priority.
  Profile* profile = Profile::FromWebUI(web_ui());
  PrefService* pref_service = profile->GetPrefs();
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  syncer::SyncService* sync_service =
      SyncServiceFactory::IsSyncAllowed(profile)
          ? SyncServiceFactory::GetForProfile(profile)
          : nullptr;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  promo_delegates_.push_back(std::make_unique<AccountAwareSignInPromoDelegate>(
      pref_service, identity_manager, sync_service,
      AccountPreviewDataServiceFactory::GetForProfile(profile)));
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  promo_delegates_.push_back(std::make_unique<BatchUploadPromoDelegate>(
      pref_service, identity_manager, sync_service,
      BatchUploadServiceFactory::GetForProfile(profile)));
}

void BookmarksMessageHandlerDesktop::UpdateActivePromoDelegate() {
  active_promo_delegate_ = nullptr;
  if (!CanEditBookmarks()) {
    return;
  }
  EnsurePromoDelegatesInitialized();
  for (const auto& delegate : promo_delegates_) {
    if (delegate->CanShowPromo()) {
      active_promo_delegate_ = delegate.get();
      return;
    }
  }
}

bool BookmarksMessageHandlerDesktop::CanUploadBookmarkToAccountStorage(
    const std::string& id_string) {
  int64_t id;

  // Check if the bookmark's id is valid.
  if (!base::StringToInt64(id_string, &id)) {
    return false;
  }

  // Do not proceed if bookmarks cannot be edited.
  if (!CanEditBookmarks()) {
    return false;
  }

  Profile* profile = Profile::FromWebUI(web_ui());
  // Incognito profile should not show the upload button. The action is
  // possible, but it should not be promoted.
  if (profile->IsOffTheRecord()) {
    return false;
  }

  // Identity manager should always be valid since Incognito and Guest mode are
  // filtered out above.
  // Only signed in users may see the upload button.
  if (signin::GetSignedInState(IdentityManagerFactory::GetForProfile(
          profile)) != signin::SignedInState::kSignedIn) {
    return false;
  }

  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile);
  const bookmarks::BookmarkNode* node = model->GetNodeById(id);

  // Do not proceed if the bookmark does not exist.
  if (!node) {
    return false;
  }

  // Do not proceed if the node is a permanent node.
  if (model->is_permanent_node(node)) {
    return false;
  }

  // Do not proceed if the user is not using account storage.
  if (!model->account_other_node()) {
    return false;
  }

  // Do not proceed if the bookmark is managed.
  if (ManagedBookmarkServiceFactory::GetForProfile(profile)->IsNodeManaged(
          node)) {
    return false;
  }

  // Do not proceed if the bookmark is already in the account storage, or if the
  // user is syncing.
  if (!model->IsLocalOnlyNode(*node)) {
    return false;
  }

  return true;
}

void BookmarksMessageHandlerDesktop::HandleGetCanUploadBookmarkToAccountStorage(
    const base::ListValue& args) {
  CHECK_EQ(2U, args.size());
  const base::Value& callback_id = args[0];
  const std::string& id = args[1].GetString();

  AllowJavascript();

  ResolveJavascriptCallback(callback_id,
                            base::Value(CanUploadBookmarkToAccountStorage(id)));
}

void BookmarksMessageHandlerDesktop::HandleSingleUploadClicked(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const std::string& id_string = args[0].GetString();
  int64_t id;
  base::StringToInt64(id_string, &id);

  Profile* profile = Profile::FromWebUI(web_ui());
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile);

  // Do not continue if account nodes are no longer available. This can happen
  // if the user signs out and the UI is not updated properly.
  // TODO(crbug.com/413637312): Remove this once the icon is no longer visible
  // upon sign out.
  if (!model->account_other_node()) {
    return;
  }

  // All conditions for uploading to account storage should be met at this
  // point.
  CHECK(CanUploadBookmarkToAccountStorage(id_string));

  // Show the dialog asking the user to confirm their choice to move the
  // bookmark.
  BrowserWindowInterface* const browser =
      ProfileBrowserCollection::GetForProfile(profile)->GetLastActiveBrowser();
  ShowBookmarkAccountStorageUploadDialog(browser, model->GetNodeById(id));
}

void BookmarksMessageHandlerDesktop::HandleGetPromoData(
    const base::ListValue& args) {
  AllowJavascript();
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];

  UpdateActivePromoDelegate();
  if (!active_promo_delegate_) {
    ResolveJavascriptCallback(callback_id, BookmarkPromoData().ToDict());
    return;
  }

  BookmarkPromoDelegate* delegate = active_promo_delegate_.get();
  delegate->GetPromoData(base::BindOnce(
      &BookmarksMessageHandlerDesktop::OnPromoDataReceived,
      weak_ptr_factory_.GetWeakPtr(), callback_id.Clone(), delegate));
}

void BookmarksMessageHandlerDesktop::OnPromoDataReceived(
    base::Value callback_id,
    const BookmarkPromoDelegate* delegate,
    BookmarkPromoData promo_data) {
  if (delegate != active_promo_delegate_.get()) {
    return;
  }
  if (!promo_data.can_show) {
    active_promo_delegate_ = nullptr;
  }
  ResolveJavascriptCallback(callback_id, promo_data.ToDict());
}

void BookmarksMessageHandlerDesktop::FirePromoDataUpdated(
    const BookmarkPromoDelegate* delegate,
    BookmarkPromoData promo_data) {
  if (delegate != active_promo_delegate_.get()) {
    return;
  }
  if (!promo_data.can_show) {
    active_promo_delegate_ = nullptr;
  }
  FireWebUIListener("promo-data-updated", promo_data.ToDict());
}

void BookmarksMessageHandlerDesktop::RequestPromoDataUpdate() {
  UpdateActivePromoDelegate();
  if (!active_promo_delegate_) {
    FirePromoDataUpdated(/*delegate=*/nullptr, BookmarkPromoData());
    return;
  }

  BookmarkPromoDelegate* delegate = active_promo_delegate_.get();
  delegate->GetPromoData(
      base::BindOnce(&BookmarksMessageHandlerDesktop::FirePromoDataUpdated,
                     weak_ptr_factory_.GetWeakPtr(), delegate));
}

void BookmarksMessageHandlerDesktop::HandleOnPromoShown(
    const base::ListValue& args) {
  if (!CanEditBookmarks() || !active_promo_delegate_) {
    return;
  }
  active_promo_delegate_->OnPromoShown();
}

void BookmarksMessageHandlerDesktop::HandleOnPromoClicked(
    const base::ListValue& args) {
  if (!CanEditBookmarks() || !active_promo_delegate_) {
    RequestPromoDataUpdate();
    return;
  }
  auto* tab =
      tabs::TabInterface::MaybeGetFromContents(web_ui()->GetWebContents());
  BrowserWindowInterface* browser_window =
      tab ? tab->GetBrowserWindowInterface()
          : ProfileBrowserCollection::GetForProfile(
                Profile::FromWebUI(web_ui()))
                ->GetLastActiveBrowser();
  if (!browser_window) {
    return;
  }
  active_promo_delegate_->OnPromoClicked(browser_window);
}

void BookmarksMessageHandlerDesktop::HandleOnPromoDismissed(
    const base::ListValue& args) {
  if (!active_promo_delegate_) {
    return;
  }
  active_promo_delegate_->OnPromoDismissed();
  active_promo_delegate_ = nullptr;
}

void BookmarksMessageHandlerDesktop::OnRefreshTokensLoaded() {
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::OnExtendedAccountInfoUpdated(
    const AccountInfo& info) {
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::OnStateChanged(
    syncer::SyncService* sync_service) {
  if (sync_service->GetTransportState() !=
      syncer::SyncService::TransportState::CONFIGURING) {
    RequestPromoDataUpdate();

    // Check if the bookmark sync state has changed.
    const bool new_active_state =
        sync_service->GetActiveDataTypes().Has(syncer::BOOKMARKS);
    if (is_bookmarks_sync_active_ != new_active_state) {
      is_bookmarks_sync_active_ = new_active_state;
      FireWebUIListener("bookmarks-sync-state-changed");
    }
  }
}

void BookmarksMessageHandlerDesktop::OnSyncShutdown(
    syncer::SyncService* sync_service) {
  // Unreachable, since this class is tied to UI which gets destroyed before the
  // Profile and its KeyedServices.
  NOTREACHED();
}

void BookmarksMessageHandlerDesktop::ExtensiveBookmarkChangesBeginning() {
  batch_updates_ongoing_ = true;
  FireWebUIListener("import-began");
}

void BookmarksMessageHandlerDesktop::ExtensiveBookmarkChangesEnded() {
  batch_updates_ongoing_ = false;

  if (need_promo_data_update_) {
    RequestPromoDataUpdate();
    need_promo_data_update_ = false;
  }
  FireWebUIListener("import-ended");
}

void BookmarksMessageHandlerDesktop::BookmarkModelLoaded(bool ids_reassigned) {
  RequestPromoDataUpdate();
}

void BookmarksMessageHandlerDesktop::RequestUpdateOrWaitForBatchUpdateEnd() {
  if (batch_updates_ongoing_) {
    need_promo_data_update_ = true;
  } else {
    RequestPromoDataUpdate();
  }
}

void BookmarksMessageHandlerDesktop::BookmarkNodeMoved(
    const bookmarks::BookmarkNode* old_parent,
    size_t old_index,
    const bookmarks::BookmarkNode* new_parent,
    size_t new_index) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(Profile::FromWebUI(web_ui()));
  // Only treat bookmarks that were moved from local to account storages.
  if (model->IsLocalOnlyNode(*old_parent) &&
      !model->IsLocalOnlyNode(*new_parent)) {
    RequestUpdateOrWaitForBatchUpdateEnd();
  }
}

void BookmarksMessageHandlerDesktop::BookmarkNodeRemoved(
    const bookmarks::BookmarkNode* parent,
    size_t old_index,
    const bookmarks::BookmarkNode* node,
    const std::set<GURL>& no_longer_bookmarked,
    const base::Location& location) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(Profile::FromWebUI(web_ui()));
  // Only attempt to request an update if a local node is removed.
  if (model->IsLocalOnlyNode(*node)) {
    RequestUpdateOrWaitForBatchUpdateEnd();
  }
}

void BookmarksMessageHandlerDesktop::BookmarkNodeAdded(
    const bookmarks::BookmarkNode* parent,
    size_t index,
    bool added_by_user) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(Profile::FromWebUI(web_ui()));
  // Only attempt to request an update if the added node is local.
  if (model->IsLocalOnlyNode(*parent->children()[index])) {
    RequestUpdateOrWaitForBatchUpdateEnd();
  }
}
