// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/network_event_builders.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/i18n/icu_string_conversions.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "content/browser/devtools/devtools_response_store.h"
#include "content/browser/devtools/protocol/network.h"
#include "content/browser/devtools/protocol/network_handler.h"
#include "content/browser/devtools/protocol/protocol.h"
#include "content/browser/devtools/protocol/runtime.h"
#include "content/browser/devtools/protocol/security.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "net/base/host_port_pair.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/load_timing_info.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/ct_policy_status.h"
#include "net/cert/ct_sct_to_string.h"
#include "net/cert/x509_certificate.h"
#include "net/http/alternate_protocol_usage.h"
#include "net/ssl/ssl_cipher_suite_names.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/ssl/ssl_info.h"
#include "net/url_request/referrer_policy.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/blocked_by_response_reason.mojom-shared.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/http_raw_headers.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "services/network/public/mojom/service_worker_router_info.mojom.h"
#include "services/network/public/mojom/trust_tokens.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/loader_constants.h"
#include "third_party/blink/public/common/loader/referrer_utils.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom.h"
#include "third_party/blink/public/mojom/loader/mixed_content.mojom-shared.h"
#include "third_party/blink/public/platform/resource_request_blocked_reason.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/parser_handler.h"
#include "third_party/inspector_protocol/crdtp/span.h"
#include "third_party/inspector_protocol/crdtp/status.h"
#include "url/gurl.h"

namespace content::protocol {

namespace {

Network::CertificateTransparencyCompliance SerializeCTPolicyCompliance(
    net::ct::CTPolicyCompliance ct_compliance) {
  switch (ct_compliance) {
    case net::ct::CTPolicyCompliance::CT_POLICY_COMPLIES_VIA_SCTS:
      return Network::CertificateTransparencyComplianceEnum::Compliant;
    case net::ct::CTPolicyCompliance::CT_POLICY_NOT_ENOUGH_SCTS:
    case net::ct::CTPolicyCompliance::CT_POLICY_NOT_DIVERSE_SCTS:
      return Network::CertificateTransparencyComplianceEnum::NotCompliant;
    case net::ct::CTPolicyCompliance::CT_POLICY_BUILD_NOT_TIMELY:
    case net::ct::CTPolicyCompliance::
        CT_POLICY_COMPLIANCE_DETAILS_NOT_AVAILABLE:
      return Network::CertificateTransparencyComplianceEnum::Unknown;
    case net::ct::CTPolicyCompliance::CT_POLICY_COUNT:
      NOTREACHED();
  }
  NOTREACHED();
}

String BuildServiceWorkerRouterSourceType(
    const network::mojom::ServiceWorkerRouterSourceType& type) {
  switch (type) {
    case network::mojom::ServiceWorkerRouterSourceType::kNetwork:
      return protocol::Network::ServiceWorkerRouterSourceEnum::Network;
    case network::mojom::ServiceWorkerRouterSourceType::
        kRaceNetworkAndFetchEvent:
      return protocol::Network::ServiceWorkerRouterSourceEnum::
          RaceNetworkAndFetchHandler;
    case network::mojom::ServiceWorkerRouterSourceType::kFetchEvent:
      return protocol::Network::ServiceWorkerRouterSourceEnum::FetchEvent;
    case network::mojom::ServiceWorkerRouterSourceType::kCache:
      return protocol::Network::ServiceWorkerRouterSourceEnum::Cache;
    case network::mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndCache:
      return protocol::Network::ServiceWorkerRouterSourceEnum::
          RaceNetworkAndCache;
  }
}

String blockedReason(blink::ResourceRequestBlockedReason reason) {
  switch (reason) {
    case blink::ResourceRequestBlockedReason::kCSP:
      return protocol::Network::BlockedReasonEnum::Csp;
    case blink::ResourceRequestBlockedReason::kMixedContent:
      return protocol::Network::BlockedReasonEnum::MixedContent;
    case blink::ResourceRequestBlockedReason::kOrigin:
      return protocol::Network::BlockedReasonEnum::Origin;
    case blink::ResourceRequestBlockedReason::kInspector:
      return protocol::Network::BlockedReasonEnum::Inspector;
    case blink::ResourceRequestBlockedReason::kIntegrity:
      return protocol::Network::BlockedReasonEnum::Integrity;
    case blink::ResourceRequestBlockedReason::kSubresourceFilter:
      return protocol::Network::BlockedReasonEnum::SubresourceFilter;
    case blink::ResourceRequestBlockedReason::kContentType:
      return protocol::Network::BlockedReasonEnum::ContentType;
    case blink::ResourceRequestBlockedReason::kOther:
      return protocol::Network::BlockedReasonEnum::Other;
    case blink::ResourceRequestBlockedReason::kCoepFrameResourceNeedsCoepHeader:
      return protocol::Network::BlockedReasonEnum::
          CoepFrameResourceNeedsCoepHeader;
    case blink::ResourceRequestBlockedReason::
        kCoopSandboxedIFrameCannotNavigateToCoopPage:
      return protocol::Network::BlockedReasonEnum::
          CoopSandboxedIframeCannotNavigateToCoopPage;
    case blink::ResourceRequestBlockedReason::kCorpNotSameOrigin:
      return protocol::Network::BlockedReasonEnum::CorpNotSameOrigin;
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoep:
      return protocol::Network::BlockedReasonEnum::
          CorpNotSameOriginAfterDefaultedToSameOriginByCoep;
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByDip:
      return protocol::Network::BlockedReasonEnum::
          CorpNotSameOriginAfterDefaultedToSameOriginByDip;
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip:
      return protocol::Network::BlockedReasonEnum::
          CorpNotSameOriginAfterDefaultedToSameOriginByCoep;
    case blink::ResourceRequestBlockedReason::kCorpNotSameSite:
      return protocol::Network::BlockedReasonEnum::CorpNotSameSite;
    case blink::ResourceRequestBlockedReason::kSRIMessageSignatureMismatch:
      return protocol::Network::BlockedReasonEnum::SriMessageSignatureMismatch;
    case blink::ResourceRequestBlockedReason::kConversionRequest:
      // This is actually never reached, as the conversion request
      // is marked as successful and no blocking reason is reported.
      NOTREACHED();
  }
  NOTREACHED();
}

String GetTrustTokenRefreshPolicy(
    network::mojom::TrustTokenRefreshPolicy policy) {
  switch (policy) {
    case network::mojom::TrustTokenRefreshPolicy::kUseCached:
      return protocol::Network::TrustTokenParams::RefreshPolicyEnum::UseCached;
    case network::mojom::TrustTokenRefreshPolicy::kRefresh:
      return protocol::Network::TrustTokenParams::RefreshPolicyEnum::Refresh;
  }
}

// Returns the Blink reason for `reason`. The two enums have the same reasons.
std::optional<blink::ResourceRequestBlockedReason>
ToResourceRequestBlockedReason(network::mojom::BlockedByResponseReason reason) {
  switch (reason) {
    case network::mojom::BlockedByResponseReason::
        kCoepFrameResourceNeedsCoepHeader:
      return blink::ResourceRequestBlockedReason::
          kCoepFrameResourceNeedsCoepHeader;
    case network::mojom::BlockedByResponseReason::
        kCoopSandboxedIFrameCannotNavigateToCoopPage:
      return blink::ResourceRequestBlockedReason::
          kCoopSandboxedIFrameCannotNavigateToCoopPage;
    case network::mojom::BlockedByResponseReason::kCorpNotSameOrigin:
      return blink::ResourceRequestBlockedReason::kCorpNotSameOrigin;
    case network::mojom::BlockedByResponseReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoep:
      return blink::ResourceRequestBlockedReason::
          kCorpNotSameOriginAfterDefaultedToSameOriginByCoep;
    case network::mojom::BlockedByResponseReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByDip:
      return blink::ResourceRequestBlockedReason::
          kCorpNotSameOriginAfterDefaultedToSameOriginByDip;
    case network::mojom::BlockedByResponseReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip:
      return blink::ResourceRequestBlockedReason::
          kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip;
    case network::mojom::BlockedByResponseReason::kCorpNotSameSite:
      return blink::ResourceRequestBlockedReason::kCorpNotSameSite;
    case network::mojom::BlockedByResponseReason::kSRIMessageSignatureMismatch:
      return blink::ResourceRequestBlockedReason::kSRIMessageSignatureMismatch;
  }
  return std::nullopt;
}

// Returns the reason that blink::ResourceError::GetResourceRequestBlockedReason
// returns for `status`. Blink reads an extended error code as a reason only
// when the code is not larger than kMax. A larger code is a reason of the
// embedder (see content::ResourceRequestBlockedReason).
std::optional<blink::ResourceRequestBlockedReason> GetBlinkBlockedReason(
    const network::URLLoaderCompletionStatus& status) {
  if (status.blocked_by_response_reason) {
    return ToResourceRequestBlockedReason(*status.blocked_by_response_reason);
  }
  if (status.extended_error_code >= 0 &&
      status.extended_error_code <=
          static_cast<int>(blink::ResourceRequestBlockedReason::kMax)) {
    return static_cast<blink::ResourceRequestBlockedReason>(
        status.extended_error_code);
  }
  return std::nullopt;
}

// Returns the text that Blink adds to the name of the error for `reason`, or
// null when Blink adds no text.
const char* GetBlockedReasonSuffix(blink::ResourceRequestBlockedReason reason) {
  switch (reason) {
    case blink::ResourceRequestBlockedReason::kOther:
      return nullptr;
    case blink::ResourceRequestBlockedReason::kCSP:
      return "CSP";
    case blink::ResourceRequestBlockedReason::kMixedContent:
      return "MixedContent";
    case blink::ResourceRequestBlockedReason::kOrigin:
      return "Origin";
    case blink::ResourceRequestBlockedReason::kInspector:
      return "Inspector";
    case blink::ResourceRequestBlockedReason::kIntegrity:
      return "Integrity";
    case blink::ResourceRequestBlockedReason::kSubresourceFilter:
      return "SubresourceFilter";
    case blink::ResourceRequestBlockedReason::kContentType:
      return "ContentType";
    case blink::ResourceRequestBlockedReason::kCoepFrameResourceNeedsCoepHeader:
      return "ResponseNeedsCrossOriginEmbedderPolicy";
    case blink::ResourceRequestBlockedReason::
        kCoopSandboxedIFrameCannotNavigateToCoopPage:
      return "SandboxedIFrameCannotNavigateToOriginIsolatedPage";
    case blink::ResourceRequestBlockedReason::kCorpNotSameOrigin:
      return "NotSameOrigin";
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoep:
      return "NotSameOriginAfterDefaultedToSameOriginByCoep";
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByDip:
      return "NotSameOriginAfterDefaultedToSameOriginByDip";
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip:
      return "NotSameOriginAfterDefaultedToSameOriginByCoepAndDip";
    case blink::ResourceRequestBlockedReason::kCorpNotSameSite:
      return "NotSameSite";
    case blink::ResourceRequestBlockedReason::kConversionRequest:
      return "ConversionRequest";
    case blink::ResourceRequestBlockedReason::kSRIMessageSignatureMismatch:
      return "SRIMessageSignatureMismatch";
  }
  return nullptr;
}

// Validates the CBOR bytes of a renderer report.
// 1. Rejects 8-bit strings that are not UTF-8 (the CDP deserializer copies
//    STRING8 bytes as they are).
// 2. Limits container nesting depth below crdtp's CBOR stack limit (300),
//    because the browser wraps the value inside notification -> params ->
//    initiator -> stack (+3 levels) before converting CBOR to JSON.
class RendererCborChecker : public crdtp::ParserHandler {
 public:
  // Leaves headroom for the outer CDP notification envelope.
  static constexpr int kMaxNestingDepth = 250;

  // Returns true when the bytes are valid CBOR within the depth limit and
  // each 8-bit string is UTF-8.
  bool ok() const { return ok_; }

  // crdtp::ParserHandler:
  void HandleMapBegin() override { EnterContainer(); }
  void HandleMapEnd() override { LeaveContainer(); }
  void HandleArrayBegin() override { EnterContainer(); }
  void HandleArrayEnd() override { LeaveContainer(); }
  void HandleString8(crdtp::span<uint8_t> chars) override {
    ok_ = ok_ && base::IsStringUTF8AllowingNoncharacters(
                     base::as_string_view(base::span(chars)));
  }
  void HandleString16(crdtp::span<uint16_t> chars) override {}
  void HandleBinary(crdtp::span<uint8_t> bytes) override {}
  void HandleDouble(double value) override {}
  void HandleInt32(int32_t value) override {}
  void HandleBool(bool value) override {}
  void HandleNull() override {}
  void HandleError(crdtp::Status error) override { ok_ = false; }

 private:
  void EnterContainer() {
    ++depth_;
    if (depth_ > kMaxNestingDepth) {
      ok_ = false;
    }
  }
  void LeaveContainer() {
    if (depth_ > 0) {
      --depth_;
    }
  }

  int depth_ = 0;
  bool ok_ = true;
};

// Reads a CDP object of type T from the CBOR bytes of a renderer report.
// Returns null when the bytes are empty, when they are not the CBOR of a T,
// when the nesting depth exceeds RendererCborChecker::kMaxNestingDepth, or
// when a string in them is not UTF-8. `cbor` is a copy of the bytes: the
// renderer can change a shared memory buffer.
template <typename T>
std::unique_ptr<T> ReadRendererCbor(std::vector<uint8_t> cbor) {
  if (cbor.empty()) {
    return nullptr;
  }
  RendererCborChecker checker;
  crdtp::cbor::ParseCBOR(crdtp::span<uint8_t>(cbor), &checker);
  if (!checker.ok()) {
    return nullptr;
  }
  // T::FromBinary() does not report an error, so use ReadFrom().
  auto result = T::ReadFrom(std::move(cbor));
  if (!result.ok()) {
    return nullptr;
  }
  return std::move(result).value();
}

// Returns the CDP Security.MixedContentType for `type`, as
// MixedContentTypeForContextType() in inspector_network_agent.cc does.
String BuildMixedContentTypeFromRenderer(
    blink::mojom::MixedContentContextType type) {
  switch (type) {
    case blink::mojom::MixedContentContextType::kNotMixedContent:
      return Security::MixedContentTypeEnum::None;
    case blink::mojom::MixedContentContextType::kBlockable:
      return Security::MixedContentTypeEnum::Blockable;
    case blink::mojom::MixedContentContextType::kOptionallyBlockable:
    case blink::mojom::MixedContentContextType::kShouldBeBlockable:
      return Security::MixedContentTypeEnum::OptionallyBlockable;
  }
  return Security::MixedContentTypeEnum::None;
}

std::unique_ptr<Network::AdProvenance> BuildAdProvenanceFromRenderer(
    const blink::mojom::DevToolsRendererAdProvenance& provenance) {
  auto result = Network::AdProvenance::Create().Build();
  if (provenance.filterlist_rule) {
    result->SetFilterlistRule(
        SanitizeRendererString(*provenance.filterlist_rule));
  }
  if (provenance.ad_script_ancestry) {
    const auto& ancestry = *provenance.ad_script_ancestry;
    auto chain =
        std::make_unique<protocol::Array<Network::AdScriptIdentifier>>();
    for (const auto& script : ancestry.ancestry_chain) {
      chain->push_back(
          Network::AdScriptIdentifier::Create()
              .SetScriptId(SanitizeRendererString(script->script_id))
              .SetDebuggerId(SanitizeRendererString(script->debugger_id))
              .SetName(SanitizeRendererString(script->name))
              .Build());
    }
    auto protocol_ancestry = Network::AdAncestry::Create()
                                 .SetAncestryChain(std::move(chain))
                                 .Build();
    if (ancestry.root_script_filterlist_rule) {
      protocol_ancestry->SetRootScriptFilterlistRule(
          SanitizeRendererString(*ancestry.root_script_filterlist_rule));
    }
    result->SetAdScriptAncestry(std::move(protocol_ancestry));
  }
  return result;
}

std::unique_ptr<base::DictValue> BuildHeadersFromRenderer(
    const std::vector<network::mojom::HttpRawHeaderPairPtr>& headers) {
  auto headers_dict = std::make_unique<base::DictValue>();
  for (const auto& header : headers) {
    headers_dict->Set(SanitizeRendererString(header->key),
                      SanitizeRendererString(header->value));
  }
  return headers_dict;
}

// Builds the CDP timing from the timing of a renderer report. The result is
// the same as the result of BuildObjectForTiming() in
// inspector_network_agent.cc. GetTiming() is different: it does not report
// the service worker start times, it reports the push times relative to the
// request, and it needs the end of the headers.
std::unique_ptr<Network::ResourceTiming> BuildTimingFromRenderer(
    const net::LoadTimingInfo& load_timing) {
  const base::TimeTicks start = load_timing.request_start;
  auto timing =
      Network::ResourceTiming::Create()
          .SetRequestTime(start.since_origin().InSecondsF())
          .SetProxyStart(timeDelta(load_timing.proxy_resolve_start, start))
          .SetProxyEnd(timeDelta(load_timing.proxy_resolve_end, start))
          .SetDnsStart(
              timeDelta(load_timing.connect_timing.domain_lookup_start, start))
          .SetDnsEnd(
              timeDelta(load_timing.connect_timing.domain_lookup_end, start))
          .SetConnectStart(
              timeDelta(load_timing.connect_timing.connect_start, start))
          .SetConnectEnd(
              timeDelta(load_timing.connect_timing.connect_end, start))
          .SetSslStart(timeDelta(load_timing.connect_timing.ssl_start, start))
          .SetSslEnd(timeDelta(load_timing.connect_timing.ssl_end, start))
          .SetWorkerStart(
              timeDelta(load_timing.service_worker_start_time, start))
          .SetWorkerReady(
              timeDelta(load_timing.service_worker_ready_time, start))
          .SetWorkerFetchStart(
              timeDelta(load_timing.service_worker_fetch_start, start))
          .SetWorkerRespondWithSettled(
              timeDelta(load_timing.service_worker_respond_with_settled, start))
          .SetSendStart(timeDelta(load_timing.send_start, start))
          .SetSendEnd(timeDelta(load_timing.send_end, start))
          .SetPushStart(load_timing.push_start.since_origin().InSecondsF())
          .SetPushEnd(load_timing.push_end.since_origin().InSecondsF())
          .SetReceiveHeadersStart(
              timeDelta(load_timing.receive_headers_start, start))
          .SetReceiveHeadersEnd(
              timeDelta(load_timing.receive_headers_end, start))
          .Build();
  if (base::FeatureList::IsEnabled(
          blink::features::kServiceWorkerStaticRouterTimingInfo)) {
    if (!load_timing.service_worker_router_evaluation_start.is_null()) {
      timing->SetWorkerRouterEvaluationStart(
          timeDelta(load_timing.service_worker_router_evaluation_start, start));
    }
    if (!load_timing.service_worker_cache_lookup_start.is_null()) {
      timing->SetWorkerCacheLookupStart(
          timeDelta(load_timing.service_worker_cache_lookup_start, start));
    }
  }
  return timing;
}

}  // namespace

String resourcePriority(net::RequestPriority priority) {
  switch (priority) {
    case net::MINIMUM_PRIORITY:
    case net::IDLE:
      return Network::ResourcePriorityEnum::VeryLow;
    case net::LOWEST:
      return Network::ResourcePriorityEnum::Low;
    case net::LOW:
      return Network::ResourcePriorityEnum::Medium;
    case net::MEDIUM:
      return Network::ResourcePriorityEnum::High;
    case net::HIGHEST:
      return Network::ResourcePriorityEnum::VeryHigh;
  }
  NOTREACHED();
}

String referrerPolicy(network::mojom::ReferrerPolicy referrer_policy) {
  switch (referrer_policy) {
    case network::mojom::ReferrerPolicy::kAlways:
      return Network::Request::ReferrerPolicyEnum::UnsafeUrl;
    case network::mojom::ReferrerPolicy::kDefault:
      return referrerPolicy(blink::ReferrerUtils::NetToMojoReferrerPolicy(
          blink::ReferrerUtils::GetDefaultNetReferrerPolicy()));
    case network::mojom::ReferrerPolicy::kNoReferrerWhenDowngrade:
      return Network::Request::ReferrerPolicyEnum::NoReferrerWhenDowngrade;
    case network::mojom::ReferrerPolicy::kNever:
      return Network::Request::ReferrerPolicyEnum::NoReferrer;
    case network::mojom::ReferrerPolicy::kOrigin:
      return Network::Request::ReferrerPolicyEnum::Origin;
    case network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin:
      return Network::Request::ReferrerPolicyEnum::OriginWhenCrossOrigin;
    case network::mojom::ReferrerPolicy::kSameOrigin:
      return Network::Request::ReferrerPolicyEnum::SameOrigin;
    case network::mojom::ReferrerPolicy::kStrictOrigin:
      return Network::Request::ReferrerPolicyEnum::StrictOrigin;
    case network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin:
      return Network::Request::ReferrerPolicyEnum::StrictOriginWhenCrossOrigin;
  }
  NOTREACHED();
}

String referrerPolicy(net::ReferrerPolicy referrer_policy) {
  return referrerPolicy(
      blink::ReferrerUtils::NetToMojoReferrerPolicy(referrer_policy));
}

String securityState(const GURL& url, const net::CertStatus& cert_status) {
  if (!url.SchemeIsCryptographic()) {
    // Some origins are considered secure even though they're not cryptographic,
    // so treat them as secure in the UI.
    if (network::IsUrlPotentiallyTrustworthy(url)) {
      return Security::SecurityStateEnum::Secure;
    }
    return Security::SecurityStateEnum::Insecure;
  }
  if (net::IsCertStatusError(cert_status)) {
    return Security::SecurityStateEnum::Insecure;
  }
  return Security::SecurityStateEnum::Secure;
}

double timeDelta(base::TimeTicks time,
                 base::TimeTicks start,
                 double invalid_value) {
  return time.is_null() ? invalid_value : (time - start).InMillisecondsF();
}

std::unique_ptr<protocol::Network::SecurityDetails> BuildSecurityDetails(
    const net::SSLInfo& ssl_info) {
  // This function should be kept in sync with the corresponding function in
  // inspector_network_agent.cc in //third_party/blink.
  if (!ssl_info.cert) {
    return nullptr;
  }
  auto signed_certificate_timestamp_list =
      std::make_unique<protocol::Array<Network::SignedCertificateTimestamp>>();
  for (auto const& sct : ssl_info.signed_certificate_timestamps) {
    std::unique_ptr<protocol::Network::SignedCertificateTimestamp>
        signed_certificate_timestamp =
            Network::SignedCertificateTimestamp::Create()
                .SetStatus(net::ct::StatusToString(sct.status))
                .SetOrigin(net::ct::OriginToString(sct.sct->origin))
                .SetLogDescription(sct.sct->log_description)
                .SetLogId(base::HexEncode(sct.sct->log_id))
                .SetTimestamp((sct.sct->timestamp - base::Time::UnixEpoch())
                                  .InMillisecondsF())
                .SetHashAlgorithm(net::ct::HashAlgorithmToString(
                    sct.sct->signature.signature_scheme))
                .SetSignatureAlgorithm(net::ct::SignatureAlgorithmToString(
                    sct.sct->signature.signature_scheme))
                .SetSignatureData(
                    base::HexEncode(sct.sct->signature.signature_data))
                .Build();
    signed_certificate_timestamp_list->emplace_back(
        std::move(signed_certificate_timestamp));
  }
  std::vector<std::string> san_dns;
  std::vector<std::string> san_ip;
  ssl_info.cert->GetSubjectAltName(&san_dns, &san_ip);
  auto san_list = std::make_unique<protocol::Array<String>>(std::move(san_dns));
  for (const std::string& san : san_ip) {
    san_list->emplace_back(net::IPAddress(base::as_byte_span(san)).ToString());
  }

  const char* protocol = "";
  const char* key_exchange = "";
  const char* cipher = "";
  const char* mac = nullptr;

  int ssl_version =
      net::SSLConnectionStatusToVersion(ssl_info.connection_status);

  if (ssl_info.connection_status) {
    net::SSLVersionToString(&protocol, ssl_version);

    bool is_aead;
    bool is_tls13;
    uint16_t cipher_suite =
        net::SSLConnectionStatusToCipherSuite(ssl_info.connection_status);
    net::SSLCipherSuiteToStrings(&key_exchange, &cipher, &mac, &is_aead,
                                 &is_tls13, cipher_suite);
    if (key_exchange == nullptr) {
      DCHECK(is_tls13);
      key_exchange = "";
    }
  }

  std::unique_ptr<protocol::Network::SecurityDetails> security_details =
      protocol::Network::SecurityDetails::Create()
          .SetProtocol(protocol)
          .SetKeyExchange(key_exchange)
          .SetCipher(cipher)
          .SetSubjectName(ssl_info.cert->subject().common_name)
          .SetSanList(std::move(san_list))
          .SetIssuer(ssl_info.cert->issuer().common_name)
          .SetValidFrom(ssl_info.cert->valid_start().InSecondsFSinceUnixEpoch())
          .SetValidTo(ssl_info.cert->valid_expiry().InSecondsFSinceUnixEpoch())
          .SetCertificateId(0)  // Keep this in protocol for compatibility.
          .SetSignedCertificateTimestampList(
              std::move(signed_certificate_timestamp_list))
          .SetCertificateTransparencyCompliance(
              SerializeCTPolicyCompliance(ssl_info.ct_policy_compliance))
          .SetEncryptedClientHello(ssl_info.encrypted_client_hello)
          .Build();

  if (ssl_info.key_exchange_group != 0) {
    const char* key_exchange_group =
        SSL_get_curve_name(ssl_info.key_exchange_group);
    if (key_exchange_group) {
      security_details->SetKeyExchangeGroup(key_exchange_group);
    }
  }
  if (mac) {
    security_details->SetMac(mac);
  }
  if (ssl_info.peer_signature_algorithm != 0) {
    security_details->SetServerSignatureAlgorithm(
        ssl_info.peer_signature_algorithm);
  }

  return security_details;
}

String BuildServiceWorkerResponseSource(
    network::mojom::FetchResponseSource source) {
  switch (source) {
    case network::mojom::FetchResponseSource::kCacheStorage:
      return protocol::Network::ServiceWorkerResponseSourceEnum::CacheStorage;
    case network::mojom::FetchResponseSource::kHttpCache:
      return protocol::Network::ServiceWorkerResponseSourceEnum::HttpCache;
    case network::mojom::FetchResponseSource::kNetwork:
      return protocol::Network::ServiceWorkerResponseSourceEnum::Network;
    case network::mojom::FetchResponseSource::kUnspecified:
      return protocol::Network::ServiceWorkerResponseSourceEnum::FallbackCode;
  }
}

std::unique_ptr<protocol::Network::ServiceWorkerRouterInfo>
BuildServiceWorkerRouterInfo(
    const network::mojom::ServiceWorkerRouterInfo& info) {
  auto result = protocol::Network::ServiceWorkerRouterInfo::Create().Build();
  if (info.rule_id_matched) {
    result->SetRuleIdMatched(*info.rule_id_matched);
  }
  if (info.matched_source_type) {
    result->SetMatchedSourceType(
        BuildServiceWorkerRouterSourceType(*info.matched_source_type));
  }
  if (info.actual_source_type) {
    result->SetActualSourceType(
        BuildServiceWorkerRouterSourceType(*info.actual_source_type));
  }
  return result;
}

String AlternateProtocolUsageToString(
    net::AlternateProtocolUsage alternate_protocol_usage) {
  switch (alternate_protocol_usage) {
    case net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_NO_RACE:
      return protocol::Network::AlternateProtocolUsageEnum::
          AlternativeJobWonWithoutRace;
    case net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_WON_RACE:
      return protocol::Network::AlternateProtocolUsageEnum::
          AlternativeJobWonRace;
    case net::AlternateProtocolUsage::
        ALTERNATE_PROTOCOL_USAGE_MAIN_JOB_WON_RACE:
      return protocol::Network::AlternateProtocolUsageEnum::MainJobWonRace;
    case net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_MAPPING_MISSING:
      return protocol::Network::AlternateProtocolUsageEnum::MappingMissing;
    case net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_BROKEN:
      return protocol::Network::AlternateProtocolUsageEnum::Broken;
    case net::AlternateProtocolUsage::
        ALTERNATE_PROTOCOL_USAGE_DNS_ALPN_H3_JOB_WON_WITHOUT_RACE:
      return protocol::Network::AlternateProtocolUsageEnum::
          DnsAlpnH3JobWonWithoutRace;
    case net::AlternateProtocolUsage::
        ALTERNATE_PROTOCOL_USAGE_DNS_ALPN_H3_JOB_WON_RACE:
      return protocol::Network::AlternateProtocolUsageEnum::DnsAlpnH3JobWonRace;
    case net::AlternateProtocolUsage::
        ALTERNATE_PROTOCOL_USAGE_UNSPECIFIED_REASON:
      return protocol::Network::AlternateProtocolUsageEnum::UnspecifiedReason;
    case net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_MAX:
      return protocol::Network::AlternateProtocolUsageEnum::UnspecifiedReason;
  }
  return protocol::Network::AlternateProtocolUsageEnum::UnspecifiedReason;
}

std::optional<String> GetBlockedReasonFor(
    const network::URLLoaderCompletionStatus& status) {
  if (status.blocked_by_response_reason) {
    switch (*status.blocked_by_response_reason) {
      case network::mojom::BlockedByResponseReason::
          kCoepFrameResourceNeedsCoepHeader:
        return {protocol::Network::BlockedReasonEnum::
                    CoepFrameResourceNeedsCoepHeader};
      case network::mojom::BlockedByResponseReason::
          kCoopSandboxedIFrameCannotNavigateToCoopPage:
        return {protocol::Network::BlockedReasonEnum::
                    CoopSandboxedIframeCannotNavigateToCoopPage};
      case network::mojom::BlockedByResponseReason::
          kCorpNotSameOriginAfterDefaultedToSameOriginByCoep:
        return {protocol::Network::BlockedReasonEnum::
                    CorpNotSameOriginAfterDefaultedToSameOriginByCoep};
      case network::mojom::BlockedByResponseReason::
          kCorpNotSameOriginAfterDefaultedToSameOriginByDip:
        return {protocol::Network::BlockedReasonEnum::
                    CorpNotSameOriginAfterDefaultedToSameOriginByDip};
      case network::mojom::BlockedByResponseReason::
          kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip:
        return {protocol::Network::BlockedReasonEnum::
                    CorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip};
      case network::mojom::BlockedByResponseReason::kCorpNotSameOrigin:
        return {protocol::Network::BlockedReasonEnum::CorpNotSameOrigin};
      case network::mojom::BlockedByResponseReason::kCorpNotSameSite:
        return {protocol::Network::BlockedReasonEnum::CorpNotSameSite};
      case network::mojom::BlockedByResponseReason::
          kSRIMessageSignatureMismatch:
        return {
            protocol::Network::BlockedReasonEnum::SriMessageSignatureMismatch};
    }
    NOTREACHED();
  }
  if (status.error_code != net::ERR_BLOCKED_BY_CLIENT &&
      status.error_code != net::ERR_BLOCKED_BY_RESPONSE) {
    return std::nullopt;
  }

  if (status.extended_error_code <=
      static_cast<int>(blink::ResourceRequestBlockedReason::kMax)) {
    return blockedReason(static_cast<blink::ResourceRequestBlockedReason>(
        status.extended_error_code));
  }

  // TODO(karandeepb): Embedder would know how to interpret the
  // `status.extended_error_code` in this case. For now just return Other.
  return {protocol::Network::BlockedReasonEnum::Other};
}

String GetTrustTokenOperationType(
    network::mojom::TrustTokenOperationType operation) {
  switch (operation) {
    case network::mojom::TrustTokenOperationType::kIssuance:
      return protocol::Network::TrustTokenOperationTypeEnum::Issuance;
    case network::mojom::TrustTokenOperationType::kRedemption:
      return protocol::Network::TrustTokenOperationTypeEnum::Redemption;
    case network::mojom::TrustTokenOperationType::kSigning:
      return protocol::Network::TrustTokenOperationTypeEnum::Signing;
  }
}

std::unique_ptr<protocol::Network::TrustTokenParams> BuildTrustTokenParams(
    const network::mojom::TrustTokenParams& params) {
  auto protocol_params =
      protocol::Network::TrustTokenParams::Create()
          .SetOperation(GetTrustTokenOperationType(params.operation))
          .SetRefreshPolicy(GetTrustTokenRefreshPolicy(params.refresh_policy))
          .Build();

  if (!params.issuers.empty()) {
    auto issuers = std::make_unique<protocol::Array<protocol::String>>();
    for (const auto& issuer : params.issuers) {
      issuers->push_back(issuer.Serialize());
    }
    protocol_params->SetIssuers(std::move(issuers));
  }

  return protocol_params;
}

std::string SanitizeRendererString(const std::string& value) {
  if (base::IsStringUTF8AllowingNoncharacters(value)) {
    return value;
  }
  std::string utf8;
  if (base::ConvertToUtf8AndNormalize(value, base::kCodepageLatin1, &utf8)) {
    return utf8;
  }
  return std::string();
}

std::optional<std::string> SanitizeRendererString(
    const std::optional<std::string>& value) {
  if (!value) {
    return std::nullopt;
  }
  return SanitizeRendererString(*value);
}

std::string BuildErrorTextLikeBlink(
    const network::URLLoaderCompletionStatus& status) {
  if (!net::IsOkOrDefinedError(status.error_code)) {
    // The code comes from a renderer. net::ErrorToString() does not accept a
    // code that is not in the list of errors.
    return "net::ERR_<unknown>";
  }
  if (status.error_code == net::ERR_TEMPORARILY_THROTTLED) {
    return blink::kThrottledErrorDescription;
  }
  if (status.error_code != net::ERR_BLOCKED_BY_CLIENT &&
      status.error_code != net::ERR_BLOCKED_BY_RESPONSE) {
    return net::ExtendedErrorToString(status.error_code,
                                      status.extended_error_code);
  }
  std::string text = net::ErrorToString(status.error_code);
  const std::optional<blink::ResourceRequestBlockedReason> reason =
      GetBlinkBlockedReason(status);
  if (const char* suffix = reason ? GetBlockedReasonSuffix(*reason) : nullptr) {
    text += ".";
    text += suffix;
  }
  return text;
}

std::optional<String> GetBlockedReasonForRendererReport(
    const network::URLLoaderCompletionStatus& status) {
  if (status.error_code != net::ERR_BLOCKED_BY_CLIENT &&
      status.error_code != net::ERR_BLOCKED_BY_RESPONSE) {
    return std::nullopt;
  }
  if (status.blocked_by_response_reason) {
    return GetBlockedReasonFor(status);
  }
  const int code = status.extended_error_code;
  // As in Blink, a code that is larger than kMax is not a Blink reason. See
  // GetBlinkBlockedReason().
  if (code < 0 ||
      code > static_cast<int>(blink::ResourceRequestBlockedReason::kMax)) {
    return {protocol::Network::BlockedReasonEnum::Other};
  }
  switch (static_cast<blink::ResourceRequestBlockedReason>(code)) {
    case blink::ResourceRequestBlockedReason::kConversionRequest:
      // Blink reports this request as finished, not as failed.
      return {protocol::Network::BlockedReasonEnum::Other};
    case blink::ResourceRequestBlockedReason::
        kCorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip:
      return {protocol::Network::BlockedReasonEnum::
                  CorpNotSameOriginAfterDefaultedToSameOriginByCoepAndDip};
    default:
      return blockedReason(
          static_cast<blink::ResourceRequestBlockedReason>(code));
  }
}

std::optional<std::string> BuildIdFromRenderer(
    const std::optional<base::UnguessableToken>& token) {
  if (!token) {
    return std::nullopt;
  }
  return token->ToString();
}

String BuildResourceTypeFromRenderer(
    blink::mojom::DevToolsRendererResourceType type) {
  using Type = blink::mojom::DevToolsRendererResourceType;
  switch (type) {
    case Type::kDocument:
      return Network::ResourceTypeEnum::Document;
    case Type::kStylesheet:
      return Network::ResourceTypeEnum::Stylesheet;
    case Type::kImage:
      return Network::ResourceTypeEnum::Image;
    case Type::kFont:
      return Network::ResourceTypeEnum::Font;
    case Type::kMedia:
      return Network::ResourceTypeEnum::Media;
    case Type::kScript:
      return Network::ResourceTypeEnum::Script;
    case Type::kTextTrack:
      return Network::ResourceTypeEnum::TextTrack;
    case Type::kXHR:
      return Network::ResourceTypeEnum::XHR;
    case Type::kFetch:
      return Network::ResourceTypeEnum::Fetch;
    case Type::kEventSource:
      return Network::ResourceTypeEnum::EventSource;
    case Type::kWebSocket:
      return Network::ResourceTypeEnum::WebSocket;
    case Type::kManifest:
      return Network::ResourceTypeEnum::Manifest;
    case Type::kSignedExchange:
      return Network::ResourceTypeEnum::SignedExchange;
    case Type::kPing:
      return Network::ResourceTypeEnum::Ping;
    case Type::kOther:
      return Network::ResourceTypeEnum::Other;
  }
  return Network::ResourceTypeEnum::Other;
}

std::optional<String> BuildRenderBlockingBehaviorFromRenderer(
    std::optional<blink::mojom::DevToolsRendererRenderBlockingBehavior>
        behavior) {
  using Behavior = blink::mojom::DevToolsRendererRenderBlockingBehavior;
  if (!behavior) {
    return std::nullopt;
  }
  switch (*behavior) {
    case Behavior::kBlocking:
      return {Network::RenderBlockingBehaviorEnum::Blocking};
    case Behavior::kNonBlocking:
      return {Network::RenderBlockingBehaviorEnum::NonBlocking};
    case Behavior::kNonBlockingDynamic:
      return {Network::RenderBlockingBehaviorEnum::NonBlockingDynamic};
    case Behavior::kPotentiallyBlocking:
      return {Network::RenderBlockingBehaviorEnum::PotentiallyBlocking};
    case Behavior::kInBodyParserBlocking:
      return {Network::RenderBlockingBehaviorEnum::InBodyParserBlocking};
  }
  return std::nullopt;
}

std::unique_ptr<Network::Initiator> BuildInitiatorFromRenderer(
    const blink::mojom::DevToolsRendererInitiator& initiator) {
  using Type = blink::mojom::DevToolsRendererInitiatorType;
  String type = Network::Initiator::TypeEnum::Other;
  switch (initiator.type) {
    case Type::kParser:
      type = Network::Initiator::TypeEnum::Parser;
      break;
    case Type::kScript:
      type = Network::Initiator::TypeEnum::Script;
      break;
    case Type::kOther:
      break;
  }
  auto result = Network::Initiator::Create().SetType(type).Build();
  if (initiator.stack_cbor) {
    if (auto stack = ReadRendererCbor<Runtime::StackTrace>(std::vector<uint8_t>(
            initiator.stack_cbor->begin(), initiator.stack_cbor->end()))) {
      result->SetStack(std::move(stack));
    }
  }
  if (initiator.url) {
    result->SetUrl(initiator.url->possibly_invalid_spec());
  }
  if (initiator.line_number) {
    result->SetLineNumber(*initiator.line_number);
  }
  if (initiator.column_number) {
    result->SetColumnNumber(*initiator.column_number);
  }
  return result;
}

std::unique_ptr<Network::Request> BuildRequestFromRenderer(
    const blink::mojom::DevToolsRendererRequest& request) {
  std::string url_fragment;
  auto result =
      Network::Request::Create()
          .SetUrl(NetworkHandler::ExtractFragment(request.url, &url_fragment))
          .SetMethod(SanitizeRendererString(request.method))
          .SetHeaders(BuildHeadersFromRenderer(request.headers))
          .SetInitialPriority(resourcePriority(request.priority))
          .SetReferrerPolicy(referrerPolicy(request.referrer_policy))
          .Build();
  if (!url_fragment.empty()) {
    result->SetUrlFragment(url_fragment);
  }
  if (request.has_post_data) {
    result->SetHasPostData(true);
  }
  if (!request.post_data_entries.empty()) {
    auto entries =
        std::make_unique<protocol::Array<protocol::Network::PostDataEntry>>();
    std::string body;
    for (const auto& entry : request.post_data_entries) {
      // Copy the bytes one time: the renderer can change a shared memory
      // buffer.
      std::vector<uint8_t> bytes(entry.begin(), entry.end());
      body.append(base::as_string_view(base::span(bytes)));
      entries->push_back(
          protocol::Network::PostDataEntry::Create()
              .SetBytes(protocol::Binary::fromVector(std::move(bytes)))
              .Build());
    }
    result->SetPostDataEntries(std::move(entries));
    // As FormDataToString() in inspector_network_agent.cc does: the body is
    // UTF-8 text, or Latin-1 text when the bytes are not UTF-8.
    if (!body.empty()) {
      result->SetPostData(SanitizeRendererString(body));
    }
  }
  if (request.trust_token_params) {
    result->SetTrustTokenParams(
        BuildTrustTokenParams(*request.trust_token_params));
  }
  if (request.is_ad_related) {
    result->SetIsAdRelated(true);
  }
  if (request.ad_provenance) {
    result->SetAdProvenance(
        BuildAdProvenanceFromRenderer(*request.ad_provenance));
  }
  if (request.mixed_content_type) {
    result->SetMixedContentType(
        BuildMixedContentTypeFromRenderer(*request.mixed_content_type));
  }
  if (request.is_link_preload) {
    result->SetIsLinkPreload(true);
  }
  if (request.is_same_site.has_value()) {
    result->SetIsSameSite(*request.is_same_site);
  }
  return result;
}

void RecordResponseRecordLookupOutcome(
    DevToolsResponseRecordLookupOutcome outcome) {
  base::UmaHistogramEnumeration(
      "DevTools.NetworkEventsInBrowser.ResponseRecordLookup", outcome);
}

const DevToolsResponseStore::Record* FindResponseRecord(
    DevToolsResponseStore* response_records,
    DevToolsResponseStore* fallback_response_records,
    const std::string& request_id,
    const blink::mojom::DevToolsRendererResponse& response) {
  // In a service worker static routing race, a losing racing network load may
  // have recorded connection and security metadata under this request ID. Skip
  // lookup when the fetch handler or cache supplied the winning response.
  if (response.service_worker_router_info &&
      response.service_worker_router_info->actual_source_type &&
      (*response.service_worker_router_info->actual_source_type ==
           network::mojom::ServiceWorkerRouterSourceType::kFetchEvent ||
       *response.service_worker_router_info->actual_source_type ==
           network::mojom::ServiceWorkerRouterSourceType::kCache)) {
    return nullptr;
  }
  // When the memory cache served the response, use the record of the request
  // that loaded it. Skip UMA recording because memory cache hits do not start
  // a network-service load and cannot race on DevToolsResponseRecordSink.
  if (response.original_request_id) {
    return response_records ? response_records->Find(
                                  *response.original_request_id, response.url)
                            : nullptr;
  }
  const DevToolsResponseStore::Record* record = nullptr;
  if (response_records) {
    record = response_records->Find(request_id, response.url);
  }
  if (!record && fallback_response_records) {
    if (const auto* fallback =
            fallback_response_records->Find(request_id, response.url)) {
      // Browser-fetched worker main script fallback records do not arrive on
      // DevToolsResponseRecordSink, so exclude them from race UMA.
      return fallback;
    }
  }
  // Skip service worker responses (for example respondWith() or static routing
  // fetch-event/cache winners): they do not come from a network-service load
  // for this request ID, and a losing racing network load must not record a
  // false-positive kLateRecordArrived.
  if (response_records && response.url.SchemeIsHTTPOrHTTPS() &&
      !response.service_worker_response_source.has_value()) {
    if (record) {
      RecordResponseRecordLookupOutcome(
          DevToolsResponseRecordLookupOutcome::kHit);
    } else {
      RecordResponseRecordLookupOutcome(
          DevToolsResponseRecordLookupOutcome::kMiss);
      response_records->RecordMissedLookup(request_id, response.url);
    }
  }
  return record;
}

std::unique_ptr<Network::Response> BuildResponseFromRenderer(
    const blink::mojom::DevToolsRendererResponse& response,
    const DevToolsResponseStore::Record* record) {
  String security_state = Security::SecurityStateEnum::Unknown;
  if (!response.url.SchemeIsCryptographic()) {
    // The state comes from the URL only. The renderer can only replace it
    // with `unknown`.
    if (!response.security_state_unknown) {
      security_state = securityState(response.url, /*cert_status=*/0);
    }
  } else if (record && record->ssl_info) {
    security_state = securityState(response.url, record->cert_status);
  }

  std::string url_fragment;
  auto result =
      Network::Response::Create()
          .SetUrl(NetworkHandler::ExtractFragment(response.url, &url_fragment))
          .SetStatus(response.status_code)
          .SetStatusText(SanitizeRendererString(response.status_text))
          .SetHeaders(BuildHeadersFromRenderer(response.headers))
          .SetMimeType(SanitizeRendererString(response.mime_type))
          .SetCharset(SanitizeRendererString(response.charset))
          .SetConnectionReused(record && record->connection_reused)
          .SetConnectionId(record ? record->connection_id : 0)
          .SetSecurityState(security_state)
          .SetEncodedDataLength(response.encoded_data_length)
          .Build();
  result->SetFromDiskCache(response.from_disk_cache);
  result->SetFromServiceWorker(
      response.service_worker_response_source.has_value());
  if (response.service_worker_response_source) {
    result->SetServiceWorkerResponseSource(BuildServiceWorkerResponseSource(
        *response.service_worker_response_source));
  }
  if (!response.response_time.is_null()) {
    result->SetResponseTime(
        response.response_time.InMillisecondsFSinceUnixEpochIgnoringNull());
  }
  if (!response.cache_storage_cache_name.empty()) {
    result->SetCacheStorageCacheName(
        SanitizeRendererString(response.cache_storage_cache_name));
  }
  if (response.service_worker_router_info) {
    result->SetServiceWorkerRouterInfo(
        BuildServiceWorkerRouterInfo(*response.service_worker_router_info));
  }
  result->SetFromPrefetchCache(response.from_prefetch_cache);
  if (response.timing) {
    result->SetTiming(BuildTimingFromRenderer(*response.timing));
  }
  if (response.from_early_hints) {
    result->SetFromEarlyHints(true);
  }
  if (record) {
    if (record->remote_endpoint.address().IsValid()) {
      result->SetRemoteIPAddress(
          net::HostPortPair::FromIPEndPoint(record->remote_endpoint)
              .HostForURL());
      result->SetRemotePort(record->remote_endpoint.port());
    }
    result->SetProtocol(record->protocol);
    if (record->alternate_protocol_usage !=
        net::AlternateProtocolUsage::
            ALTERNATE_PROTOCOL_USAGE_UNSPECIFIED_REASON) {
      result->SetAlternateProtocolUsage(
          AlternateProtocolUsageToString(record->alternate_protocol_usage));
    }
    if (response.url.SchemeIsCryptographic() && record->ssl_info) {
      result->SetSecurityDetails(BuildSecurityDetails(*record->ssl_info));
    }
  } else if (!response.url.SchemeIsHTTPOrHTTPS()) {
    // No connection made this response (for example a data: or blob: URL).
    // Its protocol is the scheme of the URL, as in Blink.
    result->SetProtocol(response.url.GetScheme());
  }
  return result;
}

}  // namespace content::protocol
