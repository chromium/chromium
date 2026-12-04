---
name: components/password_manager/core/browser/actor_login/validate-tab-site-before-filling-credentials
description: >-
  When retrieving or filling credentials in Actor Login, verify the primary
  frame's committed origin or site matches the expected credential target.
rubric: security
severity: should_fix
---

**Rule.** In Actor Login credential retrieval or filling paths (such as
`ActorLoginCredentialFiller` and `ActorLoginDelegateImpl`), verify that the
target tab or frame's last committed origin or site matches the expected
credential origin, site, or strongly affiliated site (e.g., via
`url::Origin::IsSameOriginWith()`, `net::SchemefulSite::IsSameSite()`, or
`AffiliationService::GetAffiliationsAndBranding()`) before returning or filling
credentials. If the client/`WebContents` is null or the origin/site does not
match, return an empty credential list or an error status (such as
`base::unexpected(ActorLoginError::kInvalidTabInterface)`,
`LoginStatusResult::kErrorInvalidCredential`, or
`LoginStatusResult::kErrorNoSigninForm`).

Not a violation: Thin delegators (`ActorLoginServiceImpl`,
`ActorLoginDelegateImpl::AttemptLogin`), caller-validated flows
(`ActorLoginSiwgController`), origin-keyed lookups
(`ActorLoginDelegateImpl::GetCredentials`), internal helpers whose immediate
caller already validated the committed origin/site without an intervening async
hop, or unit tests exercising downstream filling logic directly.

**Why.** If the tab navigates or redirects to an unexpected or untrusted page
before Actor Login credential retrieval or filling executes, returning or
injecting stored passwords risks leaking credentials across origins or
performing unintended automated actions on attacker-controlled pages.

## Examples

Bad:

```cpp
// Bad: inside ActorLoginCredentialFiller::AttemptLogin(), fetching forms
// without checking origin_ or strong affiliation against credential_.request_origin.
void ActorLoginCredentialFiller::AttemptLogin(
    password_manager::PasswordManagerInterface* password_manager) {
  FetchEligibleForms(
      base::BindOnce(&ActorLoginCredentialFiller::ProcessRetrievedForms,
                     weak_ptr_factory_.GetWeakPtr()));
}
```

Good:

```cpp
// Good: verify exact origin match or strong affiliation inside
// ActorLoginCredentialFiller::AttemptLogin() before fetching/filling forms.
void ActorLoginCredentialFiller::AttemptLogin(
    password_manager::PasswordManagerInterface* password_manager) {
  if (origin_.IsSameOriginWith(credential_.request_origin)) {
    FetchEligibleForms(
        base::BindOnce(&ActorLoginCredentialFiller::ProcessRetrievedForms,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  if (affiliations::AffiliationService* affiliation_service =
          client_->GetAffiliationService()) {
    affiliation_service->GetAffiliationsAndBranding(
        affiliations::FacetURI::FromPotentiallyInvalidSpec(
            credential_.request_origin.GetURL().spec()),
        base::BindOnce(&ActorLoginCredentialFiller::OnAffiliationsReceived,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  std::move(callback_).Run(LoginStatusResult::kErrorInvalidCredential);
}
```
