// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/foreign_session_helper.h"

#include <jni.h>
#include <stddef.h>

#include <optional>
#include <string>

#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/uuid.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_jni_bridge.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/recent_tabs/jni_headers/ForeignSessionHelper_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;
using sync_sessions::OpenTabsUIDelegate;
using sync_sessions::SyncedSession;

namespace {

OpenTabsUIDelegate* GetOpenTabsUIDelegate(Profile* profile) {
  sync_sessions::SessionSyncService* service =
      SessionSyncServiceFactory::GetInstance()->GetForProfile(profile);

  // Only return the delegate if it exists.
  if (!service) {
    return nullptr;
  }

  return service->GetOpenTabsUIDelegate();
}

const sessions::SessionTab* GetForeignSessionTab(OpenTabsUIDelegate* open_tabs,
                                                 const std::string& session_tag,
                                                 int session_tab_id) {
  if (!open_tabs) {
    return nullptr;
  }

  const sessions::SessionTab* session_tab = open_tabs->GetForeignTab(
      session_tag, SessionID::FromSerializedValue(session_tab_id));
  if (!session_tab) {
    return nullptr;
  }

  if (ForeignSessionHelper::ShouldSkipTab(*session_tab)) {
    return nullptr;
  }

  return session_tab;
}

// Returns the Android ID of the tab that owns `web_contents`, or
// `TabAndroid::kInvalidTabId` if there is none.
int32_t GetAndroidTabId(content::WebContents* web_contents) {
  TabAndroid* tab =
      web_contents ? TabAndroid::FromWebContents(web_contents) : nullptr;
  return tab ? tab->GetAndroidId() : TabAndroid::kInvalidTabId;
}

// Returns the WebContents for `tab_android` if its TabModel belongs to
// `profile`, or nullptr otherwise.
content::WebContents* GetWebContentsForProfile(TabAndroid* tab_android,
                                               const Profile* profile) {
  content::WebContents* web_contents =
      tab_android ? tab_android->web_contents() : nullptr;
  if (!web_contents) {
    return nullptr;
  }
  TabModel* tab_model = TabModelList::GetTabModelForWebContents(web_contents);
  if (!tab_model || tab_model->GetProfile() != profile) {
    return nullptr;
  }
  return web_contents;
}

static void JNI_ForeignSessionHelper_CopyTabToJava(
    JNIEnv* env,
    const sessions::SessionTab& tab,
    JavaRef<JForeignSessionHelper_ForeignSessionWindow> j_window) {
  int selected_index = tab.normalized_navigation_index();
  CHECK_GE(selected_index, 0, base::NotFatalUntil::M161);
  CHECK_LT(selected_index, static_cast<int>(tab.navigations.size()),
           base::NotFatalUntil::M161);

  const sessions::SerializedNavigationEntry& current_navigation =
      tab.navigations.at(selected_index);

  std::optional<std::string> saved_tab_guid;
  if (tab.saved_tab_guid.has_value() && tab.saved_tab_guid->is_valid()) {
    saved_tab_guid = tab.saved_tab_guid->AsLowercaseString();
  }
  ForeignSessionHelperJni::pushTab(
      env, j_window, current_navigation.virtual_url(),
      current_navigation.title(), tab.timestamp.InMillisecondsSinceUnixEpoch(),
      tab.last_active_time.InMillisecondsSinceUnixEpoch(), tab.tab_id.id(),
      tab.pinned, saved_tab_guid);
}

static void JNI_ForeignSessionHelper_CopyWindowToJava(
    JNIEnv* env,
    const sessions::SessionWindow& window,
    JavaRef<JForeignSessionHelper_ForeignSessionWindow> j_window) {
  for (const auto& tab_ptr : window.tabs) {
    const sessions::SessionTab& session_tab = *(tab_ptr.get());

    if (ForeignSessionHelper::ShouldSkipTab(session_tab)) {
      continue;
    }

    JNI_ForeignSessionHelper_CopyTabToJava(env, session_tab, j_window);
  }
}

static void JNI_ForeignSessionHelper_CopySessionToJava(
    JNIEnv* env,
    const SyncedSession& session,
    JavaRef<JForeignSessionHelper_ForeignSession> j_session) {
  for (const auto& window_pair : session.windows) {
    const sessions::SessionWindow& window = window_pair.second->wrapped_window;

    if (ForeignSessionHelper::ShouldSkipWindow(window)) {
      continue;
    }

    ScopedJavaLocalRef<JForeignSessionHelper_ForeignSessionWindow>
        last_pushed_window = ForeignSessionHelperJni::pushWindow(
            env, j_session, window.timestamp.InMillisecondsSinceUnixEpoch(),
            window.window_id.id());

    JNI_ForeignSessionHelper_CopyWindowToJava(env, window, last_pushed_window);
  }
}

}  // namespace

// static
bool ForeignSessionHelper::ShouldSkipTab(
    const sessions::SessionTab& session_tab) {
  if (session_tab.navigations.empty()) {
    return true;
  }

  int selected_index = session_tab.normalized_navigation_index();
  const sessions::SerializedNavigationEntry& current_navigation =
      session_tab.navigations.at(selected_index);

  if (current_navigation.virtual_url().is_empty()) {
    return true;
  }

  if (!SessionSyncServiceFactory::ShouldSyncURL(
          current_navigation.virtual_url())) {
    return true;
  }

  return false;
}

// static
bool ForeignSessionHelper::ShouldSkipWindow(
    const sessions::SessionWindow& window) {
  for (const auto& tab_ptr : window.tabs) {
    const sessions::SessionTab& session_tab = *(tab_ptr.get());
    if (!ShouldSkipTab(session_tab)) {
      return false;
    }
  }
  return true;
}

// static
bool ForeignSessionHelper::ShouldSkipSession(
    const sync_sessions::SyncedSession& session) {
  for (const auto& window_pair : session.windows) {
    const sessions::SessionWindow& window = window_pair.second->wrapped_window;
    if (!ShouldSkipWindow(window)) {
      return false;
    }
  }
  return true;
}

static jni_zero::JniUniquePtr<ForeignSessionHelper>
JNI_ForeignSessionHelper_Init(Profile* profile) {
  return jni_zero::MakeUnique<ForeignSessionHelper>(profile);
}

ForeignSessionHelper::ForeignSessionHelper(Profile* profile)
    : profile_(profile) {
  sync_sessions::SessionSyncService* service =
      SessionSyncServiceFactory::GetInstance()->GetForProfile(profile);

  // NOTE: The SessionSyncService can be null in tests.
  if (service) {
    // base::Unretained() is safe below because the subscription itself is a
    // class member field and handles destruction well.
    foreign_session_updated_subscription_ =
        service->SubscribeToForeignSessionsChanged(base::BindRepeating(
            &ForeignSessionHelper::FireForeignSessionCallback,
            base::Unretained(this)));
  }
}

ForeignSessionHelper::~ForeignSessionHelper() = default;

bool ForeignSessionHelper::IsTabSyncEnabled() {
  sync_sessions::SessionSyncService* service =
      SessionSyncServiceFactory::GetInstance()->GetForProfile(profile_);
  return service && service->GetOpenTabsUIDelegate();
}

void ForeignSessionHelper::TriggerSessionSync() {
  syncer::SyncService* service = SyncServiceFactory::GetForProfile(profile_);
  if (!service) {
    return;
  }

  service->TriggerRefresh(
      syncer::SyncService::TriggerRefreshSource::kForeignSessionHelper,
      {syncer::SESSIONS});
}

void ForeignSessionHelper::SetOnForeignSessionCallback(
    JavaRef<JForeignSessionHelper_ForeignSessionCallback> callback) {
  callback_.Reset(callback);
}

void ForeignSessionHelper::FireForeignSessionCallback() {
  if (callback_.is_null()) {
    return;
  }

  JNIEnv* env = AttachCurrentThread();
  callback_->onUpdated(env);
}

bool ForeignSessionHelper::GetForeignSessions(
    JNIEnv* env,
    JavaRef<JList<JForeignSessionHelper_ForeignSession>> result) {
  OpenTabsUIDelegate* open_tabs = GetOpenTabsUIDelegate(profile_);
  if (!open_tabs) {
    return false;
  }

  std::vector<const SyncedSession*> sessions = open_tabs->GetAllForeignSessions(
      OpenTabsUIDelegate::ForeignSessionFilter::kPresentable);
  if (sessions.empty()) {
    return false;
  }

  // Use a pref to keep track of sessions that were collapsed by the user.
  // To prevent the pref from accumulating stale sessions, clear it each time
  // and only add back sessions that are still current.
  ScopedDictPrefUpdate pref_update(profile_->GetPrefs(),
                                   prefs::kNtpCollapsedForeignSessions);
  base::DictValue& pref_collapsed_sessions = pref_update.Get();
  base::DictValue collapsed_sessions = pref_collapsed_sessions.Clone();
  pref_collapsed_sessions.clear();

  // Note: we don't own the SyncedSessions themselves.
  for (size_t i = 0; i < sessions.size(); ++i) {
    const SyncedSession& session = *(sessions[i]);
    if (ShouldSkipSession(session)) {
      continue;
    }

    const bool is_collapsed =
        (collapsed_sessions.Find(session.GetSessionTag()) != nullptr);

    if (is_collapsed) {
      pref_collapsed_sessions.Set(session.GetSessionTag(), true);
    }

    ScopedJavaLocalRef<JForeignSessionHelper_ForeignSession>
        last_pushed_session = ForeignSessionHelperJni::pushSession(
            env, result, session.GetSessionTag(), session.GetSessionName(),
            session.GetModifiedTime().InMillisecondsSinceUnixEpoch(),
            static_cast<int>(session.GetDeviceFormFactor()));

    // Push the full session, with tabs ordered by visual position.
    JNI_ForeignSessionHelper_CopySessionToJava(env, session,
                                               last_pushed_session);
  }

  return true;
}

bool ForeignSessionHelper::GetMobileAndTabletForeignSessions(
    JNIEnv* env,
    JavaRef<JList<JForeignSessionHelper_ForeignSession>> result) {
  OpenTabsUIDelegate* open_tabs = GetOpenTabsUIDelegate(profile_);
  if (!open_tabs) {
    return false;
  }

  std::vector<const SyncedSession*> sessions = open_tabs->GetAllForeignSessions(
      OpenTabsUIDelegate::ForeignSessionFilter::kPresentable);
  if (sessions.empty()) {
    return false;
  }

  size_t skipped_tabs_on_restore = 0;

  // Note: we don't own the SyncedSessions themselves.
  for (const SyncedSession* session : sessions) {
    if (ShouldSkipSession(*session)) {
      continue;
    }

    if (session->GetDeviceFormFactor() ==
            syncer::DeviceInfo::FormFactor::kPhone ||
        session->GetDeviceFormFactor() ==
            syncer::DeviceInfo::FormFactor::kTablet) {
      ScopedJavaLocalRef<JForeignSessionHelper_ForeignSession>
          last_pushed_session = ForeignSessionHelperJni::pushSession(
              env, result, session->GetSessionTag(), session->GetSessionName(),
              session->GetModifiedTime().InMillisecondsSinceUnixEpoch(),
              static_cast<int>(session->GetDeviceFormFactor()));

      // Push the full session, with tabs ordered by visual position.
      JNI_ForeignSessionHelper_CopySessionToJava(env, *session,
                                                 last_pushed_session);
    } else {
      skipped_tabs_on_restore++;
    }
  }
  return (skipped_tabs_on_restore != sessions.size());
}

bool ForeignSessionHelper::OpenForeignSessionTab(TabAndroid* tab_android,
                                                 const std::string& session_tag,
                                                 int32_t session_tab_id,
                                                 int32_t j_disposition) {
  OpenTabsUIDelegate* open_tabs = GetOpenTabsUIDelegate(profile_);
  if (!open_tabs) {
    LOG(ERROR) << "Null OpenTabsUIDelegate returned.";
    return false;
  }

  const sessions::SessionTab* session_tab =
      GetForeignSessionTab(open_tabs, session_tag, session_tab_id);
  if (!session_tab) {
    LOG(ERROR) << "Failed to load foreign tab.";
    return false;
  }

  content::WebContents* web_contents =
      GetWebContentsForProfile(tab_android, profile_);
  if (!web_contents) {
    return false;
  }

  ui::mojom::WindowOpenDisposition disposition =
      static_cast<ui::mojom::WindowOpenDisposition>(j_disposition);
  SessionRestore::RestoreForeignSessionTab(web_contents, *session_tab,
                                           disposition);

  return true;
}

void ForeignSessionHelper::DeleteForeignSession(
    const std::string& session_tag) {
  OpenTabsUIDelegate* open_tabs = GetOpenTabsUIDelegate(profile_);
  if (open_tabs) {
    open_tabs->DeleteForeignSession(session_tag);
  }
}

void ForeignSessionHelper::SetInvalidationsForSessionsEnabled(bool enabled) {
  syncer::SyncService* service = SyncServiceFactory::GetForProfile(profile_);
  if (!service) {
    return;
  }

  service->SetInvalidationsForSessionsEnabled(enabled);
}

std::vector<int32_t>
ForeignSessionHelper::OpenForeignSessionTabsAsBackgroundTabs(
    TabAndroid* tab_android,
    const std::vector<int32_t>& session_tab_ids,
    const std::string& session_tag) {
  std::vector<int32_t> restored_tab_ids(session_tab_ids.size(),
                                        TabAndroid::kInvalidTabId);
  // Restore only into a tab model that belongs to this helper's profile.
  if (session_tab_ids.empty() ||
      !GetWebContentsForProfile(tab_android, profile_)) {
    return restored_tab_ids;
  }

  OpenTabsUIDelegate* open_tabs = GetOpenTabsUIDelegate(profile_);
  if (!open_tabs) {
    return restored_tab_ids;
  }

  // Replace `tab_android` with the first tab that restores, then anchor the
  // remaining background tabs next to it.
  content::WebContents* anchor_web_contents = nullptr;
  size_t next_index = 0;
  for (; next_index < session_tab_ids.size(); ++next_index) {
    anchor_web_contents = RestoreTabWithRenderer(
        open_tabs, session_tag, tab_android, session_tab_ids[next_index]);
    if (anchor_web_contents) {
      break;
    }
  }
  if (!anchor_web_contents) {
    return restored_tab_ids;
  }
  restored_tab_ids[next_index++] = GetAndroidTabId(anchor_web_contents);

  // Restore the remaining tabs as background tabs without a renderer. Stop if
  // the anchor goes away while a tab is created.
  base::WeakPtr<content::WebContents> weak_anchor_web_contents =
      anchor_web_contents->GetWeakPtr();
  for (size_t i = next_index; i < session_tab_ids.size(); ++i) {
    if (!weak_anchor_web_contents) {
      break;
    }
    restored_tab_ids[i] = GetAndroidTabId(
        RestoreTabNoRenderer(open_tabs, session_tag, session_tab_ids[i],
                             weak_anchor_web_contents.get()));
  }
  return restored_tab_ids;
}

std::vector<int32_t> ForeignSessionHelper::OpenForeignSessionTabsInBackground(
    TabModel* tab_model,
    const std::vector<int32_t>& session_tab_ids,
    const std::string& session_tag) {
  std::vector<int32_t> restored_tab_ids(session_tab_ids.size(),
                                        TabAndroid::kInvalidTabId);
  if (session_tab_ids.empty() || !tab_model ||
      !TabModelList::Contains(tab_model) ||
      tab_model->GetTabModelType() != TabModel::TabModelType::kStandard ||
      tab_model->GetProfile() != profile_) {
    return restored_tab_ids;
  }

  OpenTabsUIDelegate* open_tabs = GetOpenTabsUIDelegate(profile_);
  if (!open_tabs) {
    return restored_tab_ids;
  }

  for (size_t i = 0; i < session_tab_ids.size(); ++i) {
    const sessions::SessionTab* session_tab =
        GetForeignSessionTab(open_tabs, session_tag, session_tab_ids[i]);
    if (!session_tab) {
      continue;
    }
    if (i > 0 && !TabModelList::Contains(tab_model)) {
      break;
    }
    restored_tab_ids[i] =
        GetAndroidTabId(SessionRestore::RestoreForeignSessionTabInBackground(
            tab_model, *session_tab));
  }
  return restored_tab_ids;
}

content::WebContents* ForeignSessionHelper::RestoreTabWithRenderer(
    sync_sessions::OpenTabsUIDelegate* open_tabs,
    const std::string& session_tag,
    TabAndroid* tab_android,
    int session_tab_id) {
  const sessions::SessionTab* foreground_session_tab =
      GetForeignSessionTab(open_tabs, session_tag, session_tab_id);
  if (!foreground_session_tab) {
    return nullptr;
  }

  if (!tab_android) {
    return nullptr;
  }
  content::WebContents* web_contents = tab_android->web_contents();
  if (!web_contents) {
    return nullptr;
  }

  return SessionRestore::RestoreForeignSessionTab(
      web_contents, *foreground_session_tab,
      ui::mojom::WindowOpenDisposition::kCurrentTab);
}

content::WebContents* ForeignSessionHelper::RestoreTabNoRenderer(
    sync_sessions::OpenTabsUIDelegate* open_tabs,
    const std::string& session_tag,
    int session_tab_id,
    content::WebContents* web_contents) {
  const sessions::SessionTab* background_session_tab =
      GetForeignSessionTab(open_tabs, session_tag, session_tab_id);
  if (!background_session_tab) {
    return nullptr;
  }

  return SessionRestore::RestoreForeignSessionTab(
      web_contents, *background_session_tab,
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      /*skip_renderer_creation=*/true);
}

DEFINE_JNI(ForeignSessionHelper)
