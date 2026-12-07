// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/distiller_page_web_contents.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/core/distiller_page.h"
#include "components/web_distiller/core/extraction_utils.h"
#include "components/web_distiller/core/web_distiller_constants.h"
#include "components/web_distiller/core/web_distiller_features.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "url/gurl.h"

namespace web_distiller {

namespace {

// UserData key to identify DistillerPageWebContents.
const char kDistillerPageWebContentsUserDataTag[] =
    "DistillerPageWebContentsUserDataTag";

// Trivial SupportsUserData::Data implementation.
class DistillerPageWebContentsUserData : public base::SupportsUserData::Data {
 public:
  explicit DistillerPageWebContentsUserData() = default;
};

// Blocks redirects and renderer-initiated main-frame navigations for the web
// contents created for distillation viewing.
class RedirectBlockingNavigationThrottle : public content::NavigationThrottle {
 public:
  explicit RedirectBlockingNavigationThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~RedirectBlockingNavigationThrottle() override = default;

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override {
    if (navigation_handle()->IsInPrimaryMainFrame() &&
        navigation_handle()->IsRendererInitiated()) {
      return content::NavigationThrottle::CANCEL;
    }
    return content::NavigationThrottle::PROCEED;
  }
  ThrottleCheckResult WillRedirectRequest() override {
    return content::NavigationThrottle::CANCEL;
  }
  const char* GetNameForLogging() override {
    return "DistillerViewerSourceNavigationThrottle";
  }
};

}  // namespace

SourcePageHandleWebContents::SourcePageHandleWebContents(
    content::WebContents* web_contents,
    bool owned)
    : web_contents_(web_contents), owned_(owned) {
  if (web_contents_ && owned) {
    web_contents_->SetOwnerLocationForDebug(FROM_HERE);
  }
}

SourcePageHandleWebContents::~SourcePageHandleWebContents() {
  if (owned_) {
    delete web_contents_;
  }
}

std::unique_ptr<DistillerPage>
DistillerPageWebContentsFactory::CreateDistillerPage(
    const gfx::Size& render_view_size) const {
  DCHECK(browser_context_);
  return std::make_unique<DistillerPageWebContents>(
      browser_context_, render_view_size,
      std::unique_ptr<SourcePageHandleWebContents>());
}

std::unique_ptr<DistillerPage>
DistillerPageWebContentsFactory::CreateDistillerPageWithHandle(
    std::unique_ptr<SourcePageHandle> handle) const {
  DCHECK(browser_context_);
  std::unique_ptr<SourcePageHandleWebContents> web_contents_handle =
      base::WrapUnique(
          static_cast<SourcePageHandleWebContents*>(handle.release()));
  return std::make_unique<DistillerPageWebContents>(
      browser_context_, gfx::Size(), std::move(web_contents_handle));
}

// static
void DistillerPageWebContents::MaybeCreateAndAddNavigationThrottle(
    content::NavigationThrottleRegistry& registry) {
  auto* web_contents = registry.GetNavigationHandle().GetWebContents();
  if (web_contents->GetUserData(kDistillerPageWebContentsUserDataTag)) {
    registry.AddThrottle(
        std::make_unique<RedirectBlockingNavigationThrottle>(registry));
  }
}

DistillerPageWebContents::DistillerPageWebContents(
    content::BrowserContext* browser_context,
    const gfx::Size& render_view_size,
    std::unique_ptr<SourcePageHandleWebContents> optional_web_contents_handle)
    : state_(IDLE),
      source_page_handle_(nullptr),
      browser_context_(browser_context),
      render_view_size_(render_view_size) {
  if (optional_web_contents_handle) {
    source_page_handle_ = std::move(optional_web_contents_handle);
    if (render_view_size.IsEmpty()) {
      render_view_size_ =
          source_page_handle_->web_contents()->GetContainerBounds().size();
    }
  }
}

DistillerPageWebContents::~DistillerPageWebContents() {
  content::WebContentsObserver::Observe(nullptr);
  if (source_page_handle_ && source_page_handle_->owned() &&
      source_page_handle_->web_contents()) {
    source_page_handle_->web_contents()->SetDelegate(nullptr);
  }
}

void DistillerPageWebContents::DistillPageImpl(const GURL& url,
                                               const std::string& script) {
  DCHECK(browser_context_);
  DCHECK(state_ == IDLE);
  state_ = LOADING_PAGE;
  script_ = script;
  distill_url_ = url;
  distill_document_ = content::WeakDocumentPtr();

  // Caller-supplied handles are unowned and must match `url` or fail
  // immediately without spawning a hidden WebContents. Owned handles come from
  // a prior `CreateNewWebContents` call when reusing a handle-less
  // `DistillerPageWebContents` instance and fall through to create a new
  // WebContents for the next URL.
  if (source_page_handle_ && !source_page_handle_->owned()) {
    if (source_page_handle_->web_contents() &&
        TargetRenderFrameHost().GetLastCommittedURL() == url) {
      distill_document_ = TargetRenderFrameHost().GetWeakDocumentPtr();
      if (TargetRenderFrameHost().IsDOMContentLoaded()) {
        // Main frame has already loaded for the current WebContents, so execute
        // JavaScript immediately.
        ExecuteJavaScript();
      } else {
        // Main frame document has not loaded yet, so wait until it has before
        // executing JavaScript. It will trigger after DOMContentLoaded is
        // called for the main frame.
        content::WebContentsObserver::Observe(
            source_page_handle_->web_contents());
      }
    } else {
      state_ = PAGELOAD_FAILED;
      OnWebContentsDistillationDone(GURL(), base::TimeTicks(), base::Value());
    }
  } else {
    CreateNewWebContents(url);
  }
}

void DistillerPageWebContents::CreateNewWebContents(const GURL& url) {
  // Create new WebContents to use for distilling the content.
  content::WebContents::CreateParams create_params(browser_context_);
  create_params.initially_hidden = true;
  create_params.is_never_composited = true;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  DCHECK(web_contents);

  // Add a tag to the WebContents so that we can identify it later.
  web_contents->SetUserData(
      kDistillerPageWebContentsUserDataTag,
      std::make_unique<DistillerPageWebContentsUserData>());

  web_contents->SetDelegate(this);

  // Start observing WebContents and load the requested URL.
  content::WebContentsObserver::Observe(web_contents.get());
  content::NavigationController::LoadURLParams params(url);
  web_contents->GetController().LoadURLWithParams(params);

  // SourcePageHandleWebContents takes ownership of |web_contents|.
  source_page_handle_ = std::make_unique<SourcePageHandleWebContents>(
      web_contents.release(), true);
}

gfx::Size DistillerPageWebContents::GetSizeForNewRenderView(
    content::WebContents* web_contents) {
  gfx::Size size(render_view_size_);
  if (size.IsEmpty()) {
    size = web_contents->GetContainerBounds().size();
  }
  // If size is still empty, set it to fullscreen so that document.offsetWidth
  // in the executed web_distiller.js won't be 0.
  if (size.IsEmpty()) {
    DVLOG(1) << "Using fullscreen as default RenderView size";
    size = display::Screen::Get()->GetPrimaryDisplay().size();
  }
  return size;
}

void DistillerPageWebContents::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host == &TargetRenderFrameHost()) {
    ExecuteJavaScript();
  }
}

void DistillerPageWebContents::DidStopLoading() {
  // A client redirect started before `DOMContentLoaded` aborts Blink's HTML
  // parser (`Document::Abort()`), so `DOMContentLoaded()` never fires after
  // `RedirectBlockingNavigationThrottle` cancels the redirect. Fail
  // distillation once loading stops without `DOMContentLoaded` instead of
  // hanging.
  if (IsDistillDocumentCurrent() &&
      !TargetRenderFrameHost().IsDOMContentLoaded()) {
    content::WebContentsObserver::Observe(nullptr);
    DCHECK_EQ(LOADING_PAGE, state_);
    state_ = PAGELOAD_FAILED;
    OnWebContentsDistillationDone(GURL(), base::TimeTicks(), base::Value());
  }
}

void DistillerPageWebContents::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // If the navigation was not for the main frame, we should not fail the
  // distillation. This is because non-essential subframes (e.g. analytics,
  // social widgets) can fail to load or be cancelled without affecting the main
  // content. Same-document navigations (e.g. history.replaceState or fragment
  // updates) also should not abort distillation.
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  // Ignore uncommitted navigations (e.g. a client redirect cancelled by
  // `RedirectBlockingNavigationThrottle`) once `distill_document_` has
  // committed. If a pre-`DOMContentLoaded` redirect aborted parsing,
  // `DidStopLoading()` will fail distillation; if `DOMContentLoaded` already
  // fired in the renderer, `DOMContentLoaded()` will still distill the
  // original page even if `DidFinishNavigation` arrives first.
  if (!navigation_handle->HasCommitted() && IsDistillDocumentCurrent()) {
    return;
  }
  if (!navigation_handle->HasCommitted() ||
      navigation_handle->GetURL() != distill_url_) {
    content::WebContentsObserver::Observe(nullptr);
    DCHECK(state_ == LOADING_PAGE || state_ == EXECUTING_JAVASCRIPT);
    state_ = PAGELOAD_FAILED;
    OnWebContentsDistillationDone(GURL(), base::TimeTicks(), base::Value());
    return;
  }
  if (!source_page_handle_ || source_page_handle_->owned()) {
    distill_document_ =
        navigation_handle->GetRenderFrameHost()->GetWeakDocumentPtr();
  }
}

void DistillerPageWebContents::ExecuteJavaScript() {
  DCHECK_EQ(LOADING_PAGE, state_);
  content::WebContentsObserver::Observe(nullptr);
  if (!IsDistillDocumentCurrent()) {
    state_ = PAGELOAD_FAILED;
    OnWebContentsDistillationDone(GURL(), base::TimeTicks(), base::Value());
    return;
  }
  state_ = EXECUTING_JAVASCRIPT;
  // Stop any pending navigation since the intent is to distill the current
  // page.
  // Don't stop the navigation of the WebContents we don't own, to prevent any
  // negative impact to the embedder's WebContents (e.g. don't stop a PDF from
  // loading in the main renderer).
  if (source_page_handle_->owned()) {
    source_page_handle_->web_contents()->Stop();
  }
  RunIsolatedJavaScript(
      &TargetRenderFrameHost(), script_,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(
              &DistillerPageWebContents::OnWebContentsDistillationDone,
              weak_factory_.GetWeakPtr(),
              TargetRenderFrameHost().GetLastCommittedURL(),
              base::TimeTicks::Now()),
          base::Value()));
}

void DistillerPageWebContents::OnWebContentsDistillationDone(
    const GURL& page_url,
    const base::TimeTicks& javascript_start,
    base::Value value) {
  DCHECK(state_ == IDLE || state_ == LOADING_PAGE ||  // TODO(nyquist): 493795.
         state_ == PAGELOAD_FAILED || state_ == EXECUTING_JAVASCRIPT);
  state_ = IDLE;

  if (!javascript_start.is_null()) {
    base::TimeDelta javascript_time = base::TimeTicks::Now() - javascript_start;
    base::UmaHistogramTimes("DomDistiller.Time.RunDistillationJavaScript",
                            javascript_time);
  }

  if (!page_url.is_empty() && !IsDistillDocumentCurrent()) {
    value = base::Value();
  }

  OnDistillationDone(page_url, &value);
}

bool DistillerPageWebContents::IsDistillDocumentCurrent() {
  // Check `distill_document_` before calling TargetRenderFrameHost(): a live
  // document implies its WebContents is still alive, whereas an unowned
  // `web_contents()` pointer isn't cleared on destruction.
  content::RenderFrameHost* distill_rfh =
      distill_document_.AsRenderFrameHostIfValid();
  return distill_rfh && distill_rfh == &TargetRenderFrameHost();
}

content::RenderFrameHost& DistillerPageWebContents::TargetRenderFrameHost() {
  // Distiller is invoked through an explicit user gesture. We don't have code
  // path for triggering this on non-primary pages.
  // We target the currently visible primary page's main document to run the
  // distiller script, thus `GetPrimaryPage().GetMainDocument()` usage is valid
  // here.
  return source_page_handle_->web_contents()
      ->GetPrimaryPage()
      .GetMainDocument();
}

base::SupportsUserData::Data*
DistillerPageWebContents::GetUserDataForTesting() {
  return source_page_handle_->web_contents()->GetUserData(
      kDistillerPageWebContentsUserDataTag);
}

}  // namespace web_distiller
