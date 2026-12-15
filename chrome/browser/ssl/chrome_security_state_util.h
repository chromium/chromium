// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SSL_CHROME_SECURITY_STATE_UTIL_H_
#define CHROME_BROWSER_SSL_CHROME_SECURITY_STATE_UTIL_H_

#include <memory>

#include "components/security_state/core/security_state.h"

namespace content {
class WebContents;
}  // namespace content

namespace url {
class Origin;
}  // namespace url

namespace chrome_security_state {

// Returns the security state of `web_contents`' visible navigation entry,
// enriched with Chrome embedder information: Safe Browsing verdicts, safety
// tips, HTTPS-Only Mode upgrade state, 2-QWAC certificates and the mixed
// forms policy. Pure reads of current state; nothing is cached or stored on
// the WebContents.
std::unique_ptr<security_state::VisibleSecurityState> GetVisibleSecurityState(
    content::WebContents* web_contents);

// Returns the security level computed from GetVisibleSecurityState().
security_state::SecurityLevel GetSecurityLevel(
    content::WebContents* web_contents);

// Returns the security state of `web_contents`' last committed navigation
// entry, enriched with Chrome embedder information. Prefer this over
// GetVisibleSecurityState() for security decisions about the active document,
// since GetVisibleSecurityState() reflects pending browser-initiated
// navigations that have not yet committed.
std::unique_ptr<security_state::VisibleSecurityState> GetCommittedSecurityState(
    content::WebContents* web_contents);

// Returns the security level computed from GetCommittedSecurityState().
security_state::SecurityLevel GetCommittedSecurityLevel(
    content::WebContents* web_contents);

// Returns the Safe Browsing malicious content status for `web_contents`'
// visible navigation entry, or MALICIOUS_CONTENT_STATUS_NONE when Safe
// Browsing is unavailable.
security_state::MaliciousContentStatus GetMaliciousContentStatus(
    content::WebContents* web_contents);

// Returns true if `origin` (or its precursor, if `origin` is opaque) has a
// cryptographic scheme and its host has a TLS certificate error allow
// exception in the storage partition of `web_contents`' primary main frame,
// either currently or at any point during this browsing session.
// `web_contents` must be non-null.
//
// Use this before releasing sensitive data (e.g. passwords or payment card
// numbers) to a document. Unlike the committed `SSLStatus`, this also covers
// documents that inherit an origin from a page reached by proceeding through a
// certificate interstitial without inheriting its `SSLStatus`, such as
// opener-written `about:blank` popups or same-origin `blob:` documents.
bool HasCertErrorAllowException(content::WebContents* web_contents,
                                const url::Origin& origin);

// Overrides the malicious content status returned by
// GetMaliciousContentStatus() (and therefore the one written into
// GetVisibleSecurityState()) for the lifetime of this object. Allows tests
// to drive DANGEROUS security levels that a test navigation cannot produce.
class ScopedMaliciousContentStatusForTesting {
 public:
  explicit ScopedMaliciousContentStatusForTesting(
      security_state::MaliciousContentStatus status);
  ScopedMaliciousContentStatusForTesting(
      const ScopedMaliciousContentStatusForTesting&) = delete;
  ScopedMaliciousContentStatusForTesting& operator=(
      const ScopedMaliciousContentStatusForTesting&) = delete;
  ~ScopedMaliciousContentStatusForTesting();
};

}  // namespace chrome_security_state

#endif  // CHROME_BROWSER_SSL_CHROME_SECURITY_STATE_UTIL_H_
