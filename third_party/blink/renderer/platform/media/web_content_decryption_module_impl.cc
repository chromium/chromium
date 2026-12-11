// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/web_content_decryption_module_impl.h"

#include <utility>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "media/base/cdm_context.h"
#include "media/base/cdm_promise.h"
#include "media/base/content_decryption_module.h"
#include "third_party/blink/public/platform/url_conversion.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/renderer/platform/media/cdm_result_promise.h"
#include "third_party/blink/renderer/platform/media/cdm_session_adapter.h"
#include "third_party/blink/renderer/platform/media/web_content_decryption_module_session_impl.h"
#include "url/origin.h"

namespace blink {

namespace {

const char kCreateSessionSessionTypeUMAName[] = "CreateSession.SessionType";
const char kSetServerCertificateUMAName[] = "SetServerCertificate";
const char kGetStatusForPolicyUMAName[] = "GetStatusForPolicy";

}  // namespace

std::unique_ptr<WebContentDecryptionModuleImpl>
WebContentDecryptionModuleImpl::CreateForTesting(
    scoped_refptr<media::ContentDecryptionModule> cdm,
    const media::CdmConfig& cdm_config,
    media::KeySystems* key_systems) {
  auto adapter = base::MakeRefCounted<CdmSessionAdapter>(cdm_config);
  adapter->SetCdm(std::move(cdm));
  return std::make_unique<WebContentDecryptionModuleImpl>(
      base::PassKey<WebContentDecryptionModuleImpl>(), std::move(adapter),
      key_systems);
}

WebContentDecryptionModuleImpl::WebContentDecryptionModuleImpl(
    base::PassKey<WebEncryptedMediaClientImpl, WebContentDecryptionModuleImpl>,
    scoped_refptr<CdmSessionAdapter> adapter,
    media::KeySystems* key_systems)
    : adapter_(std::move(adapter)), key_systems_(key_systems) {
  DCHECK(key_systems_);
}

WebContentDecryptionModuleImpl::~WebContentDecryptionModuleImpl() = default;

std::unique_ptr<WebContentDecryptionModuleSession>
WebContentDecryptionModuleImpl::CreateSession(
    WebEncryptedMediaSessionType session_type) {
  base::UmaHistogramEnumeration(
      adapter_->GetKeySystemUMAPrefix() + kCreateSessionSessionTypeUMAName,
      session_type);
  return std::make_unique<WebContentDecryptionModuleSessionImpl>(
      adapter_, session_type, key_systems_);
}

void WebContentDecryptionModuleImpl::SetServerCertificate(
    base::span<const uint8_t> server_certificate,
    WebContentDecryptionModuleResult result) {
  DCHECK(server_certificate.data());
  adapter_->SetServerCertificate(base::ToVector(server_certificate),
                                 std::make_unique<CdmResultPromise<>>(
                                     result, adapter_->GetKeySystemUMAPrefix(),
                                     kSetServerCertificateUMAName));
}

void WebContentDecryptionModuleImpl::GetStatusForPolicy(
    const WebString& min_hdcp_version_string,
    WebContentDecryptionModuleResult result) {
  std::optional<media::HdcpVersion> min_hdcp_version = std::nullopt;
  if (min_hdcp_version_string.ContainsOnlyAscii()) {
    min_hdcp_version =
        media::MaybeHdcpVersionFromString(min_hdcp_version_string.Ascii());
  }

  if (!min_hdcp_version.has_value()) {
    result.CompleteWithError(kWebContentDecryptionModuleExceptionTypeError, 0,
                             "Invalid HDCP version");
    return;
  }

  adapter_->GetStatusForPolicy(
      min_hdcp_version.value(),
      std::make_unique<CdmResultPromise<media::CdmKeyInformation::KeyStatus>>(
          result, adapter_->GetKeySystemUMAPrefix(),
          kGetStatusForPolicyUMAName));
}

std::unique_ptr<media::CdmContextRef>
WebContentDecryptionModuleImpl::GetCdmContextRef() {
  return adapter_->GetCdmContextRef();
}

media::CdmConfig WebContentDecryptionModuleImpl::GetCdmConfig() const {
  return adapter_->GetCdmConfig();
}

}  // namespace blink
