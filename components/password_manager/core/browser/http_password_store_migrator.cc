// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/http_password_store_migrator.h"

#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/not_fatal_until.h"
#include "base/strings/strcat.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/smart_bubble_stats_store.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace password_manager {

namespace {

// Helper method that allows us to pass WeakPtrs to |PasswordStoreConsumer|
// obtained via |GetWeakPtr|. This is not possible otherwise.
void OnHSTSQueryResultHelper(
    const base::WeakPtr<PasswordStoreConsumer>& migrator,
    HSTSResult is_hsts) {
  if (migrator) {
    static_cast<HttpPasswordStoreMigrator*>(migrator.get())
        ->OnHSTSQueryResult(is_hsts);
  }
}

}  // namespace

HttpPasswordStoreMigrator::HttpPasswordStoreMigrator(
    const url::Origin& https_origin,
    PasswordStoreInterface* store,
    network::mojom::NetworkContext* network_context,
    Consumer* consumer)
    : store_(store), consumer_(consumer) {
  DCHECK(store_);
  CHECK(!https_origin.opaque(), base::NotFatalUntil::M163);
  CHECK_EQ(https_origin.scheme(), url::kHttpsScheme, base::NotFatalUntil::M163);

  GURL::Replacements rep;
  rep.SetSchemeStr(url::kHttpScheme);
  GURL http_origin = https_origin.GetURL().ReplaceComponents(rep);
  PasswordFormDigest form(PasswordForm::Scheme::kHtml,
                          http_origin.DeprecatedGetOriginAsURL().spec(),
                          http_origin);
  http_origin_domain_ = url::Origin::Create(http_origin);
  store_->GetLogins(form, weak_ptr_factory_.GetWeakPtr());

  PostHSTSQueryForHostAndNetworkContext(
      https_origin, network_context,
      base::BindOnce(&OnHSTSQueryResultHelper, weak_ptr_factory_.GetWeakPtr()));
}

HttpPasswordStoreMigrator::~HttpPasswordStoreMigrator() = default;

PasswordForm HttpPasswordStoreMigrator::MigrateHttpFormToHttps(
    const PasswordForm& http_form) {
  CHECK(http_form.url.is_valid() && http_form.url.SchemeIs(url::kHttpScheme),
        base::NotFatalUntil::M163);

  PasswordForm https_form = http_form;
  GURL::Replacements rep;
  rep.SetSchemeStr(url::kHttpsScheme);
  https_form.url = http_form.url.ReplaceComponents(rep);

  // Only replace the scheme of the signon_realm in case it is HTTP. Do not
  // change the signon_realm for federated credentials.
  if (GURL(http_form.signon_realm).SchemeIs(url::kHttpScheme)) {
    https_form.signon_realm =
        base::StrCat({url::kHttpsScheme, url::kStandardSchemeSeparator,
                      password_manager_util::GetSignonRealmWithProtocolExcluded(
                          https_form)});
  }
  // If |action| is not HTTPS then it's most likely obsolete. Otherwise, it
  // may still be valid.
  if (!http_form.action.SchemeIs(url::kHttpsScheme)) {
    https_form.action = https_form.url;
  }
  https_form.form_data = autofill::FormData();
  https_form.generation_upload_status =
      PasswordForm::GenerationUploadStatus::kNoSignalSent;
  if (https_form.type != PasswordForm::Type::kReceivedViaSharing) {
    https_form.skip_zero_click = false;
  }
  return https_form;
}

void HttpPasswordStoreMigrator::OnGetPasswordStoreResultsOrErrorFrom(
    PasswordStoreInterface* store,
    base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
        results_or_error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (results_or_error) {
    results_ = ToPasswordForms(std::move(*results_or_error));
  }
  got_password_store_results_ = true;

  if (got_hsts_query_result_) {
    ProcessPasswordStoreResults();
  }
}

void HttpPasswordStoreMigrator::OnHSTSQueryResult(HSTSResult is_hsts) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  mode_ = (is_hsts == HSTSResult::kYes) ? HttpPasswordMigrationMode::kMove
                                        : HttpPasswordMigrationMode::kCopy;
  got_hsts_query_result_ = true;

  if (is_hsts == HSTSResult::kYes) {
    SmartBubbleStatsStore* stats_store = store_->GetSmartBubbleStatsStore();
    if (stats_store) {
      stats_store->RemoveSiteStats(http_origin_domain_.GetURL());
    }
  }

  if (got_password_store_results_) {
    ProcessPasswordStoreResults();
  }
}

void HttpPasswordStoreMigrator::ProcessPasswordStoreResults() {
  // Only migrate exact-match HTTP credentials. `GetLogins()` also returns HTTP
  // "Never save" (`blocked_by_user`) entries, which should not carry over to
  // HTTPS or be counted as migrated passwords. Exact matching compares
  // `signon_realm`, which can disagree with `url` for persisted or synced
  // entries, so skip entries whose URL is invalid or not HTTP.
  std::erase_if(results_, [](const PasswordForm& form) {
    return form.blocked_by_user ||
           password_manager_util::GetMatchType(form) !=
               password_manager_util::GetLoginMatchType::kExact ||
           !form.url.is_valid() || !form.url.SchemeIs(url::kHttpScheme);
  });

  // Add the new credentials to the password store. The HTTP forms are
  // removed iff |mode_| == MigrationMode::MOVE.
  for (auto& form : results_) {
    PasswordForm new_form =
        HttpPasswordStoreMigrator::MigrateHttpFormToHttps(form);
    store_->AddLogin(password_manager::FromPasswordForm(new_form));

    if (mode_ == HttpPasswordMigrationMode::kMove) {
      store_->RemoveLogin(FROM_HERE, password_manager::FromPasswordForm(form));
    }
    form = std::move(new_form);
  }

  // Only log data if there was at least one migrated password.
  if (!results_.empty()) {
    base::UmaHistogramCounts100("PasswordManager.HttpPasswordMigrationCount2",
                                results_.size());
    base::UmaHistogramEnumeration("PasswordManager.HttpPasswordMigrationMode2",
                                  mode_);
  }

  if (consumer_) {
    consumer_->ProcessMigratedForms(std::move(results_));
  }
}

}  // namespace password_manager
