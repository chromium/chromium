// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/web_distiller_viewer_source.h"

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/back_forward_cache/back_forward_cache_disable.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/experiments.h"
#include "components/web_distiller/core/task_tracker.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/viewer.h"
#include "components/web_distiller/core/web_distiller_request_view_base.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/url_util.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/rect.h"
#include "url/origin.h"

namespace web_distiller {

namespace {

// Whether `url` is one of the non-page resources served by StartDataRequest().
bool IsViewerSubresource(const GURL& url) {
  const std::string path = content::URLDataSource::URLToRequestPath(url);
  return path == kViewerCssPath || path == kViewerLoadingImagePath ||
         path.starts_with(kViewerSaveFontScalingPath);
}

}  // namespace

// Handles receiving data asynchronously for a specific entry, and passing
// it along to the viewer document it was created for. Lifetime matches that of
// the committed viewer document in the primary main frame.
class WebDistillerViewerSource::RequestViewerHandle
    : public WebDistillerRequestViewBase {
 public:
  RequestViewerHandle(content::RenderFrameHost* render_frame_host,
                      DistilledPagePrefs* distilled_page_prefs);
  ~RequestViewerHandle() override;

  void DOMContentLoaded(content::RenderFrameHost* render_frame_host);

 private:
  // Returns the frame hosting the viewer document, or nullptr once that
  // document is no longer the active one.
  content::RenderFrameHost* GetViewerFrame() const;

  // Sends JavaScript to the attached Viewer, buffering data if the viewer isn't
  // ready.
  void SendJavaScript(const std::string& buffer) override;

  // The committed viewer document. JavaScript is only ever sent to it, never
  // to whatever else the primary main frame may be showing.
  const content::WeakDocumentPtr viewer_document_;

  // Whether the page is sufficiently initialized to handle updates from the
  // distiller.
  bool waiting_for_page_ready_;

  // Temporary store of pending JavaScript if the page isn't ready to receive
  // data from distillation.
  std::deque<std::string> buffers_;
};

WebDistillerViewerSource::RequestViewerHandle::RequestViewerHandle(
    content::RenderFrameHost* render_frame_host,
    DistilledPagePrefs* distilled_page_prefs)
    : WebDistillerRequestViewBase(distilled_page_prefs),
      viewer_document_(render_frame_host->GetWeakDocumentPtr()),
      waiting_for_page_ready_(true) {
  // The handle is destroyed when the document is navigated away from and the
  // document can't be restored later, so prevent the page from being stored in
  // back-forward cache.
  content::BackForwardCache::DisableForRenderFrameHost(
      render_frame_host,
      back_forward_cache::DisabledReason(
          back_forward_cache::DisabledReasonId::kDomDistillerViewerSource));
  distilled_page_prefs_->AddObserver(this);
}

WebDistillerViewerSource::RequestViewerHandle::~RequestViewerHandle() {
  distilled_page_prefs_->RemoveObserver(this);
}

content::RenderFrameHost*
WebDistillerViewerSource::RequestViewerHandle::GetViewerFrame() const {
  content::RenderFrameHost* render_frame_host =
      viewer_document_.AsRenderFrameHostIfValid();
  return render_frame_host && render_frame_host->IsActive() ? render_frame_host
                                                            : nullptr;
}

void WebDistillerViewerSource::RequestViewerHandle::SendJavaScript(
    const std::string& buffer) {
  if (waiting_for_page_ready_) {
    buffers_.push_back(buffer);
  } else {
    DCHECK(buffers_.empty());
    if (content::RenderFrameHost* viewer_frame = GetViewerFrame()) {
      RunIsolatedJavaScript(viewer_frame, buffer);
    }
  }
}

void WebDistillerViewerSource::RequestViewerHandle::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  // DOMContentLoaded() is late enough to execute JavaScript, and is early
  // enough so that it's more likely that the title and content can be picked up
  // by TalkBack instead of the placeholder. If distillation is finished by
  // DOMContentLoaded(), onload() event would also be delayed, so that the
  // accessibility focus is more likely to be on the web content. Otherwise, the
  // focus is usually on the close button of the CustomTab (CCT), or nowhere. If
  // distillation finishes later than DOMContentLoaded(), or if for some
  // reason the accessibility focus is on the close button of the CCT, the title
  // could go unannounced.
  // See http://crbug.com/811417.
  if (render_frame_host != GetViewerFrame()) {
    return;
  }

#if BUILDFLAG(IS_ANDROID)
  // Reading mode should not be affected by the default zoom level. There is a
  // JS font scaling applied based on distilled_page_prefs, so we want to set
  // temporary zoom level of 0 so that the zoom settings do not stack on top of
  // one another.
  content::HostZoomMap* host_zoom_map = content::HostZoomMap::GetForWebContents(
      content::WebContents::FromRenderFrameHost(render_frame_host));
  host_zoom_map->SetTemporaryZoomLevel(render_frame_host->GetGlobalId(),
                                       /*level=*/0.0);
#endif  // BUILDFLAG(IS_ANDROID)

  // Execute the scripts in buffer_ one-by-one, starting from the front of the
  // list.
  while (!buffers_.empty()) {
    RunIsolatedJavaScript(render_frame_host, buffers_.front());
    buffers_.pop_front();
  }
  // No SendJavaScript() calls allowed before |buffer_| is run and cleared.
  waiting_for_page_ready_ = false;
}

// Creates the RequestViewerHandle once a viewer navigation has committed in
// the primary main frame. StartDataRequest() runs before commit, when the
// navigation can still be abandoned and the frame can keep showing another
// document, so the view request must not be created there.
class WebDistillerViewerSource::ViewerWebContentsObserver
    : public content::WebContentsObserver,
      public content::WebContentsUserData<ViewerWebContentsObserver> {
 public:
  ~ViewerWebContentsObserver() override = default;

  // content::WebContentsObserver implementation:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void DOMContentLoaded(content::RenderFrameHost* render_frame_host) override;

 private:
  friend class content::WebContentsUserData<ViewerWebContentsObserver>;

  ViewerWebContentsObserver(
      content::WebContents* web_contents,
      WebDistillerServiceInterface* web_distiller_service);

  const raw_ptr<WebDistillerServiceInterface> web_distiller_service_;

  // The view request for the viewer document currently committed in the
  // primary main frame, if any.
  std::unique_ptr<RequestViewerHandle> request_viewer_handle_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(
    WebDistillerViewerSource::ViewerWebContentsObserver);

WebDistillerViewerSource::ViewerWebContentsObserver::ViewerWebContentsObserver(
    content::WebContents* web_contents,
    WebDistillerServiceInterface* web_distiller_service)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<ViewerWebContentsObserver>(*web_contents),
      web_distiller_service_(web_distiller_service) {}

void WebDistillerViewerSource::ViewerWebContentsObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  content::RenderFrameHost* render_frame_host =
      navigation_handle->GetRenderFrameHost();
  const GURL& url = render_frame_host->GetLastCommittedURL();
  content::NavigationEntry* entry = navigation_handle->GetNavigationEntry();
  if (navigation_handle->IsErrorPage() ||
      (entry && entry->IsViewSourceMode()) ||
      !url.SchemeIs(kWebDistillerScheme) || IsViewerSubresource(url)) {
    // Something other than a viewer page committed. Dropping the handle
    // ensures distillation is cancelled, and any pending data is released.
    request_viewer_handle_.reset();
    return;
  }

  auto request_viewer_handle = std::make_unique<RequestViewerHandle>(
      render_frame_host, web_distiller_service_->GetDistilledPagePrefs());
  // Only distill when the browser or this viewer origin asked for the page.
  // The stored initiator is checked first because it survives a browser reload
  // of an entry that another origin created.
  const std::optional<url::Origin>& initiator_origin =
      navigation_handle->GetInitiatorOrigin();
  const bool is_allowed_initiator =
      initiator_origin.has_value()
          ? initiator_origin->IsSameOriginWith(
                render_frame_host->GetLastCommittedOrigin())
          : (!navigation_handle->IsRendererInitiated() ||
             navigation_handle->IsHistory());
  // Only the root path is a valid viewer page; anything else is an error page.
  const GURL request_url =
      is_allowed_initiator && url.GetPath() == "/" ? url : GURL();
  std::unique_ptr<ViewerHandle> viewer_handle = viewer::CreateViewRequest(
      web_distiller_service_, request_url, request_viewer_handle.get(),
      web_contents()->GetContainerBounds().size());
  if (viewer_handle) {
    // The service returned a |ViewerHandle| and guarantees it will call
    // the |RequestViewerHandle|, so passing ownership to it, to ensure the
    // request is not cancelled.
    request_viewer_handle->TakeViewerHandle(std::move(viewer_handle));
  } else {
    request_viewer_handle->FlagAsErrorPage();
  }
  request_viewer_handle_ = std::move(request_viewer_handle);
}

void WebDistillerViewerSource::ViewerWebContentsObserver::
    PrimaryMainFrameRenderProcessGone(base::TerminationStatus status) {
  request_viewer_handle_.reset();
}

void WebDistillerViewerSource::ViewerWebContentsObserver::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  if (request_viewer_handle_) {
    request_viewer_handle_->DOMContentLoaded(render_frame_host);
  }
}

WebDistillerViewerSource::WebDistillerViewerSource(
    WebDistillerServiceInterface* web_distiller_service)
    : scheme_(kWebDistillerScheme),
      web_distiller_service_(web_distiller_service) {}

WebDistillerViewerSource::~WebDistillerViewerSource() = default;

std::string WebDistillerViewerSource::GetSource() {
  return scheme_ + "://";
}

void WebDistillerViewerSource::StartDataRequest(
    const GURL& url,
    const content::WebContents::Getter& wc_getter,
    content::URLDataSource::GotDataCallback callback) {
  // TODO(crbug.com/40050262): simplify path matching.
  const std::string path = URLDataSource::URLToRequestPath(url);
  content::WebContents* web_contents = wc_getter.Run();
  if (!web_contents) {
    return;
  }
#if !BUILDFLAG(IS_ANDROID)
  // Don't allow loading of mixed content on Reader Mode pages.
  blink::web_pref::WebPreferences prefs =
      web_contents->GetOrCreateWebPreferences();
  prefs.strict_mixed_content_checking = true;
  web_contents->SetWebPreferences(prefs);
#endif  // !BUILDFLAG(IS_ANDROID)
  if (kViewerCssPath == path) {
    std::string css = viewer::GetCss();
    std::move(callback).Run(
        base::MakeRefCounted<base::RefCountedString>(std::move(css)));
    return;
  }
  if (kViewerLoadingImagePath == path) {
    std::string image = viewer::GetLoadingImage();
    std::move(callback).Run(
        base::MakeRefCounted<base::RefCountedString>(std::move(image)));
    return;
  }
  auto remainder = base::RemovePrefix(path, kViewerSaveFontScalingPath);
  if (remainder) {
    double scale = 1.0;
    if (base::StringToDouble(*remainder, &scale) && IsValidFontScale(scale)) {
      web_distiller_service_->GetDistilledPagePrefs()->SetUserPrefFontScaling(
          scale);
    }
    std::move(callback).Run(nullptr);
    return;
  }

  // The view request is created by ViewerWebContentsObserver once this
  // navigation commits; only the page template is served here.
  ViewerWebContentsObserver::CreateForWebContents(web_contents,
                                                  web_distiller_service_.get());

  // Pass an empty nonce value as the CSP is only inlined on the iOS build.
  std::string unsafe_page_html = viewer::GetArticleTemplateHtml(
      web_distiller_service_->GetDistilledPagePrefs()->GetTheme(),
      web_distiller_service_->GetDistilledPagePrefs()->GetFontFamily(),
      std::string());

  // Place template on the page.
  std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(
      std::move(unsafe_page_html)));
}

std::string WebDistillerViewerSource::GetMimeType(const GURL& url) {
  const std::string_view path = url.path().substr(1);
  if (kViewerCssPath == path) {
    return "text/css";
  }
  if (kViewerLoadingImagePath == path) {
    return "image/svg+xml";
  }
  return "text/html";
}

bool WebDistillerViewerSource::ShouldServiceRequest(
    const GURL& url,
    content::BrowserContext* browser_context,
    int render_process_id) {
  return url.SchemeIs(scheme_);
}

std::string WebDistillerViewerSource::GetContentSecurityPolicy(
    network::mojom::CSPDirectiveName directive) {
  switch (directive) {
    case network::mojom::CSPDirectiveName::DefaultSrc:
      return "default-src 'none';";
    // Article images and media come from arbitrary origins, so these stay
    // open. See crbug.com/562228017.
    case network::mojom::CSPDirectiveName::ImgSrc:
      return "img-src 'self' data: http: https:;";
    case network::mojom::CSPDirectiveName::MediaSrc:
      return "media-src http: https:;";
    case network::mojom::CSPDirectiveName::FontSrc:
      return "font-src https://fonts.gstatic.com;";
    case network::mojom::CSPDirectiveName::FormAction:
      return "form-action 'none';";
    case network::mojom::CSPDirectiveName::BaseURI:
      return "base-uri 'none';";
    case network::mojom::CSPDirectiveName::StyleSrc:
      return "style-src 'self' https://fonts.googleapis.com;";
    // LINT.IfChange(AllowedIframeHosts)
    case network::mojom::CSPDirectiveName::FrameSrc:
      return "frame-src https://www.youtube.com https://youtube.com "
             "https://www.youtube-nocookie.com;";
    // LINT.ThenChange(//components/web_distiller/core/javascript/content_processing.js:AllowedIframeHosts)
    case network::mojom::CSPDirectiveName::FencedFrameSrc:
      return "fenced-frame-src 'none';";
    case network::mojom::CSPDirectiveName::RequireTrustedTypesFor:
    case network::mojom::CSPDirectiveName::TrustedTypes:
      // This removes require-trusted-types-for and trusted-types directives
      // from the CSP header.
      return std::string();
    default:
      return content::URLDataSource::GetContentSecurityPolicy(directive);
  }
}

}  // namespace web_distiller
