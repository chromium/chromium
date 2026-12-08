// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_CACHED_SCREEN_SESSION_STORE_H_
#define CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_CACHED_SCREEN_SESSION_STORE_H_

#include <stdint.h>

#include <memory>
#include <vector>

#include "base/containers/flat_map.h"
#include "content/public/browser/web_contents_user_data.h"

namespace content {
struct DesktopMediaID;
namespace desktop_capture {
class RetainedNativeScreenCaptureSession;
}  // namespace desktop_capture
}  // namespace content

// Caches the native screen capture picker sessions of the screens that the user
// picked, one per display, so that a display can be captured again without
// showing the picker. A session is released when it is evicted or replaced, or
// when the `WebContents` that this store is attached to is destroyed.
class CachedScreenSessionStore
    : public content::WebContentsUserData<CachedScreenSessionStore> {
 public:
  CachedScreenSessionStore(const CachedScreenSessionStore&) = delete;
  CachedScreenSessionStore& operator=(const CachedScreenSessionStore&) = delete;
  ~CachedScreenSessionStore() override;

  // Retains the native picker session `media_id`, which captures the display
  // `display_id`, and caches it for that display. This releases a session that
  // was cached for the display before. Returns the cached session, or nullptr
  // if the session could not be retained, in which case the cache is unchanged.
  content::desktop_capture::RetainedNativeScreenCaptureSession* Retain(
      int64_t display_id,
      const content::DesktopMediaID& media_id);

  // Returns the session that is cached for `display_id`, or nullptr if there is
  // none. The store owns the session, which is destroyed once it is evicted or
  // replaced.
  content::desktop_capture::RetainedNativeScreenCaptureSession* Get(
      int64_t display_id);

  // Releases the session that is cached for `display_id`, if any.
  void Evict(int64_t display_id);

  // Releases all cached sessions.
  void Clear();

  // Returns the ids of the displays that have a cached session, in ascending
  // order.
  std::vector<int64_t> GetCachedDisplayIds() const;

  // Stores `session` for `display_id`, replacing any session that was cached
  // for that display before.
  void SetSessionForTesting(
      int64_t display_id,
      std::unique_ptr<
          content::desktop_capture::RetainedNativeScreenCaptureSession>
          session);

 private:
  friend class content::WebContentsUserData<CachedScreenSessionStore>;

  explicit CachedScreenSessionStore(content::WebContents* web_contents);

  // The cached sessions, keyed by the id of the display that they capture.
  base::flat_map<
      int64_t,
      std::unique_ptr<
          content::desktop_capture::RetainedNativeScreenCaptureSession>>
      sessions_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_CACHED_SCREEN_SESSION_STORE_H_
