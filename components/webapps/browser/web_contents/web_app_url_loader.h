// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAPPS_BROWSER_WEB_CONTENTS_WEB_APP_URL_LOADER_H_
#define COMPONENTS_WEBAPPS_BROWSER_WEB_CONTENTS_WEB_APP_URL_LOADER_H_

#include <stdint.h>

#include <iosfwd>
#include <memory>
#include <string_view>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "content/public/browser/navigation_controller.h"

class GURL;

namespace content {
class BrowserContext;
class NavigationThrottleRegistry;
class Page;
class WebContents;
}  // namespace content

namespace webapps {

// Result enum values are persisted to logs. Entries should not be renumbered
// and numeric values should never be reused. Update corresponding enums.xml
// entry when making changes here.
enum class WebAppUrlLoaderResult {
  // The provided URL (matched using |UrlComparison|) was loaded.
  kUrlLoaded = 0,
  // The provided URL redirected to another URL (that did not match using
  // |UrlComparison|), committed a URL that did not match, or changed its URL
  // after commit before `DidFinishLoad`.
  kRedirectedUrlLoaded = 1,
  // The navigation failed or aborted before committing for an unknown reason.
  kFailedUnknownReason = 2,
  kFailedPageTookTooLong = 3,
  kFailedWebContentsDestroyed = 4,
  kFailedErrorPageLoaded = 5,

  kMaxValue = kFailedErrorPageLoaded,
};

std::ostream& operator<<(std::ostream& os, WebAppUrlLoaderResult result);

// Loads URLs into a `WebContents` with three navigation controls:
// - `PrepareForLoad()`: Resets the `WebContents` to a clean, opaque-origin
//   `about:blank` page (no-oping if already prepared). `LoadUrl()` runs
//   this first and propagates failures.
// - `MaybeCreateAndAddNavigationThrottle()`: Enforces `UrlComparison` redirect
//   scope during active loads for cross-document primary and prerendered
//   main-frame navigations.
// - `CreateBackgroundWebContents()` / `EnablePersistentNavigationPolicy()`:
//   Opt-in policy for delegate-free background `WebContents`, gated by
//   `features::kWebAppSharedWebContentsNavigationThrottle`, that blocks
//   cross-document main-frame navigations and popups outside active loads.
//   Prefer `CreateBackgroundWebContents()` for new background `WebContents` so
//   the first `PrepareForLoad()` call also reuses the initial
//   `BrowsingInstance`.
//
// Callers should keep at most one in-flight `LoadUrl()` or `PrepareForLoad()`
// per `WebAppUrlLoader` and `WebContents`. Starting a second call cancels the
// earlier one on that pair by silently dropping its callback and suppressing
// its UMA histogram (matching `~WebAppUrlLoader()`). Callers awaiting the
// dropped callback can hang, and test fakes may always invoke callbacks and
// not catch overlapping calls. Loads on other `WebAppUrlLoader` instances or
// other `WebContents` are unaffected.
class WebAppUrlLoader {
 public:
  // How to compare resolved URL against the given URL for the purpose of
  // determining a successful load.
  enum class UrlComparison {
    kExact,
    kIgnoreQueryParamsAndRef,
    kSameOrigin,
  };

  // Exposed for testing.
  static constexpr base::TimeDelta kSecondsToWaitForWebContentsLoad =
      base::Seconds(30);

  using Result = WebAppUrlLoaderResult;

  using ResultCallback = base::OnceCallback<void(WebAppUrlLoaderResult)>;

  WebAppUrlLoader();
  // Destroying the loader immediately cancels all active operations, stopping
  // timers and ignoring any pending callbacks.
  virtual ~WebAppUrlLoader();

  // Navigates `web_contents` to about:blank, followed by navigating to `url`.
  // This prevents races with events from old contents loaded in the
  // `web_contents`. Compares `url` with the resolved URL using
  // `url_comparison`, and runs `callback` with the result code. Empty URLs and
  // `filesystem:`, `blob:`, `file:`, `data:`, and `view-source:` URLs fail
  // with `kFailedUnknownReason` after `PrepareForLoad()` succeeds.
  //
  // Callers should keep at most one in-flight operation per `WebAppUrlLoader`
  // and `WebContents`. See the class comment for the cancellation contract.
  virtual void LoadUrl(const GURL& url,
                       content::WebContents* web_contents,
                       UrlComparison url_comparison,
                       ResultCallback callback);

  // Navigates `web_contents` to about:blank, followed by navigating based on
  // `load_url_params`. This prevents races with events from old contents loaded
  // in the `web_contents`. Compares the resolved URL with `url_comparison`, and
  // runs `callback` with the result code. Empty URLs and `filesystem:`,
  // `blob:`, `file:`, `data:`, and `view-source:` URLs fail with
  // `kFailedUnknownReason` after `PrepareForLoad()` succeeds.
  //
  // Callers should keep at most one in-flight operation per `WebAppUrlLoader`
  // and `WebContents`. See the class comment for the cancellation contract.
  virtual void LoadUrl(
      content::NavigationController::LoadURLParams load_url_params,
      content::WebContents* web_contents,
      UrlComparison url_comparison,
      ResultCallback callback);

  // Registers a NavigationThrottle on `registry` if `registry`'s
  // NavigationHandle is currently undergoing a WebAppUrlLoader load or targets
  // the main frame of a WebContents with persistent navigation policy enabled.
  // This ensures out-of-scope redirects and cross-document primary or
  // prerendered main-frame navigations without an active load are constrained
  // before network requests or commits occur.
  static void MaybeCreateAndAddNavigationThrottle(
      content::NavigationThrottleRegistry& registry);

  // Creates a delegate-free background `WebContents` (`browser_context` must
  // be non-null) with `EnablePersistentNavigationPolicy()` enabled.
  //
  // Production callers creating a background `WebContents` should use this
  // factory instead of calling `EnablePersistentNavigationPolicy()` directly,
  // and must keep the returned `WebContents` delegate-free (attaching a
  // delegate triggers the `CHECK` in `HasPersistentNavigationPolicy()`) and
  // avoid sharing its initial `SiteInstance`.
  //
  // Marks the initial blank page so the first `PrepareForLoad()` call reuses
  // the initial `BrowsingInstance` instead of creating an unnecessary
  // speculative `RenderFrameHost`, provided the page is still untouched (no
  // prior navigation, pending load, opener, live frame, prior renderer
  // exit/crash, other active related `WebContents`, or delegate attached in
  // embedders without `MaybeCreateAndAddNavigationThrottle()`).
  static std::unique_ptr<content::WebContents> CreateBackgroundWebContents(
      content::BrowserContext* browser_context);

  // Enables the persistent navigation policy described in the class comment on
  // `web_contents` (must be non-null and have no `WebContentsDelegate`, as with
  // shared background `WebContents`). Unlike `CreateBackgroundWebContents()`,
  // this does not mark the initial blank page as fresh, so it is intended for
  // tests or pre-existing delegate-free `WebContents`. Enforcement is gated by
  // `features::kWebAppSharedWebContentsNavigationThrottle`; the delegate-free
  // CHECK always runs on tagged `WebContents`.
  static void EnablePersistentNavigationPolicy(
      content::WebContents* web_contents);

  // Returns true if `web_contents` has the persistent navigation policy
  // attached and the policy feature is enabled. CHECK-fails if a tagged
  // `web_contents` has a `WebContentsDelegate`.
  static bool HasPersistentNavigationPolicy(content::WebContents* web_contents);

  // Used by `LoadUrl()` to put `web_contents` into a clean state, will noop if
  // called redundantly. Useful for other uses of `web_contents`, e.g.
  // downloading icons. Invokes `complete` with the load result.
  //
  // Callers should keep at most one in-flight operation per `WebAppUrlLoader`
  // and `WebContents`. See the class comment for the cancellation contract.
  virtual void PrepareForLoad(content::WebContents* web_contents,
                              ResultCallback complete);

 private:
  struct ActiveOperation;

  std::vector<ActiveOperation>::iterator FindOperation(uint64_t op_id);
  uint64_t RegisterOperation(base::WeakPtr<content::WebContents> web_contents);
  void PostOperationResult(base::WeakPtr<content::WebContents> web_contents,
                           ResultCallback callback,
                           Result result);
  void CancelOperationsForWebContents(
      base::WeakPtr<content::WebContents> web_contents);

  void RunPrepareForLoadNoOp(uint64_t op_id,
                             base::WeakPtr<content::WebContents> web_contents,
                             base::WeakPtr<content::Page> expected_page,
                             ResultCallback complete);

  void OnLoadUrlPrepared(
      content::NavigationController::LoadURLParams load_url_params,
      base::WeakPtr<content::WebContents> web_contents,
      UrlComparison url_comparison,
      ResultCallback callback,
      Result prepare_result);

  void LoadUrlInternal(
      content::NavigationController::LoadURLParams load_url_params,
      base::WeakPtr<content::WebContents> web_contents,
      UrlComparison url_comparison,
      bool is_about_blank_reset,
      ResultCallback callback);

  void CompleteOperation(uint64_t op_id,
                         ResultCallback callback,
                         Result result);

  ResultCallback BindOnUrlLoaded(std::string_view metrics_name,
                                 ResultCallback callback);

  // Callers assume that destroying this object will avoid any callback given to
  // it from being called. This is done by intercepting the callback here bound
  // with a weak pointer.
  void OnUrlLoaded(std::string_view metrics_name,
                   ResultCallback callback,
                   WebAppUrlLoaderResult result);

  uint64_t next_operation_id_ = 1;

  // Owned by this loader so `~WebAppUrlLoader()` and
  // `CancelOperationsForWebContents()` tear down in-flight observations,
  // timers, and queued no-op prepares immediately. Declared before
  // `weak_factory_` so `WeakPtr`s are invalidated before operations are
  // destroyed.
  std::vector<ActiveOperation> active_operations_;

  base::WeakPtrFactory<WebAppUrlLoader> weak_factory_{this};
};

}  // namespace webapps

#endif  // COMPONENTS_WEBAPPS_BROWSER_WEB_CONTENTS_WEB_APP_URL_LOADER_H_
