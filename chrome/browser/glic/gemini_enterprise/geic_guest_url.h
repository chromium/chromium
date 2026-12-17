// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_GUEST_URL_H_
#define CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_GUEST_URL_H_

#include <string>
#include <string_view>

#include "base/types/expected.h"
#include "url/gurl.h"

namespace geic {

// Identifies which Gemini Enterprise web client is loaded in the side panel,
// classified from the configured guest URL path shape and bare `/side-panel`
// host (or from the committed navigation URL when the configured guest URL is
// a bare root `/`).
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(GeicGuestClientType)
enum class GeicGuestClientType {
  // Reserved default value; never emitted.
  kUnspecified = 0,
  kClassic = 1,
  kGeminiAgent = 2,
  // Valid configured GE guest URL whose path/host matches neither client.
  kUnrecognized = 3,
  kMaxValue = kUnrecognized,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GeicGuestClientType)

// Configuration source that produced a `GeicGuestUrl`.
enum class GuestUrlSource {
  kSwitch,
  kPolicy,
  kFinch,
};

// Reason a guest URL source did not produce a usable `GeicGuestUrl`.
enum class GuestUrlError {
  // The source is not set.
  kUnset,
  // The source is set, but to an unparsable or disallowed URL.
  kInvalid,
};

// Returns true if `path` is a canonical Gemini Enterprise side-panel path
// (`/side-panel` or `<prefix>/side-panel`).
bool IsSidePanelPath(std::string_view path);

// Rewrites standalone Gemini Enterprise landing URLs (e.g.
// `/[<location>/]home/cid/<id>` or `/[work/][.../]cid/<id>`) to their
// side-panel equivalents and strips a trailing slash from `.../side-panel/`
// paths; returns empty if invalid.
GURL CanonicalizeGuestUrl(const GURL& input_url);

// A validated and canonicalized GEiC guest URL. Instances are created by the
// per-source factories below, so holders know `url()` passed its source's
// checks.
class GeicGuestUrl {
 public:
  static base::expected<GeicGuestUrl, GuestUrlError> FromSwitch(
      std::string_view spec,
      bool allow_any_http_url);
  static base::expected<GeicGuestUrl, GuestUrlError> FromPolicy(
      std::string_view spec);
  static base::expected<GeicGuestUrl, GuestUrlError> FromFinch(
      std::string_view spec);

  GeicGuestUrl(const GeicGuestUrl&);
  GeicGuestUrl& operator=(const GeicGuestUrl&);
  GeicGuestUrl(GeicGuestUrl&&) noexcept;
  GeicGuestUrl& operator=(GeicGuestUrl&&) noexcept;
  ~GeicGuestUrl();

  // Two instances are equal when both `url()` and `source()` match.
  friend bool operator==(const GeicGuestUrl&, const GeicGuestUrl&) = default;

  // The canonicalized guest URL loaded in the side panel, with `idp` appended
  // when unwrapped from a Workforce Auth Portal URL.
  const GURL& url() const { return url_; }
  GuestUrlSource source() const { return source_; }

  // Returns the Gemini Enterprise web app's Skills page URL for `url()`.
  GURL SkillsUrl() const;

  // Returns the key of a Gemini Enterprise profile latched with this URL (see
  // `glic::GlicProviderSpec::GetGuestUrlKey()`): `url()` without query params
  // that don't identify the GE instance, e.g. `hl`. Persisted.
  std::string GetGuestUrlKey() const;

  // Classifies which GEiC web client `url()` represents from its path shape
  // and, for bare `/side-panel`, whether `url().host()` serves Gemini Agent at
  // the root. Query parameters and CID are ignored. Never returns
  // `kUnspecified`.
  GeicGuestClientType GetClientType() const;

  // Whether `url()` is a bare root (path `/`).
  bool IsBareRoot() const;

  // Like `GetClientType()`, except when `IsBareRoot()` is true, classifies
  // `committed_url` instead (after any server redirect and navigation-throttle
  // canonicalization). Never returns `kUnspecified`.
  GeicGuestClientType GetClientTypeForNavigation(
      const GURL& committed_url) const;

 private:
  GeicGuestUrl(GURL url, GuestUrlSource source);

  GURL url_;
  GuestUrlSource source_;
};

}  // namespace geic

#endif  // CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_GUEST_URL_H_
