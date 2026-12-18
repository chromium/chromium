// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/json/json_writer.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/strcat.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/synchronization/lock.h"
#import "base/test/ios/wait_util.h"
#import "base/thread_annotations.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/enterprise/browser/enterprise_switches.h"
#import "components/enterprise/client_certificates/core/constants.h"
#import "components/enterprise/client_certificates/core/features.h"
#import "components/policy/core/common/cloud/cloud_policy_constants.h"
#import "components/policy/core/common/policy_loader_ios_constants.h"
#import "components/policy/core/common/policy_switches.h"
#import "components/policy/proto/cloud_policy.pb.h"
#import "components/policy/proto/device_management_backend.pb.h"
#import "components/policy/test_support/embedded_policy_test_server.h"
#import "components/policy/test_support/policy_storage.h"
#import "components/policy/test_support/request_handler_for_browser_public_key_upload.h"
#import "components/policy/test_support/request_handler_for_policy.h"
#import "components/policy/test_support/signature_provider.h"
#import "google_apis/gaia/gaia_switches.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/enterprise/client_certificates/test/client_certificates_app_interface.h"
#import "ios/chrome/browser/enterprise/common/test/connectors_internals_earl_grey_utils.h"
#import "ios/chrome/browser/policy/model/policy_app_interface.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "url/gurl.h"

namespace {

namespace em = enterprise_management;

constexpr char kManagedDeviceName[] = "Sim-iPad-01";
constexpr char kManagedClientCertificateTab[] = "managed-client-certificate";
constexpr base::TimeDelta kProvisioningTimeout = base::Seconds(30);
constexpr base::TimeDelta kConnectorsInternalsTimeout = base::Seconds(20);

std::string GetTestEmail() {
  return base::StrCat({"enterprise@", policy::SignatureProvider::kTestDomain1});
}

// Handles the UserInfo fetch done during user policy registration.
std::unique_ptr<net::test_server::HttpResponse> HandleUserInfoRequest(
    const net::test_server::HttpRequest& request) {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_content(base::StringPrintf(
      R"({"email":"%s","verified_email":true,"hd":"%s"})",
      GetTestEmail().c_str(), policy::SignatureProvider::kTestDomain1));
  return http_response;
}

// Wraps the default browser public key upload handler to record the
// `common_name` field sent by the client in each certificate provisioning
// request. Recording the client request distinguishes an explicit
// client-supplied `profile_id` from an omitted `common_name` that the test
// server would otherwise backfill.
class RecordingBrowserPublicKeyUploadHandler
    : public policy::RequestHandlerForBrowserPublicKeyUpload {
 public:
  explicit RecordingBrowserPublicKeyUploadHandler(
      policy::EmbeddedPolicyTestServer* parent)
      : policy::RequestHandlerForBrowserPublicKeyUpload(parent) {}

  // Returns the `common_name` values sent in certificate provisioning requests
  // (`std::nullopt` when the client omitted the field). Thread-safe, as
  // requests are handled on the server's IO thread.
  std::vector<std::optional<std::string>> uploaded_common_names() const {
    base::AutoLock lock(lock_);
    return uploaded_common_names_;
  }

  // policy::RequestHandlerForBrowserPublicKeyUpload:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override {
    em::DeviceManagementRequest dm_request;
    if (dm_request.ParseFromString(request.content) &&
        dm_request.has_browser_public_key_upload_request()) {
      const em::BrowserPublicKeyUploadRequest& upload_request =
          dm_request.browser_public_key_upload_request();
      if (upload_request.provision_certificate()) {
        base::AutoLock lock(lock_);
        uploaded_common_names_.push_back(
            upload_request.has_common_name()
                ? std::make_optional(upload_request.common_name())
                : std::nullopt);
      }
    }
    return policy::RequestHandlerForBrowserPublicKeyUpload::HandleRequest(
        request);
  }

 private:
  // Synchronizes `uploaded_common_names_` between the policy server's IO thread
  // and the test thread.
  mutable base::Lock lock_;
  // Recorded `common_name` values (or `std::nullopt` when omitted) for each
  // certificate provisioning upload request, in arrival order.
  std::vector<std::optional<std::string>> uploaded_common_names_
      GUARDED_BY(lock_);
};

// Wraps the default policy request handler so the test thread can safely update
// the served user policy payload while `EmbeddedPolicyTestServer` is running
// without mutating `PolicyStorage` from multiple threads.
class MutableUserPolicyRequestHandler : public policy::RequestHandlerForPolicy {
 public:
  explicit MutableUserPolicyRequestHandler(
      policy::EmbeddedPolicyTestServer* parent)
      : policy::RequestHandlerForPolicy(parent) {}

  // Updates the serialized user `CloudPolicySettings` payload served on
  // subsequent policy fetches. Thread-safe with `HandleRequest()`.
  void SetUserPolicyPayload(std::string payload) {
    base::AutoLock lock(lock_);
    pending_user_policy_payload_ = std::move(payload);
  }

  // policy::RequestHandlerForPolicy:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override {
    std::optional<std::string> payload;
    {
      base::AutoLock lock(lock_);
      payload = std::exchange(pending_user_policy_payload_, std::nullopt);
    }
    if (payload.has_value()) {
      policy_storage()->SetPolicyPayload(
          policy::dm_protocol::GetChromeUserPolicyType(), *payload);
    }
    return policy::RequestHandlerForPolicy::HandleRequest(request);
  }

 private:
  // Synchronizes `pending_user_policy_payload_` between the test thread and the
  // policy server's IO thread.
  base::Lock lock_;
  // Serialized user `CloudPolicySettings` queued by the test thread; consumed
  // and applied to `policy_storage()` on the next `HandleRequest()` call.
  std::optional<std::string> pending_user_policy_payload_ GUARDED_BY(lock_);
};

// Configures `policy_handler` to enable profile client certificate provisioning
// with an optional `common_name_source` value for
// `ManagedClientCertificateForUserConfig`.
void SetProfileClientCertPolicies(
    MutableUserPolicyRequestHandler& policy_handler,
    std::string_view common_name_source) {
  em::CloudPolicySettings settings;

  auto* provision = settings.mutable_subproto1()
                        ->mutable_provisionmanagedclientcertificateforuser();
  provision->mutable_policy_options()->set_mode(em::PolicyOptions::MANDATORY);
  provision->set_value(1);

  if (!common_name_source.empty()) {
    base::DictValue config_dict;
    config_dict.Set(client_certificates::kCommonNameSourceKey,
                    common_name_source);
    std::optional<std::string> config_json = base::WriteJson(config_dict);
    GREYAssertTrue(config_json.has_value(),
                   @"Failed to serialize client certificate config JSON.");

    auto* config = settings.mutable_subproto1()
                       ->mutable_managedclientcertificateforuserconfig();
    config->mutable_policy_options()->set_mode(em::PolicyOptions::MANDATORY);
    config->set_value(*config_json);
  }

  policy_handler.SetUserPolicyPayload(settings.SerializeAsString());
}

// Waits until profile client certificate provisioning finishes with
// `expected_subject` as the cached certificate's Subject Common Name.
void WaitForProfileCertificateSubject(NSString* expected_subject) {
  __block NSString* last_subject = nil;
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 kProvisioningTimeout,
                 ^{
                   last_subject = [ClientCertificatesAppInterface
                       profileCertificateSubjectCommonName];
                   return [last_subject isEqualToString:expected_subject];
                 }),
             @"Timed out waiting for profile client cert CN '%@' (last: '%@').",
             expected_subject, last_subject);
}

// Verifies that the recorded `BrowserPublicKeyUploadRequest.common_name` values
// match `expected_common_names` exactly.
void VerifyUploadedCommonNames(
    const RecordingBrowserPublicKeyUploadHandler& upload_handler,
    NSArray<NSString*>* expected_common_names) {
  std::vector<std::optional<std::string>> recorded =
      upload_handler.uploaded_common_names();
  GREYAssertEqual(recorded.size(), expected_common_names.count,
                  @"Unexpected number of certificate upload requests.");
  for (size_t i = 0; i < expected_common_names.count; ++i) {
    GREYAssertTrue(
        recorded[i].has_value(),
        @"Upload request %zu omitted `common_name` instead of sending '%@'.", i,
        expected_common_names[i]);
    GREYAssertEqualObjects(
        base::SysUTF8ToNSString(*recorded[i]), expected_common_names[i],
        @"Unexpected `common_name` in upload request %zu.", i);
  }
}

// Loads chrome://connectors-internals fresh and verifies the rendered profile
// client certificate matches `expected_subject`.
void VerifyConnectorsInternalsProfileCertificate(NSString* expected_subject) {
  // Navigate via about:blank first so repeated calls trigger a full page load
  // instead of a same-document hash navigation.
  [ChromeEarlGrey loadURL:GURL("about:blank")];
  [ChromeEarlGrey loadURL:ConnectorsInternalsURL(kManagedClientCertificateTab)];

  NSString* levels = WaitForConnectorsInternalsFieldText(
      kManagedClientCertificateTab, "#policy-enabled-levels",
      kConnectorsInternalsTimeout);
  GREYAssertEqualObjects(@"Profile", levels,
                         @"Unexpected policy-enabled levels: %@", levels);

  NSString* identities_text = WaitForConnectorsInternalsFieldText(
      kManagedClientCertificateTab, "#managed-identities",
      kConnectorsInternalsTimeout);
  NSString* expected_identity_line = [NSString
      stringWithFormat:@"Profile Identity Name: %s",
                       client_certificates::kManagedProfileIdentityName];
  NSString* expected_subject_line =
      [NSString stringWithFormat:@"Subject: %@", expected_subject];
  GREYAssertTrue(
      [identities_text containsString:expected_identity_line],
      @"Expected '%@' in connectors-internals managed identities:\n%@",
      expected_identity_line, identities_text);
  GREYAssertTrue(
      [identities_text containsString:expected_subject_line],
      @"Expected '%@' in connectors-internals managed identities:\n%@",
      expected_subject_line, identities_text);
  GREYAssertTrue(
      [identities_text containsString:@"Issuer: Profile Root CA"],
      @"Expected Profile Root CA issuer in connectors-internals:\n%@",
      identities_text);
}

}  // namespace

// End-to-end tests for iOS profile client certificate provisioning using
// `EmbeddedPolicyTestServer` and `chrome://connectors-internals`.
@interface ClientCertificatesTestCase : ChromeTestCase
@end

@implementation ClientCertificatesTestCase {
  // Local DMServer serving user policies and handling public key uploads.
  std::unique_ptr<policy::EmbeddedPolicyTestServer> _policyTestServer;
  // Local HTTP server serving `/oauth2/v1/userinfo` during user policy
  // registration.
  std::unique_ptr<net::EmbeddedTestServer> _embeddedTestServer;
  // Request handlers owned by `_policyTestServer`.
  raw_ptr<MutableUserPolicyRequestHandler> _policyHandler;
  raw_ptr<RecordingBrowserPublicKeyUploadHandler> _uploadHandler;
}

#pragma mark - BaseEarlGreyTestCase

- (void)setUp {
  _policyTestServer = std::make_unique<policy::EmbeddedPolicyTestServer>();
  policy::PolicyStorage* policyStorage = _policyTestServer->policy_storage();
  policyStorage->add_managed_user("*");
  policyStorage->set_policy_user(GetTestEmail());
  policyStorage->signature_provider()->set_current_key_version(1);
  auto policyHandler = std::make_unique<MutableUserPolicyRequestHandler>(
      _policyTestServer.get());
  _policyHandler = policyHandler.get();
  _policyTestServer->RegisterHandler(std::move(policyHandler));
  auto uploadHandler = std::make_unique<RecordingBrowserPublicKeyUploadHandler>(
      _policyTestServer.get());
  _uploadHandler = uploadHandler.get();
  _policyTestServer->RegisterHandler(std::move(uploadHandler));
  CHECK(_policyTestServer->Start());

  _embeddedTestServer = std::make_unique<net::EmbeddedTestServer>(
      net::EmbeddedTestServer::TYPE_HTTP);
  _embeddedTestServer->RegisterRequestHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/oauth2/v1/userinfo",
      base::BindRepeating(&HandleUserInfoRequest)));
  CHECK(_embeddedTestServer->Start());

  __weak ClientCertificatesTestCase* weakSelf = self;
  [self addTeardownBlock:^{
    [weakSelf shutDownTestServers];
  }];

  // `[super setUp]` restarts the app with `-EGTestWipeProfile` (via
  // `+[BaseEarlGreyTestCase forceRestartAndWipe]`), wiping the profile
  // directory (including `LevelDbCertificateStore`) between tests.
  [super setUp];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(
      client_certificates::features::kClientCertCommonNameAttribute);
  // Required on unbranded Chromium builds so `cloud_only` policies are applied
  // and `BrowserDMTokenStorage` initializes the device client ID used by
  // `ProfileIdService`.
  config.additional_args.push_back(
      base::StrCat({"--", switches::kEnableChromeBrowserCloudManagement}));
  config.additional_args.push_back(
      base::StrCat({"--", policy::switches::kDeviceManagementUrl, "=",
                    _policyTestServer->GetServiceURL().spec()}));
  config.additional_args.push_back(
      base::StrCat({"--", switches::kGoogleApisUrl, "=",
                    _embeddedTestServer->base_url().spec()}));
  config.additional_args.push_back(
      base::StrCat({"--", test_switches::kEnableFakeUnexportableKeyProvider}));
  config.additional_args.push_back(
      "-" + base::SysNSStringToUTF8(kPolicyLoaderIOSConfigurationKey));
  if ([self isRunningTest:@selector(
                              testFallsBackToProfileIDWhenDeviceNameUnset)]) {
    config.additional_args.push_back("<dict></dict>");
  } else {
    config.additional_args.push_back(base::StrCat(
        {"<dict><key>", base::SysNSStringToUTF8(kPolicyLoaderIOSDeviceNameKey),
         "</key><string>", kManagedDeviceName, "</string></dict>"}));
  }
  return config;
}

#pragma mark - Tests

// Verifies that `common_name_source: "computer_name"` provisions a profile
// client certificate whose Subject CN is the MDM `DeviceName`, and that
// dynamically switching the policy to `"profile_id"` renews the certificate
// with the profile ID as Subject CN.
- (void)testProvisionsComputerNameAndRenewsOnPolicyChange {
  SetProfileClientCertPolicies(
      *_policyHandler, client_certificates::kCommonNameSourceComputerName);
  [self signInWithManagedIdentity];

  NSString* expectedDeviceName = base::SysUTF8ToNSString(kManagedDeviceName);
  WaitForProfileCertificateSubject(expectedDeviceName);
  VerifyUploadedCommonNames(*_uploadHandler, @[ expectedDeviceName ]);
  VerifyConnectorsInternalsProfileCertificate(expectedDeviceName);

  NSString* expectedProfileID = [ClientCertificatesAppInterface profileID];
  GREYAssertTrue(expectedProfileID.length > 0,
                 @"Profile ID should be non-empty.");
  GREYAssertNotEqualObjects(expectedProfileID, expectedDeviceName,
                            @"Profile ID should differ from test DeviceName.");

  // Flip the policy to `profile_id` and force a policy refresh.
  SetProfileClientCertPolicies(*_policyHandler,
                               client_certificates::kCommonNameSourceProfileId);
  GREYAssertTrue([PolicyAppInterface refreshUserPolicyInCurrentProfile],
                 @"User policy client should be registered.");

  WaitForProfileCertificateSubject(expectedProfileID);
  VerifyUploadedCommonNames(*_uploadHandler,
                            @[ expectedDeviceName, expectedProfileID ]);
  VerifyConnectorsInternalsProfileCertificate(expectedProfileID);
}

// Verifies that when `ManagedClientCertificateForUserConfig` is unset, the
// profile client certificate uses the profile ID even if MDM `DeviceName` is
// present.
- (void)testProvisionsProfileIDWhenConfigUnset {
  SetProfileClientCertPolicies(*_policyHandler, /*common_name_source=*/"");
  [self signInWithManagedIdentity];

  NSString* expectedProfileID = [ClientCertificatesAppInterface profileID];
  GREYAssertTrue(expectedProfileID.length > 0,
                 @"Profile ID should be non-empty.");

  WaitForProfileCertificateSubject(expectedProfileID);
  VerifyUploadedCommonNames(*_uploadHandler, @[ expectedProfileID ]);
  VerifyConnectorsInternalsProfileCertificate(expectedProfileID);
}

// Verifies that `common_name_source: "computer_name"` falls back to the profile
// ID when MDM `DeviceName` is unset.
- (void)testFallsBackToProfileIDWhenDeviceNameUnset {
  SetProfileClientCertPolicies(
      *_policyHandler, client_certificates::kCommonNameSourceComputerName);
  [self signInWithManagedIdentity];

  NSString* expectedProfileID = [ClientCertificatesAppInterface profileID];
  GREYAssertTrue(expectedProfileID.length > 0,
                 @"Profile ID should be non-empty.");

  WaitForProfileCertificateSubject(expectedProfileID);
  VerifyUploadedCommonNames(*_uploadHandler, @[ expectedProfileID ]);
  VerifyConnectorsInternalsProfileCertificate(expectedProfileID);
}

#pragma mark - Private

- (void)shutDownTestServers {
  _uploadHandler = nullptr;
  _policyHandler = nullptr;
  if (_policyTestServer) {
    XCTAssertTrue(_policyTestServer->ShutdownAndWaitUntilComplete());
    _policyTestServer.reset();
  }
  if (_embeddedTestServer) {
    XCTAssertTrue(_embeddedTestServer->ShutdownAndWaitUntilComplete());
    _embeddedTestServer.reset();
  }
}

- (void)signInWithManagedIdentity {
  FakeSystemIdentity* fakeManagedIdentity = [FakeSystemIdentity
      identityWithEmail:base::SysUTF8ToNSString(GetTestEmail())];
  [SigninEarlGrey
      signinWithFakeManagedIdentityInPersonalProfile:fakeManagedIdentity];
}

@end
