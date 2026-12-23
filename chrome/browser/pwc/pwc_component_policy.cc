// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/pwc/pwc_component_policy.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "content/public/browser/browser_thread.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace pwc {

namespace {

PwcComponentPolicy::NewWindowPolicy NewWindowPolicyForComponent(
    PrivilegedComponent component) {
  switch (component) {
    case PrivilegedComponent::kTestComponent:
    case PrivilegedComponent::kBidiMapper:
      return PwcComponentPolicy::NewWindowPolicy::kDrop;
    case PrivilegedComponent::kGlic:
    case PrivilegedComponent::kGeic:
    case PrivilegedComponent::kAgent:
      return PwcComponentPolicy::NewWindowPolicy::kOpenAsUnrelatedTab;
  }
  NOTREACHED();
}

// Returns the feature_id for `component` and `isolation_key`.
int32_t GetFeatureId(PrivilegedComponent component,
                     std::string_view isolation_key) {
  // Enforced here so that a caller can't put several agents in the same process
  // by forgetting the key.
  CHECK_EQ(component == PrivilegedComponent::kAgent, !isolation_key.empty());

  // Without a key, the id is the enum value itself, so it is distinct per
  // component by construction and there are no hand-written ids to mistype or
  // duplicate.
  if (isolation_key.empty()) {
    return static_cast<int32_t>(component);
  }

  // `ids` below is not thread-safe.
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  // Ids for keys start after the enum values, and are assigned in order of
  // first use rather than hashed, so that they can't collide.
  static base::NoDestructor<
      std::map<std::pair<PrivilegedComponent, std::string>, int32_t>>
      ids;
  const int32_t next_id = static_cast<int32_t>(PrivilegedComponent::kMaxValue) +
                          1 + base::checked_cast<int32_t>(ids->size());
  return ids->try_emplace({component, std::string(isolation_key)}, next_id)
      .first->second;
}

}  // namespace

bool PwcPolicyDelegate::AllowsInsecureDevOrigin(
    const url::Origin& origin) const {
  return false;
}

FixedPwcPolicyDelegate::FixedPwcPolicyDelegate(
    std::vector<url::Origin> navigation_allowlist,
    std::vector<url::Origin> capability_allowlist,
    std::vector<url::Origin> insecure_localhost_allowlist)
    : navigation_allowlist_(std::move(navigation_allowlist)),
      capability_allowlist_(std::move(capability_allowlist)),
      insecure_localhost_allowlist_(std::move(insecure_localhost_allowlist)) {}

FixedPwcPolicyDelegate::~FixedPwcPolicyDelegate() = default;

bool FixedPwcPolicyDelegate::IsNavigationAllowed(
    const url::Origin& origin) const {
  return std::ranges::contains(navigation_allowlist_, origin);
}

bool FixedPwcPolicyDelegate::IsCapabilityOrigin(
    const url::Origin& origin) const {
  return std::ranges::contains(capability_allowlist_, origin);
}

bool FixedPwcPolicyDelegate::AllowsInsecureDevOrigin(
    const url::Origin& origin) const {
  return net::IsLocalhost(origin.GetURL()) &&
         std::ranges::contains(insecure_localhost_allowlist_, origin);
}

PwcComponentPolicy::PwcComponentPolicy(
    PrivilegedComponent component,
    std::unique_ptr<PwcPolicyDelegate> delegate,
    std::string_view isolation_key)
    : component_(component),
      delegate_(std::move(delegate)),
      new_window_policy_(NewWindowPolicyForComponent(component)),
      content_(ContentEnforcementForComponent(component, isolation_key)) {
  CHECK(delegate_);
}

PwcComponentPolicy::~PwcComponentPolicy() = default;

// static
PwcComponentPolicy::ContentEnforcement
PwcComponentPolicy::ContentEnforcementForComponent(
    PrivilegedComponent component,
    std::string_view isolation_key) {
  ContentEnforcement enforcement;
  enforcement.feature_id = GetFeatureId(component, isolation_key);
  switch (component) {
    case PrivilegedComponent::kTestComponent:
      // Asymmetric bits so tests catch a swapped-field mapping bug.
      enforcement.disallow_service_worker_control = true;
      enforcement.disallow_shared_workers = false;
      return enforcement;
    case PrivilegedComponent::kGlic:
      enforcement.disallow_service_worker_control = true;
      enforcement.disallow_shared_workers = true;
      return enforcement;
    case PrivilegedComponent::kGeic:
      // Same conservative defaults as kGlic; the GEIC team can adjust these in
      // this security-reviewed file as the component's needs are established.
      enforcement.disallow_service_worker_control = true;
      enforcement.disallow_shared_workers = true;
      return enforcement;
    case PrivilegedComponent::kBidiMapper:
      // Not read in production: kBidiMapper is registered solely to reserve a
      // distinct feature_id. BidiMapperHostImpl lives in //components and
      // creates its WebContents with WebContents::PrivilegedParams directly
      // rather than via PrivilegedWebContents (see header comment). This arm
      // exists for switch exhaustiveness and mirrors BidiMapperHostImpl's
      // settings.
      enforcement.disallow_service_worker_control = true;
      enforcement.disallow_shared_workers = true;
      return enforcement;
    case PrivilegedComponent::kAgent:
      // Same conservative defaults as kGlic.
      // TODO(crbug.com/599876536): The content layer also treats every
      // privileged WebContents, including its subframes, as trusted browser UI:
      // it ignores user and enterprise settings for cookies, storage and JIT.
      // Agents only need the isolation, so make these exemptions a
      // per-component choice before agents use this by default.
      enforcement.disallow_service_worker_control = true;
      enforcement.disallow_shared_workers = true;
      return enforcement;
  }
  NOTREACHED();
}

bool PwcComponentPolicy::AllowsInsecureDevOrigin(
    const url::Origin& origin) const {
  // Only plain HTTP is ever eligible; every other non-HTTPS scheme (and an
  // opaque origin) is denied before the delegate is asked.
  return !origin.opaque() && origin.scheme() == url::kHttpScheme &&
         delegate_->AllowsInsecureDevOrigin(origin);
}

bool PwcComponentPolicy::IsNavigationAllowed(const url::Origin& origin) const {
  if (origin.opaque()) {
    return false;
  }
  // Structural guardrail: only HTTPS origins may be blessed, unless the
  // delegate explicitly opts an HTTP origin in for local development.
  if (origin.scheme() != url::kHttpsScheme &&
      !AllowsInsecureDevOrigin(origin)) {
    return false;
  }
  return delegate_->IsNavigationAllowed(origin);
}

bool PwcComponentPolicy::IsCapabilityOrigin(const url::Origin& origin) const {
  // Structural guardrail: capability is a refinement of navigation. A
  // delegate cannot grant capability to an origin the main frame could
  // never commit.
  return IsNavigationAllowed(origin) && delegate_->IsCapabilityOrigin(origin);
}

}  // namespace pwc
