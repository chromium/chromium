// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_UTIL_H_
#define CHROME_BROWSER_ACTOR_ACTOR_UTIL_H_

#include <optional>
#include <string_view>
#include <vector>

#include "base/auto_reset.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "url/gurl.h"

namespace content {
class NavigationHandle;
struct OpenURLParams;
class Page;
class WebContents;
}  // namespace content

namespace glic {
class GlicInstance;
}

namespace url {
class Origin;
}  // namespace url

namespace actor {

class ActorSurface;
class ActorTask;
class EnterprisePolicyChecker;

// Resolves the current WebContents for `actor_surface` without CHECK-failing if
// a tab-backed surface's TabInterface has already been destroyed.
content::WebContents* GetWebContentsIfSurfaceAlive(
    const ActorSurface* actor_surface);

// Observes `web_contents` as a WebContentsObserver so mid-fetch A -> B -> A
// same-document transitions are caught even when the final URL matches the
// initial URL. Latches `HasUrlChanged()` whenever its primary page changes or a
// primary main frame navigation commits (either cross-document or same-document
// to a URL differing, ignoring fragment, from the URL at construction time).
class PrimaryMainFrameUrlChangeObserver : public content::WebContentsObserver {
 public:
  explicit PrimaryMainFrameUrlChangeObserver(
      content::WebContents& web_contents);
  PrimaryMainFrameUrlChangeObserver(const PrimaryMainFrameUrlChangeObserver&) =
      delete;
  PrimaryMainFrameUrlChangeObserver& operator=(
      const PrimaryMainFrameUrlChangeObserver&) = delete;
  ~PrimaryMainFrameUrlChangeObserver() override;

  bool HasUrlChanged() const;

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  const GURL initial_url_without_ref_;
  bool url_changed_ = false;
};

// Returns the GlicInstance associated with `task`, or nullptr if `task` is not
// associated with a Glic instance.
glic::GlicInstance* GetGlicInstanceForTask(const ActorTask& task);

// Returns whether `task` is associated with a Glic instance.
bool HasGlicInstanceForTask(const ActorTask& task);

// Returns whether the given WebContents is associated with an actor task.
bool HaveActiveTaskForContents(content::WebContents* source_contents);

// Returns true if the given WebContents is associated with an actor task and
// the task is running in the background.
// For tab-backed surfaces, this is based not just on whether the tab for the
// task is active, but also on the Glic instance that could be seen by the user:
// if the Glic instance associated with the task is showing, then the task is
// not considered to be in the background. Headless surfaces have no tab or
// browser window and are always considered to be running in the background.
bool IsRunningBackgroundActorTask(content::WebContents& source_contents);

// Returns true if the given RenderFrameHost belongs to a tab being controlled
// by an actor task and if the task's current state disallows opening new web
// contents.
// TODO(b/420669167): Remove this.
bool HasActorTaskPreventingNewWebContents(content::RenderFrameHost* rfh);

// Action to take when a tab controlled by an actor task attempts to open a new
// WebContents.
// TODO(b/420669167): Remove this.
enum class ActorNewWebContentsAction {
  // Allow the navigation to proceed normally.
  kAllow,
  // Redirect the navigation into the current tab's primary main frame.
  kForceCurrentTab,
  // Suppress the navigation without creating a new WebContents or navigating
  // the current tab (for example, picture-in-picture, split view, or
  // off-the-record requests).
  kSuppress,
};

// Returns true if an actor task controlling `rfh` prevents opening a new
// WebContents and `rfh` is not sandboxed against top-level navigation.
// TODO(b/420669167): Remove this.
bool ShouldForceSameTabForActor(content::RenderFrameHost* rfh);

// Returns the action `CreateCustomWebContents()` should take for a
// new-WebContents request with `disposition` from `opener`.
// TODO(b/420669167): Remove this.
ActorNewWebContentsAction GetActorNewWebContentsAction(
    content::RenderFrameHost* opener,
    ::ui::mojom::WindowOpenDisposition disposition);

// Returns the action `OpenURLFromTab()` should take for a navigation in
// `params` from `source`.
// TODO(b/420669167): Remove this.
ActorNewWebContentsAction GetActorOpenURLAction(
    content::WebContents* source,
    const content::OpenURLParams& params);

// Returns an encoded screenshot, which is a copy of `screenshot_data` with
// bounding boxes drawn around iframes, as specified in `screenshot_info`.
// Returns std::nullopt if `screenshot_data` cannot be decoded, or if the
// resulting image cannot be encoded.
std::optional<std::vector<uint8_t>> GetScreenshotWithIframeBoundingBoxes(
    const std::vector<uint8_t>& screenshot_data,
    std::string_view mime_type,
    const optimization_guide::proto::ScreenshotInfo& screenshot_info);

// When operating on an opaque site, we choose to use the precursor's origin
// when judging whether a user confirmation should be triggered or not. We are
// effectively using `url::Origin::Create(rfh.GetLastCommittedUrl())` in lieu of
// `rfh.GetLastCommittedOrigin()` for this "security" purpose, contrary to the
// guidance here (docs/security/origin-vs-url.md).
//
// This is an intentional decision since it relates to user confirmations and it
// would be confusing to ask the user to distinguish between opaque domains.
url::Origin OriginOrPrecursorIfOpaque(const url::Origin& origin);

// Returns `url_to_commit` if its origin/precursor already matches
// `origin_to_commit`'s tuple or precursor (preserving path/query for URL-level
// policy checks), or if `origin_to_commit` has no tuple/precursor (e.g.
// browser-initiated about:blank). Otherwise (e.g. renderer-initiated
// about:blank or about:srcdoc that inherited a tuple/precursor origin), returns
// the precursor/tuple origin's GURL so gating evaluates the true security
// principal rather than "about:blank".
GURL GetEffectiveUrlForGating(const GURL& url_to_commit,
                              const url::Origin& origin_to_commit);

// Evaluates enterprise policy against an Android PDF tab's `web_contents_url`,
// `main_frame_origin`, and `canonical_filepath`. Exposed for unit testing on
// non-Android platforms.
bool IsAndroidPdfBlockedByEnterprisePolicyForTesting(
    const EnterprisePolicyChecker& policy_checker,
    const GURL& web_contents_url,
    const url::Origin& main_frame_origin,
    std::string_view canonical_filepath);

// Returns true if `web_contents`'s primary main frame effective URL (including
// inner origin resolution for `blob:`/`filesystem:` and opaque precursors, as
// well as hostless scheme/prefix filters) is explicitly blocked by
// `policy_checker` (fails closed if the main frame is unavailable).
bool IsWebContentsBlockedByEnterprisePolicy(
    const EnterprisePolicyChecker& policy_checker,
    const content::WebContents& web_contents);

// Returns whether background actuation is enabled on Android (always false on
// other platforms).
bool IsBackgroundActuationEnabled();

// Returns whether a new headless surface may be created for a HEADLESS task.
bool SupportsHeadlessSurfaceCreation();

// Overrides `SupportsHeadlessSurfaceCreation()` for the lifetime of the
// returned `base::AutoReset`.
[[nodiscard]] base::AutoReset<std::optional<bool>>
SetSupportsHeadlessSurfaceCreationForTesting(bool supported);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_UTIL_H_
