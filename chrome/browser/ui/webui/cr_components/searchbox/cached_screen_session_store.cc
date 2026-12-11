// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/cached_screen_session_store.h"

#include <utility>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/pref_names.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/web_contents.h"

CachedScreenSessionStore::CachedScreenSessionStore(
    content::WebContents* web_contents)
    : content::WebContentsUserData<CachedScreenSessionStore>(*web_contents) {
  if (Profile* profile =
          Profile::FromBrowserContext(web_contents->GetBrowserContext());
      profile && profile->GetPrefs()) {
    pref_change_registrar_.Init(profile->GetPrefs());
    pref_change_registrar_.Add(
        contextual_search::kSearchContentSharingSettings,
        base::BindRepeating(
            &CachedScreenSessionStore::OnContentSharingSettingsChanged,
            base::Unretained(this)));
  }
}

CachedScreenSessionStore::~CachedScreenSessionStore() = default;

content::desktop_capture::RetainedNativeScreenCaptureSession*
CachedScreenSessionStore::Retain(int64_t display_id,
                                 const content::DesktopMediaID& media_id) {
  if (!IsContentSharingEnabled()) {
    return nullptr;
  }
  std::unique_ptr<content::desktop_capture::RetainedNativeScreenCaptureSession>
      session = content::desktop_capture::RetainNativeScreenCaptureSession(
          media_id,
          omnibox::kOmniboxEverywhereCachedScreenSessionIdleTimeoutParam.Get());
  if (!session) {
    return nullptr;
  }
  content::desktop_capture::RetainedNativeScreenCaptureSession* const
      cached_session = session.get();
  // Assigning destroys, and so releases, a session that was cached for the
  // display before.
  sessions_.insert_or_assign(display_id, std::move(session));
  return cached_session;
}

content::desktop_capture::RetainedNativeScreenCaptureSession*
CachedScreenSessionStore::Get(int64_t display_id) {
  if (!IsContentSharingEnabled()) {
    return nullptr;
  }
  auto it = sessions_.find(display_id);
  return it != sessions_.end() ? it->second.get() : nullptr;
}

void CachedScreenSessionStore::Evict(int64_t display_id) {
  sessions_.erase(display_id);
}

void CachedScreenSessionStore::Clear() {
  sessions_.clear();
}

std::vector<int64_t> CachedScreenSessionStore::GetCachedDisplayIds() const {
  if (!IsContentSharingEnabled()) {
    return {};
  }
  return base::ToVector(sessions_,
                        [](const auto& entry) { return entry.first; });
}

void CachedScreenSessionStore::SetSessionForTesting(
    int64_t display_id,
    std::unique_ptr<
        content::desktop_capture::RetainedNativeScreenCaptureSession> session) {
  CHECK(session);
  CHECK(IsContentSharingEnabled());
  sessions_.insert_or_assign(display_id, std::move(session));
}

bool CachedScreenSessionStore::IsContentSharingEnabled() const {
  return pref_change_registrar_.prefs() &&
         contextual_search::ContextualSearchService::IsContextSharingEnabled(
             pref_change_registrar_.prefs());
}

void CachedScreenSessionStore::OnContentSharingSettingsChanged() {
  if (!IsContentSharingEnabled()) {
    Clear();
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(CachedScreenSessionStore);
