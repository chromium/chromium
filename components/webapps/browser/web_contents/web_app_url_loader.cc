// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/web_contents/web_app_url_loader.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/process/kill.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "components/webapps/browser/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_handle_user_data.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/page.h"
#include "content/public/browser/page_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/url_constants.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace webapps {

class WebAppUrlLoaderTask;

namespace {
using UrlComparison = WebAppUrlLoader::UrlComparison;

// Empty per-WebContents marker attached to delegate-free shared WebContents
// (such as WebAppCommandManager::shared_web_contents_). When
// `features::kWebAppSharedWebContentsNavigationThrottle` is enabled, it
// enforces WebAppUrlLoader navigation throttling across the WebContents
// lifetime and causes `ChromeContentBrowserClient::CanCreateWindow()` to deny
// `window.open()`. Tagged WebContents are unconditionally CHECKed to remain
// delegate-free (even if the feature flag is off) so BackForwardCache stays
// disabled.
class WebAppUrlLoaderNavigationPolicy
    : public content::WebContentsUserData<WebAppUrlLoaderNavigationPolicy> {
 public:
  ~WebAppUrlLoaderNavigationPolicy() override = default;

 private:
  friend class content::WebContentsUserData<WebAppUrlLoaderNavigationPolicy>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  explicit WebAppUrlLoaderNavigationPolicy(content::WebContents* web_contents)
      : content::WebContentsUserData<WebAppUrlLoaderNavigationPolicy>(
            *web_contents) {}
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(WebAppUrlLoaderNavigationPolicy);

// Empty per-Page marker attached to a primary main-frame `content::Page`
// committed by a browser-initiated `PrepareForLoad()` `about:blank` load so
// subsequent calls (even across separate `WebAppUrlLoader` instances) no-op
// only while that page remains cleanly loaded. Committed cross-document
// navigations create a new `content::Page` without the marker.
class WebAppUrlLoaderPreparedPage
    : public content::PageUserData<WebAppUrlLoaderPreparedPage> {
 public:
  ~WebAppUrlLoaderPreparedPage() override = default;

  static void ClearForPage(content::Page& page) {
    if (GetForPage(page)) {
      DeleteForPage(page);
    }
  }

 private:
  friend class content::PageUserData<WebAppUrlLoaderPreparedPage>;
  PAGE_USER_DATA_KEY_DECL();

  explicit WebAppUrlLoaderPreparedPage(content::Page& page)
      : content::PageUserData<WebAppUrlLoaderPreparedPage>(page) {}
};

PAGE_USER_DATA_KEY_IMPL(WebAppUrlLoaderPreparedPage);

// Empty per-Page marker attached by `CreateBackgroundWebContents()` to the
// untouched initial `content::Page` of a newly created background
// `WebContents`. `PrepareForLoad()` consumes this marker once so the first
// `about:blank` reset reuses the initial `BrowsingInstance` instead of
// creating an unnecessary speculative `RenderFrameHost`.
class WebAppUrlLoaderFreshInitialPage
    : public content::PageUserData<WebAppUrlLoaderFreshInitialPage> {
 public:
  ~WebAppUrlLoaderFreshInitialPage() override = default;

 private:
  friend class content::PageUserData<WebAppUrlLoaderFreshInitialPage>;
  PAGE_USER_DATA_KEY_DECL();

  explicit WebAppUrlLoaderFreshInitialPage(content::Page& page)
      : content::PageUserData<WebAppUrlLoaderFreshInitialPage>(page) {}
};

PAGE_USER_DATA_KEY_IMPL(WebAppUrlLoaderFreshInitialPage);

bool EqualsWithComparison(const GURL& a,
                          const GURL& b,
                          UrlComparison url_comparison) {
  DCHECK(a.is_valid());
  DCHECK(b.is_valid());
  if (a == b) {
    return true;
  }
  GURL::Replacements replace;
  switch (url_comparison) {
    case UrlComparison::kExact:
      return false;
    case UrlComparison::kSameOrigin:
      replace.ClearPath();
      [[fallthrough]];
    case UrlComparison::kIgnoreQueryParamsAndRef:
      replace.ClearQuery();
      replace.ClearRef();
      break;
  }
  return a.ReplaceComponents(replace) == b.ReplaceComponents(replace);
}

// User data attached to a NavigationHandle during WebAppUrlLoader operations to
// enforce URL constraints during navigation and redirect handling.
class WebAppUrlLoaderNavigationHandleData
    : public content::NavigationHandleUserData<
          WebAppUrlLoaderNavigationHandleData> {
 public:
  ~WebAppUrlLoaderNavigationHandleData() override = default;

  static void SetOrCreateForNavigationHandle(
      content::NavigationHandle& navigation_handle,
      base::WeakPtr<const WebAppUrlLoaderTask> loader_task,
      const GURL& desired_url,
      UrlComparison url_comparison) {
    if (auto* existing = GetForNavigationHandle(navigation_handle)) {
      existing->loader_task_ = std::move(loader_task);
      existing->desired_url_ = desired_url;
      existing->url_comparison_ = url_comparison;
      existing->is_redirect_blocked_ = false;
      return;
    }
    CreateForNavigationHandle(navigation_handle, std::move(loader_task),
                              desired_url, url_comparison);
  }

  bool HasActiveLoaderTask() const;
  bool IsForLoaderTask(const WebAppUrlLoaderTask* loader_task) const {
    return loader_task_.get() == loader_task;
  }
  const GURL& desired_url() const { return desired_url_; }
  UrlComparison url_comparison() const { return url_comparison_; }
  bool is_redirect_blocked() const { return is_redirect_blocked_; }
  void set_redirect_blocked(bool blocked) { is_redirect_blocked_ = blocked; }

 private:
  friend class content::NavigationHandleUserData<
      WebAppUrlLoaderNavigationHandleData>;
  NAVIGATION_HANDLE_USER_DATA_KEY_DECL();

  WebAppUrlLoaderNavigationHandleData(
      content::NavigationHandle& navigation_handle,
      base::WeakPtr<const WebAppUrlLoaderTask> loader_task,
      const GURL& desired_url,
      UrlComparison url_comparison)
      : loader_task_(std::move(loader_task)),
        desired_url_(desired_url),
        url_comparison_(url_comparison) {}

  base::WeakPtr<const WebAppUrlLoaderTask> loader_task_;
  GURL desired_url_;
  UrlComparison url_comparison_;
  bool is_redirect_blocked_ = false;
};

NAVIGATION_HANDLE_USER_DATA_KEY_IMPL(WebAppUrlLoaderNavigationHandleData);

// Enforces URL and navigation constraints on both URL-loader and
// commit-without-URL-loader paths for cross-document primary and prerendered
// main-frame navigations (subframes, same-document navigations, and
// pre-throttle error pages are not throttled):
// - While a `WebAppUrlLoader` load is active, allows the navigation and any
//   redirects whose URL matches the load's `UrlComparison`, and cancels
//   out-of-scope redirects (as well as renderer-initiated navigations while
//   loading `about:blank`).
// - When persistent navigation policy is enabled on the `WebContents`, cancels
//   any cross-document primary or prerendered main-frame navigation that does
//   not have an active `WebAppUrlLoader` load (e.g. post-load script
//   navigations).
class WebAppUrlLoaderNavigationThrottle : public content::NavigationThrottle {
 public:
  explicit WebAppUrlLoaderNavigationThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~WebAppUrlLoaderNavigationThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override { return CheckNavigation(); }

  ThrottleCheckResult WillRedirectRequest() override {
    return CheckNavigation();
  }

  ThrottleCheckResult WillCommitWithoutUrlLoader() override {
    return CheckNavigation();
  }

  ThrottleCheckResult WillProcessResponse() override {
    return CheckNavigation();
  }

  ThrottleCheckResult WillFailRequest() override {
    if (WebAppUrlLoader::HasPersistentNavigationPolicy(
            navigation_handle()->GetWebContents())) {
      auto* data = WebAppUrlLoaderNavigationHandleData::GetForNavigationHandle(
          *navigation_handle());
      if (!data || !data->HasActiveLoaderTask()) {
        return content::NavigationThrottle::CANCEL_AND_IGNORE;
      }
    }
    return content::NavigationThrottle::PROCEED;
  }

  const char* GetNameForLogging() override {
    return "WebAppUrlLoaderNavigationThrottle";
  }

 private:
  ThrottleCheckResult CheckNavigation() {
    auto* data = WebAppUrlLoaderNavigationHandleData::GetForNavigationHandle(
        *navigation_handle());
    if (!data) {
      return content::NavigationThrottle::CANCEL_AND_IGNORE;
    }
    if (WebAppUrlLoader::HasPersistentNavigationPolicy(
            navigation_handle()->GetWebContents()) &&
        !data->HasActiveLoaderTask()) {
      return content::NavigationThrottle::CANCEL_AND_IGNORE;
    }
    if (data->desired_url().IsAboutBlank() &&
        navigation_handle()->IsRendererInitiated()) {
      return content::NavigationThrottle::CANCEL_AND_IGNORE;
    }
    const GURL& target_url = navigation_handle()->GetURL();
    if (!target_url.is_valid() || !data->desired_url().is_valid() ||
        !EqualsWithComparison(target_url, data->desired_url(),
                              data->url_comparison())) {
      data->set_redirect_blocked(true);
      return content::NavigationThrottle::CANCEL_AND_IGNORE;
    }

    return content::NavigationThrottle::PROCEED;
  }
};

// TODO(b/302531937): Make this a utility that can be used through out the
// web_applications/ system.
bool WebContentsShuttingDown(content::WebContents* web_contents) {
  return !web_contents || web_contents->IsBeingDestroyed() ||
         web_contents->GetBrowserContext()->ShutdownStarted();
}

WebAppUrlLoader::Result ResultForNavigationNotStarted(
    content::NavigationNotStartedReason reason) {
  using Reason = content::NavigationNotStartedReason;
  switch (reason) {
    case Reason::kContextShutdown:
      return WebAppUrlLoader::Result::kFailedWebContentsDestroyed;
    case Reason::kInvalidUrl:
    case Reason::kOversizedUrl:
    case Reason::kBlockedRendererDebugUrl:
    case Reason::kDisallowedScheme:
    case Reason::kAttachingInnerDelegate:
    case Reason::kRendererDebugUrlHandled:
    // `kDuplicateNavigationIgnored` intentionally maps to
    // `kFailedUnknownReason` because `LoadURLWithParamsForResult()` does not
    // expose the in-flight navigation's handle.
    case Reason::kDuplicateNavigationIgnored:
    case Reason::kCancelledDuringStart:
      return WebAppUrlLoader::Result::kFailedUnknownReason;
  }
}

bool IsOpaqueAboutBlank(content::RenderFrameHost* rfh) {
  return rfh && rfh->GetLastCommittedURL() == GURL(url::kAboutBlankURL) &&
         rfh->GetLastCommittedOrigin().opaque();
}

bool IsCleanPreparedAboutBlank(content::WebContents* web_contents) {
  CHECK(!WebContentsShuttingDown(web_contents));
  return web_contents->GetController().GetPendingEntry() == nullptr &&
         !web_contents->IsLoading() &&
         web_contents->GetVisibleURL() == GURL(url::kAboutBlankURL) &&
         IsOpaqueAboutBlank(web_contents->GetPrimaryMainFrame()) &&
         web_contents->IsDocumentOnLoadCompletedInPrimaryMainFrame() &&
         WebAppUrlLoaderPreparedPage::GetForPage(
             web_contents->GetPrimaryPage()) != nullptr;
}

// Removes the one-shot `WebAppUrlLoaderFreshInitialPage` marker from
// `web_contents`'s primary page if present, and returns true only if the
// initial `BrowsingInstance` is still untouched and safe to reuse.
bool ConsumeFreshInitialPage(content::WebContents* web_contents) {
  CHECK(!WebContentsShuttingDown(web_contents));
  content::Page& primary_page = web_contents->GetPrimaryPage();
  if (!WebAppUrlLoaderFreshInitialPage::GetForPage(primary_page)) {
    return false;
  }
  WebAppUrlLoaderFreshInitialPage::DeleteForPage(primary_page);
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  CHECK(rfh);
  return !web_contents->GetDelegate() &&
         web_contents->GetController().IsInitialBlankNavigation() &&
         web_contents->GetController().GetPendingEntry() == nullptr &&
         !web_contents->IsLoading() && !web_contents->HasOpener() &&
         !rfh->IsRenderFrameLive() &&
         web_contents->GetCrashedStatus() ==
             base::TERMINATION_STATUS_STILL_RUNNING &&
         rfh->GetSiteInstance()->GetRelatedActiveContentsCount() == 1;
}

}  // namespace

class WebAppUrlLoaderTask : public content::WebContentsObserver {
 public:
  WebAppUrlLoaderTask() = default;
  WebAppUrlLoaderTask(const WebAppUrlLoaderTask&) = delete;
  WebAppUrlLoaderTask& operator=(const WebAppUrlLoaderTask&) = delete;
  WebAppUrlLoaderTask(WebAppUrlLoaderTask&&) = delete;
  WebAppUrlLoaderTask& operator=(WebAppUrlLoaderTask&&) = delete;
  ~WebAppUrlLoaderTask() override {
    // Stop observing before member destructors destroy `callback_`, whose
    // destructor can destroy `WebContents` and re-enter
    // `WebContentsDestroyed()` on a partially destroyed task.
    timer_.Stop();
    Observe(nullptr);
  }

  bool IsActive() const { return !callback_.is_null(); }

  void LoadUrl(content::NavigationController::LoadURLParams load_params,
               content::WebContents* web_contents,
               UrlComparison url_comparison,
               bool is_about_blank_reset,
               WebAppUrlLoader::ResultCallback callback) {
    CHECK(web_contents);
    url_ = load_params.url;
    url_comparison_ = url_comparison;
    is_about_blank_reset_ = is_about_blank_reset;
    CHECK(!is_about_blank_reset_ || url_ == GURL(url::kAboutBlankURL));
    callback_ = std::move(callback);
    Observe(web_contents);

    if (WebContentsShuttingDown(web_contents)) {
      PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
      return;
    }

    base::WeakPtr<WebAppUrlLoaderTask> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    CHECK(!in_load_url_with_params_);
    in_load_url_with_params_ = true;
    base::expected<base::WeakPtr<content::NavigationHandle>,
                   content::NavigationNotStartedReason>
        navigation_result =
            web_contents->GetController().LoadURLWithParamsForResult(
                load_params);
    // `PostResultTask()` transfers `callback_`, and `this` can already be
    // destroyed before `LoadURLWithParamsForResult()` returns if a nested
    // `RunLoop` runs `CompleteOperation()` or reentrant preemption cancels
    // `this`. If `PostResultTask()` ran (including when `PostTask()` rejects
    // during sequence teardown), `!callback_` is true.
    if (!weak_this) {
      return;
    }
    in_load_url_with_params_ = false;

    if (!callback_) {
      return;
    }

    if (WebContentsShuttingDown(web_contents)) {
      PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
      return;
    }

    if (!navigation_result.has_value()) {
      if (HandleNavigationNotStarted(web_contents, navigation_result.error(),
                                     std::move(weak_this))) {
        return;
      }
    } else {
      // `LoadURLWithParamsForResult()` guarantees a non-null handle on success.
      CHECK(navigation_result.value());
      if (!navigation_id_.has_value()) {
        navigation_id_ = navigation_result.value()->GetNavigationId();
      }
    }

    timer_.Start(FROM_HERE, WebAppUrlLoader::kSecondsToWaitForWebContentsLoad,
                 base::BindOnce(&WebAppUrlLoaderTask::OnLoadUrlTimeout,
                                // OneShotTimer is owned by this class and
                                // it guarantees that it will never run after
                                // it's destroyed.
                                base::Unretained(this)));
  }

  // WebContentsObserver
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (WebContentsShuttingDown(web_contents())) {
      PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
      return;
    }

    if (navigation_handle->IsInPrimaryMainFrame()) {
      const bool is_renderer_initiated_during_about_blank =
          url_.IsAboutBlank() && navigation_handle->IsRendererInitiated();
      const bool is_non_about_blank_during_prepare =
          is_about_blank_reset_ &&
          navigation_handle->GetURL() != GURL(url::kAboutBlankURL);
      const bool matches_expected_load =
          !is_renderer_initiated_during_about_blank &&
          !is_non_about_blank_during_prepare;
      if (in_load_url_with_params_ && !navigation_id_.has_value() &&
          matches_expected_load) {
        navigation_id_ = navigation_handle->GetNavigationId();
      }
      WebAppUrlLoaderNavigationHandleData::SetOrCreateForNavigationHandle(
          *navigation_handle, weak_ptr_factory_.GetWeakPtr(), url_,
          url_comparison_);
    }
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (WebContentsShuttingDown(web_contents())) {
      PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
      return;
    }

    if (!navigation_handle->IsInPrimaryMainFrame()) {
      return;
    }

    const bool is_navigation_for_this_task =
        navigation_id_.has_value() &&
        *navigation_id_ == navigation_handle->GetNavigationId();
    auto* data = WebAppUrlLoaderNavigationHandleData::GetForNavigationHandle(
        *navigation_handle);
    const bool data_is_for_current_loader_task =
        data && data->IsForLoaderTask(this);
    if (!is_navigation_for_this_task && !data_is_for_current_loader_task) {
      return;
    }

    if (!navigation_handle->HasCommitted()) {
      if (data && data->is_redirect_blocked()) {
        LOG(ERROR) << "Error loading " << url_
                   << "  page redirected to unexpected destination.";
        PostResultTask(WebAppUrlLoader::Result::kRedirectedUrlLoaded);
        return;
      }
      // If this task's cross-document navigation aborts before committing
      // (e.g. cancelled by the renderer, HTTP 204/205, download, or an
      // external `ClosePage()` discarding a speculative `RenderFrameHost`
      // during a `PrepareForLoad()` reset), fail immediately rather than
      // stalling the queue until `kSecondsToWaitForWebContentsLoad`.
      if (is_navigation_for_this_task && !navigation_handle->IsSameDocument() &&
          !has_committed_navigation_) {
        LOG(ERROR) << "Error loading " << url_
                   << "  navigation failed to commit.";
        PostResultTask(WebAppUrlLoader::Result::kFailedUnknownReason);
      }
      return;
    }

    if (navigation_handle->IsSameDocument()) {
      return;
    }

    if (!EqualsWithComparison(navigation_handle->GetURL(), url_,
                              url_comparison_)) {
      // Ignore mismatches involving `about:blank`: `PrepareForLoad` loads
      // `about:blank` as a barrier to flush leftover navigations from the
      // prior document, and a late or synchronous `about:blank` commit must
      // not abort the subsequent target URL load. When
      // `ChromeContentBrowserClient` is active,
      // `CreateAndAddChromeThrottlesForCommitWithoutUrlLoader()` together with
      // the handle data attached in `WebAppUrlLoaderTask::DidStartNavigation()`
      // already cancels unrequested renderer-initiated `about:blank`
      // navigations in `WillCommitWithoutUrlLoader()` even on untagged
      // `WebContents`; the later `GetLastCommittedURL()` check in
      // `DidFinishLoad` remains as defense-in-depth for embedders or tests
      // without that throttle. Any other mismatched cross-document commit is
      // treated as an unexpected redirect.
      if (!url_.IsAboutBlank() && !navigation_handle->GetURL().IsAboutBlank()) {
        LOG(ERROR) << "Error loading " << url_
                   << "  page redirected to unexpected destination.";
        PostResultTask(WebAppUrlLoader::Result::kRedirectedUrlLoaded);
      }
      return;
    }

    if (is_navigation_for_this_task) {
      has_committed_navigation_ = true;
      if (is_about_blank_reset_ && !navigation_handle->IsRendererInitiated() &&
          !navigation_handle->IsErrorPage()) {
        content::RenderFrameHost* rfh = navigation_handle->GetRenderFrameHost();
        if (rfh && rfh == web_contents()->GetPrimaryMainFrame() &&
            IsOpaqueAboutBlank(rfh)) {
          content::Page& page = rfh->GetPage();
          committed_prepare_page_ = page.GetWeakPtr();
          WebAppUrlLoaderPreparedPage::CreateForPage(page);
        }
      }
    }
  }
  // DidFinishLoad doesn't always get called after the page has fully loaded.
  // TODO(ortuno): Use DidStopLoading instead.
  void DidFinishLoad(content::RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override {
    if (WebContentsShuttingDown(web_contents())) {
      PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
      return;
    }

    if (IsSubframeLoad(render_frame_host)) {
      return;
    }

    if (!has_committed_navigation_) {
      return;
    }

    // Flush all DidFinishLoad events until about:blank loaded.
    if ((url_.IsAboutBlank() && !validated_url.IsAboutBlank()) ||
        (!url_.IsAboutBlank() && validated_url.IsAboutBlank())) {
      return;
    }

    if (validated_url == content::kUnreachableWebDataURL ||
        render_frame_host->IsErrorDocument()) {
      // Navigation ends up in an error page. For example, network errors and
      // policy blocked URLs.
      PostResultTask(WebAppUrlLoader::Result::kFailedErrorPageLoaded);
      return;
    }

    const network::mojom::URLResponseHead* response_head =
        render_frame_host->GetLastResponseHead();
    if (response_head && response_head->headers &&
        response_head->headers->response_code() != net::HTTP_OK) {
      // Navigation loads content but is not successful. For example, HTTP-500
      // class of errors.
      PostResultTask(WebAppUrlLoader::Result::kFailedErrorPageLoaded);
      return;
    }

    const GURL& last_committed_url = render_frame_host->GetLastCommittedURL();
    if (!last_committed_url.is_valid() ||
        !EqualsWithComparison(last_committed_url, url_, url_comparison_)) {
      LOG(ERROR) << "Error loading " << url_ << "  page redirected to "
                 << last_committed_url;
      PostResultTask(WebAppUrlLoader::Result::kRedirectedUrlLoaded);
      return;
    }

    if (validated_url != last_committed_url) {
      return;
    }

    PostResultTask(WebAppUrlLoader::Result::kUrlLoaded);
  }

  bool IsSubframeLoad(content::RenderFrameHost* render_frame_host) const {
    return !render_frame_host->IsInPrimaryMainFrame();
  }

  void DidFailLoad(content::RenderFrameHost* render_frame_host,
                   const GURL& validated_url,
                   int error_code) override {
    if (WebContentsShuttingDown(web_contents())) {
      PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
      return;
    }

    if (IsSubframeLoad(render_frame_host)) {
      return;
    }

    if (!has_committed_navigation_) {
      return;
    }

    // Flush all DidFailLoad events until about:blank loaded.
    if (url_.IsAboutBlank()) {
      return;
    }

    LOG(ERROR) << "Error loading " << url_ << "  page failed to load.";
    PostResultTask(WebAppUrlLoader::Result::kFailedUnknownReason);
  }

  void WebContentsDestroyed() override {
    PostResultTask(WebAppUrlLoader::Result::kFailedWebContentsDestroyed);
  }

 private:
  // Handles a pre-start rejection from `LoadURLWithParamsForResult()`.
  // Returns true if `LoadUrl()` should return without starting `timer_`.
  bool HandleNavigationNotStarted(
      content::WebContents* web_contents,
      content::NavigationNotStartedReason reason,
      base::WeakPtr<WebAppUrlLoaderTask> weak_this) {
    // Fail fast unless `kCancelledDuringStart` followed a synchronous commit,
    // in which case keep waiting for `DidFinishLoad()`.
    if (reason == content::NavigationNotStartedReason::kCancelledDuringStart &&
        has_committed_navigation_) {
      return false;
    }

    if (reason ==
        content::NavigationNotStartedReason::kRendererDebugUrlHandled) {
      // A `javascript:` URL mutates the active page without committing a new
      // `content::Page`, and a non-`javascript:` debug URL leaves a pending
      // `NavigationEntry` in place (`NavigateWithoutEntry()`).
      WebAppUrlLoaderPreparedPage::ClearForPage(web_contents->GetPrimaryPage());
      web_contents->GetController().DiscardNonCommittedEntries();
      if (!weak_this || !callback_) {
        return true;
      }
    }

    PostResultTask(ResultForNavigationNotStarted(reason));
    return true;
  }

  void OnLoadUrlTimeout() {
    base::WeakPtr<content::WebContents> weak_contents =
        web_contents()->GetWeakPtr();
    LOG(ERROR) << "Error loading " << url_ << " page took too long to load.";
    PostResultTask(WebAppUrlLoader::Result::kFailedPageTookTooLong);
    if (weak_contents) {
      weak_contents->Stop();
    }
  }

  static WebAppUrlLoader::Result FinalizePostedResult(
      base::WeakPtr<content::WebContents> web_contents,
      bool is_about_blank_reset,
      base::WeakPtr<content::Page> committed_prepare_page,
      WebAppUrlLoader::Result result) {
    if (!is_about_blank_reset) {
      return result;
    }
    WebAppUrlLoader::Result final_result = result;
    if (final_result == WebAppUrlLoader::Result::kUrlLoaded) {
      // Not redundant with earlier `WebAppUrlLoaderTask` checks:
      // `PostResultTask()` calls `Observe(nullptr)` before posting, so teardown
      // or `BrowserContext::ShutdownStarted()` during the queued `PostTask` hop
      // leaves `result == kUrlLoaded` and must be caught before calling
      // `GetPrimaryPage()`.
      if (WebContentsShuttingDown(web_contents.get())) {
        final_result = WebAppUrlLoader::Result::kFailedWebContentsDestroyed;
      } else if (!committed_prepare_page ||
                 committed_prepare_page.get() !=
                     &web_contents->GetPrimaryPage() ||
                 !IsOpaqueAboutBlank(web_contents->GetPrimaryMainFrame()) ||
                 web_contents->GetController().GetPendingEntry() != nullptr) {
        final_result = WebAppUrlLoader::Result::kRedirectedUrlLoaded;
      }
    }
    if (final_result != WebAppUrlLoader::Result::kUrlLoaded && web_contents &&
        !web_contents->IsBeingDestroyed() && committed_prepare_page) {
      WebAppUrlLoaderPreparedPage::ClearForPage(*committed_prepare_page);
    }
    return final_result;
  }

  void PostResultTask(WebAppUrlLoader::Result result) {
    timer_.Stop();
    base::WeakPtr<content::WebContents> weak_web_contents =
        web_contents() ? web_contents()->GetWeakPtr() : nullptr;
    Observe(nullptr);
    // Post a task to avoid reentrancy issues e.g. adding a WebContentsObserver
    // while a previous observer call is being executed.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&WebAppUrlLoaderTask::FinalizePostedResult,
                       std::move(weak_web_contents), is_about_blank_reset_,
                       std::move(committed_prepare_page_), result)
            .Then(std::move(callback_)));
  }

  GURL url_;
  UrlComparison url_comparison_;
  bool is_about_blank_reset_ = false;
  bool in_load_url_with_params_ = false;
  std::optional<int64_t> navigation_id_;
  bool has_committed_navigation_ = false;
  base::WeakPtr<content::Page> committed_prepare_page_;
  WebAppUrlLoader::ResultCallback callback_;

  base::OneShotTimer timer_;

  base::WeakPtrFactory<WebAppUrlLoaderTask> weak_ptr_factory_{this};
};

namespace {

bool WebAppUrlLoaderNavigationHandleData::HasActiveLoaderTask() const {
  return loader_task_ && loader_task_->IsActive();
}

}  // namespace

std::ostream& operator<<(std::ostream& os, WebAppUrlLoaderResult result) {
  switch (result) {
    case WebAppUrlLoaderResult::kUrlLoaded:
      return os << "kUrlLoaded";
    case WebAppUrlLoaderResult::kRedirectedUrlLoaded:
      return os << "kRedirectedUrlLoaded";
    case WebAppUrlLoaderResult::kFailedUnknownReason:
      return os << "kFailedUnknownReason";
    case WebAppUrlLoaderResult::kFailedPageTookTooLong:
      return os << "kFailedPageTookTooLong";
    case WebAppUrlLoaderResult::kFailedWebContentsDestroyed:
      return os << "kFailedWebContentsDestroyed";
    case WebAppUrlLoaderResult::kFailedErrorPageLoaded:
      return os << "kFailedErrorPageLoaded";
  }
}

struct WebAppUrlLoader::ActiveOperation {
  ActiveOperation(uint64_t id, base::WeakPtr<content::WebContents> web_contents)
      : id(id), web_contents(std::move(web_contents)) {}
  ActiveOperation(ActiveOperation&&) noexcept = default;
  ActiveOperation& operator=(ActiveOperation&&) noexcept = default;
  ~ActiveOperation() = default;

  uint64_t id;
  base::WeakPtr<content::WebContents> web_contents;
  std::unique_ptr<WebAppUrlLoaderTask> task;
};

WebAppUrlLoader::WebAppUrlLoader() = default;

WebAppUrlLoader::~WebAppUrlLoader() {
  weak_factory_.InvalidateWeakPtrs();
  // Move out before destroying so any callback destructor re-entering or
  // inspecting `active_operations_` observes an empty vector.
  auto operations = std::move(active_operations_);
}

// static
void WebAppUrlLoader::MaybeCreateAndAddNavigationThrottle(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if ((!handle.IsInPrimaryMainFrame() && !handle.IsInPrerenderedMainFrame()) ||
      handle.IsSameDocument()) {
    return;
  }
  if (!HasPersistentNavigationPolicy(handle.GetWebContents()) &&
      !WebAppUrlLoaderNavigationHandleData::GetForNavigationHandle(handle)) {
    return;
  }
  registry.AddThrottle(
      std::make_unique<WebAppUrlLoaderNavigationThrottle>(registry));
}

// static
std::unique_ptr<content::WebContents>
WebAppUrlLoader::CreateBackgroundWebContents(
    content::BrowserContext* browser_context) {
  CHECK(browser_context);
  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(browser_context));
  EnablePersistentNavigationPolicy(web_contents.get());
  WebAppUrlLoaderFreshInitialPage::CreateForPage(
      web_contents->GetPrimaryPage());
  return web_contents;
}

// static
void WebAppUrlLoader::EnablePersistentNavigationPolicy(
    content::WebContents* web_contents) {
  CHECK(web_contents);
  CHECK(!web_contents->GetDelegate());
  WebAppUrlLoaderNavigationPolicy::CreateForWebContents(web_contents);
}

// static
bool WebAppUrlLoader::HasPersistentNavigationPolicy(
    content::WebContents* web_contents) {
  if (!web_contents ||
      !WebAppUrlLoaderNavigationPolicy::FromWebContents(web_contents)) {
    return false;
  }
  CHECK(!web_contents->GetDelegate());
  return base::FeatureList::IsEnabled(
      features::kWebAppSharedWebContentsNavigationThrottle);
}

void WebAppUrlLoader::LoadUrl(
    content::NavigationController::LoadURLParams load_url_params,
    content::WebContents* web_contents,
    UrlComparison url_comparison,
    ResultCallback callback) {
  CHECK(web_contents);
  PrepareForLoad(
      web_contents,
      base::BindOnce(&WebAppUrlLoader::OnLoadUrlPrepared,
                     weak_factory_.GetWeakPtr(), std::move(load_url_params),
                     web_contents->GetWeakPtr(), url_comparison,
                     std::move(callback)));
}

void WebAppUrlLoader::LoadUrl(const GURL& url,
                              content::WebContents* web_contents,
                              UrlComparison url_comparison,
                              ResultCallback callback) {
  content::NavigationController::LoadURLParams load_params(url);
  load_params.transition_type = ui::PAGE_TRANSITION_GENERATED;
  LoadUrl(std::move(load_params), web_contents, url_comparison,
          std::move(callback));
}

void WebAppUrlLoader::PrepareForLoad(content::WebContents* web_contents,
                                     ResultCallback complete) {
  CHECK(web_contents);
  base::WeakPtr<WebAppUrlLoader> weak_this = weak_factory_.GetWeakPtr();
  base::WeakPtr<content::WebContents> weak_web_contents =
      web_contents->GetWeakPtr();
  CancelOperationsForWebContents(weak_web_contents);
  if (!weak_this) {
    return;
  }

  if (WebContentsShuttingDown(weak_web_contents.get())) {
    PostOperationResult(
        weak_web_contents,
        BindOnUrlLoaded("Webapp.WebAppUrlLoaderPrepareForLoadResult",
                        std::move(complete)),
        Result::kFailedWebContentsDestroyed);
    return;
  }

  if (IsCleanPreparedAboutBlank(weak_web_contents.get())) {
    const uint64_t op_id = RegisterOperation(weak_web_contents);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&WebAppUrlLoader::RunPrepareForLoadNoOp,
                       weak_factory_.GetWeakPtr(), op_id, weak_web_contents,
                       weak_web_contents->GetPrimaryPage().GetWeakPtr(),
                       std::move(complete)));
    return;
  }

  WebAppUrlLoaderPreparedPage::ClearForPage(
      weak_web_contents->GetPrimaryPage());
  content::NavigationController::LoadURLParams load_params{
      GURL(url::kAboutBlankURL)};
  load_params.transition_type = ui::PAGE_TRANSITION_GENERATED;
  // Use a new `BrowsingInstance` unless this is an untouched fresh background
  // page from `CreateBackgroundWebContents()`, avoiding a speculative
  // `RenderFrameHost` that an external `ClosePage()` could discard.
  load_params.force_new_browsing_instance =
      !ConsumeFreshInitialPage(weak_web_contents.get());
  LoadUrlInternal(std::move(load_params), weak_web_contents,
                  UrlComparison::kExact, /*is_about_blank_reset=*/true,
                  BindOnUrlLoaded("Webapp.WebAppUrlLoaderPrepareForLoadResult",
                                  std::move(complete)));
}

void WebAppUrlLoader::RunPrepareForLoadNoOp(
    uint64_t op_id,
    base::WeakPtr<content::WebContents> web_contents,
    base::WeakPtr<content::Page> expected_page,
    ResultCallback complete) {
  auto it = FindOperation(op_id);
  if (it == active_operations_.end()) {
    return;
  }
  active_operations_.erase(it);

  // Re-run `PrepareForLoad()` checks after the `PostTask` hop to ensure the
  // `WebContents` did not navigate or begin shutting down while queued.
  // `Webapp.WebAppUrlLoaderPrepareForLoadResult` is intentionally not recorded
  // on the no-op path (including post-hop failures).
  if (WebContentsShuttingDown(web_contents.get())) {
    std::move(complete).Run(Result::kFailedWebContentsDestroyed);
    return;
  }
  if (!expected_page ||
      &web_contents->GetPrimaryPage() != expected_page.get() ||
      !IsCleanPreparedAboutBlank(web_contents.get())) {
    std::move(complete).Run(Result::kRedirectedUrlLoaded);
    return;
  }
  std::move(complete).Run(Result::kUrlLoaded);
}

void WebAppUrlLoader::OnLoadUrlPrepared(
    content::NavigationController::LoadURLParams load_url_params,
    base::WeakPtr<content::WebContents> web_contents,
    UrlComparison url_comparison,
    ResultCallback callback,
    Result prepare_result) {
  if (prepare_result != Result::kUrlLoaded) {
    OnUrlLoaded("Webapp.WebAppUrlLoaderResult", std::move(callback),
                prepare_result);
    return;
  }
  LoadUrlInternal(
      std::move(load_url_params), std::move(web_contents), url_comparison,
      /*is_about_blank_reset=*/false,
      BindOnUrlLoaded("Webapp.WebAppUrlLoaderResult", std::move(callback)));
}

std::vector<WebAppUrlLoader::ActiveOperation>::iterator
WebAppUrlLoader::FindOperation(uint64_t op_id) {
  return std::ranges::find_if(
      active_operations_,
      [op_id](const ActiveOperation& op) { return op.id == op_id; });
}

uint64_t WebAppUrlLoader::RegisterOperation(
    base::WeakPtr<content::WebContents> web_contents) {
  const uint64_t op_id = next_operation_id_++;
  active_operations_.emplace_back(op_id, std::move(web_contents));
  return op_id;
}

void WebAppUrlLoader::PostOperationResult(
    base::WeakPtr<content::WebContents> web_contents,
    ResultCallback callback,
    Result result) {
  const uint64_t op_id = RegisterOperation(std::move(web_contents));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&WebAppUrlLoader::CompleteOperation,
                                weak_factory_.GetWeakPtr(), op_id,
                                std::move(callback), result));
}

void WebAppUrlLoader::CancelOperationsForWebContents(
    base::WeakPtr<content::WebContents> web_contents) {
  // `web_contents` must be non-null so comparing `op.web_contents.get() ==
  // web_contents.get()` never matches operations whose target `WebContents`
  // was already destroyed (whose `WeakPtr` evaluates to `nullptr`).
  CHECK(web_contents);
  base::WeakPtr<WebAppUrlLoader> weak_this = weak_factory_.GetWeakPtr();
  // Loop because destroying a canceled operation's callback can re-entrantly
  // start another operation on `web_contents` before this call returns.
  while (weak_this && web_contents) {
    if (std::ranges::none_of(
            active_operations_, [&web_contents](const ActiveOperation& op) {
              return op.web_contents.get() == web_contents.get();
            })) {
      break;
    }
    std::vector<ActiveOperation> canceled;
    std::vector<ActiveOperation> remaining;
    remaining.reserve(active_operations_.size());
    for (auto& op : active_operations_) {
      if (op.web_contents.get() == web_contents.get()) {
        canceled.push_back(std::move(op));
      } else {
        remaining.push_back(std::move(op));
      }
    }
    // Assign before `canceled` is destroyed at scope exit so a re-entrant
    // callback destructor cannot observe moved-from slots.
    active_operations_ = std::move(remaining);
  }
}

void WebAppUrlLoader::LoadUrlInternal(
    content::NavigationController::LoadURLParams load_url_params,
    base::WeakPtr<content::WebContents> web_contents,
    UrlComparison url_comparison,
    bool is_about_blank_reset,
    ResultCallback callback) {
  CHECK(!web_contents ||
        std::ranges::none_of(
            active_operations_, [&web_contents](const ActiveOperation& op) {
              return op.web_contents.get() == web_contents.get();
            }));
  if (WebContentsShuttingDown(web_contents.get())) {
    PostOperationResult(std::move(web_contents), std::move(callback),
                        Result::kFailedWebContentsDestroyed);
    return;
  }
  if (!is_about_blank_reset &&
      (load_url_params.url.is_empty() ||
       load_url_params.url.SchemeIsFileSystem() ||
       load_url_params.url.SchemeIsBlob() ||
       load_url_params.url.SchemeIsFile() ||
       load_url_params.url.SchemeIs(url::kDataScheme) ||
       load_url_params.url.SchemeIs(content::kViewSourceScheme))) {
    PostOperationResult(std::move(web_contents), std::move(callback),
                        Result::kFailedUnknownReason);
    return;
  }
  CHECK(!load_url_params.is_renderer_initiated ||
        load_url_params.initiator_origin.has_value());
  const uint64_t op_id = RegisterOperation(web_contents);
  active_operations_.back().task = std::make_unique<WebAppUrlLoaderTask>();
  active_operations_.back().task->LoadUrl(
      std::move(load_url_params), web_contents.get(), url_comparison,
      is_about_blank_reset,
      base::BindOnce(&WebAppUrlLoader::CompleteOperation,
                     weak_factory_.GetWeakPtr(), op_id, std::move(callback)));
}

void WebAppUrlLoader::CompleteOperation(uint64_t op_id,
                                        ResultCallback callback,
                                        Result result) {
  auto it = FindOperation(op_id);
  if (it == active_operations_.end()) {
    DVLOG(1) << "Dropping result for canceled WebAppUrlLoader operation.";
    return;
  }
  ActiveOperation op = std::move(*it);
  active_operations_.erase(it);
  op.task.reset();
  std::move(callback).Run(result);
}

WebAppUrlLoader::ResultCallback WebAppUrlLoader::BindOnUrlLoaded(
    std::string_view metrics_name,
    ResultCallback callback) {
  return base::BindOnce(&WebAppUrlLoader::OnUrlLoaded,
                        weak_factory_.GetWeakPtr(), metrics_name,
                        std::move(callback));
}

void WebAppUrlLoader::OnUrlLoaded(std::string_view metrics_name,
                                  ResultCallback callback,
                                  WebAppUrlLoaderResult result) {
  base::UmaHistogramEnumeration(metrics_name, result);
  std::move(callback).Run(result);
}

}  // namespace webapps
