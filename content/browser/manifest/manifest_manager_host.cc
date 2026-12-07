// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/manifest/manifest_manager_host.h"

#include <stdint.h>

#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/common/content_client.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/mime_util.h"
#include "net/base/schemeful_site.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/custom_handlers/protocol_handler_utils.h"
#include "third_party/blink/public/common/manifest/manifest_util.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/public/common/security/protocol_handler_security_level.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/blink/public/mojom/manifest/manifest_manager.mojom.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/utf16.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace content {

namespace {

void DispatchManifestNotFound(
    std::vector<ManifestManagerHost::GetManifestCallback> callbacks) {
  for (ManifestManagerHost::GetManifestCallback& callback : callbacks) {
    std::move(callback).Run(
        blink::mojom::ManifestRequestResult::kUnexpectedFailure, GURL(),
        blink::mojom::Manifest::New());
  }
}

std::optional<std::string> MaybeGetBadMessageStringForManifest(
    blink::mojom::ManifestRequestResult result,
    const blink::mojom::Manifest& manifest,
    const url::Origin& document_origin) {
  if (result == blink::mojom::ManifestRequestResult::kSuccess &&
      blink::IsEmptyManifest(manifest)) {
    return "RequestManifest reported success but didn't return a manifest";
  }

  if (!blink::IsEmptyManifest(manifest)) {
    // `start_url`, `id`, and `scope` MUST be populated if the manifest is not
    // empty.
    bool start_url_valid = manifest.start_url.is_valid();
    bool id_valid = manifest.id.is_valid();
    bool scope_valid = manifest.scope.is_valid();
    if (!start_url_valid || !id_valid || !scope_valid) {
      constexpr auto valid_to_string = [](bool b) -> std::string_view {
        return b ? "valid" : "invalid";
      };
      return base::StrCat(
          {"RequestManifest's manifest must "
           "either be empty or populate the "
           "the start_url (",
           valid_to_string(start_url_valid), "), id (",
           valid_to_string(id_valid), "), and scope (",
           valid_to_string(scope_valid), ")."});
    }

    if (!document_origin.IsSameOriginWith(manifest.start_url)) {
      return base::StrCat({"Manifest start_url (" + manifest.start_url.spec() +
                           ") must be same-origin with the document (" +
                           document_origin.Serialize() + ")."});
    }

    if (!document_origin.IsSameOriginWith(manifest.id)) {
      return "Manifest id must be same-origin with the document.";
    }

    if (!document_origin.IsSameOriginWith(manifest.scope)) {
      return "Manifest scope must be same-origin with the document.";
    }

    if (manifest.share_target &&
        !document_origin.IsSameOriginWith(manifest.share_target->action)) {
      return "Manifest share_target must be same-origin with the document.";
    }

    for (const auto& file_handler : manifest.file_handlers) {
      if (!document_origin.IsSameOriginWith(file_handler->action)) {
        return "Manifest file_handlers must be same-origin with the document.";
      }
      for (const auto& [mime_type, extensions] : file_handler->accept) {
        std::string mime_type_utf8 = base::UTF16ToUTF8(mime_type);
        std::string top_level_mime_type;
        if (!net::ParseMimeTypeWithoutParameter(mime_type_utf8,
                                                &top_level_mime_type,
                                                /*subtype=*/nullptr) ||
            !net::IsValidTopLevelMimeType(top_level_mime_type)) {
          return "Manifest file_handlers accept MIME type is invalid.";
        }
        if (extensions.empty()) {
          return "Manifest file_handlers accept extensions list cannot be "
                 "empty.";
        }
        for (const auto& extension : extensions) {
          if (!extension.starts_with(u".") || extension.length() <= 1) {
            return "Manifest file_handlers accept extension must start with a "
                   "'.' and contain at least one extension character.";
          }
          for (size_t i = 0; i < extension.length();) {
            UChar32 c;
            U16_NEXT(extension, i, extension.length(), c);
            // TODO(crbug.com/530303003): This check for control and format
            // characters is duplicated across manifest parsing, IPC validation,
            // and PWA display. Consider consolidating it into a shared helper
            // in //base/strings/string_util.h.
            if (base::IsUnicodeControl(c) || u_charType(c) == U_FORMAT_CHAR) {
              return "Manifest file_handlers accept extension contains invalid "
                     "control or format characters.";
            }
          }
        }
      }
    }

    for (const auto& protocol_handler : manifest.protocol_handlers) {
      if (!document_origin.IsSameOriginWith(protocol_handler->url)) {
        return "Manifest protocol_handlers must be same-origin with the "
               "document.";
      }

      blink::ProtocolHandlerSecurityLevel security_level =
          blink::CommonSchemeRegistry::IsIsolatedAppScheme(
              document_origin.scheme())
              ? blink::ProtocolHandlerSecurityLevel::kIsolatedAppFeatures
              : blink::ProtocolHandlerSecurityLevel::kStrict;
      if (!blink::IsValidCustomHandlerScheme(
              base::UTF16ToUTF8(protocol_handler->protocol), security_level)) {
        return "Manifest protocol_handlers protocol is invalid or restricted "
               "for security level:" +
               base::ToString(security_level);
      }
    }

    if (manifest.note_taking && manifest.note_taking->new_note_url.is_valid() &&
        !document_origin.IsSameOriginWith(manifest.note_taking->new_note_url)) {
      return "Manifest note_taking new_note_url must be same-origin with the "
             "document.";
    }

    if (manifest.lock_screen && manifest.lock_screen->start_url.is_valid() &&
        !document_origin.IsSameOriginWith(manifest.lock_screen->start_url)) {
      return "Manifest lock_screen start_url must be same-origin with the "
             "document.";
    }

    net::SchemefulSite document_site(document_origin);
    for (const auto& migrate_from : manifest.migrate_from) {
      if (!migrate_from->id.is_valid() ||
          !document_site.IsSameSiteWith(migrate_from->id)) {
        return "Manifest migrate_from id must be the same site as the "
               "document.";
      }
      if (migrate_from->install_url) {
        if (!migrate_from->install_url->is_valid()) {
          return "Manifest migrate_from install_url must be valid.";
        }
        if (!document_site.IsSameSiteWith(*migrate_from->install_url)) {
          return "Manifest migrate_from install_url must be the same site as "
                 "the document.";
        }
        if (!url::IsSameOriginWith(migrate_from->id,
                                   *migrate_from->install_url)) {
          return "Manifest migrate_from install_url must be the same origin as "
                 "the id.";
        }
      }
    }

    if (manifest.migrate_to) {
      if (!manifest.migrate_to->id.is_valid() ||
          !document_site.IsSameSiteWith(manifest.migrate_to->id)) {
        return "Manifest migrate_to id must be the same site as the document.";
      }
      if (!manifest.migrate_to->install_url.is_valid()) {
        return "Manifest migrate_to install_url must be valid.";
      }
      if (!document_site.IsSameSiteWith(manifest.migrate_to->install_url)) {
        return "Manifest migrate_to install_url must be the same site as the "
               "document.";
      }
      if (!url::IsSameOriginWith(manifest.migrate_to->id,
                                 manifest.migrate_to->install_url)) {
        return "Manifest migrate_to install_url must be the same origin as "
               "the id.";
      }
    }

    for (const auto& shortcut : manifest.shortcuts) {
      if (!shortcut.url.is_valid()) {
        return "Manifest shortcut urls must be valid.";
      }
      if (!(url::IsSameOriginWith(manifest.scope, shortcut.url) &&
            base::StartsWith(shortcut.url.path(), manifest.scope.path(),
                             base::CompareCase::SENSITIVE))) {
        return "Manifest shortcut urls must be within scope.";
      }
    }

    for (const auto& scope_extension : manifest.scope_extensions) {
      if (scope_extension->origin.opaque()) {
        return "Manifest scope_extensions origin must not be opaque.";
      }
      if (scope_extension->origin.scheme() != url::kHttpsScheme) {
        return "Manifest scope_extensions origin must use the https scheme.";
      }
    }

    for (const auto& icon : manifest.icons) {
      if (!icon.src.is_valid()) {
        return "Manifest icon urls must be valid.";
      }
      if (!icon.src.SchemeIsHTTPOrHTTPS() && !icon.src.SchemeIs("data") &&
          !icon.src.SchemeIs(document_origin.scheme())) {
        return "Manifest icon urls must be http, https, data, or match the "
               "document scheme.";
      }
    }
  }
  return std::nullopt;
}

}  // namespace

ManifestManagerHost::ManifestManagerHost(Page& page)
    : PageUserData<ManifestManagerHost>(page) {}

ManifestManagerHost::~ManifestManagerHost() {
  std::vector<GetManifestCallback> callbacks = ExtractPendingCallbacks();
  if (callbacks.empty()) {
    return;
  }
  // PostTask the pending callbacks so they run outside of this destruction
  // stack frame.
  GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(DispatchManifestNotFound, std::move(callbacks)));
}

void ManifestManagerHost::BindObserver(
    mojo::PendingAssociatedReceiver<blink::mojom::ManifestUrlChangeObserver>
        receiver) {
  manifest_url_change_observer_receiver_.Bind(std::move(receiver));
  manifest_url_change_observer_receiver_.SetFilter(
      static_cast<RenderFrameHostImpl&>(page().GetMainDocument())
          .CreateMessageFilterForAssociatedReceiver(
              blink::mojom::ManifestUrlChangeObserver::Name_));
}

void ManifestManagerHost::GetManifest(GetManifestCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  if (page().GetMainDocument().GetLastCommittedURL().SchemeIs(
          url::kAboutScheme)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback),
                       blink::mojom::ManifestRequestResult::kNoManifestAllowed,
                       GURL(), blink::mojom::Manifest::New()));
    return;
  }
  auto& manifest_manager = GetManifestManager();
  int request_id = callbacks_.Add(
      std::make_unique<GetManifestCallback>(std::move(callback)));
  manifest_manager.RequestManifest(
      base::BindOnce(&ManifestManagerHost::OnRequestManifestResponse,
                     base::Unretained(this), request_id));
}

base::CallbackListSubscription ManifestManagerHost::GetSpecifiedManifest(
    ManifestCallbackList::CallbackType callback) {
  auto result = developer_manifest_callback_list_.Add(std::move(callback));
  if (last_manifest_success_result_.has_value()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &ManifestManagerHost::NotifyOnceSubscriptionsIfSuccessCached,
            weak_factory_.GetWeakPtr()));
  } else {
    MaybeFetchManifestForSubscriptions();
  }
  return result;
}

base::CallbackListSubscription ManifestManagerHost::GetAllSpecifiedManifests(
    AllManifestsCallbackList::CallbackType callback) {
  auto result = all_manifests_callback_list_.Add(callback);
  if (last_manifest_success_result_.has_value()) {
    callback.Run(base::ok(last_manifest_success_result_->Clone()));
  } else {
    MaybeFetchManifestForSubscriptions();
  }
  return result;
}

void ManifestManagerHost::RequestManifestDebugInfo(
    blink::mojom::ManifestManager::RequestManifestDebugInfoCallback callback) {
  if (page().GetMainDocument().GetLastCommittedURL().SchemeIs(
          url::kAboutScheme)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), GURL(),
                                  blink::mojom::Manifest::New(),
                                  blink::mojom::ManifestDebugInfo::New()));
    return;
  }
  GetManifestManager().RequestManifestDebugInfo(std::move(callback));
}

blink::mojom::ManifestManager& ManifestManagerHost::GetManifestManager() {
  if (!manifest_manager_) {
    page().GetMainDocument().GetRemoteInterfaces()->GetInterface(
        manifest_manager_.BindNewPipeAndPassReceiver());
    manifest_manager_.set_disconnect_handler(base::BindOnce(
        &ManifestManagerHost::OnConnectionError, base::Unretained(this)));
  }
  return *manifest_manager_;
}

blink::mojom::ManifestPtr ManifestManagerHost::ValidateAndMaybeOverrideManifest(
    blink::mojom::ManifestRequestResult result,
    blink::mojom::ManifestPtr manifest) {
  // Mojo bindings guarantee that `manifest` isn't null.
  CHECK(manifest);

  auto& document_origin = page().GetMainDocument().GetLastCommittedOrigin();
  if (!blink::IsEmptyManifest(manifest) && document_origin.opaque()) {
    // We should never get a manifest for an opaque origin, unless perhaps due
    // to a race condition. Override to empty and log.
    base::UmaHistogramBoolean("WebApp.Manifest.ForOpaqueOrigin", true);
    DVLOG(1) << "Manifest received for opaque origin with start_url"
             << manifest->start_url.spec();
    return blink::mojom::Manifest::New();
  }

  if (std::optional<std::string> bad_message_error =
          MaybeGetBadMessageStringForManifest(result, *manifest,
                                              document_origin);
      bad_message_error.has_value()) {
    mojo::ReportBadMessage(*bad_message_error);
    return blink::mojom::Manifest::New();
  }
  if (!blink::IsEmptyManifest(manifest)) {
    // The manifest overriding infrastructure does not support empty manifests
    // from errors.
    GetContentClient()->browser()->MaybeOverrideManifest(
        &page().GetMainDocument(), manifest);
  }
  return manifest;
}

void ManifestManagerHost::
    ValidateAndMaybeOverrideManifestForTesting(  // IN-TEST
        blink::mojom::ManifestRequestResult result,
        blink::mojom::ManifestPtr manifest) {
  CHECK_IS_TEST();
  ValidateAndMaybeOverrideManifest(result, std::move(manifest));
}

void ManifestManagerHost::ParseManifestFromString(
    const GURL& document_url,
    const GURL& manifest_url,
    const std::string& manifest_contents,
    ParseManifestCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  if (!document_url.is_valid() || url::Origin::Create(document_url).opaque()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), blink::mojom::Manifest::New()));
    return;
  }
  GetManifestManager().ParseManifestFromString(
      document_url, manifest_url, manifest_contents,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(
              &ManifestManagerHost::OnParseManifestFromStringResponse,
              weak_factory_.GetWeakPtr(), document_url, manifest_url,
              std::move(callback)),
          blink::mojom::ManifestPtr()));
}

void ManifestManagerHost::OnParseManifestFromStringResponse(
    const GURL& document_url,
    const GURL& manifest_url,
    ParseManifestCallback callback,
    blink::mojom::ManifestPtr manifest) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  manifest = ValidateParsedManifestFromString(document_url, manifest_url,
                                              std::move(manifest));
  std::move(callback).Run(std::move(manifest));
}

blink::mojom::ManifestPtr ManifestManagerHost::ValidateParsedManifestFromString(
    const GURL& document_url,
    const GURL& manifest_url,
    blink::mojom::ManifestPtr manifest) {
  if (!manifest || blink::IsEmptyManifest(manifest)) {
    return blink::mojom::Manifest::New();
  }

  if (manifest->manifest_url != manifest_url) {
    mojo::ReportBadMessage("Returned manifest has incorrect manifest URL");
    return blink::mojom::Manifest::New();
  }

  url::Origin document_origin = url::Origin::Create(document_url);
  if (document_origin.opaque()) {
    return blink::mojom::Manifest::New();
  }

  if (std::optional<std::string> bad_message_error =
          MaybeGetBadMessageStringForManifest(
              blink::mojom::ManifestRequestResult::kSuccess, *manifest,
              document_origin);
      bad_message_error.has_value()) {
    mojo::ReportBadMessage(*bad_message_error);
    return blink::mojom::Manifest::New();
  }

  return manifest;
}

blink::mojom::ManifestPtr
ManifestManagerHost::ValidateParsedManifestFromStringForTesting(  // IN-TEST
    const GURL& document_url,
    const GURL& manifest_url,
    blink::mojom::ManifestPtr manifest) {
  CHECK_IS_TEST();
  return ValidateParsedManifestFromString(document_url, manifest_url,
                                          std::move(manifest));
}

std::vector<ManifestManagerHost::GetManifestCallback>
ManifestManagerHost::ExtractPendingCallbacks() {
  std::vector<GetManifestCallback> callbacks;
  for (CallbackMap::iterator it(&callbacks_); !it.IsAtEnd(); it.Advance()) {
    callbacks.push_back(std::move(*it.GetCurrentValue()));
  }
  callbacks_.Clear();
  return callbacks;
}

void ManifestManagerHost::OnConnectionError() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  DispatchManifestNotFound(ExtractPendingCallbacks());
  if (GetForPage(page())) {
    DeleteForPage(page());
  }
}

void ManifestManagerHost::OnRequestManifestResponse(
    int request_id,
    blink::mojom::ManifestRequestResult result,
    const GURL& url,
    blink::mojom::ManifestPtr manifest) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  if (!manifest) {
    if (result == blink::mojom::ManifestRequestResult::kSuccess) {
      mojo::ReportBadMessage(
          "RequestManifest reported success but didn't return a manifest");
      result = blink::mojom::ManifestRequestResult::kUnexpectedFailure;
    }
    // TODO(https://crbug.com/485890278): Temporarily allocate an empty
    // manifest so legacy Page::GetManifest callers continue receiving a
    // non-null empty ManifestPtr until Milestone 7 of
    // components/webapps/_agents/plans/2026-09-18-manifest-validating-type-plan.md
    // migrates Page::GetManifest to std::optional<blink::Manifest>.
    manifest = blink::mojom::Manifest::New();
  } else {
    manifest = ValidateAndMaybeOverrideManifest(result, std::move(manifest));
  }
  auto callback = std::move(*callbacks_.Lookup(request_id));
  callbacks_.Remove(request_id);

  std::move(callback).Run(result, url, std::move(manifest));
}

void ManifestManagerHost::OnRequestManifestAndErrors(
    const GURL& manifest_url_for_fetch,
    base::expected<blink::mojom::ManifestPtr,
                   blink::mojom::RequestManifestErrorPtr> result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  // Reset the information for the current manifest url being fetched if it
  // matches the request that was sent to the ManifestManager, and only process
  // requests for the latest manifest url on the page.
  // This helps filter out stale manifest fetches if the manifest url on the
  // page has changed dynamically.
  if (current_fetching_manifest_url_ != manifest_url_for_fetch) {
    return;
  }

  current_fetching_manifest_url_.reset();
  if (result.has_value()) {
    result = ValidateAndMaybeOverrideManifest(
        blink::mojom::ManifestRequestResult::kSuccess, std::move(*result));
    // Handle BadMessage case with an explicit error state instead of an empty
    // manifest.
    if (blink::IsEmptyManifest(*result)) {
      result = base::unexpected(blink::mojom::RequestManifestError::New(
          blink::mojom::ManifestRequestResult::kUnexpectedFailure,
          std::vector<blink::mojom::ManifestErrorPtr>()));
    } else if ((*result)->manifest_url.is_empty()) {
      // If a manifest URL clearing raced with the request, then a default
      // manifest can be returned. In this case, do not call observers and
      // instead wait for the next manifest URL change to request the manifest
      // again.
      return;
    }
  } else {
    blink::mojom::ManifestRequestResult error_result = result.error()->error;
    if (error_result == blink::mojom::ManifestRequestResult::kSuccess ||
        error_result ==
            blink::mojom::ManifestRequestResult::kNoManifestSpecified) {
      mojo::ReportBadMessage(
          "Manifest result error cannot be a success value.");
      result.error()->error =
          blink::mojom::ManifestRequestResult::kUnexpectedFailure;
    }
  }
  if (result.has_value()) {
    // This Clone COULD be avoided if we cached the full expected result.
    // However - that gets really confusing if we also have it be optional.
    // Since we only care about caching success, it is simpler to clone here,
    // and just cache the success results as an optional.
    last_manifest_success_result_ = result->Clone();
  }
  developer_manifest_callback_list_.Notify(result);
  all_manifests_callback_list_.Notify(result);
}

void ManifestManagerHost::ManifestUrlChanged(const GURL& manifest_url) {
  last_manifest_success_result_ = std::nullopt;
  base::WeakPtr<ManifestManagerHost> weak_this = weak_factory_.GetWeakPtr();
  static_cast<PageImpl&>(page()).UpdateManifestUrl(manifest_url);
  // Updating the manifest URL synchronously notifies WebContentsObservers,
  // which may replace or destroy the Page and this host.
  if (!weak_this) {
    return;
  }
  if (HasManifestSubscriptions()) {
    MaybeFetchManifestForSubscriptions();
  }
}

void ManifestManagerHost::MaybeFetchManifestForSubscriptions() {
  if (page().GetMainDocument().GetLastCommittedURL().SchemeIs(
          url::kAboutScheme)) {
    return;
  }
  bool is_manifest_fetch_in_progress =
      current_fetching_manifest_url_.has_value() &&
      current_fetching_manifest_url_ == page().GetManifestUrl();
  if (!page().GetManifestUrl().has_value() ||
      !page().GetManifestUrl()->is_valid() || is_manifest_fetch_in_progress) {
    return;
  }
  current_fetching_manifest_url_ = page().GetManifestUrl();
  auto& manifest_manager = GetManifestManager();
  manifest_manager.RequestManifestAndErrors(base::BindOnce(
      &ManifestManagerHost::OnRequestManifestAndErrors,
      weak_factory_.GetWeakPtr(), *current_fetching_manifest_url_));
}

void ManifestManagerHost::NotifyOnceSubscriptionsIfSuccessCached() {
  if (last_manifest_success_result_.has_value()) {
    // This Clone COULD be avoided if we cached the full expected result.
    // However - that gets really confusing if we also have it be optional.
    // Since we only care about caching success, it is simpler to clone here,
    // and just cache the success results as an optional.
    base::expected<blink::mojom::ManifestPtr,
                   blink::mojom::RequestManifestErrorPtr>
        result = base::ok(last_manifest_success_result_->Clone());
    developer_manifest_callback_list_.Notify(result);
  }
}

bool ManifestManagerHost::HasManifestSubscriptions() const {
  return !developer_manifest_callback_list_.empty() ||
         !all_manifests_callback_list_.empty();
}

PAGE_USER_DATA_KEY_IMPL(ManifestManagerHost);

// static
PageManifestManager* PageManifestManager::GetOrCreate(Page& page) {
  return ManifestManagerHost::GetOrCreateForPage(page);
}

}  // namespace content
