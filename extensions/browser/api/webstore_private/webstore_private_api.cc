// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/webstore_private/webstore_private_api.h"

#include <stddef.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/callback_list.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/values_util.h"
#include "base/lazy_instance.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/values.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "build/chromeos_buildflags.h"
#include "components/crx_file/id_util.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/keyed_service/content/browser_context_keyed_service_shutdown_notifier_factory.h"
#include "components/keyed_service/core/keyed_service_shutdown_notifier.h"
#include "components/policy/core/common/cloud/cloud_policy_manager.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/safe_browsing/buildflags.h"
#include "components/safe_browsing/content/browser/navigation_observer/safe_browsing_navigation_observer_manager.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/gpu_feature_checker.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api/management/management_api.h"
#include "extensions/browser/api/webstore_private/webstore_private_api_delegate.h"
#include "extensions/browser/extension_allowlist.h"
#include "extensions/browser/extension_dialog_auto_confirm.h"
#include "extensions/browser/extension_function_constants.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/install_approval.h"
#include "extensions/browser/install_prompt_data.h"
#include "extensions/browser/install_tracker.h"
#include "extensions/browser/pref_names.h"
#include "extensions/browser/scoped_active_install.h"
#include "extensions/browser/supervised_user_extensions_delegate.h"
#include "extensions/browser/ui_util.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/manifest_handlers/permissions_parser.h"
#include "extensions/common/permissions/permission_set.h"
#include "extensions/strings/grit/extensions_strings.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/load_flags.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/enterprise/browser/promotion/promotion_eligibility_checker.h"  // nogncheck
#include "components/enterprise/browser/promotion/promotion_prefs.h"
#include "components/enterprise/promotion_types.h"
#include "components/policy/proto/device_management_backend.pb.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "base/time/time.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using safe_browsing::SafeBrowsingNavigationObserverManager;

namespace extensions {

namespace BeginInstallWithManifest3 =
    api::webstore_private::BeginInstallWithManifest3;
namespace CompleteInstall = api::webstore_private::CompleteInstall;
namespace GetBrowserLogin = api::webstore_private::GetBrowserLogin;
namespace GetExtensionStatus = api::webstore_private::GetExtensionStatus;
namespace GetIsLauncherEnabled = api::webstore_private::GetIsLauncherEnabled;
namespace GetStoreLogin = api::webstore_private::GetStoreLogin;
namespace GetWebGLStatus = api::webstore_private::GetWebGLStatus;
namespace IsPendingCustodianApproval =
    api::webstore_private::IsPendingCustodianApproval;
namespace IsInIncognitoMode = api::webstore_private::IsInIncognitoMode;
namespace SetStoreLogin = api::webstore_private::SetStoreLogin;
namespace GetFullChromeVersion = api::webstore_private::GetFullChromeVersion;

namespace {

static std::vector<KeyedServiceBaseFactory*>
GetAdditionalWebstorePrivateAPIFactoryDependencies() {
  std::vector<KeyedServiceBaseFactory*> dependencies;
  dependencies.push_back(ManagementAPI::GetFactoryInstance());
  return dependencies;
}

class PendingApprovalsShutdownNotifierFactory
    : public BrowserContextKeyedServiceShutdownNotifierFactory {
 public:
  static PendingApprovalsShutdownNotifierFactory* GetInstance() {
    static base::NoDestructor<PendingApprovalsShutdownNotifierFactory>
        s_factory;
    return s_factory.get();
  }

  // No copying.
  PendingApprovalsShutdownNotifierFactory(
      const PendingApprovalsShutdownNotifierFactory&) = delete;
  PendingApprovalsShutdownNotifierFactory& operator=(
      const PendingApprovalsShutdownNotifierFactory&) = delete;

 private:
  friend class base::NoDestructor<PendingApprovalsShutdownNotifierFactory>;
  PendingApprovalsShutdownNotifierFactory()
      : BrowserContextKeyedServiceShutdownNotifierFactory("PendingApprovals") {
    // This set of dependencies mirrors the dependencies of the webstore API.
    // Since this is a helper class for that API, it implicitly depends on the
    // same set of functionality.
    auto* delegate =
        ExtensionsAPIClient::Get()->GetWebstorePrivateAPIDelegate();
    for (auto* factory : delegate->GetWebStoreAPIFactoryDependencies()) {
      DependsOn(factory);
    }

    for (auto* factory : GetAdditionalWebstorePrivateAPIFactoryDependencies()) {
      DependsOn(factory);
    }
  }

  content::BrowserContext* GetBrowserContextToUse(
      content::BrowserContext* context) const override {
    return ExtensionsBrowserClient::Get()->GetContextOwnInstance(context);
  }
};

// Holds the Approvals between the time we prompt and start the installs.
class PendingApprovals {
 public:
  PendingApprovals() = default;

  PendingApprovals(const PendingApprovals&) = delete;
  PendingApprovals& operator=(const PendingApprovals&) = delete;

  ~PendingApprovals() = default;

  void PushApproval(std::unique_ptr<InstallApproval> approval);
  std::unique_ptr<InstallApproval> PopApproval(content::BrowserContext* context,
                                               const std::string& id);
  void Clear();

  int GetCount() const { return approvals_.size(); }

 private:
  // Remove pending approvals if the BrowserContext is being destroyed.
  void OnBrowserContextShutdown(content::BrowserContext* context) {
    std::erase_if(approvals_, [context](const auto& approval) {
      return approval->browser_context == context;
    });
    shutdown_subscriptions_.erase(context);
  }

  void MaybeAddShutdownSubscription(content::BrowserContext* context) {
    if (!shutdown_subscriptions_.contains(context)) {
      shutdown_subscriptions_[context] =
          PendingApprovalsShutdownNotifierFactory::GetInstance()
              ->Get(context)
              ->Subscribe(base::BindRepeating(
                  &PendingApprovals::OnBrowserContextShutdown,
                  base::Unretained(this), context));
    }
  }

  // Remove observation if there are no pending approvals
  // for the browser context.
  void MaybeRemoveShutdownSubscription(content::BrowserContext* context) {
    for (const auto& entry : approvals_) {
      if (entry->browser_context == context) {
        return;
      }
    }
    shutdown_subscriptions_.erase(context);
  }

  using ApprovalList = std::vector<std::unique_ptr<InstallApproval>>;

  ApprovalList approvals_;
  std::map<raw_ptr<content::BrowserContext>, base::CallbackListSubscription>
      shutdown_subscriptions_;
};

void PendingApprovals::PushApproval(std::unique_ptr<InstallApproval> approval) {
  MaybeAddShutdownSubscription(approval->browser_context);
  approvals_.push_back(std::move(approval));
}

std::unique_ptr<InstallApproval> PendingApprovals::PopApproval(
    content::BrowserContext* context,
    const std::string& id) {
  for (auto iter = approvals_.begin(); iter != approvals_.end(); ++iter) {
    if (iter->get()->extension_id == id &&
        ExtensionsBrowserClient::Get()->IsSameContext(
            context, iter->get()->browser_context)) {
      std::unique_ptr<InstallApproval> approval = std::move(*iter);
      approvals_.erase(iter);
      MaybeRemoveShutdownSubscription(approval->browser_context);
      return approval;
    }
  }
  return nullptr;
}

void PendingApprovals::Clear() {
  approvals_.clear();
  shutdown_subscriptions_.clear();
}

api::webstore_private::Result WebstoreInstallHelperResultToApiResult(
    WebstoreInstallHelperResultCode result) {
  switch (result) {
    case WebstoreInstallHelperResultCode::kUnknownError:
      return api::webstore_private::Result::kUnknownError;
    case WebstoreInstallHelperResultCode::kIconError:
      return api::webstore_private::Result::kIconError;
    case WebstoreInstallHelperResultCode::kManifestError:
      return api::webstore_private::Result::kManifestError;
  }
  NOTREACHED();
}

static base::LazyInstance<PendingApprovals>::DestructorAtExit
    g_pending_approvals = LAZY_INSTANCE_INITIALIZER;

// A preference set by the web store to indicate login information for
// purchased apps.
const char kWebstoreLogin[] = "extensions.webstore_login";

// Error messages that can be returned by the API.
const char kAlreadyInstalledError[] = "This item is already installed";
const char kWebstoreInvalidIconUrlError[] = "Invalid icon url";
const char kWebstoreInvalidIdError[] = "Invalid id";
const char kWebstoreInvalidManifestError[] = "Invalid manifest";
const char kNoPreviousBeginInstallWithManifestError[] =
    "* does not match a previous call to beginInstallWithManifest3";
const char kWebstoreUserCancelledError[] = "User cancelled install";
const char kWebstoreBlockByPolicy[] =
    "Extension installation is blocked by policy";
const char kIncognitoError[] =
    "Apps cannot be installed in guest/incognito mode";

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
// The number of user gestures to trace back for the referrer chain.
const int kExtensionReferrerUserGestureLimit = 2;
#endif

WebstorePrivateApi::Delegate* test_delegate = nullptr;

// We allow the web store to set a string containing login information when a
// purchase is made, so that when a user logs into sync with a different
// account we can recognize the situation. The Get function returns the login if
// there was previously stored data, or an empty string otherwise. The Set will
// overwrite any previous login.
std::string GetWebstoreLogin(content::BrowserContext* browser_context) {
  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context);
  if (prefs->HasPrefPath(kWebstoreLogin)) {
    return prefs->GetString(kWebstoreLogin);
  }
  return std::string();
}

void SetWebstoreLogin(content::BrowserContext* browser_context,
                      const std::string& login) {
  user_prefs::UserPrefs::Get(browser_context)->SetString(kWebstoreLogin, login);
}

api::webstore_private::ExtensionInstallStatus
ConvertExtensionInstallStatusForAPI(ExtensionInstallStatus status) {
  switch (status) {
    case kCanRequest:
      return api::webstore_private::ExtensionInstallStatus::kCanRequest;
    case kRequestPending:
      return api::webstore_private::ExtensionInstallStatus::kRequestPending;
    case kBlockedByPolicy:
      return api::webstore_private::ExtensionInstallStatus::kBlockedByPolicy;
    case kInstallable:
      return api::webstore_private::ExtensionInstallStatus::kInstallable;
    case kEnabled:
      return api::webstore_private::ExtensionInstallStatus::kEnabled;
    case kDisabled:
      return api::webstore_private::ExtensionInstallStatus::kDisabled;
    case kTerminated:
      return api::webstore_private::ExtensionInstallStatus::kTerminated;
    case kBlocklisted:
      return api::webstore_private::ExtensionInstallStatus::kBlacklisted;
    case kCustodianApprovalRequired:
      return api::webstore_private::ExtensionInstallStatus::
          kCustodianApprovalRequired;
    case kCustodianApprovalRequiredForInstallation:
      return api::webstore_private::ExtensionInstallStatus::
          kCustodianApprovalRequiredForInstallation;
    case kForceInstalled:
      return api::webstore_private::ExtensionInstallStatus::kForceInstalled;
    case kDeprecatedManifestVersion:
      return api::webstore_private::ExtensionInstallStatus::
          kDeprecatedManifestVersion;
    case kCorrupted:
      return api::webstore_private::ExtensionInstallStatus::kCorrupted;
  }
  return api::webstore_private::ExtensionInstallStatus::kNone;
}

// Requests extension by adding the id into the pending list in Profile Prefs if
// available. Returns |kRequestPending| if the request has been added
// successfully. Otherwise, returns the initial extension install status.
ExtensionInstallStatus AddExtensionToPendingList(
    const ExtensionId& id,
    content::BrowserContext* browser_context,
    const std::string& justification) {
  // There is no need to check whether the extension's required permissions or
  // manifest type are blocked  by the enterprise policy because extensions
  // blocked by those are still requestable.
  ExtensionInstallStatus status =
      GetWebstoreExtensionInstallStatus(id, browser_context);
  // We put the |id| into the pending request list if it can be requested.
  // Ideally we should not get here if the status is not |kCanRequest|. However
  // policy might be updated between the client calling |requestExtension| or
  // |beginInstallWithManifest3| and us checking the status here. Handle
  // approvals and rejections for this case by adding the |id| into the pending
  // list. ExtensionRequestObserver will observe this update and show the
  // notificaion immediately.
  // Please note that only the |id| that can be requested will be uploaded to
  // the server and ExtensionRequestObserver will also show notifications once
  // it's approved or rejected.
  // |id| will be removed from the pending list once the notification is
  // confirmed or closed by the user.
  if (status != kCanRequest && status != kInstallable &&
      status != kBlockedByPolicy && status != kForceInstalled) {
    return status;
  }

  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context);
  ScopedDictPrefUpdate pending_requests_update(
      prefs, enterprise_reporting::kCloudExtensionRequestIds);
  DCHECK(!pending_requests_update->Find(id));
  base::DictValue request_data;
  request_data.Set(extension_misc::kExtensionRequestTimestamp,
                   ::base::TimeToValue(base::Time::Now()));
  if (!justification.empty()) {
    request_data.Set(extension_misc::kExtensionWorkflowJustification,
                     justification);
  }
  pending_requests_update->Set(id, std::move(request_data));
  // Query the new extension install status again. It should be changed from
  // |kCanRequest| to |kRequestPending| if the id has been added into pending
  // list successfully. Otherwise, it shouldn't be changed.
  ExtensionInstallStatus new_status =
      GetWebstoreExtensionInstallStatus(id, browser_context);
#if DCHECK_IS_ON()
  if (status == kCanRequest) {
    DCHECK_EQ(kRequestPending, new_status);
  } else {
    DCHECK_EQ(status, new_status);
  }
#endif  // DCHECK_IS_ON()
  return new_status;
}

// Creates the URLLoaderFactory for fetching the install-confirmation icon whose
// `iconUrl` is supplied by the (web store) renderer.
//
// The icon is fetched from the browser process, where a plain factory is exempt
// from Local Network Access (LNA) checks. That would let a web store page point
// `iconUrl` at a loopback/private address and use the browser as a blind-SSRF
// probe of the user's internal network. Giving the factory a public, secure
// client security state with a blocking LNA policy makes the network service
// reject icons that resolve to a more-private address space, while public web
// store CDN icons still load.
scoped_refptr<network::SharedURLLoaderFactory>
CreateIconLoaderFactoryWithNetworkAccessChecks(
    content::BrowserContext* browser_context) {
  auto client_security_state = network::mojom::ClientSecurityState::New();
  client_security_state->ip_address_space =
      network::mojom::IPAddressSpace::kPublic;
  client_security_state->is_web_secure_context = true;
  client_security_state->local_network_access_request_policy =
      network::mojom::LocalNetworkAccessRequestPolicy::kBlock;

  auto params = network::mojom::URLLoaderFactoryParams::New();
  // Browser-process factory: bypasses the request_initiator lock.
  params->process_id = network::OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->automatically_assign_isolation_info = true;
  params->client_security_state = std::move(client_security_state);

  mojo::PendingRemote<network::mojom::URLLoaderFactory> factory_remote;
  browser_context->GetDefaultStoragePartition()
      ->GetNetworkContext()
      ->CreateURLLoaderFactory(factory_remote.InitWithNewPipeAndPassReceiver(),
                               std::move(params));
  return base::MakeRefCounted<network::WrapperSharedURLLoaderFactory>(
      std::move(factory_remote));
}

// Returns the extension's icon if it exists, otherwise the default icon of the
// extension type.
gfx::ImageSkia GetIconImage(const SkBitmap& icon, bool is_app) {
  if (!icon.empty()) {
    return gfx::ImageSkia::CreateFrom1xBitmap(icon);
  }

  return is_app ? util::GetDefaultAppIcon() : util::GetDefaultExtensionIcon();
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class WebStoreInstallAllowlistParameter {
  kUndefined = 0,
  kAllowlisted = 1,
  kNotAllowlisted = 2,
  kMaxValue = kNotAllowlisted,
};

// Track the value of the allowlist parameter received from Chrome Web Store.
void ReportWebStoreInstallEsbAllowlistParameter(
    const std::optional<bool>& allowlist_parameter) {
  WebStoreInstallAllowlistParameter value;

  if (!allowlist_parameter) {
    value = WebStoreInstallAllowlistParameter::kUndefined;
  } else if (*allowlist_parameter) {
    value = WebStoreInstallAllowlistParameter::kAllowlisted;
  } else {
    value = WebStoreInstallAllowlistParameter::kNotAllowlisted;
  }

  base::UmaHistogramEnumeration(
      "Extensions.WebStoreInstall.EsbAllowlistParameter", value);
}

// Track if a user accepts to install a not allowlisted extensions.
void ReportWebStoreInstallNotAllowlistedInstalled(bool installed,
                                                  bool friction_dialog_shown) {
  if (friction_dialog_shown) {
    base::UmaHistogramBoolean(
        "Extensions.WebStoreInstall.NotAllowlistedInstalledWithFriction",
        installed);
  } else {
    base::UmaHistogramBoolean(
        "Extensions.WebStoreInstall.NotAllowlistedInstalledWithoutFriction",
        installed);
  }
}

// Returns whether the app launcher has been enabled.
bool IsAppLauncherEnabled() {
#if BUILDFLAG(IS_CHROMEOS)
  return true;
#else
  return false;
#endif
}

#if !BUILDFLAG(IS_ANDROID)
api::webstore_private::PromotionType WebstorePromotionBannerPrefToApiResult(
    enterprise::PromotionType pref) {
  switch (pref) {
    case enterprise::PromotionType::kUnspecified:
      return api::webstore_private::PromotionType::kPromotionTypeUnspecified;
    case enterprise::PromotionType::kChromeEnterpriseCore:
      return api::webstore_private::PromotionType::kChromeEnterpriseCore;
    case enterprise::PromotionType::kChromeEnterprisePremium:
      return api::webstore_private::PromotionType::kChromeEnterprisePremium;
  }
  NOTREACHED();
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

// static
base::AutoReset<WebstorePrivateApi::Delegate*>
WebstorePrivateApi::SetDelegateForTesting(Delegate* delegate) {
  CHECK_EQ(nullptr, test_delegate);
  return base::AutoReset<Delegate*>(&test_delegate, delegate);
}

// static
std::unique_ptr<InstallApproval>
WebstorePrivateApi::PopApprovalForTesting(  // IN-TEST
    content::BrowserContext* browser_context,
    const std::string& extension_id) {
  return g_pending_approvals.Get().PopApproval(browser_context, extension_id);
}

// static
void WebstorePrivateApi::EnsureAssociatedFactoryBuilt() {
  PendingApprovalsShutdownNotifierFactory::GetInstance();
}

void WebstorePrivateApi::ClearPendingApprovalsForTesting() {
  g_pending_approvals.Get().Clear();
}

int WebstorePrivateApi::GetPendingApprovalsCountForTesting() {
  return g_pending_approvals.Get().GetCount();
}

WebstorePrivateBeginInstallWithManifest3Function::
    WebstorePrivateBeginInstallWithManifest3Function() = default;

WebstorePrivateBeginInstallWithManifest3Function::
    ~WebstorePrivateBeginInstallWithManifest3Function() = default;

std::u16string WebstorePrivateBeginInstallWithManifest3Function::
    GetBlockedByPolicyErrorMessageForTesting() const {
  return blocked_by_policy_error_message_;
}

ExtensionFunction::ResponseAction
WebstorePrivateBeginInstallWithManifest3Function::Run() {
  params_ = Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params_);

  browser_context_ = browser_context();
  if (!crx_file::id_util::IdIsValid(details().id)) {
    return RespondNow(BuildResponse(api::webstore_private::Result::kInvalidId,
                                    kWebstoreInvalidIdError));
  }

  GURL icon_url;
  if (details().icon_url) {
    icon_url = source_url().Resolve(*details().icon_url);
    if (!icon_url.is_valid()) {
      return RespondNow(
          BuildResponse(api::webstore_private::Result::kInvalidIconUrl,
                        kWebstoreInvalidIconUrlError));
    }
  }

  InstallTracker* tracker =
      ExtensionsBrowserClient::Get()->GetInstallTracker(browser_context());
  DCHECK(tracker);
  bool is_installed =
      ExtensionRegistry::Get(browser_context())
          ->GetExtensionById(details().id, ExtensionRegistry::EVERYTHING) !=
      nullptr;
  if (is_installed || tracker->GetActiveInstall(details().id)) {
    return RespondNow(
        BuildResponse(api::webstore_private::Result::kAlreadyInstalled,
                      kAlreadyInstalledError));
  }
  ActiveInstallData install_data(details().id);
  scoped_active_install_ =
      std::make_unique<ScopedActiveInstall>(tracker, install_data);

  scoped_refptr<network::SharedURLLoaderFactory> loader_factory = nullptr;
  if (!icon_url.is_empty()) {
    loader_factory =
        CreateIconLoaderFactoryWithNetworkAccessChecks(browser_context());
  }

  ParseWebstoreData(
      loader_factory, details().id, details().manifest, icon_url,
      base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                         OnWebstoreParseFinished,
                     this));

  return RespondLater();
}

void WebstorePrivateBeginInstallWithManifest3Function::OnWebstoreParseFinished(
    WebstoreParseResult result) {
  if (!result.has_value()) {
    Respond(BuildResponse(
        WebstoreInstallHelperResultToApiResult(result.error().error_code),
        result.error().error_message));
    return;
  }

  parsed_manifest_ = std::move(result->manifest);
  icon_ = result->icon;

  std::string localized_name =
      details().localized_name ? *details().localized_name : std::string();

  std::u16string error;
  dummy_extension_ = ui_util::GetLocalizedExtensionForDisplay(
      *parsed_manifest_, Extension::FROM_WEBSTORE, details().id, localized_name,
      std::string(), &error);

  if (!dummy_extension_.get()) {
    std::string detailed_error = kWebstoreInvalidManifestError;
    if (!error.empty()) {
      detailed_error += ": " + base::UTF16ToUTF8(error);
    }
    Respond(BuildResponse(api::webstore_private::Result::kManifestError,
                          detailed_error));
    return;
  }

  content::WebContents* web_contents = GetSenderWebContents();
  if (!web_contents) {
    // The browser window has gone away.
    Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                          kWebstoreUserCancelledError));
    return;
  }

  // Check the management policy before the installation process begins.
  GetWebstoreExtensionInstallStatus(
      details().id, browser_context_, dummy_extension_->version(),
      dummy_extension_->manifest()->type(),
      PermissionsParser::GetRequiredPermissions(dummy_extension_.get()),
      dummy_extension_->manifest_version(),
      base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                         OnInstallStatusCheckDone,
                     this));
}

void WebstorePrivateBeginInstallWithManifest3Function::OnInstallStatusCheckDone(
    ExtensionInstallStatus install_status,
    std::u16string blocked_message) {
  content::WebContents* web_contents = GetSenderWebContents();
  if (install_status == kBlockedByPolicy) {
    blocked_by_policy_error_message_ = std::move(blocked_message);
    ShowBlockedByPolicyDialog(
        dummy_extension_.get(), icon_, web_contents,
        base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                           OnBlockByPolicyPromptDone,
                       this));
    return;
  }

  if (install_status == kCanRequest || install_status == kRequestPending) {
    install_prompt_ = ExtensionsBrowserClient::Get()->CreateInstallPrompt(
        web_contents,
        std::make_unique<InstallPromptData>(
            install_status == kCanRequest
                ? InstallPromptData::EXTENSION_REQUEST_PROMPT
                : InstallPromptData::EXTENSION_PENDING_REQUEST_PROMPT));
    install_prompt_->ShowInstallDialog(
        base::BindRepeating(&WebstorePrivateBeginInstallWithManifest3Function::
                                OnRequestPromptDone,
                            this),
        dummy_extension_.get(), &icon_);
  } else {
    ReportWebStoreInstallEsbAllowlistParameter(details().esb_allowlist);
#if BUILDFLAG(IS_ANDROID)
    auto* supervised_user_extensions_delegate =
        ManagementAPI::GetFactoryInstance()
            ->Get(browser_context())
            ->GetSupervisedUserExtensionsDelegate();
#endif  // BUILDFLAG(IS_ANDROID)

    if (ShouldShowFrictionDialog(browser_context_)) {
      ShowInstallFrictionDialog(web_contents);
#if BUILDFLAG(IS_ANDROID)
    } else if (supervised_user_extensions_delegate->IsChild() &&
               !supervised_user_extensions_delegate
                    ->CanSkipExtensionParentApprovals()) {
      supervised_user_extensions_delegate->RecordAskParentDialogUmaMetrics(
          SupervisedUserExtensionsDelegate::AskParentDialogState::kOpened);

      // This install requires parent permission, so show the Ask Parent dialog.
      ExtensionsAPIClient::Get()
          ->GetWebstorePrivateAPIDelegate()
          ->ShowExtensionInstallAskParentDialog(
              web_contents,
              base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                                 OnRequestParentApprovalPromptCancelled,
                             this),
              base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                                 RequestExtensionApproval,
                             this, web_contents));
#endif  // BUILDFLAG(IS_ANDROID)
    } else {
      ShowInstallDialog(web_contents);
    }
  }
  // Control flow finishes up in OnInstallPromptDone, OnRequestPromptDone,
  // OnBlockByPolicyPromptDone, or OnRequestParentApprovalPromptCancelled.
}

void WebstorePrivateBeginInstallWithManifest3Function::RequestExtensionApproval(
    content::WebContents* web_contents) {
  if (!web_contents) {
    // The browser window has gone away. This may be due to the user closing
    // the window, or something in the background could have closed the web
    // contents.
    Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                          kWebstoreUserCancelledError));

    return;
  }

  SupervisedUserExtensionsDelegate* supervised_user_extensions_delegate =
      ManagementAPI::GetFactoryInstance()
          ->Get(browser_context_)
          ->GetSupervisedUserExtensionsDelegate();
  CHECK(supervised_user_extensions_delegate);

#if !BUILDFLAG(IS_ANDROID)
  auto extension_approval_callback =
      base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                         OnExtensionApprovalDone,
                     this);
#else
  supervised_user_extensions_delegate->RecordAskParentDialogUmaMetrics(
      SupervisedUserExtensionsDelegate::AskParentDialogState::kApproved);

  auto extension_approval_callback =
      base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                         OnParentAuthenticationDone,
                     this, web_contents);
#endif

  supervised_user_extensions_delegate->RequestToAddExtensionOrShowError(
      *dummy_extension_, web_contents,
      gfx::ImageSkia::CreateFrom1xBitmap(icon_),
      std::move(extension_approval_callback));
}

#if BUILDFLAG(IS_ANDROID)
void WebstorePrivateBeginInstallWithManifest3Function::
    OnParentAuthenticationDone(content::WebContents* web_contents,
                               SupervisedExtensionApprovalResult result) {
  if (!web_contents) {
    // The browser window has gone away.
    Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                          kWebstoreUserCancelledError));

    return;
  }

  if (result != SupervisedExtensionApprovalResult::kApproved) {
    OnExtensionApprovalDone(result);
    return;
  }

  auto dialog_callback = base::BindOnce(
      [](base::OnceCallback<void(SupervisedExtensionApprovalResult)> callback,
         ExtensionInstallPromptClient::DoneCallbackPayload payload) {
        switch (payload.result) {
          case ExtensionInstallPromptClient::Result::ACCEPTED:
            std::move(callback).Run(
                SupervisedExtensionApprovalResult::kApproved);
            break;
          case ExtensionInstallPromptClient::Result::USER_CANCELED:
          case ExtensionInstallPromptClient::Result::ABORTED:
            std::move(callback).Run(
                SupervisedExtensionApprovalResult::kBlocked);
            break;
          case ExtensionInstallPromptClient::Result::
              ACCEPTED_WITH_WITHHELD_PERMISSIONS:
            // Parent approval dialog doesn't support
            // `ACCEPTED_WITH_WITHHELD_PERMISSIONS` result.
            NOTREACHED();
        }
      },
      base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                         OnExtensionApprovalDone,
                     this));

  SupervisedUserExtensionsDelegate* supervised_user_extensions_delegate =
      ManagementAPI::GetFactoryInstance()
          ->Get(browser_context_)
          ->GetSupervisedUserExtensionsDelegate();
  CHECK(supervised_user_extensions_delegate);

  auto prompt = std::make_unique<InstallPromptData>(
      InstallPromptData::EXTENSION_PARENT_APPROVAL_PROMPT);
  prompt->AddObserver(
      supervised_user_extensions_delegate->GetInstallPromptObserver());

  install_prompt_ = ExtensionsBrowserClient::Get()->CreateInstallPrompt(
      web_contents, std::move(prompt));
  install_prompt_->ShowInstallDialog(std::move(dialog_callback),
                                     dummy_extension_.get(), &icon_);
}
#endif  // BUILDFLAG(IS_ANDROID)

void WebstorePrivateBeginInstallWithManifest3Function::OnExtensionApprovalDone(
    SupervisedExtensionApprovalResult result) {
#if BUILDFLAG(IS_ANDROID)
  auto* supervised_user_extensions_delegate =
      ManagementAPI::GetFactoryInstance()
          ->Get(browser_context())
          ->GetSupervisedUserExtensionsDelegate();
  if (result != SupervisedExtensionApprovalResult::kApproved &&
      supervised_user_extensions_delegate->IsChild() &&
      !supervised_user_extensions_delegate->CanSkipExtensionParentApprovals()) {
    supervised_user_extensions_delegate->RecordEnablementUmaMetrics(
        SupervisedUserExtensionsDelegate::EnablementState::kFailedToEnable);
  }
#endif  // BUILDFLAG(IS_ANDROID)

  switch (result) {
    case SupervisedExtensionApprovalResult::kApproved:
      OnExtensionApprovalApproved();
      break;
    case SupervisedExtensionApprovalResult::kCanceled:
      OnExtensionApprovalCanceled();
      break;
    case SupervisedExtensionApprovalResult::kFailed:
      OnExtensionApprovalFailed();
      break;
    case SupervisedExtensionApprovalResult::kBlocked:
      OnExtensionApprovalBlocked();
      break;
  }
}

void WebstorePrivateBeginInstallWithManifest3Function::
    OnExtensionApprovalApproved() {
  SupervisedUserExtensionsDelegate* supervised_user_extensions_delegate =
      ManagementAPI::GetFactoryInstance()
          ->Get(browser_context_)
          ->GetSupervisedUserExtensionsDelegate();
  CHECK(supervised_user_extensions_delegate);
  supervised_user_extensions_delegate->AddExtensionApproval(*dummy_extension_);

  HandleInstallProceed();
}

void WebstorePrivateBeginInstallWithManifest3Function::
    OnExtensionApprovalCanceled() {
  if (test_delegate) {
    test_delegate->OnExtensionInstallFailure(
        dummy_extension_->id(),
        l10n_util::GetStringUTF8(
            IDS_EXTENSIONS_SUPERVISED_USER_PARENTAL_PERMISSION_FAILURE),
        WebstoreInstaller::FailureReason::FAILURE_REASON_CANCELLED);
  }

  HandleInstallAbort(true /* user_initiated */);
}

void WebstorePrivateBeginInstallWithManifest3Function::
    OnExtensionApprovalFailed() {
  if (test_delegate) {
    test_delegate->OnExtensionInstallFailure(
        dummy_extension_->id(),
        l10n_util::GetStringUTF8(
            IDS_EXTENSIONS_SUPERVISED_USER_PARENTAL_PERMISSION_FAILURE),
        WebstoreInstaller::FailureReason::FAILURE_REASON_OTHER);
  }

  Respond(BuildResponse(
      api::webstore_private::Result::kUnknownError,
      l10n_util::GetStringUTF8(
          IDS_EXTENSIONS_SUPERVISED_USER_PARENTAL_PERMISSION_FAILURE)));
}

void WebstorePrivateBeginInstallWithManifest3Function::
    OnExtensionApprovalBlocked() {
  if (test_delegate) {
    test_delegate->OnExtensionInstallFailure(
        dummy_extension_->id(),
        l10n_util::GetStringUTF8(
            IDS_EXTENSIONS_SUPERVISED_USER_PARENTAL_PERMISSION_FAILURE),
        WebstoreInstaller::FailureReason::FAILURE_REASON_CANCELLED);
  }

  Respond(BuildResponse(api::webstore_private::Result::kBlockedForChildAccount,
                        l10n_util::GetStringUTF8(
                            IDS_EXTENSIONS_SUPERVISED_USER_BLOCKED_BY_PARENT)));
}

bool WebstorePrivateBeginInstallWithManifest3Function::
    PromptForParentApproval() {
  DCHECK(ManagementAPI::GetFactoryInstance()
             ->Get(browser_context())
             ->GetSupervisedUserExtensionsDelegate()
             ->IsChild());
  content::WebContents* web_contents = GetSenderWebContents();
  if (!web_contents) {
    // The browser window has gone away.
    Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                          kWebstoreUserCancelledError));
    return false;
  }
  // Assume that the block dialog will not be shown by the
  // SupervisedUserExtensionsDelegate, because if permissions for extensions
  // were disabled, the block dialog would have been shown at the install prompt
  // step.
  RequestExtensionApproval(web_contents);

  return true;
}

void WebstorePrivateBeginInstallWithManifest3Function::OnFrictionPromptDone(
    bool result) {
  content::WebContents* web_contents = GetSenderWebContents();
  if (!result || !web_contents) {
    ReportWebStoreInstallNotAllowlistedInstalled(
        /*installed=*/false, /*friction_dialog_shown=*/true);

    Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                          kWebstoreUserCancelledError));

    return;
  }

  ReportFrictionAcceptedEvent();
  ShowInstallDialog(web_contents);
}

void WebstorePrivateBeginInstallWithManifest3Function::
    ReportFrictionAcceptedEvent() {
  if (!browser_context_) {
    return;
  }

  ExtensionsAPIClient::Get()
      ->GetWebstorePrivateAPIDelegate()
      ->ReportFrictionAcceptedEvent(browser_context_);
}

void WebstorePrivateBeginInstallWithManifest3Function::OnInstallPromptDone(
    ExtensionInstallPromptClient::DoneCallbackPayload payload) {
  switch (payload.result) {
    case ExtensionInstallPromptClient::Result::ACCEPTED:
    case ExtensionInstallPromptClient::Result::
        ACCEPTED_WITH_WITHHELD_PERMISSIONS: {
      auto* supervised_user_extensions_delegate =
          ManagementAPI::GetFactoryInstance()
              ->Get(browser_context())
              ->GetSupervisedUserExtensionsDelegate();
      // TODO(b/202064235): The only user of this branch is ChromeOs v1 flow.
      // Handle parent permission for child accounts on ChromeOS.
      // Parent permission not required for theme installation.
      if (!dummy_extension_->is_theme() &&
          ExtensionsBrowserClient::Get()->IsValidContext(browser_context()) &&
          supervised_user_extensions_delegate->IsChild() &&
          !supervised_user_extensions_delegate
               ->CanSkipExtensionParentApprovals()) {
        if (PromptForParentApproval()) {
          // If we are showing parent permission dialog, return instead of
          // break, so that we don't release the ref below.
          return;
        } else {
          // An error occurred, break so that we release the ref below.
          break;
        }
      }
      bool withhold_permissions = payload.result ==
                                  ExtensionInstallPromptClient::Result::
                                      ACCEPTED_WITH_WITHHELD_PERMISSIONS;
      HandleInstallProceed(withhold_permissions);
      break;
    }
    case ExtensionInstallPromptClient::Result::USER_CANCELED:
    case ExtensionInstallPromptClient::Result::ABORTED: {
      HandleInstallAbort(payload.result ==
                         ExtensionInstallPromptClient::Result::USER_CANCELED);
      break;
    }
  }
}

void WebstorePrivateBeginInstallWithManifest3Function::OnRequestPromptDone(
    ExtensionInstallPromptClient::DoneCallbackPayload payload) {
  switch (payload.result) {
    case ExtensionInstallPromptClient::Result::ACCEPTED:
      AddExtensionToPendingList(details().id, browser_context_,
                                payload.justification);
      break;
    case ExtensionInstallPromptClient::Result::USER_CANCELED:
    case ExtensionInstallPromptClient::Result::ABORTED:
      break;
    case ExtensionInstallPromptClient::Result::
        ACCEPTED_WITH_WITHHELD_PERMISSIONS:
      NOTREACHED();
  }

  Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                        kWebstoreUserCancelledError));
}

void WebstorePrivateBeginInstallWithManifest3Function::
    OnBlockByPolicyPromptDone() {
  Respond(BuildResponse(api::webstore_private::Result::kBlockedByPolicy,
                        kWebstoreBlockByPolicy));
}

void WebstorePrivateBeginInstallWithManifest3Function::
    OnRequestParentApprovalPromptCancelled() {
  if (test_delegate) {
    test_delegate->OnExtensionInstallFailure(
        dummy_extension_->id(),
        l10n_util::GetStringUTF8(
            IDS_EXTENSIONS_SUPERVISED_USER_PARENTAL_PERMISSION_FAILURE),
        WebstoreInstaller::FailureReason::FAILURE_REASON_CANCELLED);
  }

  auto* supervised_user_extensions_delegate =
      ManagementAPI::GetFactoryInstance()
          ->Get(browser_context())
          ->GetSupervisedUserExtensionsDelegate();
  supervised_user_extensions_delegate->RecordAskParentDialogUmaMetrics(
      SupervisedUserExtensionsDelegate::AskParentDialogState::kCanceled);

  Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                        kWebstoreUserCancelledError));
}

void WebstorePrivateBeginInstallWithManifest3Function::HandleInstallProceed(
    bool withhold_permissions) {
  // This gets cleared in CrxInstaller::ConfirmInstall(). TODO(asargent) - in
  // the future we may also want to add time-based expiration, where an
  // allowlist entry is only valid for some number of minutes.
  DCHECK(parsed_manifest_);
  std::unique_ptr<InstallApproval> approval(
      InstallApproval::CreateWithNoInstallPrompt(
          browser_context_, details().id, std::move(*parsed_manifest_), false));
  approval->use_app_installed_bubble = !!details().app_install_bubble;
  // If we are enabling the launcher, we should not show the app list in order
  // to train the user to open it themselves at least once.
  approval->skip_post_install_ui = !!details().enable_launcher;
  approval->dummy_extension = dummy_extension_.get();
  approval->installing_icon = gfx::ImageSkia::CreateFrom1xBitmap(icon_);
  approval->bypassed_safebrowsing_friction = friction_dialog_shown_;
  approval->withhold_permissions = withhold_permissions;
  if (details().authuser) {
    approval->authuser = *details().authuser;
  }
  g_pending_approvals.Get().PushApproval(std::move(approval));

  DCHECK(scoped_active_install_.get());
  scoped_active_install_->CancelDeregister();

  // Record when the user accepted to install a not allowlisted extension.
  if (details().esb_allowlist && !*details().esb_allowlist) {
    ReportWebStoreInstallNotAllowlistedInstalled(
        /*installed=*/true, friction_dialog_shown_);
  }
  Respond(
      BuildResponse(api::webstore_private::Result::kSuccess, std::string()));
}

void WebstorePrivateBeginInstallWithManifest3Function::HandleInstallAbort(
    bool user_initiated) {
  if (details().esb_allowlist && !*details().esb_allowlist) {
    ReportWebStoreInstallNotAllowlistedInstalled(
        /*installed=*/false, friction_dialog_shown_);
  }

  Respond(BuildResponse(api::webstore_private::Result::kUserCancelled,
                        kWebstoreUserCancelledError));
}

ExtensionFunction::ResponseValue
WebstorePrivateBeginInstallWithManifest3Function::BuildResponse(
    api::webstore_private::Result result,
    const std::string& error) {
  if (result != api::webstore_private::Result::kSuccess) {
    // TODO(tjudkins): We should not be using ErrorWithArguments here as it
    // doesn't play well with promise based API calls (only emitting the error
    // and dropping the arguments). In almost every case the error directly
    // responds with the result enum value returned, so instead we should drop
    // the error and have the caller just base logic on the enum value alone.
    // In the cases where they do not correspond we should add a new enum value.
    // We will need to ensure that the Webstore is entirely basing its logic on
    // the result alone before removing the error.
    return ErrorWithArgumentsDoNotUse(
        BeginInstallWithManifest3::Results::Create(result), error);
  }

  // The old Webstore expects an empty string on success, so don't use
  // RESULT_SUCCESS here.
  // TODO(crbug.com/40514370): The new Webstore accepts either the empty string
  // or RESULT_SUCCESS on success now, so once the old Webstore is turned down
  // this can be changed over.
  return ArgumentList(BeginInstallWithManifest3::Results::Create(
      api::webstore_private::Result::kEmptyString));
}

bool WebstorePrivateBeginInstallWithManifest3Function::ShouldShowFrictionDialog(
    content::BrowserContext* browser_context) {
  // Consider an extension to be allowlisted if either we have no indication in
  // the `esb_allowlist` param or if the param is explicitly set.
  bool consider_allowlisted =
      !details().esb_allowlist || *details().esb_allowlist;

  // Never show friction if the extension is considered allowlisted.
  if (consider_allowlisted) {
    return false;
  }

  // Only show friction if the allowlist warnings are enabled for the browser
  // context.
  return ExtensionsAPIClient::Get()
      ->GetWebstorePrivateAPIDelegate()
      ->GetExtensionAllowlist(browser_context)
      ->warnings_enabled();
}

void WebstorePrivateBeginInstallWithManifest3Function::
    ShowInstallFrictionDialog(content::WebContents* contents) {
  friction_dialog_shown_ = true;

  // Tests can auto confirm the dialog.
  auto auto_confirm_value = ScopedTestDialogAutoConfirm::GetAutoConfirmValue();
  switch (auto_confirm_value) {
    case ScopedTestDialogAutoConfirm::NONE:
      // Continue, auto confirm has not been set.
      break;
    case ScopedTestDialogAutoConfirm::ACCEPT:
      CHECK_IS_TEST();
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                             OnFrictionPromptDone,
                         this, true));
      return;
    case ScopedTestDialogAutoConfirm::CANCEL:
      CHECK_IS_TEST();
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                             OnFrictionPromptDone,
                         this, false));
      return;
    case ScopedTestDialogAutoConfirm::AutoConfirm::ACCEPT_AND_OPTION:
      NOTREACHED();
  }

  ExtensionsAPIClient::Get()
      ->GetWebstorePrivateAPIDelegate()
      ->ShowExtensionInstallFrictionDialog(
          contents,
          base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                             OnFrictionPromptDone,
                         this));
}

void WebstorePrivateBeginInstallWithManifest3Function::ShowInstallDialog(
    content::WebContents* contents) {
  auto prompt =
      std::make_unique<InstallPromptData>(InstallPromptData::INSTALL_PROMPT);

  if (!dummy_extension_->is_theme()) {
    auto* supervised_user_extensions_delegate =
        ManagementAPI::GetFactoryInstance()
            ->Get(browser_context())
            ->GetSupervisedUserExtensionsDelegate();
    const bool requires_parent_permission =
        supervised_user_extensions_delegate->IsChild() &&
        !supervised_user_extensions_delegate->CanSkipExtensionParentApprovals();
    // We don't prompt for parent permission for themes, so no need
    // to configure the install prompt to indicate that this is a child
    // asking a parent for installation permission.
    prompt->set_requires_parent_permission(requires_parent_permission);
    // Record metrics for supervised users that are in "Skip parent
    // approval"-mode and use the Extension install dialog (that is used by
    // non-supervised users).
    if (supervised_user_extensions_delegate->IsChild()) {
      prompt->AddObserver(
          supervised_user_extensions_delegate->GetInstallPromptObserver());
    }
    if (requires_parent_permission) {
      // Bypass the install prompt dialog if V2 is enabled. The
      // ParentAccessDialog handles both the blocked and install use case.
#if BUILDFLAG(IS_CHROMEOS)
      RequestExtensionApproval(contents);
      return;
#elif BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
      // Shows a parental permission dialog directly bypassing the extension
      // install dialog view. The parental permission dialog contains a superset
      // of data from the extension install dialog: requested extension
      // permissions and also parent's password input.
      PromptForParentApproval();
      return;
#endif  // BUILDFLAG(IS_CHROMEOS)
    }
  }

  install_prompt_ = ExtensionsBrowserClient::Get()->CreateInstallPrompt(
      contents, std::move(prompt));
  install_prompt_->ShowInstallDialog(
      base::BindOnce(&WebstorePrivateBeginInstallWithManifest3Function::
                         OnInstallPromptDone,
                     this),
      dummy_extension_.get(), &icon_);
}

void WebstorePrivateBeginInstallWithManifest3Function::
    ShowBlockedByPolicyDialog(const Extension* extension,
                              const SkBitmap& icon,
                              content::WebContents* contents,
                              base::OnceClosure done_callback) {
  DCHECK(extension);

  gfx::ImageSkia image = GetIconImage(icon, extension->is_app());

  if (ScopedTestDialogAutoConfirm::GetAutoConfirmValue() !=
      ScopedTestDialogAutoConfirm::NONE) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(done_callback));
    return;
  }

  // `blocked_by_policy_error_message_` is set by OnInstallStatusCheckDone().
  ExtensionsAPIClient::Get()
      ->GetWebstorePrivateAPIDelegate()
      ->ShowExtensionInstallBlockedDialog(contents, extension,
                                          blocked_by_policy_error_message_,
                                          image, std::move(done_callback));
}

WebstorePrivateCompleteInstallFunction::
    WebstorePrivateCompleteInstallFunction() = default;

WebstorePrivateCompleteInstallFunction::
    ~WebstorePrivateCompleteInstallFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateCompleteInstallFunction::Run() {
  std::optional<CompleteInstall::Params> params =
      CompleteInstall::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  if (ExtensionsBrowserClient::Get()->IsGuestSession(browser_context()) ||
      browser_context()->IsOffTheRecord()) {
    return RespondNow(Error(kIncognitoError));
  }

  if (!crx_file::id_util::IdIsValid(params->expected_id)) {
    return RespondNow(Error(kWebstoreInvalidIdError));
  }

  approval_ = g_pending_approvals.Get().PopApproval(browser_context(),
                                                    params->expected_id);
  if (!approval_) {
    return RespondNow(
        Error(kNoPreviousBeginInstallWithManifestError, params->expected_id));
  }

  content::WebContents* web_contents = GetSenderWebContents();
  if (!web_contents) {
    return RespondNow(
        Error(function_constants::kCouldNotFindSenderWebContents));
  }

  scoped_active_install_ = std::make_unique<ScopedActiveInstall>(
      ExtensionsBrowserClient::Get()->GetInstallTracker(browser_context()),
      params->expected_id);

  // The extension will install through the normal extension install flow, but
  // the allowlist entry will bypass the normal permissions install dialog.
  scoped_refptr<WebstoreInstaller> installer = new WebstoreInstaller(
      browser_context(),
      base::BindOnce(
          &WebstorePrivateCompleteInstallFunction::OnExtensionInstallSuccess,
          this),
      base::BindOnce(
          &WebstorePrivateCompleteInstallFunction::OnExtensionInstallFailure,
          this),
      web_contents, params->expected_id, std::move(approval_),
      WebstoreInstaller::INSTALL_SOURCE_OTHER);
  installer->Start();

  return RespondLater();
}

void WebstorePrivateCompleteInstallFunction::OnExtensionInstallSuccess(
    const std::string& id) {
  OnInstallSuccess(id);
  VLOG(1) << "Install success, sending response";
  Respond(NoArguments());
}

void WebstorePrivateCompleteInstallFunction::OnExtensionInstallFailure(
    const std::string& id,
    const std::string& error,
    WebstoreInstaller::FailureReason reason) {
  if (test_delegate) {
    test_delegate->OnExtensionInstallFailure(id, error, reason);
  }

  VLOG(1) << "Install failed, sending response";
  Respond(Error(error));
}

void WebstorePrivateCompleteInstallFunction::OnInstallSuccess(
    const std::string& id) {
  if (test_delegate) {
    test_delegate->OnExtensionInstallSuccess(id);
  }
}

WebstorePrivateEnableAppLauncherFunction::
    WebstorePrivateEnableAppLauncherFunction() = default;

WebstorePrivateEnableAppLauncherFunction::
    ~WebstorePrivateEnableAppLauncherFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateEnableAppLauncherFunction::Run() {
  // TODO(crbug.com/40567472): Check if this API is still in use and whether we
  // can remove it.
  return RespondNow(NoArguments());
}

WebstorePrivateGetBrowserLoginFunction::
    WebstorePrivateGetBrowserLoginFunction() = default;

WebstorePrivateGetBrowserLoginFunction::
    ~WebstorePrivateGetBrowserLoginFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateGetBrowserLoginFunction::Run() {
  GetBrowserLogin::Results::Info info;
  auto* delegate = ExtensionsAPIClient::Get()->GetWebstorePrivateAPIDelegate();
  info.login = delegate
                   ->GetIdentityManager(
                       ExtensionsBrowserClient::Get()->GetOriginalContext(
                           browser_context()))
                   ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                   .email;
  return RespondNow(ArgumentList(GetBrowserLogin::Results::Create(info)));
}

WebstorePrivateGetStoreLoginFunction::WebstorePrivateGetStoreLoginFunction() =
    default;

WebstorePrivateGetStoreLoginFunction::~WebstorePrivateGetStoreLoginFunction() =
    default;

ExtensionFunction::ResponseAction WebstorePrivateGetStoreLoginFunction::Run() {
  return RespondNow(ArgumentList(
      GetStoreLogin::Results::Create(GetWebstoreLogin(browser_context()))));
}

WebstorePrivateSetStoreLoginFunction::WebstorePrivateSetStoreLoginFunction() =
    default;

WebstorePrivateSetStoreLoginFunction::~WebstorePrivateSetStoreLoginFunction() =
    default;

ExtensionFunction::ResponseAction WebstorePrivateSetStoreLoginFunction::Run() {
  std::optional<SetStoreLogin::Params> params =
      SetStoreLogin::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  SetWebstoreLogin(browser_context(), params->login);
  return RespondNow(NoArguments());
}

WebstorePrivateGetWebGLStatusFunction::WebstorePrivateGetWebGLStatusFunction()
    : feature_checker_(content::GpuFeatureChecker::Create(
          gpu::GPU_FEATURE_TYPE_ACCELERATED_WEBGL,
          base::BindOnce(&WebstorePrivateGetWebGLStatusFunction::OnFeatureCheck,
                         base::Unretained(this)))) {}

WebstorePrivateGetWebGLStatusFunction::
    ~WebstorePrivateGetWebGLStatusFunction() = default;

ExtensionFunction::ResponseAction WebstorePrivateGetWebGLStatusFunction::Run() {
  feature_checker_->CheckGpuFeatureAvailability();
  return RespondLater();
}

void WebstorePrivateGetWebGLStatusFunction::OnFeatureCheck(
    bool feature_allowed) {
  Respond(ArgumentList(
      GetWebGLStatus::Results::Create(api::webstore_private::ParseWebGlStatus(
          feature_allowed ? "webgl_allowed" : "webgl_blocked"))));
}

WebstorePrivateGetIsLauncherEnabledFunction::
    WebstorePrivateGetIsLauncherEnabledFunction() = default;

WebstorePrivateGetIsLauncherEnabledFunction::
    ~WebstorePrivateGetIsLauncherEnabledFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateGetIsLauncherEnabledFunction::Run() {
  return RespondNow(ArgumentList(
      GetIsLauncherEnabled::Results::Create(IsAppLauncherEnabled())));
}

WebstorePrivateIsInIncognitoModeFunction::
    WebstorePrivateIsInIncognitoModeFunction() = default;

WebstorePrivateIsInIncognitoModeFunction::
    ~WebstorePrivateIsInIncognitoModeFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateIsInIncognitoModeFunction::Run() {
  content::BrowserContext* original_context =
      ExtensionsBrowserClient::Get()->GetOriginalContext(browser_context());
  return RespondNow(ArgumentList(IsInIncognitoMode::Results::Create(
      browser_context() != original_context)));
}

WebstorePrivateIsPendingCustodianApprovalFunction::
    WebstorePrivateIsPendingCustodianApprovalFunction() = default;

WebstorePrivateIsPendingCustodianApprovalFunction::
    ~WebstorePrivateIsPendingCustodianApprovalFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateIsPendingCustodianApprovalFunction::Run() {
  std::optional<IsPendingCustodianApproval::Params> params =
      IsPendingCustodianApproval::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  if (!ManagementAPI::GetFactoryInstance()
           ->Get(browser_context())
           ->GetSupervisedUserExtensionsDelegate()
           ->IsChild()) {
    return RespondNow(BuildResponse(false));
  }
  ExtensionRegistry* registry = ExtensionRegistry::Get(browser_context());
  const Extension* extension =
      registry->GetExtensionById(params->id, ExtensionRegistry::EVERYTHING);
  if (!extension) {
    return RespondNow(BuildResponse(false));
  }

  ExtensionPrefs* extensions_prefs = ExtensionPrefs::Get(browser_context());

  if (extensions_prefs->HasDisableReason(
          params->id, disable_reason::DISABLE_PERMISSIONS_INCREASE)) {
    return RespondNow(BuildResponse(true));
  }

  bool is_pending_approval = extensions_prefs->HasDisableReason(
      params->id, disable_reason::DISABLE_CUSTODIAN_APPROVAL_REQUIRED);

  return RespondNow(BuildResponse(is_pending_approval));
}

ExtensionFunction::ResponseValue
WebstorePrivateIsPendingCustodianApprovalFunction::BuildResponse(bool result) {
  return WithArguments(result);
}

WebstorePrivateGetReferrerChainFunction::
    WebstorePrivateGetReferrerChainFunction() = default;

WebstorePrivateGetReferrerChainFunction::
    ~WebstorePrivateGetReferrerChainFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateGetReferrerChainFunction::Run() {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  if (!ExtensionsAPIClient::Get()
           ->GetWebstorePrivateAPIDelegate()
           ->IsSafeBrowsingEnabledAndReady(browser_context())) {
    return RespondNow(ArgumentList(
        api::webstore_private::GetReferrerChain::Results::Create("")));
  }

  content::RenderFrameHost* outermost_render_frame_host =
      render_frame_host() ? render_frame_host()->GetOutermostMainFrame()
                          : nullptr;

  if (!outermost_render_frame_host) {
    return RespondNow(ErrorWithArgumentsDoNotUse(
        api::webstore_private::GetReferrerChain::Results::Create(""),
        kWebstoreUserCancelledError));
  }

  SafeBrowsingNavigationObserverManager* navigation_observer_manager =
      ExtensionsAPIClient::Get()
          ->GetWebstorePrivateAPIDelegate()
          ->GetSafeBrowsingNavigationObserverManager(browser_context());

  safe_browsing::ReferrerChain referrer_chain;
  SafeBrowsingNavigationObserverManager::AttributionResult result =
      navigation_observer_manager->IdentifyReferrerChainByRenderFrameHost(
          outermost_render_frame_host, kExtensionReferrerUserGestureLimit,
          &referrer_chain);

  // If the referrer chain is incomplete we'll append the most recent
  // navigations to referrer chain for diagnostic purposes. This only happens if
  // the user is not in incognito mode and has opted into extended reporting or
  // Scout reporting. Otherwise, |CountOfRecentNavigationsToAppend| returns 0.
  int recent_navigations_to_collect =
      SafeBrowsingNavigationObserverManager::CountOfRecentNavigationsToAppend(
          browser_context(), user_prefs::UserPrefs::Get(browser_context()),
          result);
  if (recent_navigations_to_collect > 0) {
    navigation_observer_manager->AppendRecentNavigations(
        recent_navigations_to_collect, &referrer_chain);
  }

  safe_browsing::ExtensionWebStoreInstallRequest request;
  request.mutable_referrer_chain()->Swap(&referrer_chain);
  request.mutable_referrer_chain_options()->set_recent_navigations_to_collect(
      recent_navigations_to_collect);

  // Base64 encode the request to avoid issues with base::Value rejecting
  // strings which are not valid UTF8.
  return RespondNow(
      ArgumentList(api::webstore_private::GetReferrerChain::Results::Create(
          base::Base64Encode(request.SerializeAsString()))));
#else
  return RespondNow(ArgumentList(
      api::webstore_private::GetReferrerChain::Results::Create("")));
#endif
}

WebstorePrivateGetExtensionStatusFunction::
    WebstorePrivateGetExtensionStatusFunction() = default;
WebstorePrivateGetExtensionStatusFunction::
    ~WebstorePrivateGetExtensionStatusFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateGetExtensionStatusFunction::Run() {
  std::optional<GetExtensionStatus::Params> params =
      GetExtensionStatus::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  const ExtensionId& extension_id = params->id;

  if (!crx_file::id_util::IdIsValid(extension_id)) {
    return RespondNow(Error(kWebstoreInvalidIdError));
  }

  if (!params->manifest) {
    return RespondNow(BuildResponseWithoutManifest(extension_id));
  }

  std::optional<base::DictValue> manifest =
      base::JSONReader::ReadDict(*(params->manifest), base::JSON_PARSE_RFC);

  if (!manifest) {
    return RespondNow(Error(kWebstoreInvalidManifestError));
  }

  if (!ExtensionsBrowserClient::Get()->IsValidContext(browser_context())) {
    return RespondNow(Error(kWebstoreUserCancelledError));
  }

  std::u16string error;
  auto dummy_extension = Extension::Create(
      base::FilePath(), mojom::ManifestLocation::kInternal, *manifest,
      Extension::FROM_WEBSTORE, extension_id, &error);

  if (!dummy_extension) {
    return RespondNow(Error(kWebstoreInvalidManifestError));
  }

  GetWebstoreExtensionInstallStatus(
      extension_id, browser_context(), dummy_extension->version(),
      dummy_extension->GetType(),
      PermissionsParser::GetRequiredPermissions(dummy_extension.get()),
      dummy_extension->manifest_version(),
      base::BindOnce(
          &WebstorePrivateGetExtensionStatusFunction::OnInstallStatusCheckDone,
          this));

  return RespondLater();
}

ExtensionFunction::ResponseValue
WebstorePrivateGetExtensionStatusFunction::BuildResponseWithoutManifest(
    const ExtensionId& extension_id) {
  ExtensionInstallStatus status =
      GetWebstoreExtensionInstallStatus(extension_id, browser_context());
  api::webstore_private::ExtensionInstallStatus api_status =
      ConvertExtensionInstallStatusForAPI(status);
  return ArgumentList(GetExtensionStatus::Results::Create(api_status));
}

void WebstorePrivateGetExtensionStatusFunction::OnInstallStatusCheckDone(
    ExtensionInstallStatus status,
    std::u16string blocked_message) {
  api::webstore_private::ExtensionInstallStatus api_status =
      ConvertExtensionInstallStatusForAPI(status);
  Respond(ArgumentList(GetExtensionStatus::Results::Create(api_status)));
}

WebstorePrivateGetFullChromeVersionFunction::
    WebstorePrivateGetFullChromeVersionFunction() = default;
WebstorePrivateGetFullChromeVersionFunction::
    ~WebstorePrivateGetFullChromeVersionFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateGetFullChromeVersionFunction::Run() {
  std::string_view version = version_info::GetVersionNumber();
  GetFullChromeVersion::Results::Info info;
  info.version_number = std::string(version);
  return RespondNow(ArgumentList(GetFullChromeVersion::Results::Create(info)));
}

WebstorePrivateGetMV2DeprecationStatusFunction::
    WebstorePrivateGetMV2DeprecationStatusFunction() = default;
WebstorePrivateGetMV2DeprecationStatusFunction::
    ~WebstorePrivateGetMV2DeprecationStatusFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateGetMV2DeprecationStatusFunction::Run() {
  return RespondNow(ArgumentList(
      api::webstore_private::GetMV2DeprecationStatus::Results::Create(
          api::webstore_private::MV2DeprecationStatus::kHardDisable)));
}

#if !BUILDFLAG(IS_ANDROID)
WebstorePrivateShouldShowEnterprisePromotionBannerFunction::
    WebstorePrivateShouldShowEnterprisePromotionBannerFunction() = default;
WebstorePrivateShouldShowEnterprisePromotionBannerFunction::
    ~WebstorePrivateShouldShowEnterprisePromotionBannerFunction() = default;

void WebstorePrivateShouldShowEnterprisePromotionBannerFunction::
    SetFakePromotionEligibilityCheckerForTesting(
        std::unique_ptr<enterprise_promotion::PromotionEligibilityChecker>
            checker) {
  promotion_eligibility_checker_ = std::move(checker);
}

ExtensionFunction::ResponseAction
WebstorePrivateShouldShowEnterprisePromotionBannerFunction::Run() {
  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context());
  // To reduce server requests, use cache result if it is valid.
  const base::Time expiration_time =
      prefs->GetTime(pref_names::kEnterprisePromotionExpirationTime);
  if (!expiration_time.is_null() && base::Time::Now() <= expiration_time) {
    std::string promotion_type_string =
        api::webstore_private::ToString(WebstorePromotionBannerPrefToApiResult(
            static_cast<enterprise::PromotionType>(prefs->GetInteger(
                enterprise_promotion::kEnterprisePromotionEligibility))));
    return RespondNow(WithArguments(promotion_type_string));
  }

  // If multiples tags are opened at the same time without valid cache, only the
  // first page will be checked and potential get banner.
  enterprise::PromotionType default_pref =
      enterprise::PromotionType::kUnspecified;
  prefs->SetInteger(enterprise_promotion::kEnterprisePromotionEligibility,
                    static_cast<int>(default_pref));
  prefs->SetTime(pref_names::kEnterprisePromotionExpirationTime,
                 base::Time::Now() + base::Days(1));

  // A fake checker may be created ahead of time in test.
  if (!promotion_eligibility_checker_) {
    promotion_eligibility_checker_ =
        ExtensionsAPIClient::Get()
            ->GetWebstorePrivateAPIDelegate()
            ->CreatePromotionEligibilityChecker(
                browser_context(),
                prefs->GetBoolean(pref_names::kHasDismissedEnterprisePromotion),
                base::FeatureList::IsEnabled(
                    extensions_features::kEnableShouldShowPromotion));

    // If checker can't be created, return the default response for the
    // unspecified.
    if (!promotion_eligibility_checker_) {
      return RespondNow(WithArguments(api::webstore_private::ToString(
          WebstorePromotionBannerPrefToApiResult(default_pref))));
    }
  }

  promotion_eligibility_checker_->MaybeCheckPromotionEligibility(base::BindOnce(
      &WebstorePrivateShouldShowEnterprisePromotionBannerFunction::
          OnPromotionEligibilityDetermined,
      this));

  return RespondLater();
}

void WebstorePrivateShouldShowEnterprisePromotionBannerFunction::
    OnPromotionEligibilityDetermined(
        enterprise_management::GetUserEligiblePromotionsResponse response) {
  enterprise::PromotionType pref_promotion_type;

  switch (response.promotions().cws_privacy_details_promotion()) {
    case enterprise_management::CHROME_ENTERPRISE_CORE:
      pref_promotion_type = enterprise::PromotionType::kChromeEnterpriseCore;
      break;
    case enterprise_management::CHROME_ENTERPRISE_PREMIUM:
      pref_promotion_type = enterprise::PromotionType::kChromeEnterprisePremium;
      break;
    default:
      pref_promotion_type = enterprise::PromotionType::kUnspecified;
      break;
  }

  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context());
  prefs->SetInteger(enterprise_promotion::kEnterprisePromotionEligibility,
                    static_cast<int>(pref_promotion_type));
  prefs->SetTime(pref_names::kEnterprisePromotionExpirationTime,
                 base::Time::Now() + base::Days(1));

  Respond(WithArguments(api::webstore_private::ToString(
      WebstorePromotionBannerPrefToApiResult(pref_promotion_type))));
}

WebstorePrivateLogEnterprisePromoShownFunction::
    WebstorePrivateLogEnterprisePromoShownFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateLogEnterprisePromoShownFunction::Run() {
  base::UmaHistogramEnumeration(
      "Enterprise.CwsPromotionBannerEvent",
      enterprise::CwsPromotionBannerEvent::kDisplayed);

  return RespondNow(NoArguments());
}

WebstorePrivateOnEnterprisePromoClickFunction::
    WebstorePrivateOnEnterprisePromoClickFunction() = default;

ExtensionFunction::ResponseAction
WebstorePrivateOnEnterprisePromoClickFunction::Run() {
  PrefService* prefs = user_prefs::UserPrefs::Get(browser_context());
  prefs->SetBoolean(pref_names::kHasDismissedEnterprisePromotion, true);
  prefs->SetInteger(enterprise_promotion::kEnterprisePromotionEligibility,
                    static_cast<int>(enterprise::PromotionType::kUnspecified));

  base::UmaHistogramEnumeration("Enterprise.CwsPromotionBannerEvent",
                                enterprise::CwsPromotionBannerEvent::kClicked);
  return RespondNow(NoArguments());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace extensions
