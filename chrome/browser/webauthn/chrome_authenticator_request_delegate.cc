// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/passwords/passwords_client_ui_delegate.h"
#include "chrome/browser/ui/webauthn/user_actions.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_controller.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_model.h"
#include "chrome/browser/webauthn/enclave_manager.h"
#include "chrome/browser/webauthn/enclave_manager_factory.h"
#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator.h"
#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator_controller.h"
#include "chrome/browser/webauthn/gpm/local_gpm_passkeys_util.h"
#include "chrome/browser/webauthn/gpm_enclave_controller.h"
#include "chrome/browser/webauthn/immediate_request_rate_limiter_factory.h"
#include "chrome/browser/webauthn/passkey_model_factory.h"
#include "chrome/browser/webauthn/webauthn_metrics_util.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "chrome/common/chrome_version.h"
#include "chrome/common/pref_names.h"
#include "components/device_event_log/device_event_log.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/trusted_vault/frontend_trusted_vault_connection.h"
#include "components/user_prefs/user_prefs.h"
#include "components/webauthn/content/browser/immediate_request_rate_limiter.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "components/webauthn/core/browser/webauthn_metrics_util.h"
#include "content/public/browser/authenticator_request_client_delegate.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_authentication_request_proxy.h"
#include "content/public/browser/web_contents.h"
#include "crypto/random.h"
#include "device/fido/authenticator_get_assertion_response.h"
#include "device/fido/cable/v2_constants.h"
#include "device/fido/cable/v2_handshake.h"
#include "device/fido/discoverable_credential_metadata.h"
#include "device/fido/enclave/enclave_discovery.h"
#include "device/fido/enclave/types.h"
#include "device/fido/fido_authenticator.h"
#include "device/fido/fido_discovery_base.h"
#include "device/fido/fido_discovery_factory.h"
#include "device/fido/fido_request_handler_base.h"
#include "device/fido/network_context_factory.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "device/fido/public/fido_types.h"
#include "device/fido/public/public_key_credential_descriptor.h"
#include "device/fido/public/public_key_credential_user_entity.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/url_pattern.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/mojom/credentialmanagement/credential_type_flags.mojom.h"
#include "third_party/icu/source/common/unicode/locid.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/native_ui_types.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/dice_tab_helper.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate_mac.h"
#include "device/fido/mac/credential_metadata.h"
#include "ui/views/widget/widget.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/webauthn/local_credential_management_win.h"
#include "device/fido/win/authenticator.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/components/webauthn/webauthn_request_registrar.h"
#include "ui/aura/window.h"
#endif

using PasswordCredentials = PasswordCredentialFetcher::PasswordCredentials;
using UIPresentation = ChromeAuthenticatorRequestDelegate::UIPresentation;
using TransportAvailabilityInfo =
    device::FidoRequestHandlerBase::TransportAvailabilityInfo;

namespace {

ChromeAuthenticatorRequestDelegate::TestObserver* g_observer = nullptr;

static constexpr char kGoogleRpId[] = "google.com";

// Returns true iff the credential is reported as being present on the platform
// authenticator (i.e. it is not a phone or icloud credential).
bool IsCredentialFromPlatformAuthenticator(
    device::DiscoverableCredentialMetadata cred) {
  return cred.source != device::AuthenticatorType::kICloudKeychain &&
         cred.source != device::AuthenticatorType::kPhone;
}

// Returns true iff |user_id| starts with the prefix reserved for passkeys used
// to authenticate to Google services.
bool UserIdHasGooglePasskeyAuthPrefix(const std::vector<uint8_t>& user_id) {
  static constexpr std::string_view kPrefix = "GOOGLE_ACCOUNT:";
  return user_id.size() >= kPrefix.size() &&
         base::span(user_id).first(kPrefix.size()) == base::span(kPrefix);
}

// Filters |passkeys| to only contain credentials that are used to authenticate
// to Google services.
void FilterGoogleAuthPasskeys(
    std::vector<device::DiscoverableCredentialMetadata>* passkeys) {
  std::erase_if(*passkeys, [](const auto& passkey) {
    return IsCredentialFromPlatformAuthenticator(passkey) &&
           !UserIdHasGooglePasskeyAuthPrefix(passkey.user.id);
  });
}

#if BUILDFLAG(IS_MAC)
const char kWebAuthnTouchIdLastUsed[] = "webauthn.touchid.last_used";

// kMacOsRecentlyUsedMaxDays specifies how recently the macOS profile
// authenticator must have been used (for the current profile) to be considered
// "actively" used. Chrome may default to the profile authenticator in more
// cases if it is being actively used.
const int kMacOsRecentlyUsedMaxDays = 31;
#endif

// CableLinkingEventHandler handles linking information sent by caBLEv2
// authenticators. This linking information can come after the WebAuthn
// operation has resolved and thus after the
// `ChromeAuthenticatorRequestDelegate` has been destroyed. Thus this object is
// owned by the callback itself, and can save linking information until the
// point where the `Profile` itself is destroyed.
class CableLinkingEventHandler : public ProfileObserver {
 public:
  explicit CableLinkingEventHandler(Profile* profile) : profile_(profile) {
    profile_->AddObserver(this);
  }

  ~CableLinkingEventHandler() override {
    if (profile_) {
      profile_->RemoveObserver(this);
      profile_ = nullptr;
    }
  }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override {
    CHECK_EQ(profile, profile_, base::NotFatalUntil::M163);
    profile_->RemoveObserver(this);
    profile_ = nullptr;
  }

 private:
  raw_ptr<Profile> profile_;
};

bool SkipGpmPasskeyCreationForOwnAccount(
    device::FidoRequestType request_type,
    const std::string& rp_id,
    std::string_view user_name,
    const CoreAccountInfo& primary_account_info) {
  // Don't let GPM create a passkey for its own account within itself.
  //
  // The request username is either the full email address (GAIA users) or just
  // the local part (google.com users).
  //
  // Note that if the string does not contain an '@', `substr(0, npos)` will
  // return the whole string.
  const std::string account_email_local_part =
      primary_account_info.email.substr(0,
                                        primary_account_info.email.find('@'));
  return request_type == device::FidoRequestType::kMakeCredential &&
         rp_id == kGoogleRpId &&
         (user_name == primary_account_info.email ||
          user_name == account_email_local_part);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
bool IsPrimaryChromeSigninPage(content::RenderFrameHost* rfh) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  DiceTabHelper* tab_helper =
      web_contents ? DiceTabHelper::FromWebContents(web_contents) : nullptr;
  return tab_helper && tab_helper->IsPrimaryChromeSigninPage();
}
#endif

constexpr char kSigninHybridPasskeyEngagementHistogram[] =
    "Signin.HybridPasskey.InlineQrEngagement";
constexpr char kSigninHybridPasskeyOutcomeHistogram[] =
    "Signin.HybridPasskey.Outcome";
constexpr char kHybridOutcomeHistogram[] = "WebAuthentication.Hybrid.Outcome";
constexpr char kHybridQrEngagementHistogram[] =
    "WebAuthentication.Hybrid.QrEngagement";

// Creates a network context factory for caBLE and enclave connections. With
// `kWebAuthnHybridUseFrameNetworkContext`, requests go through the frame's
// storage partition so they use the profile's network configuration (such as
// its proxy settings).
device::NetworkContextFactory CreateNetworkContextFactory(
    content::GlobalRenderFrameHostId render_frame_host_id) {
  if (base::FeatureList::IsEnabled(
          device::kWebAuthnHybridUseFrameNetworkContext)) {
    return base::BindRepeating(
        [](content::GlobalRenderFrameHostId render_frame_host_id)
            -> network::mojom::NetworkContext* {
          content::RenderFrameHost* render_frame_host =
              content::RenderFrameHost::FromID(render_frame_host_id);
          CHECK(render_frame_host);
          return render_frame_host->GetStoragePartition()->GetNetworkContext();
        },
        render_frame_host_id);
  }
  if (SystemNetworkContextManager::GetInstance()) {
    return base::BindRepeating([]() {
      return SystemNetworkContextManager::GetInstance()->GetContext();
    });
  }
  return {};
}

// Triggers a HaTS survey about the WebAuthn ("passkey") experience.
void TriggerWebAuthnHatsSurvey(content::RenderFrameHost* render_frame_host,
                               std::string_view filling_assistance) {
  if (!render_frame_host) {
    return;
  }
  if (content::WebContents* web_contents =
          content::WebContents::FromRenderFrameHost(render_frame_host)) {
    if (ChromePasswordManagerClient* client =
            ChromePasswordManagerClient::FromWebContents(web_contents)) {
      client->TriggerPersonalizationAndTrustSurvey(filling_assistance);
    }
  }
}

std::string_view GetWebAuthnAcceptedFillingAssistanceStringForHats(
    device::FidoRequestType type) {
  switch (type) {
    case device::FidoRequestType::kGetAssertion:
      return "WebAuthn credential was used";
    case device::FidoRequestType::kMakeCredential:
      return "WebAuthn credential was created";
  }
  NOTREACHED();
}

// Returns whether the given authenticator type has most user interactions in
// Chrome UI (as opposed to delegating to native OS dialogs like Windows Hello
// or Apple Passwords) in order to decide if a HaT survey can be shown about the
// user experience in Chrome.
bool HasChromeUiInteractionForHats(device::AuthenticatorType type) {
  switch (type) {
    // Most user interaction is in Chrome UI:
    case device::AuthenticatorType::kTouchID:
    case device::AuthenticatorType::kChromeOS:
    case device::AuthenticatorType::kEnclave:
    case device::AuthenticatorType::kPhone:
    case device::AuthenticatorType::kOther:
      return true;

    // Completion of authentication flow is delegated to OS:
    case device::AuthenticatorType::kWinNative:
    case device::AuthenticatorType::kICloudKeychain:
      return false;
  }
  NOTREACHED();
}

std::optional<std::string_view>
GetWebAuthnDismissedFillingAssistanceStringForHats(
    const AuthenticatorRequestDialogModel& dialog_model) {
  using Step = AuthenticatorRequestDialogModel::Step;
  switch (dialog_model.step()) {
    // Software passkey creation flows.
    case Step::kGPMCreatePasskey:
    case Step::kChromeProfileCreatePasskey:
    case Step::kGPMCreatePin:
    case Step::kGPMCreateArbitraryPin:
    case Step::kGPMTrustThisComputerCreation:
    case Step::kResidentCredentialConfirmation:
      return "WebAuthn credential creation offer dismissed";

    // Software passkey sign-in flows with discovered accounts.
    case Step::kSelectAccount:
    case Step::kPreSelectAccount:
    case Step::kGPMEnterPin:
    case Step::kGPMEnterArbitraryPin:
    case Step::kGPMTouchID:
    case Step::kGPMTrustThisComputerAssertion:
      return "WebAuthn credential sign-in offer dismissed";

    // Physical security keys and hybrid (phone) prompts.
    case Step::kUsbInsertAndActivate:
    case Step::kClientPinEntry:
    case Step::kClientPinSetup:
    case Step::kClientPinTapAgain:
    case Step::kCableV2QRCode:
    case Step::kCableV2Connecting:
      return dialog_model.request_type ==
                     device::FidoRequestType::kMakeCredential
                 ? "WebAuthn credential creation offer dismissed"
                 : "WebAuthn credential sign-in offer dismissed";

    // Selection sheets: may offer passkeys, security keys, phones, or
    // passwords.
    case Step::kSelectPriorityMechanism:
    case Step::kMechanismSelection:
      if (dialog_model.request_type ==
          device::FidoRequestType::kMakeCredential) {
        return "WebAuthn credential creation offer dismissed";
      }
      if (!dialog_model.creds.empty() ||
          std::ranges::any_of(
              dialog_model.mechanisms,
              [](const AuthenticatorRequestDialogModel::Mechanism& m) {
                using Mechanism = AuthenticatorRequestDialogModel::Mechanism;
                return !std::holds_alternative<Mechanism::Password>(m.type) &&
                       !std::holds_alternative<Mechanism::SignInAgain>(m.type);
              })) {
        return "WebAuthn credential sign-in offer dismissed";
      }
      break;

    // Errors, timeouts, autofill (handled outside modal dialog), or terminal
    // steps.
    case Step::kNotStarted:
    case Step::kPasskeyAutofill:
    case Step::kPasskeyUpgrade:
    case Step::kErrorNoAvailableTransports:
    case Step::kErrorNoPasskeys:
    case Step::kErrorGpmDisabled:
    case Step::kErrorInternalUnrecognized:
    case Step::kErrorWindowsHelloNotEnabled:
    case Step::kTimedOut:
    case Step::kKeyNotRegistered:
    case Step::kKeyAlreadyRegistered:
    case Step::kMissingCapability:
    case Step::kStorageFull:
    case Step::kClosed:
    case Step::kBlePowerOnAutomatic:
    case Step::kBlePowerOnManual:
    case Step::kBlePermissionMac:
    case Step::kOffTheRecordInterstitial:
    case Step::kCableV2Connected:
    case Step::kCableV2Error:
    case Step::kClientPinChange:
    case Step::kClientPinErrorSoftBlock:
    case Step::kClientPinErrorHardBlock:
    case Step::kClientPinErrorAuthenticatorRemoved:
    case Step::kInlineBioEnrollment:
    case Step::kRetryInternalUserVerification:
    case Step::kGPMChangePin:
    case Step::kGPMChangeArbitraryPin:
    case Step::kGPMError:
    case Step::kGPMConnecting:
    case Step::kGPMRecoverSecurityDomain:
    case Step::kGPMReauthForPinReset:
    case Step::kGPMLockedPin:
    case Step::kPasswordOsAuth:
    case Step::kPlatformAuthenticator:
      break;
  }
  return std::nullopt;
}

}  // namespace

// static
void ChromeAuthenticatorRequestDelegate::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterListPref(prefs::kSecurityKeyPermitAttestation);
  registry->RegisterIntegerPref(
      webauthn::pref_names::kEnclaveDeclinedGPMCredentialCreationCount, 0);
  registry->RegisterIntegerPref(
      webauthn::pref_names::kEnclaveDeclinedGPMBootstrappingCount, 0);
#if BUILDFLAG(IS_WIN)
  LocalCredentialManagementWin::RegisterProfilePrefs(registry);
#endif
#if BUILDFLAG(IS_MAC)
  registry->RegisterStringPref(
      webauthn::pref_names::kWebAuthnTouchIdMetadataSecretPrefName,
      std::string());
  registry->RegisterStringPref(kWebAuthnTouchIdLastUsed, std::string());
  // This boolean preference is used as a tristate. If unset, whether or not to
  // default to iCloud is determined based on several factors.
  // (See `ShouldCreateInICloudKeychain`.) If set, then this preference is
  // controlling.
  //
  // The default value of this preference only determines whether the toggle
  // in settings will show as set or not when the preference hasn't been
  // explicitly set. Since the behaviour is actually more complex than can be
  // expressed in a boolean, this is always an approximation.
  registry->RegisterBooleanPref(
      prefs::kCreatePasskeysInICloudKeychain,
      ShouldCreateInICloudKeychain(
          RequestSource::kWebAuthentication,
          // Whether or not the user is actively using the profile authenticator
          // is stored in preferences, which aren't available at this time while
          // we're still registering them. Thus we assume that they are not.
          /*is_active_profile_authenticator_user=*/false,
          IsICloudKeychainConfiguredForPasskeys(),
          /*request_is_for_google_com=*/false, /*preference=*/std::nullopt));
#endif
}

ChromeAuthenticatorRequestDelegate::ChromeAuthenticatorRequestDelegate(
    content::RenderFrameHost* render_frame_host)
    : render_frame_host_id_(render_frame_host->GetGlobalId()),
      dialog_model_(base::MakeRefCounted<AuthenticatorRequestDialogModel>(
          GetRenderFrameHost())),
      dialog_controller_(std::make_unique<AuthenticatorRequestDialogController>(
          dialog_model_.get(),
          GetRenderFrameHost())),
      barrier_(
          std::make_unique<UiReadinessBarrier>(this, dialog_model_.get())) {
  dialog_model_->observers.AddObserver(this);
  if (g_observer) {
    g_observer->Created(this);
  }
}

ChromeAuthenticatorRequestDelegate::~ChromeAuthenticatorRequestDelegate() {
  // Currently, completion of the request is indicated by //content destroying
  // this delegate.
  dialog_model_->OnRequestComplete();
  dialog_model_->observers.RemoveObserver(this);

  MaybeRecordHybridPasskeyOutcome(
      HybridPasskeyTerminationReason::kOtherFailure);
  MaybeRecordHybridPasskeyEngagement();

  if (g_observer) {
    g_observer->OnDestroy(this);
  }

  // Destruction of this class can in some cases be triggered by observers of
  // step transitions in the `AuthenticatorRequestDialogController`. Deferring
  // deletion allows the stack to unwind first.
  // See https://crbug.com/539754136.
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(dialog_controller_));
}

// static
void ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(
    TestObserver* observer) {
  CHECK(!observer || !g_observer);
  g_observer = observer;
}

base::WeakPtr<ChromeAuthenticatorRequestDelegate>
ChromeAuthenticatorRequestDelegate::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

GPMEnclaveController*
ChromeAuthenticatorRequestDelegate::enclave_controller_for_testing() const {
  return enclave_controller_.get();
}

GpmBrowserAuthenticatorController*
ChromeAuthenticatorRequestDelegate::gpm_browser_controller_for_testing() const {
  return gpm_browser_controller_.get();
}

void ChromeAuthenticatorRequestDelegate::SetRelyingPartyId(
    const std::string& rp_id) {
  dialog_model_->relying_party_id = rp_id;
}

void ChromeAuthenticatorRequestDelegate::SetUIPresentation(
    UIPresentation ui_presentation) {
  dialog_controller_->SetUIPresentation(ui_presentation);
}

void ChromeAuthenticatorRequestDelegate::SetAmbientChipOnly(
    bool ambient_chip_only) {
  dialog_model_->ambient_chip_only = ambient_chip_only;
}

bool ChromeAuthenticatorRequestDelegate::DoesBlockRequestOnFailure(
    InterestingFailureReason reason) {
  if (!webauthn_ui_enabled()) {
    return false;
  }

  // If the UI was already in the state where we asked the user to complete the
  // transaction on the other device then any errors are immediately resolved.
  // Very likely the user canceled on the phone and doesn't want to see another
  // error UI on the desktop.
  if (cable_device_ready_) {
    return false;
  }

  switch (reason) {
    case InterestingFailureReason::kTimeout:
      dialog_controller_->OnRequestTimeout();
      break;
    case InterestingFailureReason::kKeyNotRegistered:
      dialog_controller_->OnActivatedKeyNotRegistered();
      break;
    case InterestingFailureReason::kKeyAlreadyRegistered:
      dialog_controller_->OnActivatedKeyAlreadyRegistered();
      break;
    case InterestingFailureReason::kSoftPINBlock:
      dialog_controller_->OnSoftPINBlock();
      break;
    case InterestingFailureReason::kHardPINBlock:
      dialog_controller_->OnHardPINBlock();
      break;
    case InterestingFailureReason::kAuthenticatorRemovedDuringPINEntry:
      dialog_controller_->OnAuthenticatorRemovedDuringPINEntry();
      break;
    case InterestingFailureReason::kAuthenticatorMissingResidentKeys:
      dialog_controller_->OnAuthenticatorMissingResidentKeys();
      break;
    case InterestingFailureReason::kAuthenticatorMissingUserVerification:
      dialog_controller_->OnAuthenticatorMissingUserVerification();
      break;
    case InterestingFailureReason::kAuthenticatorMissingLargeBlob:
      dialog_controller_->OnAuthenticatorMissingLargeBlob();
      break;
    case InterestingFailureReason::kNoCommonAlgorithms:
      dialog_controller_->OnNoCommonAlgorithms();
      break;
    case InterestingFailureReason::kStorageFull:
      dialog_controller_->OnAuthenticatorStorageFull();
      break;
    case InterestingFailureReason::kUserConsentDenied:
      dialog_controller_->OnUserConsentDenied();
      break;
    case InterestingFailureReason::kWinUserCancelled:
      return dialog_controller_->OnWinUserCancelled();
    case InterestingFailureReason::kHybridTransportError:
      return dialog_controller_->OnHybridTransportError();
    case InterestingFailureReason::kNoPasskeys:
      return dialog_controller_->OnNoPasskeys();
    case InterestingFailureReason::kEnclaveError:
      // TODO(crbug.com/570170982): Separate `MakeCredentialStatus` /
      // `GetAssertionStatus` (and outcome metrics) for
      // `GpmBrowserAuthenticator` from `kEnclaveError`.
      if (gpm_browser_controller_) {
        return gpm_browser_controller_->OnAuthenticatorError();
      }
      return enclave_controller_ ? enclave_controller_->OnEnclaveError()
                                 : false;
    case InterestingFailureReason::kEnclaveCancel:
      dialog_model_->CancelAuthenticatorRequest();
      break;
  }
  return true;
}

void ChromeAuthenticatorRequestDelegate::OnTransactionSuccessful(
    RequestSource request_source,
    device::FidoRequestType request_type,
    device::AuthenticatorType authenticator_type) {
  if (request_source != RequestSource::kWebAuthentication) {
    return;
  }
  MaybeRecordHybridPasskeyOutcome(
      authenticator_type == device::AuthenticatorType::kPhone
          ? HybridPasskeyOutcome::kSuccess
          : HybridPasskeyOutcome::kOtherAuthenticatorUsed);

  if (HasChromeUiInteractionForHats(authenticator_type)) {
    TriggerWebAuthnHatsSurvey(
        content::RenderFrameHost::FromID(render_frame_host_id_),
        GetWebAuthnAcceptedFillingAssistanceStringForHats(request_type));
  }

#if BUILDFLAG(IS_MAC)
  if (authenticator_type == device::AuthenticatorType::kTouchID) {
    base::Time::Exploded exploded;
    base::Time::Now().UTCExplode(&exploded);
    profile()->GetPrefs()->SetString(
        kWebAuthnTouchIdLastUsed,
        base::StringPrintf("%04d-%02d-%02d", exploded.year, exploded.month,
                           exploded.day_of_month));
    webauthn::user_actions::RecordChromeProfileSuccess();
  }
  if (authenticator_type == device::AuthenticatorType::kICloudKeychain) {
    webauthn::user_actions::RecordICloudSuccess();
  }

  dialog_controller_->RecordMacOsSuccessHistogram(request_type,
                                                  authenticator_type);
#elif BUILDFLAG(IS_WIN)
  if (authenticator_type == device::AuthenticatorType::kWinNative) {
    webauthn::user_actions::RecordWindowsHelloSuccess();
  }
#endif  // BUILDFLAG(IS_MAC)
  if (authenticator_type == device::AuthenticatorType::kEnclave) {
    if (dialog_model_->in_onboarding_flow) {
      RecordOnboardingEvent(webauthn::metrics::OnboardingEvents::kSucceeded);
    }
    switch (request_type) {
      case device::FidoRequestType::kGetAssertion:
        webauthn::metrics::RecordGPMGetAssertionEvent(
            webauthn::metrics::GPMGetAssertionEvents::kSuccess);
        break;
      case device::FidoRequestType::kMakeCredential:
        webauthn::metrics::RecordGPMMakeCredentialEvent(
            webauthn::metrics::GPMMakeCredentialEvents::kSuccess);
        break;
    }
    webauthn::user_actions::RecordGpmSuccess();
  }
}

void ChromeAuthenticatorRequestDelegate::OnTransactionFailed(
    std::optional<device::AuthenticatorType> authenticator_type,
    InterestingFailureReason reason) {
  // Other authenticators keep running after a hybrid event is received. A
  // failure from one of them (e.g. a security key tapped after scanning the QR
  // code) ends the request, so it is recorded as `kOtherAuthenticatorUsed`
  // rather than mapped from `reason`. Failures from the phone, or not
  // attributable to any authenticator (e.g. a timeout), are mapped from
  // `reason`.
  if (!authenticator_type ||
      *authenticator_type == device::AuthenticatorType::kPhone) {
    MaybeRecordHybridPasskeyOutcome(reason);
  } else {
    MaybeRecordHybridPasskeyOutcome(
        HybridPasskeyOutcome::kOtherAuthenticatorUsed);
  }
}

void ChromeAuthenticatorRequestDelegate::RegisterActionCallbacks(
    base::OnceClosure cancel_callback,
    base::OnceClosure immediate_not_found_callback,
    base::RepeatingClosure start_over_callback,
    AccountPreselectedCallback account_preselected_callback,
    PasswordSelectedCallback password_selected_callback,
    device::FidoRequestHandlerBase::RequestCallback request_callback,
    base::OnceClosure cancel_ui_timeout_callback,
    base::RepeatingClosure bluetooth_adapter_power_on_callback,
    base::RepeatingCallback<
        void(device::FidoRequestHandlerBase::BlePermissionCallback)>
        request_ble_permission_callback) {
  cancel_callback_ = std::move(cancel_callback);
  immediate_not_found_callback_ = std::move(immediate_not_found_callback);
  start_over_callback_ = std::move(start_over_callback);
  account_preselected_callback_ = std::move(account_preselected_callback);
  password_selected_callback_ = std::move(password_selected_callback);
  request_callback_ = request_callback;
  cancel_ui_timeout_callback_ = std::move(cancel_ui_timeout_callback);

  dialog_controller_->SetRequestCallback(request_callback);
  dialog_controller_->SetAccountPreselectedCallback(
      account_preselected_callback_);
  dialog_controller_->SetBluetoothAdapterPowerOnCallback(
      bluetooth_adapter_power_on_callback);
  dialog_controller_->SetRequestBlePermissionCallback(
      request_ble_permission_callback);
  if (password_ui_controller_) {
    password_ui_controller_->SetPasswordSelectedCallback(base::BindRepeating(
        &ChromeAuthenticatorRequestDelegate::OnPasswordSelected,
        weak_ptr_factory_.GetWeakPtr()));
  }
}

void ChromeAuthenticatorRequestDelegate::ConfigureDiscoveries(
    const url::Origin& origin,
    const std::string& rp_id,
    RequestSource request_source,
    device::FidoRequestType request_type,
    std::optional<device::ResidentKeyRequirement> resident_key_requirement,
    device::UserVerificationRequirement user_verification_requirement,
    bool cmtg_key_requested,
    std::optional<std::string_view> user_name,
    bool browser_provided_passkeys_available,
    device::FidoDiscoveryFactory* discovery_factory) {
  CHECK(request_type == device::FidoRequestType::kGetAssertion ||
            resident_key_requirement.has_value(),
        base::NotFatalUntil::M163);
  request_source_ = request_source;
  platform_discoveries_.clear();
  enclave_controller_.reset();
  gpm_browser_controller_.reset();

  // Without the UI enabled, discoveries like caBLE, Android AOA, iCloud
  // keychain, and the enclave, don't make sense.
  if (!webauthn_ui_enabled()) {
    return;
  }

  // If the discovery factory is not provided, it means that the request is
  // for passwords only.
  if (!discovery_factory) {
    MaybeStartPasswordFetch(origin, /*synthesize_tai=*/true);
    return;
  }

  if (browser_provided_passkeys_available && !IsVirtualEnvironmentEnabled() &&
      request_source == RequestSource::kWebAuthentication) {
    ConfigureGpm(rp_id, request_type, user_verification_requirement,
                 cmtg_key_requested, user_name);
  }

  std::array<uint8_t, device::cablev2::kQRKeySize> qr_generator_key;
  crypto::RandBytes(qr_generator_key);
  std::string qr_string =
      device::cablev2::qr::Encode(qr_generator_key, request_type);

  auto linking_handler = std::make_unique<CableLinkingEventHandler>(profile());
  discovery_factory->set_cable_event_callback(
      base::BindRepeating(&ChromeAuthenticatorRequestDelegate::OnCableEvent,
                          weak_ptr_factory_.GetWeakPtr()));

  dialog_controller_->set_cable_transport_info(qr_string);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (IsPrimaryChromeSigninPage(GetRenderFrameHost())) {
    is_chrome_signin_request_ = true;
#if BUILDFLAG(IS_WIN)
    if (switches::IsMagiChromePasskeyAutofillEnabled()) {
      discovery_factory->set_force_hybrid_discovery(true);
    }
#endif  // BUILDFLAG(IS_WIN)
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  discovery_factory->set_cable_data(
      request_type, qr_generator_key,
      CreateNetworkContextFactory(render_frame_host_id_));

#if BUILDFLAG(IS_MAC)
  ConfigureNSWindow(discovery_factory);
#endif

  dialog_controller_->set_is_non_webauthn_request(
      request_source != RequestSource::kWebAuthentication);

#if BUILDFLAG(IS_MAC)
  ConfigureICloudKeychain(request_source, rp_id);
#endif

  MaybeStartPasswordFetch(origin, /*synthesize_tai=*/false);
}

void ChromeAuthenticatorRequestDelegate::SetHints(
    const AuthenticatorRequestClientDelegate::Hints& hints) {
  if (g_observer) {
    g_observer->HintsSet(hints);
  }
  dialog_controller_->SetHints(hints);
}

void ChromeAuthenticatorRequestDelegate::MaybeStartPasswordFetch(
    const url::Origin& origin,
    bool synthesize_tai) {
  if (PasswordsUsable()) {
    if (!password_ui_controller_) {
      password_ui_controller_ =
          std::make_unique<PasswordCredentialUIController>(
              render_frame_host_id_, dialog_model_.get());
      if (password_selected_callback_) {
        password_ui_controller_->SetPasswordSelectedCallback(
            base::BindRepeating(
                &ChromeAuthenticatorRequestDelegate::OnPasswordSelected,
                weak_ptr_factory_.GetWeakPtr()));
      }
    }
    password_fetcher_ = PasswordCredentialFetcher::Create(GetRenderFrameHost());
    password_fetcher_->FetchPasswords(
        origin.GetURL(),
        base::BindOnce(
            &ChromeAuthenticatorRequestDelegate::OnPasswordCredentialsReceived,
            AsWeakPtr()));

    if (synthesize_tai) {
      // The UI logic currently waits for both the password fetch and the
      // transport availability enumeration to complete before showing. In
      // password-only requests, there is no FidoRequestHandler to provide the
      // transport availability, so we must synthesize a default one to unblock
      // the UI.
      // TODO(crbug.com/473447690): Decouple the UI layer from TAI.
      TransportAvailabilityInfo tai;
      tai.request_type = device::FidoRequestType::kGetAssertion;
      OnTransportAvailabilityEnumerated(std::move(tai));
    }
  }
}

void ChromeAuthenticatorRequestDelegate::SelectAccount(
    std::vector<device::AuthenticatorGetAssertionResponse> responses,
    base::OnceCallback<void(device::AuthenticatorGetAssertionResponse)>
        callback) {
  if (!webauthn_ui_enabled()) {
    // Requests with UI disabled should never reach account selection.
    CHECK(IsVirtualEnvironmentEnabled(), base::NotFatalUntil::M163);

    // The browser is being automated. Select the first credential to support
    // automation of discoverable credentials.
    // TODO(crbug.com/40639383): Provide a way to determine which account gets
    // picked.
    std::move(callback).Run(std::move(responses.at(0)));
    return;
  }

  if (g_observer) {
    g_observer->AccountSelectorShown(responses);
    std::move(callback).Run(std::move(responses.at(0)));
    return;
  }

  dialog_controller_->SelectAccount(std::move(responses), std::move(callback));
}

bool ChromeAuthenticatorRequestDelegate::webauthn_ui_enabled() const {
  return dialog_controller_->ui_presentation() != UIPresentation::kDisabled;
}

void ChromeAuthenticatorRequestDelegate::SetCredentialTypes(
    int credential_type_flags) {
  credential_types_ = credential_type_flags;
}

void ChromeAuthenticatorRequestDelegate::SetCredentialIdFilter(
    std::vector<device::PublicKeyCredentialDescriptor> credential_list) {
  credential_filter_ = std::move(credential_list);
}

void ChromeAuthenticatorRequestDelegate::SetUserEntityForMakeCredentialRequest(
    const device::PublicKeyCredentialUserEntity& user_entity) {
  dialog_model_->user_entity = user_entity;
}

void ChromeAuthenticatorRequestDelegate::ConfigureGpm(
    const std::string& rp_id,
    device::FidoRequestType request_type,
    device::UserVerificationRequirement user_verification_requirement,
    bool cmtg_key_requested,
    std::optional<std::string_view> user_name) {
  // Creating credentials in GPM can be disabled by policy, but get() is always
  // allowed.
  const bool gpm_passkeys_creation_enabled =
      profile()->GetPrefs()->GetBoolean(
          password_manager::prefs::kCredentialsEnableService) &&
      profile()->GetPrefs()->GetBoolean(
          password_manager::prefs::kCredentialsEnablePasskeys);
  if (!gpm_passkeys_creation_enabled) {
    dialog_model_->gpm_create_available_but_disabled_by_policy = true;
    if (request_type == device::FidoRequestType::kMakeCredential) {
      FIDO_LOG(EVENT) << "GPM unavailable (create disabled by policy)";
      return;
    }
  }

  auto* const identity_manager =
      IdentityManagerFactory::GetForProfile(profile()->GetOriginalProfile());
  const auto consent = signin::ConsentLevel::kSignin;
  if (!identity_manager->HasPrimaryAccount(consent)) {
    FIDO_LOG(EVENT) << "GPM unavailable (no primary account)";
    return;
  }
  CoreAccountInfo account_info =
      identity_manager->GetPrimaryAccountInfo(consent);
  if (SkipGpmPasskeyCreationForOwnAccount(
          request_type, rp_id, user_name.value_or(""), account_info)) {
    FIDO_LOG(EVENT) << "GPM unavailable (create request for own account)";
    return;
  }

  // GPM is available. Configure discovery and request controller.
  bool use_gpm_browser_authenticator = false;
  if (webauthn::IsLocalGpmPasskeysEnabled()) {
    switch (device::kWebAuthnLocalGpmPasskeysMode.Get()) {
      case device::LocalGpmPasskeysMode::kAllUsers:
        use_gpm_browser_authenticator = true;
        break;
      case device::LocalGpmPasskeysMode::kNewUsersOnly: {
        EnclaveManager* enclave_manager =
            EnclaveManagerFactory::GetAsEnclaveManagerForProfile(
                profile()->GetOriginalProfile());
        if (!enclave_manager) {
          use_gpm_browser_authenticator = true;
        } else {
          // `BrowserProvidedPasskeysAvailable()` loads `enclave_manager` before
          // `ConfigureDiscoveries()` is called.
          CHECK(enclave_manager->IsLoaded());
          use_gpm_browser_authenticator = !enclave_manager->IsRegistered();
        }
        break;
      }
    }
  }

  const bool is_passkey_upgrade =
      dialog_controller_->ui_presentation() == UIPresentation::kPasskeyUpgrade;
  if (use_gpm_browser_authenticator) {
    if (is_passkey_upgrade) {
      // TODO(crbug.com/570170982): Support `GpmBrowserAuthenticator` in
      // `PasskeyUpgradeRequestController`.
      NOTIMPLEMENTED();
      return;
    }
    auto discovery = std::make_unique<GpmBrowserAuthenticatorDiscovery>();
    GpmBrowserAuthenticatorDiscovery::AddAuthenticatorCallback
        request_callback = discovery->GetAddAuthenticatorCallback();
    platform_discoveries_.push_back(std::move(discovery));
    gpm_browser_controller_ =
        std::make_unique<GpmBrowserAuthenticatorController>(
            *GetRenderFrameHost(), *dialog_model_, rp_id, request_type,
            user_verification_requirement, std::move(request_callback));
    return;
  }

  using EnclaveEventStream = device::FidoDiscoveryBase::EventStream<
      std::unique_ptr<device::enclave::CredentialRequest>>;
  auto [enclave_request_callback, event_stream] = EnclaveEventStream::New();
  platform_discoveries_.push_back(
      std::make_unique<device::enclave::EnclaveAuthenticatorDiscovery>(
          std::move(event_stream),
          CreateNetworkContextFactory(render_frame_host_id_)));

  if (is_passkey_upgrade) {
    // PasskeyUpgradeRequestController will handle enclave transactions in place
    // of the "regular" GPMEnclaveController.
    dialog_controller_->ConfigureEnclaveForUpgrade(
        std::move(enclave_request_callback), cmtg_key_requested);
    return;
  }

  enclave_controller_ = std::make_unique<GPMEnclaveController>(
      GetRenderFrameHost(), dialog_model_.get(), rp_id, request_type,
      user_verification_requirement, cmtg_key_requested,
      std::move(enclave_request_callback));
}

std::vector<std::unique_ptr<device::FidoDiscoveryBase>>
ChromeAuthenticatorRequestDelegate::CreatePlatformDiscoveries() {
  return std::exchange(platform_discoveries_, {});
}
void ChromeAuthenticatorRequestDelegate::StartObserving(
    device::FidoRequestHandlerBase* request_handler) {
  request_handler_observation_.Observe(request_handler);
}

void ChromeAuthenticatorRequestDelegate::StopObserving(
    device::FidoRequestHandlerBase* request_handler) {
  request_handler_observation_.Reset();
}

void ChromeAuthenticatorRequestDelegate::OnTransportAvailabilityEnumerated(
    TransportAvailabilityInfo data) {
  if (g_observer) {
    g_observer->OnPreTransportAvailabilityEnumerated(this);
  }

  if (!webauthn_ui_enabled()) {
    return;
  }

  barrier_->SetTransportAvailabilityInfo(std::move(data));
}

bool ChromeAuthenticatorRequestDelegate::EmbedderControlsAuthenticatorDispatch(
    const device::FidoAuthenticator& authenticator) {
  // Decide whether the //device/fido code should dispatch the current
  // request to an authenticator immediately after it has been
  // discovered, or whether the embedder/UI takes charge of that by
  // invoking its RequestCallback.
  if (!webauthn_ui_enabled()) {
    // There is no UI to handle request dispatch.
    return false;
  }
  if (authenticator.GetType() == device::AuthenticatorType::kEnclave) {
    return false;
  }

  const UIPresentation ui_presentation = dialog_controller_->ui_presentation();
  if ((ui_presentation == UIPresentation::kAutofill ||
       ui_presentation == UIPresentation::kAmbient) &&
      (dialog_model_->step() ==
           AuthenticatorRequestDialogModel::Step::kPasskeyAutofill ||
       dialog_model_->step() ==
           AuthenticatorRequestDialogModel::Step::kNotStarted)) {
    // If the inlined QR code suggestion feature is enabled, we do not want to
    // control (block) dispatch for hybrid authenticators during conditional UI,
    // but only on primary Chrome sign-in pages. This starts the background
    // hybrid handshake advertising immediately on page load to make the QR
    // string payload instantly available for rendering inside the Autofill
    // popup, while avoiding unnecessary Bluetooth advertising on other pages.
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    if (IsPrimaryChromeSigninPage(GetRenderFrameHost()) &&
        switches::IsMagiChromePasskeyAutofillEnabled() &&
        authenticator.AuthenticatorTransport() ==
            device::FidoTransportProtocol::kHybrid) {
      return false;
    }
#endif
    // There is an active conditional or ambient request that is not showing any
    // modal UI. The UI will dispatch to any plugged in authenticators after the
    // user selects an option.
    return true;
  }
  auto transport = authenticator.AuthenticatorTransport();
  return !transport ||  // Windows
         *transport == device::FidoTransportProtocol::kInternal;
}

void ChromeAuthenticatorRequestDelegate::FidoAuthenticatorAdded(
    const device::FidoAuthenticator& authenticator) {
  if (!webauthn_ui_enabled()) {
    return;
  }

  dialog_controller_->AddAuthenticator(authenticator);
}

void ChromeAuthenticatorRequestDelegate::FidoAuthenticatorRemoved(
    std::string_view authenticator_id) {
  if (!webauthn_ui_enabled()) {
    return;
  }

  dialog_controller_->RemoveAuthenticator(authenticator_id);
}

void ChromeAuthenticatorRequestDelegate::BluetoothAdapterStatusChanged(
    device::FidoRequestHandlerBase::BleStatus ble_status) {
  dialog_controller_->BluetoothAdapterStatusChanged(ble_status);
}

bool ChromeAuthenticatorRequestDelegate::SupportsPIN() const {
  return true;
}

void ChromeAuthenticatorRequestDelegate::CollectPIN(
    CollectPINOptions options,
    base::OnceCallback<void(std::u16string)> provide_pin_cb) {
  dialog_controller_->CollectPIN(options.reason, options.error,
                                 options.min_pin_length, options.attempts,
                                 std::move(provide_pin_cb));
}

void ChromeAuthenticatorRequestDelegate::StartBioEnrollment(
    base::OnceClosure next_callback) {
  dialog_controller_->StartInlineBioEnrollment(std::move(next_callback));
}

void ChromeAuthenticatorRequestDelegate::OnSampleCollected(
    int bio_samples_remaining) {
  dialog_controller_->OnSampleCollected(bio_samples_remaining);
}

void ChromeAuthenticatorRequestDelegate::FinishCollectToken() {
  dialog_controller_->FinishCollectToken();
}

void ChromeAuthenticatorRequestDelegate::OnRetryUserVerification(int attempts) {
  dialog_controller_->OnRetryUserVerification(attempts);
}

void ChromeAuthenticatorRequestDelegate::OnStartOver() {
  CHECK(start_over_callback_, base::NotFatalUntil::M163);
  // If the request is restarted within the same delegate, record the
  // outcome for the prior attempt before resetting for the new attempt.
  MaybeRecordHybridPasskeyOutcome(
      HybridPasskeyTerminationReason::kUserCancelled);
  MaybeRecordHybridPasskeyEngagement();
  dialog_model_->generation++;
  if (g_observer) {
    g_observer->PreStartOver();
  }
  start_over_callback_.Run();
}

void ChromeAuthenticatorRequestDelegate::OnModelDestroyed(
    AuthenticatorRequestDialogModel* model) {
  CHECK_EQ(model, dialog_model_.get(), base::NotFatalUntil::M163);
}

void ChromeAuthenticatorRequestDelegate::OnStepTransition() {
  if (dialog_model_->step() ==
      AuthenticatorRequestDialogModel::Step::kCableV2QRCode) {
    hybrid_passkey_modal_qr_shown_ = true;
  }
}

void ChromeAuthenticatorRequestDelegate::OnCancelRequest() {
  MaybeRecordHybridPasskeyOutcome(
      HybridPasskeyTerminationReason::kUserCancelled);

  if (std::optional<std::string_view> filling_assistance =
          GetWebAuthnDismissedFillingAssistanceStringForHats(*dialog_model_)) {
    TriggerWebAuthnHatsSurvey(
        content::RenderFrameHost::FromID(render_frame_host_id_),
        *filling_assistance);
  }

  // |cancel_callback_| must be invoked at most once as invocation of
  // |cancel_callback_| will destroy |this|.
  CHECK(cancel_callback_, base::NotFatalUntil::M163);
  std::move(cancel_callback_).Run();
}

void ChromeAuthenticatorRequestDelegate::SetPasswordUIControllerForTesting(
    std::unique_ptr<PasswordCredentialUIController> controller) {
  password_ui_controller_ = std::move(controller);
}

void ChromeAuthenticatorRequestDelegate::SetPasswordFetcherForTesting(
    std::unique_ptr<PasswordCredentialFetcher> fetcher) {
  password_fetcher_ = std::move(fetcher);
}

content::RenderFrameHost*
ChromeAuthenticatorRequestDelegate::GetRenderFrameHost() const {
  content::RenderFrameHost* ret =
      content::RenderFrameHost::FromID(render_frame_host_id_);
  CHECK(ret, base::NotFatalUntil::M163);
  return ret;
}

content::BrowserContext* ChromeAuthenticatorRequestDelegate::GetBrowserContext()
    const {
  return GetRenderFrameHost()->GetBrowserContext();
}

Profile* ChromeAuthenticatorRequestDelegate::profile() const {
  return Profile::FromBrowserContext(GetRenderFrameHost()->GetBrowserContext());
}

bool ChromeAuthenticatorRequestDelegate::MaybeHandleImmediateMediation(
    const TransportAvailabilityInfo& data,
    const PasswordCredentials& passwords) {
  if (data.request_type != device::FidoRequestType::kGetAssertion ||
      dialog_controller_->ui_presentation() !=
          UIPresentation::kModalImmediate) {
    return false;
  }

  // Always return not allowed immediate in incognito.
  if (profile()->IsOffTheRecord()) {
    base::UmaHistogramEnumeration(
        "WebAuthentication.GetAssertion.Immediate.RejectionReason",
        content::ImmediateMediationRejectionReason::kIncognito);
    return true;
  }

  if (auto* rate_limiter =
          webauthn::ImmediateRequestRateLimiterFactory::GetForProfile(
              profile())) {
    if (!rate_limiter->IsRequestAllowed(*GetRenderFrameHost())) {
      FIDO_LOG(ERROR) << "Immediate request rate limit exceeded for the main "
                         "frame's origin.";
      base::UmaHistogramEnumeration(
          "WebAuthentication.GetAssertion.Immediate.RejectionReason",
          content::ImmediateMediationRejectionReason::kRateLimited);
      return true;
    }
  }

  if (data.recognized_credentials.size() + passwords.size() == 0) {
    base::UmaHistogramEnumeration(
        "WebAuthentication.GetAssertion.Immediate.RejectionReason",
        content::ImmediateMediationRejectionReason::kNoCredentials);
    return true;
  }

  return false;
}

void ChromeAuthenticatorRequestDelegate::ShowUI(TransportAvailabilityInfo tai,
                                                PasswordCredentials passwords) {
  FilterRecognizedCredentials(&tai);

  if (MaybeHandleImmediateMediation(tai, passwords)) {
    std::move(immediate_not_found_callback_).Run();
    return;
  }

  if (!cancel_ui_timeout_callback_.is_null()) {
    std::move(cancel_ui_timeout_callback_).Run();
  }

  if (g_observer) {
    g_observer->OnTransportAvailabilityEnumerated(this, &tai);
  }

  if (dialog_model_->step() !=
      AuthenticatorRequestDialogModel::Step::kNotStarted) {
    return;
  }

  dialog_controller_->SetCredentialTypes(credential_types_);
  UpdateModelForTransportAvailability(tai);

  // Precalculate the UV method for immediate mode requests.
  dialog_model_->gpm_uv_method.reset();
  if (gpm_browser_controller_) {
    dialog_model_->gpm_uv_method =
        gpm_browser_controller_->GetUserVerificationMethod();
  } else if (enclave_controller_) {
    dialog_model_->gpm_uv_method =
        enclave_controller_->GetEnclaveUserVerificationMethod();
  }

  dialog_controller_->StartFlow(std::move(tai), std::move(passwords));

  if (g_observer) {
    g_observer->UIShown(this);
  }
}

bool ChromeAuthenticatorRequestDelegate::PasswordsUsable() {
  if (!(credential_types_ &
        static_cast<int>(blink::mojom::CredentialTypeFlags::kPassword))) {
    return false;
  }

  UIPresentation ui_presentation = dialog_controller_->ui_presentation();
  if (ui_presentation == UIPresentation::kAmbient) {
    return true;
  }

  return ui_presentation == UIPresentation::kModalImmediate;
}

bool ChromeAuthenticatorRequestDelegate::IsGpmActive() {
  if (gpm_browser_controller_) {
    return gpm_browser_controller_->is_active();
  }
  return enclave_controller_ && enclave_controller_->is_active();
}

bool ChromeAuthenticatorRequestDelegate::IsGpmReady() {
  if (gpm_browser_controller_) {
    return gpm_browser_controller_->ready_for_ui();
  }
  return !enclave_controller_ || enclave_controller_->ready_for_ui();
}

void ChromeAuthenticatorRequestDelegate::OnCableEvent(
    device::cablev2::Event event) {
  SetHybridPasskeyStageFromCableEvent(event);
  if (event == device::cablev2::Event::kReady) {
    cable_device_ready_ = true;
  }

  dialog_controller_->OnCableEvent(event);
}

void ChromeAuthenticatorRequestDelegate::GetGpmPasskeys(
    TransportAvailabilityInfo tai,
    base::OnceCallback<void(TransportAvailabilityInfo)> callback) {
  // For immediate `get()` requests, the enclave might need to do an async check
  // to see if the GPM PIN is still valid before it can be offered for user
  // verification. In this case, the enclave account state will be `kLoading` or
  // `kChecking`. This function waits for that check to complete before adding
  // GPM passkeys to the request. For other request types, this runs
  // synchronously. Note that if the account state check takes longer than the
  // immediate mode timeout, enclave passkeys won't be offered.
  if (dialog_controller_->ui_presentation() ==
      UIPresentation::kModalImmediate) {
    if (gpm_browser_controller_ &&
        gpm_browser_controller_->account_ready_state() ==
            GpmBrowserAuthenticatorController::AccountReadyState::kLoading) {
      gpm_browser_controller_->RunWhenAccountReady(base::BindOnce(
          &ChromeAuthenticatorRequestDelegate::DoGetGpmPasskeys,
          weak_ptr_factory_.GetWeakPtr(), std::move(tai), std::move(callback)));
      return;
    }
    if (enclave_controller_ &&
        enclave_controller_->account_ready_state() ==
            GPMEnclaveController::AccountReadyState::kLoading) {
      enclave_controller_->RunWhenAccountReady(base::BindOnce(
          &ChromeAuthenticatorRequestDelegate::DoGetGpmPasskeys,
          weak_ptr_factory_.GetWeakPtr(), std::move(tai), std::move(callback)));
      return;
    }
  }

  DoGetGpmPasskeys(std::move(tai), std::move(callback));
}

void ChromeAuthenticatorRequestDelegate::DoGetGpmPasskeys(
    TransportAvailabilityInfo tai,
    base::OnceCallback<void(TransportAvailabilityInfo)> callback) {
  const std::vector<sync_pb::WebauthnCredentialSpecifics>* creds = nullptr;
  bool gpm_account_state_ready = false;
  if (gpm_browser_controller_ && gpm_browser_controller_->is_active()) {
    creds = &gpm_browser_controller_->creds();
    gpm_account_state_ready =
        gpm_browser_controller_->account_ready_state() ==
        GpmBrowserAuthenticatorController::AccountReadyState::kReady;
  } else if (enclave_controller_ && enclave_controller_->is_active()) {
    creds = &enclave_controller_->creds();
    gpm_account_state_ready = enclave_controller_->account_ready_state() ==
                              GPMEnclaveController::AccountReadyState::kReady;
  }
  if (!creds || creds->empty()) {
    std::move(callback).Run(std::move(tai));
    return;
  }
  if (dialog_controller_->ui_presentation() ==
      UIPresentation::kModalImmediate) {
    if (enclave_controller_) {
      // TODO(crbug.com/570170982): Record an immediate-mode readiness histogram
      // for `GpmBrowserAuthenticatorController`.
      base::UmaHistogramBoolean(
          "WebAuthentication.GetAssertion.Immediate.EnclaveReady",
          gpm_account_state_ready);
    }
    if (!gpm_account_state_ready) {
      std::move(callback).Run(std::move(tai));
      return;
    }
  }
  for (const sync_pb::WebauthnCredentialSpecifics& passkey : *creds) {
    const base::Time last_used_time = base::Time::FromDeltaSinceWindowsEpoch(
        base::Microseconds(passkey.last_used_time_windows_epoch_micros()));
    const base::Time creation_time =
        base::Time::FromMillisecondsSinceUnixEpoch(passkey.creation_time());
    tai.recognized_credentials.emplace_back(
        device::AuthenticatorType::kEnclave, passkey.rp_id(),
        std::vector<uint8_t>(passkey.credential_id().begin(),
                             passkey.credential_id().end()),
        device::PublicKeyCredentialUserEntity(
            std::vector<uint8_t>(passkey.user_id().begin(),
                                 passkey.user_id().end()),
            passkey.user_name(), passkey.user_display_name()),
        /*provider_name=*/std::nullopt,
        last_used_time > creation_time ? last_used_time : creation_time);
  }
  std::move(callback).Run(std::move(tai));
}

void ChromeAuthenticatorRequestDelegate::FilterRecognizedCredentials(
    TransportAvailabilityInfo* tai) {
  if (dialog_model()->relying_party_id == kGoogleRpId &&
      tai->has_empty_allow_list &&
      std::ranges::any_of(tai->recognized_credentials,
                          IsCredentialFromPlatformAuthenticator)) {
    // Regrettably, Chrome will create webauthn credentials for things other
    // than authentication (e.g. credit card autofill auth) under the rp id
    // "google.com". To differentiate those credentials from actual passkeys you
    // can use to sign in, Google adds a prefix to the user id.
    // This code filter passkeys that do not match that prefix.
    FilterGoogleAuthPasskeys(&tai->recognized_credentials);
    if (tai->has_platform_authenticator_credential ==
            device::FidoRequestHandlerBase::RecognizedCredential::
                kHasRecognizedCredential &&
        std::ranges::none_of(tai->recognized_credentials,
                             IsCredentialFromPlatformAuthenticator)) {
      tai->has_platform_authenticator_credential = device::
          FidoRequestHandlerBase::RecognizedCredential::kNoRecognizedCredential;
    }
  }

  if (!credential_filter_.empty()) {
    std::vector<device::DiscoverableCredentialMetadata> filtered_list;
    for (auto& platform_credential : tai->recognized_credentials) {
      for (auto& filter_credential : credential_filter_) {
        if (platform_credential.cred_id == filter_credential.id) {
          filtered_list.push_back(platform_credential);
          break;
        }
      }
    }
    tai->recognized_credentials = std::move(filtered_list);
  }

  const auto kImmediateTypes =
      std::unordered_set{device::AuthenticatorType::kEnclave,
                         device::AuthenticatorType::kICloudKeychain,
                         device::AuthenticatorType::kWinNative,
                         device::AuthenticatorType::kChromeOS,
                         device::AuthenticatorType::kTouchID};
  if (dialog_controller_->ui_presentation() ==
      UIPresentation::kModalImmediate) {
    std::erase_if(tai->recognized_credentials,
                  [&kImmediateTypes](const auto& passkey) {
                    return !kImmediateTypes.contains(passkey.source);
                  });
  }
}

#if BUILDFLAG(IS_MAC)
// static
std::optional<int> ChromeAuthenticatorRequestDelegate::DaysSinceDate(
    const std::string& formatted_date,
    const base::Time now) {
  std::vector<std::string> parts = base::SplitString(
      formatted_date, "-", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  if (parts.size() != 3) {
    return std::nullopt;
  }

  int year, month, day_of_month;
  if (!base::StringToInt(parts[0], &year) ||
      !base::StringToInt(parts[1], &month) ||
      !base::StringToInt(parts[2], &day_of_month)) {
    return std::nullopt;
  }

  const base::Time::Exploded exploded = {
      .year = year, .month = month, .day_of_month = day_of_month};

  base::Time t;
  if (!base::Time::FromUTCExploded(exploded, &t) || now < t) {
    return std::nullopt;
  }

  const base::TimeDelta difference = now - t;
  return difference.InDays();
}

// static
std::optional<bool> ChromeAuthenticatorRequestDelegate::GetICloudKeychainPref(
    const PrefService* prefs) {
  const PrefService::Preference* pref =
      prefs->FindPreference(prefs::kCreatePasskeysInICloudKeychain);
  if (pref->IsDefaultValue()) {
    return std::nullopt;
  }
  return pref->GetValue()->GetBool();
}

// static
bool ChromeAuthenticatorRequestDelegate::IsActiveProfileAuthenticatorUser(
    const PrefService* prefs) {
  const std::string& last_used = prefs->GetString(kWebAuthnTouchIdLastUsed);
  if (last_used.empty()) {
    return false;
  }
  const std::optional<int> days = DaysSinceDate(last_used, base::Time::Now());
  return days.has_value() && days.value() <= kMacOsRecentlyUsedMaxDays;
}

// static
bool ChromeAuthenticatorRequestDelegate::ShouldCreateInICloudKeychain(
    RequestSource request_source,
    bool is_active_profile_authenticator_user,
    bool is_icloud_keychain_configured,
    bool request_is_for_google_com,
    std::optional<bool> preference) {
  // Secure Payment Confirmation and credit-card autofill continue to use
  // the profile authenticator.
  if (request_source != RequestSource::kWebAuthentication) {
    return false;
  }
  if (preference.has_value()) {
    return *preference;
  }
  // Requests for google.com and users with iCloud Keychain configured have
  // defaulted to iCloud Keychain since M118.
  if (request_is_for_google_com || is_icloud_keychain_configured) {
    return true;
  }
  return base::FeatureList::IsEnabled(
      is_active_profile_authenticator_user
          ? device::kWebAuthnICloudKeychainForActiveWithoutDrive
          : device::kWebAuthnICloudKeychainForInactiveWithoutDrive);
}

void ChromeAuthenticatorRequestDelegate::ConfigureNSWindow(
    device::FidoDiscoveryFactory* discovery_factory) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(GetRenderFrameHost());
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (browser && browser->GetType() == BrowserWindowInterface::TYPE_APP) {
    // PWAs render the UI in an out-of-process window, thus there is no valid
    // NSWindow* available in the browser process.
    // TODO: crbug.com/364926914 - potentially do iCloud Keychain operations out
    // of process so that they can work in PWAs.
    return;
  }

  // Not all contexts in which this code runs have a BrowserWindow.
  // Notably the dialog containing a WebContents that is used for signing
  // into a new profile does not. Thus the NSWindow is fetched more directly.
  const views::Widget* widget = views::Widget::GetTopLevelWidgetForNativeView(
      web_contents->GetNativeView());
  if (widget) {
    const gfx::NativeWindow window = widget->GetNativeWindow();
    if (window) {
      discovery_factory->set_nswindow(window);
    }
  }
}
void ChromeAuthenticatorRequestDelegate::ConfigureICloudKeychain(
    RequestSource request_source,
    const std::string& rp_id) {
  const PrefService* prefs = profile()->GetPrefs();
  const bool is_icloud_keychain_configured =
      IsICloudKeychainConfiguredForPasskeys();
  const bool is_active_profile_authenticator_user =
      IsActiveProfileAuthenticatorUser(prefs);
  dialog_controller_->set_allow_icloud_keychain(
      request_source == RequestSource::kWebAuthentication);
  dialog_controller_->set_is_icloud_keychain_configured(
      is_icloud_keychain_configured);
  dialog_controller_->set_should_create_in_icloud_keychain(
      ShouldCreateInICloudKeychain(
          request_source, is_active_profile_authenticator_user,
          is_icloud_keychain_configured, rp_id == "google.com",
          GetICloudKeychainPref(prefs)));
}

#endif

void ChromeAuthenticatorRequestDelegate::OnPasswordSelected(
    password_manager::CredentialInfo info) {
  if (password_fetcher_) {
    password_fetcher_->UpdateDateLastUsed(
        info.id.value_or(std::u16string()),
        password_manager::PasswordString(
            info.password.value_or(std::u16string())));
    password_fetcher_.reset();
  }
  if (password_selected_callback_) {
    password_selected_callback_.Run(info);
  }
}

void ChromeAuthenticatorRequestDelegate::OnPasswordCredentialsReceived(
    PasswordCredentials credentials) {
  barrier_->SetPasswordCredentials(std::move(credentials));
}

void ChromeAuthenticatorRequestDelegate::UpdateModelForTransportAvailability(
    const TransportAvailabilityInfo& tai) {
  dialog_model_->request_type = tai.request_type;
  dialog_model_->resident_key_requirement = tai.resident_key_requirement;
  dialog_model_->attestation_conveyance_preference =
      tai.attestation_conveyance_preference;
  dialog_model_->ble_adapter_is_powered =
      tai.ble_status == device::FidoRequestHandlerBase::BleStatus::kOn;
  dialog_model_->show_security_key_on_qr_sheet = tai.available_transports.Has(
      device::FidoTransportProtocol::kUsbHumanInterfaceDevice);
  dialog_model_->is_off_the_record = GetBrowserContext()->IsOffTheRecord();
  dialog_model_->platform_has_biometrics = tai.platform_has_biometrics;
}

void ChromeAuthenticatorRequestDelegate::SetHybridPasskeyStageFromCableEvent(
    device::cablev2::Event event) {
  switch (event) {
    case device::cablev2::Event::kBLEAdvertReceived:
      hybrid_passkey_stage_ = HybridPasskeySessionStage::kBLEAdvertReceived;
      break;
    case device::cablev2::Event::kPhoneConnected:
      hybrid_passkey_stage_ = HybridPasskeySessionStage::kPhoneConnected;
      break;
    case device::cablev2::Event::kReady:
      hybrid_passkey_stage_ = HybridPasskeySessionStage::kPhoneReady;
      break;
  }
  // Tracked separately because recording an outcome resets
  // `hybrid_passkey_stage_`.
  hybrid_passkey_scanned_ = true;
}

void ChromeAuthenticatorRequestDelegate::MaybeRecordHybridPasskeyOutcome(
    HybridPasskeyTerminationReason termination_reason) {
  if (!hybrid_passkey_stage_.has_value()) {
    return;
  }
  const bool is_user_cancel =
      termination_reason == HybridPasskeyTerminationReason::kUserCancelled;
  HybridPasskeyOutcome outcome;
  switch (*hybrid_passkey_stage_) {
    case HybridPasskeySessionStage::kPhoneReady:
      outcome = is_user_cancel
                    ? HybridPasskeyOutcome::kCancelledWhileWaitingForPhone
                    : HybridPasskeyOutcome::kFailedWhileWaitingForPhone;
      break;
    case HybridPasskeySessionStage::kPhoneConnected:
      outcome = is_user_cancel
                    ? HybridPasskeyOutcome::kCancelledAfterPhoneConnected
                    : HybridPasskeyOutcome::kFailedAfterPhoneConnected;
      break;
    case HybridPasskeySessionStage::kBLEAdvertReceived:
      outcome = is_user_cancel
                    ? HybridPasskeyOutcome::kCancelledAfterBleAdvertReceived
                    : HybridPasskeyOutcome::kFailedAfterBleAdvertReceived;
      break;
  }
  MaybeRecordHybridPasskeyOutcome(outcome);
}

void ChromeAuthenticatorRequestDelegate::MaybeRecordHybridPasskeyOutcome(
    InterestingFailureReason reason) {
  if (!hybrid_passkey_stage_.has_value()) {
    return;
  }
  switch (reason) {
    case InterestingFailureReason::kKeyNotRegistered:
    case InterestingFailureReason::kNoPasskeys:
    case InterestingFailureReason::kUserConsentDenied:
      MaybeRecordHybridPasskeyOutcome(
          HybridPasskeyOutcome::kCancelledOrNoPasskeysOnPhone);
      return;
    case InterestingFailureReason::kHybridTransportError:
      MaybeRecordHybridPasskeyOutcome(
          HybridPasskeyOutcome::kHybridTransportError);
      return;
    case InterestingFailureReason::kTimeout:
      MaybeRecordHybridPasskeyOutcome(HybridPasskeyOutcome::kFailedTimeout);
      return;
    default:
      break;
  }
  MaybeRecordHybridPasskeyOutcome(
      HybridPasskeyTerminationReason::kOtherFailure);
}

void ChromeAuthenticatorRequestDelegate::MaybeRecordHybridPasskeyOutcome(
    HybridPasskeyOutcome outcome) {
  if (!hybrid_passkey_stage_.has_value()) {
    return;
  }
  hybrid_passkey_stage_.reset();
  if (request_source_ == RequestSource::kWebAuthentication) {
    base::UmaHistogramEnumeration(kHybridOutcomeHistogram, outcome);
  }
  if (is_chrome_signin_request_) {
    base::UmaHistogramEnumeration(kSigninHybridPasskeyOutcomeHistogram,
                                  outcome);
  }
}

void ChromeAuthenticatorRequestDelegate::
    OnHybridPasskeyQrCodeShownInAutofill() {
  hybrid_passkey_qr_shown_ = true;
}

void ChromeAuthenticatorRequestDelegate::MaybeRecordHybridPasskeyEngagement() {
  // Consume the state so that the sample cannot be emitted twice for the same
  // attempt, e.g. by `OnStartOver()` and then by the destructor, and so that a
  // scan never carries over into the next attempt.
  const bool inline_qr_shown = std::exchange(hybrid_passkey_qr_shown_, false);
  const bool modal_qr_shown =
      std::exchange(hybrid_passkey_modal_qr_shown_, false);
  const bool scanned = std::exchange(hybrid_passkey_scanned_, false);
  const HybridPasskeyEngagement engagement =
      scanned ? HybridPasskeyEngagement::kScanDetected
              : HybridPasskeyEngagement::kNoScanDetected;
  if (inline_qr_shown && is_chrome_signin_request_) {
    base::UmaHistogramEnumeration(kSigninHybridPasskeyEngagementHistogram,
                                  engagement);
  }
  if (modal_qr_shown && request_source_ == RequestSource::kWebAuthentication) {
    base::UmaHistogramEnumeration(kHybridQrEngagementHistogram, engagement);
  }
}
