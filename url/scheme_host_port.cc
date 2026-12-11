// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "url/scheme_host_port.h"

#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <compare>
#include <ostream>
#include <string_view>
#include <tuple>

#include "base/check_op.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/trace_event/memory_usage_estimator.h"
#include "url/gurl.h"
#include "url/third_party/mozilla/url_parse.h"
#include "url/url_canon.h"
#include "url/url_canon_stdstring.h"
#include "url/url_constants.h"
#include "url/url_features.h"
#include "url/url_util.h"

namespace url {

namespace {

bool IsCanonicalScheme(std::string_view scheme) {
  RawCanonOutput<32> canon_scheme;
  Component out_scheme;
  if (!CanonicalizeScheme(scheme, &canon_scheme, &out_scheme)) {
    return false;
  }
  return scheme == out_scheme.AsViewOn(canon_scheme.view());
}

bool IsCanonicalHost(std::string_view host, CanonMode mode) {
  std::string canon_host;

  // Try to canonicalize the host (copy/pasted from net/base. :( ).
  const Component raw_host_component(host);
  StdStringCanonOutput canon_host_output(&canon_host);
  CanonHostInfo host_info;
  switch (mode) {
    case CanonMode::kFileURL:
      CanonicalizeFileHostVerbose(host, raw_host_component, canon_host_output,
                                  host_info);
      break;
    case CanonMode::kSpecialURL:
      CanonicalizeSpecialHostVerbose(host, raw_host_component,
                                     canon_host_output, host_info);
      break;
    case CanonMode::kNonSpecialURL:
      CanonicalizeNonSpecialHostVerbose(host, raw_host_component,
                                        canon_host_output, host_info);
      break;
  }

  if (host_info.out_host.is_nonempty() &&
      host_info.family != CanonHostInfo::BROKEN) {
    // Success!  Assert that there's no extra garbage.
    canon_host_output.Complete();
    DCHECK_EQ(host_info.out_host.len, static_cast<int>(canon_host.length()));
  } else {
    // Empty host, or canonicalization failed.
    canon_host.clear();
  }

  return host == canon_host;
}

bool CheckHostCanonicalization(std::string_view host,
                               CanonMode mode,
                               SchemeHostPort::ConstructPolicy policy) {
  // Don't do an expensive canonicalization if the host is already
  // canonicalized.
  DCHECK(policy == SchemeHostPort::CHECK_CANONICALIZATION ||
         IsCanonicalHost(host, mode));
  return policy != SchemeHostPort::CHECK_CANONICALIZATION ||
         IsCanonicalHost(host, mode);
}

// Note: When changing IsValidInput, consider also updating
// ShouldTreatAsOpaqueOrigin in Blink (there might be existing differences in
// behavior between these 2 layers, but we should avoid introducing new
// differences).
bool IsValidInput(std::string_view scheme,
                  std::string_view host,
                  uint16_t port,
                  SchemeHostPort::ConstructPolicy policy) {
  // Schemes must be valid and canonical. Checking this before
  // GetStandardSchemeType() is important because GetStandardSchemeType()
  // matches ASCII-case-insensitively, whereas GetNoAccessSchemes(),
  // kFileScheme, and DefaultPortForScheme() match case-sensitively.
  if (!IsCanonicalScheme(scheme)) {
    return false;
  }

  // about:blank and other no-access schemes translate into an opaque origin.
  // This helps consistency with ShouldTreatAsOpaqueOrigin in Blink.
  if (std::ranges::contains(GetNoAccessSchemes(), scheme))
    return false;

  SchemeType scheme_type = SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION;
  bool is_standard = GetStandardSchemeType(scheme, &scheme_type);
  if (!is_standard) {
    // To be consistent with ShouldTreatAsOpaqueOrigin in Blink, local
    // non-standard schemes are currently allowed to be tuple origins.
    //
    // TODO(https://crbug.com/593176244): Migrate "content:" and "externalfile:"
    // to be standard schemes, and remove this local scheme exception.
    if (std::ranges::contains(GetLocalSchemes(), scheme)) {
      if (host.empty()) {
        // Non-special URLs cannot have a port without a host
        // (https://url.spec.whatwg.org/#cannot-have-a-username-password-port).
        return port == 0;
      }
      return CheckHostCanonicalization(host, CanonMode::kNonSpecialURL, policy);
    }

    // Otherwise, allow non-standard schemes only if the Android WebView
    // workaround is enabled.
    return AllowNonStandardSchemesForAndroidWebView();
  }

  const CanonMode canon_mode =
      scheme == url::kFileScheme ? CanonMode::kFileURL : CanonMode::kSpecialURL;
  switch (scheme_type) {
    case SCHEME_WITH_HOST_AND_PORT:
    case SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION:
      // A URL with |scheme| is required to have the host and port, so return an
      // invalid instance if host is not given.  Note that a valid port is
      // always provided by SchemeHostPort(const GURL&) constructor (a missing
      // port is replaced with a default port if needed by
      // GURL::EffectiveIntPort()).
      if (host.empty())
        return false;

      return CheckHostCanonicalization(host, canon_mode, policy);

    case SCHEME_WITH_HOST:
      if (port != 0) {
        // Return an invalid object if a URL with the scheme never represents
        // the port data but the given |port| is non-zero.
        return false;
      }

      // Only file: URLs may have an empty host (e.g. "file:///etc/hosts"). As
      // in GURL, an empty host is invalid for other schemes (e.g. "chrome://").
      if (host.empty() && scheme != url::kFileScheme) {
        return false;
      }

      return CheckHostCanonicalization(host, canon_mode, policy);

    case SCHEME_WITHOUT_AUTHORITY:
      return false;

    default:
      NOTREACHED();
  }
}

}  // namespace

SchemeHostPort::SchemeHostPort() = default;

SchemeHostPort::SchemeHostPort(std::string scheme,
                               std::string host,
                               uint16_t port,
                               ConstructPolicy policy) {
  if (ShouldDiscardHostAndPort(scheme)) {
    host = "";
    port = 0;
  }

  if (!IsValidInput(scheme, host, port, policy)) {
    DCHECK(!IsValid());
    return;
  }

  scheme_ = std::move(scheme);
  host_ = std::move(host);
  port_ = port;
  DCHECK(IsValid()) << "Scheme: " << scheme_ << " Host: " << host_
                    << " Port: " << port;
}

SchemeHostPort::SchemeHostPort(std::string_view scheme,
                               std::string_view host,
                               uint16_t port)
    : SchemeHostPort(std::string(scheme),
                     std::string(host),
                     port,
                     ConstructPolicy::CHECK_CANONICALIZATION) {}

SchemeHostPort::SchemeHostPort(const GURL& url) {
  if (!url.is_valid())
    return;

  std::string_view scheme = url.scheme();
  std::string_view host = url.host();

  // A valid GURL never returns PORT_INVALID.
  int port = url.EffectiveIntPort();
  if (port == PORT_UNSPECIFIED) {
    port = 0;
  } else {
    DCHECK_GE(port, 0);
    DCHECK_LE(port, 65535);
  }

  if (ShouldDiscardHostAndPort(scheme)) {
    host = "";
    port = 0;
  }

  if (!IsValidInput(scheme, host, port, ALREADY_CANONICALIZED))
    return;

  scheme_ = std::string(scheme);
  host_ = std::string(host);
  port_ = port;
}

// This type is marked `CRUBIT_UNSAFE_BITWISE_RELOCATABLE`; see class
// header for invariants the destructor must follow.
SchemeHostPort::~SchemeHostPort() = default;

bool SchemeHostPort::IsValid() const {
  // It suffices to just check |scheme_| for emptiness; the other fields are
  // never present without it.
  DCHECK(!scheme_.empty() || host_.empty());
  DCHECK(!scheme_.empty() || port_ == 0);
  return !scheme_.empty();
}

std::string SchemeHostPort::Serialize() const {
  // Null checking for |parsed| in SerializeInternal is probably slower than
  // just filling it in and discarding it here.
  url::Parsed parsed;
  return SerializeInternal(&parsed);
}

GURL SchemeHostPort::GetURL() const {
  url::Parsed parsed;
  std::string serialized = SerializeInternal(&parsed);

  if (!IsValid())
    return GURL(std::move(serialized), parsed, false);

  // An empty host is only valid for file: and non-standard schemes, for which
  // GURL has its own parsing rules (e.g. "file://" becomes "file:///"). Force
  // re-parsing.
  DCHECK(!scheme_.empty());
  if (host_.empty()) {
    CHECK(scheme_ == kFileScheme || !IsStandardScheme(scheme_)) << scheme_;
    return GURL(serialized);
  }

  // If the serialized string is passed to GURL for parsing, it will append an
  // empty path "/" for standard URLs but only if they are special. Add that
  // here. Note: Non-special urls with empty paths do not have an appended "/".
  // Note: per RFC 6454 we cannot do this for normal Origin serialization.
  DCHECK(!parsed.path.is_valid());
  if (IsStandardScheme(scheme_)) {
    parsed.path = Component(serialized.length(), 1);
    serialized.append("/");
  }

  return GURL(std::move(serialized), parsed, true);
}

size_t SchemeHostPort::EstimateMemoryUsage() const {
  return base::trace_event::EstimateMemoryUsage(scheme_) +
         base::trace_event::EstimateMemoryUsage(host_);
}

std::string SchemeHostPort::SerializeInternal(url::Parsed* parsed) const {
  std::string result;
  if (!IsValid())
    return result;

  // Reserve enough space for the "normal" case of scheme://host/.
  result.reserve(scheme_.size() + host_.size() + 4);

  if (!scheme_.empty()) {
    parsed->scheme = Component(0, scheme_.length());
    result.append(scheme_);
  }

  result.append(kStandardSchemeSeparator);

  if (!host_.empty()) {
    parsed->host = Component(result.length(), host_.length());
    result.append(host_);
  }

  // Omit the port component if it matches the scheme's default port (or is 0
  // for schemes without a default port, where 0 represents no port).
  int default_port = DefaultPortForScheme(scheme_);
  int omitted_port = default_port == PORT_UNSPECIFIED ? 0 : default_port;
  if (port_ != omitted_port) {
    DCHECK(!host_.empty());
    result.push_back(':');
    std::string port(base::NumberToString(port_));
    parsed->port = Component(result.length(), port.length());
    result.append(std::move(port));
  }

  return result;
}

bool SchemeHostPort::ShouldDiscardHostAndPort(std::string_view scheme) {
  return IsAndroidWebViewHackEnabledScheme(scheme);
}

std::ostream& operator<<(std::ostream& out,
                         const SchemeHostPort& scheme_host_port) {
  return out << scheme_host_port.Serialize();
}

}  // namespace url
