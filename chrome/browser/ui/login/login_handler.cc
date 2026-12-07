// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/login/login_handler.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "build/build_config.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/tab_contents/tab_util.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/password_manager/core/browser/browser_save_password_progress_logger.h"
#include "components/password_manager/core/browser/http_auth_manager.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/auth.h"
#include "net/base/host_port_pair.h"
#include "net/base/load_flags.h"
#include "net/http/http_auth_scheme.h"
#include "net/http/http_transaction_factory.h"
#include "net/url_request/url_request_context.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "third_party/blink/public/common/loader/network_utils.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/text_elider.h"
#include "url/origin.h"

using content::BrowserThread;
using content::NavigationController;
using content::WebContents;
using password_manager::PasswordForm;
using password_manager::PasswordString;

namespace {

// All login handlers should be tracked in this global singleton.
using LoginHandlerVector = std::vector<base::WeakPtr<LoginHandler>>;
LoginHandlerVector& GetAllLoginHandlers() {
  static base::NoDestructor<LoginHandlerVector> instance;
  return *instance;
}

}  // namespace

// ----------------------------------------------------------------------------
// LoginHandler

LoginHandler::LoginModelData::LoginModelData(
    password_manager::HttpAuthManager* login_model,
    const password_manager::PasswordForm& observed_form)
    : model(login_model), form(observed_form) {
  CHECK(model, base::NotFatalUntil::M162);
}

LoginHandler::~LoginHandler() {
  PrepareForDestruction();

  password_manager::HttpAuthManager* http_auth_manager =
      GetHttpAuthManagerForLogin();
  if (http_auth_manager) {
    http_auth_manager->OnPasswordFormDismissed();
  }
}

// static
std::vector<LoginHandler*> LoginHandler::GetAllLoginHandlersForTest() {
  std::vector<LoginHandler*> output;
  for (auto& weak_ptr : GetAllLoginHandlers()) {
    if (weak_ptr) {
      output.push_back(weak_ptr.get());
    }
  }
  return output;
}

void LoginHandler::SetAuth(std::u16string_view username,
                           std::u16string_view password) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  std::unique_ptr<password_manager::BrowserSavePasswordProgressLogger> logger;
  password_manager::PasswordManagerClient* client =
      GetPasswordManagerClientFromWebContent();
  autofill::LogManager* log_manager =
      client ? client->GetCurrentLogManager() : nullptr;
  if (log_manager && log_manager->IsLoggingActive()) {
    logger =
        std::make_unique<password_manager::BrowserSavePasswordProgressLogger>(
            log_manager);
    logger->LogMessage(
        autofill::SavePasswordProgressLogger::STRING_SET_AUTH_METHOD);
  }

  bool already_handled = WasAuthHandled();
  if (logger) {
    logger->LogBoolean(
        autofill::SavePasswordProgressLogger::STRING_AUTHENTICATION_HANDLED,
        already_handled);
  }
  if (already_handled) {
    return;
  }

  // Tell the http-auth manager the credentials were submitted / accepted.
  net::AuthCredentials credentials{std::u16string(username),
                                   std::u16string(password)};
  if (password_manager::HttpAuthManager* httpauth_manager =
          GetHttpAuthManagerForLogin()) {
    password_form_.username_value = credentials.username();
    // TODO(crbug.com/513276101): Explicit construction of std::u16string
    // R-Value to be removed once AuthCredentials converted to use
    // PasswordString
    password_form_.password_value =
        PasswordString(std::u16string(credentials.password()));
    httpauth_manager->OnPasswordFormSubmitted(password_form_);
    if (logger) {
      logger->LogPasswordForm(
          autofill::SavePasswordProgressLogger::STRING_LOGINHANDLER_FORM,
          password_form_);
    }
  }

  // Release `logger` before notifying other handlers or closing the dialog, as
  // either may synchronously destroy `web_contents_` and its `LogManager`.
  logger.reset();

  base::WeakPtr<LoginHandler> weak_this = weak_factory_.GetWeakPtr();
  content::LoginDelegate::LoginAuthRequiredCallback callback =
      std::move(auth_required_callback_);

  // Calling NotifyAuthSupplied() first allows other LoginHandler instances to
  // call CloseContents() before us. Closing dialogs in the opposite order as
  // they were created avoids races where remaining dialogs in the same tab may
  // be briefly displayed to the user before they are removed.
  if (web_contents_) {
    NotifyAuthSupplied(credentials.username(), credentials.password());
    if (!weak_this) {
      return;
    }
  }
  CloseContents();
  if (!weak_this) {
    return;
  }
  std::move(callback).Run(std::move(credentials));
}

void LoginHandler::CancelAuth(bool notify_others) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  if (WasAuthHandled()) {
    return;
  }

  base::WeakPtr<LoginHandler> weak_this = weak_factory_.GetWeakPtr();
  content::LoginDelegate::LoginAuthRequiredCallback callback =
      std::move(auth_required_callback_);

  if (notify_others) {
    NotifyAuthCancelled();
    if (!weak_this) {
      return;
    }
  }

  CloseContents();
  if (!weak_this) {
    return;
  }
  std::move(callback).Run(std::nullopt);
}

LoginHandler::LoginHandler(
    const net::AuthChallengeInfo& auth_info,
    content::WebContents* web_contents,
    content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback)
    : web_contents_(web_contents->GetWeakPtr()),
      auth_info_(auth_info),
      auth_required_callback_(std::move(auth_required_callback)) {
  GetAllLoginHandlers().push_back(weak_factory_.GetWeakPtr());
}

void LoginHandler::NotifyAuthNeeded() {
  // Only used by tests. This is being refactored. https://crbug.com/40870289.
}

void LoginHandler::NotifyAuthSupplied(std::u16string_view username,
                                      std::u16string_view password) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  CHECK(WasAuthHandled(), base::NotFatalUntil::M162);

  NotifyOtherHandlers(/*supplied=*/true, weak_factory_.GetWeakPtr(),
                      web_contents_, auth_info_, username, password);
}

void LoginHandler::NotifyAuthCancelled() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  CHECK(WasAuthHandled(), base::NotFatalUntil::M162);

  NotifyOtherHandlers(/*supplied=*/false, weak_factory_.GetWeakPtr(),
                      web_contents_, auth_info_, /*username=*/{},
                      /*password=*/{});
}

void LoginHandler::PrepareForDestruction() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  std::erase_if(GetAllLoginHandlers(),
                [this](const base::WeakPtr<LoginHandler>& handler) {
                  return !handler || handler.get() == this;
                });
  weak_factory_.InvalidateWeakPtrs();
  auth_required_callback_.Reset();
}

// static
void LoginHandler::NotifyOtherHandlers(
    bool supplied,
    base::WeakPtr<LoginHandler> source_handler,
    base::WeakPtr<content::WebContents> source_web_contents,
    const net::AuthChallengeInfo& source_auth_info,
    std::u16string_view username,
    std::u16string_view password) {
  if (!source_web_contents) {
    return;
  }
  const LoginHandlerVector& all_handlers = GetAllLoginHandlers();
  if (all_handlers.empty() ||
      (all_handlers.size() == 1 &&
       all_handlers.front().get() == source_handler.get())) {
    return;
  }

  content::RenderFrameHost* source_main_frame =
      source_web_contents->GetPrimaryMainFrame();
  content::StoragePartition* source_partition =
      source_main_frame ? source_main_frame->GetStoragePartition() : nullptr;
  if (!source_partition) {
    return;
  }
  content::BrowserContext* source_browser_context =
      source_web_contents->GetBrowserContext();

  // Snapshot source metadata, credentials, and the handler list onto the stack
  // before notifying peers, since peer teardown may synchronously destroy
  // `source_handler`, `source_web_contents`, or the view backing `username` and
  // `password`. Keep notifying the remaining handlers even if that happens, so
  // that matching prompts in other tabs are not left open.
  // `source_browser_context` and `source_partition` are only compared by
  // identity in OtherHandlerFinished() and are never dereferenced.
  const net::AuthChallengeInfo auth_info_copy = source_auth_info;
  const std::u16string username_copy(username);
  const std::u16string password_copy(password);
  // Intentionally make a copy to avoid issues with iterator invalidation.
  LoginHandlerVector vec = all_handlers;
  for (auto& weak_login_handler : vec) {
    if (weak_login_handler &&
        weak_login_handler.get() != source_handler.get()) {
      weak_login_handler->OtherHandlerFinished(supplied, source_browser_context,
                                               source_partition, auth_info_copy,
                                               username_copy, password_copy);
    }
  }
}

void LoginHandler::OtherHandlerFinished(
    bool supplied,
    content::BrowserContext* source_browser_context,
    content::StoragePartition* source_partition,
    const net::AuthChallengeInfo& source_auth_info,
    std::u16string_view username,
    std::u16string_view password) {
  // Break out early if we aren't interested in the notification.
  if (!web_contents_ || !source_browser_context || !source_partition ||
      WasAuthHandled()) {
    return;
  }

  // Only listen to notifications within a single BrowserContext.
  if (source_browser_context != web_contents_->GetBrowserContext()) {
    return;
  }

  // Only handle notification for the identical auth info. When comparing
  // AuthChallengeInfos, ignore path because the same credentials can be used
  // for different paths.
  if (!auth_info().MatchesExceptPath(source_auth_info)) {
    return;
  }

  // Ignore login notification events from other StoragePartitions.
  // TODO(crbug.com/40202416): Getting the StoragePartition from the WebContents
  // is fine for now, but we'll need to plumb frame information to LoginHandler
  // as part of removing the multi-WebContents architecture.
  content::RenderFrameHost* main_frame = web_contents_->GetPrimaryMainFrame();
  content::StoragePartition* partition =
      main_frame ? main_frame->GetStoragePartition() : nullptr;
  if (source_partition != partition) {
    return;
  }

  // Set or cancel the auth in this handler.
  if (supplied) {
    SetAuth(username, password);
  } else {
    CancelAuth(/*notify_others=*/true);
  }
}

password_manager::PasswordManagerClient*
LoginHandler::GetPasswordManagerClientFromWebContent() {
  if (!web_contents_) {
    return nullptr;
  }
  password_manager::PasswordManagerClient* client =
      ChromePasswordManagerClient::FromWebContents(web_contents_.get());
  return client;
}

password_manager::HttpAuthManager* LoginHandler::GetHttpAuthManagerForLogin() {
  password_manager::PasswordManagerClient* client =
      GetPasswordManagerClientFromWebContent();
  return client ? client->GetHttpAuthManager() : nullptr;
}

// Returns whether authentication had been handled (SetAuth or CancelAuth).
bool LoginHandler::WasAuthHandled() const {
  return auth_required_callback_.is_null();
}

// Closes the view_contents from the UI loop.
void LoginHandler::CloseContents() {
  CloseDialog();
}

// static
std::string LoginHandler::GetSignonRealm(
    const GURL& url,
    const net::AuthChallengeInfo& auth_info) {
  std::string signon_realm;
  if (auth_info.is_proxy) {
    // Historically we've been storing the signon realm for proxies using
    // net::HostPortPair::ToString().
    net::HostPortPair host_port_pair =
        net::HostPortPair::FromURL(auth_info.challenger.GetURL());
    signon_realm = host_port_pair.ToString();
    signon_realm.append("/");
  } else {
    // Take scheme, host, and port from the url.
    signon_realm = url.DeprecatedGetOriginAsURL().spec();
    // This ends with a "/".
  }
  signon_realm.append(auth_info.realm);
  return signon_realm;
}

// static
PasswordForm LoginHandler::MakeInputForPasswordManager(
    const GURL& request_url,
    const net::AuthChallengeInfo& auth_info) {
  PasswordForm dialog_form;
  if (base::EqualsCaseInsensitiveASCII(auth_info.scheme,
                                       net::kBasicAuthScheme)) {
    dialog_form.scheme = PasswordForm::Scheme::kBasic;
  } else if (base::EqualsCaseInsensitiveASCII(auth_info.scheme,
                                              net::kDigestAuthScheme)) {
    dialog_form.scheme = PasswordForm::Scheme::kDigest;
  } else {
    dialog_form.scheme = PasswordForm::Scheme::kOther;
  }
  dialog_form.url = auth_info.challenger.GetURL();
  CHECK(auth_info.is_proxy ||
        auth_info.challenger == url::SchemeHostPort(request_url));
  dialog_form.signon_realm = GetSignonRealm(dialog_form.url, auth_info);
  return dialog_form;
}

// static
void LoginHandler::GetDialogStrings(const GURL& request_url,
                                    const net::AuthChallengeInfo& auth_info,
                                    std::u16string* authority,
                                    std::u16string* explanation) {
  GURL authority_url;

  if (auth_info.is_proxy) {
    *authority = l10n_util::GetStringFUTF16(
        IDS_LOGIN_DIALOG_PROXY_AUTHORITY,
        url_formatter::FormatUrlForSecurityDisplay(
            auth_info.challenger.GetURL(), url_formatter::SchemeDisplay::SHOW));
    authority_url = auth_info.challenger.GetURL();
  } else {
    *authority = url_formatter::FormatUrlForSecurityDisplay(request_url);
#if BUILDFLAG(IS_ANDROID)
    // Android concatenates with a space rather than displaying on two separate
    // lines, so it needs some surrounding text.
    *authority =
        l10n_util::GetStringFUTF16(IDS_LOGIN_DIALOG_AUTHORITY, *authority);
#endif
    authority_url = request_url;
  }

  if (!network::IsUrlPotentiallyTrustworthy(authority_url)) {
    // TODO(asanka): The string should be different for proxies and servers.
    // http://crbug.com/40473278
    *explanation = l10n_util::GetStringUTF16(IDS_LOGIN_DIALOG_NOT_PRIVATE);
  } else {
    explanation->clear();
  }
}

void LoginHandler::ShowLoginPrompt(const GURL& request_url) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  std::u16string authority;
  std::u16string explanation;
  GetDialogStrings(request_url, auth_info(), &authority, &explanation);

  password_manager::HttpAuthManager* httpauth_manager =
      GetHttpAuthManagerForLogin();

  if (!httpauth_manager) {
    // If there is no password manager, then show a view with no password
    // manager hooked up.
    BuildViewAndNotify(authority, explanation, nullptr);
    return;
  }

  password_manager::PasswordManagerClient* client =
      GetPasswordManagerClientFromWebContent();
  autofill::LogManager* log_manager =
      client ? client->GetCurrentLogManager() : nullptr;
  if (log_manager && log_manager->IsLoggingActive()) {
    password_manager::BrowserSavePasswordProgressLogger logger(log_manager);
    logger.LogMessage(
        autofill::SavePasswordProgressLogger::STRING_SHOW_LOGIN_PROMPT_METHOD);
  }

  PasswordForm observed_form(
      MakeInputForPasswordManager(request_url, auth_info()));
  LoginModelData model_data(httpauth_manager, observed_form);
  BuildViewAndNotify(authority, explanation, &model_data);
}

void LoginHandler::BuildViewAndNotify(
    const std::u16string& authority,
    const std::u16string& explanation,
    LoginHandler::LoginModelData* login_model_data) {
  if (login_model_data) {
    password_form_ = *login_model_data->form;
  }
  base::WeakPtr<LoginHandler> weak_this = weak_factory_.GetWeakPtr();
  bool success = BuildViewImpl(authority, explanation, login_model_data);
  if (!weak_this) {
    return;
  }
  if (success) {
    NotifyAuthNeeded();
  } else {
    // CancelAuth results in synchronous destruction of `this`. As building the
    // view happens synchronously, we dispatch the cancellation to avoid
    // re-entrancy into the calling code.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&LoginHandler::CancelAuth, weak_this,
                                  /*notify_others=*/false));
  }
}
