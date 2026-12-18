// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <vector>

#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "components/webauthn/ios/passkey_request_params.h"
#import "components/webauthn/ios/passkey_types.h"
#import "device/fido/public/features.h"
#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_response.h"
#import "testing/gtest_mac.h"
#import "url/gurl.h"

@interface PasskeyScriptMessageHandler : NSObject <WKScriptMessageHandler>
@property(nonatomic, strong) WKScriptMessage* lastReceivedMessage;
@property(nonatomic, strong) NSMutableArray<WKScriptMessage*>* receivedMessages;
@end

@implementation PasskeyScriptMessageHandler

- (instancetype)init {
  if ((self = [super init])) {
    _receivedMessages = [NSMutableArray array];
  }
  return self;
}

- (void)configureForWebView:(WKWebView*)webView {
  [webView.configuration.userContentController
      addScriptMessageHandler:self
                         name:@"PasskeyInteractionHandler"];
}

- (void)userContentController:(WKUserContentController*)userContentController
      didReceiveScriptMessage:(WKScriptMessage*)message {
  self.lastReceivedMessage = message;
  [self.receivedMessages addObject:message];
}

@end

namespace webauthn {

namespace {

constexpr char kNavigatorCredentialsCreateUrl[] = "/credentialsCreate";
constexpr char kNavigatorCredentialsGetUrl[] = "/credentialsGet";
constexpr char kNavigatorCredentialsConditionalGetUrl[] =
    "/credentialsConditionalGet";
constexpr char kNavigatorCredentialsCreateMissingRpIdUrl[] =
    "/credentialsCreateMissingRpId";
constexpr char kNavigatorCredentialsCreateUnsupportedAlgorithmUrl[] =
    "/credentialsCreateUnsupportedAlgorithm";
constexpr char kNavigatorCredentialsCreateMultipleAlgorithmsUrl[] =
    "/credentialsCreateMultipleAlgorithms";
constexpr char kNavigatorCredentialsGetWithUserHandleUrl[] =
    "/credentialsGetWithUserHandle";
constexpr char kNavigatorCredentialsCreateWithResultUrl[] =
    "/credentialsCreateWithResult";
constexpr char kNavigatorCredentialsGetWithResultUrl[] =
    "/credentialsGetWithResult";
constexpr char kAnotherPageUrl[] = "/anotherPage";

constexpr char kNavigatorCredentialsCreatePageHtml[] =
    "<html><body><script>"
    "navigator.credentials.create({ publicKey: { "
    "challenge: new ArrayBuffer(0), "
    "rp: { id: new ArrayBuffer(0), name: '' },"
    "user: { id: new ArrayBuffer(0), name: '', displayName: '' } } });"
    "</script></body></html>";
constexpr char kNavigatorCredentialsGetPageHtml[] =
    "<html><body><script>"
    "navigator.credentials.get({ publicKey: { "
    "challenge: new ArrayBuffer(0) } });"
    "</script></body></html>";
constexpr char kNavigatorCredentialsConditionalGetPageHtml[] =
    "<html><body><script>"
    "navigator.credentials.get({ "
    "mediation: 'conditional', "
    "publicKey: { challenge: new ArrayBuffer(0) } "
    "});"
    "</script></body></html>";
constexpr char kNavigatorCredentialsCreateMissingRpIdPageHtml[] =
    "<html><body><script>"
    "navigator.credentials.create({ publicKey: { "
    "challenge: new ArrayBuffer(0), "
    "rp: { name: 'My Website' },"
    "user: { id: new ArrayBuffer(0), name: '', displayName: '' } } });"
    "</script></body></html>";
constexpr char kNavigatorCredentialsCreateUnsupportedAlgorithmPageHtml[] =
    "<html><body><script>"
    "navigator.credentials.create({ publicKey: { "
    "challenge: new ArrayBuffer(0), "
    "rp: { id: '127.0.0.1', name: '' },"
    "user: { id: new ArrayBuffer(0), name: '', displayName: '' },"
    "pubKeyCredParams: [{ type: 'public-key', alg: -257 }] } });"
    "</script></body></html>";
constexpr char kNavigatorCredentialsCreateMultipleAlgorithmsPageHtml[] =
    "<html><body><script>"
    "navigator.credentials.create({ publicKey: { "
    "challenge: new ArrayBuffer(0), "
    "rp: { id: new ArrayBuffer(0), name: '' },"
    "user: { id: new ArrayBuffer(0), name: '', displayName: '' },"
    "pubKeyCredParams: [{ type: 'public-key', alg: -257 }, "
    "{ type: 'public-key', alg: -7 }] } });"
    "</script></body></html>";
constexpr char kNavigatorCredentialsGetWithUserHandlePageHtml[] =
    "<html><body><script>"
    "window.onload = () => {"
    "  window.getPromise = navigator.credentials.get({ "
    "    mediation: 'conditional', "
    "    publicKey: { challenge: new ArrayBuffer(0) } "
    "  }).then(cred => { "
    "    window.credentialResult = cred; "
    "  }).catch(err => { "
    "    window.credentialError = err; "
    "  });"
    "};"
    "</script></body></html>";
constexpr char kNavigatorCredentialsCreateWithResultPageHtml[] =
    "<html><body><script>"
    "window.onload = () => {"
    "  navigator.credentials.create({ publicKey: { "
    "    challenge: new ArrayBuffer(0), "
    "    rp: { id: 'example.com', name: 'Example' },"
    "    user: { id: new ArrayBuffer(0), name: '', displayName: '' } } "
    "  }).then(cred => { "
    "    window.credentialResult = cred; "
    "  }).catch(err => { "
    "    window.credentialError = err; "
    "  });"
    "};"
    "</script></body></html>";
constexpr char kNavigatorCredentialsGetWithResultPageHtml[] =
    "<html><body><script>"
    "window.onload = () => {"
    "  navigator.credentials.get({ "
    "    publicKey: { challenge: new ArrayBuffer(0) } "
    "  }).then(cred => { "
    "    window.credentialResult = cred; "
    "  }).catch(err => { "
    "    window.credentialError = err; "
    "  });"
    "};"
    "</script></body></html>";
constexpr char kAnotherPageHtml[] = "<html><body>Another Page</body></html>";

NSString* const kConditionalGetOnlyNativeCapabilitiesJs =
    @"if (typeof PublicKeyCredential !== 'undefined') {"
    @"  Object.defineProperty(PublicKeyCredential, "
    @"'isConditionalMediationAvailable', {"
    @"    value: async () => true,"
    @"    configurable: true,"
    @"    writable: true"
    @"  });"
    @"  Object.defineProperty(PublicKeyCredential, "
    @"'getClientCapabilities', {"
    @"    value: async () => ({"
    @"      conditionalGet: true,"
    @"      conditionalCreate: false,"
    @"      userVerifyingPlatformAuthenticator: true"
    @"    }),"
    @"    configurable: true,"
    @"    writable: true"
    @"  });"
    @"}";

NSString* const kDisableNativeCapabilitiesJs =
    @"if (typeof PublicKeyCredential !== 'undefined') {"
    @"  Object.defineProperty(PublicKeyCredential, "
    @"'isConditionalMediationAvailable', {"
    @"    value: async () => false,"
    @"    configurable: true,"
    @"    writable: true"
    @"  });"
    @"  if (PublicKeyCredential.getClientCapabilities) {"
    @"    Object.defineProperty(PublicKeyCredential, "
    @"'getClientCapabilities', {"
    @"      value: async () => ({"
    @"        conditionalGet: false,"
    @"        conditionalCreate: false,"
    @"        userVerifyingPlatformAuthenticator: true"
    @"      }),"
    @"      configurable: true,"
    @"      writable: true"
    @"    });"
    @"  }"
    @"}";

NSString* const kRejectPasskeyRequestFormat =
    @"__gCrWeb.getRegisteredApi('passkey')."
    @"getFunction('rejectPasskeyRequest')('%@', '%s', '%s')";

NSString* const kResolveAssertionRequestWithEmptyUserHandleFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAssertionRequest')('%@', 'AQ', '', '', '', '', {})";

// Note: 'AQ==' is base64 of 0x01.
NSString* const kResolveAssertionRequestWithUserHandleFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAssertionRequest')('%@', 'AQ', '', '', 'AQ==', '', {})";

NSString* const kTriggerConditionalGetJs =
    @"window.resultReceived = false;"
    @"window.promiseResult = undefined;"
    @"window.promiseError = undefined;"
    @"navigator.credentials.get({"
    @"  mediation: 'conditional',"
    @"  publicKey: { challenge: new ArrayBuffer(0) }"
    @"}).then("
    @"  (res) => {"
    @"    window.promiseResult = res;"
    @"    window.resultReceived = true;"
    @"  },"
    @"  (err) => {"
    @"    window.promiseError = err;"
    @"    window.resultReceived = true;"
    @"  }"
    @");";

NSString* const kTriggerConditionalCreateJs =
    @"window.resultReceived = false;"
    @"window.promiseResult = undefined;"
    @"window.promiseError = undefined;"
    @"navigator.credentials.create({"
    @"  mediation: 'conditional',"
    @"  publicKey: {"
    @"    challenge: new ArrayBuffer(0),"
    @"    rp: { id: 'example.com', name: 'Example' },"
    @"    user: { id: new ArrayBuffer(0), name: 'user', "
    @"displayName: 'User' },"
    @"    pubKeyCredParams: []"
    @"  }"
    @"}).then("
    @"  (res) => {"
    @"    window.promiseResult = res;"
    @"    window.resultReceived = true;"
    @"  },"
    @"  (err) => {"
    @"    window.promiseError = err;"
    @"    window.resultReceived = true;"
    @"  }"
    @");";

NSString* const kDeferToRendererFormat =
    @"__gCrWeb.getRegisteredApi('passkey')."
    @"getFunction('deferToRenderer')('%@', %d)";

NSString* const kCheckCredentialResultDefinedJs =
    @"window.credentialResult !== undefined";

NSString* const kCheckUserHandleIsNullJs =
    @"window.credentialResult.response.userHandle === null";

NSString* const kCheckUserHandleByteLengthJs =
    @"window.credentialResult.response.userHandle.byteLength";

NSString* const kGetFirstByteOfUserHandleJs =
    @"new Uint8Array(window.credentialResult.response.userHandle)[0]";

NSString* const kCheckCredentialResultInstanceOfPublicKeyCredentialJs =
    @"window.credentialResult instanceof PublicKeyCredential";

NSString* const kCheckResponseInstanceOfAuthenticatorAttestationResponseJs =
    @"window.credentialResult.response instanceof "
    @"AuthenticatorAttestationResponse";

NSString* const kCheckResponseInstanceOfAuthenticatorAssertionResponseJs =
    @"window.credentialResult.response instanceof "
    @"AuthenticatorAssertionResponse";

NSString* const kCheckPublicKeyIsNullJs =
    @"window.credentialResult.response.getPublicKey() === null";

NSString* const kCheckPublicKeyByteLengthJs =
    @"window.credentialResult.response.getPublicKey().byteLength";

NSString* const kGetFirstByteOfPublicKeyJs =
    @"new Uint8Array(window.credentialResult.response.getPublicKey())[0]";

NSString* const kGetPublicKeyAlgorithmJs =
    @"window.credentialResult.response.getPublicKeyAlgorithm()";

NSString* const kGetToJsonPublicKeyAlgorithmJs =
    @"window.credentialResult.toJSON().response.publicKeyAlgorithm";

NSString* const kResolveAttestationRequestWithEmptyPublicKeyFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAttestationRequest')('%@', 'AQ', '', '', '', -7, '', {})";

NSString* const kResolveAttestationRequestWithPublicKeyFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAttestationRequest')('%@', 'AQ', '', '', 'AQ==', -7, '', {})";

NSString* const kResolveAttestationRequestFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAttestationRequest')('%@', 'AQ', 'AQ==', 'AQ==', 'AQ==', -7, "
    @"'{}', {})";

NSString* const kResolveAttestationRequestWithAlgorithmFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAttestationRequest')('%@', 'AQ', 'AQ==', 'AQ==', 'AQ==', %d, "
    @"'{}', {})";

NSString* const kResolveAssertionRequestFormat =
    @"__gCrWeb.getRegisteredApi('passkey').getFunction('"
    @"resolveAssertionRequest')('%@', 'AQ', 'AQ==', 'AQ==', 'AQ==', '{}', {})";

NSString* const kCheckResultReceivedJs = @"window.resultReceived";
NSString* const kGetPromiseResultJs = @"window.promiseResult";
NSString* const kGetPromiseErrorJs = @"window.promiseError";

constexpr char kModalTestNameSubstring[] = "Modal";
constexpr char kConditionalTestNameSubstring[] = "Conditional";
constexpr char kUnsupportedResolvesWithNullTestNameSubstring[] =
    "UnsupportedResolvesWithNull";
constexpr char kConditionalGetOnlyTestNameSubstring[] = "OnlyGetAvailable";
constexpr char kPassthroughNullAttachmentTestNameSubstring[] =
    "PassthroughNullAttachment";

NSString* const kMockCredentialWithNullAttachmentJs =
    @"if (typeof PublicKeyCredential === 'undefined') {"
    @"  window.PublicKeyCredential = class PublicKeyCredential {};"
    @"}"
    @"if (typeof AuthenticatorAttestationResponse === 'undefined') {"
    @"  window.AuthenticatorAttestationResponse = "
    @"      class AuthenticatorAttestationResponse {};"
    @"}"
    @"const mockCredential = {"
    @"  id: 'credential_id',"
    @"  type: 'public-key',"
    @"  authenticatorAttachment: null,"
    @"  rawId: new ArrayBuffer(8),"
    @"  response: {"
    @"    clientDataJSON: new ArrayBuffer(8),"
    @"    attestationObject: new ArrayBuffer(8),"
    @"    getAuthenticatorData: () => new ArrayBuffer(128),"
    @"    getPublicKey: () => new ArrayBuffer(64),"
    @"    getPublicKeyAlgorithm: () => -7,"
    @"    getTransports: () => [],"
    @"  },"
    @"  getClientExtensionResults: () => ({}),"
    @"  toJSON: () => ({}),"
    @"};"
    @"Object.setPrototypeOf(mockCredential, PublicKeyCredential.prototype);"
    @"Object.setPrototypeOf(mockCredential.response, "
    @"AuthenticatorAttestationResponse.prototype);"
    @"if (!navigator.credentials) {"
    @"  Object.defineProperty(navigator, 'credentials', {"
    @"    value: {}, writable: true, configurable: true"
    @"  });"
    @"}"
    @"navigator.credentials.create = async (options) => mockCredential;"
    @"navigator.credentials.get = async (options) => mockCredential;";

NSString* const kEventKey = @"event";
NSString* const kIsConditionalKey = @"isConditional";
NSString* const kFrameIdKey = @"frameId";
NSString* const kRequestIdKey = @"requestId";
NSString* const kRequestKey = @"request";
NSString* const kRpEntityKey = @"rpEntity";
NSString* const kUserEntityKey = @"userEntity";
NSString* const kAlgorithmKey = @"algorithm";
NSString* const kExcludeCredentialsKey = @"excludeCredentials";
NSString* const kExtensionsKey = @"extensions";
NSString* const kRemoteFrameIdKey = @"remoteFrameId";
NSString* const kAllowCredentialsKey = @"allowCredentials";
NSString* const kIdKey = @"id";

NSString* const kLogCreateRequestEvent = @"logCreateRequest";
NSString* const kLogGetRequestEvent = @"logGetRequest";
NSString* const kHandleCreateRequestEvent = @"handleCreateRequest";
NSString* const kHandleGetRequestEvent = @"handleGetRequest";
NSString* const kCancelRequestEvent = @"cancelRequest";
NSString* const kCleanupRequestEvent = @"cleanupRequest";

// Provides responses for initial page and destination URLs.
std::unique_ptr<net::test_server::HttpResponse> StandardResponse(
    const net::test_server::HttpRequest& request) {
  std::unique_ptr<net::test_server::BasicHttpResponse> http_response =
      std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);

  if (request.relative_url == kNavigatorCredentialsCreateUrl) {
    http_response->set_content(kNavigatorCredentialsCreatePageHtml);
  } else if (request.relative_url ==
             kNavigatorCredentialsCreateMissingRpIdUrl) {
    http_response->set_content(kNavigatorCredentialsCreateMissingRpIdPageHtml);
  } else if (request.relative_url ==
             kNavigatorCredentialsCreateUnsupportedAlgorithmUrl) {
    http_response->set_content(
        kNavigatorCredentialsCreateUnsupportedAlgorithmPageHtml);
  } else if (request.relative_url ==
             kNavigatorCredentialsCreateMultipleAlgorithmsUrl) {
    http_response->set_content(
        kNavigatorCredentialsCreateMultipleAlgorithmsPageHtml);
  } else if (request.relative_url == kNavigatorCredentialsGetUrl) {
    http_response->set_content(kNavigatorCredentialsGetPageHtml);
  } else if (request.relative_url == kNavigatorCredentialsConditionalGetUrl) {
    http_response->set_content(kNavigatorCredentialsConditionalGetPageHtml);
  } else if (request.relative_url ==
             kNavigatorCredentialsGetWithUserHandleUrl) {
    http_response->set_content(kNavigatorCredentialsGetWithUserHandlePageHtml);
  } else if (request.relative_url == kNavigatorCredentialsCreateWithResultUrl) {
    http_response->set_content(kNavigatorCredentialsCreateWithResultPageHtml);
  } else if (request.relative_url == kNavigatorCredentialsGetWithResultUrl) {
    http_response->set_content(kNavigatorCredentialsGetWithResultPageHtml);
  } else if (request.relative_url == kAnotherPageUrl) {
    http_response->set_content(kAnotherPageHtml);
  } else {
    return nullptr;
  }
  return std::move(http_response);
}

}  // namespace

// Test fixture for passkey_controller.ts.
// TODO(crbug.com/369629469): Explore adding EG tests that verify original JS
// APIs still working with shim injected. It is infeasible in JS tests since
// navigator.credentials APIs for public key credentials require some user
// interaction with system UI.
// TODO(crbug.com/396929469): Similarly to previous TODO, if feasible, add tests
// for the get events logged on resolved promises.
class PasskeyControllerJavaScriptTest : public web::JavascriptTest {
 protected:
  PasskeyControllerJavaScriptTest()
      : server_(net::EmbeddedTestServer::TYPE_HTTP),
        message_handler_([[PasskeyScriptMessageHandler alloc] init]) {}
  ~PasskeyControllerJavaScriptTest() override {}

  void SetUp() override {
    JavascriptTest::SetUp();

    // Get current test name to distinguish which feature flags to enable.
    const std::string test_name =
        testing::UnitTest::GetInstance()->current_test_info()->name();

    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    if (test_name.find(kModalTestNameSubstring) != std::string::npos) {
      enabled_features.push_back(kIOSPasskeyModalLoginWithShim);
    } else {
      disabled_features.push_back(kIOSPasskeyModalLoginWithShim);
    }

    if (test_name.find(kConditionalTestNameSubstring) != std::string::npos) {
      enabled_features.push_back(kIOSPasskeyConditionalLoginWithShim);
    } else {
      disabled_features.push_back(kIOSPasskeyConditionalLoginWithShim);
    }

    ConfigureFeatures(enabled_features, disabled_features);

    feature_list_.InitWithFeatures(enabled_features, disabled_features);

    if (test_name.find(kUnsupportedResolvesWithNullTestNameSubstring) !=
        std::string::npos) {
      WKUserScript* disableScript = [[WKUserScript alloc]
            initWithSource:kDisableNativeCapabilitiesJs
             injectionTime:WKUserScriptInjectionTimeAtDocumentStart
          forMainFrameOnly:NO];
      [web_view().configuration.userContentController
          addUserScript:disableScript];
    }

    if (test_name.find(kConditionalGetOnlyTestNameSubstring) !=
        std::string::npos) {
      WKUserScript* conditional_get_only_script = [[WKUserScript alloc]
            initWithSource:kConditionalGetOnlyNativeCapabilitiesJs
             injectionTime:WKUserScriptInjectionTimeAtDocumentStart
          forMainFrameOnly:NO];
      [web_view().configuration.userContentController
          addUserScript:conditional_get_only_script];
    }

    if (test_name.find(kPassthroughNullAttachmentTestNameSubstring) !=
        std::string::npos) {
      WKUserScript* mockScript = [[WKUserScript alloc]
            initWithSource:kMockCredentialWithNullAttachmentJs
             injectionTime:WKUserScriptInjectionTimeAtDocumentStart
          forMainFrameOnly:NO];
      [web_view().configuration.userContentController addUserScript:mockScript];
    }

    // Get the script string directly from PasskeyJavaScriptFeature so that
    // it contains the feature based placeholder replacements.
    auto scripts = PasskeyJavaScriptFeature::GetInstance()->GetScripts();
    ASSERT_TRUE(scripts.size() == 1);
    NSString* script_string = scripts[0].GetScriptString();
    WKUserScript* script = [[WKUserScript alloc]
          initWithSource:script_string
           injectionTime:WKUserScriptInjectionTimeAtDocumentStart
        forMainFrameOnly:NO];
    [web_view().configuration.userContentController addUserScript:script];

    server_.RegisterRequestHandler(base::BindRepeating(&StandardResponse));
    ASSERT_TRUE(server_.Start());

    [message_handler_ configureForWebView:web_view()];
  }

  virtual void ConfigureFeatures(
      std::vector<base::test::FeatureRef>& enabled_features,
      std::vector<base::test::FeatureRef>& disabled_features) {}

  // Loads `kAnotherPageUrl`, triggers a modal `navigator.credentials.create`
  // request with the given `pubKeyCredParams` JavaScript expression, and
  // returns the received script message body (or `nil` on load/timeout error).
  NSDictionary* TriggerModalCreateAndWaitForMessage(
      NSString* pub_key_cred_params_js) {
    GURL another_url = server().GetURL(kAnotherPageUrl);
    if (!LoadUrl(another_url)) {
      ADD_FAILURE() << "Failed to load " << another_url;
      return nil;
    }

    NSString* create_js =
        [NSString stringWithFormat:@"navigator.credentials.create({"
                                   @"  publicKey: {"
                                   @"    challenge: new ArrayBuffer(1),"
                                   @"    rp: { id: '127.0.0.1', name: 'Test' },"
                                   @"    user: { id: new ArrayBuffer(1), name: "
                                   @"'u', displayName: 'U' },"
                                   @"    pubKeyCredParams: %@"
                                   @"  }"
                                   @"}).catch(() => {});",
                                   pub_key_cred_params_js];
    message_handler().lastReceivedMessage = nil;
    web::test::ExecuteJavaScriptInWebView(web_view(), create_js);

    if (!base::test::ios::WaitUntilConditionOrTimeout(
            base::test::ios::kWaitForPageLoadTimeout, ^{
              return message_handler().lastReceivedMessage != nil;
            })) {
      ADD_FAILURE() << "Timed out waiting for script message";
      return nil;
    }

    return message_handler().lastReceivedMessage.body;
  }

  const net::EmbeddedTestServer& server() { return server_; }
  PasskeyScriptMessageHandler* message_handler() { return message_handler_; }

 private:
  net::EmbeddedTestServer server_;
  PasskeyScriptMessageHandler* message_handler_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsCreateMessageReceived) {
  GURL URL = server().GetURL(kNavigatorCredentialsCreateUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 2ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kIsConditionalKey]);

  EXPECT_NSEQ(kLogCreateRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsGetMessageReceived) {
  GURL URL = server().GetURL(kNavigatorCredentialsGetUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 2ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kIsConditionalKey]);

  EXPECT_NSEQ(kLogGetRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateMessageReceived) {
  GURL URL = server().GetURL(kNavigatorCredentialsCreateUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 9ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kFrameIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestKey]);
  EXPECT_TRUE([allKeys containsObject:kRpEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kUserEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kAlgorithmKey]);
  EXPECT_TRUE([allKeys containsObject:kExcludeCredentialsKey]);
  EXPECT_TRUE([allKeys containsObject:kExtensionsKey]);

  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateMissingRpIdMessageReceived) {
  GURL URL = server().GetURL(kNavigatorCredentialsCreateMissingRpIdUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 9ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kFrameIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestKey]);
  EXPECT_TRUE([allKeys containsObject:kRpEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kUserEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kAlgorithmKey]);
  EXPECT_TRUE([allKeys containsObject:kExcludeCredentialsKey]);
  EXPECT_TRUE([allKeys containsObject:kExtensionsKey]);

  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));

  NSDictionary* rpEntity = body[kRpEntityKey];
  EXPECT_TRUE(rpEntity != nil);
  EXPECT_NSEQ(@"127.0.0.1", rpEntity[kIdKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateUnsupportedAlgorithmPassthrough) {
  GURL URL =
      server().GetURL(kNavigatorCredentialsCreateUnsupportedAlgorithmUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        if (message_handler().lastReceivedMessage == nil) {
          return NO;
        }
        NSDictionary* body = message_handler().lastReceivedMessage.body;
        return [body[kEventKey] isEqualToString:kLogCreateRequestEvent];
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 2ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kIsConditionalKey]);

  EXPECT_NSEQ(kLogCreateRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateMultipleAlgorithmsSupported) {
  GURL URL = server().GetURL(kNavigatorCredentialsCreateMultipleAlgorithmsUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        if (message_handler().lastReceivedMessage == nil) {
          return NO;
        }
        NSDictionary* body = message_handler().lastReceivedMessage.body;
        return [body[kEventKey] isEqualToString:kHandleCreateRequestEvent];
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 9ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kFrameIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestKey]);
  EXPECT_TRUE([allKeys containsObject:kRpEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kUserEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kAlgorithmKey]);
  EXPECT_TRUE([allKeys containsObject:kExcludeCredentialsKey]);
  EXPECT_TRUE([allKeys containsObject:kExtensionsKey]);

  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalGetMessageReceived) {
  GURL URL = server().GetURL(kNavigatorCredentialsGetUrl);
  ASSERT_TRUE(LoadUrl(URL));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  NSArray* allKeys = body.allKeys;
  EXPECT_EQ(allKeys.count, 8ul);
  EXPECT_TRUE([allKeys containsObject:kEventKey]);
  EXPECT_TRUE([allKeys containsObject:kFrameIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRemoteFrameIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestIdKey]);
  EXPECT_TRUE([allKeys containsObject:kRequestKey]);
  EXPECT_TRUE([allKeys containsObject:kRpEntityKey]);
  EXPECT_TRUE([allKeys containsObject:kAllowCredentialsKey]);
  EXPECT_TRUE([allKeys containsObject:kExtensionsKey]);

  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSDictionary* rpEntity = body[kRpEntityKey];
  EXPECT_TRUE(rpEntity != nil);
  EXPECT_NSEQ(@"127.0.0.1", rpEntity[kIdKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsCreateNoReloadOnFinishedPassthrough) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kLogCreateRequestEvent, body[kEventKey]);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  // Since it is a passthrough request, it finishes immediately (rejects) in the
  // test environment, so it shouldn't trigger reload on back navigation.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  EXPECT_NSEQ(nil, message_handler().lastReceivedMessage);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateReloadsOnBackNavigation) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsGetNoReloadOnFinishedPassthrough) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kLogGetRequestEvent, body[kEventKey]);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  // Since it is a passthrough request, it finishes immediately (rejects) in the
  // test environment, so it shouldn't trigger reload on back navigation.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  EXPECT_NSEQ(nil, message_handler().lastReceivedMessage);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalGetReloadsOnBackNavigation) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateNoReloadOnFinished) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Reject the request to simulate finishing it.
  NSString* rejectJs =
      [NSString stringWithFormat:kRejectPasskeyRequestFormat, requestId,
                                 kNotAllowedErrorName, kNotAllowedErrorMessage];
  web::test::ExecuteJavaScriptInWebView(web_view(), rejectJs);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  // Since it finished, it should NOT reload.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  EXPECT_NSEQ(nil, message_handler().lastReceivedMessage);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsConditionalGetNoReloadOnSuccess) {
  GURL get_url = server().GetURL(kNavigatorCredentialsConditionalGetUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request to simulate a successful request.
  // Note: we pass "AQ" as the id64 so that it has rawId.byteLength > 0 and
  // counts as a valid credential.
  NSString* resolveJs = [NSString
      stringWithFormat:kResolveAssertionRequestWithEmptyUserHandleFormat,
                       requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  // Since it succeeded, it should NOT reload.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  EXPECT_NSEQ(nil, message_handler().lastReceivedMessage);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsConditionalGetNoReloadOnFailure) {
  GURL get_url = server().GetURL(kNavigatorCredentialsConditionalGetUrl);
  GURL another_url = server().GetURL(kAnotherPageUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  NSString* rejectJs =
      [NSString stringWithFormat:kRejectPasskeyRequestFormat, requestId,
                                 kNotAllowedErrorName, kNotAllowedErrorMessage];
  web::test::ExecuteJavaScriptInWebView(web_view(), rejectJs);

  message_handler().lastReceivedMessage = nil;

  ASSERT_TRUE(LoadUrl(another_url));

  [web_view() goBack];

  // Since it finished (rejected), it should NOT reload.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  EXPECT_NSEQ(nil, message_handler().lastReceivedMessage);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsConditionalGetWithEmptyUserHandleReturnsNull) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetWithUserHandleUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request with userHandle64 as empty string "".
  NSString* resolveJs = [NSString
      stringWithFormat:kResolveAssertionRequestWithEmptyUserHandleFormat,
                       requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  // Wait until window.credentialResult is set.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  // Verify that window.credentialResult.response.userHandle is null.
  id isNull =
      web::test::ExecuteJavaScript(web_view(), kCheckUserHandleIsNullJs);
  EXPECT_NSEQ(@YES, isNull);
}

TEST_F(
    PasskeyControllerJavaScriptTest,
    NavigatorCredentialsConditionalGetWithNonEmptyUserHandleReturnsArrayBuffer) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetWithUserHandleUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request.
  NSString* resolveJs = [NSString
      stringWithFormat:kResolveAssertionRequestWithUserHandleFormat, requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  // Wait until window.credentialResult is set.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  // Verify that window.credentialResult.response.userHandle is not null and has
  // length 1.
  id isNull =
      web::test::ExecuteJavaScript(web_view(), kCheckUserHandleIsNullJs);
  EXPECT_NSEQ(@NO, isNull);

  id byteLength =
      web::test::ExecuteJavaScript(web_view(), kCheckUserHandleByteLengthJs);
  EXPECT_NSEQ(@1, byteLength);

  id firstByte =
      web::test::ExecuteJavaScript(web_view(), kGetFirstByteOfUserHandleJs);
  EXPECT_NSEQ(@1, firstByte);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsConditionalGetUnsupportedResolvesWithNull) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  // Run script to trigger conditional get and record results.
  web::test::ExecuteJavaScriptInWebView(web_view(), kTriggerConditionalGetJs);

  // Wait for handleGetRequest to be received.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Call deferToRenderer, simulating unsupported conditional get capability.
  NSString* deferJs = [NSString
      stringWithFormat:kDeferToRendererFormat, requestId,
                       static_cast<int>(
                           PasskeyRequestParams::RequestType::kConditionalGet)];
  web::test::ExecuteJavaScriptInWebView(web_view(), deferJs);

  // Wait for promise resolution.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result =
            web::test::ExecuteJavaScript(web_view(), kCheckResultReceivedJs);
        return [result isKindOfClass:[NSNumber class]] && [result boolValue];
      }));

  // Assert that promiseResult is null (and not undefined or error).
  id promiseResult =
      web::test::ExecuteJavaScript(web_view(), kGetPromiseResultJs);
  EXPECT_NSEQ([NSNull null], promiseResult);

  id promiseError =
      web::test::ExecuteJavaScript(web_view(), kGetPromiseErrorJs);
  EXPECT_NSEQ(nil, promiseError);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsConditionalCreateUnsupportedResolvesWithNull) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  // Run script to trigger conditional create and record results.
  web::test::ExecuteJavaScriptInWebView(web_view(),
                                        kTriggerConditionalCreateJs);

  // Wait for handleCreateRequest to be received.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);
  // Empty `pubKeyCredParams` defaults to ES256 (-7) per WebAuthn Level 3.
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Call deferToRenderer, simulating unsupported conditional create capability.
  NSString* deferJs = [NSString
      stringWithFormat:kDeferToRendererFormat, requestId,
                       static_cast<int>(PasskeyRequestParams::RequestType::
                                            kConditionalCreate)];
  web::test::ExecuteJavaScriptInWebView(web_view(), deferJs);

  // Wait for promise resolution.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result =
            web::test::ExecuteJavaScript(web_view(), kCheckResultReceivedJs);
        return [result isKindOfClass:[NSNumber class]] && [result boolValue];
      }));

  // Assert that promiseResult is null (and not undefined or error).
  id promiseResult =
      web::test::ExecuteJavaScript(web_view(), kGetPromiseResultJs);
  EXPECT_NSEQ([NSNull null], promiseResult);

  id promiseError =
      web::test::ExecuteJavaScript(web_view(), kGetPromiseErrorJs);
  EXPECT_NSEQ(nil, promiseError);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateReturnsCorrectPrototype) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request with valid dummy attestation parameters.
  NSString* resolveJs =
      [NSString stringWithFormat:kResolveAttestationRequestFormat, requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  // Wait until window.credentialResult is set.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  // Verify that window.credentialResult is an instance of PublicKeyCredential.
  id isPublicKeyCredential = web::test::ExecuteJavaScript(
      web_view(), kCheckCredentialResultInstanceOfPublicKeyCredentialJs);
  EXPECT_NSEQ(@YES, isPublicKeyCredential);

  // Verify that window.credentialResult.response is an instance of
  // AuthenticatorAttestationResponse.
  id isAttestationResponse = web::test::ExecuteJavaScript(
      web_view(), kCheckResponseInstanceOfAuthenticatorAttestationResponseJs);
  EXPECT_NSEQ(@YES, isAttestationResponse);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalGetReturnsCorrectPrototype) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetWithResultUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleGetRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request with valid dummy assertion parameters.
  NSString* resolveJs =
      [NSString stringWithFormat:kResolveAssertionRequestFormat, requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  // Wait until window.credentialResult is set.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  // Verify that window.credentialResult is an instance of PublicKeyCredential.
  id isPublicKeyCredential = web::test::ExecuteJavaScript(
      web_view(), kCheckCredentialResultInstanceOfPublicKeyCredentialJs);
  EXPECT_NSEQ(@YES, isPublicKeyCredential);

  // Verify that window.credentialResult.response is an instance of
  // AuthenticatorAssertionResponse.
  id isAssertionResponse = web::test::ExecuteJavaScript(
      web_view(), kCheckResponseInstanceOfAuthenticatorAssertionResponseJs);
  EXPECT_NSEQ(@YES, isAssertionResponse);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateWithEmptyPublicKeyReturnsNull) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request with publicKeySpkiDer64 as empty string "".
  NSString* resolveJs = [NSString
      stringWithFormat:kResolveAttestationRequestWithEmptyPublicKeyFormat,
                       requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  // Wait until window.credentialResult is set.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  // Verify that window.credentialResult.response.getPublicKey() is null.
  id isNull = web::test::ExecuteJavaScript(web_view(), kCheckPublicKeyIsNullJs);
  EXPECT_NSEQ(@YES, isNull);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateWithNonEmptyPublicKeyReturnsArrayBuffer) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kHandleCreateRequestEvent, body[kEventKey]);

  NSString* requestId = body[kRequestIdKey];
  ASSERT_TRUE(requestId != nil);

  // Resolve the request.
  NSString* resolveJs =
      [NSString stringWithFormat:kResolveAttestationRequestWithPublicKeyFormat,
                                 requestId];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolveJs);

  // Wait until window.credentialResult is set.
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        id result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  // Verify that window.credentialResult.response.getPublicKey() is not null and
  // has length 1.
  id isNull = web::test::ExecuteJavaScript(web_view(), kCheckPublicKeyIsNullJs);
  EXPECT_NSEQ(@NO, isNull);

  id byteLength =
      web::test::ExecuteJavaScript(web_view(), kCheckPublicKeyByteLengthJs);
  EXPECT_NSEQ(@1, byteLength);

  id firstByte =
      web::test::ExecuteJavaScript(web_view(), kGetFirstByteOfPublicKeyJs);
  EXPECT_NSEQ(@1, firstByte);
}

TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateReturnsResolvedPublicKeyAlgorithm) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  ASSERT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);

  NSString* request_id = body[kRequestIdKey];
  ASSERT_TRUE(request_id != nil);

  NSString* resolve_js =
      [NSString stringWithFormat:kResolveAttestationRequestWithAlgorithmFormat,
                                 request_id, -35];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolve_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        NSObject* result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result isKindOfClass:[NSNumber class]] &&
               static_cast<NSNumber*>(result).boolValue;
      }));

  NSObject* public_key_algorithm =
      web::test::ExecuteJavaScript(web_view(), kGetPublicKeyAlgorithmJs);
  EXPECT_NSEQ(public_key_algorithm, @(-35));

  NSObject* to_json_public_key_algorithm =
      web::test::ExecuteJavaScript(web_view(), kGetToJsonPublicKeyAlgorithmJs);
  EXPECT_NSEQ(to_json_public_key_algorithm, @(-35));
}

TEST_F(PasskeyControllerJavaScriptTest,
       PassthroughNullAttachment_RegistrationSucceeds) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);

  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        if (message_handler().lastReceivedMessage == nil) {
          return NO;
        }
        NSDictionary* body = message_handler().lastReceivedMessage.body;
        return [body[kEventKey] isEqualToString:@"logCreateResolved"];
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(@"logCreateResolved", body[kEventKey]);
  EXPECT_NSEQ(@NO, body[@"isGpm"]);
}

TEST_F(PasskeyControllerJavaScriptTest,
       PassthroughNullAttachment_AssertionSucceeds) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetWithResultUrl);

  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        if (message_handler().lastReceivedMessage == nil) {
          return NO;
        }
        NSDictionary* body = message_handler().lastReceivedMessage.body;
        return [body[kEventKey] isEqualToString:@"logGetResolved"];
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(@"logGetResolved", body[kEventKey]);
  EXPECT_NSEQ(@"credential_id", body[@"credentialId"]);
  EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
}

// Tests that deferring a modal get() request back to WebKit passthrough does
// not emit a duplicate logGetRequest event.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalGetDeferPassthroughNullAttachmentNoDoubleLog) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetWithResultUrl);
  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* handle_body = message_handler().lastReceivedMessage.body;
  ASSERT_NSEQ(kHandleGetRequestEvent, handle_body[kEventKey]);
  NSString* request_id = handle_body[kRequestIdKey];
  ASSERT_TRUE(request_id != nil);

  [message_handler().receivedMessages removeAllObjects];
  message_handler().lastReceivedMessage = nil;

  NSString* defer_js = [NSString
      stringWithFormat:kDeferToRendererFormat, request_id,
                       static_cast<int>(
                           PasskeyRequestParams::RequestType::kModal)];
  web::test::ExecuteJavaScriptInWebView(web_view(), defer_js);

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        for (WKScriptMessage* msg in message_handler().receivedMessages) {
          if ([msg.body[kEventKey] isEqualToString:@"logGetResolved"]) {
            return YES;
          }
        }
        return NO;
      }));

  bool saw_log_get_request = false;
  bool saw_log_get_resolved = false;
  for (WKScriptMessage* msg in message_handler().receivedMessages) {
    NSDictionary* body = msg.body;
    if ([body[kEventKey] isEqualToString:kLogGetRequestEvent]) {
      saw_log_get_request = true;
    } else if ([body[kEventKey] isEqualToString:@"logGetResolved"]) {
      saw_log_get_resolved = true;
      EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
    }
  }
  EXPECT_FALSE(saw_log_get_request);
  EXPECT_TRUE(saw_log_get_resolved);
}

// Tests that deferring a modal create() request back to WebKit passthrough
// does not emit a duplicate logCreateRequest event.
TEST_F(
    PasskeyControllerJavaScriptTest,
    NavigatorCredentialsModalCreateDeferPassthroughNullAttachmentNoDoubleLog) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);
  ASSERT_TRUE(LoadUrl(create_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* handle_body = message_handler().lastReceivedMessage.body;
  ASSERT_NSEQ(kHandleCreateRequestEvent, handle_body[kEventKey]);
  NSString* request_id = handle_body[kRequestIdKey];
  ASSERT_TRUE(request_id != nil);

  [message_handler().receivedMessages removeAllObjects];
  message_handler().lastReceivedMessage = nil;

  NSString* defer_js = [NSString
      stringWithFormat:kDeferToRendererFormat, request_id,
                       static_cast<int>(
                           PasskeyRequestParams::RequestType::kModal)];
  web::test::ExecuteJavaScriptInWebView(web_view(), defer_js);

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        for (WKScriptMessage* msg in message_handler().receivedMessages) {
          if ([msg.body[kEventKey] isEqualToString:@"logCreateResolved"]) {
            return YES;
          }
        }
        return NO;
      }));

  bool saw_log_create_request = false;
  bool saw_log_create_resolved = false;
  for (WKScriptMessage* msg in message_handler().receivedMessages) {
    NSDictionary* body = msg.body;
    if ([body[kEventKey] isEqualToString:kLogCreateRequestEvent]) {
      saw_log_create_request = true;
    } else if ([body[kEventKey] isEqualToString:@"logCreateResolved"]) {
      saw_log_create_resolved = true;
      EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
    }
  }
  EXPECT_FALSE(saw_log_create_request);
  EXPECT_TRUE(saw_log_create_resolved);
}

// Tests that when WebKit's concurrent passthrough wins a conditional get(),
// passkey_controller sends 'cleanupRequest' instead of 'cancelRequest' and
// tags 'logGetResolved' with isConditional=true.
TEST_F(
    PasskeyControllerJavaScriptTest,
    NavigatorCredentialsConditionalGetPassthroughNullAttachmentSendsCleanup) {
  GURL get_url = server().GetURL(kNavigatorCredentialsConditionalGetUrl);
  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        bool saw_resolved = false;
        bool saw_cleanup = false;
        for (WKScriptMessage* msg in message_handler().receivedMessages) {
          NSString* event = msg.body[kEventKey];
          if ([event isEqualToString:@"logGetResolved"]) {
            saw_resolved = true;
          } else if ([event isEqualToString:kCleanupRequestEvent]) {
            saw_cleanup = true;
          }
        }
        return saw_resolved && saw_cleanup;
      }));

  bool saw_cancel = false;
  bool saw_log_get_request = false;
  for (WKScriptMessage* msg in message_handler().receivedMessages) {
    NSDictionary* body = msg.body;
    NSString* event = body[kEventKey];
    if ([event isEqualToString:kCancelRequestEvent]) {
      saw_cancel = true;
    } else if ([event isEqualToString:kLogGetRequestEvent]) {
      saw_log_get_request = true;
    } else if ([event isEqualToString:@"logGetResolved"] ||
               [event isEqualToString:kCleanupRequestEvent]) {
      EXPECT_NSEQ(@YES, body[kIsConditionalKey]);
    }
  }
  EXPECT_FALSE(saw_cancel);
  EXPECT_FALSE(saw_log_get_request);
}

// Tests that aborting a modal get() via AbortSignal sends 'cancelRequest' with
// isConditional=false.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalGetAbortSignalSendsCancelRequest) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  NSString* abort_js = @"window.abortController = new AbortController();"
                       @"navigator.credentials.get({"
                       @"  signal: window.abortController.signal,"
                       @"  publicKey: { challenge: new ArrayBuffer(0) }"
                       @"}).catch(() => {});";
  web::test::ExecuteJavaScriptInWebView(web_view(), abort_js);

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  ASSERT_NSEQ(kHandleGetRequestEvent,
              message_handler().lastReceivedMessage.body[kEventKey]);

  web::test::ExecuteJavaScriptInWebView(web_view(),
                                        @"window.abortController.abort();");

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return [message_handler().lastReceivedMessage.body[kEventKey]
            isEqualToString:kCancelRequestEvent];
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kCancelRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(@NO, body[kIsConditionalKey]);
}

// Tests that in Control (conditional flag disabled), conditional get()
// passthrough tags logGetRequest with isConditional=true.
// Note: test name intentionally omits "Conditional" so the fixture keeps
// kIOSPasskeyConditionalLoginWithShim disabled.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsAutofillGetControlLogsMediationFlag) {
  GURL get_url = server().GetURL(kNavigatorCredentialsConditionalGetUrl);
  ASSERT_TRUE(LoadUrl(get_url));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(kLogGetRequestEvent, body[kEventKey]);
  EXPECT_NSEQ(@YES, body[kIsConditionalKey]);
}

// Tests that `deferToRenderer` for `kConditionalCreate` resolves with `null`
// when WebKit supports `isConditionalMediationAvailable()` (`conditionalGet`)
// but `getClientCapabilities().conditionalCreate` is `false`.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsConditionalCreateOnlyGetAvailableResolvesWithNull) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  web::test::ExecuteJavaScriptInWebView(web_view(),
                                        kTriggerConditionalCreateJs);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  ASSERT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);

  NSString* request_id = body[kRequestIdKey];
  ASSERT_TRUE(request_id != nil);

  NSString* defer_js = [NSString
      stringWithFormat:kDeferToRendererFormat, request_id,
                       static_cast<int>(PasskeyRequestParams::RequestType::
                                            kConditionalCreate)];
  web::test::ExecuteJavaScriptInWebView(web_view(), defer_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        NSObject* result =
            web::test::ExecuteJavaScript(web_view(), kCheckResultReceivedJs);
        return [result isKindOfClass:[NSNumber class]] &&
               [(NSNumber*)result boolValue];
      }));

  NSObject* promise_result =
      web::test::ExecuteJavaScript(web_view(), kGetPromiseResultJs);
  EXPECT_NSEQ(promise_result, [NSNull null]);

  NSObject* promise_error =
      web::test::ExecuteJavaScript(web_view(), kGetPromiseErrorJs);
  EXPECT_NSEQ(promise_error, nil);
}

// Tests that a modal `create()` request with
// `authenticatorSelection.authenticatorAttachment` set to `'cross-platform'`
// passes through to WebKit instead of being handled by the browser shim.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateCrossPlatformAttachmentPassthrough) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  NSString* create_js =
      @"navigator.credentials.create({"
      @"  publicKey: {"
      @"    challenge: new ArrayBuffer(1),"
      @"    rp: { id: '127.0.0.1', name: 'Test' },"
      @"    user: { id: new ArrayBuffer(1), name: 'u', displayName: 'U' },"
      @"    authenticatorSelection: { authenticatorAttachment: "
      @"'cross-platform' }"
      @"  }"
      @"}).catch(() => {});";
  web::test::ExecuteJavaScriptInWebView(web_view(), create_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(body[kEventKey], kLogCreateRequestEvent);
  EXPECT_NSEQ(body[kIsConditionalKey], @NO);
}

// Tests that a modal `create()` request with
// `authenticatorSelection.authenticatorAttachment` set to `'platform'` is
// handled by the browser shim.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreatePlatformAttachmentHandled) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  NSString* create_js =
      @"navigator.credentials.create({"
      @"  publicKey: {"
      @"    challenge: new ArrayBuffer(1),"
      @"    rp: { id: '127.0.0.1', name: 'Test' },"
      @"    user: { id: new ArrayBuffer(1), name: 'u', displayName: 'U' },"
      @"    authenticatorSelection: { authenticatorAttachment: 'platform' }"
      @"  }"
      @"}).catch(() => {});";
  web::test::ExecuteJavaScriptInWebView(web_view(), create_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
}

// Tests that a modal `create()` request with an unknown
// `authenticatorSelection.authenticatorAttachment` value is treated as
// allowing platform authenticators and handled by the browser shim.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateUnknownAttachmentHandled) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  NSString* create_js =
      @"navigator.credentials.create({"
      @"  publicKey: {"
      @"    challenge: new ArrayBuffer(1),"
      @"    rp: { id: '127.0.0.1', name: 'Test' },"
      @"    user: { id: new ArrayBuffer(1), name: 'u', displayName: 'U' },"
      @"    authenticatorSelection: { authenticatorAttachment: 'unknown' }"
      @"  }"
      @"}).catch(() => {});";
  web::test::ExecuteJavaScriptInWebView(web_view(), create_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
}

// Tests that a conditional `create()` request with
// `authenticatorSelection.authenticatorAttachment` set to `'cross-platform'`
// passes through to WebKit instead of being handled by the browser shim.
TEST_F(
    PasskeyControllerJavaScriptTest,
    NavigatorCredentialsConditionalCreateCrossPlatformAttachmentPassthrough) {
  GURL another_url = server().GetURL(kAnotherPageUrl);
  ASSERT_TRUE(LoadUrl(another_url));

  NSString* create_js =
      @"navigator.credentials.create({"
      @"  mediation: 'conditional',"
      @"  publicKey: {"
      @"    challenge: new ArrayBuffer(1),"
      @"    rp: { id: '127.0.0.1', name: 'Test' },"
      @"    user: { id: new ArrayBuffer(1), name: 'u', displayName: 'U' },"
      @"    authenticatorSelection: { authenticatorAttachment: "
      @"'cross-platform' }"
      @"  }"
      @"}).catch(() => {});";
  web::test::ExecuteJavaScriptInWebView(web_view(), create_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));

  NSDictionary* body = message_handler().lastReceivedMessage.body;
  EXPECT_NSEQ(body[kEventKey], kLogCreateRequestEvent);
  EXPECT_NSEQ(body[kIsConditionalKey], @YES);
}

// Tests that `resolveAttestationRequest` UTF-8 encodes `clientDataJSON` rather
// than truncating UTF-16 code units.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalCreateUtf8EncodesClientDataJson) {
  GURL create_url = server().GetURL(kNavigatorCredentialsCreateWithResultUrl);
  ASSERT_TRUE(LoadUrl(create_url));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  ASSERT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
  NSString* request_id = body[kRequestIdKey];
  ASSERT_TRUE(request_id != nil);

  // `{"v":"\u20ac"}` encodes to 11 UTF-8 bytes (`\u20ac` -> 0xe2 0x82 0xac).
  NSString* resolve_js = [NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passkey').getFunction('"
                       @"resolveAttestationRequest')('%@', 'AQ', 'AQ==', "
                       @"'AQ==', 'AQ==', -7, '{\"v\":\"\\u20ac\"}', {})",
                       request_id];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolve_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        NSNumber* result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  NSNumber* byte_length = web::test::ExecuteJavaScript(
      web_view(),
      @"window.credentialResult.response.clientDataJSON.byteLength");
  EXPECT_NSEQ(byte_length, @11);

  NSString* decoded = web::test::ExecuteJavaScript(
      web_view(), @"new TextDecoder('utf-8', {fatal: true}).decode("
                  @"window.credentialResult.response.clientDataJSON)");
  EXPECT_NSEQ(decoded, @"{\"v\":\"\u20ac\"}");
}

// Tests that `resolveAssertionRequest` UTF-8 encodes `clientDataJSON` rather
// than truncating UTF-16 code units.
TEST_F(PasskeyControllerJavaScriptTest,
       NavigatorCredentialsModalGetUtf8EncodesClientDataJson) {
  GURL get_url = server().GetURL(kNavigatorCredentialsGetWithResultUrl);
  ASSERT_TRUE(LoadUrl(get_url));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return message_handler().lastReceivedMessage != nil;
      }));
  NSDictionary* body = message_handler().lastReceivedMessage.body;
  ASSERT_NSEQ(body[kEventKey], kHandleGetRequestEvent);
  NSString* request_id = body[kRequestIdKey];
  ASSERT_TRUE(request_id != nil);

  NSString* resolve_js = [NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passkey').getFunction('"
                       @"resolveAssertionRequest')('%@', 'AQ', 'AQ==', 'AQ==', "
                       @"'AQ==', '{\"v\":\"\\u20ac\"}', {})",
                       request_id];
  web::test::ExecuteJavaScriptInWebView(web_view(), resolve_js);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        NSNumber* result = web::test::ExecuteJavaScript(
            web_view(), kCheckCredentialResultDefinedJs);
        return [result boolValue];
      }));

  NSNumber* byte_length = web::test::ExecuteJavaScript(
      web_view(),
      @"window.credentialResult.response.clientDataJSON.byteLength");
  EXPECT_NSEQ(byte_length, @11);

  NSString* decoded = web::test::ExecuteJavaScript(
      web_view(), @"new TextDecoder('utf-8', {fatal: true}).decode("
                  @"window.credentialResult.response.clientDataJSON)");
  EXPECT_NSEQ(decoded, @"{\"v\":\"\u20ac\"}");
}

// Fixture enabling both P-384 creation and assertion flags.
class PasskeyControllerJavaScriptP384Test
    : public PasskeyControllerJavaScriptTest {
 protected:
  void ConfigureFeatures(
      std::vector<base::test::FeatureRef>& enabled_features,
      std::vector<base::test::FeatureRef>& disabled_features) override {
    enabled_features.push_back(device::kWebAuthnGpmPasskeysP384Create);
    enabled_features.push_back(device::kWebAuthnGpmPasskeysP384Assert);
  }
};

// Fixture enabling P-384 assertion while disabling P-384 creation.
class PasskeyControllerJavaScriptP384CreateDisabledTest
    : public PasskeyControllerJavaScriptTest {
 protected:
  void ConfigureFeatures(
      std::vector<base::test::FeatureRef>& enabled_features,
      std::vector<base::test::FeatureRef>& disabled_features) override {
    enabled_features.push_back(device::kWebAuthnGpmPasskeysP384Assert);
    disabled_features.push_back(device::kWebAuthnGpmPasskeysP384Create);
  }
};

// Fixture enabling P-384 creation while disabling P-384 assertion.
class PasskeyControllerJavaScriptP384AssertDisabledTest
    : public PasskeyControllerJavaScriptTest {
 protected:
  void ConfigureFeatures(
      std::vector<base::test::FeatureRef>& enabled_features,
      std::vector<base::test::FeatureRef>& disabled_features) override {
    enabled_features.push_back(device::kWebAuthnGpmPasskeysP384Create);
    disabled_features.push_back(device::kWebAuthnGpmPasskeysP384Assert);
  }
};

// Tests that an ES384-only modal create request is handled when P-384 creation
// is enabled.
TEST_F(PasskeyControllerJavaScriptP384Test,
       NavigatorCredentialsModalCreateEs384OnlySupported) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'public-key', alg: -35 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-35));
}

// Tests that modal passkey creation selects the first supported algorithm in
// relying-party preference order when ES384 precedes ES256.
TEST_F(PasskeyControllerJavaScriptP384Test,
       NavigatorCredentialsModalCreateEs384ThenEs256SelectsEs384) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'public-key', alg: -35 }, { type: 'public-key', alg: -7 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-35));
}

// Tests that modal passkey creation selects the first supported algorithm in
// relying-party preference order when ES256 precedes ES384.
TEST_F(PasskeyControllerJavaScriptP384Test,
       NavigatorCredentialsModalCreateEs256ThenEs384SelectsEs256) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'public-key', alg: -7 }, { type: 'public-key', alg: -35 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));
}

// Tests that non-public-key ES384 entries in `pubKeyCredParams` are ignored.
TEST_F(PasskeyControllerJavaScriptP384Test,
       NavigatorCredentialsModalCreateIgnoresNonPublicKeyEs384) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'other', alg: -35 }, { type: 'public-key', alg: -7 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));
}

// Tests that an ES384-only modal create request passes through to WebKit when
// `kWebAuthnGpmPasskeysP384Create` is disabled.
TEST_F(PasskeyControllerJavaScriptP384CreateDisabledTest,
       NavigatorCredentialsModalCreateEs384OnlyDeferredWhenDisabled) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'public-key', alg: -35 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kLogCreateRequestEvent);
}

// Tests that modal passkey creation requesting ES384 then ES256 falls back to
// ES256 when `kWebAuthnGpmPasskeysP384Create` is disabled.
TEST_F(PasskeyControllerJavaScriptP384CreateDisabledTest,
       NavigatorCredentialsModalCreateEs384FallsBackToEs256WhenDisabled) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'public-key', alg: -35 }, { type: 'public-key', alg: -7 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kHandleCreateRequestEvent);
  EXPECT_NSEQ(body[kAlgorithmKey], @(-7));
}

// Tests that an ES384-only modal create request passes through to WebKit when
// `kWebAuthnGpmPasskeysP384Assert` is disabled even if creation is enabled.
TEST_F(PasskeyControllerJavaScriptP384AssertDisabledTest,
       NavigatorCredentialsModalCreateEs384OnlyDeferredWhenAssertDisabled) {
  NSDictionary* body = TriggerModalCreateAndWaitForMessage(
      @"[{ type: 'public-key', alg: -35 }]");
  ASSERT_TRUE(body);
  EXPECT_NSEQ(body[kEventKey], kLogCreateRequestEvent);
}

}  // namespace webauthn
