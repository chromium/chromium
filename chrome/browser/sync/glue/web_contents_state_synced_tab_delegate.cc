// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/glue/web_contents_state_synced_tab_delegate.h"

#include <optional>

#include "base/uuid.h"
#include "chrome/browser/sync/glue/synced_tab_delegate_android.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"

WebContentsStateSyncedTabDelegate::WebContentsStateSyncedTabDelegate(
    Profile* profile,
    TabAndroidDataProvider* tab_android_data_provider,
    const WebContentsStateByteBuffer* web_contents_byte_buffer)
    : tab_android_data_provider_(tab_android_data_provider) {
  web_contents_ = WebContentsState::RestoreContentsFromByteBuffer(
      static_cast<content::BrowserContext*>(profile), web_contents_byte_buffer,
      /*initially_hidden=*/true,
      /*no_renderer=*/true);
  if (web_contents_) {
    web_contents_->SetOwnerLocationForDebug(FROM_HERE);
  }
  TabContentsSyncedTabDelegate::SetWebContents(
      web_contents_.get(), /*task_tab_helper=*/nullptr,
      /*supervised_user_navigation_observer=*/nullptr);
}

WebContentsStateSyncedTabDelegate::~WebContentsStateSyncedTabDelegate() =
    default;

std::unique_ptr<WebContentsStateSyncedTabDelegate>
WebContentsStateSyncedTabDelegate::Create(
    Profile* profile,
    TabAndroidDataProvider* tab_android_data_provider,
    const WebContentsStateByteBuffer* web_contents_byte_buffer) {
  auto tab_delegate = base::WrapUnique(new WebContentsStateSyncedTabDelegate(
      profile, tab_android_data_provider, web_contents_byte_buffer));

  // If the retrieved web contents of the newly created delegate is still null,
  // indicate for an early exit in the AssociatePlaceholderTab snapshot catch.
  if (!tab_delegate->HasWebContents()) {
    return nullptr;
  }
  return tab_delegate;
}

SessionID WebContentsStateSyncedTabDelegate::GetWindowId() const {
  return tab_android_data_provider_->GetWindowId();
}

SessionID WebContentsStateSyncedTabDelegate::GetSessionId() const {
  return SyncedTabDelegateAndroid::SessionIdFromAndroidId(
      tab_android_data_provider_->GetAndroidId());
}

std::optional<base::Uuid> WebContentsStateSyncedTabDelegate::GetSavedTabGuid()
    const {
  return SyncedTabDelegateAndroid::GetSavedTabGuidForTab(
      GetProfile(), tab_android_data_provider_->GetAndroidId());
}

bool WebContentsStateSyncedTabDelegate::IsPlaceholderTab() const {
  // This will always return false, as this tab delegate is created as an
  // attempt to resync a placeholder tab. That tab should no longer be a
  // placeholder tab after creation. If the web contents of the newly
  // created delegate are still null, the creation will return a nullptr
  // which will be caught in checks downstream at
  // local_session_event_handler.cc.
  CHECK(web_contents());
  return false;
}

bool WebContentsStateSyncedTabDelegate::HasWebContents() const {
  return web_contents() != nullptr;
}

std::unique_ptr<sync_sessions::SyncedTabDelegate>
WebContentsStateSyncedTabDelegate::ReadPlaceholderTabSnapshotIfItShouldSync(
    sync_sessions::SyncSessionsClient* sessions_client) {
  NOTREACHED()
      << "ReadPlaceholderTabSnapshotIfItShouldSync should be called only "
         "via the SyncedTabDelegateAndroid implementation.";
}
