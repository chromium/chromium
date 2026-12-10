// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/url_request_util.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/string_util.h"
#include "base/types/optional_util.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "content/public/common/child_process_id.h"
#include "extensions/browser/component_extension_resource_manager.h"
#include "extensions/browser/extension_navigation_ui_data.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/process_map.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest_handlers/icons_handler.h"
#include "extensions/common/manifest_handlers/web_accessible_resources_info.h"
#include "extensions/common/manifest_handlers/webview_info.h"
#include "pdf/buildflags.h"
#include "services/network/public/cpp/request_destination.h"
#include "services/network/public/cpp/resource_request.h"
#include "third_party/blink/public/common/loader/resource_type_util.h"
#include "ui/base/template_expressions.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include "extensions/browser/guest_view/web_view/web_view_renderer_state.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "pdf/pdf_features.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace extensions::url_request_util {

bool AllowCrossRendererResourceLoad(
    const network::ResourceRequest& request,
    network::mojom::RequestDestination destination,
    ui::PageTransition page_transition,
    content::ChildProcessId child_id,
    bool is_incognito,
    const Extension* extension,
    const ExtensionSet& extensions,
    const ProcessMap& process_map,
    const GURL& upstream_url,
    bool* allowed) {
  const GURL& url = request.url;
  std::string_view resource_path = url.path();
  const bool is_pdf_process = util::IsPdfProcess(child_id);

  if (child_id) {
    // Extensions with webview: allow loading certain resources by guest
    // renderers with privileged partition IDs as specified in owner's extension
    // the manifest file.
    bool is_guest = false;
    std::string partition_id;
    const Extension* owner_extension = nullptr;

#if BUILDFLAG(ENABLE_GUEST_VIEW)
    int owner_process_id;
    std::string owner_extension_id;
    // TODO(crbug.com/379869738) Remove FromUnsafeValue.
    WebViewRendererState::GetInstance()->GetOwnerInfo(
        child_id.GetUnsafeValue(), &owner_process_id, &owner_extension_id);
    owner_extension = extensions.GetByID(owner_extension_id);
    // TODO(crbug.com/379869738) Remove FromUnsafeValue.
    is_guest = WebViewRendererState::GetInstance()->GetPartitionID(
        child_id.GetUnsafeValue(), &partition_id);
#endif

    if (AllowCrossRendererResourceLoadHelper(
            is_guest, extension, owner_extension, partition_id, resource_path,
            page_transition, is_pdf_process, allowed)) {
      return true;
    }
  }

  // The following checks require that we have an actual extension object. If we
  // don't have it, allow the request handling to continue with the rest of the
  // checks.
  if (!extension) {
    *allowed = true;
    return true;
  }

  // Disallow loading of packaged resources for hosted apps. We don't allow
  // hybrid hosted/packaged apps. The one exception is access to icons, since
  // some extensions want to be able to do things like create their own
  // launchers.
  std::string_view resource_root_relative_path =
      url.path().empty() ? std::string_view() : url.path().substr(1);
  if (extension->is_hosted_app() &&
      !IconsInfo::GetIcons(extension)
           .ContainsPath(resource_root_relative_path)) {
    LOG(ERROR) << "Denying load of " << url.spec() << " from hosted app.";
    *allowed = false;
    return true;
  }

  DCHECK_EQ(extension->url(), url.GetWithEmptyPath());

  // Main frame navigations to extension URLs are handled directly in the
  // browser process by ExtensionNavigationThrottle and the navigation
  // URLLoaderFactory. They never legitimately arrive through a renderer's
  // subresource factory and must not bypass web_accessible_resources checks.

  // When navigating in subframe, verify that the extension the resource is
  // loaded from matches the process loading it.
  if (network::IsRequestDestinationEmbeddedFrame(destination) &&
      process_map.Contains(extension->id(), child_id)) {
    *allowed = true;
    return true;
  }

  // If the request is initiated by an opaque origin, allow it if the origin's
  // precursor matches the extension and the process is authorized to host that
  // origin. This allows sandboxed data URLs and srcdoc documents from an
  // extension to access its resources (necessary for backwards compatibility).
  if (request.request_initiator && request.request_initiator->opaque()) {
    const GURL precursor_url =
        request.request_initiator->GetTupleOrPrecursorTupleIfOpaque().GetURL();
    if (extension->origin() == url::Origin::Create(precursor_url)) {
      // Use CanRendererHostExtensionOrigin() so dedicated PDF content processes
      // (whose ProcessLock includes the extension site URL with `is_pdf`) are
      // rejected even when their opaque initiator carries an extension
      // precursor.
      // TODO(crbug.com/379869738): Remove GetUnsafeValue.
      if (child_id.is_null() || util::CanRendererHostExtensionOrigin(
                                    child_id.GetUnsafeValue(), extension->id(),
                                    /*is_sandboxed=*/true)) {
        *allowed = true;
        return true;
      }
    }
  }

  // Allow web accessible extension resources to be loaded as
  // subresources/sub-frames. Strip any extension initiator (or precursor) for
  // dedicated PDF content processes so they cannot satisfy same-extension or
  // `extension_ids` web_accessible_resources entries.
  const std::optional<url::Origin> initiator_origin =
      is_pdf_process ? util::SanitizeInitiatorOriginForPdfProcess(
                           request.request_initiator)
                     : request.request_initiator;
  if (url.SchemeIs(extensions::kExtensionScheme) &&
      WebAccessibleResourcesInfo::IsResourceWebAccessibleRedirect(
          extension, url, initiator_origin, upstream_url)) {
    *allowed = true;
    return true;
  }

  if (!ui::PageTransitionIsWebTriggerable(page_transition)) {
    *allowed = false;
    return true;
  }

  // Couldn't determine if the resource is allowed or not.
  return false;
}

bool AllowCrossRendererResourceLoadHelper(bool is_guest,
                                          const Extension* extension,
                                          const Extension* owner_extension,
                                          const std::string& partition_id,
                                          std::string_view resource_path,
                                          ui::PageTransition page_transition,
                                          bool is_pdf_process,
                                          bool* allowed) {
  if (is_guest) {
    // Dedicated PDF content processes inside a <webview> must not access
    // extension resources (neither the embedder extension's webview-accessible
    // resources nor the PDF Viewer extension's internal files; the PDF stream
    // itself is delivered via TransferrableURLLoader).
    if (is_pdf_process) {
      *allowed = false;
      return true;
    }

#if BUILDFLAG(ENABLE_PDF)
    // Allow the PDF Viewer extension to load in guests.
    if (chrome_pdf::features::IsOopifPdfEnabled() && extension &&
        extension->id() == extension_misc::kPdfExtensionId) {
      *allowed = true;
      return true;
    }
#endif  // BUILDFLAG(ENABLE_PDF)

    // An extension's resources should only be accessible to WebViews owned by
    // that extension.
    if (owner_extension != extension) {
      *allowed = false;
      return true;
    }

    *allowed = WebviewInfo::IsResourceWebviewAccessible(
        extension, partition_id, std::string(resource_path));
    return true;
  }

  return false;
}

namespace {

bool IsHtmlOrCssMimeType(std::string_view mime_type) {
  return base::EqualsCaseInsensitiveASCII(mime_type, "text/html") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "text/css");
}

bool IsJavaScriptMimeType(std::string_view mime_type) {
  return base::EqualsCaseInsensitiveASCII(mime_type, "text/javascript") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "application/javascript");
}

}  // namespace

const ui::TemplateReplacements* GetTemplateReplacementsForExtension(
    const ExtensionId& extension_id,
    content::BrowserContext* browser_context) {
  const auto* resource_manager =
      ExtensionsBrowserClient::Get()->GetComponentExtensionResourceManager();
  return resource_manager
             ? resource_manager->GetTemplateReplacementsForExtension(
                   extension_id, browser_context)
             : nullptr;
}

bool SupportsTemplateReplacement(std::string_view mime_type) {
  return IsHtmlOrCssMimeType(mime_type) || IsJavaScriptMimeType(mime_type);
}

std::optional<std::string> ReplaceTemplateExpressionsForResource(
    std::string_view resource_bytes,
    std::string_view mime_type,
    const ui::TemplateReplacements& replacements) {
  if (IsHtmlOrCssMimeType(mime_type)) {
    return ui::TryReplaceTemplateExpressions(resource_bytes, replacements);
  }
  if (IsJavaScriptMimeType(mime_type)) {
    std::string replaced;
    if (ui::ReplaceTemplateExpressionsInJS(resource_bytes, replacements,
                                           &replaced)) {
      return replaced;
    }
  }
  return std::nullopt;
}

}  // namespace extensions::url_request_util
