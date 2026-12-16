// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/mac/icloud_keychain.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <atomic>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_blocking_call.h"
#include "components/cbor/diagnostic_writer.h"
#include "components/cbor/reader.h"
#include "components/cbor/values.h"
#include "components/device_event_log/device_event_log.h"
#include "device/fido/attestation_object.h"
#include "device/fido/attestation_statement.h"
#include "device/fido/authenticator_data.h"
#include "device/fido/authenticator_supported_options.h"
#include "device/fido/ctap_get_assertion_request.h"
#include "device/fido/ctap_make_credential_request.h"
#include "device/fido/discoverable_credential_metadata.h"
#include "device/fido/fido_authenticator.h"
#include "device/fido/fido_discovery_base.h"
#include "device/fido/large_blob.h"
#include "device/fido/mac/icloud_keychain_sys.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "device/fido/public/fido_types.h"

using base::apple::NSDataToSpan;

namespace device::fido::icloud_keychain {

namespace {

std::vector<uint8_t> ToVector(NSData* data) {
  auto span = NSDataToSpan(data);
  return {span.begin(), span.end()};
}

void AppendNonEmptyNSString(NSString* str, std::vector<std::string>& names) {
  if (str && str.length > 0) {
    names.push_back(base::SysNSStringToUTF8(str));
  }
}

void AppendBundleDisplayNamesFromDictionary(NSDictionary* dict,
                                            std::vector<std::string>& names) {
  if (!dict) {
    return;
  }
  AppendNonEmptyNSString(
      base::apple::ObjCCast<NSString>(dict[@"CFBundleDisplayName"]), names);
  AppendNonEmptyNSString(base::apple::ObjCCast<NSString>(dict[@"CFBundleName"]),
                         names);
}

// Loads all localized display names for a macOS `.app` bundle on disk.
std::vector<std::string> CollectLocalizedAppNamesFromBundle(
    const base::FilePath& app_bundle_path) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  std::vector<std::string> names;
  NSString* bundle_path_ns = base::apple::FilePathToNSString(app_bundle_path);
  if (!bundle_path_ns ||
      ![NSFileManager.defaultManager fileExistsAtPath:bundle_path_ns]) {
    return names;
  }

  // 1. Active user/system locale display name via LaunchServices/Finder.
  AppendNonEmptyNSString(
      [NSFileManager.defaultManager displayNameAtPath:bundle_path_ns], names);

  // 2. Unlocalized and preferred-localization Info.plist keys via NSBundle.
  NSBundle* bundle = [NSBundle bundleWithPath:bundle_path_ns];
  if (bundle) {
    AppendBundleDisplayNamesFromDictionary(bundle.infoDictionary, names);
    AppendBundleDisplayNamesFromDictionary(bundle.localizedInfoDictionary,
                                           names);
  }

  // 3. Best-effort read of all OS localizations packaged in
  // `Contents/Resources/InfoPlist.loctable` (a binary plist dictionary mapping
  // locale codes such as "en", "es", "de", "ja" to dictionaries containing
  // `CFBundleDisplayName` / `CFBundleName`). This covers cases where Chrome's
  // process locale and the AuthenticationServices XPC daemon's effective locale
  // differ.
  //
  // Note: `InfoPlist.loctable` is an undocumented macOS bundle detail rather
  // than a guaranteed API contract. If Apple changes or removes this file in a
  // future macOS release, reading or casting safely fails and is ignored; in
  // the worst case (if steps 1 and 2 above also fail to match), Apple Passwords
  // credentials will fall back to the generic passkey icon instead of showing
  // `kApplePasswordsColorCustomIcon`.
  NSURL* loctable_url = base::apple::FilePathToNSURL(
      app_bundle_path.Append("Contents/Resources/InfoPlist.loctable"));
  NSDictionary* loctable =
      loctable_url
          ? [NSDictionary dictionaryWithContentsOfURL:loctable_url error:nil]
          : nil;
  for (id key in loctable) {
    AppendBundleDisplayNamesFromDictionary(
        base::apple::ObjCCast<NSDictionary>(loctable[key]), names);
  }

  return names;
}

std::optional<base::flat_set<std::string>>& GetApplePasswordsNamesOverride() {
  static base::NoDestructor<std::optional<base::flat_set<std::string>>>
      override_names;
  return *override_names;
}

void ApplyApplePasswordsProviderNames(
    const base::flat_set<std::string>& apple_passwords_names,
    std::vector<DiscoverableCredentialMetadata>& credentials) {
  for (DiscoverableCredentialMetadata& cred : credentials) {
    if (cred.provider_name) {
      cred.is_apple_passwords =
          apple_passwords_names.contains(*cred.provider_name);
    }
  }
}

// Cached set of localized display names for
// `/System/Applications/Passwords.app`. Populated once per process on a
// `base::ThreadPool` worker with release semantics and read lock-free with
// acquire semantics once non-null.
constinit std::atomic<const base::flat_set<std::string>*>
    g_apple_passwords_names{nullptr};

constexpr base::TaskTraits kApplePasswordsLoaderTaskTraits = {
    base::TaskPriority::USER_VISIBLE, base::MayBlock(),
    base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};

void EnsureApplePasswordsNamesLoadedBlocking() {
  if (g_apple_passwords_names.load(std::memory_order_acquire)) {
    return;
  }
  static const base::NoDestructor<base::flat_set<std::string>>
      kApplePasswordsNames([] {
        return base::flat_set<std::string>(CollectLocalizedAppNamesFromBundle(
            base::FilePath("/System/Applications/Passwords.app")));
      }());
  g_apple_passwords_names.store(kApplePasswordsNames.get(),
                                std::memory_order_release);
}

void FinishGetPlatformCredentials(
    FidoAuthenticator::GetPlatformCredentialInfoForRequestCallback callback,
    std::vector<DiscoverableCredentialMetadata> credentials) {
  const auto has_credentials =
      credentials.empty() ? FidoRequestHandlerBase::RecognizedCredential::
                                kNoRecognizedCredential
                          : FidoRequestHandlerBase::RecognizedCredential::
                                kHasRecognizedCredential;
  std::move(callback).Run(std::move(credentials), has_credentials);
}

void FinishWithCachedApplePasswordsNames(
    FidoAuthenticator::GetPlatformCredentialInfoForRequestCallback callback,
    std::vector<DiscoverableCredentialMetadata> credentials) {
  const auto* cached_names =
      g_apple_passwords_names.load(std::memory_order_acquire);
  CHECK(cached_names);
  ApplyApplePasswordsProviderNames(*cached_names, credentials);
  FinishGetPlatformCredentials(std::move(callback), std::move(credentials));
}

void PopulateIsApplePasswordsAndReply(
    FidoAuthenticator::GetPlatformCredentialInfoForRequestCallback callback,
    std::vector<DiscoverableCredentialMetadata> credentials) {
  // The Apple Passwords app and its 3-key icon were introduced in macOS 15; on
  // macOS 14 the built-in provider is "iCloud Keychain".
  if (@available(macOS 15.0, *)) {
    const bool has_named_provider = std::ranges::any_of(
        credentials, [](const DiscoverableCredentialMetadata& cred) {
          return cred.provider_name.has_value();
        });
    if (has_named_provider) {
      if (const auto& override_names = GetApplePasswordsNamesOverride();
          override_names.has_value()) {
        ApplyApplePasswordsProviderNames(*override_names, credentials);
        FinishGetPlatformCredentials(std::move(callback),
                                     std::move(credentials));
        return;
      }
      if (const auto* cached_names =
              g_apple_passwords_names.load(std::memory_order_acquire)) {
        ApplyApplePasswordsProviderNames(*cached_names, credentials);
        FinishGetPlatformCredentials(std::move(callback),
                                     std::move(credentials));
        return;
      }
      // Cold-start fallback if the XPC query completed before the parallel
      // warm-up task finished.
      base::ThreadPool::PostTaskAndReply(
          FROM_HERE, kApplePasswordsLoaderTaskTraits,
          base::BindOnce(&EnsureApplePasswordsNamesLoadedBlocking),
          base::BindOnce(&FinishWithCachedApplePasswordsNames,
                         std::move(callback), std::move(credentials)));
      return;
    }
  }
  FinishGetPlatformCredentials(std::move(callback), std::move(credentials));
}

bool SupportsLargeBlob() {
  if (@available(macOS 14.0, *)) {
    return true;
  }
  return false;
}

API_AVAILABLE(macos(13.3))
SystemInterface::LargeBlobAssertionInputs GetLargeBlobAssertionInputs(
    const CtapGetAssertionOptions& options) {
  SystemInterface::LargeBlobAssertionInputs large_blob_inputs;
  large_blob_inputs.read = options.large_blob_read;
  large_blob_inputs.write = options.large_blob_write;
  return large_blob_inputs;
}

AuthenticatorSupportedOptions AuthenticatorOptions() {
  AuthenticatorSupportedOptions options;
  options.is_platform_device =
      AuthenticatorSupportedOptions::PlatformDevice::kYes;
  options.supports_resident_key = true;
  options.user_verification_availability = AuthenticatorSupportedOptions::
      UserVerificationAvailability::kSupportedAndConfigured;
  options.supports_user_presence = true;
  if (@available(macOS 15.0, *)) {
    options.supports_prf = true;
  }
  if (SupportsLargeBlob()) {
    options.large_blob_type = LargeBlobSupportType::kBespoke;
  }
  return options;
}

// This enum is used in a histogram. Never change assigned values and only add
// new entries at the end.
enum class PasskeyPermissionMetric {
  kRequestedDuringCreate = 0,
  kApprovedDuringCreate = 1,
  kDeniedDuringCreate = 2,

  kRequestedDuringGet = 3,
  kApprovedDuringGet = 4,
  kDeniedDuringGet = 5,

  kMaxValue = 5,
};

template <typename T>
API_AVAILABLE(macos(15.0))
std::optional<std::vector<uint8_t>> PrfOutputToBytes(T* output) {
  if (!output.first) {
    return std::nullopt;
  }

  base::span<const uint8_t> first = NSDataToSpan(output.first);
  CHECK_EQ(first.size(), 32u);
  std::vector<uint8_t> result(first.begin(), first.end());

  if (output.second) {
    base::span<const uint8_t> second = NSDataToSpan(output.second);
    CHECK_EQ(second.size(), 32u);
    result.insert(result.end(), second.begin(), second.end());
  }

  return result;
}

API_AVAILABLE(macos(14.0))
static bool LargeBlobSupportedFromRegistration(
    ASAuthorizationPlatformPublicKeyCredentialRegistration* reg) {
  // LargeBlob will be non-nil only if the Relying Party asks for the extension.
  if (!reg.largeBlob) {
    return false;
  }
  return reg.largeBlob.isSupported;
}

constexpr char kMetricName[] = "WebAuthentication.MacOS.PasskeyPermission";

class API_AVAILABLE(macos(13.3)) Authenticator : public FidoAuthenticator {
 public:
  explicit Authenticator(NSWindow* window) : window_(window) {}
  Authenticator(const Authenticator&) = delete;
  Authenticator& operator=(const Authenticator&) = delete;

  // FidoAuthenticator:
  void InitializeAuthenticator(base::OnceClosure callback) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback));
  }

  void MakeCredential(CtapMakeCredentialRequest request,
                      MakeCredentialOptions options,
                      MakeCredentialCallback callback) override {
    scoped_refptr<SystemInterface> sys_interface = GetSystemInterface();
    if (!SupportsLargeBlob()) {
      options.large_blob_support = LargeBlobSupport::kNotRequested;
    }
    const bool large_blob_requested =
        options.large_blob_support != LargeBlobSupport::kNotRequested;
    auto continuation = base::BindOnce(
        &Authenticator::OnMakeCredentialComplete, weak_factory_.GetWeakPtr(),
        std::move(callback), large_blob_requested);

    // Authentication is not required for this operation, but it's a moment
    // when we can reasonably ask for it. If the user authorizes Chromium then
    // `platformCredentialsForRelyingParty` will start working.
    switch (sys_interface->GetAuthState()) {
      case SystemInterface::kAuthNotAuthorized:
        FIDO_LOG(DEBUG) << "iCKC: requesting permission";
        base::UmaHistogramEnumeration(
            kMetricName, PasskeyPermissionMetric::kRequestedDuringCreate);
        sys_interface->AuthorizeAndContinue(
            base::BindOnce(&Authenticator::MakeCredentialAfterPermissionRequest,
                           weak_factory_.GetWeakPtr(), std::move(request),
                           std::move(options), std::move(continuation)));
        break;
      case SystemInterface::kAuthDenied:
        // The operation continues even if the user denied access. See above.
        FIDO_LOG(DEBUG) << "iCKC: passkeys permission is denied";
        [[fallthrough]];
      case SystemInterface::kAuthAuthorized:
        sys_interface->MakeCredential(window_, std::move(request),
                                      std::move(options),
                                      std::move(continuation));
        break;
    }
  }

  void MakeCredentialAfterPermissionRequest(
      CtapMakeCredentialRequest request,
      MakeCredentialOptions options,
      base::OnceCallback<void(ASAuthorization* authorization, NSError* error)>
          continuation) {
    scoped_refptr<SystemInterface> sys_interface = GetSystemInterface();
    if (sys_interface->GetAuthState() != SystemInterface::kAuthAuthorized) {
      base::UmaHistogramEnumeration(
          kMetricName, PasskeyPermissionMetric::kDeniedDuringCreate);
    } else {
      base::UmaHistogramEnumeration(
          kMetricName, PasskeyPermissionMetric::kApprovedDuringCreate);
    }

    sys_interface->MakeCredential(window_, std::move(request),
                                  std::move(options), std::move(continuation));
  }

  void GetAssertion(CtapGetAssertionRequest request,
                    CtapGetAssertionOptions options,
                    GetAssertionCallback callback) override {
    scoped_refptr<SystemInterface> sys_interface = GetSystemInterface();

    // Authentication is not required for this operation, but it's a moment
    // when we can reasonably ask for it. If the user authorizes Chromium then
    // `platformCredentialsForRelyingParty` will start working.
    switch (sys_interface->GetAuthState()) {
      case SystemInterface::kAuthNotAuthorized:
        FIDO_LOG(DEBUG) << "iCKC: requesting permission";
        base::UmaHistogramEnumeration(
            kMetricName, PasskeyPermissionMetric::kRequestedDuringGet);
        sys_interface->AuthorizeAndContinue(
            base::BindOnce(&Authenticator::GetAssertionAfterPermissionRequest,
                           weak_factory_.GetWeakPtr(), std::move(request),
                           std::move(options), std::move(callback)));
        break;
      case SystemInterface::kAuthDenied:
        // The operation continues even if the user denied access. See above.
        FIDO_LOG(DEBUG) << "iCKC: passkeys permission is denied";
        [[fallthrough]];
      case SystemInterface::kAuthAuthorized:
        auto continuation = base::BindOnce(
            &Authenticator::OnGetAssertionComplete, weak_factory_.GetWeakPtr(),
            options.large_blob_read, options.large_blob_write.has_value(),
            std::move(callback));
        sys_interface->GetAssertion(window_, std::move(request),
                                    GetLargeBlobAssertionInputs(options),
                                    std::move(continuation));
        break;
    }
  }

  void GetAssertionAfterPermissionRequest(CtapGetAssertionRequest request,
                                          CtapGetAssertionOptions options,
                                          GetAssertionCallback callback) {
    scoped_refptr<SystemInterface> sys_interface = GetSystemInterface();
    if (sys_interface->GetAuthState() != SystemInterface::kAuthAuthorized) {
      base::UmaHistogramEnumeration("WebAuthentication.MacOS.PasskeyPermission",
                                    PasskeyPermissionMetric::kDeniedDuringGet);
    } else {
      base::UmaHistogramEnumeration(
          "WebAuthentication.MacOS.PasskeyPermission",
          PasskeyPermissionMetric::kApprovedDuringGet);
    }

    auto continuation = base::BindOnce(
        &Authenticator::OnGetAssertionComplete, weak_factory_.GetWeakPtr(),
        options.large_blob_read, options.large_blob_write.has_value(),
        std::move(callback));
    sys_interface->GetAssertion(window_, std::move(request),
                                GetLargeBlobAssertionInputs(options),
                                std::move(continuation));
  }

  void GetPlatformCredentialInfoForRequest(
      const CtapGetAssertionRequest& request,
      const CtapGetAssertionOptions& options,
      GetPlatformCredentialInfoForRequestCallback callback) override {
    scoped_refptr<SystemInterface> sys_interface = GetSystemInterface();
    switch (sys_interface->GetAuthState()) {
      case SystemInterface::kAuthNotAuthorized:
      case SystemInterface::kAuthDenied:
        FIDO_LOG(DEBUG)
            << "iCKC: cannot query credentials because of lack of permission";
        std::move(callback).Run(
            {}, FidoRequestHandlerBase::RecognizedCredential::kUnknown);
        return;
      case SystemInterface::kAuthAuthorized:
        break;
    }

    if (@available(macOS 15.0, *)) {
      if (!GetApplePasswordsNamesOverride().has_value() &&
          !g_apple_passwords_names.load(std::memory_order_acquire)) {
        // Start loading localized `Passwords.app` names in parallel with the
        // `AuthenticationServices` XPC credential query below.
        base::ThreadPool::PostTask(
            FROM_HERE, kApplePasswordsLoaderTaskTraits,
            base::BindOnce(&EnsureApplePasswordsNamesLoadedBlocking));
      }
    }

    scoped_refptr<base::SequencedTaskRunner> origin_task_runner =
        base::SequencedTaskRunner::GetCurrentDefault();
    __block auto internal_callback = std::move(callback);
    const std::vector<PublicKeyCredentialDescriptor> allow_list =
        request.allow_list;
    const std::string rp_id = request.rp_id;
    auto handler = ^(
        NSArray<ASAuthorizationWebBrowserPlatformPublicKeyCredential*>*
            credentials) {
      std::vector<DiscoverableCredentialMetadata> ret;
      for (NSUInteger i = 0; i < credentials.count; i++) {
        const auto& cred = credentials[i];
        std::vector<uint8_t> cred_id = ToVector(cred.credentialID);
        if (!allow_list.empty() &&
            std::ranges::none_of(
                allow_list,
                [&cred_id](const PublicKeyCredentialDescriptor& allow_list_cred)
                    -> bool { return allow_list_cred.id == cred_id; })) {
          continue;
        }
        std::optional<std::string> provider_name;
        if (@available(macOS 14.0, *)) {
          // `providerName` is documented available in 13.3+, but appears broken
          // in 13.* (see https://crbug.com/407900955)
          if (cred.providerName) {
            provider_name = base::SysNSStringToUTF8(cred.providerName);
          }
        }
        ret.emplace_back(AuthenticatorType::kICloudKeychain, rp_id,
                         std::move(cred_id),
                         PublicKeyCredentialUserEntity(
                             ToVector(cred.userHandle), cred.name.UTF8String,
                             /* iCloud Keychain does not store
                                a displayName for passkeys */
                             std::nullopt),
                         std::move(provider_name));
      }
      origin_task_runner->PostTask(
          FROM_HERE,
          base::BindOnce(&PopulateIsApplePasswordsAndReply,
                         std::move(internal_callback), std::move(ret)));
    };
    sys_interface->GetPlatformCredentials(rp_id, handler);
  }

  void Cancel() override {
    cancelled_ = true;
    GetSystemInterface()->Cancel();
    // If a request was outstanding, `OnMakeCredentialComplete` or
    // `OnGetAssertionComplete` will be called with a generic error.
  }

  AuthenticatorType GetType() const override {
    return AuthenticatorType::kICloudKeychain;
  }

  std::string GetId() const override { return "iCloudKeychain"; }

  const AuthenticatorSupportedOptions& Options() const override {
    static const base::NoDestructor<AuthenticatorSupportedOptions> options(
        AuthenticatorOptions());
    return *options;
  }

  std::optional<FidoTransportProtocol> AuthenticatorTransport() const override {
    return FidoTransportProtocol::kInternal;
  }

  void GetTouch(base::OnceClosure callback) override { NOTREACHED(); }

  base::WeakPtr<FidoAuthenticator> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

 private:
  void OnMakeCredentialComplete(MakeCredentialCallback callback,
                                bool large_blob_requested,
                                ASAuthorization* authorization,
                                NSError* error) {
    if (cancelled_) {
      cancelled_ = false;
      std::move(callback).Run(
          MakeCredentialStatus::kAuthenticatorResponseInvalid, {});
      return;
    }

    if (error) {
      const std::string domain = base::SysNSStringToUTF8(error.domain);
      FIDO_LOG(ERROR) << "iCKC: makeCredential failed, domain: " << domain
                      << " code: " << error.code
                      << " msg: " << error.localizedDescription.UTF8String;
      bool is_excluded_credential =
          domain == "WKErrorDomain" && error.code == 8;
      if (@available(macOS 15.0, *)) {
        // As of macOS 15, this error is expressed via
        // ASAuthorizationErrorMatchedExcludedCredential.
        is_excluded_credential |=
            [error.domain isEqualToString:ASAuthorizationErrorDomain] &&
            error.code == ASAuthorizationErrorMatchedExcludedCredential;
      }
      if (is_excluded_credential) {
        std::move(callback).Run(
            MakeCredentialStatus::kUserConsentButCredentialExcluded,
            std::nullopt);
      } else {
        // All other errors are currently mapped to `kUserConsentDenied`
        // because it's not obvious that we want to differentiate them:
        // https://developer.apple.com/documentation/authenticationservices/asauthorizationerror?language=objc
        //
        std::move(callback).Run(MakeCredentialStatus::kUserConsentDenied,
                                std::nullopt);
      }
      return;
    }

    FIDO_LOG(DEBUG) << "iCKC: makeCredential completed";
    CHECK([authorization.credential
        conformsToProtocol:
            @protocol(ASAuthorizationPublicKeyCredentialRegistration)]);
    id<ASAuthorizationPublicKeyCredentialRegistration> result =
        (id<ASAuthorizationPublicKeyCredentialRegistration>)
            authorization.credential;

    std::optional<cbor::Value> attestation_object_value =
        cbor::Reader::Read(NSDataToSpan(result.rawAttestationObject));
    if (!attestation_object_value || !attestation_object_value->is_map()) {
      FIDO_LOG(ERROR) << "iCKC: failed to parse attestation CBOR";
      std::move(callback).Run(
          MakeCredentialStatus::kAuthenticatorResponseInvalid, std::nullopt);
      return;
    }

    std::optional<AttestationObject> attestation_object =
        AttestationObject::Parse(*attestation_object_value);
    if (!attestation_object) {
      FIDO_LOG(ERROR) << "iCKC: failed to parse attestation object";
      std::move(callback).Run(
          MakeCredentialStatus::kAuthenticatorResponseInvalid, std::nullopt);
      return;
    }

    AuthenticatorMakeCredentialResponse response(
        FidoTransportProtocol::kInternal, std::move(*attestation_object));

    std::vector<uint8_t> credential_id_from_auth_data =
        response.attestation_object.authenticator_data().GetCredentialId();
    base::span<const uint8_t> credential_id = NSDataToSpan(result.credentialID);
    if (!std::ranges::equal(credential_id_from_auth_data, credential_id)) {
      FIDO_LOG(ERROR) << "iCKC: credential ID mismatch: "
                      << base::HexEncode(credential_id_from_auth_data) << " vs "
                      << base::HexEncode(credential_id);
      std::move(callback).Run(
          MakeCredentialStatus::kAuthenticatorResponseInvalid, std::nullopt);
      return;
    }

    response.is_resident_key = true;
    response.transports = {FidoTransportProtocol::kHybrid,
                           FidoTransportProtocol::kInternal};
    response.transport_used = FidoTransportProtocol::kInternal;
    if (@available(macOS 15.0, *)) {
      if ([result isKindOfClass:
                      [ASAuthorizationPlatformPublicKeyCredentialRegistration
                          class]]) {
        ASAuthorizationPlatformPublicKeyCredentialRegistration*
            platform_result =
                (ASAuthorizationPlatformPublicKeyCredentialRegistration*)result;
        if (platform_result.prf != nil) {
          response.prf_enabled = platform_result.prf.isSupported;
          response.prf_results = PrfOutputToBytes(platform_result.prf);
        }
      }
    }
    if (@available(macOS 14.0, *)) {
      if ([result isKindOfClass:
                      [ASAuthorizationPlatformPublicKeyCredentialRegistration
                          class]]) {
        ASAuthorizationPlatformPublicKeyCredentialRegistration*
            platform_result =
                (ASAuthorizationPlatformPublicKeyCredentialRegistration*)result;
        response.large_blob_type =
            LargeBlobSupportedFromRegistration(platform_result)
                ? std::optional(LargeBlobSupportType::kBespoke)
                : std::nullopt;
      }
    }
    if (large_blob_requested) {
      base::UmaHistogramBoolean(
          "WebAuthentication.MacOS.MakeCredentialLargeBlobResult",
          response.large_blob_type.has_value());
    }
    std::move(callback).Run(MakeCredentialStatus::kSuccess,
                            std::move(response));
  }

  void OnGetAssertionComplete(bool large_blob_read_requested,
                              bool large_blob_write_requested,
                              GetAssertionCallback callback,
                              ASAuthorization* authorization,
                              NSError* error) {
    if (cancelled_) {
      cancelled_ = false;
      std::move(callback).Run(GetAssertionStatus::kAuthenticatorResponseInvalid,
                              {});
      return;
    }

    if (error) {
      const std::string_view description =
          error.localizedDescription.UTF8String;
      FIDO_LOG(ERROR) << "iCKC: getAssertion failed, domain: "
                      << base::SysNSStringToUTF8(error.domain)
                      << " code: " << error.code << " msg: " << description;
      // The underlying code sets `shouldShowHybridTransport` to false, which
      // will cause this error to be returned if there are no credentials. We
      // have asked Apple that, if they change this error string, they should
      // please have macOS show its own error dialog.
      GetAssertionStatus response;
      if (error.code == 1001 &&
          description.contains("No credentials available for login")) {
        response = GetAssertionStatus::kICloudKeychainNoCredentials;
      } else {
        // All other errors are currently mapped to
        // `kUserConsentDenied` because it's not obvious that we
        // want to differentiate them:
        // https://developer.apple.com/documentation/authenticationservices/asauthorizationerror?language=objc
        response = GetAssertionStatus::kUserConsentDenied;
      }
      std::move(callback).Run(response, {});
      return;
    }

    FIDO_LOG(DEBUG) << "iCKC: getAssertion completed";
    CHECK([authorization.credential
        conformsToProtocol:@protocol(
                               ASAuthorizationPublicKeyCredentialAssertion)]);
    id<ASAuthorizationPublicKeyCredentialAssertion> result =
        (id<ASAuthorizationPublicKeyCredentialAssertion>)
            authorization.credential;

    std::optional<AuthenticatorData> authenticator_data =
        AuthenticatorData::DecodeAuthenticatorData(
            NSDataToSpan(result.rawAuthenticatorData));
    if (!authenticator_data) {
      FIDO_LOG(ERROR) << "iCKC: invalid authData";
      std::move(callback).Run(GetAssertionStatus::kAuthenticatorResponseInvalid,
                              {});
      return;
    }

    // The hybrid flow can be offered in the macOS UI, so this may be
    // incorrect, but we've no way of knowing. It's not clear that we can
    // do much about this with the macOS API at the time of writing, short of
    // replacing the system UI completely.
    constexpr auto transport_used = FidoTransportProtocol::kInternal;

    AuthenticatorGetAssertionResponse response(
        std::move(*authenticator_data),
        base::ToVector(NSDataToSpan(result.signature)), transport_used);
    response.user_entity = PublicKeyCredentialUserEntity(
        base::ToVector(NSDataToSpan(result.userID)));
    response.credential = PublicKeyCredentialDescriptor(
        CredentialType::kPublicKey,
        base::ToVector(NSDataToSpan(result.credentialID)));
    response.user_selected = true;
    if (@available(macOS 15.0, *)) {
      if ([result
              isKindOfClass:[ASAuthorizationPlatformPublicKeyCredentialAssertion
                                class]]) {
        ASAuthorizationPlatformPublicKeyCredentialAssertion* platform_result =
            (ASAuthorizationPlatformPublicKeyCredentialAssertion*)result;
        if (platform_result.prf != nil) {
          response.hmac_secret = PrfOutputToBytes(platform_result.prf);
        }
      }
    }
    if (@available(macOS 14.0, *)) {
      if ([result
              isKindOfClass:[ASAuthorizationPlatformPublicKeyCredentialAssertion
                                class]]) {
        ASAuthorizationPlatformPublicKeyCredentialAssertion* platform_result =
            (ASAuthorizationPlatformPublicKeyCredentialAssertion*)result;
        if (platform_result.largeBlob != nil) {
          auto* large_blob_out = platform_result.largeBlob;
          if (large_blob_out.readData != nil) {
            response.large_blob =
                base::ToVector(NSDataToSpan(large_blob_out.readData));
          }
          response.large_blob_written = large_blob_out.didWrite;
        }
      }
    }
    if (large_blob_read_requested) {
      base::UmaHistogramBoolean(
          "WebAuthentication.MacOS.GetAssertion.LargeBlobSucceeded.Read",
          response.large_blob.has_value());
    } else if (large_blob_write_requested) {
      base::UmaHistogramBoolean(
          "WebAuthentication.MacOS.GetAssertion.LargeBlobSucceeded.Write",
          response.large_blob_written);
    }
    std::vector<AuthenticatorGetAssertionResponse> responses;
    responses.emplace_back(std::move(response));
    std::move(callback).Run(GetAssertionStatus::kSuccess, std::move(responses));
  }

  NSWindow* __strong window_;
  bool cancelled_ = false;
  base::WeakPtrFactory<Authenticator> weak_factory_{this};
};

class API_AVAILABLE(macos(13.3)) Discovery : public FidoDiscoveryBase {
 public:
  explicit Discovery(NSWindow* window)
      : FidoDiscoveryBase(FidoTransportProtocol::kInternal), window_(window) {}

  // FidoDiscoveryBase:
  void Start() override {
    if (!observer()) {
      return;
    }

    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Discovery::AddAuthenticator,
                                  weak_factory_.GetWeakPtr()));
  }

 private:
  void AddAuthenticator() {
    authenticator_ = std::make_unique<Authenticator>(window_);
    observer()->DiscoveryStarted(this, /*success=*/true,
                                 {authenticator_.get()});
  }

  NSWindow* __strong window_;
  std::unique_ptr<Authenticator> authenticator_;
  base::WeakPtrFactory<Discovery> weak_factory_{this};
};

}  // namespace

bool IsSupported() {
  // Here, and in `NewDiscovery`, macOS 13.5 is required. But the rest of the
  // version tests in this code are only for 13.3. That's because the
  // functions used are available in 13.3 but we don't want to launch for
  // 13.3 and 13.4 so that we can updated to require 13.5 in the future without
  // removing functionality for anyone.
  if (@available(macOS 13.5, *)) {
    return GetSystemInterface()->IsAvailable();
  }
  return false;
}

std::unique_ptr<FidoDiscoveryBase> NewDiscovery(ui::WeakNSWindow ns_window) {
  if (@available(macOS 13.5, *)) {
    return std::make_unique<Discovery>(ns_window.Get());
  }

  NOTREACHED();
}

std::optional<bool> HasPermission() {
  if (@available(macOS 13.5, *)) {
    switch (GetSystemInterface()->GetAuthState()) {
      case SystemInterface::kAuthNotAuthorized:
        return std::nullopt;
      case SystemInterface::kAuthDenied:
        return false;
      case SystemInterface::kAuthAuthorized:
        return true;
    }
  }
  return std::nullopt;
}

API_AVAILABLE(macos(26.2))
bool IsConfiguredForPasskeys() {
  if (!IsSupported()) {
    return false;
  }
  return GetSystemInterface()->IsConfiguredForPasskeys();
}

ScopedApplePasswordsProviderNamesForTesting::
    ScopedApplePasswordsProviderNamesForTesting(
        base::flat_set<std::string> names) {
  CHECK(!GetApplePasswordsNamesOverride().has_value());
  GetApplePasswordsNamesOverride() = std::move(names);
}

ScopedApplePasswordsProviderNamesForTesting::
    ~ScopedApplePasswordsProviderNamesForTesting() {
  GetApplePasswordsNamesOverride().reset();
}

base::flat_set<std::string> GetLocalizedAppNamesForTesting(
    const base::FilePath& app_bundle_path) {
  return base::flat_set<std::string>(
      CollectLocalizedAppNamesFromBundle(app_bundle_path));
}

}  // namespace device::fido::icloud_keychain
