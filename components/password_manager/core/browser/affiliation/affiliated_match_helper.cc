// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/affiliation/affiliated_match_helper.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

#include "base/barrier_callback.h"
#include "base/barrier_closure.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/strong_alias.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/password_manager/core/browser/password_form.h"

namespace password_manager {

namespace {

using affiliations::Facet;
using affiliations::FacetURI;
using AffiliatedRealms =
    base::StrongAlias<class AffiliatedRealmsTag, std::vector<Facet>>;

struct GroupedRealms {
  std::vector<Facet> facets;
  GURL change_password_url;
};

bool IsValidAndroidCredential(const StoredCredential& form) {
  return form.scheme == PasswordForm::Scheme::kHtml &&
         affiliations::IsValidAndroidFacetURI(form.signon_realm);
}

std::vector<Facet> GetFacets(const FacetURI& original_facet_uri,
                             const std::vector<Facet>& facets) {
  std::vector<Facet> result;
  result.reserve(facets.size());
  for (const Facet& affiliated_facet : facets) {
    if (affiliated_facet.uri == original_facet_uri) {
      continue;
    }
    if (affiliated_facet.uri.IsValidAndroidFacetURI()) {
      result.push_back(affiliated_facet);
    }

#if !BUILDFLAG(IS_ANDROID)
    // All platforms except Android supports filling across affiliated websites.
    if (affiliated_facet.uri.IsValidWebFacetURI()) {
      CHECK(!base::EndsWith(affiliated_facet.uri.canonical_spec(), "/"));
      result.push_back(affiliated_facet);
    }
#endif
  }
  return result;
}

AffiliatedRealms ProcessAffiliatedFacets(
    const FacetURI& original_facet_uri,
    const affiliations::AffiliatedFacets& results,
    bool success) {
  if (!success) {
    return {};
  }
  return AffiliatedRealms(GetFacets(original_facet_uri, results));
}

GroupedRealms ProcessGroupedFacets(
    const FacetURI& original_facet_uri,
    const std::vector<affiliations::GroupedFacets>& results) {
  // GetGroupingInfo() returns a group matches for each facet.
  // Asking for only one facet means that it would return only one group (that
  // includes requested realm itself). Therefore, resulting number of groups
  // not bigger than 1 and not smaller than 1.
  CHECK_EQ(1U, results.size());
  // In merged multi-domain groups this may pick another domain's URL rather
  // than `original_facet_uri`'s. This is intentional: callers only check
  // `.is_valid()` (e.g., to hold back page-load autofill) and never navigate
  // to this cached URL directly, as actual password change flows re-fetch the
  // URL live for the submitted page.
  GURL change_password_url;
  for (const Facet& facet : results[0].facets) {
    if (facet.change_password_url.is_valid()) {
      change_password_url = facet.change_password_url;
      break;
    }
  }
  return GroupedRealms{
      .facets = GetFacets(original_facet_uri, results[0].facets),
      .change_password_url = std::move(change_password_url)};
}

void ProcessAffiliationAndGroupResponse(
    AffiliatedMatchHelper::AffiliatedRealmsCallback result_callback,
    std::vector<std::variant<AffiliatedRealms, GroupedRealms>> results) {
  CHECK(!results.empty());

  AffiliatedRealms affiliated_realms;
  GroupedRealms grouped_realms;

  for (auto& result : results) {
    if (std::holds_alternative<AffiliatedRealms>(result)) {
      affiliated_realms = std::get<AffiliatedRealms>(std::move(result));
    } else {
      grouped_realms = std::get<GroupedRealms>(std::move(result));
    }
  }

  std::move(result_callback)
      .Run(std::move(affiliated_realms).value(),
           std::move(grouped_realms.facets),
           std::move(grouped_realms.change_password_url));
}

}  // namespace

AffiliatedMatchHelper::AffiliatedMatchHelper(
    affiliations::AffiliationService* affiliation_service)
    : affiliation_service_(affiliation_service) {
  DCHECK(affiliation_service_);
}

AffiliatedMatchHelper::~AffiliatedMatchHelper() = default;

void AffiliatedMatchHelper::GetAffiliatedAndGroupedRealms(
    const PasswordFormDigest& observed_form,
    AffiliatedRealmsCallback result_callback) {
  if (!IsValidWebCredential(observed_form)) {
    std::move(result_callback).Run({}, {}, GURL());
    return;
  }

  const int kCallsNumber = 2;
  auto barrier_callback =
      base::BarrierCallback<std::variant<AffiliatedRealms, GroupedRealms>>(
          kCallsNumber, base::BindOnce(&ProcessAffiliationAndGroupResponse,
                                       std::move(result_callback)));

  FacetURI facet_uri(
      FacetURI::FromPotentiallyInvalidSpec(observed_form.signon_realm));
  affiliation_service_->GetAffiliationsAndBranding(
      facet_uri, base::BindOnce(&ProcessAffiliatedFacets, facet_uri)
                     .Then(barrier_callback));

  affiliation_service_->GetGroupingInfo(
      {facet_uri}, base::BindOnce(&ProcessGroupedFacets, facet_uri)
                       .Then(std::move(barrier_callback)));
}

void AffiliatedMatchHelper::InjectAffiliationAndBrandingInformation(
    std::vector<StoredCredential> forms,
    base::OnceCallback<void(base::expected<std::vector<StoredCredential>,
                                           PasswordStoreBackendError>)>
        result_callback) {
  std::vector<StoredCredential*> android_credentials;
  for (auto& form : forms) {
    if (IsValidAndroidCredential(form)) {
      android_credentials.push_back(&form);
    }
  }

  // Create a closure that runs after affiliations are injected and
  // CompleteInjectAffiliationAndBrandingInformation is called for
  // all forms in |android_credentials|.
  base::OnceClosure on_get_all_realms(
      base::BindOnce(std::move(result_callback), std::move(forms)));
  base::RepeatingClosure barrier_closure = base::BarrierClosure(
      android_credentials.size(), std::move(on_get_all_realms));

  for (auto* form : android_credentials) {
    // |forms| are not destroyed until the |barrier_closure| executes,
    // making it safe to use base::Unretained(form) below.
    affiliation_service_->GetAffiliationsAndBranding(
        FacetURI::FromPotentiallyInvalidSpec(form->signon_realm),
        base::BindOnce(&AffiliatedMatchHelper::
                           CompleteInjectAffiliationAndBrandingInformation,
                       weak_ptr_factory_.GetWeakPtr(), base::Unretained(form),
                       barrier_closure));
  }
}

void AffiliatedMatchHelper::GetPSLExtensions(
    base::OnceCallback<void(const base::flat_set<std::string>&)> callback) {
  if (!psl_extensions_.empty()) {
    std::move(callback).Run(psl_extensions_);
    return;
  }

  psl_extensions_callbacks_.push_back(std::move(callback));

  if (psl_extensions_callbacks_.size() > 1) {
    return;
  }

  affiliation_service_->GetPSLExtensions(
      base::BindOnce(&AffiliatedMatchHelper::OnPSLExtensionsReceived,
                     weak_ptr_factory_.GetWeakPtr()));
}

// static
bool AffiliatedMatchHelper::IsValidWebCredential(
    const PasswordFormDigest& form) {
  FacetURI facet_uri(FacetURI::FromPotentiallyInvalidSpec(form.signon_realm));
  return form.scheme == PasswordForm::Scheme::kHtml &&
         facet_uri.IsValidWebFacetURI();
}

void AffiliatedMatchHelper::CompleteInjectAffiliationAndBrandingInformation(
    StoredCredential* form,
    base::OnceClosure barrier_closure,
    const affiliations::AffiliatedFacets& results,
    bool success) {
  const FacetURI facet_uri(
      FacetURI::FromPotentiallyInvalidSpec(form->signon_realm));

  // Facet can also be web URI, in this case we do nothing.
  if (!success || !facet_uri.IsValidAndroidFacetURI()) {
    std::move(barrier_closure).Run();
    return;
  }

  auto facet = std::ranges::find(results, facet_uri, &Facet::uri);
  if (facet == results.end()) {
    std::move(barrier_closure).Run();
    return;
  }
  // Inject branding information into the form (e.g. the Play Store name and
  // icon URL).
  form->app_display_name = facet->branding_info.name;
  form->app_icon_url = facet->branding_info.icon_url;

  // Inject the affiliated web realm into the form, if available. In case
  // multiple web realms are available, this will always choose the first
  // available web realm for injection.
  auto affiliated_facet =
      std::ranges::find_if(results, [](const Facet& affiliated_facet) {
        return affiliated_facet.uri.IsValidWebFacetURI();
      });
  if (affiliated_facet != results.end()) {
    form->affiliated_web_realm = affiliated_facet->uri.canonical_spec() + "/";
  }

  std::move(barrier_closure).Run();
}

void AffiliatedMatchHelper::OnPSLExtensionsReceived(
    std::vector<std::string> psl_extensions) {
  base::flat_set<std::string> extensions(
      std::make_move_iterator(psl_extensions.begin()),
      std::make_move_iterator(psl_extensions.end()));
  if (!extensions.empty()) {
    psl_extensions_ = extensions;
  }

  for (auto& callback : std::exchange(psl_extensions_callbacks_, {})) {
    std::move(callback).Run(extensions);
  }
}

}  // namespace password_manager
