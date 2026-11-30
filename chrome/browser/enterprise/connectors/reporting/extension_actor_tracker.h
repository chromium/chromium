// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_EXTENSION_ACTOR_TRACKER_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_EXTENSION_ACTOR_TRACKER_H_

#include <stddef.h>

#include <optional>
#include <string_view>
#include <vector>

#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/common/extension_id.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class GURL;

namespace content {
class BrowserContext;
}  // namespace content

namespace download {
class DownloadItem;
}  // namespace download

namespace enterprise_connectors {

enum class ExtensionActorClearReason;

// Tracks the extension that most recently acted on this tab, for enterprise
// security reporting events.
//
//                    reload / back
//        +-------------------------------+
//        |                               v
//   +------+  extension  +--------+  reload /  +---------+
//   | None | ----------> | Tagged | ---------> | Pending |
//   +------+   action    +--------+    back    +---------+
//     ^  ^                 |   ^                 |
//     |  |  user action    |   |   navigation    |
//     |  +-----------------+   +--- finishes ----+
//     |                                          |
//     +--------------- user action --------------+
//
// Pending means the extension started a navigation that would otherwise look
// like the user's (e.g. tabs.goBack), so the actor is kept through it.
class ExtensionActorTracker
    : public content::WebContentsObserver,
      public content::WebContentsUserData<ExtensionActorTracker> {
 public:
  // The most downloads per tab whose actor is kept while they wait for their
  // `DownloadItem`. A download that is not allowed, or that fails before the
  // item is created, never uses its entry, so the oldest ones are dropped.
  // 100 is arbitrary: far more than a tab should have pending at once.
  static constexpr size_t kMaxPendingDownloads = 100;

  ~ExtensionActorTracker() override;

  ExtensionActorTracker(const ExtensionActorTracker&) = delete;
  ExtensionActorTracker& operator=(const ExtensionActorTracker&) = delete;

  // Returns true if extension actor attribution is enabled for
  // `browser_context`.
  static bool IsEnabled(content::BrowserContext* browser_context);

  // Marks `web_contents` as acted on by `extension_id` via `command`. Does
  // nothing for the built-in PDF Viewer: it navigates the links a user clicks,
  // so the user is the actor.
  static void SetActiveActor(content::WebContents* web_contents,
                             const extensions::ExtensionId& extension_id,
                             std::string_view command);

  // Clears active extension actor attribution on `web_contents`.
  static void ClearActiveActor(content::WebContents* web_contents);

  // Returns the active extension ID acting on `web_contents`, if any.
  static std::optional<extensions::ExtensionId> GetActiveActor(
      content::WebContents* web_contents);

  // Saves the extension acting on `web_contents`, if any, as the actor of the
  // download of `url`, for `TagDownload()` to attach. Call this when the
  // download is checked for being allowed: the tab's actor can change before
  // the `DownloadItem` is created (e.g. after a multiple-download prompt).
  // `content_initiated` is true for a renderer-initiated download and false
  // for a navigation. `from_download_cross_origin_redirect` is true for the
  // second check of a renderer-initiated download that restarted as a
  // navigation; nothing is saved then.
  static void RecordPendingDownload(
      content::WebContents* web_contents,
      const GURL& url,
      bool content_initiated,
      bool from_download_cross_origin_redirect = false);

  // Attaches to `download`, as `DownloadExtensionActorData`, the actor that
  // `RecordPendingDownload()` saved for it, if any. Only navigation and
  // renderer-initiated downloads are tagged: those are the only ones a page
  // can start.
  static void TagDownload(download::DownloadItem* download);

  // content::WebContentsObserver:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;
  void DidOpenRequestedURL(content::WebContents* new_contents,
                           content::RenderFrameHost* source_render_frame_host,
                           const GURL& url,
                           const content::Referrer& referrer,
                           ui::mojom::WindowOpenDisposition disposition,
                           ui::PageTransition transition,
                           bool started_from_context_menu,
                           bool renderer_initiated) override;

 private:
  friend class content::WebContentsUserData<ExtensionActorTracker>;

  struct PendingDownload;

  explicit ExtensionActorTracker(content::WebContents* web_contents);

  static void SetActiveActorInternal(
      content::WebContents* web_contents,
      const extensions::ExtensionId& extension_id,
      bool is_initial_navigation);

  // Clears the active actor, recording `reason` if one was set.
  void ResetActiveActor(ExtensionActorClearReason reason);

  std::optional<extensions::ExtensionId> active_actor_id_;
  bool is_initial_navigation_ = false;

  // Oldest first. An entry is removed when its `DownloadItem` is tagged.
  std::vector<PendingDownload> pending_downloads_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_EXTENSION_ACTOR_TRACKER_H_
