// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SECURITY_STATE_IOS_SECURITY_STATE_UTILS_H_
#define COMPONENTS_SECURITY_STATE_IOS_SECURITY_STATE_UTILS_H_

#include <memory>
#include <optional>

#include "components/security_state/core/security_state.h"
#include "ios/web/public/security/ssl_status.h"
#include "url/gurl.h"

namespace web {
class WebState;
}  // namespace web

namespace security_state {

// Security information for a `WebState`'s last committed navigation item.
struct CommittedSecurityContext {
  CommittedSecurityContext();
  CommittedSecurityContext(const CommittedSecurityContext& other);
  CommittedSecurityContext& operator=(const CommittedSecurityContext& other);
  CommittedSecurityContext(CommittedSecurityContext&& other) noexcept;
  CommittedSecurityContext& operator=(
      CommittedSecurityContext&& other) noexcept;
  ~CommittedSecurityContext();

  SecurityLevel security_level = NONE;
  MaliciousContentStatus malicious_content_status =
      MALICIOUS_CONTENT_STATUS_NONE;
  // The committed item's `GetURL()` and SSL status.
  GURL url;
  web::SSLStatus ssl_status;
};

// Returns the MaliciousContentStatus for |web_state|.
MaliciousContentStatus GetMaliciousContentStatus(
    const web::WebState* web_state);

// Returns |web_state|'s security_state::VisibleSecurityState.
std::unique_ptr<security_state::VisibleSecurityState>
GetVisibleSecurityStateForWebState(const web::WebState* web_state);

// Returns the SecurityLevel for |web_state|.
security_state::SecurityLevel GetSecurityLevelForWebState(
    const web::WebState* web_state);

// Returns the security context for `web_state`'s last committed navigation
// item, or `std::nullopt` if `web_state` is null or has no committed item.
std::optional<CommittedSecurityContext> GetCommittedSecurityContextForWebState(
    const web::WebState* web_state);

// Returns the `SecurityLevel` for `web_state`'s last committed navigation item,
// or `security_state::NONE` if `web_state` is null or has no committed item.
security_state::SecurityLevel GetCommittedSecurityLevelForWebState(
    const web::WebState* web_state);

}  // namespace security_state

#endif  // COMPONENTS_SECURITY_STATE_IOS_SECURITY_STATE_UTILS_H_
