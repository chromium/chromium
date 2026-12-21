// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"

#include <algorithm>
#include <memory>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/multilogin_parameters.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/set_accounts_in_cookie_result.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "google_apis/gaia/gaia_auth_fetcher.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/feature_list.h"
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace contextual_tasks {

namespace {

content::StoragePartitionConfig GetContextualTasksStoragePartitionConfig(
    content::BrowserContext* browser_context) {
  // This storage partition must match the partition attribute in
  // chrome/browser/resources/contextual_tasks/app.html.ts:
  // "persist:contextual-tasks".
  return content::StoragePartitionConfig::Create(
      browser_context, "contextual-tasks",
      /*partition_name=*/"contextual-tasks",
      /*in_memory=*/false);
}

}  // namespace

ContextualTasksCookieSynchronizer::ContextualTasksCookieSynchronizer(
    content::BrowserContext* context,
    signin::IdentityManager* identity_manager)
    : context_(context), identity_manager_(identity_manager) {
  CHECK(context_);
  // `identity_manager` can be nullptr in tests.
  if (identity_manager_) {
    observation_.Observe(identity_manager_);
  }
}

ContextualTasksCookieSynchronizer::~ContextualTasksCookieSynchronizer() =
    default;

std::unique_ptr<GaiaAuthFetcher>
ContextualTasksCookieSynchronizer::CreateGaiaAuthFetcherForPartition(
    GaiaAuthConsumer* consumer,
    const gaia::GaiaSource& source) {
  return std::make_unique<GaiaAuthFetcher>(
      consumer, source,
      GetStoragePartition()->GetURLLoaderFactoryForBrowserProcess());
}

network::mojom::CookieManager*
ContextualTasksCookieSynchronizer::GetCookieManagerForPartition() {
  return GetStoragePartition()->GetCookieManagerForBrowserProcess();
}

signin::PartitionSuffix ContextualTasksCookieSynchronizer::GetPartitionSuffix()
    const {
  return signin::PartitionSuffix::kContextualTasks;
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
network::mojom::DeviceBoundSessionManager*
ContextualTasksCookieSynchronizer::GetDeviceBoundSessionManagerForPartition() {
  if (!base::FeatureList::IsEnabled(
          switches::
              kEnableOAuthMultiloginStandardCookiesBindingForSecondaryPartitions)) {
    return nullptr;
  }
  return GetStoragePartition()->GetDeviceBoundSessionManager();
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void ContextualTasksCookieSynchronizer::CopyCookiesToWebviewStoragePartition(
    base::OnceClosure callback) {
  CHECK(!callback.is_null());
  pending_cookie_sync_completion_callbacks_.push_back(std::move(callback));

  if (cookie_loader_) {
    // A request is in progress already.
    return;
  }

  if (!identity_manager_) {
    CompleteAuth(/*is_success=*/false);
    return;
  }

  // Set a timeout to avoid hanging if multilogin hangs.
  timeout_.Start(FROM_HERE, kCookieSyncDefaultTimeout,
                 base::BindOnce(&ContextualTasksCookieSynchronizer::OnTimeout,
                                base::Unretained(this)));

  if (!GetStoragePartition()) {
    CompleteAuth(/*is_success=*/false);
    return;
  }

  BeginCookieSync();
}

void ContextualTasksCookieSynchronizer::ClearCookiesFromWebviewStoragePartition(
    base::OnceClosure callback) {
  CHECK(!callback.is_null());
  // Abort any in-flight sync so it can't re-add the account's cookies after
  // they are cleared.
  if (cookie_loader_) {
    CompleteAuth(/*is_success=*/false);
  }
  content::StoragePartition* partition = GetStoragePartition();
  if (!partition) {
    std::move(callback).Run();
    return;
  }
  // Clear the partition's device bound sessions along with its cookies, as the
  // sync may have bound the account's cookies to the device (see
  // `GetDeviceBoundSessionManagerForPartition()`). Unlike
  // `CookieManager::DeleteCookies()`, this also runs `callback` if the network
  // service crashes.
  partition->ClearData(
      content::StoragePartition::REMOVE_DATA_MASK_COOKIES |
          content::StoragePartition::REMOVE_DATA_MASK_DEVICE_BOUND_SESSIONS,
      blink::StorageKey(), base::Time(), base::Time::Max(),
      std::move(callback));
}

void ContextualTasksCookieSynchronizer::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  observation_.Reset();
  cookie_loader_.reset();
}

void ContextualTasksCookieSynchronizer::BeginCookieSync() {
  CHECK(identity_manager_);
  // We only need primary account authentication in the webview, and only while
  // its credentials are valid.
  if (!IsSignedInToBrowserWithValidCredentials(identity_manager_)) {
    CompleteAuth(/*is_success=*/false);
    return;
  }
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);

  // Don't sign the webview back in once the primary account is known to be
  // signed out on the web, e.g. after a web sign-out that
  // `ClearCookiesFromWebviewStoragePartition()` cleared from the partition.
  const signin::AccountsInCookieJarInfo cookie_jar =
      identity_manager_->GetAccountsInCookieJar();
  if (cookie_jar.AreAccountsFresh() &&
      std::ranges::none_of(cookie_jar.GetPotentiallyInvalidSignedInAccounts(),
                           [&](const gaia::ListedAccount& account) {
                             return account.gaia_id == primary_account.gaia;
                           })) {
    CompleteAuth(/*is_success=*/false);
    return;
  }

  signin::MultiloginParameters parameters = {
      gaia::MultiloginMode::MULTILOGIN_UPDATE_COOKIE_ACCOUNTS_ORDER,
      {primary_account.account_id}};

  // Use kChrome source with a suffix.
  gaia::GaiaSource source(gaia::GaiaSource::kChrome, "contextual-tasks");

  cookie_loader_ =
      identity_manager_->GetAccountsCookieMutator()
          ->SetAccountsInCookieForPartition(
              this, parameters, source,
              base::BindOnce(&ContextualTasksCookieSynchronizer::OnAuthFinished,
                             weak_ptr_factory_.GetWeakPtr()));
}

void ContextualTasksCookieSynchronizer::OnAuthFinished(
    signin::SetAccountsInCookieResult cookie_result) {
  switch (cookie_result) {
    case signin::SetAccountsInCookieResult::kSuccess:
      CompleteAuth(/*is_success=*/true);
      break;
    case signin::SetAccountsInCookieResult::kTransientError:
      CompleteAuth(/*is_success=*/false);
      break;
    case signin::SetAccountsInCookieResult::kPersistentError:
      CompleteAuth(/*is_success=*/false);
      break;
  }
}

void ContextualTasksCookieSynchronizer::OnTimeout() {
  // TODO(crbug.com/40284489): Add UMA metrics if needed.
  CompleteAuth(/*is_success=*/false);
}

void ContextualTasksCookieSynchronizer::CompleteAuth(bool is_success) {
  timeout_.Stop();
  cookie_loader_.reset();
  auto callbacks = std::move(pending_cookie_sync_completion_callbacks_);
  for (auto& callback : callbacks) {
    std::move(callback).Run();
  }
}

content::StoragePartition*
ContextualTasksCookieSynchronizer::GetStoragePartition() {
  content::StoragePartition* partition = context_->GetStoragePartition(
      GetContextualTasksStoragePartitionConfig(context_));
  return partition;
}

}  // namespace contextual_tasks
