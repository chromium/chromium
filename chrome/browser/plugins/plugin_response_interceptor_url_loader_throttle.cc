// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/plugins/plugin_response_interceptor_url_loader_throttle.h"

#include <tuple>
#include <utility>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "chrome/browser/extensions/api/mime_handlers/dispatch_mime_handler_event.h"
#include "chrome/browser/plugins/plugin_utils.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_utils.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_view_attach_helper.h"
#include "extensions/browser/mime_handler/mime_handler_body_cache.h"
#include "extensions/browser/mime_handler/mime_handler_page.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handlers/mime_types_handler.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/http/http_response_headers.h"
#include "pdf/buildflags.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/mojom/loader/transferrable_url_loader.mojom.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/common/constants.h"
#include "pdf/pdf_features.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace {

using MimeHandlerStreamManager =
    extensions::mime_handler::MimeHandlerStreamManager;

void ClearAllButFrameAncestors(network::mojom::URLResponseHead* response_head) {
  response_head->headers->RemoveHeader("Content-Security-Policy");
  response_head->headers->RemoveHeader("Content-Security-Policy-Report-Only");

  if (!response_head->parsed_headers) {
    return;
  }

  std::vector<network::mojom::ContentSecurityPolicyPtr>& csp =
      response_head->parsed_headers->content_security_policy;
  std::vector<network::mojom::ContentSecurityPolicyPtr> cleared;

  for (auto& policy : csp) {
    auto frame_ancestors = policy->directives.find(
        network::mojom::CSPDirectiveName::FrameAncestors);
    if (frame_ancestors == policy->directives.end()) {
      continue;
    }

    auto cleared_policy = network::mojom::ContentSecurityPolicy::New();
    cleared_policy->self_origin = std::move(policy->self_origin);
    cleared_policy->header = std::move(policy->header);
    cleared_policy->header->header_value = "";
    cleared_policy
        ->directives[network::mojom::CSPDirectiveName::FrameAncestors] =
        std::move(frame_ancestors->second);

    auto raw_frame_ancestors = policy->raw_directives.find(
        network::mojom::CSPDirectiveName::FrameAncestors);
    if (raw_frame_ancestors == policy->raw_directives.end()) {
      CHECK(false, base::NotFatalUntil::M163);
    } else {
      cleared_policy->header->header_value =
          "frame-ancestors " + raw_frame_ancestors->second;
      response_head->headers->AddHeader(
          cleared_policy->header->type ==
                  network::mojom::ContentSecurityPolicyType::kEnforce
              ? "Content-Security-Policy"
              : "Content-Security-Policy-Report-Only",
          cleared_policy->header->header_value);
      cleared_policy
          ->raw_directives[network::mojom::CSPDirectiveName::FrameAncestors] =
          std::move(raw_frame_ancestors->second);
    }

    cleared.push_back(std::move(cleared_policy));
  }

  csp.swap(cleared);
}

}  // namespace

PluginResponseInterceptorURLLoaderThrottle::
    PluginResponseInterceptorURLLoaderThrottle(
        network::mojom::RequestDestination request_destination,
        content::FrameTreeNodeId frame_tree_node_id,
        int64_t navigation_id)
    : request_destination_(request_destination),
      frame_tree_node_id_(frame_tree_node_id),
      navigation_id_(navigation_id) {}

PluginResponseInterceptorURLLoaderThrottle::
    ~PluginResponseInterceptorURLLoaderThrottle() = default;

const char* PluginResponseInterceptorURLLoaderThrottle::
    NameForLoggingWillProcessResponse() {
  return "PluginResponseInterceptorURLLoaderThrottle";
}

void PluginResponseInterceptorURLLoaderThrottle::WillProcessResponse(
    const GURL& response_url,
    network::mojom::URLResponseHead* response_head,
    bool* defer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  content::WebContents* web_contents =
      content::WebContents::FromFrameTreeNodeId(frame_tree_node_id_);
  if (!web_contents) {
    return;
  }

#if BUILDFLAG(ENABLE_PDF)
  if (response_head->mime_type == "text/pdf") {
    // text/pdf is an alias for application/pdf for the purpose of invoking the
    // built-in PDF viewer (crbug.com/40774340). Canonicalize it here -- before
    // the download decision below -- so the download pref, the PDF viewer
    // machinery, and the committed WebContents contents MIME type uniformly
    // observe application/pdf, preserving the invariant that a full-page PDF's
    // contents MIME type is application/pdf.
    response_head->mime_type = pdf::kPDFMimeType;
  } else if (response_head->mime_type == pdf::kPDFMimeType &&
             response_url.SchemeIsHTTPOrHTTPS() && response_head->headers) {
    // If net::SniffMimeType() sniffed an HTTP(S) "text/plain" response as
    // "application/pdf", revert `response_head->mime_type` back to
    // "text/plain". The PDF viewer rejects HTTP(S) responses with a
    // "text/plain" Content-Type header, so do not intercept the response.
    std::string original_header_mime_type;
    if (response_head->headers->GetMimeType(&original_header_mime_type) &&
        original_header_mime_type == "text/plain") {
      response_head->mime_type = original_header_mime_type;
    }
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  if (content::download_utils::MustDownload(
          web_contents->GetBrowserContext(), response_url,
          response_head->headers.get(), response_head->mime_type)) {
    return;
  }

  const bool embedded =
      request_destination_ != network::mojom::RequestDestination::kDocument;

  std::string extension_id;
  if (response_head->mime_type == pdf::kPDFMimeType) {
    // A generic MIME handler extension called
    // chrome.mimeHandler.abortAndFallbackToNativeHandler() on a prior
    // navigation for this embedder frame. Peek (not consume) at the fallback
    // mark so the aborted extension does not re-claim its own response, and
    // route the response to the built-in PDF viewer instead. The mark lives
    // until the re-navigation it belongs to settles. Any kept response body
    // was already consumed before this point, so all that is left here is
    // the handler choice.
    auto* stream_manager =
        MimeHandlerStreamManager::FromWebContents(web_contents);
    if (stream_manager && stream_manager->IsPendingNativeFallback(
                              frame_tree_node_id_, response_url)) {
      extension_id = extension_misc::kPdfExtensionId;
    }
  }

  if (extension_id.empty()) {
    // TODO(crbug.com/582829087): Only the response URL is checked, not the
    // redirect hops. Check the hops once the throttle keeps the URL of each
    // redirect.
    extension_id = PluginUtils::GetExtensionIdForMimeType(
        web_contents->GetBrowserContext(), response_url,
        response_head->mime_type, embedded);
  }

  if (extension_id.empty()) {
    return;
  }

  // TODO(crbug.com/40180674): Support prerendering of MimeHandlerViews.
  if (web_contents->IsPrerenderedFrame(frame_tree_node_id_)) {
    delegate_->CancelWithError(
        net::Error::ERR_BLOCKED_BY_CLIENT,
        "MimeHandler prerendering support not implemented.");
    return;
  }

  // TODO(mcnee): Could this id just be an int instead? This is only used
  // internally.
  const std::string stream_id =
      base::Uuid::GenerateRandomV4().AsLowercaseString();

  mojo::PendingRemote<network::mojom::URLLoader> dummy_new_loader;
  std::ignore = dummy_new_loader.InitWithNewPipeAndPassReceiver();
  mojo::Remote<network::mojom::URLLoaderClient> new_client;
  mojo::PendingReceiver<network::mojom::URLLoaderClient> new_client_receiver =
      new_client.BindNewPipeAndPassReceiver();

  std::string payload;
  const std::string internal_id = base::UnguessableToken::Create().ToString();

  // Check generic MIME handler first -- a generic (third-party) handler
  // that handles application/pdf should use the generic OOPIF template,
  // not Chrome's PDF-specific embedder HTML.
  bool is_for_generic_mime_handler = false;
  const MimeTypesHandler* handler = nullptr;
  if (const auto* extension =
          extensions::ExtensionRegistry::Get(web_contents->GetBrowserContext())
              ->enabled_extensions()
              .GetByID(extension_id)) {
    handler = MimeTypesHandler::Get(*extension);
    if (handler) {
      is_for_generic_mime_handler = !handler->IsPluginExtension();
    }
  }

#if BUILDFLAG(ENABLE_PDF)
  const bool is_for_oopif_pdf = !is_for_generic_mime_handler &&
                                chrome_pdf::features::IsOopifPdfEnabled() &&
                                response_head->mime_type == pdf::kPDFMimeType;
#else
  constexpr bool is_for_oopif_pdf = false;
#endif

  const bool use_oopif_path = is_for_oopif_pdf || is_for_generic_mime_handler;

  if (use_oopif_path) {
    // Set the payload without creating a MimeHandlerView.
    payload = extensions::CreateTemplateMimeHandlerPage(
        response_url, response_head->mime_type, internal_id,
        /*use_oopif=*/true, handler);
  } else {
    // The resource is handled by frame-based MimeHandlerView, so let the
    // MimeHandlerView code set the payload.
    payload = extensions::MimeHandlerViewAttachHelper::
        OverrideBodyForInterceptedResponse(
            frame_tree_node_id_, response_url, response_head->mime_type,
            stream_id, internal_id,
            base::BindOnce(
                &PluginResponseInterceptorURLLoaderThrottle::ResumeLoad,
                weak_factory_.GetWeakPtr()));
  }
  *defer = true;

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  CHECK_EQ(
      mojo::CreateDataPipe(payload.size(), producer_handle, consumer_handle),
      MOJO_RESULT_OK);

  CHECK_EQ(MOJO_RESULT_OK,
           producer_handle->WriteAllData(base::as_byte_span(payload)));

  network::URLLoaderCompletionStatus status(net::OK);
  status.decoded_body_length = base::ByteSize(payload.size());
  new_client->OnComplete(status);

  mojo::PendingRemote<network::mojom::URLLoader> original_loader;
  mojo::PendingReceiver<network::mojom::URLLoaderClient> original_client;
  delegate_->InterceptResponse(std::move(dummy_new_loader),
                               std::move(new_client_receiver), &original_loader,
                               &original_client, &consumer_handle);

  // Make a deep copy of URLResponseHead before passing it cross-thread.
  auto deep_copied_response = response_head->Clone();
  if (response_head->headers) {
    deep_copied_response->headers =
        base::MakeRefCounted<net::HttpResponseHeaders>(
            response_head->headers->raw_headers());
  }

  // Save the original MIME type before any overrides. This is passed to
  // SendExecuteMimeTypeHandlerEvent for handler URL resolution.
  const std::string original_mime_type = response_head->mime_type;

  // Tell the navigation system that a plugin intercepted this response, so
  // it does not trigger a download for unrecognized MIME types. Blink also
  // exempts inline style from CSP on documents committed from such
  // responses; only set this bit on a navigation response whose body is
  // replaced by UA-generated markup.
  response_head->intercepted_by_plugin = true;

  // For generic MIME handlers, override the MIME type to text/html so the
  // renderer parses the template HTML body. Without this, the renderer
  // discards the body for unrecognized MIME types (only MIME types with
  // a registered plugin or supported by the renderer are rendered).
  // The original MIME type is preserved in the deep-copied response passed
  // to the extension via the `TransferrableURLLoader`.
  if (is_for_generic_mime_handler) {
    response_head->mime_type = "text/html";
  }

  // Chrome's PDF Extension does not work properly in the face of a restrictive
  // Content-Security-Policy, and does not currently respect the policy anyway.
  // https://crbug.com/40328564
  // A generic handler's embedder document holds only UA-generated markup, and
  // a response `sandbox` on it would block the handler. So for the PDF
  // extension and for generic handlers, clear the response's CSP except
  // `frame-ancestors`, which `AncestorThrottle` still checks. The deep copy
  // above keeps the original CSP for the handler's stream and the native
  // fallback.
  if ((is_for_generic_mime_handler ||
       extension_id == extension_misc::kPdfExtensionId) &&
      response_head->headers) {
    ClearAllButFrameAncestors(response_head);
  }

  // `client_side_content_decoding_types` must be cleared to prevent the
  // renderer from mistakenly decoding the `payload`.
  response_head->client_side_content_decoding_types.clear();

  auto transferrable_loader = blink::mojom::TransferrableURLLoader::New();
  transferrable_loader->url = GURL(
      extensions::Extension::GetBaseURLFromExtensionId(extension_id).spec() +
      base::Uuid::GenerateRandomV4().AsLowercaseString());
  transferrable_loader->head = std::move(deep_copied_response);
  // This head is only ever installed as a subresource override for the
  // handler's stream fetch, never committed as a document, so the CSP
  // exemption tied to this bit does not apply to it.
  transferrable_loader->head->intercepted_by_plugin = true;

  scoped_refptr<extensions::MimeHandlerBodyCache> body_cache;
  transferrable_loader->url_loader = std::move(original_loader);
  // Buffer the response body in memory while forwarding the bytes to the
  // handler, so a later chrome.mimeHandler.abortAndFallbackToNativeHandler()
  // call can serve the cached bytes instead of fetching the document again.
  // Only a generic handler can abort, and only application/pdf has a native
  // handler to fall back to, so every other response would pay for a buffer
  // nothing can consume. The legacy GuestView path is left on the re-fetch it
  // does today rather than changed alongside this. On forwarding-pipe
  // creation failure the original source handle is returned via
  // `forwarding_pipe`, so the body is never lost.
  if (is_for_generic_mime_handler && original_mime_type == pdf::kPDFMimeType &&
      chrome_pdf::features::IsOopifPdfEnabled()) {
    mojo::ScopedDataPipeConsumerHandle forwarding_pipe;
    body_cache = extensions::MimeHandlerBodyCache::Create(
        std::move(consumer_handle), &forwarding_pipe);
    transferrable_loader->body = std::move(forwarding_pipe);
  } else {
    transferrable_loader->body = std::move(consumer_handle);
  }
  transferrable_loader->url_loader_client = std::move(original_client);

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          &extensions::mime_handlers::SendExecuteMimeTypeHandlerEvent,
          extension_id, stream_id, embedded, frame_tree_node_id_,
          navigation_id_, std::move(transferrable_loader), response_url,
          internal_id, original_mime_type, std::move(body_cache)));

  if (use_oopif_path) {
    // Schedule `ResumeLoad()` for after the SendExecuteMimeTypeHandlerEvent()
    // call, to ensure the work in SendExecuteMimeTypeHandlerEvent() does not
    // race against subsequent network events.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&PluginResponseInterceptorURLLoaderThrottle::ResumeLoad,
                       weak_factory_.GetWeakPtr()));
  }
}

void PluginResponseInterceptorURLLoaderThrottle::ResumeLoad() {
  delegate_->Resume();
}
