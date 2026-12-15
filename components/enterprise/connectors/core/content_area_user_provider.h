// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CONTENT_AREA_USER_PROVIDER_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CONTENT_AREA_USER_PROVIDER_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "url/gurl.h"

namespace signin {
class IdentityManager;
}  // namespace signin

namespace enterprise_connectors {

// The step of the URL heuristic that produced its answer.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ContentAreaAccountUrlHeuristicStep)
enum class ContentAreaAccountUrlHeuristicStep {
  // Only one account is signed in on the web.
  kSingleAccount = 0,
  // The account index in the tab URL.
  kUrlIndex = 1,
  // The account index in the URL of the OneGoogle Bar frame.
  kOgsFrame = 2,
  // The account index in a URL of the referrer chain.
  kReferrerChain = 3,
  // No index was found, so the first signed-in account was guessed.
  kDefaultAccount = 4,
  kMaxValue = kDefaultAccount,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseContentAreaAccountUrlHeuristicStep)
// An account found by the URL heuristic.
struct UrlHeuristicAccount {
  std::string email;
  // The step of the URL heuristic that produced `email`.
  ContentAreaAccountUrlHeuristicStep step;
};

// Returns email of the active Gaia user based on the values provided by
// tab url and identity manager. Only returns a value for google.com sites.
std::string GetActiveContentAreaUser(signin::IdentityManager* im,
                                     const GURL& tab_url);

// Same as `GetActiveContentAreaUser()`, but also returns how the account was
// found: `kSingleAccount` or `kUrlIndex`. Returns `std::nullopt` if no account
// was found.
std::optional<UrlHeuristicAccount> GetActiveContentAreaAccount(
    signin::IdentityManager* im,
    const GURL& tab_url);

// Returns email of the active Gaia user based on the values found in the
// provided frame URL and identity manager. Only returns a value if `tab_url` is
// a Workspace site.
std::string GetActiveFrameUser(signin::IdentityManager* im,
                               const GURL& tab_url,
                               const GURL& frame_url);

// Returns a default value for an active Gaia user based on the provided URL and
// identity manager. This should be called after either
// `GetActiveContentAreaUser` or `GetActiveFrameUser` have been used to attempt
// to retrieve an active user.
std::string GetDefaultActiveUser(signin::IdentityManager* im, const GURL& url);

// Returns email of the active Gaia user checks performed at navigation time.
// Only returns a value for google.com sites.
std::string GetNavigationActiveContentAreaUser(signin::IdentityManager* im,
                                               const GURL& tab_url);

// Returns the domains of the Workspace sites, such as "mail.google.com".
base::span<const std::string_view> GetTabWorkspaceDomains();

// Returns true if the main tab should be able to have its active user
// retrieved. If this returns false, none of the other functions in this file
// should be called.
bool CanRetrieveActiveUser(const GURL& tab_url);

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CONTENT_AREA_USER_PROVIDER_H_
