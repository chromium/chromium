// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_util.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_is_test.h"
#include "base/files/file_path.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/glic/public/glic_conversation_util.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "net/base/filename_util.h"
#include "net/base/url_util.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "skia/ext/font_utils.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/android/jni_headers/ActorUtils_jni.h"
#include "chrome/browser/android/tab_android.h"
#include "third_party/jni_zero/jni_zero.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace actor {

namespace {

ActorNewWebContentsAction ClassifyNewWebContentsDisposition(
    ::ui::mojom::WindowOpenDisposition disposition) {
  switch (disposition) {
    case ::ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ::ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ::ui::mojom::WindowOpenDisposition::kNewPopup:
    case ::ui::mojom::WindowOpenDisposition::kNewWindow:
      return ActorNewWebContentsAction::kForceCurrentTab;
    case ::ui::mojom::WindowOpenDisposition::kOffTheRecord:
    case ::ui::mojom::WindowOpenDisposition::kNewPictureInPicture:
    case ::ui::mojom::WindowOpenDisposition::kNewSplitView:
      return ActorNewWebContentsAction::kSuppress;
    case ::ui::mojom::WindowOpenDisposition::kUnknown:
    case ::ui::mojom::WindowOpenDisposition::kCurrentTab:
    case ::ui::mojom::WindowOpenDisposition::kSingletonTab:
    case ::ui::mojom::WindowOpenDisposition::kSaveToDisk:
    case ::ui::mojom::WindowOpenDisposition::kIgnoreAction:
    case ::ui::mojom::WindowOpenDisposition::kSwitchToTab:
      return ActorNewWebContentsAction::kAllow;
  }
}

}  // namespace

content::WebContents* GetWebContentsIfSurfaceAlive(
    const ActorSurface* actor_surface) {
  if (!actor_surface) {
    return nullptr;
  }
  if (std::optional<tabs::TabHandle> tab_handle =
          actor_surface->GetTabHandle()) {
    tabs::TabInterface* tab = tab_handle->Get();
    return tab ? tab->GetContents() : nullptr;
  }
  return actor_surface->GetWebContents();
}

PrimaryMainFrameUrlChangeObserver::PrimaryMainFrameUrlChangeObserver(
    content::WebContents& web_contents)
    : content::WebContentsObserver(&web_contents),
      initial_url_without_ref_(
          web_contents.GetLastCommittedURL().GetWithoutRef()) {}

PrimaryMainFrameUrlChangeObserver::~PrimaryMainFrameUrlChangeObserver() =
    default;

bool PrimaryMainFrameUrlChangeObserver::HasUrlChanged() const {
  return url_changed_ ||
         (web_contents() &&
          web_contents()->GetLastCommittedURL().GetWithoutRef() !=
              initial_url_without_ref_);
}

void PrimaryMainFrameUrlChangeObserver::PrimaryPageChanged(
    content::Page& page) {
  url_changed_ = true;
}

void PrimaryMainFrameUrlChangeObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (url_changed_ || !navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
  if (!navigation_handle->IsSameDocument() || !web_contents() ||
      web_contents()->GetLastCommittedURL().GetWithoutRef() !=
          initial_url_without_ref_) {
    url_changed_ = true;
  }
}

glic::GlicInstance* GetGlicInstanceForTask(const ActorTask& task) {
  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedService::Get(task.GetProfile());
  if (!glic_service) {
    return nullptr;
  }

  glic::GlicInstanceCoordinator& coordinator =
      glic_service->instance_coordinator();
  if (glic::GlicInstance* instance =
          coordinator.GetInstanceForTaskId(task.id().value())) {
    return instance;
  }

  if (std::optional<std::string_view> conversation_id =
          glic::GetGeminiConversationId(task.source_info())) {
    return coordinator.GetInstanceForConversationId(
        std::string(*conversation_id));
  }
  return nullptr;
}

bool HasGlicInstanceForTask(const ActorTask& task) {
  return GetGlicInstanceForTask(task) != nullptr;
}

bool HaveActiveTaskForContents(content::WebContents* source_contents) {
  if (!source_contents) {
    return false;
  }

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(source_contents->GetBrowserContext());
  if (!actor_service) {
    return false;
  }

  return actor_service->GetActingActorTaskForWebContents(source_contents);
}

bool IsRunningBackgroundActorTask(content::WebContents& source_contents) {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(source_contents.GetBrowserContext());
  if (!actor_service) {
    return false;
  }

  const ActorTask* task =
      actor_service->GetActingActorTaskForWebContents(&source_contents);
  if (!task) {
    return false;
  }

  tabs::TabInterface* task_tab =
      tabs::TabInterface::MaybeGetFromContents(&source_contents);
  if (!task_tab) {
    return true;
  }
  if (task_tab->IsActivated()) {
    // The tab in which the task is running is active, so the task isn't in the
    // background.
    return false;
  }

  // Determine whether the active tab is showing the conversation instance of
  // the actor task. If the conversation is showing, consider the task to be in
  // the foreground.

  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedService::Get(source_contents.GetBrowserContext());
  if (!glic_service) {
    // Without Glic, there'd be no conversation to provide context to the user
    // while the tab isn't active, so consider the task backgrounded.
    return true;
  }

  const glic::GlicInstance* task_instance = GetGlicInstanceForTask(*task);
  if (!task_instance) {
    // There's no Glic instance for the task (e.g. something else is invoking
    // the actor framework). As above, there's no conversation, so consider the
    // task backgrounded.
    return true;
  }
  BrowserWindowInterface* task_window = task_tab->GetBrowserWindowInterface();
  const glic::GlicInstance* active_instance =
      glic_service->GetInstanceForActiveTab(task_window);
  if (task_instance != active_instance) {
    // The active tab has no Glic instance or an unrelated instance. The user
    // doesn't see the conversation related to the task, so consider the task
    // backgrounded.
    return true;
  }

  return !task_instance->IsShowing();
}

bool HasActorTaskPreventingNewWebContents(content::RenderFrameHost* rfh) {
  auto* wc = content::WebContents::FromRenderFrameHost(rfh);
  if (!wc) {
    return false;
  }

  auto* actor_service = ActorKeyedService::Get(wc->GetBrowserContext());
  if (!actor_service) {
    return false;
  }

  const ActorTask* task =
      actor_service->GetTaskFromActorSurface(ActorSurfaceHandle::From(wc));
  if (!task) {
    return false;
  }

  return !task->GetExecutionEngine().TabsCanOpenNewWebContents();
}

bool ShouldForceSameTabForActor(content::RenderFrameHost* rfh) {
  if (!rfh || !HasActorTaskPreventingNewWebContents(rfh)) {
    return false;
  }

  // If the initiating frame is sandboxed and restricted from top-level
  // navigation, forcing a same-tab redirection would violate the sandbox. Allow
  // the browser to open a new popup/tab instead (since kPopups is allowed).
  if (rfh->IsSandboxed(network::mojom::WebSandboxFlags::kTopNavigation)) {
    return false;
  }
  return true;
}

ActorNewWebContentsAction GetActorNewWebContentsAction(
    content::RenderFrameHost* opener,
    ::ui::mojom::WindowOpenDisposition disposition) {
  switch (ClassifyNewWebContentsDisposition(disposition)) {
    case ActorNewWebContentsAction::kAllow:
      return ActorNewWebContentsAction::kAllow;
    case ActorNewWebContentsAction::kForceCurrentTab:
      return ShouldForceSameTabForActor(opener)
                 ? ActorNewWebContentsAction::kForceCurrentTab
                 : ActorNewWebContentsAction::kAllow;
    case ActorNewWebContentsAction::kSuppress:
      return HasActorTaskPreventingNewWebContents(opener)
                 ? ActorNewWebContentsAction::kSuppress
                 : ActorNewWebContentsAction::kAllow;
  }
}

ActorNewWebContentsAction GetActorOpenURLAction(
    content::WebContents* source,
    const content::OpenURLParams& params) {
  if (!params.is_renderer_initiated) {
    return ActorNewWebContentsAction::kAllow;
  }

  const ActorNewWebContentsAction disposition_action =
      ClassifyNewWebContentsDisposition(params.disposition);
  if (disposition_action == ActorNewWebContentsAction::kAllow) {
    return ActorNewWebContentsAction::kAllow;
  }

  // Do not default to `source->GetPrimaryMainFrame()` when forcing a same-tab
  // navigation: a detached or unknown subframe must not bypass
  // `kTopNavigation` sandboxing.
  content::RenderFrameHost* initiator_rfh = nullptr;
  if (params.initiator_frame_token.has_value()) {
    initiator_rfh = content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(params.initiator_process_id,
                                            *params.initiator_frame_token));
  } else {
    initiator_rfh = content::RenderFrameHost::FromID(
        params.source_render_process_id, params.source_render_frame_id);
  }

  if (disposition_action == ActorNewWebContentsAction::kSuppress) {
    // Suppressing drops the request without performing a top-level navigation,
    // so checking the primary main frame when the initiator is detached cannot
    // violate `kTopNavigation` sandboxing.
    content::RenderFrameHost* target_rfh =
        initiator_rfh ? initiator_rfh
                      : (source ? source->GetPrimaryMainFrame() : nullptr);
    return HasActorTaskPreventingNewWebContents(target_rfh)
               ? ActorNewWebContentsAction::kSuppress
               : ActorNewWebContentsAction::kAllow;
  }

  return ShouldForceSameTabForActor(initiator_rfh)
             ? ActorNewWebContentsAction::kForceCurrentTab
             : ActorNewWebContentsAction::kAllow;
}

std::optional<std::vector<uint8_t>> GetScreenshotWithIframeBoundingBoxes(
    const std::vector<uint8_t>& screenshot_data,
    std::string_view mime_type,
    const optimization_guide::proto::ScreenshotInfo& screenshot_info) {
  if (screenshot_info.iframe_info_size() == 0) {
    return screenshot_data;
  }

  SkBitmap bitmap;
  if (mime_type == "image/png") {
    bitmap = gfx::PNGCodec::Decode(screenshot_data);
  } else {
    bitmap = gfx::JPEGCodec::Decode(screenshot_data);
  }

  if (bitmap.isNull()) {
    return std::nullopt;
  }

  SkCanvas canvas(bitmap);
  SkPaint paint;
  paint.setColor(SK_ColorRED);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(3.0f);

  for (const auto& iframe : screenshot_info.iframe_info()) {
    if (iframe.has_bounding_box()) {
      const auto& rect = iframe.bounding_box();
      canvas.drawRect(
          SkRect::MakeXYWH(rect.x(), rect.y(), rect.width(), rect.height()),
          paint);

      if (iframe.has_security_origin() &&
          !iframe.security_origin().value().empty()) {
        SkFont font = skia::DefaultFont();
        font.setSize(12.0f);
        std::string origin_str = iframe.security_origin().value();
        SkRect text_bounds;
        font.measureText(origin_str.c_str(), origin_str.size(),
                         SkTextEncoding::kUTF8, &text_bounds);

        SkRect bg_rect = SkRect::MakeXYWH(
            rect.x() + 5.0f + text_bounds.left() - 2.0f,
            rect.y() + 15.0f + text_bounds.top() - 2.0f,
            text_bounds.width() + 4.0f, text_bounds.height() + 4.0f);

        SkPaint bg_paint;
        bg_paint.setColor(SK_ColorWHITE);
        bg_paint.setStyle(SkPaint::kFill_Style);
        canvas.drawRect(bg_rect, bg_paint);

        SkPaint text_paint;
        text_paint.setColor(SK_ColorRED);
        canvas.drawString(origin_str.c_str(), rect.x() + 5.0f, rect.y() + 15.0f,
                          font, text_paint);
      }
    }
  }

  std::optional<std::vector<uint8_t>> encoded;
  if (mime_type == "image/png") {
    encoded = gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                                /*discard_transparency=*/false);
  } else {
    encoded = gfx::JPEGCodec::Encode(bitmap, /*quality=*/100);
  }

  if (!encoded) {
    return std::nullopt;
  }
  return *encoded;
}

namespace {

bool IsUrlWithOriginBlockedByEnterprisePolicy(
    const EnterprisePolicyChecker& policy_checker,
    const GURL& raw_url,
    const url::Origin& effective_origin) {
  if (effective_origin.opaque()) {
    return policy_checker.Evaluate(raw_url) ==
           EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked;
  }
  const GURL effective_url = effective_origin.GetURL();
  // `URLSchemeListPolicyHandler` / `FilterToComponents` supports hostless
  // scheme wildcards (such as `blob:*`, `filesystem:*`, `about:*`, `data:*`)
  // and `data:` prefix filters. Evaluate host/origin rules against
  // `effective_url` for virtual/inherited-origin URLs, and also check `raw_url`
  // against explicit non-wildcard filters so scheme rules apply without letting
  // a bare `*` wildcard block documents whose inherited origin is allowlisted.
  const GURL primary_url =
      (raw_url.SchemeIsBlob() || raw_url.SchemeIsFileSystem() ||
       OriginOrPrecursorIfOpaque(url::Origin::Create(raw_url)) !=
           effective_origin)
          ? effective_url
          : raw_url;
  if (policy_checker.Evaluate(primary_url) ==
      EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked) {
    return true;
  }
  return primary_url != raw_url &&
         policy_checker.IsBlockedByExplicitUrlFilter(raw_url);
}

bool IsAndroidPdfBlockedByEnterprisePolicy(
    const EnterprisePolicyChecker& policy_checker,
    const GURL& web_contents_url,
    const url::Origin& main_frame_origin,
    std::string_view canonical_filepath) {
  static constexpr char kAndroidPdfHost[] = "pdf";
  static constexpr char kAndroidPdfUrlQueryParam[] = "url";
  GURL pdf_url = web_contents_url;
  if (pdf_url.SchemeIs(content::kChromeNativeScheme) &&
      pdf_url.host() == kAndroidPdfHost) {
    std::string decoded_url;
    if (net::GetValueForKeyInQuery(pdf_url, kAndroidPdfUrlQueryParam,
                                   &decoded_url)) {
      if (GURL candidate(decoded_url); candidate.is_valid()) {
        pdf_url = std::move(candidate);
      }
    }
  }
  if ((!pdf_url.is_valid() || pdf_url.SchemeIs(content::kChromeNativeScheme)) &&
      !canonical_filepath.empty()) {
    GURL candidate(canonical_filepath);
    if (candidate.is_valid() &&
        (candidate.SchemeIsFile() || candidate.SchemeIs(url::kContentScheme))) {
      pdf_url = std::move(candidate);
    } else {
      pdf_url = net::FilePathToFileURL(
          base::FilePath::FromUTF8Unsafe(canonical_filepath));
    }
  }
  if (!pdf_url.is_valid() || pdf_url.SchemeIs(content::kChromeNativeScheme)) {
    // `chrome-native` bypasses the `*` blocklist wildcard in `URLBlocklist`, so
    // fail closed when a URL policy is configured rather than evaluating an
    // unresolved `chrome-native://` URL.
    return policy_checker.HasUrlPolicy() ||
           policy_checker.Evaluate(pdf_url) ==
               EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked;
  }
  url::Origin effective_origin =
      OriginOrPrecursorIfOpaque(url::Origin::Create(pdf_url));
  if (effective_origin.opaque() && pdf_url == web_contents_url) {
    effective_origin = OriginOrPrecursorIfOpaque(main_frame_origin);
  }
  return IsUrlWithOriginBlockedByEnterprisePolicy(policy_checker, pdf_url,
                                                  effective_origin);
}

}  // namespace

url::Origin OriginOrPrecursorIfOpaque(const url::Origin& origin) {
  if (!origin.opaque()) {
    return origin;
  }

  return url::Origin::Create(
      origin.GetTupleOrPrecursorTupleIfOpaque().GetURL());
}

GURL GetEffectiveUrlForGating(const GURL& url_to_commit,
                              const url::Origin& origin_to_commit) {
  const url::Origin effective_origin =
      OriginOrPrecursorIfOpaque(origin_to_commit);
  if (effective_origin.opaque()) {
    return url_to_commit;
  }
  if (OriginOrPrecursorIfOpaque(url::Origin::Create(url_to_commit)) ==
      effective_origin) {
    return url_to_commit;
  }
  return effective_origin.GetURL();
}

bool IsAndroidPdfBlockedByEnterprisePolicyForTesting(
    const EnterprisePolicyChecker& policy_checker,
    const GURL& web_contents_url,
    const url::Origin& main_frame_origin,
    std::string_view canonical_filepath) {
  return IsAndroidPdfBlockedByEnterprisePolicy(
      policy_checker, web_contents_url, main_frame_origin, canonical_filepath);
}

bool IsWebContentsBlockedByEnterprisePolicy(
    const EnterprisePolicyChecker& policy_checker,
    const content::WebContents& web_contents) {
  const content::RenderFrameHost* main_frame =
      web_contents.GetPrimaryMainFrame();
  if (!main_frame) {
    return true;
  }
#if BUILDFLAG(IS_ANDROID)
  // On Android, PDFs commit an opaque `chrome-native://pdf/...` document URL
  // while `WebContents::GetLastCommittedURL()` holds the virtual download URL
  // for web/inline PDFs, and `TabAndroid::GetCanonicalFilepath()` backs local
  // PDFs.
  if (const TabAndroid* tab_android =
          TabAndroid::FromWebContents(&web_contents);
      tab_android && tab_android->IsPdf()) {
    return IsAndroidPdfBlockedByEnterprisePolicy(
        policy_checker, web_contents.GetLastCommittedURL(),
        main_frame->GetLastCommittedOrigin(),
        tab_android->GetCanonicalFilepath());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  const GURL& last_committed_url = main_frame->GetLastCommittedURL();
  const url::Origin effective_origin =
      OriginOrPrecursorIfOpaque(main_frame->GetLastCommittedOrigin());
  return IsUrlWithOriginBlockedByEnterprisePolicy(
      policy_checker, last_committed_url, effective_origin);
}

namespace {
std::optional<bool> g_supports_headless_surface_creation_for_testing;
}  // namespace

bool IsBackgroundActuationEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return ActorUtilsJni::isBackgroundActuationEnabled(
      jni_zero::AttachCurrentThread());
#else
  return false;
#endif
}

bool SupportsHeadlessSurfaceCreation() {
  if (g_supports_headless_surface_creation_for_testing.has_value()) {
    CHECK_IS_TEST();
    return *g_supports_headless_surface_creation_for_testing;
  }
#if BUILDFLAG(IS_ANDROID)
  return IsBackgroundActuationEnabled();
#else
  return true;
#endif
}

base::AutoReset<std::optional<bool>>
SetSupportsHeadlessSurfaceCreationForTesting(bool supported) {
  CHECK_IS_TEST();
  return base::AutoReset<std::optional<bool>>(
      &g_supports_headless_surface_creation_for_testing, supported);
}

}  // namespace actor
