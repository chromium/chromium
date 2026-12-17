// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/apc_private/apc_private_api.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "chrome/common/extensions/api/apc_private.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/screenshot_access.h"
#include "extensions/common/extension.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/manifest.h"
#include "extensions/common/permissions/permissions_data.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace extensions {
namespace {

constexpr char kApcDebuggingExtensionId[] = "bbnmkciocedkjdlapchelmdflhahacpa";
constexpr char kApiAccessRestrictedError[] =
    "API access restricted for this extension.";
constexpr char kChannelNotAllowedError[] =
    "API access not allowed on this channel.";
constexpr char kIncognitoNotSupportedError[] =
    "Incognito profile not supported.";
constexpr char kInvalidTabError[] = "Invalid target tab passed in.";
constexpr char kPageChangedError[] = "Page changed during data collection.";
constexpr char kPolicyBlockedHostError[] =
    "Host access is restricted by policy.";
constexpr char kInvalidMaxMetaElementsError[] =
    "maxMetaElements must not be negative.";
constexpr char kApcSerializationError[] = "Failed to serialize APC.";
constexpr char kScreenshotDisabledByPreferencesError[] =
    "Failed to capture tab: screenshots disabled";
constexpr char kScreenshotDisabledByDlpError[] =
    "Failed to capture tab: screenshots disabled by DLP";
constexpr char kPageContextCaptureErrorPrefix[] =
    "Failed to capture page context: ";
constexpr char kApcExtractionErrorPrefix[] = "Failed to extract APC: ";
constexpr char kScreenshotCaptureErrorPrefix[] = "Failed to capture tab: ";

blink::mojom::AIPageContentOptionsPtr ToMojoApcOptions(
    const api::apc_private::ApcOptions& options) {
  const bool content_only = options.exclude_actionable_details.value_or(false);
  blink::mojom::AIPageContentOptionsPtr apc_options =
      content_only ? optimization_guide::DefaultAIPageContentOptions(
                         /*on_critical_path=*/true)
                   : optimization_guide::ActionableAIPageContentOptions(
                         /*on_critical_path=*/true);
  apc_options->include_same_site_only =
      options.exclude_cross_site_frames.value_or(false);
  if (options.exclude_ad_related.value_or(false)) {
    apc_options->non_salient_content_config =
        blink::mojom::NonSalientContentConfig::New();
    apc_options->non_salient_content_config->exclude_ad_related = true;
  }
  apc_options->max_meta_elements = options.max_meta_elements.value_or(0);
  // TODO(aleventhal): Consider exposing node_id_allowlist if callers need it.
  // For now, leave it unset to include all available IDs and avoid the API and
  // enum conversion complexity.
  return apc_options;
}

std::string ScreenshotAccessErrorToString(ScreenshotAccessError error) {
  switch (error) {
    case ScreenshotAccessError::kDisabledByPreferences:
      return kScreenshotDisabledByPreferencesError;
    case ScreenshotAccessError::kDisabledByDlp:
      return kScreenshotDisabledByDlpError;
  }
}

bool IsBlockedByPolicy(const Extension& extension,
                       content::WebContents& web_contents) {
  const PermissionsData& permissions = *extension.permissions_data();
  bool blocked = false;
  // Snapshot capture reads the primary page, including child frames and
  // embedded contents, not separate pages in the back/forward cache.
  web_contents.GetPrimaryMainFrame()->ForEachRenderFrameHost(
      [&permissions, &blocked](content::RenderFrameHost* frame) {
        if (blocked || !frame->IsActive() || frame->IsErrorDocument()) {
          return;
        }
        // Check both the document URL and its origin. For opaque origins,
        // retain the precursor restriction so data: or sandboxed documents
        // cannot bypass a policy that blocks their source host.
        blocked = permissions.IsPolicyBlockedHost(
                      util::GetURLForExtensionPermissionCheck(frame)) ||
                  permissions.IsPolicyBlockedHost(
                      frame->GetLastCommittedOrigin()
                          .GetTupleOrPrecursorTupleIfOpaque()
                          .GetURL());
      });
  return blocked;
}

bool IsAllowedOnStableChannel(const Extension& extension) {
  // Reject unpacked extensions even if a test synthesizes FROM_WEBSTORE, so a
  // local manifest key cannot spoof the allowlisted extension ID on Stable.
  if (Manifest::IsUnpackedLocation(extension.location())) {
    return false;
  }
  // Interactive Chrome Web Store installs and CWS policy force-installs both
  // set FROM_WEBSTORE.
  return extension.from_webstore();
}

base::expected<base::ListValue, std::string> SerializeSnapshot(
    std::unique_ptr<page_content_annotations::FetchPageContextResult> snapshot,
    bool capture_apc,
    bool capture_screenshot) {
  std::string serialized_proto;
  if (capture_apc &&
      !snapshot->annotated_page_content_result->proto.SerializeToString(
          &serialized_proto)) {
    return base::unexpected(kApcSerializationError);
  }

  std::vector<uint8_t> screenshot_data;
  if (capture_screenshot) {
    screenshot_data = std::move(snapshot->screenshot_result->screenshot_data);
  }

  // The proto can be much larger than its serialized bytes. Release the source
  // data before allocating the base64 strings.
  snapshot.reset();

  api::apc_private::ApcSnapshot response;
  if (capture_apc) {
    response.apc_base64 = base::Base64Encode(serialized_proto);
  }
  if (capture_screenshot) {
    response.screenshot_base64 = base::Base64Encode(screenshot_data);
  }

  return api::apc_private::GetApcSnapshot::Results::Create(response);
}

}  // namespace

class ApcPrivateGetApcSnapshotFunction::PageGuard
    : public content::WebContentsObserver {
 public:
  explicit PageGuard(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}

  content::WebContents* GetWebContents() {
    if (page_changed_ || !web_contents() ||
        web_contents()->IsBeingDestroyed()) {
      return nullptr;
    }
    return web_contents();
  }

 private:
  void PrimaryPageChanged(content::Page&) override { page_changed_ = true; }

  bool page_changed_ = false;
};

ApcPrivateGetApcSnapshotFunction::ApcPrivateGetApcSnapshotFunction() = default;
ApcPrivateGetApcSnapshotFunction::~ApcPrivateGetApcSnapshotFunction() = default;

bool ApcPrivateGetApcSnapshotFunction::PreRunValidation(std::string* error) {
  if (!ExtensionFunction::PreRunValidation(error)) {
    return false;
  }

  if (extension_id() != kApcDebuggingExtensionId) {
    *error = kApiAccessRestrictedError;
    return false;
  }

  if (GetCurrentChannel() == version_info::Channel::STABLE &&
      !IsAllowedOnStableChannel(*extension())) {
    *error = kChannelNotAllowedError;
    return false;
  }

  // This API never collects data from an incognito profile.
  if (browser_context()->IsOffTheRecord()) {
    *error = kIncognitoNotSupportedError;
    return false;
  }

  return true;
}

ExtensionFunction::ResponseAction ApcPrivateGetApcSnapshotFunction::Run() {
  auto params = api::apc_private::GetApcSnapshot::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  using SnapshotType = api::apc_private::SnapshotType;
  bool capture_apc = false;
  bool capture_screenshot = false;
  switch (params->options.type) {
    case SnapshotType::kNone:
    case SnapshotType::kApc:
      capture_apc = true;
      break;
    case SnapshotType::kScreenshot:
      capture_screenshot = true;
      break;
    case SnapshotType::kApcAndScreenshot:
      capture_apc = true;
      capture_screenshot = true;
      break;
  }

  const auto& options = params->options;
  if (options.max_meta_elements.value_or(0) < 0) {
    return RespondNow(Error(kInvalidMaxMetaElementsError));
  }
  content::WebContents* web_contents = GetTabById(params->tab_id);
  if (!web_contents) {
    return RespondNow(Error(kInvalidTabError));
  }

  CHECK(!page_guard_);
  page_guard_ = std::make_unique<PageGuard>(web_contents);
  // APC options can omit frames, but screenshots still include their pixels.
  // Apply the same frame policy checks to every snapshot mode.
  if (auto error = GetPageValidationError(capture_screenshot)) {
    return RespondNow(Error(*error));
  }

  StartSnapshot(web_contents, capture_apc, capture_screenshot,
                ToMojoApcOptions(options));

  return RespondLater();
}

content::WebContents* ApcPrivateGetApcSnapshotFunction::GetTabById(int tab_id) {
  content::WebContents* web_contents = nullptr;
  if (!ExtensionTabUtil::GetTabById(tab_id, browser_context(),
                                    /*include_incognito=*/false,
                                    &web_contents)) {
    return nullptr;
  }
  return web_contents;
}

std::optional<std::string>
ApcPrivateGetApcSnapshotFunction::GetPageValidationError(
    bool capture_screenshot) {
  CHECK(page_guard_);
  content::WebContents* contents = page_guard_->GetWebContents();
  if (!contents) {
    return kPageChangedError;
  }
  if (contents->GetBrowserContext()->IsOffTheRecord()) {
    return kIncognitoNotSupportedError;
  }
  if (IsBlockedByPolicy(*extension(), *contents)) {
    return kPolicyBlockedHostError;
  }
  if (capture_screenshot) {
    auto screenshot_access = CheckScreenshotAccess(contents);
    if (!screenshot_access.has_value()) {
      return ScreenshotAccessErrorToString(screenshot_access.error());
    }
  }
  return std::nullopt;
}

base::expected<void, ScreenshotAccessError>
ApcPrivateGetApcSnapshotFunction::CheckScreenshotAccess(
    content::WebContents* web_contents) const {
  return ExtensionsBrowserClient::Get()->IsScreenshotRestricted(web_contents);
}

void ApcPrivateGetApcSnapshotFunction::StartSnapshot(
    content::WebContents* web_contents,
    bool capture_apc,
    bool capture_screenshot,
    blink::mojom::AIPageContentOptionsPtr apc_options) {
  page_content_annotations::FetchPageContextOptions options;
  options.annotated_page_content_options = std::move(apc_options);
  if (capture_screenshot) {
    using ScreenshotOptions = page_content_annotations::ScreenshotOptions;
    ScreenshotOptions::ScreenshotCollectionOptions screenshot_options;
    screenshot_options.screenshot_image_format =
        ScreenshotOptions::ScreenshotImageFormat::kPng;
    screenshot_options.screenshot_compression_quality =
        ScreenshotOptions::ScreenshotCompressionQuality::kNone;
    options.screenshot_options = ScreenshotOptions::ViewportOnly(
        /*paint_preview_options=*/std::nullopt, std::move(screenshot_options));
  }

  // PageContextFetcher starts APC and capture together, rejects navigations,
  // and bounds a hung compositor copy with its screenshot timeout. APC is also
  // requested for screenshot-only calls because it supplies sensitive-field
  // bounds used by the screenshot redaction pipeline.
  FetchSnapshot(web_contents, options,
                base::BindPostTaskToCurrentDefault(base::BindOnce(
                    &ApcPrivateGetApcSnapshotFunction::OnSnapshotFetched, this,
                    capture_apc, capture_screenshot)));
}

void ApcPrivateGetApcSnapshotFunction::FetchSnapshot(
    content::WebContents* web_contents,
    const page_content_annotations::FetchPageContextOptions& options,
    page_content_annotations::FetchPageContextResultCallback callback) {
  page_content_annotations::FetchPageContext(*web_contents, options,
                                             /*progress_listener=*/nullptr,
                                             std::move(callback));
}

void ApcPrivateGetApcSnapshotFunction::OnSnapshotFetched(
    bool capture_apc,
    bool capture_screenshot,
    page_content_annotations::FetchPageContextResultCallbackArg result) {
  if (!result.has_value()) {
    Respond(Error(base::StrCat(
        {kPageContextCaptureErrorPrefix, result.error().message})));
    return;
  }

  const page_content_annotations::FetchPageContextResult& snapshot = **result;
  // APC supplies the bounds used to redact sensitive content from screenshots.
  // If extraction fails, reject the image rather than risk exposing sensitive
  // content.
  if (!snapshot.annotated_page_content_result.has_value()) {
    Respond(Error(base::StrCat(
        {kApcExtractionErrorPrefix,
         snapshot.annotated_page_content_result.error().message})));
    return;
  }
  if (capture_screenshot && !snapshot.screenshot_result.has_value()) {
    Respond(Error(base::StrCat({kScreenshotCaptureErrorPrefix,
                                snapshot.screenshot_result.error().message})));
    return;
  }

  // Protobuf serialization and lossless screenshot base64 can both be large.
  // Keep this linear work off the browser UI sequence.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&SerializeSnapshot, std::move(result).value(), capture_apc,
                     capture_screenshot),
      base::BindOnce(&ApcPrivateGetApcSnapshotFunction::OnSnapshotSerialized,
                     this, capture_screenshot));
}

void ApcPrivateGetApcSnapshotFunction::OnSnapshotSerialized(
    bool capture_screenshot,
    base::expected<base::ListValue, std::string> result) {
  if (!result.has_value()) {
    Respond(Error(std::move(result).error()));
    return;
  }
  // Recheck after asynchronous capture and serialization so a policy update
  // or replacement of the target page cannot expose a stale snapshot.
  if (auto error = GetPageValidationError(capture_screenshot)) {
    Respond(Error(*error));
    return;
  }
  Respond(ArgumentList(std::move(result).value()));
}

}  // namespace extensions
