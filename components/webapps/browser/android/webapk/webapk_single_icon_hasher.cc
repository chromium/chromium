// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/android/webapk/webapk_single_icon_hasher.h"

#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "components/favicon_base/select_favicon_frames.h"
#include "components/webapps/browser/android/webapps_icon_utils.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/data_url.h"
#include "net/base/network_isolation_key.h"
#include "services/network/public/cpp/ip_address_space_util.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/smhasher/src/src/MurmurHash2.h"
#include "ui/gfx/codec/png_codec.h"

namespace webapps {
namespace {

// The seed to use when taking the murmur2 hash of the icon.
const uint64_t kMurmur2HashSeed = 0;

// Computes Murmur2 hash of |raw_image_data|.
std::string ComputeMurmur2Hash(const std::string& raw_image_data) {
  // WARNING: We are running in the browser process. |raw_image_data| is the
  // image's raw, unsanitized bytes from the web. |raw_image_data| may contain
  // malicious data. Decoding unsanitized bitmap data to an SkBitmap in the
  // browser process is a security bug.
  uint64_t hash = MurmurHash64A(raw_image_data.data(), raw_image_data.size(),
                                kMurmur2HashSeed);
  return base::NumberToString(hash);
}

// Builds a ClientSecurityState used to enforce Local Network Access (LNA) on
// the browser-initiated icon fetch. The icon URLs come from the (untrusted)
// web app manifest, so without a ClientSecurityState the network service would
// allow requests to private/loopback addresses.
//
// If `web_contents` is still alive and its primary main frame is same-origin
// with `request_initiator`, the address space of that frame is used. Otherwise
// the initiator is conservatively treated as public.
//
// The request is not associated with a document that could hold the LNA
// permission or show its prompt, so the policy is set to `kBlock`
// (fail-closed) rather than `kPermissionBlock`. This also blocks local icons
// for public sites that were granted the LNA permission.
network::mojom::ClientSecurityStatePtr BuildClientSecurityState(
    content::WebContents* web_contents,
    const url::Origin& request_initiator) {
  auto state = network::mojom::ClientSecurityState::New();
  state->ip_address_space = network::mojom::IPAddressSpace::kPublic;
  state->is_web_secure_context =
      network::IsOriginPotentiallyTrustworthy(request_initiator);
  state->local_network_access_request_policy =
      network::mojom::LocalNetworkAccessRequestPolicy::kBlock;

  if (!web_contents) {
    return state;
  }
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  if (request_initiator.opaque() ||
      !request_initiator.IsSameOriginWith(rfh->GetLastCommittedOrigin())) {
    return state;
  }

  std::optional<network::CalculateClientAddressSpaceParams> params;
  std::optional<network::mojom::IPAddressSpace> sw_address_space;
  if (const network::mojom::URLResponseHead* response_head =
          rfh->GetLastResponseHead()) {
    if (response_head->was_fetched_via_service_worker &&
        response_head->client_address_space !=
            network::mojom::IPAddressSpace::kUnknown) {
      sw_address_space = response_head->client_address_space;
    }
    params.emplace(sw_address_space, &response_head->remote_endpoint);
  }
  network::mojom::IPAddressSpace frame_address_space =
      network::CalculateClientAddressSpace(rfh->GetLastCommittedURL(), params);
  // Fail closed: if the frame's address space cannot be determined, keep
  // treating the initiator as public.
  if (frame_address_space != network::mojom::IPAddressSpace::kUnknown) {
    state->ip_address_space = frame_address_space;
  }
  return state;
}

}  // anonymous namespace

WebApkSingleIconHasher::WebApkSingleIconHasher(
    base::PassKey<WebApkIconsHasher> pass_key,
    network::mojom::URLLoaderFactory* url_loader_factory,
    base::WeakPtr<content::WebContents> web_contents,
    const url::Origin& request_initiator,
    int timeout_ms,
    WebappIcon* webapk_icon,
    base::OnceClosure callback)
    : icon_(webapk_icon),
      request_initiator_(request_initiator),
      callback_(std::move(callback)) {
  DCHECK(url_loader_factory);

  if (!icon_->url().is_valid()) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback_)));
    return;
  }

  if (icon_->url().SchemeIs(url::kDataScheme)) {
    std::string mime_type, char_set, data;
    if (net::DataURL::Parse(icon_->url(), &mime_type, &char_set, &data) &&
        !data.empty()) {
      icon_->set_hash(ComputeMurmur2Hash(data));
      icon_->SetData(std::move(data));
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback_)));
    return;
  }

  download_timeout_timer_.Start(
      FROM_HERE, base::Milliseconds(timeout_ms),
      base::BindOnce(&WebApkSingleIconHasher::OnDownloadTimedOut,
                     base::Unretained(this)));

  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->trusted_params = network::ResourceRequest::TrustedParams();
  resource_request->trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, request_initiator,
      request_initiator, net::SiteForCookies());
  resource_request->trusted_params->client_security_state =
      BuildClientSecurityState(web_contents.get(), request_initiator);
  resource_request->request_initiator = request_initiator;
  resource_request->url = icon_->url();
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  simple_url_loader_ = network::SimpleURLLoader::Create(
      std::move(resource_request),
      TRAFFIC_ANNOTATION_WITHOUT_PROTO("webapk icon hasher"));
  simple_url_loader_->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      url_loader_factory,
      base::BindOnce(&WebApkSingleIconHasher::OnSimpleLoaderComplete,
                     base::Unretained(this), std::move(web_contents),
                     icon_->GetIdealSizeInPx(), timeout_ms));
}

WebApkSingleIconHasher::~WebApkSingleIconHasher() = default;

void WebApkSingleIconHasher::OnSimpleLoaderComplete(
    base::WeakPtr<content::WebContents> web_contents,
    int ideal_icon_size,
    int timeout_ms,
    std::optional<std::string> response_body) {
  download_timeout_timer_.Stop();

  // Check for non-empty body in case of HTTP 204 (no content) response.
  if (!response_body || response_body->empty()) {
    RunCallbackAndFinish();
    return;
  }

  // TODO(crbug.com/566319139): Ensure WebAPK minting receives padded
  // non-square icon bytes.
  // If the image is png/jpg/jpeg, send the raw data to server to decode,
  // otherwise decode the image using Blink's image decoder.
  auto simple_url_loader = std::move(simple_url_loader_);
  if (simple_url_loader->ResponseInfo() &&
      (simple_url_loader->ResponseInfo()->mime_type == "image/png" ||
       simple_url_loader->ResponseInfo()->mime_type == "image/jpg" ||
       simple_url_loader->ResponseInfo()->mime_type == "image/jpeg")) {
    // WARNING: We are running in the browser process. |*response_body| is the
    // image's raw, unsanitized bytes from the web. |*response_body| may contain
    // malicious data. Decoding unsanitized bitmap data to an SkBitmap in the
    // browser process is a security bug.
    icon_->SetData(std::move(response_body).value());
    icon_->set_hash(ComputeMurmur2Hash(icon_->unsafe_data()));
    RunCallbackAndFinish();
    return;
  }

  if (!web_contents) {
    RunCallbackAndFinish();
    return;
  }

  content::RenderFrameHost* primary_main_frame =
      web_contents->GetPrimaryMainFrame();
  CHECK(primary_main_frame);
  if (request_initiator_.opaque() ||
      !request_initiator_.IsSameOriginWith(
          primary_main_frame->GetLastCommittedOrigin())) {
    RunCallbackAndFinish();
    return;
  }

  download_timeout_timer_.Start(
      FROM_HERE, base::Milliseconds(timeout_ms),
      base::BindOnce(&WebApkSingleIconHasher::OnDownloadTimedOut,
                     base::Unretained(this)));

  const gfx::Size preferred_size(ideal_icon_size, ideal_icon_size);
  web_contents->DownloadImageInFrame(
      primary_main_frame->GetGlobalId(), simple_url_loader->GetFinalURL(),
      /*is_favicon=*/false, preferred_size,
      /*max_bitmap_size=*/std::numeric_limits<int>::max(),
      /*bypass_cache=*/false,
      base::BindOnce(&WebApkSingleIconHasher::OnImageDownloaded,
                     weak_ptr_factory_.GetWeakPtr(), std::move(response_body),
                     ideal_icon_size));
}

void WebApkSingleIconHasher::OnImageDownloaded(
    std::optional<std::string> response_body,
    int ideal_icon_size,
    int id,
    int http_status_code,
    const GURL& url,
    const std::vector<SkBitmap>& bitmaps,
    const std::vector<gfx::Size>& sizes) {
  download_timeout_timer_.Stop();
  if (bitmaps.empty()) {
    RunCallbackAndFinish();
    return;
  }

  std::vector<size_t> best_indices;
  SelectFaviconFrameIndices(sizes, {ideal_icon_size}, &best_indices, nullptr);
  DCHECK_EQ(1u, best_indices.size());
  SetIconDataAndHashFromSkBitmap(icon_, bitmaps[best_indices[0]],
                                 std::move(response_body));

  RunCallbackAndFinish();
}

void WebApkSingleIconHasher::SetIconDataAndHashFromSkBitmap(
    WebappIcon* icon,
    const SkBitmap& bitmap,
    std::optional<std::string> response_body) {
  if (bitmap.drawsNothing()) {
    return;
  }
  std::optional<std::vector<uint8_t>> png_bytes =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, false);
  if (png_bytes) {
    icon->SetData(std::string(base::as_string_view(png_bytes.value())));
  } else {
    icon->SetData(std::string());
  }
  icon->set_hash(ComputeMurmur2Hash(
      std::move(response_body).value_or(icon->unsafe_data())));
}

void WebApkSingleIconHasher::OnDownloadTimedOut() {
  simple_url_loader_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
  RunCallbackAndFinish();
}

void WebApkSingleIconHasher::RunCallbackAndFinish() {
  std::move(callback_).Run();
}

}  // namespace webapps
