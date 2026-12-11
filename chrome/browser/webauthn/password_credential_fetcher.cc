// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/password_credential_fetcher.h"

#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_string.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/is_potentially_trustworthy.h"
#include "url/origin.h"

using content::RenderFrameHost;
using content::WebContents;
using password_manager::PasswordForm;
using password_manager::PasswordFormDigest;

namespace {

PasswordFormDigest GetSynthesizedFormForOrigin(const url::Origin& origin) {
  PasswordFormDigest digest{PasswordForm::Scheme::kHtml, std::string(),
                            origin.GetURL()};
  digest.signon_realm = digest.url.spec();
  return digest;
}

}  // namespace

std::unique_ptr<PasswordCredentialFetcher> PasswordCredentialFetcher::Create(
    RenderFrameHost* rfh) {
  if (instance_for_testing_) {
    return base::WrapUnique(std::exchange(instance_for_testing_, nullptr));
  }
  return base::WrapUnique(new PasswordCredentialFetcher(rfh));
}

std::unique_ptr<PasswordCredentialFetcher>
PasswordCredentialFetcher::CreateForTesting(
    RenderFrameHost* rfh,
    std::unique_ptr<password_manager::FormFetcher> form_fetcher,
    password_manager::PasswordManagerClient* client) {
  auto fetcher = base::WrapUnique(new PasswordCredentialFetcher(rfh));
  fetcher->form_fetcher_ = std::move(form_fetcher);
  fetcher->pwm_client_for_testing_ = client;
  return fetcher;
}

PasswordCredentialFetcher::~PasswordCredentialFetcher() = default;

void PasswordCredentialFetcher::FetchPasswords(
    const url::Origin& origin,
    PasswordCredentialsReceivedCallback callback) {
  CHECK(!callback_);
  callback_ = std::move(callback);
  password_manager::PasswordManagerClient* client = GetPasswordManagerClient();
  // Enforces Password Manager filling policy (opaque/untrustworthy origins,
  // cert errors, unsafe content, blocklist, etc.) on Desktop and as
  // defense-in-depth for Android's Touch-To-Fill path (Android CredMan-only
  // requests do not use PasswordCredentialFetcher and are gated in
  // Fido2CredentialRequest).
  if (!net::IsOriginPotentiallyTrustworthy(origin) || !client ||
      !client->IsFillingEnabled(origin)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&PasswordCredentialFetcher::OnEmptyFetchResult,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  CreateFormFetcher(origin, client);
  form_fetcher_->Fetch();
  form_fetcher_->AddConsumer(this);
}

void PasswordCredentialFetcher::UpdateDateLastUsed(
    const std::u16string& username,
    const password_manager::PasswordString& password) {
  CHECK(form_fetcher_);

  password_manager::PasswordManagerClient* client = GetPasswordManagerClient();
  if (!client) {
    return;
  }

  for (const auto& match : form_fetcher_->GetBestMatches()) {
    if (match.username_value == username && match.password_value == password) {
      PasswordForm updated_form = password_manager::ToPasswordForm(match);
      updated_form.date_last_used = base::Time::Now();
      if ((updated_form.in_store &
           password_manager::PasswordForm::Store::kProfileStore) !=
          password_manager::PasswordForm::Store::kNotSet) {
        if (auto* store = client->GetProfilePasswordStore()) {
          store->UpdateLogin(password_manager::FromPasswordForm(updated_form));
        }
      }
      if ((updated_form.in_store &
           password_manager::PasswordForm::Store::kAccountStore) !=
          password_manager::PasswordForm::Store::kNotSet) {
        if (auto* store = client->GetAccountPasswordStore()) {
          store->UpdateLogin(password_manager::FromPasswordForm(updated_form));
        }
      }
    }
  }
}

void PasswordCredentialFetcher::SetInstanceForTesting(
    PasswordCredentialFetcher* instance) {
  instance_for_testing_ = instance;
}

PasswordCredentialFetcher::PasswordCredentialFetcher(RenderFrameHost* rfh)
    : rfh_(rfh) {}

void PasswordCredentialFetcher::OnFetchCompleted() {
  CHECK(callback_);
  PasswordCredentials credentials;
  std::ranges::transform(form_fetcher_->GetBestMatches(),
                         std::back_inserter(credentials),
                         [](const password_manager::StoredCredential& cred) {
                           return std::make_unique<PasswordForm>(
                               password_manager::ToPasswordForm(cred));
                         });
  std::erase_if(credentials, [](const std::unique_ptr<PasswordForm>& form) {
    return form->IsFederatedCredential() || form->username_value.empty();
  });
  std::move(callback_).Run(std::move(credentials));
}

void PasswordCredentialFetcher::OnEmptyFetchResult() {
  CHECK(callback_);
  std::move(callback_).Run({});
}

void PasswordCredentialFetcher::CreateFormFetcher(
    const url::Origin& origin,
    password_manager::PasswordManagerClient* client) {
  if (form_fetcher_) {
    return;
  }
  form_fetcher_ = std::make_unique<password_manager::FormFetcherImpl>(
      GetSynthesizedFormForOrigin(origin), client,
      /*should_migrate_http_passwords=*/false);
}

password_manager::PasswordManagerClient*
PasswordCredentialFetcher::GetPasswordManagerClient() const {
  if (pwm_client_for_testing_) {
    return pwm_client_for_testing_;
  }
  WebContents* web_contents = WebContents::FromRenderFrameHost(rfh_);

  if (!web_contents) {
    return nullptr;
  }

  return ChromePasswordManagerClient::FromWebContents(web_contents);
}

PasswordCredentialFetcher* PasswordCredentialFetcher::instance_for_testing_ =
    nullptr;
