// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/connection_allowlist_violation_report_body.h"

#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/location_report_body.h"
#include "third_party/blink/renderer/core/frame/policy_container.h"
#include "third_party/blink/renderer/core/frame/report.h"
#include "third_party/blink/renderer/core/frame/reporting_context.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/hash_functions.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

bool IsExtensionURLOrScheme(const String& url_or_scheme) {
  KURL url(url_or_scheme);
  if (url.IsValid()) {
    return CommonSchemeRegistry::IsExtensionScheme(url.Protocol().Utf8());
  }
  // In production, non-`http`/`https`/`ws`/`wss` URLs are stripped to just
  // their scheme by `ContentSecurityPolicy::StripURLForUseInReport()`.
  return CommonSchemeRegistry::IsExtensionScheme(
      url_or_scheme.ToAsciiLower().Utf8());
}

}  // namespace

// static
void ConnectionAllowlistViolationReportBody::QueueWebRTCReport(
    V8ConnectionAllowlistDisposition::Enum disposition,
    const ExecutionContext& execution_context) {
  QueueReport("webrtc", disposition, execution_context);
}

// static
void ConnectionAllowlistViolationReportBody::QueueServiceWorkerReport(
    const KURL& connection,
    V8ConnectionAllowlistDisposition::Enum disposition,
    const ExecutionContext& execution_context) {
  const String safe_connection = ContentSecurityPolicy::StripURLForUseInReport(
      execution_context.GetSecurityOrigin(), connection,
      CSPDirectiveName::Unknown);
  QueueReport(safe_connection, disposition, execution_context);
}

void ConnectionAllowlistViolationReportBody::BuildJSONValue(
    V8ObjectBuilder& builder) const {
  builder.AddString("url", url());
  builder.AddString("connection", connection());
  builder.AddVector<IDLString>("allowlist", allowlist());
  builder.AddString("disposition", disposition().AsStringView());
}

unsigned ConnectionAllowlistViolationReportBody::MatchId() const {
  unsigned hash = url().Impl()->GetHash();
  hash = HashInts(hash, connection().Impl()->GetHash());
  for (const String& spec : allowlist()) {
    hash = HashInts(hash, spec.Impl()->GetHash());
  }
  hash = HashInts(hash, disposition().AsString().Impl()->GetHash());
  return hash;
}

bool ConnectionAllowlistViolationReportBody::IsExtensionSource() const {
  return LocationReportBody::IsExtensionSource() ||
         IsExtensionURLOrScheme(url_) || IsExtensionURLOrScheme(connection_);
}

ConnectionAllowlistViolationReportBody::ConnectionAllowlistViolationReportBody(
    const String& url,
    const String& connection,
    const Vector<String>& allowlist,
    const V8ConnectionAllowlistDisposition& disposition,
    const ExecutionContext* execution_context)
    : LocationReportBody(execution_context),
      url_(url),
      connection_(connection),
      allowlist_(allowlist),
      disposition_(disposition) {}

void ConnectionAllowlistViolationReportBody::QueueReport(
    const String& connection,
    V8ConnectionAllowlistDisposition::Enum disposition,
    const ExecutionContext& execution_context) {
  const PolicyContainer* policy_container =
      execution_context.GetPolicyContainer();
  CHECK(policy_container);

  const std::optional<network::ConnectionAllowlist> allowlist =
      disposition == V8ConnectionAllowlistDisposition::Enum::kEnforce
          ? policy_container->GetPolicies().connection_allowlists.enforced
          : policy_container->GetPolicies().connection_allowlists.report_only;
  CHECK(allowlist.has_value());

  Vector<String> blink_allowlist;
  for (const std::string& pattern : allowlist->allowlist) {
    blink_allowlist.push_back(String::FromUtf8(pattern));
  }

  auto disposition_obj =
      disposition == V8ConnectionAllowlistDisposition::Enum::kEnforce
          ? V8ConnectionAllowlistDisposition(
                V8ConnectionAllowlistDisposition::Enum::kEnforce)
          : V8ConnectionAllowlistDisposition(
                V8ConnectionAllowlistDisposition::Enum::kReport);

  const String safe_document_url =
      ContentSecurityPolicy::StripURLForUseInReport(
          execution_context.GetSecurityOrigin(), execution_context.Url(),
          CSPDirectiveName::Unknown);

  ConnectionAllowlistViolationReportBody* body =
      MakeGarbageCollected<ConnectionAllowlistViolationReportBody>(
          safe_document_url, connection, blink_allowlist, disposition_obj,
          &execution_context);

  Report* report = MakeGarbageCollected<Report>(
      ReportType::kConnectionAllowlistViolation, safe_document_url, body);
  const std::optional<std::string> endpoint = allowlist->reporting_endpoint;

  // Only network delivery is gated on the policy declaring a `report-to`
  // endpoint; observer delivery is not, so an empty vector means observer-only
  // (as in ExecutionContextCSPDelegate). No fallback to the "default" group:
  // that would upload violations where the allowlist never asked.
  Vector<String> endpoints;
  if (endpoint.has_value()) {
    endpoints.push_back(String(endpoint->c_str()));
  }
  ReportingContext::From(&execution_context)->QueueReport(report, endpoints);
}

}  // namespace blink
