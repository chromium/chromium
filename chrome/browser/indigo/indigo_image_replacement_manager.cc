// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/indigo/indigo_image_replacement_manager.h"

#include <string_view>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/indigo/api_client.h"
#include "chrome/browser/indigo/indigo_image_replacement.h"
#include "chrome/browser/indigo/indigo_metrics.h"
#include "chrome/browser/indigo/indigo_page_action_controller.h"
#include "chrome/browser/indigo/indigo_service.h"
#include "chrome/browser/indigo/indigo_service_factory.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/indigo_private.h"
#include "components/page_content_annotations/core/tracked_element_feature.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/event_dispatcher.mojom.h"
#include "net/base/data_url.h"
#include "services/data_decoder/public/cpp/decode_image.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "url/url_constants.h"

namespace indigo {

namespace {
InvocationId::Generator g_invocation_id_generator;
}

IndigoImageReplacementManager::IndigoImageReplacementManager(
    content::Page& page)
    : content::PageUserData<IndigoImageReplacementManager>(page) {
  CHECK(base::FeatureList::IsEnabled(features::kIndigo));
  CHECK(tabs::TabInterface::GetFromContents(
      content::WebContents::FromRenderFrameHost(&page.GetMainDocument())));
  CHECK(page.IsPrimary());
  receivers_.set_disconnect_handler(base::BindRepeating(
      &IndigoImageReplacementManager::OnReceiverDisconnected,
      base::Unretained(this)));

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&page.GetMainDocument());
  if (web_contents) {
    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    if (auto* service = IndigoServiceFactory::GetForProfile(profile)) {
      photo_changed_subscription_ = service->RegisterPhotoChangedCallback(
          base::BindRepeating(&IndigoImageReplacementManager::OnPhotoChanged,
                              base::Unretained(this)));
    }
  }
}

IndigoImageReplacementManager::~IndigoImageReplacementManager() = default;

void IndigoImageReplacementManager::RegisterImageReplacement(
    mojo::PendingAssociatedRemote<blink::mojom::ImageReplacement>
        image_replacement,
    bool is_primary) {
  if (is_primary) {
    if (state_ != State::kIdle) {
      // Registering a new primary replacement (when one was previously
      // registered) triggers a reset of all existing replacements.
      // Note: We don't want to reset the content script here as we're reacting
      // to it registering a new primary replacement.
      Reset(ResetType::kResetReplacementsOnly);
    }
    active_invocation_id_ = g_invocation_id_generator.GenerateNextId();
    state_ = State::kWaitingForPrimary;
  } else if (state_ == State::kIdle) {
    // We ignore all non primary replacements until a primary replacement is
    // registered.
    return;
  }

  mojo::AssociatedRemote<blink::mojom::ImageReplacement> remote(
      std::move(image_replacement));
  mojo::PendingAssociatedRemote<blink::mojom::ImageReplacementHost> host_remote;
  auto host_receiver = host_remote.InitWithNewEndpointAndPassReceiver();
  // With the flag on, mirrors are tracked too so the toolbar can follow them.
  std::optional<int32_t> feature_id;
  if (is_primary || base::FeatureList::IsEnabled(
                        features::kIndigoToolbarFollowsReplacedImage)) {
    feature_id =
        static_cast<int32_t>(page_content_annotations::TrackedElementFeature::
                                 kIndigoImageReplacement);
  }
  remote->StartReplacement(std::move(host_remote), feature_id);

  auto receiver_id = receivers_.Add(
      this, std::move(host_receiver),
      IndigoImageReplacement(this, std::move(remote), is_primary));
  if (is_primary) {
    primary_receiver_id_ = receiver_id;
  }
}

IndigoImageReplacement*
IndigoImageReplacementManager::GetImageReplacementForFrame(
    const content::RenderFrameHost& rfh) {
  content::FrameTreeNodeId frame_tree_node_id = rfh.GetFrameTreeNodeId();
  for (const auto& [receiver_id, context] : receivers_.GetAllContexts()) {
    if (context->frame_tree_node_id() == frame_tree_node_id) {
      return context;
    }
  }
  return nullptr;
}

void IndigoImageReplacementManager::GetReplacementImageForExport(
    const content::RenderFrameHost& rfh,
    base::OnceCallback<void(const SkBitmap&)> callback) {
  auto* replacement = GetImageReplacementForFrame(rfh);
  if (!replacement) {
    std::move(callback).Run(SkBitmap());
    return;
  }

  const GURL& image_url = replacement->GetReplacementImageURL();
  if (!image_url.is_valid() || !image_url.SchemeIs(url::kDataScheme)) {
    std::move(callback).Run(SkBitmap());
    return;
  }

  std::string mime_type;
  std::string charset;
  std::string image_data;
  if (!net::DataURL::Parse(image_url, &mime_type, &charset, &image_data)) {
    std::move(callback).Run(SkBitmap());
    return;
  }

  data_decoder::DecodeImageIsolated(
      base::as_byte_span(image_data), data_decoder::mojom::ImageCodec::kDefault,
      /*shrink_to_fit=*/false, data_decoder::kDefaultMaxSizeInBytes,
      /*desired_image_frame_size=*/gfx::Size(), std::move(callback));
}

bool IndigoImageReplacementManager::HasCachedImage() const {
  return base::FeatureList::IsEnabled(features::kIndigoGeneratedImageCache) &&
         !generated_image_url_.is_empty() &&
         cached_input_image_hash_.has_value();
}

void IndigoImageReplacementManager::ClearCachedImage() {
  cached_input_image_hash_ = std::nullopt;
  generated_image_url_ = GURL();
  cache_expiration_timer_.Stop();
}

void IndigoImageReplacementManager::OnPhotoChanged() {
  photo_changed_since_last_generate_ = true;
  cached_input_image_hash_ = std::nullopt;
  cache_expiration_timer_.Stop();
}

void IndigoImageReplacementManager::ResetAllReplacements(
    base::PassKey<IndigoPageActionController>) {
  ResetState();
}

void IndigoImageReplacementManager::ResetState() {
  receivers_.Clear();
  primary_receiver_id_ = std::nullopt;
  primary_original_image_webp_bytes_.clear();
  active_invocation_id_ = std::nullopt;
  state_ = State::kIdle;
  CancelActiveRequest();

  if (HasCachedImage()) {
    if (!cache_expiration_timer_.IsRunning()) {
      cache_expiration_timer_.Start(
          FROM_HERE, features::kIndigoGeneratedImageCacheLifetime.Get(),
          base::BindOnce(&IndigoImageReplacementManager::ClearCachedImage,
                         base::Unretained(this)));
    }
  } else {
    generated_image_url_ = GURL();
  }
}

bool IndigoImageReplacementManager::HasTargetReplacement() const {
  if (primary_receiver_id_) {
    return true;
  }
  // Only mirrors can be targets once the primary is gone.
  return !receivers_.empty() &&
         base::FeatureList::IsEnabled(
             features::kIndigoToolbarFollowsReplacedImage);
}

bool IndigoImageReplacementManager::RegenerateImage() {
  if (!HasTargetReplacement() ||
      (state_ != State::kGenerating && state_ != State::kImageReady)) {
    return false;
  }

  CHECK(active_invocation_id_.has_value());
  CHECK(!primary_original_image_webp_bytes_.empty());

  // Invalidate previous cached generated image so subsequent
  // getReplacementImage() requests wait for the new generated image.
  ClearCachedImage();

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&page().GetMainDocument());
  content::BrowserContext* browser_context = web_contents->GetBrowserContext();
  auto event_args = base::MakeRefCounted<extensions::EventArgs>(
      extensions::api::indigo_private::OnRegenerateStarted::Create());
  auto event = std::make_unique<extensions::Event>(
      extensions::events::INDIGO_PRIVATE_ON_REGENERATE_STARTED,
      extensions::api::indigo_private::OnRegenerateStarted::kEventName,
      std::move(event_args));

  // Enable browser-side filtering by populating EventFilteringInfo with
  // instance_id (set to invocation_id).
  auto filter_info = extensions::mojom::EventFilteringInfo::New();
  filter_info->instance_id = active_invocation_id_->GetUnsafeValue();
  event->filter_info = std::move(filter_info);

  extensions::EventRouter::Get(browser_context)
      ->DispatchEventToExtension(extension_misc::kIndigoExtensionId,
                                 std::move(event));

  GenerateReplacementImage();
  return true;
}

std::optional<base::Token>
IndigoImageReplacementManager::GetPrimaryTrackedElementId() const {
  if (!primary_receiver_id_) {
    return std::nullopt;
  }
  const IndigoImageReplacement* image_replacement =
      receivers_.GetContext(*primary_receiver_id_);
  if (!image_replacement) {
    return std::nullopt;
  }
  CHECK(image_replacement->is_primary());
  return image_replacement->tracked_element_id();
}

absl::flat_hash_set<base::Token>
IndigoImageReplacementManager::GetTrackedReplacementIds() const {
  absl::flat_hash_set<base::Token> ids;
  for (const auto& [_, image_replacement] : receivers_.GetAllContexts()) {
    if (const std::optional<base::Token>& id =
            image_replacement->tracked_element_id()) {
      ids.insert(*id);
    }
  }
  return ids;
}

void IndigoImageReplacementManager::ReplacementFrameAttached(
    const blink::LocalFrameToken& replacement_frame_token,
    blink::mojom::ReplacementDataPtr replacement_data) {
  auto& image_replacement = receivers_.current_context();
  if (image_replacement.frame_tree_node_id()) {
    ReportBadMessage("Replacement frame already attached!");
    return;
  }

  // The original image is shown in the extension frame, and the primary's is
  // also used for generating.
  if (replacement_data->original_image->webp_bytes.size() == 0) {
    ReportBadMessage("Replacement has no original image!");
    return;
  }

  content::RenderFrameHost* image_replacement_subframe =
      content::RenderFrameHost::FromFrameToken(
          content::GlobalRenderFrameHostToken(
              page().GetMainDocument().GetProcess()->GetID().GetUnsafeValue(),
              replacement_frame_token));
  if (!image_replacement_subframe) {
    // `ImageReplacementHost` is channel-associated with `FrameHost`, so
    // `CreateChildFrame` is processed before `ReplacementFrameAttached`. The
    // subframe can still be absent if `CreateChildFrame` was dropped (e.g.,
    // during teardown or deactivation) or the subframe was already detached.
    return;
  }

  if (image_replacement_subframe->GetParent() != &page().GetMainDocument()) {
    ReportBadMessage("Frame is not a child of the current document!");
    return;
  }

  content::FrameTreeNodeId frame_tree_node_id =
      image_replacement_subframe->GetFrameTreeNodeId();
  // Read the shared memory only once.
  std::vector<uint8_t> image_bytes_copy;
  image_bytes_copy.assign_range(replacement_data->original_image->webp_bytes);
  image_replacement.ReplacementFrameAttached(
      frame_tree_node_id, image_bytes_copy,
      replacement_data->tracked_element_id, replacement_data->object_fit);

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&page().GetMainDocument());

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  IndigoService* service = IndigoServiceFactory::GetForProfile(profile);
  CHECK(service);
  service->EnsureComponentExtensionRegistered();

  content::NavigationController::LoadURLParams params{
      extensions::Extension::GetResourceURL(
          extensions::Extension::GetBaseURLFromExtensionId(
              extension_misc::kIndigoExtensionId),
          "index.html")};
  params.frame_tree_node_id = frame_tree_node_id;
  params.should_replace_current_entry = true;
  web_contents->GetController().LoadURLWithParams(std::move(params));

  if (replacement_data->tracked_element_id && page().IsPrimary()) {
    if (auto* controller = GetIndigoPageActionController()) {
      controller->RefreshTrackedBounds();
    }
  }

  // We only use the primary image for generating the replacement image.
  // The generated image is then shared with the other replacements.
  if (!image_replacement.is_primary()) {
    return;
  }

  if (auto* controller = GetIndigoPageActionController();
      controller && page().IsPrimary()) {
    if (auto* browser_view = BrowserView::GetBrowserViewForBrowser(
            controller->tab().GetBrowserWindowInterface())) {
      browser_view->GetViewAccessibility().AnnouncePolitely(
          l10n_util::GetStringUTF16(IDS_INDIGO_GENERATION_STARTED));
    }
  }

  // Cache a copy of the primary replacement's original image bytes to use for
  // regeneration.
  primary_original_image_webp_bytes_ = std::move(image_bytes_copy);

  if (HasCachedImage()) {
    const auto input_hash =
        crypto::SHA256Hash(primary_original_image_webp_bytes_);
    if (cached_input_image_hash_ == input_hash) {
      cache_expiration_timer_.Stop();
      NotifyReplacementsReady(/*is_cache_hit=*/true);
      return;
    }
  }

  ClearCachedImage();
  GenerateReplacementImage();
}

IndigoPageActionController*
IndigoImageReplacementManager::GetIndigoPageActionController() {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&page().GetMainDocument());
  auto* tab = tabs::TabInterface::GetFromContents(web_contents);
  if (!tab) {
    return nullptr;
  }
  auto* controller = indigo::IndigoPageActionController::From(tab);
  CHECK(controller);
  return controller;
}

void IndigoImageReplacementManager::GenerateReplacementImage() {
  CHECK(active_invocation_id_.has_value());
  CHECK(!primary_original_image_webp_bytes_.empty());
  CHECK(HasTargetReplacement());

  CancelActiveRequest();
  photo_changed_since_last_generate_ = false;
  generate_start_time_ = base::TimeTicks::Now();
  state_ = State::kGenerating;

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&page().GetMainDocument());
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  IndigoService* service = IndigoServiceFactory::GetForProfile(profile);
  if (service) {
    // Generate a new image based on the primary replacement's original image
    // bytes.
    cancel_active_request_ = service->GetApiClient().Generate(
        primary_original_image_webp_bytes_,
        base::BindOnce(
            &IndigoImageReplacementManager::OnReplacementImageGenerated,
            generate_weak_ptr_factory_.GetWeakPtr()));
  }
}

void IndigoImageReplacementManager::OnReplacementImageGenerated(
    base::expected<GeneratedImage, GenerateImageError> result) {
  CHECK(active_invocation_id_.has_value());
  CHECK(HasTargetReplacement());
  CHECK_EQ(state_, State::kGenerating);

  cancel_active_request_.Reset();

  if (!result.has_value()) {
    DVLOG(1) << "Generate image failed: " << result.error().message;
    ClearCachedImage();
    Reset(ResetType::kResetReplacementsAndContentScript);
    ShowErrorToast(IndigoTransformationResult::kGenerateImageError);
    return;
  }

  CHECK(result->image_url.is_valid());
  generated_image_url_ = result->image_url;

  if (base::FeatureList::IsEnabled(features::kIndigoGeneratedImageCache) &&
      !photo_changed_since_last_generate_) {
    cached_input_image_hash_ =
        crypto::SHA256Hash(primary_original_image_webp_bytes_);
    cache_expiration_timer_.Stop();
  }

  NotifyReplacementsReady(/*is_cache_hit=*/false);
}

void IndigoImageReplacementManager::NotifyReplacementsReady(bool is_cache_hit) {
  base::UmaHistogramBoolean("Indigo.Transformation.IsCacheHit", is_cache_hit);
  RecordTransformationResult(IndigoTransformationResult::kSuccess);
  state_ = State::kImageReady;

  for (auto& [_, image_replacement] : receivers_.GetAllContexts()) {
    image_replacement->ReplacementImageURLReady();
  }

  RecordImageDisplayed();

  // The toolbar and announcement would show over another page.
  if (!page().IsPrimary()) {
    return;
  }

  if (auto* controller = GetIndigoPageActionController()) {
    controller->ShowToolbar();

    if (auto* browser_view = BrowserView::GetBrowserViewForBrowser(
            controller->tab().GetBrowserWindowInterface())) {
      browser_view->GetViewAccessibility().AnnouncePolitely(
          l10n_util::GetStringUTF16(IDS_INDIGO_GENERATION_COMPLETED));
    }
  }
}

void IndigoImageReplacementManager::CancelActiveRequest() {
  generate_start_time_ = base::TimeTicks();
  generate_weak_ptr_factory_.InvalidateWeakPtrs();
  if (cancel_active_request_) {
    std::move(cancel_active_request_).Run();
  }
}

void IndigoImageReplacementManager::OnReceiverDisconnected() {
  OnReplacementDisconnected(receivers_.current_context().is_primary());
}

void IndigoImageReplacementManager::OnReplacementDisconnected(bool is_primary) {
  if (is_primary) {
    primary_receiver_id_ = std::nullopt;
  }

  switch (state_) {
    case State::kIdle:
    case State::kImageReady:
      return;
    case State::kWaitingForPrimary:
      // Only the primary can supply the original image bytes.
      if (!is_primary) {
        return;
      }
      break;
    case State::kGenerating:
      if (HasTargetReplacement()) {
        return;
      }
      break;
  }

  DVLOG(1) << "Image replacement disconnected before receiving generated image";
  Reset(ResetType::kResetReplacementsAndContentScript);
  ShowErrorToast(IndigoTransformationResult::kPrimaryImageDisconnected);
}

void IndigoImageReplacementManager::ReportBadMessage(std::string_view error) {
  // Removing the receiver destroys its context, so read it first.
  const bool is_primary = receivers_.current_context().is_primary();
  receivers_.ReportBadMessage(error);
  OnReplacementDisconnected(is_primary);
}

void IndigoImageReplacementManager::Reset(ResetType reset_type) {
  generate_start_time_ = base::TimeTicks();
  // The controller only resets the primary page, so reset this one here.
  if (!page().IsPrimary()) {
    ResetState();
    return;
  }
  if (auto* controller = GetIndigoPageActionController()) {
    controller->Reset(reset_type);
  }
}

void IndigoImageReplacementManager::ShowErrorToast(
    IndigoTransformationResult result) {
  // The toast would show over another page, so only record the result.
  if (!page().IsPrimary()) {
    RecordTransformationResult(result);
    return;
  }
  if (auto* controller = GetIndigoPageActionController()) {
    controller->ShowInvocationErrorToast(result);
  }
}

void IndigoImageReplacementManager::RecordImageDisplayed() {
  if (!generate_start_time_.is_null()) {
    base::UmaHistogramMediumTimes(
        "Indigo.ImageReplacement.TotalDuration",
        base::TimeTicks::Now() - generate_start_time_);
    generate_start_time_ = base::TimeTicks();
  }
}

PAGE_USER_DATA_KEY_IMPL(IndigoImageReplacementManager);

}  // namespace indigo
