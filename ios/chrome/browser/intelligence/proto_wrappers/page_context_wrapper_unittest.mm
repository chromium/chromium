// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"

#import <CoreGraphics/CoreGraphics.h>
#import <UIKit/UIKit.h>
#import <stddef.h>

#import <array>
#import <cmath>
#import <limits>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/apple/scoped_cftyperef.h"
#import "base/base64.h"
#import "base/containers/extend.h"
#import "base/containers/span.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/callback_helpers.h"
#import "base/no_destructor.h"
#import "base/numerics/safe_conversions.h"
#import "base/run_loop.h"
#import "base/strings/strcat.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_split.h"
#import "base/strings/string_util.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/single_thread_task_runner.h"
#import "base/test/gtest_util.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/test/test_timeouts.h"
#import "base/test/values_test_util.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/foundations/test_autofill_client.h"
#import "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#import "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_agent.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/browser/test_autofill_manager_injector.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/form_util/autofill_form_features_java_script_feature.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/autofill/ios/form_util/form_handlers_java_script_feature.h"
#import "components/autofill/ios/form_util/remote_frame_registration_java_script_feature.h"
#import "components/optimization_guide/core/optimization_guide_features.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/prefs/testing_pref_service.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/annotated_page_content_extraction_utils.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/frame_grafter.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_utils.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_test_java_script_feature.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_test_utils.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/snapshots/model/model_swift.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/testing/embedded_test_server_handlers.h"
#import "ios/web/common/features.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/content_type_util.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/java_script_feature.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/test/web_view_interaction_test_util.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_response.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/origin.h"
#import "url/url_constants.h"

// TODO(crbug.com/458081684): Move away from all autofill dependencies once
// the migration in ios/web is done for frame registration.

// TODO(crbug.com/475577435): Extend test coverage for Rich Extraction.

@interface PageContextWrapper (Testing)
- (void)encodeImageAndSetTabScreenshotForTesting:(UIImage*)image;
- (void)setBoxesToRedactForTesting:(const std::vector<CGRect>&)boxes;
- (const std::vector<CGRect>&)boxesToRedactForTesting;
- (optimization_guide::proto::PageContext*)pageContextForTesting;
- (optimization_guide::proto::AnnotatedPageContent*)rootAPCNodeForTesting;
- (FrameGrafter&)grafterForTesting;
- (BOOL)shouldRedactDecisionForScreenshot:
    (optimization_guide::proto::RedactionDecision)decision;
- (void)populateForRichExtractionWithValue:(const base::DictValue&)value
                            securityOrigin:(const url::Origin&)securityOrigin
                               isMainFrame:(BOOL)isMainFrame
                           localFrameToken:
                               (std::optional<autofill::LocalFrameToken>)
                                   localFrameToken;
- (CGRect)visibleWebViewportRectForTesting;
- (void)updateSnapshotWithCallback:(void (^)(UIImage*))callback;
@end

// Lightweight test doubles for CRWWebViewScrollViewProxy and CRWWebViewProxy to
// verify viewport insetting logic without full WebState realization.
@interface FakeCRWWebViewScrollViewProxy : CRWWebViewScrollViewProxy
@property(nonatomic, assign) UIEdgeInsets testContentInset;
@property(nonatomic, assign) CGFloat testZoomScale;
@end

@implementation FakeCRWWebViewScrollViewProxy
- (instancetype)init {
  self = [super init];
  if (self) {
    _testZoomScale = 1.0;
  }

  return self;
}

- (UIEdgeInsets)adjustedContentInset {
  return _testContentInset;
}

- (CGFloat)zoomScale {
  return self.testZoomScale;
}
@end

@interface FakeCRWWebViewProxy : NSObject
@property(nonatomic, strong) CRWWebViewScrollViewProxy* scrollViewProxy;
@end

@implementation FakeCRWWebViewProxy
@end

namespace {

using ui::test::uiimage_utils::UIImageWithSizeAndSolidColor;

const char kMainPagePath[] = "/main.html";

// Verifies that `node`'s children are text nodes matching `expected` in order.
void ExpectTextChildren(const optimization_guide::proto::ContentNode& node,
                        const std::vector<std::string>& expected,
                        const char* label) {
  SCOPED_TRACE(label);
  ASSERT_EQ(node.children_nodes_size(), static_cast<int>(expected.size()));
  int i = 0;
  for (const std::string& text : expected) {
    const auto& attrs = node.children_nodes(i++).content_attributes();
    EXPECT_EQ(attrs.attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
    EXPECT_EQ(attrs.text_data().text_content(), text);
  }
}

// Verifies `TextStyle.preserves_whitespace` presence and value on `node`.
// The field is omitted (not explicitly set to false) when `expected` is false.
void ExpectPreservesWhitespace(
    const optimization_guide::proto::ContentNode& node,
    bool expected,
    const char* label) {
  SCOPED_TRACE(label);
  const auto& style = node.content_attributes().text_data().text_style();
  EXPECT_EQ(style.has_preserves_whitespace(), expected);
  EXPECT_EQ(style.preserves_whitespace(), expected);
}

// Encodes `image` as a base64 PNG string matching `PageContext.tab_screenshot`.
std::string EncodeScreenshot(UIImage* image) {
  return base::SysNSStringToUTF8(
      [UIImagePNGRepresentation(image) base64EncodedStringWithOptions:0]);
}

// Decodes the base64 PNG `tab_screenshot` of `page_context`, or nil on failure.
UIImage* DecodeTabScreenshot(
    const optimization_guide::proto::PageContext& page_context) {
  std::string decoded;
  if (!base::Base64Decode(page_context.tab_screenshot(), &decoded)) {
    return nil;
  }

  return [UIImage imageWithData:[NSData dataWithBytes:decoded.data()
                                               length:decoded.size()]];
}

// Returns the RGBA8 pixel bytes of `image`. Assumes `image.CGImage` is
// non-null.
std::vector<uint8_t> GetRgbaBytes(UIImage* image) {
  CGImageRef cg_image = image.CGImage;
  const size_t width = CGImageGetWidth(cg_image);
  const size_t height = CGImageGetHeight(cg_image);
  std::vector<uint8_t> bytes(width * height * 4);
  base::apple::ScopedCFTypeRef<CGColorSpaceRef> color_space(
      CGColorSpaceCreateDeviceRGB());
  base::apple::ScopedCFTypeRef<CGContextRef> context(CGBitmapContextCreate(
      bytes.data(), width, height, 8, width * 4, color_space.get(),
      static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) |
          static_cast<uint32_t>(kCGBitmapByteOrder32Big)));
  CGContextDrawImage(context.get(), CGRectMake(0, 0, width, height), cg_image);

  return bytes;
}

// Returns the number of pixels in `image` matching `(r, g, b)` within
// `tolerance`. Assumes `image.CGImage` is non-null.
size_t CountPixelsMatchingRgb(UIImage* image,
                              int r,
                              int g,
                              int b,
                              int tolerance = 16) {
  std::vector<uint8_t> bytes = GetRgbaBytes(image);
  size_t count = 0;
  for (size_t i = 0; i < bytes.size(); i += 4) {
    const bool matches_rgb = std::abs(int{bytes[i]} - r) <= tolerance &&
                             std::abs(int{bytes[i + 1]} - g) <= tolerance &&
                             std::abs(int{bytes[i + 2]} - b) <= tolerance;
    if (matches_rgb) {
      count++;
    }
  }

  return count;
}

// Appends a redacted password form-control node with `visible_bounding_box`
// `(x, y, width, height)` to `apc`'s root node. Assumes `apc` is non-null.
void AddRedactedPasswordNode(
    optimization_guide::proto::AnnotatedPageContent* apc,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height) {
  optimization_guide::proto::ContentNode* node =
      apc->mutable_root_node()->add_children_nodes();
  optimization_guide::proto::ContentAttributes* attrs =
      node->mutable_content_attributes();
  attrs->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  attrs->mutable_form_control_data()->set_redaction_decision(
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
  optimization_guide::proto::BoundingRect* box =
      attrs->mutable_geometry()->mutable_visible_bounding_box();
  box->set_x(x);
  box->set_y(y);
  box->set_width(width);
  box->set_height(height);
}

// Expects `actual` to equal `(x, y, width, height)` scaled fail-closed by
// `zoom_scale` (`floor` on min edges, `ceil` on max edges).
void ExpectFailClosedScaledBoundingRect(
    const optimization_guide::proto::BoundingRect& actual,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    CGFloat zoom_scale) {
  const double scale{zoom_scale};
  const int32_t min_x = base::saturated_cast<int32_t>(std::floor(x * scale));
  const int32_t min_y = base::saturated_cast<int32_t>(std::floor(y * scale));
  const int32_t max_x =
      base::saturated_cast<int32_t>(std::ceil((x + width) * scale));
  const int32_t max_y =
      base::saturated_cast<int32_t>(std::ceil((y + height) * scale));
  EXPECT_EQ(actual.x(), min_x);
  EXPECT_EQ(actual.y(), min_y);
  EXPECT_EQ(actual.width(), max_x - min_x);
  EXPECT_EQ(actual.height(), max_y - min_y);
}

// Secret text shown on the victim page in cross-navigation tests.
constexpr char kVictimSecret[] = "VICTIM-SECRET-4242";

// Text shown on the attacker page in cross-navigation tests.
constexpr char kAttackerText[] = "Attacker page text";

// `PageContext` test IDs of the victim and attacker pages in cross-navigation
// tests.
constexpr char kVictimPageId[] = "victim";
constexpr char kAttackerPageId[] = "attacker";

// Extraction timeout far longer than any test wait, so that a request with a
// held snapshot only completes when the test releases it.
constexpr base::TimeDelta kNeverTimeOut = base::Minutes(10);

// Attacker page script from the bug report: uses the extraction nonce attribute
// written into the shared DOM as a "content captured, completion pending"
// signal and reacts by navigating back to the previous (victim) page. It
// matches the extraction nonce attribute
// (`data-__gCrWeb-annotatedPageContent-processed`) in lowercase because HTML
// documents lowercase attribute names set through `setAttribute`.
constexpr char kNonceTriggeredBackNavigationScript[] = R"(
<script>
  new MutationObserver((mutations, observer) => {
    if (mutations.some(
            m => m.attributeName &&
                 m.attributeName.startsWith('data-__gcrweb-') &&
                 m.attributeName.endsWith('-processed'))) {
      observer.disconnect();
      history.back();
    }
  }).observe(document.documentElement, {attributes: true, subtree: true});
</script>)";

// Corresponds to MASKED_TEXT_LENGTH in
// components/content_extraction/core/resources/
// annotated_page_content_extraction.ts.
constexpr size_t MASKED_TEXT_LENGTH = 7;

// A fake web state that can be controlled to simulate PDF generation failures
// and custom snapshots.
class FakeWebStateForFailureTest : public web::FakeWebState {
 public:
  void CreatePdf(const web::WebState::CreatePdfParams& params,
                 base::OnceCallback<void(NSData*)> callback) override {
    std::move(callback).Run(nil);
  }

  void TakeSnapshot(const CGRect rect, SnapshotCallback callback) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), snapshot_));
  }

  void SetSnapshot(UIImage* snapshot) { snapshot_ = snapshot; }

 private:
  UIImage* snapshot_ = nil;
};

// Helper to verify geometry existence and basic validity.
testing::AssertionResult VerifyGeometry(
    const optimization_guide::proto::ContentNode& node,
    bool expect_visible = true) {
  if (!node.content_attributes().geometry().has_outer_bounding_box()) {
    return testing::AssertionFailure() << "Node is missing outer bounding box.";
  }
  if (node.content_attributes().geometry().outer_bounding_box().width() <= 0) {
    return testing::AssertionFailure()
           << "Node outer bounding box width should be positive and above 0.";
  }
  if (node.content_attributes().geometry().outer_bounding_box().height() <= 0) {
    return testing::AssertionFailure()
           << "Node outer bounding box height should be positive and above 0.";
  }

  if (expect_visible) {
    if (!node.content_attributes().geometry().has_visible_bounding_box()) {
      return testing::AssertionFailure()
             << "Node is missing visible bounding box.";
    }
    if (node.content_attributes().geometry().visible_bounding_box().width() <=
        0) {
      return testing::AssertionFailure()
             << "Node visible bounding box width should be positive and above "
                "0.";
    }
    if (node.content_attributes().geometry().visible_bounding_box().height() <=
        0) {
      return testing::AssertionFailure()
             << "Node visible bounding box height should be positive and "
                "above 0.";
    }
  }

  return testing::AssertionSuccess();
}

void AppendAnnotatedText(const optimization_guide::proto::ContentNode& node,
                         std::vector<std::string>& texts) {
  if (node.content_attributes().attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT) {
    texts.push_back(node.content_attributes().text_data().text_content());
  }
  for (const auto& child : node.children_nodes()) {
    AppendAnnotatedText(child, texts);
  }
}

void AppendNodesWithCssPosition(
    const optimization_guide::proto::ContentNode& node,
    optimization_guide::proto::CssPosition target_position,
    std::vector<const optimization_guide::proto::ContentNode*>*
        matching_nodes) {
  if (node.has_content_attributes() &&
      node.content_attributes().has_geometry() &&
      node.content_attributes().geometry().has_css_position() &&
      node.content_attributes().geometry().css_position() == target_position) {
    matching_nodes->push_back(&node);
  }
  for (const auto& child : node.children_nodes()) {
    AppendNodesWithCssPosition(child, target_position, matching_nodes);
  }
}

// Collects the descendants of `root_node` with `target_position`. The root node
// itself is skipped: it stands for the viewport and, like Blink's `LayoutView`,
// is always absolute.
void FindNodesWithCssPosition(
    const optimization_guide::proto::ContentNode& root_node,
    optimization_guide::proto::CssPosition target_position,
    std::vector<const optimization_guide::proto::ContentNode*>*
        matching_nodes) {
  for (const auto& child : root_node.children_nodes()) {
    AppendNodesWithCssPosition(child, target_position, matching_nodes);
  }
}

// Returns the first node in the subtree rooted at `node` that has form control
// data, or `nullptr` if there is none.
const optimization_guide::proto::ContentNode* FindFirstFormControlNode(
    const optimization_guide::proto::ContentNode& node) {
  if (node.content_attributes().has_form_control_data()) {
    return &node;
  }
  for (const optimization_guide::proto::ContentNode& child :
       node.children_nodes()) {
    if (const optimization_guide::proto::ContentNode* found =
            FindFirstFormControlNode(child)) {
      return found;
    }
  }
  return nullptr;
}

}  // namespace

// A `PageContextWrapper` that holds its snapshot capture without invoking the
// callback, letting tests keep an async extraction task pending
// deterministically.
@interface SnapshotHoldingPageContextWrapper : PageContextWrapper
// Whether a snapshot capture is currently being held.
@property(nonatomic, readonly, getter=isSnapshotHeld) BOOL snapshotHeld;
// Completes the held snapshot capture with a 1x1 image.
- (void)releaseHeldSnapshot;
@end

@implementation SnapshotHoldingPageContextWrapper {
  void (^_heldSnapshotCallback)(UIImage*);
}

- (BOOL)isSnapshotHeld {
  return _heldSnapshotCallback != nil;
}

- (void)updateSnapshotWithCallback:(void (^)(UIImage*))callback {
  _heldSnapshotCallback = callback;
}

- (void)releaseHeldSnapshot {
  CHECK(_heldSnapshotCallback);
  void (^callback)(UIImage*) = _heldSnapshotCallback;
  _heldSnapshotCallback = nil;
  callback(UIImageWithSizeAndSolidColor({1, 1}, UIColor.blackColor));
}
@end

// Version of AutofillManager that caches the FormData it receives so we can
// examine them. The public API deals with FormStructure, the post-parsing
// data structure, but we want to intercept the FormData and ensure we're
// providing the right inputs to the parsing process.
class TestAutofillManager : public autofill::TestBrowserAutofillManager {
 public:
  explicit TestAutofillManager(autofill::AutofillDriverIOS* driver)
      : autofill::TestBrowserAutofillManager(driver) {}

  [[nodiscard]] testing::AssertionResult WaitForFormsSeen(
      int min_num_awaited_calls) {
    return forms_seen_waiter_.Wait(min_num_awaited_calls);
  }

  void OnFormsSeen(
      std::vector<autofill::FormData> updated_forms,
      std::vector<autofill::FormGlobalId> removed_forms,
      autofill::AutofillManager::RendererEventPassKey pass_key) override {
    base::Extend(seen_forms_, updated_forms);
    autofill::BrowserAutofillManager::OnFormsSeen(
        std::move(updated_forms), std::move(removed_forms), pass_key);
  }

  const std::vector<autofill::FormData>& seen_forms() { return seen_forms_; }

  void ResetTestState() { seen_forms_.clear(); }

 private:
  std::vector<autofill::FormData> seen_forms_;

  autofill::TestAutofillManagerWaiter forms_seen_waiter_{
      *this,
      {autofill::AutofillManagerEvent::kFormsSeen}};
};

// Test fixture to test the PageContextWrapper.
class PageContextWrapperTest : public PlatformTest {
 protected:
  PageContextWrapperTest()
      : PageContextWrapperTest(
            base::test::TaskEnvironment::TimeSource::DEFAULT) {}
  explicit PageContextWrapperTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : task_environment_(time_source),
        web_client_(std::make_unique<web::FakeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();

    // Set up standard Chrome Autofill preferences.
    prefs_ = autofill::test::PrefServiceForTesting();
    feature_list_.InitAndEnableFeature(kPageActionMenu);

    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    TestProfileIOS::Builder builder;
    ConfigureProfileBuilder(builder);
    profile_ = std::move(builder).Build(temp_dir_.GetPath());

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView().frame = CGRectMake(0, 0, 100, 100);
    UIViewController* root_view_controller = [[UIViewController alloc] init];
    root_view_controller.view = web_state_->GetView();
    scoped_window_.Get().rootViewController = root_view_controller;
    web_state_->WasShown();
    web_state_->SetKeepRenderProcessAlive(true);

    GetWebClient()->SetJavaScriptFeatures({
        extractor_feature(),
        PageContextWrapperTestJavaScriptFeature::GetInstance(),
        autofill::AutofillFormFeaturesJavaScriptFeature::GetInstance(),
        autofill::AutofillJavaScriptFeature::GetInstance(),
        autofill::FormHandlersJavaScriptFeature::GetInstance(),
    });

    // We need an AutofillAgent to exist or else the form will never get parsed.
    autofill_agent_ =
        [[AutofillAgent alloc] initWithPrefService:prefs_.get()
                                          webState:web_state_.get()];

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        web_state_.get(), autofill_agent_);

    autofill_manager_injector_ = std::make_unique<
        autofill::TestAutofillManagerInjectorIOS<TestAutofillManager>>(
        web_state_.get());

    // Set up the fake WebState used for testing failure and snapshot scenarios.
    fake_web_state_ = std::make_unique<FakeWebStateForFailureTest>();
    fake_web_state_->SetVisibleURL(GURL("http://example.com/"));
    fake_web_state_->SetContentsMimeType("text/html");
    SnapshotTabHelper::CreateForWebState(fake_web_state_.get());
    SetCachedSnapshot(nil);

    // Set fake web frames managers for both content worlds because
    // `ChildFrameRegistrar` unconditionally observes both worlds, while keeping
    // them empty to simulate missing frames for APC/InnerText failure tests.
    for (web::ContentWorld world : {web::ContentWorld::kIsolatedWorld,
                                    web::ContentWorld::kPageContentWorld}) {
      auto fake_frames_manager = std::make_unique<web::FakeWebFramesManager>();
      static_cast<web::FakeWebState*>(fake_web_state_.get())
          ->SetWebFramesManager(world, std::move(fake_frames_manager));
    }

    // Initialize the helper with the servers.
    page_helper_ = std::make_unique<PageContext>(
        &test_server_, &xorigin_test_server_, &xorigin_test_server_b_,
        &xorigin_test_server_c_);
  }

  // Configures `fake_web_state()`'s `SnapshotTabHelper` storage to
  // asynchronously return `cached_snapshot`.
  void SetCachedSnapshot(UIImage* cached_snapshot) {
    id<SnapshotStorage> storage = OCMProtocolMock(@protocol(SnapshotStorage));
    OCMStub([storage
        retrieveImageWithSnapshotID:[OCMArg any]
                       snapshotKind:SnapshotKindColor
                         completion:[OCMArg checkWithBlock:^BOOL(
                                                void (^completion)(UIImage*)) {
                           base::SequencedTaskRunner::GetCurrentDefault()
                               ->PostTask(
                                   FROM_HERE,
                                   base::BindOnce(completion, cached_snapshot));
                           return YES;
                         }]]);
    SnapshotTabHelper::FromWebState(fake_web_state())
        ->SetSnapshotStorage(storage);
  }

  // Runs `PageContextWrapper` with `shouldGetSnapshot` enabled and the given
  // `policy`.
  PageContextWrapperCallbackResponse RunSnapshotWithCachePolicy(
      web::WebState* web_state,
      PageContextWrapperConfig::SnapshotCachePolicy policy =
          PageContextWrapperConfig::SnapshotCachePolicy::
              kCaptureWhenVisibleOrUncached) {
    return RunPageContextWrapperWithConfig(web_state,
                                           PageContextWrapperConfigBuilder()
                                               .SetSnapshotCachePolicy(policy)
                                               .Build(),
                                           ^(PageContextWrapper* wrapper) {
                                             wrapper.shouldGetSnapshot = YES;
                                           });
  }

  // Returns a rich actionable config with `allow_pdf_apc` enabled.
  PageContextWrapperConfig PdfApcConfig() const {
    return PageContextWrapperConfigBuilder()
        .SetDefaultRichExtraction(true)
        .SetUseRichExtractionWithActionable(true)
        .SetAllowPdfApc(true)
        .Build();
  }

  // Configures `fake_web_state()` as a non-HTML document with `mime_type` at
  // `url`.
  void ConfigureFakeNonHtmlWebState(std::string_view mime_type,
                                    const GURL& url) {
    fake_web_state()->SetContentsMimeType(std::string(mime_type));
    fake_web_state()->SetContentIsHTML(false);
    fake_web_state()->SetCurrentURL(url);
  }

  // Calls a script on the webview of the web_state().
  id CallJavascript(const std::string_view script) {
    return web::test::ExecuteJavaScriptForFeatureAndReturnResult(
        web_state(), base::SysUTF8ToNSString(script), extractor_feature());
  }

  // Configures the main frame's JS detach signal in `web_state()`.
  void EnableJsDetachSignal() {
    CallJavascript(R"(
        if (!window.__gCrWeb) { window.__gCrWeb = {}; }
        window.__gCrWeb.pageContext = {shouldDetach: true};
        true;
    )");
  }

  // Waits until `url` is committed and has finished loading.
  // Uses `TestTimeouts::action_max_timeout()` because real `WKWebView`
  // navigations on freshly booted iOS simulators can stall in WebKit's
  // out-of-process `WebContent`/`Networking` XPC daemons for >10s.
  [[nodiscard]] bool WaitForCommittedUrl(const GURL& url) {
    GURL expected_url = url;
    web::WebState* state = web_state();
    return base::test::ios::WaitUntilConditionOrTimeout(
        TestTimeouts::action_max_timeout(), /*run_message_loop=*/true, ^{
          return state->GetLastCommittedURL() == expected_url &&
                 !state->IsLoading();
        });
  }

  // URL of the victim page registered by `LoadVictimThenAttackerPage()`.
  GURL VictimUrl() { return page_helper_->GetUrlForId(kVictimPageId); }

  // URL of the attacker page registered by `LoadVictimThenAttackerPage()`.
  GURL AttackerUrl() { return page_helper_->GetUrlForId(kAttackerPageId); }

  // Configures `fake_web_state()` as a visible HTML page with a
  // `FakeNavigationManager` committed to `committed_item`. Returns the raw
  // `FakeNavigationManager*` owned by `fake_web_state()`.
  web::FakeNavigationManager* ConfigureFakeWebStateForNavigation(
      web::NavigationItem* committed_item) {
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->SetLastCommittedItem(committed_item);
    web::FakeNavigationManager* navigation_manager_ptr =
        navigation_manager.get();
    fake_web_state()->SetNavigationManager(std::move(navigation_manager));
    fake_web_state()->SetCurrentURL(committed_item->GetURL());
    fake_web_state()->SetVisibleURL(committed_item->GetURL());
    fake_web_state()->SetContentsMimeType("text/html");
    fake_web_state()->WasShown();
    return navigation_manager_ptr;
  }

  // Simulates a main-frame navigation committing `committed_item` on
  // `fake_web_state()`.
  void CommitFakeNavigation(web::FakeNavigationManager* navigation_manager,
                            web::NavigationItem* committed_item) {
    web::FakeNavigationContext context;
    context.SetWebState(fake_web_state());
    context.SetUrl(committed_item->GetURL());
    fake_web_state()->OnNavigationStarted(&context);
    navigation_manager->SetLastCommittedItem(committed_item);
    fake_web_state()->SetCurrentURL(committed_item->GetURL());
    fake_web_state()->SetVisibleURL(committed_item->GetURL());
    context.SetHasCommitted(true);
    fake_web_state()->OnNavigationFinished(&context);
  }

  // Loads a victim page containing `kVictimSecret`, then the cross-origin
  // `attacker_page`, so that the victim page is the previous history entry
  // the attacker can return to (e.g. with `history.back()`).
  void LoadVictimThenAttackerPage(
      std::unique_ptr<HtmlComponent> attacker_page) {
    cross_navigation_pages_ = HtmlPage(
        "Setup",
        Iframe(TestOrigin::kMain,
               HtmlPage("Victim", Paragraph(std::string(kVictimSecret))),
               kVictimPageId),
        Iframe(TestOrigin::kCrossA, std::move(attacker_page), kAttackerPageId));
    page_helper_->Build(cross_navigation_pages_);
    web::test::LoadUrl(web_state(), VictimUrl());
    ASSERT_TRUE(WaitForCommittedUrl(VictimUrl()));
    web::test::LoadUrl(web_state(), AttackerUrl());
    ASSERT_TRUE(WaitForCommittedUrl(AttackerUrl()));
  }

  // Runs the PageContextWrapper with a default configuration. Use this when the
  // test does not require specific configuration options.
  PageContextWrapperCallbackResponse RunPageContextWrapper(
      web::WebState* web_state,
      void (^configuration_block)(PageContextWrapper*),
      base::TimeDelta timeout = base::Seconds(5)) {
    return RunPageContextWrapperWithConfig(
        web_state, PageContextWrapperConfigBuilder().Build(),
        configuration_block, timeout);
  }

  // Runs the PageContextWrapper with the provided configuration. This method
  // handles the boilerplate of creating the wrapper, setting up the completion
  // callback, running the run loop, and capturing the response. Put in the
  // `configuration_block` anything you need to do on the wrapper before
  // calling `populatePageContextFieldsAsyncWithTimeout`.
  PageContextWrapperCallbackResponse RunPageContextWrapperWithConfig(
      web::WebState* web_state,
      PageContextWrapperConfig config,
      void (^configuration_block)(PageContextWrapper*),
      base::TimeDelta timeout = base::Seconds(5)) {
    base::RunLoop run_loop;
    PageContextWrapperCallbackResponse captured_response;

    PageContextWrapper* wrapper = [[PageContextWrapper alloc]
          initWithWebState:web_state
                    config:config
        completionCallback:base::BindOnce(
                               [](base::RunLoop* run_loop,
                                  PageContextWrapperCallbackResponse*
                                      out_response,
                                  PageContextWrapperCallbackResponse response) {
                                 *out_response = std::move(response);
                                 run_loop->Quit();
                               },
                               &run_loop, &captured_response)];

    if (configuration_block) {
      configuration_block(wrapper);
    }

    [wrapper populatePageContextFieldsAsyncWithTimeout:timeout];
    run_loop.Run();

    return captured_response;
  }

  // Loads `main_html`, which holds `iframe_count` iframes, then runs a
  // throwaway extraction with `config` so the extractor assigns each iframe its
  // remote token. Waits until the parent frame has processed
  // `registerAsChildFrameAck` (`FRAME_REGISTERED == 10`) for every iframe. Each
  // iframe keeps its token across extractions, so later extractions do not race
  // the wrapper's short registration timeout, and no in-flight watchdog retry
  // can re-register an iframe's token to a document that commits later.
  void LoadPageAndWaitForIframeRegistration(
      const std::string& main_html,
      size_t iframe_count,
      const PageContextWrapperConfig& config) {
    // Commit `about:blank` under a generous timeout so WebKit's processes are
    // running before `LoadHtml`, whose fixed `kWaitForPageLoadTimeout` waits
    // can expire on this cold start under coverage instrumentation. `LoadHtml`
    // skips its own `about:blank` load once the navigation manager has an item.
    web_state()->GetNavigationManager()->LoadURLWithParams(
        web::NavigationManager::WebLoadParams(GURL(url::kAboutBlankURL)));
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        TestTimeouts::action_max_timeout(), /*run_message_loop=*/true, ^bool {
          return web_state()->GetNavigationManager()->GetLastCommittedItem() &&
                 !web_state()->IsLoading();
        }));

    web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                        test_server_.GetURL(kMainPagePath), web_state());

    auto* frames_manager =
        web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
        ^bool {
          return frames_manager->GetAllWebFrames().size() == iframe_count + 1;
        }));

    ASSERT_TRUE(RunPageContextWrapperWithConfig(
                    web_state(), config,
                    ^(PageContextWrapper* wrapper) {
                      wrapper.shouldGetAnnotatedPageContent = YES;
                    })
                    .has_value());
    const std::string all_registered_script = base::StrCat(
        {"(() => {"
         "  if (!window.__gCrWeb?.hasRegisteredApi("
         "          'remoteFrameRegistration')) {"
         "    return false;"
         "  }"
         "  const api = "
         "window.__gCrWeb.getRegisteredApi('remoteFrameRegistration');"
         "  if (!api.hasProperty('registrationLogbook')) {"
         "    return false;"
         "  }"
         "  const logbook = api.getProperty('registrationLogbook');"
         "  const iframes = [...document.querySelectorAll('iframe')];"
         "  return iframes.length === ",
         base::NumberToString(iframe_count),
         " && iframes.every(iframe => {"
         "    const token = "
         "iframe.getAttribute('__gCrChildFrameRemoteToken');"
         "    return token && logbook.get(token) === 10;"
         "  });"
         "})()"});
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        TestTimeouts::action_max_timeout(), /*run_message_loop=*/true, ^bool {
          return [CallJavascript(all_registered_script) isEqual:@YES];
        }));
  }

  // Navigates the first iframe to `cross_site_url` via
  // `contentWindow.location.replace`, which leaves its DOM `src` attribute on
  // the initial URL and pushes no subframe `WKBackForwardListItem` over
  // `LoadHtml`'s item. Waits until the navigation commits, so that two iframes
  // show `cross_site_url`, and `WebFrameBecameUnavailable` evicts
  // `navigated_remote_token` from `ChildFrameRegistrar`.
  void NavigateFirstIframeAndWaitForEviction(
      const GURL& cross_site_url,
      const autofill::RemoteFrameToken& navigated_remote_token) {
    CallJavascript(base::StrCat({"window.frames[0].location.replace('",
                                 cross_site_url.spec(), "'); true;"}));

    autofill::ChildFrameRegistrar* registrar =
        autofill::ChildFrameRegistrar::FromWebState(web_state());
    ASSERT_TRUE(registrar);
    auto* frames_manager =
        web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
        ^bool {
          if (registrar->LookupChildFrame(navigated_remote_token).has_value()) {
            return false;
          }
          size_t cross_site_frame_count = 0;
          for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
            if (!frame->IsMainFrame() && frame->GetUrl() == cross_site_url) {
              ++cross_site_frame_count;
            }
          }
          return cross_site_frame_count == 2;
        }));
  }

  // Loads a same-origin iframe at `iframe_top` that holds a password field at
  // `input_top`, then runs a rich extraction with a screenshot. Expects the
  // field's translated visible box in the tree and its screenshot redaction box
  // to both be (25, `expected_y`, 40, 20): the iframe's outer box origin
  // (20, `iframe_top`) offsets the field at local (5, `input_top`) once.
  void ExpectIframePasswordRedactionBoxAt(int iframe_top,
                                          int input_top,
                                          int expected_y) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        kPageContextScreenshotPasswordRedaction);

    auto child_page = HtmlPage(
        "Password Child",
        RawHtml(base::StringPrintf(
            "<style>html, body { margin: 0; padding: 0; }</style>"
            "<input type='password' value='secret' style='position: "
            "absolute; left: 5px; top: %dpx; width: 40px; height: 20px; "
            "margin: 0; padding: 0; border: none;'>",
            input_top)));
    auto page_structure = HtmlPage(
        "Main Frame",
        RawHtml(base::StringPrintf(
            "<style>"
            "html, body { margin: 0; padding: 0; }"
            "iframe { position: absolute; left: 20px; top: %dpx; width: "
            "70px; height: 60px; border: none; margin: 0; padding: 0; }"
            "</style>",
            iframe_top)),
        Iframe(TestOrigin::kMain, std::move(child_page), "iframe_same"));

    std::string main_html = page_helper_->Build(page_structure);
    web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                        test_server_.GetURL(kMainPagePath), web_state());

    auto* frames_manager = web_state()->GetWebFramesManager(
        extractor_feature()->GetSupportedContentWorld());
    ASSERT_TRUE(
        base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
          return frames_manager->GetAllWebFrames().size() == 2;
        }));

    PageContextWrapperConfig config =
        PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

    __block PageContextWrapper* captured_wrapper = nil;
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(), config, ^(PageContextWrapper* wrapper) {
              captured_wrapper = wrapper;
              wrapper.shouldGetAnnotatedPageContent = YES;
              wrapper.shouldGetSnapshot = YES;
            });

    ASSERT_TRUE(response.has_value());
    const optimization_guide::proto::ContentNode* password_node =
        FindFirstFormControlNode(
            response.value()->annotated_page_content().root_node());
    ASSERT_TRUE(password_node);

    const optimization_guide::proto::BoundingRect& visible =
        password_node->content_attributes().geometry().visible_bounding_box();
    EXPECT_EQ(visible.x(), 25);
    EXPECT_EQ(visible.y(), expected_y);
    EXPECT_EQ(visible.width(), 40);
    EXPECT_EQ(visible.height(), 20);

    const std::vector<RedactionBoxEntry>& redaction_boxes =
        [captured_wrapper grafterForTesting]
            .universal_bounding_boxes_for_redaction();
    ASSERT_EQ(redaction_boxes.size(), 1u);
    const CGRect& redaction_box = redaction_boxes[0].visible_box;
    EXPECT_EQ(redaction_box.origin.x, 25);
    EXPECT_EQ(redaction_box.origin.y, expected_y);
    EXPECT_EQ(redaction_box.size.width, 40);
    EXPECT_EQ(redaction_box.size.height, 20);
  }

  // Loads a 70x60 same-origin iframe at (20, `iframe_top`) that holds a 40x20
  // sandboxed iframe at local (5, 30), and waits for both frames to register.
  // The sandboxed frame has an opaque origin, so it is never same-site and its
  // placeholder is recorded for `screenshot_info`.
  void LoadPageWithNestedSandboxedIframe(int iframe_top) {
    auto child_page = HtmlPage(
        "Sandboxed Child",
        RawHtml("<style>html, body { margin: 0; padding: 0; }</style>"
                "<iframe sandbox srcdoc='Cross-site text' style='position: "
                "absolute; left: 5px; top: 30px; width: 40px; height: 20px; "
                "margin: 0; padding: 0; border: none;'></iframe>"));
    auto page_structure = HtmlPage(
        "Main Frame",
        RawHtml(base::StringPrintf(
            "<style>"
            "html, body { margin: 0; padding: 0; }"
            "iframe { position: absolute; left: 20px; top: %dpx; width: "
            "70px; height: 60px; border: none; margin: 0; padding: 0; }"
            "</style>",
            iframe_top)),
        Iframe(TestOrigin::kMain, std::move(child_page), "iframe_same"));

    std::string main_html = page_helper_->Build(page_structure);
    web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                        test_server_.GetURL(kMainPagePath), web_state());

    auto* frames_manager = web_state()->GetWebFramesManager(
        extractor_feature()->GetSupportedContentWorld());
    ASSERT_TRUE(
        base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
          return frames_manager->GetAllWebFrames().size() >= 2;
        }));
  }

  web::FakeWebClient* GetWebClient() {
    return static_cast<web::FakeWebClient*>(web_client_.Get());
  }
  web::WebState* web_state() { return web_state_.get(); }
  PageContextExtractorJavaScriptFeature* extractor_feature() {
    return PageContextExtractorJavaScriptFeature::GetInstance();
  }
  FakeWebStateForFailureTest* fake_web_state() { return fake_web_state_.get(); }

  virtual void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) {
    // No-op.
  }

  void TearDown() override {
    ios::provider::test::ResetPageContextWrapperApiForTesting();
    autofill_manager_injector_.reset();
    PlatformTest::TearDown();
  }

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
  ScopedKeyWindow scoped_window_;
  web::ScopedTestingWebClient web_client_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;
  // Pages registered by `LoadVictimThenAttackerPage()`. The test servers'
  // request handlers are keyed by these components, so they must outlive the
  // servers (hence declared before them).
  std::unique_ptr<HtmlComponent> cross_navigation_pages_;
  std::unique_ptr<PageContext> page_helper_;
  net::EmbeddedTestServer test_server_;
  net::EmbeddedTestServer xorigin_test_server_;
  net::EmbeddedTestServer xorigin_test_server_b_;
  net::EmbeddedTestServer xorigin_test_server_c_;
  std::unique_ptr<FakeWebStateForFailureTest> fake_web_state_;
  std::unique_ptr<PrefService> prefs_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
  AutofillAgent* autofill_agent_;
  std::unique_ptr<autofill::TestAutofillManagerInjectorIOS<TestAutofillManager>>
      autofill_manager_injector_;
};

// TODO(crbug.com/485298671): Remove PopulatePageContext prefixes from test
// names.

// Tests that the page context is correctly populated with the page URL, title,
// inner text, and annotated page content (including iframes).
//
// The page layout is as follows:
//      +----------------------------------+
//      | Main page (Origin M)             |  - Main frame (Origin M)
//      |                                  |    |
//      |   +--------------------------+   |    +-- Iframe 1 (Origin M)
//      |   | Iframe 1 (Origin M)      |   |    |     |
//      |   |   +------------------+   |   |    |     +-- Iframe 3 (Origin M)
//      |   |   | Iframe 3         |   |   |    |
//      |   |   +------------------+   |   |    +-- Iframe 2 (Origin M)
//      |   +--------------------------+   |
//      |   +--------------------------+   |
//      |   | Iframe 2 (Origin M)      |   |
//      |   +--------------------------+   |
//      +----------------------------------+
TEST_F(PageContextWrapperTest, PopulatePageContext) {
  // Define the page structure using building blocks.
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(
          TestOrigin::kMain,
          HtmlPage("Child 1", Paragraph("Child frame 1 text"),
                   Iframe(TestOrigin::kMain,
                          HtmlPage("Child 3", Paragraph("Child frame 3 text")),
                          "iframe_3")),
          "iframe_1"),
      Iframe(TestOrigin::kMain,
             HtmlPage("Child 2", Paragraph("Child frame 2 text")), "iframe_2"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  EXPECT_EQ(page_context->url(), test_server_.GetURL(kMainPagePath).spec());
  EXPECT_EQ(page_context->title(), "Main");
  ASSERT_TRUE(page_context->has_annotated_page_content());
  ASSERT_TRUE(page_context->has_inner_text());

  const auto& inner_text = page_context->inner_text();
  EXPECT_THAT(inner_text, testing::HasSubstr("Main frame text"));
  EXPECT_THAT(inner_text, testing::HasSubstr("Child frame 1 text"));
  EXPECT_THAT(inner_text, testing::HasSubstr("Child frame 2 text"));
  EXPECT_THAT(inner_text, testing::HasSubstr("Child frame 3 text"));

  const auto& annotated_page_content = page_context->annotated_page_content();
  EXPECT_EQ(annotated_page_content.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  EXPECT_EQ(annotated_page_content.tab_id(),
            web_state()->GetUniqueIdentifier().identifier());

  const auto& root_node = annotated_page_content.root_node();
  EXPECT_EQ(root_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);

  const auto& main_frame_data = annotated_page_content.main_frame_data();
  EXPECT_EQ(main_frame_data.title(), "Main");
  EXPECT_EQ(main_frame_data.url(), test_server_.GetURL(kMainPagePath).spec());
  const auto& main_frame_origin = main_frame_data.security_origin();
  EXPECT_EQ(main_frame_origin.value(), test_server_.GetOrigin().Serialize());
  EXPECT_FALSE(main_frame_origin.opaque());

  // There should be one text node and two iframe nodes. The nested iframe on
  // the same origin should not be a direct children of the root node.
  ASSERT_EQ(root_node.children_nodes_size(), 3);

  const auto& text_node = root_node.children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(),
            "Main frame text");

  const auto& iframe1_node = root_node.children_nodes(1);
  EXPECT_EQ(iframe1_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe1_frame_data =
      iframe1_node.content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe1_frame_data.title(), "Child 1");
  EXPECT_EQ(iframe1_frame_data.url(),
            page_helper_->GetUrlForId("iframe_1").spec());
  const auto& iframe1_origin = iframe1_frame_data.security_origin();
  EXPECT_EQ(iframe1_origin.value(), test_server_.GetOrigin().Serialize());
  EXPECT_FALSE(iframe1_origin.opaque());

  // Check for nested iframe (Child 3).
  ASSERT_EQ(iframe1_node.children_nodes_size(), 1);
  const auto& iframe1_root_node = iframe1_node.children_nodes(0);
  ASSERT_EQ(iframe1_root_node.children_nodes_size(), 2);
  const auto& iframe1_text_node = iframe1_root_node.children_nodes(0);
  EXPECT_EQ(iframe1_text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(iframe1_text_node.content_attributes().text_data().text_content(),
            "Child frame 1 text");
  const auto& iframe3_node = iframe1_root_node.children_nodes(1);
  EXPECT_EQ(iframe3_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe3_frame_data =
      iframe3_node.content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe3_frame_data.title(), "Child 3");
  EXPECT_EQ(iframe3_frame_data.url(),
            page_helper_->GetUrlForId("iframe_3").spec());

  const auto& iframe3_origin = iframe3_frame_data.security_origin();
  EXPECT_EQ(iframe3_origin.value(), test_server_.GetOrigin().Serialize());
  EXPECT_FALSE(iframe3_origin.opaque());

  ASSERT_EQ(iframe3_node.children_nodes_size(), 1);
  const auto& iframe3_root_node = iframe3_node.children_nodes(0);
  ASSERT_EQ(iframe3_root_node.children_nodes_size(), 1);
  const auto& iframe3_text_node = iframe3_root_node.children_nodes(0);
  EXPECT_EQ(iframe3_text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(iframe3_text_node.content_attributes().text_data().text_content(),
            "Child frame 3 text");

  const auto& iframe2_node = root_node.children_nodes(2);
  EXPECT_EQ(iframe2_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe2_frame_data =
      iframe2_node.content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe2_frame_data.title(), "Child 2");
  EXPECT_EQ(iframe2_frame_data.url(),
            page_helper_->GetUrlForId("iframe_2").spec());
  const auto& iframe2_origin = iframe2_frame_data.security_origin();
  EXPECT_EQ(iframe2_origin.value(), test_server_.GetOrigin().Serialize());
  EXPECT_FALSE(iframe2_origin.opaque());

  ASSERT_EQ(iframe2_node.children_nodes_size(), 1);
  const auto& iframe2_root_node = iframe2_node.children_nodes(0);
  ASSERT_EQ(iframe2_root_node.children_nodes_size(), 1);
  const auto& iframe2_text_node = iframe2_root_node.children_nodes(0);
  EXPECT_EQ(iframe2_text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(iframe2_text_node.content_attributes().text_data().text_content(),
            "Child frame 2 text");
}

// Tests that page content extraction pierces open Shadow DOM (including nested
// shadow roots) for both inner text and annotated page content, while leaving
// closed shadow roots untouched. Content inside an open shadow root is not
// reflected by light-DOM APIs (Element.innerText / TreeWalker), so extraction
// must explicitly traverse the shadow boundary; closed shadow roots are
// inaccessible from script and must be excluded.
TEST_F(PageContextWrapperTest, PopulatePageContextWithShadowDom) {
  auto page_structure =
      HtmlPage("Shadow", RawHtml("<p>light-dom text</p>"
                                 "<div id=\"open-host\" role=\"region\">"
                                 "open host light text</div>"
                                 "<div id=\"closed-host\"></div>"
                                 "<div id=\"nested-host\"></div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Attach the shadow roots after the page has loaded:
  //  * an open shadow root, whose content must be extracted,
  //  * a closed shadow root, whose content must never be extracted, and
  //  * a nested open shadow root (a shadow host inside another shadow tree),
  //    which must be traversed recursively.
  web::test::ExecuteJavaScript(
      @"const open = document.getElementById('open-host')."
      @"attachShadow({mode: 'open'});"
      @"open.innerHTML = 'direct shadow text<p>open shadow text</p>';"
      @"const closed = document.getElementById('closed-host')."
      @"attachShadow({mode: 'closed'});"
      @"closed.innerHTML = '<p>closed shadow text</p>';"
      @"const outer = document.getElementById('nested-host')."
      @"attachShadow({mode: 'open'});"
      @"outer.innerHTML = '<p>outer shadow text</p><div id=\"inner\"></div>';"
      @"const inner = outer.querySelector('#inner')."
      @"attachShadow({mode: 'open'});"
      @"inner.innerHTML = '<p>inner shadow text</p>';",
      web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_inner_text());
  ASSERT_TRUE(page_context->has_annotated_page_content());

  // Inner text keeps the existing light DOM text first, then appends open
  // shadow text in traversal order.
  const auto& inner_text = page_context->inner_text();
  EXPECT_EQ(inner_text,
            "light-dom text\ndirect shadow text\n"
            "open shadow text\nouter shadow text\ninner shadow text");

  const auto& root_node = page_context->annotated_page_content().root_node();
  std::vector<std::string> annotated_texts;
  AppendAnnotatedText(root_node, annotated_texts);
  EXPECT_THAT(annotated_texts, testing::ElementsAre(inner_text));
}

// Tests that the completion callback is called even when no async fields are
// requested.
TEST_F(PageContextWrapperTest, PopulatePageContext_NoFieldsRequested) {
  auto page_structure = HtmlPage("No Fields", Paragraph("Hello"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), nil);

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  EXPECT_EQ(page_context->url(), test_server_.GetURL(kMainPagePath).spec());
  EXPECT_EQ(page_context->title(), "No Fields");
  EXPECT_FALSE(page_context->has_inner_text());
  EXPECT_FALSE(page_context->has_annotated_page_content());
  EXPECT_FALSE(page_context->has_tab_screenshot());
  EXPECT_FALSE(page_context->has_pdf_data());
}

// Tests that the page context is correctly populated with the page content as a
// PDF.
TEST_F(PageContextWrapperTest, PopulatePageContextWithPDFVerification) {
  auto page_structure = HtmlPage("", Paragraph("Hello PDF"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetFullPagePDF = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_pdf_data());
  const std::string& base64_pdf_data = page_context->pdf_data();
  EXPECT_FALSE(base64_pdf_data.empty());

  std::string decoded_pdf_data;
  ASSERT_TRUE(base::Base64Decode(base64_pdf_data, &decoded_pdf_data));

  // Check if the data starts with the PDF header.
  const std::string pdf_header = "%PDF-";
  EXPECT_EQ(decoded_pdf_data.rfind(pdf_header, 0), 0u);
}

// Tests that the page context is correctly populated with a snapshot of the
// page.
TEST_F(PageContextWrapperTest, PopulatePageContextWithSnapshotVerification) {
  auto page_structure = HtmlPage("", Paragraph("Hello Snapshot"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_tab_screenshot());
  const std::string& base64_screenshot_data = page_context->tab_screenshot();
  EXPECT_FALSE(base64_screenshot_data.empty());

  std::string decoded_screenshot_data;
  ASSERT_TRUE(
      base::Base64Decode(base64_screenshot_data, &decoded_screenshot_data));

  // Check if the data starts with the PNG header.
  const std::string png_header = "\x89PNG\r\n\x1a\n";
  EXPECT_TRUE(base::StartsWith(decoded_screenshot_data, png_header));

  // Verify that the decoded image is valid.
  NSData* image_data = [NSData dataWithBytes:decoded_screenshot_data.data()
                                      length:decoded_screenshot_data.size()];
  UIImage* screenshot_image = [UIImage imageWithData:image_data];
  ASSERT_TRUE(screenshot_image != nil);
  EXPECT_GT(screenshot_image.size.width, 0);
  EXPECT_GT(screenshot_image.size.height, 0);
}

// Tests that the snapshot is encoded as JPEG when the config sets the JPEG
// screenshot format.
TEST_F(PageContextWrapperTest, PopulatePageContextWithJpegSnapshot) {
  auto page_structure = HtmlPage("", Paragraph("Hello Snapshot"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(),
      PageContextWrapperConfigBuilder()
          .SetScreenshotFormat(
              PageContextWrapperConfig::ScreenshotFormat::kJpeg)
          .SetScreenshotQuality(0.4f)
          .Build(),
      ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value());
  ASSERT_TRUE(response.value()->has_tab_screenshot());
  std::string decoded_screenshot_data;
  ASSERT_TRUE(base::Base64Decode(response.value()->tab_screenshot(),
                                 &decoded_screenshot_data));

  // Check that the data starts with the JPEG start-of-image marker.
  EXPECT_TRUE(base::StartsWith(decoded_screenshot_data, "\xFF\xD8\xFF"));
  NSData* image_data = [NSData dataWithBytes:decoded_screenshot_data.data()
                                      length:decoded_screenshot_data.size()];
  UIImage* screenshot_image = [UIImage imageWithData:image_data];
  ASSERT_TRUE(screenshot_image != nil);
  EXPECT_GT(screenshot_image.size.width, 0);
}

// Tests that the visible web viewport rect properly insets by
// adjustedContentInset, falls back to view bounds when insets are excessive,
// and handles nil or empty views gracefully.
TEST_F(PageContextWrapperTest, VisibleWebViewportRect) {
  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:fake_web_state()
                                completionCallback:base::DoNothing()];

  // 1. When WebState has no view, returns CGRectZero.
  EXPECT_TRUE(CGRectEqualToRect([wrapper visibleWebViewportRectForTesting],
                                CGRectZero));

  // 2. When view has empty bounds, returns CGRectZero.
  UIView* empty_view = [[UIView alloc] initWithFrame:CGRectZero];
  fake_web_state()->SetView(empty_view);
  EXPECT_TRUE(CGRectEqualToRect([wrapper visibleWebViewportRectForTesting],
                                CGRectZero));

  // 3. When view has standard bounds without a web view proxy, returns view
  // bounds.
  CGRect bounds = CGRectMake(0, 0, 390, 844);
  UIView* view = [[UIView alloc] initWithFrame:bounds];
  fake_web_state()->SetView(view);
  fake_web_state()->SetWebViewProxy(nil);
  EXPECT_TRUE(
      CGRectEqualToRect([wrapper visibleWebViewportRectForTesting], bounds));

  // 4. When web view proxy provides adjustedContentInset, returns inset rect.
  FakeCRWWebViewProxy* fake_proxy = [[FakeCRWWebViewProxy alloc] init];
  FakeCRWWebViewScrollViewProxy* fake_scroll_proxy =
      [[FakeCRWWebViewScrollViewProxy alloc] init];
  fake_scroll_proxy.testContentInset = UIEdgeInsetsMake(116, 0, 34, 0);
  fake_proxy.scrollViewProxy = fake_scroll_proxy;
  fake_web_state()->SetWebViewProxy((id<CRWWebViewProxy>)fake_proxy);

  CGRect expected_inset_rect = CGRectMake(0, 116, 390, 694);
  EXPECT_TRUE(CGRectEqualToRect([wrapper visibleWebViewportRectForTesting],
                                expected_inset_rect));

  // 5. When adjustedContentInset is excessive (resulting in height <= 0),
  // falls back to view bounds.
  fake_scroll_proxy.testContentInset = UIEdgeInsetsMake(500, 0, 500, 0);
  EXPECT_TRUE(
      CGRectEqualToRect([wrapper visibleWebViewportRectForTesting], bounds));
}

// Tests that anchor tags are correctly extracted when the feature is enabled.
TEST_F(PageContextWrapperTest, PopulatePageContextWithAnchors) {
  auto page_structure =
      HtmlPage("", RawHtml("<a href=\"http://foo.com\">foo</a>"));
  std::string main_html = page_helper_->Build(page_structure);

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  const auto& text_node = root_node.children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(), "foo");

  const auto& anchor_node = root_node.children_nodes(1);
  EXPECT_EQ(anchor_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  EXPECT_EQ(anchor_node.content_attributes().anchor_data().url(),
            "http://foo.com/");
  ASSERT_EQ(anchor_node.children_nodes_size(), 1);

  const auto& anchor_text_node = anchor_node.children_nodes(0);
  EXPECT_EQ(anchor_text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(anchor_text_node.content_attributes().text_data().text_content(),
            "foo");
}

// Tests that ARIA-based custom form controls are correctly extracted.
TEST_F(PageContextWrapperTest, PopulatePageContextWithAriaCustomFormControls) {
  auto page_structure = HtmlPage(
      "",
      RawHtml(
          "<div id=\"ctrl1\" role=\"checkbox\" aria-checked=\"true\" "
          "aria-required=\"true\" aria-placeholder=\"Check me\" "
          "style=\"display:block;width:10px;height:10px;\">Checkbox</div>"
          "<span id=\"ctrl2\" role=\"textbox\" aria-placeholder=\"Enter text\" "
          "aria-readonly=\"true\" "
          "style=\"display:block;width:10px;height:10px;\">Textbox</span>"
          "<div id=\"ctrl3\" role=\"switch\" aria-checked=\"false\" "
          "style=\"display:block;width:10px;height:10px;\">Switch</div>"
          "<div id=\"ctrl4\" role=\"radio\" aria-checked=\"mixed\" "
          "style=\"display:block;width:10px;height:10px;\">Radio</div>"
          "<div id=\"ctrl5\" role=\"searchbox\" aria-placeholder=\"Search...\" "
          "style=\"display:block;width:10px;height:10px;\">Searchbox</div>"
          "<div id=\"ctrl6\" role=\"combobox\" aria-placeholder=\"Select...\" "
          "style=\"display:block;width:10px;height:10px;\">Combobox</div>"
          "<div id=\"ctrl7\" role=\"menuitemcheckbox\" aria-required=\"true\" "
          "aria-checked=\"true\" "
          "style=\"display:block;width:10px;height:10px;\">Menuitemcheckbox</"
          "div>"
          "<div id=\"ctrl8\" role=\"menuitemradio\" aria-required=\"true\" "
          "aria-checked=\"true\" "
          "style=\"display:block;width:10px;height:10px;\">Menuitemradio</div>"
          "<div id=\"ctrl9\" role=\"checkbox\" aria-checked=\"undefined\" "
          "style=\"display:block;width:10px;height:10px;\">Checkbox "
          "Undefined</div>"
          "<div id=\"ctrl10\" role=\"checkbox\" aria-required=\"TRUE\" "
          "aria-checked=\"TRUE\" "
          "style=\"display:block;width:10px;height:10px;\">Checkbox Case</div>"
          "<span id=\"ctrl11\" role=\"textbox\" aria-readonly=\"TRUE\" "
          "style=\"display:block;width:10px;height:10px;\">Textbox "
          "Case</span>"));
  std::string main_html = page_helper_->Build(page_structure);

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  std::vector<optimization_guide::proto::ContentNode> form_controls;
  for (const auto& child : root_node.children_nodes()) {
    if (child.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL) {
      form_controls.push_back(child);
    }
  }

  ASSERT_EQ(form_controls.size(), 10u);

  // 1. checkbox
  // <div id="ctrl1" role="checkbox" aria-checked="true" aria-required="true"
  // aria-placeholder="Check me" ...>
  {
    const auto& ctrl = form_controls[0];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX);
    EXPECT_TRUE(data.is_checked());
    EXPECT_TRUE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
    EXPECT_FALSE(data.has_placeholder());
  }

  // 2. textbox
  // <span id="ctrl2" role="textbox" aria-placeholder="Enter text"
  // aria-readonly="true" ...>
  {
    const auto& ctrl = form_controls[1];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
    EXPECT_FALSE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_TRUE(data.is_readonly());
    EXPECT_EQ(data.placeholder(), "Enter text");
    EXPECT_FALSE(ctrl.content_attributes().has_interaction_info());
  }

  // 3. switch
  // <div id="ctrl3" role="switch" aria-checked="false" ...>
  {
    const auto& ctrl = form_controls[2];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX);
    EXPECT_FALSE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
    EXPECT_FALSE(data.has_placeholder());
  }

  // 4. radio (aria-checked="mixed")
  // <div id="ctrl4" role="radio" aria-checked="mixed" ...>
  {
    const auto& ctrl = form_controls[3];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_RADIO);
    EXPECT_TRUE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
    EXPECT_FALSE(data.has_placeholder());
  }

  // 5. searchbox
  // <div id="ctrl5" role="searchbox" aria-placeholder="Search..." ...>
  {
    const auto& ctrl = form_controls[4];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH);
    EXPECT_FALSE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
    EXPECT_EQ(data.placeholder(), "Search...");
  }

  // Note: ctrl6 (<div role="combobox">) is intentionally not emitted as a form
  // control, matching Blink's behavior for non-native role="combobox".

  // 6. menuitemcheckbox (aria-required not supported)
  // <div id="ctrl7" role="menuitemcheckbox" aria-required="true"
  // aria-checked="true" ...>
  {
    const auto& ctrl = form_controls[5];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX);
    EXPECT_TRUE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
  }

  // 7. menuitemradio (aria-required not supported)
  // <div id="ctrl8" role="menuitemradio" aria-required="true"
  // aria-checked="true" ...>
  {
    const auto& ctrl = form_controls[6];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_RADIO);
    EXPECT_TRUE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
  }

  // 8. checkbox (aria-checked="undefined" evaluates to false)
  // <div id="ctrl9" role="checkbox" aria-checked="undefined" ...>
  {
    const auto& ctrl = form_controls[7];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX);
    EXPECT_FALSE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
  }

  // 9. checkbox (case normalization: aria-required="TRUE",
  // aria-checked="TRUE") <div id="ctrl10" role="checkbox" aria-required="TRUE"
  // aria-checked="TRUE" ...>
  {
    const auto& ctrl = form_controls[8];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX);
    EXPECT_TRUE(data.is_checked());
    EXPECT_TRUE(data.is_required());
    EXPECT_FALSE(data.is_readonly());
  }

  // 10. textbox (case normalization: aria-readonly="TRUE")
  // <span id="ctrl11" role="textbox" aria-readonly="TRUE" ...>
  {
    const auto& ctrl = form_controls[9];
    const auto& data = ctrl.content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(),
              optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
    EXPECT_FALSE(data.is_checked());
    EXPECT_FALSE(data.is_required());
    EXPECT_TRUE(data.is_readonly());
    EXPECT_FALSE(ctrl.content_attributes().has_interaction_info());
  }
}

// Tests that explicit datalist association and aria-autocomplete tokens are
// extracted into FormControlData, including negative/filtering cases and
// same-origin iframes.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ExplicitAutocompleteSignals) {
  auto page_structure = HtmlPage(
      "",
      RawHtml(
          "<datalist id=\"fruits\"><option value=\"Apple\"></option>"
          "</datalist>"
          "<div id=\"not-a-datalist\"></div>"
          "<input name=\"datalist\" type=\"text\" list=\"fruits\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"missing_datalist\" type=\"text\" "
          "list=\"does-not-exist\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"non_datalist\" type=\"text\" list=\"not-a-datalist\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"password_datalist\" type=\"password\" list=\"fruits\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"range_datalist\" type=\"range\" list=\"fruits\" "
          "aria-autocomplete=\"list\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"number_autocomplete\" type=\"number\" "
          "aria-autocomplete=\"list\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"inline\" type=\"text\" aria-autocomplete=\"inline\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"none\" type=\"text\" aria-autocomplete=\"none\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"invalid\" type=\"text\" "
          "aria-autocomplete=\"invalid\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"whitespace\" type=\"text\" "
          "aria-autocomplete=\"   \" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<input name=\"button\" type=\"button\" value=\"Click\" "
          "aria-autocomplete=\"list\" "
          "style=\"display:block;width:10px;height:10px;\">"
          "<textarea name=\"textarea\" aria-autocomplete=\" BOTH \" "
          "style=\"display:block;width:10px;height:10px;\"></textarea>"
          "<span id=\"aria_textbox\" role=\"textbox\" "
          "aria-autocomplete=\"list\" "
          "style=\"display:block;width:10px;height:10px;\">Textbox</span>"
          "<div id=\"aria_searchbox\" role=\"searchbox\" "
          "aria-autocomplete=\"inline\" "
          "style=\"display:block;width:10px;height:10px;\">Search</div>"
          "<div id=\"aria_combobox\" role=\"combobox\" "
          "aria-autocomplete=\"both\" "
          "style=\"display:block;width:10px;height:10px;\">Combo</div>"
          "<div id=\"aria_checkbox\" role=\"checkbox\" "
          "aria-autocomplete=\"list\" "
          "style=\"display:block;width:10px;height:10px;\">Check</div>"),
      Iframe(
          TestOrigin::kMain,
          HtmlPage(
              "Child",
              RawHtml("<datalist id=\"iframe_fruits\"><option value=\"Apple\">"
                      "</option></datalist>"
                      "<input name=\"iframe_datalist\" type=\"text\" "
                      "list=\"iframe_fruits\" "
                      "style=\"display:block;width:10px;height:10px;\">")),
          "datalist_iframe"));
  std::string main_html = page_helper_->Build(page_structure);

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value()->has_annotated_page_content());

  std::vector<optimization_guide::proto::ContentNode> form_controls;
  auto collect =
      [&](auto&& self,
          const optimization_guide::proto::ContentNode& node) -> void {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL) {
      form_controls.push_back(node);
    }
    for (const auto& child : node.children_nodes()) {
      self(self, child);
    }
  };
  collect(collect, response.value()->annotated_page_content().root_node());

  struct ExpectedControl {
    std::string_view name;
    optimization_guide::proto::FormControlType type;
    bool has_datalist;
    bool has_aria_autocomplete;
    optimization_guide::proto::AriaAutocomplete aria_autocomplete;
  };
  static constexpr auto kExpected = std::to_array<ExpectedControl>({
      {"datalist", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT,
       true, false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"missing_datalist",
       optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT, false, false,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"non_datalist", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT,
       false, false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"password_datalist",
       optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_PASSWORD, false,
       false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"range_datalist",
       optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_RANGE, true, false,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"number_autocomplete",
       optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_NUMBER, false, true,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_LIST},
      {"inline", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT, false,
       true, optimization_guide::proto::ARIA_AUTOCOMPLETE_INLINE},
      {"none", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT, false,
       true, optimization_guide::proto::ARIA_AUTOCOMPLETE_NONE},
      {"invalid", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT,
       false, false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"whitespace", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT,
       false, false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"button", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_BUTTON,
       false, false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"textarea", optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA,
       false, true, optimization_guide::proto::ARIA_AUTOCOMPLETE_BOTH},
      {"", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT, false, true,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_LIST},
      {"", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH, false,
       true, optimization_guide::proto::ARIA_AUTOCOMPLETE_INLINE},
      {"", optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX, false,
       false, optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
      {"iframe_datalist",
       optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT, true, false,
       optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED},
  });

  ASSERT_EQ(form_controls.size(), kExpected.size());
  for (size_t i = 0; i < kExpected.size(); ++i) {
    const auto& expected = kExpected[i];
    SCOPED_TRACE(testing::Message()
                 << "index=" << i << " name=" << expected.name);
    ASSERT_TRUE(form_controls[i].content_attributes().has_form_control_data());
    const auto& data =
        form_controls[i].content_attributes().form_control_data();
    EXPECT_EQ(data.form_control_type(), expected.type);
    EXPECT_EQ(data.field_name(), expected.name);
    EXPECT_TRUE(data.has_has_datalist());
    EXPECT_EQ(data.has_datalist(), expected.has_datalist);
    EXPECT_EQ(data.has_aria_autocomplete(), expected.has_aria_autocomplete);
    EXPECT_EQ(data.aria_autocomplete(), expected.aria_autocomplete);
  }
}

// Tests that the wrapper records a screenshot failure as blocking.
TEST_F(PageContextWrapperTest, PopulatePageContext_SnapshotFailure) {
  base::HistogramTester histogram_tester;

  fake_web_state()->WasShown();
  fake_web_state()->SetCanTakeSnapshot(false);

  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });

  // Verify that the callback was called with a screenshot error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kScreenshotError);

  // Verify that the screenshot failure metric was logged.
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.Screenshot.Failure.Latency", 1);
  histogram_tester.ExpectTotalCount("IOS.PageContext.Overall.Failure.Latency",
                                    1);
}

// Tests that `SnapshotCachePolicy` (`kUseCacheWhenHidden`,
// `kCaptureWhenVisibleOrUncached`, and `kBypassCache`) controls snapshot
// retrieval and capture for a hidden WebState.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SnapshotCachePolicy_HiddenWebState) {
  using Policy = PageContextWrapperConfig::SnapshotCachePolicy;
  UIImage* live_image = UIImageWithSizeAndSolidColor(
      {1, 1}, [UIColor colorWithRed:0.0 green:0.0 blue:1.0 alpha:1.0]);
  UIImage* cached_image = UIImageWithSizeAndSolidColor(
      {1, 1}, [UIColor colorWithRed:1.0 green:0.0 blue:1.0 alpha:1.0]);
  std::string expected_live_screenshot = EncodeScreenshot(live_image);
  std::string expected_cached_screenshot = EncodeScreenshot(cached_image);
  ASSERT_NE(expected_live_screenshot, expected_cached_screenshot);

  fake_web_state()->WasHidden();
  fake_web_state()->SetCanTakeSnapshot(true);
  fake_web_state()->SetSnapshot(live_image);

  // Without a cached snapshot, `kUseCacheWhenHidden` fails without capturing a
  // live snapshot, whereas `kCaptureWhenVisibleOrUncached` falls back to live
  // capture.
  PageContextWrapperCallbackResponse uncached_response =
      RunSnapshotWithCachePolicy(fake_web_state(), Policy::kUseCacheWhenHidden);
  ASSERT_FALSE(uncached_response.has_value());
  EXPECT_EQ(uncached_response.error(),
            PageContextWrapperError::kScreenshotError);

  PageContextWrapperCallbackResponse fallback_response =
      RunSnapshotWithCachePolicy(fake_web_state());
  ASSERT_TRUE(fallback_response.has_value());
  EXPECT_EQ(fallback_response.value()->tab_screenshot(),
            expected_live_screenshot);

  // With a cached snapshot, `kUseCacheWhenHidden` and
  // `kCaptureWhenVisibleOrUncached` return the cached snapshot, whereas
  // `kBypassCache` captures a fresh live snapshot.
  SetCachedSnapshot(cached_image);

  PageContextWrapperCallbackResponse cached_when_hidden_response =
      RunSnapshotWithCachePolicy(fake_web_state(), Policy::kUseCacheWhenHidden);
  ASSERT_TRUE(cached_when_hidden_response.has_value());
  EXPECT_EQ(cached_when_hidden_response.value()->tab_screenshot(),
            expected_cached_screenshot);

  PageContextWrapperCallbackResponse cached_default_response =
      RunSnapshotWithCachePolicy(fake_web_state());
  ASSERT_TRUE(cached_default_response.has_value());
  EXPECT_EQ(cached_default_response.value()->tab_screenshot(),
            expected_cached_screenshot);

  PageContextWrapperCallbackResponse bypass_cache_response =
      RunSnapshotWithCachePolicy(fake_web_state(), Policy::kBypassCache);
  ASSERT_TRUE(bypass_cache_response.has_value());
  EXPECT_EQ(bypass_cache_response.value()->tab_screenshot(),
            expected_live_screenshot);
}

// Tests that the wrapper correctly handles a failure in inner text generation.
TEST_F(PageContextWrapperTest, PopulatePageContext_InnerTextFailure) {
  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetInnerText = YES;
      });

  // Verify that the callback was called with an inner text error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kInnerTextError);
}

// Tests that the wrapper correctly handles a force detach signal from the
// JavaScript feature.
TEST_F(PageContextWrapperTest, PopulatePageContext_ForceDetach) {
  auto page_structure = HtmlPage("", Paragraph("Hello"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Set up the feature to return a script that forces detachment.
  const char kForceDetachScript[] = R"(
      if (!window.__gCrWeb) { window.__gCrWeb = {}; }
      if (!window.__gCrWeb.pageContext) { window.__gCrWeb.pageContext = {}; }
      window.__gCrWeb.pageContext.shouldDetach = true;
  )";
  CallJavascript(kForceDetachScript);

  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  // Verify that the callback was called with a force detach error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kForceDetachError);
}

// Tests that the wrapper correctly times out if the async operations take too
// long. Keep the extraction busy by using an infinite while loop as the should
// detach script.
TEST_F(PageContextWrapperTest, TimeoutVerification) {
  auto page_structure = HtmlPage("", Paragraph("Hello"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Inject JS to cause a timeout.
  const char kTimeoutScript[] = R"(
      if (!window.__gCrWeb) { window.__gCrWeb = {}; }
      if (!window.__gCrWeb.pageContext) { window.__gCrWeb.pageContext = {}; }
      window.__gCrWeb.pageContext.shouldTimeout = true;
  )";
  CallJavascript(kTimeoutScript);

  PageContextWrapperCallbackResponse captured_response = RunPageContextWrapper(
      web_state(),
      ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetInnerText = YES;
      },
      base::Milliseconds(5));

  // Verify that the callback was called with a timeout error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(), PageContextWrapperError::kTimeout);
}

// Tests that the wrapper correctly handles a failure in PDF generation.
TEST_F(PageContextWrapperTest, PopulatePageContext_PDFGenerationFailure) {
  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetFullPagePDF = YES;
      });

  // Verify that the callback was called with a PDF data error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(), PageContextWrapperError::kPDFDataError);
}

// Tests that the wrapper correctly handles a failure in APC generation.
TEST_F(PageContextWrapperTest, PopulatePageContext_APCGenerationFailure) {
  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  // Verify that the callback was called with an APC error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(), PageContextWrapperError::kAPCError);
}

// Tests that the wrapper correctly handles an unextractable page.
TEST_F(PageContextWrapperTest, PopulatePageContext_NotExtractable) {
  fake_web_state()->SetVisibleURL(GURL("chrome://version"));

  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  // Verify that the callback was called with a NotExtractable error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kPageNotExtractableError);
}

// Tests that the wrapper correctly blocks extraction on unsafe pages when
// `block_unsafe_pages` is enabled in config.
TEST_F(PageContextWrapperTest, PopulatePageContext_UnsafePageBlocked) {
  page_helper_->StartAllServers();
  GURL dangerous_url = test_server_.GetURL("/dangerous.html");
  web::test::LoadHtml(@"<html><body>Safe content</body></html>", dangerous_url,
                      web_state());

  SafeBrowsingUrlAllowList::CreateForWebState(web_state());
  SafeBrowsingUrlAllowList::FromWebState(web_state())
      ->AddPendingUnsafeNavigationDecision(
          dangerous_url,
          safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder().Build();

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:web_state()
                                            config:config
                                completionCallback:future.GetCallback()];
  [wrapper setShouldGetAnnotatedPageContent:YES];
  [wrapper populatePageContextFieldsAsync];

  PageContextWrapperCallbackResponse captured_response = future.Take();

  // Verify that the callback was called with a kPageUnsafeError error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kPageUnsafeError);
}

// Tests that the wrapper blocks a page that becomes unsafe after extraction has
// started.
TEST_F(PageContextWrapperTest, PopulatePageContext_PageBecomesUnsafe) {
  page_helper_->StartAllServers();
  GURL dangerous_url = test_server_.GetURL("/dangerous.html");
  web::test::LoadHtml(@"<html><body>Safe content</body></html>", dangerous_url,
                      web_state());
  SafeBrowsingUrlAllowList::CreateForWebState(web_state());

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder().Build();

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:web_state()
                                            config:config
                                completionCallback:future.GetCallback()];
  [wrapper setShouldGetAnnotatedPageContent:YES];
  [wrapper populatePageContextFieldsAsync];

  // The pre-extraction check has passed; mark the page unsafe mid-extraction.
  SafeBrowsingUrlAllowList::FromWebState(web_state())
      ->AddPendingUnsafeNavigationDecision(
          dangerous_url,
          safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE);

  PageContextWrapperCallbackResponse captured_response = future.Take();

  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kPageUnsafeError);
}

// Tests that the wrapper correctly handles an unextractable page due to MIME
// type (zip).
TEST_F(PageContextWrapperTest, PopulatePageContext_NotExtractable_Zip) {
  fake_web_state()->SetVisibleURL(GURL("https://example.com/file.zip"));
  fake_web_state()->SetContentsMimeType("application/zip");

  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  // Verify that the callback was called with a NotExtractable error.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(),
            PageContextWrapperError::kPageNotExtractableError);
}

// Tests that extraction works across origins.
// The page layout is as follows:
//      +----------------------------------+
//      | Main page (Origin M)             |  - Main frame (Origin M)
//      |                                  |    |
//      |   +--------------------------+   |    +-- Iframe (Origin A)
//      |   | Iframe (Origin A)        |   |
//      |   +--------------------------+   |
//      |                                  |
//      +----------------------------------+
TEST_F(PageContextWrapperTest, PopulatePageContextWithCrossOriginFrame) {
  auto page_structure =
      HtmlPage("Main Cross Origin", Paragraph("Main frame cross-origin text"),
               Iframe(TestOrigin::kCrossA,
                      HtmlPage("Child Cross Origin",
                               Paragraph("Child frame cross-origin text")),
                      "iframe_0"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  EXPECT_EQ(page_context->url(), main_url.spec());
  EXPECT_EQ(page_context->title(), "Main Cross Origin");
  ASSERT_TRUE(page_context->has_annotated_page_content());
  ASSERT_TRUE(page_context->has_inner_text());

  const auto& inner_text = page_context->inner_text();
  EXPECT_THAT(inner_text, testing::HasSubstr("Main frame cross-origin text"));
  EXPECT_THAT(inner_text, testing::HasSubstr("Child frame cross-origin text"));

  const auto& annotated_page_content = page_context->annotated_page_content();
  EXPECT_EQ(annotated_page_content.tab_id(),
            web_state()->GetUniqueIdentifier().identifier());
  const auto& root_node = annotated_page_content.root_node();
  // There should be one text node and one iframe node.
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  const optimization_guide::proto::ContentNode* text_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_node = nullptr;

  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT) {
      text_node = &node;
    } else if (node.content_attributes().attribute_type() ==
               optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      iframe_node = &node;
    }
  }

  ASSERT_TRUE(text_node);
  ASSERT_TRUE(iframe_node);

  EXPECT_EQ(text_node->content_attributes().text_data().text_content(),
            "Main frame cross-origin text");

  const auto& iframe_frame_data =
      iframe_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_frame_data.title(), "Child Cross Origin");
  std::string iframe_url = page_helper_->GetUrlForId("iframe_0").spec();
  EXPECT_EQ(iframe_frame_data.url(), iframe_url);

  ASSERT_EQ(iframe_node->children_nodes_size(), 1);
  const auto& iframe_root_node = iframe_node->children_nodes(0);
  EXPECT_EQ(iframe_root_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  ASSERT_EQ(iframe_root_node.children_nodes_size(), 1);
  const auto& iframe_text_node = iframe_root_node.children_nodes(0);
  EXPECT_EQ(iframe_text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(iframe_text_node.content_attributes().text_data().text_content(),
            "Child frame cross-origin text");
}

// Tests that extraction works across origins with nested same-origin frames.
// The page layout is as follows:
//      +----------------------------------+
//      | Main page (Origin M)             |  - Main frame (Origin M)
//      |                                  |    |
//      |   +--------------------------+   |    +-- Iframe 1 (Origin A)
//      |   | Iframe 1 (Origin A)      |   |    |     |
//      |   |   +------------------+   |   |    |     +-- Iframe 2 (Origin A)
//      |   |   | Iframe 2         |   |   |
//      |   |   +------------------+   |   |
//      |   +--------------------------+   |
//      |                                  |
//      +----------------------------------+
TEST_F(PageContextWrapperTest,
       PopulatePageContextWithNestedSameCrossOriginFrame) {
  auto page_structure = HtmlPage(
      "Main Cross Origin", Paragraph("Main frame cross-origin text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin 1",
                      Paragraph("Child frame cross-origin text 1"),
                      Iframe(TestOrigin::kCrossA,
                             HtmlPage("Child Cross Origin 2",
                                      Paragraph("Child frame cross-origin "
                                                "text 2")),
                             "iframe_2"))));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& inner_text = page_context->inner_text();
  EXPECT_THAT(inner_text, testing::HasSubstr("Main frame cross-origin text"));
  EXPECT_THAT(inner_text,
              testing::HasSubstr("Child frame cross-origin text 1"));
  EXPECT_THAT(inner_text,
              testing::HasSubstr("Child frame cross-origin text 2"));

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  const optimization_guide::proto::ContentNode* iframe_node = nullptr;
  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      iframe_node = &node;
    }
  }
  ASSERT_TRUE(iframe_node);

  const auto& iframe_frame_data =
      iframe_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_frame_data.title(), "Child Cross Origin 1");

  ASSERT_EQ(iframe_node->children_nodes_size(), 1);
  const auto& iframe_root_node = iframe_node->children_nodes(0);
  ASSERT_EQ(iframe_root_node.children_nodes_size(), 2);

  const auto& nested_iframe_node = iframe_root_node.children_nodes(1);
  EXPECT_EQ(nested_iframe_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& nested_iframe_frame_data =
      nested_iframe_node.content_attributes().iframe_data().frame_data();
  EXPECT_EQ(nested_iframe_frame_data.title(), "Child Cross Origin 2");
  std::string nested_iframe_url = page_helper_->GetUrlForId("iframe_2").spec();
  EXPECT_EQ(nested_iframe_frame_data.url(), nested_iframe_url);
}

// Tests that extraction works across origins with nested different-origin
// frames.
//      +----------------------------------+
//      | Main page (test_server_)         |  - Main frame (Origin M)
//      |                                  |    |
//      |   +--------------------------+   |    +-- Iframe A (Origin A)
//      |   | Iframe A (Origin A)      |   |    |     |
//      |   |                          |   |    |     +-- Iframe B (Origin B)
//      |   |   +------------------+   |   |
//      |   |   | Iframe B         |   |   |
//      |   |   | (Origin B)       |   |   |
//      |   |   +------------------+   |   |
//      |   |                          |   |
//      |   +--------------------------+   |
//      |                                  |
//      +----------------------------------+
TEST_F(PageContextWrapperTest,
       PopulatePageContextWithNestedDifferentCrossOriginFrame) {
  auto page_structure = HtmlPage(
      "Main Cross Origin", Paragraph("Main frame cross-origin text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin A",
                      Paragraph("Child frame cross-origin text A"),
                      Iframe(TestOrigin::kCrossB,
                             HtmlPage("Child Cross Origin B",
                                      Paragraph("Child frame cross-origin "
                                                "text B")),
                             "iframe_b")),
             "iframe_a"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& inner_text = page_context->inner_text();
  EXPECT_THAT(inner_text, testing::HasSubstr("Main frame cross-origin text"));
  EXPECT_THAT(inner_text,
              testing::HasSubstr("Child frame cross-origin text A"));
  EXPECT_THAT(inner_text,
              testing::HasSubstr("Child frame cross-origin text B"));

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 3);

  const optimization_guide::proto::ContentNode* text_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_a_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_b_node = nullptr;

  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT) {
      text_node = &node;
    } else if (node.content_attributes().attribute_type() ==
               optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      auto title = node.content_attributes().iframe_data().frame_data().title();
      if (title == "Child Cross Origin A") {
        iframe_a_node = &node;
      } else if (title == "Child Cross Origin B") {
        iframe_b_node = &node;
      }
    }
  }

  ASSERT_TRUE(text_node);
  ASSERT_TRUE(iframe_a_node);
  ASSERT_TRUE(iframe_b_node);

  EXPECT_EQ(text_node->content_attributes().text_data().text_content(),
            "Main frame cross-origin text");

  // Verify iframe A.
  const auto& iframe_a_frame_data =
      iframe_a_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_a_frame_data.title(), "Child Cross Origin A");
  EXPECT_EQ(iframe_a_frame_data.url(),
            page_helper_->GetUrlForId("iframe_a").spec());

  ASSERT_EQ(iframe_a_node->children_nodes_size(), 1);
  const auto& iframe_a_root_node = iframe_a_node->children_nodes(0);
  ASSERT_EQ(iframe_a_root_node.children_nodes_size(), 1);
  const auto& iframe_a_text_node = iframe_a_root_node.children_nodes(0);
  EXPECT_EQ(iframe_a_text_node.content_attributes().text_data().text_content(),
            "Child frame cross-origin text A");

  // Verify iframe B.
  const auto& iframe_b_frame_data =
      iframe_b_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_b_frame_data.title(), "Child Cross Origin B");
  EXPECT_EQ(iframe_b_frame_data.url(),
            page_helper_->GetUrlForId("iframe_b").spec());

  ASSERT_EQ(iframe_b_node->children_nodes_size(), 1);
  const auto& iframe_b_root_node = iframe_b_node->children_nodes(0);
  ASSERT_EQ(iframe_b_root_node.children_nodes_size(), 1);
  const auto& iframe_b_text_node = iframe_b_root_node.children_nodes(0);
  EXPECT_EQ(iframe_b_text_node.content_attributes().text_data().text_content(),
            "Child frame cross-origin text B");
}

// Tests that the wrapper correctly handles a destroyed WebState during a forced
// snapshot update.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_WebStateDestroyedDuringForcedSnapshot) {
  fake_web_state()->WasHidden();

  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;

        // Destroy the WebState immediately after async snapshot retrieval has
        // started.
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(^{
              fake_web_state_.reset();
            }));
      });

  // Verify that the callback was called with a generic error because the
  // WebState was destroyed during the operation.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(), PageContextWrapperError::kGenericError);
}

// Tests that the wrapper correctly handles a destroyed WebState.
TEST_F(PageContextWrapperTest, PopulatePageContext_WebStateDestroyed) {
  PageContextWrapperCallbackResponse captured_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
        wrapper.shouldGetFullPagePDF = YES;

        // Destroy the web state after initializing the wrapper.
        fake_web_state_.reset();
      });

  // Verify that the callback was called with a generic error because the
  // WebState was destroyed.
  ASSERT_FALSE(captured_response.has_value());
  EXPECT_EQ(captured_response.error(), PageContextWrapperError::kGenericError);
}

// Tests that the page context correctly handles data URL iframes by truncating
// them.
TEST_F(PageContextWrapperTest, PopulatePageContext_DataURL) {
  const std::string data_url = "data:text/html,<p>Hello Data</p>";
  auto page_structure =
      HtmlPage("Main", Paragraph("Hello Main"), Iframe(data_url));
  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  EXPECT_EQ(page_context->url(), main_url.spec());
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const optimization_guide::proto::ContentNode* iframe_node = nullptr;
  for (const auto& node :
       page_context->annotated_page_content().root_node().children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      iframe_node = &node;
      break;
    }
  }
  ASSERT_TRUE(iframe_node);

  const auto& iframe_frame_data =
      iframe_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_frame_data.url(), "data:");
}

// Tests that an iframe with a data URL is treated as cross-origin (opaque
// origin).
TEST_F(PageContextWrapperTest, PopulatePageContext_DataURLIframe) {
  const std::string data_iframe_content =
      "<html><body><p>Data Iframe</p></body></html>";
  const std::string data_iframe_url = "data:text/html," + data_iframe_content;

  auto page_structure =
      HtmlPage("Main", Paragraph("Main"), Iframe(data_iframe_url));
  std::string main_html = page_helper_->Build(page_structure);

  // We need to use a real URL for the main frame to have a distinct origin.
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& root_node = page_context->annotated_page_content().root_node();

  // Find the iframe node.
  const optimization_guide::proto::ContentNode* iframe_node = nullptr;
  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      iframe_node = &node;
      break;
    }
  }
  ASSERT_TRUE(iframe_node);

  // Check the URL of the iframe.
  EXPECT_EQ(iframe_node->content_attributes().iframe_data().frame_data().url(),
            "data:");

  // Check security origin
  // The main frame origin should be http://127.0.0.1:...
  // The iframe origin should be opaque (unique).
  const auto& main_frame_data =
      page_context->annotated_page_content().main_frame_data();
  const auto& iframe_frame_data =
      iframe_node->content_attributes().iframe_data().frame_data();

  // Main frame should NOT be opaque.
  EXPECT_FALSE(main_frame_data.security_origin().opaque());
  EXPECT_FALSE(main_frame_data.security_origin().value().empty());

  // Iframe should be opaque.
  EXPECT_TRUE(iframe_frame_data.security_origin().opaque());
  EXPECT_FALSE(iframe_frame_data.security_origin().value().empty());

  // The value of an opaque origin is a nonce, so it should be different from
  // the main frame's value.
  EXPECT_NE(main_frame_data.security_origin().value(),
            iframe_frame_data.security_origin().value());
}

// Tests that SVG anchor tags are correctly extracted which are special anchors
// that have a .href that isn't a string which require special
// handling. This is to validate that http://crbug.com/475208453 is fixed.
TEST_F(PageContextWrapperTest, PopulatePageContextWithSVGAnchors) {
  auto page_structure = HtmlPage(
      "", RawHtml("<svg width=\"200\" height=\"40\">"
                  "  <a href=\"http://example.com\">"
                  "    <text x=\"10\" y=\"25\" fill=\"blue\">SVG Text</text>"
                  "  </a>"
                  "</svg>"));
  std::string main_html = page_helper_->Build(page_structure);

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // Verify that the SVG anchor is extracted.
  bool found_anchor = false;
  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR) {
      found_anchor = true;
      EXPECT_EQ(node.content_attributes().anchor_data().url(),
                "http://example.com");
    }
  }
  EXPECT_TRUE(found_anchor);
}

// Tests that extraction can preserve the tree structure for nested frames on
// different origins when frame grafting is enabled.
//      +----------------------------------+
//      | Main page (test_server_)         |  - Main frame (Origin M)
//      |                                  |    |
//      |   +--------------------------+   |    +-- Iframe A (Origin A)
//      |   | Iframe A (Origin A)      |   |    |     |
//      |   |                          |   |    |     +-- Iframe B (Origin B)
//      |   |   +------------------+   |   |
//      |   |   | Iframe B         |   |   |
//      |   |   | (Origin B)       |   |   |
//      |   |   +------------------+   |   |
//      |   |                          |   |
//      |   +--------------------------+   |
//      |                                  |
//      +----------------------------------+
TEST_F(PageContextWrapperTest,
       PopulatePageContextWithNestedDifferentCrossOriginFrame_GraftingEnabled) {
  auto page_structure = HtmlPage(
      "Main Cross Origin", Paragraph("Main frame cross-origin text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin A",
                      Paragraph("Child frame cross-origin text A"),
                      Iframe(TestOrigin::kCrossB,
                             HtmlPage("Child Cross Origin B",
                                      Paragraph("Child frame cross-origin "
                                                "text B")),
                             "iframe_b")),
             "iframe_a"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  // Wait for all frames to load.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 3;
  }));

  GURL iframe_a_url = page_helper_->GetUrlForId("iframe_a");
  GURL iframe_b_url = page_helper_->GetUrlForId("iframe_b");

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& inner_text = page_context->inner_text();
  EXPECT_THAT(inner_text, testing::HasSubstr("Main frame cross-origin text"));
  EXPECT_THAT(inner_text,
              testing::HasSubstr("Child frame cross-origin text A"));
  EXPECT_THAT(inner_text,
              testing::HasSubstr("Child frame cross-origin text B"));

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  const optimization_guide::proto::ContentNode* text_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_a_node = nullptr;

  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT) {
      text_node = &node;
    } else if (node.content_attributes().attribute_type() ==
               optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      if (node.content_attributes().iframe_data().frame_data().url() ==
          iframe_a_url.spec()) {
        iframe_a_node = &node;
      }
    }
  }

  ASSERT_TRUE(text_node);
  ASSERT_TRUE(iframe_a_node);

  EXPECT_EQ(text_node->content_attributes().text_data().text_content(),
            "Main frame cross-origin text");

  // Verify iframe A.
  const auto& iframe_a_frame_data =
      iframe_a_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_a_frame_data.title(), "Child Cross Origin A");
  ASSERT_EQ(iframe_a_node->children_nodes_size(), 1);
  const auto& iframe_a_root_node = iframe_a_node->children_nodes(0);
  ASSERT_EQ(iframe_a_root_node.children_nodes_size(), 2);

  const auto& iframe_a_text_node = iframe_a_root_node.children_nodes(0);
  EXPECT_EQ(iframe_a_text_node.content_attributes().text_data().text_content(),
            "Child frame cross-origin text A");

  // Verify iframe B is nested inside iframe A.
  const auto& iframe_b_node = iframe_a_root_node.children_nodes(1);
  EXPECT_EQ(iframe_b_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_b_frame_data =
      iframe_b_node.content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_b_frame_data.title(), "Child Cross Origin B");
  EXPECT_EQ(iframe_b_frame_data.url(), iframe_b_url.spec());
  ASSERT_EQ(iframe_b_node.children_nodes_size(), 1);
  const auto& iframe_b_root_node = iframe_b_node.children_nodes(0);
  ASSERT_EQ(iframe_b_root_node.children_nodes_size(), 1);
  const auto& iframe_b_text_node = iframe_b_root_node.children_nodes(0);
  EXPECT_EQ(iframe_b_text_node.content_attributes().text_data().text_content(),
            "Child frame cross-origin text B");
}

// Tests that the grafter correctly handles unregistered frame content.
TEST_F(PageContextWrapperTest,
       PopulatePageContextWithOrphanFrame_GraftingEnabled) {
  auto page_structure = HtmlPage(
      "Main Title", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin A",
                      Paragraph("Child frame cross-origin text A"),
                      Iframe(TestOrigin::kCrossB,
                             HtmlPage("Child Cross Origin B",
                                      Paragraph("Child frame cross-origin "
                                                "text B")),
                             "iframe_b")),
             "iframe_a"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  // Wait for all frames to load.
  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return frames_manager->GetAllWebFrames().size() == 3;
  }));

  // We use the URL to find the frame because we don't have the frame ID easily
  // exposed by the helper.
  GURL iframe_a_url = page_helper_->GetUrlForId("iframe_a");
  GURL iframe_b_url = page_helper_->GetUrlForId("iframe_b");

  // Sabotage remote frame discovery in frame A (it won't see frame B hence not
  // claim its content which will remain orphan).
  web::WebFrame* iframe_a = nullptr;
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame->GetSecurityOrigin() == url::Origin::Create(iframe_a_url)) {
      iframe_a = frame;
      break;
    }
  }
  ASSERT_TRUE(iframe_a);
  ASSERT_TRUE(iframe_a->ExecuteJavaScript(
      u"Element.prototype.getElementsByTagName = () => []; true"));

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  // Expect text node and iframe_a node. Orphan iframe_b is dropped to prevent
  // duplicate node_id collisions.
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  const optimization_guide::proto::ContentNode* text_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_a_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_b_node = nullptr;

  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT) {
      text_node = &node;
    } else if (node.content_attributes().iframe_data().frame_data().url() ==
               iframe_a_url.spec()) {
      iframe_a_node = &node;
    } else if (node.content_attributes().iframe_data().frame_data().url() ==
               iframe_b_url.spec()) {
      iframe_b_node = &node;
    }
  }

  ASSERT_TRUE(text_node);
  ASSERT_TRUE(iframe_a_node);
  EXPECT_FALSE(iframe_b_node);

  // Verify main frame text.
  EXPECT_EQ(text_node->content_attributes().text_data().text_content(),
            "Main frame text");

  // Verify iframe A.
  EXPECT_EQ(iframe_a_node->content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_a_frame_data =
      iframe_a_node->content_attributes().iframe_data().frame_data();
  EXPECT_EQ(iframe_a_frame_data.title(), "Child Cross Origin A");
  ASSERT_EQ(iframe_a_node->children_nodes_size(), 1);
  const auto& iframe_a_root_node = iframe_a_node->children_nodes(0);
  ASSERT_EQ(iframe_a_root_node.children_nodes_size(), 1);

  const auto& iframe_a_text_node = iframe_a_root_node.children_nodes(0);
  EXPECT_EQ(iframe_a_text_node.content_attributes().text_data().text_content(),
            "Child frame cross-origin text A");
}

// Tests that extraction with frame grafting works across origins with a complex
// frame structure. Remote frame registration is disabled for Iframe D to make
// it an unregistered frame that should be dropped.
//      +----------------------------------+
//      | Main page (Origin M)             |  - Main frame (Origin M)
//      |                                  |    |
//      |   +--------------------------+   |    +-- Iframe A (Origin A)
//      |   | Iframe A (Origin A)      |   |    |     |
//      |   |  +------------------+    |   |    |     +-- Iframe A1 (Origin A)
//      |   |  | Iframe A1        |    |   |    |     |
//      |   |  +------------------+    |   |    |     +-- Iframe B (Origin B)
//      |   |  +------------------+    |   |    |        |
//      |   |  | Iframe B         |    |   |    |        +-- Iframe B1
//      |   |  | (Origin B)       |    |   |    |
//      |   |  |  +------------+  |    |   |    |        |   (Origin B)
//      |   |  |  | Iframe B1  |  |    |   |    |        |
//      |   |  |  +------------+  |    |   |    |        +-- Iframe D
//      |   |  |                  |    |   |    |            (Origin C)
//      |   |  |  +------------+  |    |   |    |            Orphan frame
//      |   |  |  | Iframe D   |  |    |   |    |
//      |   |  |  | (Origin C) |  |    |   |    |
//      |   |  |  +------------+  |    |   |    |
//      |   |  +------------------+    |   |    |
//      |   +--------------------------+   |    |
//      |   +--------------------------+   |    +-- Iframe C (Origin B)
//      |   | Iframe C (Origin B)      |   |
//      |   +--------------------------+   |
//      +----------------------------------+
TEST_F(PageContextWrapperTest,
       PopulatePageContextWithComplexFrameTree_GraftingEnabled) {
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(
          TestOrigin::kCrossA,
          HtmlPage(
              "Child A", Paragraph("Child frame A text"),
              Iframe(TestOrigin::kCrossA,
                     HtmlPage("Child A1", Paragraph("Child frame A1 text"))),
              Iframe(TestOrigin::kCrossB,
                     HtmlPage(
                         "Child B", Paragraph("Child frame B text"),
                         Iframe(TestOrigin::kCrossB,
                                HtmlPage("Child B1", Paragraph("Child frame B1 "
                                                               "text"))),
                         Iframe(TestOrigin::kCrossC,
                                HtmlPage("Child D", Paragraph("Child frame D "
                                                              "text")),
                                "iframe_d")),
                     "iframe_b")),
          "iframe_a"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("Child C", Paragraph("Child frame C text")), "iframe_c"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  // Wait for all 7 frames to load.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 7;
  }));

  GURL iframe_b_url = page_helper_->GetUrlForId("iframe_b");
  GURL iframe_a_url = page_helper_->GetUrlForId("iframe_a");
  GURL iframe_c_url = page_helper_->GetUrlForId("iframe_c");
  GURL iframe_d_url = page_helper_->GetUrlForId("iframe_d");

  // Sabotage remote frame discovery in frame B (it won't see frame B2 hence not
  // claim its content which will remain orphan).
  web::WebFrame* iframe_b = nullptr;
  base::RunLoop find_frame_run_loop;
  std::set<web::WebFrame*> all_frames =
      web_state()
          ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
          ->GetAllWebFrames();
  size_t pending_callbacks = all_frames.size();
  for (web::WebFrame* frame : all_frames) {
    frame->ExecuteJavaScript(
        u"window.location.href",
        base::BindOnce(
            [](web::WebFrame* frame, GURL expected_url,
               web::WebFrame** out_frame, size_t* pending_callbacks,
               base::RepeatingClosure quit_closure, const base::Value* result) {
              if (result && result->is_string()) {
                if (GURL(result->GetString()) == expected_url) {
                  *out_frame = frame;
                  quit_closure.Run();
                  return;
                }
              }
              (*pending_callbacks)--;
              if (*pending_callbacks == 0) {
                quit_closure.Run();
              }
            },
            frame, iframe_b_url, &iframe_b, &pending_callbacks,
            find_frame_run_loop.QuitClosure()));
  }
  find_frame_run_loop.Run();

  ASSERT_TRUE(iframe_b);

  std::string script = base::StringPrintf(R"(
    (() => {
    const originalGetElementsByTagName = Element.prototype.getElementsByTagName;
    Element.prototype.getElementsByTagName = function(tagName) {
      const elements = originalGetElementsByTagName.call(this, tagName);
      if (tagName.toLowerCase() !== 'iframe') {
        return elements;
      }
      return Array.from(elements).filter(el => el.src !== '%s');
    };
    return true;
    })(); true;)",
                                          iframe_d_url.spec().c_str());

  iframe_b->ExecuteJavaScript(base::UTF8ToUTF16(script));

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  // Expect 3 children: main text node, iframe_a node, and iframe_c node.
  // Orphan iframe_d is dropped to prevent duplicate node_id collisions.
  ASSERT_EQ(root_node.children_nodes_size(), 3);

  const optimization_guide::proto::ContentNode* iframe_a_node = nullptr;
  const optimization_guide::proto::ContentNode* iframe_c_node = nullptr;

  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      if (node.content_attributes().iframe_data().frame_data().url() ==
          iframe_a_url.spec()) {
        iframe_a_node = &node;
      } else if (node.content_attributes().iframe_data().frame_data().url() ==
                 iframe_c_url.spec()) {
        iframe_c_node = &node;
      }
    }
  }

  ASSERT_TRUE(iframe_a_node);
  ASSERT_TRUE(iframe_c_node);

  // Verify Iframe A's subtree.
  ASSERT_EQ(iframe_a_node->children_nodes_size(), 1);
  const auto& iframe_a_root = iframe_a_node->children_nodes(0);
  ASSERT_EQ(iframe_a_root.children_nodes_size(), 3);  // text, A1, B

  const auto& iframe_a1_node = iframe_a_root.children_nodes(1);
  EXPECT_EQ(
      iframe_a1_node.content_attributes().iframe_data().frame_data().title(),
      "Child A1");

  const auto& iframe_b_node = iframe_a_root.children_nodes(2);
  EXPECT_EQ(
      iframe_b_node.content_attributes().iframe_data().frame_data().title(),
      "Child B");

  // Verify Iframe B's subtree (nested in A).
  ASSERT_EQ(iframe_b_node.children_nodes_size(), 1);
  const auto& iframe_b_root = iframe_b_node.children_nodes(0);
  ASSERT_EQ(iframe_b_root.children_nodes_size(), 2);  // text, B1

  const auto& iframe_b1_node = iframe_b_root.children_nodes(1);
  EXPECT_EQ(
      iframe_b1_node.content_attributes().iframe_data().frame_data().title(),
      "Child B1");

  // Verify Iframe C's content.
  ASSERT_EQ(iframe_c_node->children_nodes_size(), 1);
  const auto& iframe_c_root = iframe_c_node->children_nodes(0);
  ASSERT_EQ(iframe_c_root.children_nodes_size(), 1);  // text
  EXPECT_EQ(iframe_c_root.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Child frame C text");
}

// Tests extraction when the registration of a cross-origin frame fails.
TEST_F(PageContextWrapperTest, PopulatePageContextWithRegistrationFailure) {
  auto page_structure =
      HtmlPage("Main", Paragraph("Main frame text"),
               Iframe(TestOrigin::kCrossA,
                      HtmlPage("Child Cross Origin",
                               Paragraph("Child frame cross-origin text")),
                      "iframe_cross"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 2;
  }));

  // Sabotage registration in the cross-origin frame by blocking the
  // registration message in the child frame.
  web::WebFrame* child_frame = nullptr;
  for (web::WebFrame* frame :
       web_state()
           ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
           ->GetAllWebFrames()) {
    if (!frame->IsMainFrame()) {
      child_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(child_frame);
  child_frame->ExecuteJavaScript(uR"(
    window.addEventListener('message', function(event) {
        if (event.data && event.data.command === 'registerAsChildFrame') {
            event.stopImmediatePropagation();
            event.preventDefault();
        }
    }, true);
    true;
  )");

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  // This should finish only after the registration timeout expires.
  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // We expect:
  // 1. Main Text.
  // 2. Empty placeholder node (from main frame's iframe tag).
  // Orphan/unregistered child frame is dropped from the tree.
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  // Verify that the content of the unregistered frame was dropped rather than
  // appended directly to the root node.
  bool found_unregistered_frame_text = false;
  for (const auto& node : root_node.children_nodes()) {
    if (node.content_attributes().has_iframe_data()) {
      // Check if it's the full child frame (orphan).
      if (node.children_nodes_size() > 0 &&
          node.children_nodes(0).children_nodes_size() > 0 &&
          node.children_nodes(0)
                  .children_nodes(0)
                  .content_attributes()
                  .text_data()
                  .text_content() == "Child frame cross-origin text") {
        found_unregistered_frame_text = true;
      }
    }
  }
  EXPECT_FALSE(found_unregistered_frame_text);
}

// Tests extraction on a complex page with Rich Extraction.
// This covers the nodes and nesting structures that are currently supported.
//
// Layout:
//      +----------------------------------+
//      | Main page (test_server_)         |  - Main frame (Origin M)
//      |                                  |
//      |   +--------------------------+   |
//      |   | Div (Scrollable)         |   |
//      |   |   - P ("Bold Text")      |   |
//      |   |   - Img                  |   |
//      |   |   - Anchor ("Link")      |   |
//      |   +--------------------------+   |
//      |                                  |
//      |   +--------------------------+   |
//      |   | Iframe (Cross-Origin)    |   |  - Grafted frame
//      |   |   - P ("Child ...")      |   |
//      |   +--------------------------+   |
//      |                                  |
//      |   +--------------------------+   |
//      |   | Iframe (Same-Origin)     |   |  - Same-origin frame
//      |   |   - P ("Child frame 3")  |   |
//      |   +--------------------------+   |
//      +----------------------------------+
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction) {
  auto page_structure = HtmlPage(
      "Test Title",
      RawHtml(
          "<div style='width: 100px; height: 100px; overflow: scroll;' "
          "id='scrollable'>"
          "    <p style='font-weight: bold; font-size: 20px; margin: 0;'>Bold "
          "Text</p>"
          "    <img src='test.png' alt='Test Image' style='width: 50px; "
          "height: "
          "50px; display: block;'>"
          "    <a href='https://example.com' style='display: block;' "
          "       rel=\"noopener noreferrer\">Link</a>"
          "    <div style='width: 200px; height: 200px;'></div>"
          "</div>"
          "<canvas width='10' height='10'></canvas>"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin",
                      Paragraph("Child frame cross-origin text")),
             "iframe_cross"),
      Iframe(TestOrigin::kMain,
             HtmlPage("Child 3", Paragraph("Child frame 3 text")),
             "iframe_same"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Wait for all 3 frames to be available (Main frame + 2 iframes).
  web::WebFramesManager* frames_manager = web_state()->GetWebFramesManager(
      extractor_feature()->GetSupportedContentWorld());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return frames_manager->GetAllWebFrames().size() == 3;
  }));

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  const auto& actual_apc = page_context->annotated_page_content();

  EXPECT_EQ(actual_apc.version(),
            optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);

  EXPECT_EQ(actual_apc.tab_id(),
            web_state()->GetUniqueIdentifier().identifier());

  // Main frame data
  const auto& main_frame = actual_apc.main_frame_data();
  const auto& origin = main_frame.security_origin();
  EXPECT_FALSE(origin.opaque());
  EXPECT_EQ(origin.value(), test_server_.GetOrigin().Serialize());
  EXPECT_EQ(main_frame.title(), "Test Title");
  EXPECT_EQ(main_frame.url(), test_server_.GetURL(kMainPagePath).spec());
  EXPECT_TRUE(main_frame.has_document_identifier());
  EXPECT_FALSE(main_frame.document_identifier().serialized_token().empty());

  const auto& root = actual_apc.root_node();
  EXPECT_EQ(root.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  EXPECT_TRUE(root.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(root.content_attributes().common_ancestor_dom_node_id(), 1);

  ASSERT_EQ(root.children_nodes_size(), 4);

  // Verify root node content.

  // ---------------------------------------------------------
  // Section 1: Div (Scrollable)
  // ---------------------------------------------------------
  //   |   +--------------------------+
  //   |   | Div (Scrollable)         |
  //   |   |   - P ("Bold Text")      |
  //   |   |   - Img                  |
  //   |   |   - Anchor ("Link")      |
  //   |   +--------------------------+
  const auto& div = root.children_nodes(0);
  EXPECT_EQ(div.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_TRUE(div.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(div.content_attributes().common_ancestor_dom_node_id(), 2);

  // Verify Scroller Info.
  ASSERT_TRUE(div.content_attributes().has_interaction_info());
  const auto& div_interaction = div.content_attributes().interaction_info();
  EXPECT_TRUE(div_interaction.has_scroller_info());
  // Content height ~20+50+24+200 > 100.
  EXPECT_GT(div_interaction.scroller_info().scrolling_bounds().height(), 100);
  EXPECT_TRUE(div_interaction.scroller_info().user_scrollable_vertical());
  // Width is 100, content div is 200 wide.
  EXPECT_GT(div_interaction.scroller_info().scrolling_bounds().width(), 100);
  EXPECT_TRUE(div_interaction.scroller_info().user_scrollable_horizontal());

  ASSERT_EQ(div.children_nodes_size(), 3);

  // 1.1 Paragraph
  {
    const auto& p = div.children_nodes(0);
    EXPECT_EQ(p.content_attributes().attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
    EXPECT_TRUE(p.content_attributes().has_common_ancestor_dom_node_id());
    EXPECT_EQ(p.content_attributes().common_ancestor_dom_node_id(), 3);

    ASSERT_EQ(p.children_nodes_size(), 1);
    const auto& p_text = p.children_nodes(0);
    EXPECT_EQ(p_text.content_attributes().attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
    EXPECT_TRUE(p_text.content_attributes().has_common_ancestor_dom_node_id());
    EXPECT_EQ(p_text.content_attributes().common_ancestor_dom_node_id(), 4);
    EXPECT_EQ(p_text.content_attributes().text_data().text_content(),
              "Bold Text");
    EXPECT_TRUE(
        p_text.content_attributes().text_data().text_style().has_emphasis());
    EXPECT_EQ(p_text.content_attributes().text_data().text_style().text_size(),
              optimization_guide::proto::TEXT_SIZE_L);
    EXPECT_FALSE(p_text.content_attributes().has_geometry());
  }

  // 1.2 Image
  const auto& img = div.children_nodes(1);
  EXPECT_EQ(img.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE);
  EXPECT_TRUE(img.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(img.content_attributes().common_ancestor_dom_node_id(), 5);
  EXPECT_EQ(img.content_attributes().image_data().image_caption(),
            "Test Image");

  // 1.3 Anchor
  const auto& a = div.children_nodes(2);
  EXPECT_EQ(a.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  EXPECT_TRUE(a.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(a.content_attributes().common_ancestor_dom_node_id(), 6);
  EXPECT_EQ(a.content_attributes().anchor_data().url(), "https://example.com/");
  const auto& anchor_rel = a.content_attributes().anchor_data().rel();
  ASSERT_EQ(anchor_rel.size(), 2);
  bool has_no_opener = false;
  bool has_no_referrer = false;
  for (const auto& rel : anchor_rel) {
    if (rel == optimization_guide::proto::ANCHOR_REL_NO_OPENER) {
      has_no_opener = true;
    }
    if (rel == optimization_guide::proto::ANCHOR_REL_NO_REFERRER) {
      has_no_referrer = true;
    }
  }
  EXPECT_TRUE(has_no_opener);
  EXPECT_TRUE(has_no_referrer);

  // Verify that there is no interaction info extracted since not in actionable
  // mode and there is no scroller info.
  ASSERT_FALSE(a.content_attributes().has_interaction_info());

  ASSERT_EQ(a.children_nodes_size(), 1);
  const auto& a_text = a.children_nodes(0);
  EXPECT_EQ(a_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_TRUE(a_text.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(a_text.content_attributes().common_ancestor_dom_node_id(), 7);
  EXPECT_EQ(a_text.content_attributes().text_data().text_content(), "Link");
  EXPECT_FALSE(
      a_text.content_attributes().text_data().text_style().has_emphasis());
  EXPECT_EQ(a_text.content_attributes().text_data().text_style().text_size(),
            optimization_guide::proto::TEXT_SIZE_M_DEFAULT);
  EXPECT_FALSE(a_text.content_attributes().has_geometry());

  // ---------------------------------------------------------
  // Section 2: Cross-Origin Iframe (Grafted)
  // ---------------------------------------------------------
  //   |   +--------------------------+
  //   |   | Iframe (Cross-Origin)    |
  //   |   |   - P ("Child ...")      |
  //   |   +--------------------------+
  const auto& iframe = root.children_nodes(2);
  EXPECT_EQ(iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_TRUE(iframe.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(iframe.content_attributes().common_ancestor_dom_node_id(), 9);
  EXPECT_EQ(iframe.content_attributes().iframe_data().frame_data().url(),
            page_helper_->GetUrlForId("iframe_cross").spec());
  EXPECT_EQ(iframe.content_attributes().iframe_data().frame_data().title(),
            "Child Cross Origin");
  EXPECT_TRUE(iframe.content_attributes()
                  .iframe_data()
                  .frame_data()
                  .has_document_identifier());
  EXPECT_FALSE(iframe.content_attributes()
                   .iframe_data()
                   .frame_data()
                   .document_identifier()
                   .serialized_token()
                   .empty());

  ASSERT_EQ(iframe.children_nodes_size(), 1);

  // Grafted root
  const auto& iframe_root = iframe.children_nodes(0);
  EXPECT_EQ(iframe_root.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  EXPECT_TRUE(
      iframe_root.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(iframe_root.content_attributes().common_ancestor_dom_node_id(), 1);

  ASSERT_EQ(iframe_root.children_nodes_size(), 1);

  // 2.1 Paragraph
  {
    const auto& p = iframe_root.children_nodes(0);
    EXPECT_EQ(p.content_attributes().attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
    EXPECT_TRUE(p.content_attributes().has_common_ancestor_dom_node_id());
    EXPECT_EQ(p.content_attributes().common_ancestor_dom_node_id(), 2);

    ASSERT_EQ(p.children_nodes_size(), 1);
    const auto& text = p.children_nodes(0);
    EXPECT_EQ(text.content_attributes().attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
    EXPECT_TRUE(text.content_attributes().has_common_ancestor_dom_node_id());
    EXPECT_EQ(text.content_attributes().common_ancestor_dom_node_id(), 3);
    EXPECT_EQ(text.content_attributes().text_data().text_content(),
              "Child frame cross-origin text");
    EXPECT_FALSE(
        text.content_attributes().text_data().text_style().has_emphasis());
  }

  // ---------------------------------------------------------
  // Section 3: Same-Origin Iframe
  // ---------------------------------------------------------
  //   |   +--------------------------+
  //   |   | Iframe (Same-Origin)     |
  //   |   |   - P ("Child frame 3")  |
  //   |   +--------------------------+
  const auto& same_origin_iframe = root.children_nodes(3);
  EXPECT_EQ(same_origin_iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_TRUE(same_origin_iframe.content_attributes()
                  .has_common_ancestor_dom_node_id());
  EXPECT_EQ(
      same_origin_iframe.content_attributes().common_ancestor_dom_node_id(),
      10);
  EXPECT_EQ(same_origin_iframe.content_attributes()
                .iframe_data()
                .frame_data()
                .title(),
            "Child 3");
  EXPECT_TRUE(same_origin_iframe.content_attributes()
                  .iframe_data()
                  .frame_data()
                  .has_document_identifier());
  EXPECT_FALSE(same_origin_iframe.content_attributes()
                   .iframe_data()
                   .frame_data()
                   .document_identifier()
                   .serialized_token()
                   .empty());
  EXPECT_EQ(
      same_origin_iframe.content_attributes().iframe_data().frame_data().url(),
      page_helper_->GetUrlForId("iframe_same").spec());

  const auto& same_origin_iframe_origin =
      same_origin_iframe.content_attributes()
          .iframe_data()
          .frame_data()
          .security_origin();
  EXPECT_FALSE(same_origin_iframe_origin.opaque());
  EXPECT_EQ(same_origin_iframe_origin.value(),
            test_server_.GetOrigin().Serialize());

  // Verify iframe root.
  ASSERT_EQ(same_origin_iframe.children_nodes_size(), 1);
  const auto& same_origin_iframe_root = same_origin_iframe.children_nodes(0);
  EXPECT_EQ(same_origin_iframe_root.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  EXPECT_TRUE(same_origin_iframe_root.content_attributes()
                  .has_common_ancestor_dom_node_id());
  EXPECT_EQ(same_origin_iframe_root.content_attributes()
                .common_ancestor_dom_node_id(),
            1);
  ASSERT_EQ(same_origin_iframe_root.children_nodes_size(), 1);

  // 3.1 Paragraph

  const auto& same_origin_iframe_p = same_origin_iframe_root.children_nodes(0);
  EXPECT_EQ(same_origin_iframe_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  EXPECT_TRUE(same_origin_iframe_p.content_attributes()
                  .has_common_ancestor_dom_node_id());
  EXPECT_EQ(
      same_origin_iframe_p.content_attributes().common_ancestor_dom_node_id(),
      2);

  ASSERT_EQ(same_origin_iframe_p.children_nodes_size(), 1);
  const auto& same_origin_iframe_text = same_origin_iframe_p.children_nodes(0);
  EXPECT_EQ(same_origin_iframe_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_TRUE(same_origin_iframe_text.content_attributes()
                  .has_common_ancestor_dom_node_id());
  EXPECT_EQ(same_origin_iframe_text.content_attributes()
                .common_ancestor_dom_node_id(),
            3);
  EXPECT_EQ(
      same_origin_iframe_text.content_attributes().text_data().text_content(),
      "Child frame 3 text");

  // ---------------------------------------------------------
  // Section 4: Canvas
  // ---------------------------------------------------------
  const auto& canvas_node = root.children_nodes(1);
  EXPECT_EQ(canvas_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CANVAS);
}

// Tests that all the nested iframes on different origins are put under their
// parent respecting the frame tree when Rich Extraction is enabled and frame
// grafting is enabled.
//
// Layout:
//      +----------------------------------+
//      | Main page (test_server_)         |  - Main frame (Origin M)
//      |   - P ("Main frame text")        |
//      |                                  |
//      |   +--------------------------+   |
//      |   | Iframe (Cross-Origin)    |   |  - Middle frame (Origin A)
//      |   |   - P ("Middle ...")     |   |
//      |   |                          |   |
//      |   |   +------------------+   |   |
//      |   |   | Iframe           |   |   |  - Inner frame (Origin M)
//      |   |   | (Same-Origin)    |   |   |    (Same as Main)
//      |   |   | - P ("Child 3")  |   |   |
//      |   |   +------------------+   |   |
//      |   +--------------------------+   |
//      +----------------------------------+
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_NestedSameCrossOriginFrame) {
  auto page_structure = HtmlPage(
      "Main Frame", Paragraph("Main frame text"),
      Iframe(
          TestOrigin::kCrossA,
          HtmlPage("Middle Frame", Paragraph("Middle frame text"),
                   Iframe(TestOrigin::kMain,
                          HtmlPage("Child 3", Paragraph("Child frame 3 text")),
                          "iframe_inner")),
          "iframe_middle"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = web_state()->GetWebFramesManager(
      extractor_feature()->GetSupportedContentWorld());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return frames_manager->GetAllWebFrames().size() == 3;
  }));

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root = annotated_page_content.root_node();
  ASSERT_EQ(root.children_nodes_size(), 2);

  ASSERT_TRUE(root.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(root.content_attributes().common_ancestor_dom_node_id(), 1);

  // ---------------------------------------------------------
  // Section 1: Paragraph (Main Frame)
  // ---------------------------------------------------------
  //   |   - P ("Main frame text")        |
  {
    const auto& p = root.children_nodes(0);
    ASSERT_TRUE(p.content_attributes().has_common_ancestor_dom_node_id());
    EXPECT_EQ(p.content_attributes().common_ancestor_dom_node_id(), 2);

    EXPECT_EQ(p.content_attributes().attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
    ASSERT_EQ(p.children_nodes_size(), 1);
    const auto& p_text = p.children_nodes(0);
    EXPECT_EQ(p_text.content_attributes().text_data().text_content(),
              "Main frame text");
  }

  // ---------------------------------------------------------
  // Section 2: Middle Frame (Grafted)
  // ---------------------------------------------------------
  //   |   +--------------------------+   |
  //   |   | Iframe (Cross-Origin)    |   |  - Middle frame (Origin A)
  //   |   |   - P ("Middle ...")     |   |
  //   |   |                          |   |
  //   |   |   +------------------+   |   |
  //   |   |   | Iframe           |   |   |  - Inner frame (Origin M)
  //   |   |   | (Same-Origin)    |   |   |    (Same as Main)
  //   |   |   | - P ("Child 3")  |   |   |
  //   |   |   +------------------+   |   |
  //   |   +--------------------------+   |
  const auto& middle_frame_node = root.children_nodes(1);
  ASSERT_TRUE(
      middle_frame_node.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(
      middle_frame_node.content_attributes().common_ancestor_dom_node_id(), 4);

  EXPECT_EQ(middle_frame_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_EQ(
      middle_frame_node.content_attributes().iframe_data().frame_data().title(),
      "Middle Frame");

  // Verify Middle Frame Layout:
  // - Root (Grafted Root)
  // - Paragraph ("Middle frame text")
  // - Inner Frame (Grafted)

  ASSERT_GE(middle_frame_node.children_nodes_size(), 1);
  const auto& middle_frame_root = middle_frame_node.children_nodes(0);
  ASSERT_TRUE(
      middle_frame_root.content_attributes().has_common_ancestor_dom_node_id());

  // Cross-Origin Root -> Resets to 1.
  EXPECT_EQ(
      middle_frame_root.content_attributes().common_ancestor_dom_node_id(), 1);

  EXPECT_EQ(middle_frame_root.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);

  ASSERT_GE(middle_frame_root.children_nodes_size(), 2);

  // 2.1 Paragraph (Middle Frame)
  {
    const auto& middle_p = middle_frame_root.children_nodes(0);
    ASSERT_TRUE(
        middle_p.content_attributes().has_common_ancestor_dom_node_id());
    EXPECT_EQ(middle_p.content_attributes().common_ancestor_dom_node_id(), 2);

    EXPECT_EQ(middle_p.content_attributes().attribute_type(),
              optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);

    ASSERT_GE(middle_p.children_nodes_size(), 1);
    EXPECT_EQ(middle_p.children_nodes(0)
                  .content_attributes()
                  .text_data()
                  .text_content(),
              "Middle frame text");
  }

  // ---------------------------------------------------------
  // Section 3: Inner Frame (Grafted inside Middle)
  // ---------------------------------------------------------
  const auto& inner_frame_node = middle_frame_root.children_nodes(1);
  ASSERT_TRUE(
      inner_frame_node.content_attributes().has_common_ancestor_dom_node_id());
  // Iframe structure in Middle Frame follows P (ID 2) + P Text (ID 3).
  // So Iframe should be ID 4.
  EXPECT_EQ(inner_frame_node.content_attributes().common_ancestor_dom_node_id(),
            4);

  EXPECT_EQ(inner_frame_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_EQ(
      inner_frame_node.content_attributes().iframe_data().frame_data().title(),
      "Child 3");

  // Verify Inner Frame.
  // Origin M again, BUT nested inside Origin A.
  // The synchronous `window.parent` walk from Inner M stops at A (security).
  // So Inner M CANNOT see Outer M's ID map.
  // Inner M should start a NEW ID sequence (reset).

  ASSERT_GE(inner_frame_node.children_nodes_size(), 1);
  const auto& inner_frame_root = inner_frame_node.children_nodes(0);
  ASSERT_TRUE(
      inner_frame_root.content_attributes().has_common_ancestor_dom_node_id());

  // Isolated M -> Resets to 1.
  EXPECT_EQ(inner_frame_root.content_attributes().common_ancestor_dom_node_id(),
            1);

  EXPECT_EQ(inner_frame_root.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);

  ASSERT_GE(inner_frame_root.children_nodes_size(), 1);
  const auto& inner_p = inner_frame_root.children_nodes(0);
  ASSERT_TRUE(inner_p.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(inner_p.content_attributes().common_ancestor_dom_node_id(), 2);

  EXPECT_EQ(inner_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_GE(inner_p.children_nodes_size(), 1);
  EXPECT_EQ(
      inner_p.children_nodes(0).content_attributes().text_data().text_content(),
      "Child frame 3 text");
}

// Tests that when populating for rich extraction, a valid child frame is
// grafted into the main frame, while a child frame without a LocalFrameToken
// (std::nullopt) is dropped and not appended to the root node.
TEST_F(PageContextWrapperTest,
       PopulateForRichExtraction_ChildFrameWithoutTokenDropped) {
  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:web_state()
                                            config:config
                                completionCallback:base::DoNothing()];

  const std::string valid_child_remote_id = std::string(32, 'a');
  const std::string valid_child_local_id = std::string(32, 'b');
  autofill::LocalFrameToken main_token(base::UnguessableToken::Create());
  autofill::RemoteFrameToken valid_child_remote_token(
      *autofill::DeserializeJavaScriptFrameId(valid_child_remote_id));
  autofill::LocalFrameToken valid_child_local_token(
      *autofill::DeserializeJavaScriptFrameId(valid_child_local_id));

  // Main Frame: Contains a text paragraph and an iframe placeholder.
  base::DictValue main_dict = base::test::ParseJsonDict(base::StringPrintf(
      R"({
        "rootNode": {
          "contentAttributes": {
            "domNodeId": 1,
            "attributeType": %d
          },
          "childrenNodes": [
            {
              "contentAttributes": {
                "domNodeId": 2,
                "attributeType": %d
              },
              "childrenNodes": [{
                "contentAttributes": {
                  "domNodeId": 3,
                  "attributeType": %d,
                  "textInfo": { "textContent": "Main frame text" }
                }
              }]
            },
            {
              "contentAttributes": {
                "domNodeId": 4,
                "attributeType": %d,
                "iframeData": {
                  "remoteFrameToken": {
                    "value": "%s"
                  },
                  "url": "https://valid.example.com/"
                }
              }
            }
          ]
        }
      })",
      optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT,
      optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH,
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT,
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME,
      valid_child_remote_id.c_str()));
  [wrapper populateForRichExtractionWithValue:main_dict
                               securityOrigin:url::Origin()
                                  isMainFrame:YES
                              localFrameToken:main_token];

  // Working Child Frame (with a valid LocalFrameToken).
  base::DictValue valid_child_dict =
      base::test::ParseJsonDict(base::StringPrintf(
          R"({
    "rootNode": {
      "contentAttributes": {
        "domNodeId": 1,
        "attributeType": %d
      },
      "childrenNodes": [{
        "contentAttributes": {
          "domNodeId": 2,
          "attributeType": %d,
          "textInfo": { "textContent": "Valid child text" }
        }
      }]
    }
  })",
          optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT,
          optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT));
  [wrapper populateForRichExtractionWithValue:valid_child_dict
                               securityOrigin:url::Origin::Create(GURL(
                                                  "https://valid.example.com/"))
                                  isMainFrame:NO
                              localFrameToken:valid_child_local_token];

  // Null-Token Child Frame (with std::nullopt).
  base::DictValue null_token_child_dict =
      base::test::ParseJsonDict(base::StringPrintf(
          R"({
    "rootNode": {
      "contentAttributes": {
        "domNodeId": 1,
        "attributeType": %d
      },
      "childrenNodes": [{
        "contentAttributes": {
          "domNodeId": 2,
          "attributeType": %d,
          "textInfo": { "textContent": "Null token frame text" }
        }
      }]
    }
  })",
          optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT,
          optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT));
  [wrapper populateForRichExtractionWithValue:null_token_child_dict
                               securityOrigin:url::Origin::Create(GURL(
                                                  "https://null.example.com/"))
                                  isMainFrame:NO
                              localFrameToken:std::nullopt];

  // Resolve frame grafting.
  autofill::ChildFrameRegistrar* registrar =
      autofill::ChildFrameRegistrar::GetOrCreateForWebState(web_state());
  ASSERT_TRUE(registrar);
  registrar->RegisterMapping(valid_child_remote_token, valid_child_local_token);

  optimization_guide::proto::AnnotatedPageContent* apc =
      [wrapper rootAPCNodeForTesting];
  ASSERT_TRUE(apc);

  ResolveCrossSiteFrameContent(
      [wrapper grafterForTesting], registrar,
      /*include_same_site_only=*/false, apc,
      web_state()->GetWebFramesManager(web::ContentWorld::kPageContentWorld));

  // Verify the entire tree makeup:
  // Root contains exactly 2 children: (1) Main text paragraph, (2) Grafted
  // iframe. The null-token frame is completely dropped and does not appear in
  // the tree.
  const auto& root_node = apc->root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  // Child 0: Main frame paragraph
  EXPECT_EQ(root_node.children_nodes(0)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Main frame text");

  // Child 1: Valid grafted iframe
  const auto& iframe_node = root_node.children_nodes(1);
  EXPECT_EQ(iframe_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(iframe_node.children_nodes_size(), 1);
  EXPECT_EQ(iframe_node.children_nodes(0)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Valid child text");
}

// Tests that the ancestor mapping is correct.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_AncestorMapping) {
  auto page_structure =
      HtmlPage("Pruning Test",
               RawHtml("<ul><li>Child 1</li><li>Child 2</li></ul>"
                       "<figure><span><p>Deep Child</p></span></figure>"));

  std::string html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  auto page_context = std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& root_node = page_context->annotated_page_content().root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  const auto& list_node = root_node.children_nodes(0);
  EXPECT_EQ(list_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_UNORDERED_LIST);

  // If pruning was broken (list removed from map), items would attach to root,
  // making list empty.
  ASSERT_EQ(list_node.children_nodes_size(), 2);

  EXPECT_EQ(list_node.children_nodes(0).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LIST_ITEM);
  EXPECT_EQ(list_node.children_nodes(1).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LIST_ITEM);

  // Check that the ignored 'span' was skipped and 'p' attached to 'figure'.
  const auto& figure_node = root_node.children_nodes(1);
  EXPECT_EQ(figure_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  ASSERT_EQ(figure_node.children_nodes_size(), 1);

  const auto& p_node = figure_node.children_nodes(0);
  EXPECT_EQ(p_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_EQ(1, p_node.children_nodes_size());
  ASSERT_EQ(
      p_node.children_nodes(0).content_attributes().text_data().text_content(),
      "Deep Child");
}

// Tests that the extraction logic correctly handles visibility:
// - Invisible containers with visible content are KEPT.
// - Visible containers with invisible content are KEPT.
// - Invisible containers with no visible content are PRUNED.
// - Invisible leaf nodes (Img, Input) are SKIPPED.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_Visibility) {
  auto page_structure = HtmlPage(
      "RichExtraction_Visibility",
      // 1. Invisible Container with Visible Content -> KEPT
      RawHtml("<div style='visibility:hidden'><p "
              "style='visibility:visible'>Visible Paragraph in Hidden "
              "Div</p></div>"),
      // 2. Invisible Container with Hidden Content -> PRUNED
      RawHtml("<div style='visibility:hidden'><p style='display:none'>Hidden "
              "Paragraph</p></div>"),
      // 3. Invisible Leaf -> SKIPPED
      RawHtml("<img src='hidden.png' style='visibility:hidden'>"),
      // 4. Visible Leaf -> KEPT
      RawHtml("<img src='visible.png'>"),
      // 5. Deeply Nested Invisible Containers with Visible Content -> KEPT
      RawHtml("<div style='visibility:hidden'><section "
              "style='visibility:hidden'><p style='visibility:visible'>Deep "
              "Visible Paragraph</p></section></div>"),
      // 6. Invisible Input (Leaf) -> SKIPPED
      RawHtml(
          "<input type='text' value='hidden input' style='visibility:hidden'>"),
      // 7. Visible Container with Hidden Content -> KEPT
      RawHtml("<div style='width: 100px; height: 100px; overflow: scroll; "
              "visibility:visible'><p style='visibility:hidden'>Hidden "
              "Paragraph</p></div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Expected Children of Root:
  // 1. P (Visible Paragraph in Hidden Div)
  // 2. Img (visible.png)
  // 3. P (Deep Visible Paragraph)
  // 4. Div (Visible generic container with hidden content)
  // Hidden items (Img, Input, Hidden P) are skipped/pruned.
  ASSERT_EQ(root_node.children_nodes_size(), 4);

  // Verify Child 1: P
  const auto& child1 = root_node.children_nodes(0);
  EXPECT_EQ(child1.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_EQ(child1.children_nodes_size(), 1);
  EXPECT_EQ(
      child1.children_nodes(0).content_attributes().text_data().text_content(),
      "Visible Paragraph in Hidden Div");

  // Verify Child 2: Img
  const auto& child2 = root_node.children_nodes(1);
  EXPECT_EQ(child2.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE);

  // Verify Child 3: Container (section)
  const auto& child3 = root_node.children_nodes(2);
  EXPECT_EQ(child3.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  ASSERT_EQ(child3.children_nodes_size(), 1);

  // Verify Child 3's child: P
  const auto& child3_p = child3.children_nodes(0);
  EXPECT_EQ(child3_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_EQ(child3_p.children_nodes_size(), 1);
  EXPECT_EQ(child3_p.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Deep Visible Paragraph");

  // Verify Child 4: DIV
  const auto& child4 = root_node.children_nodes(3);
  EXPECT_EQ(child4.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  ASSERT_EQ(child4.children_nodes_size(), 0);
}

// Tests that `visibility:collapse` hides content like `visibility:hidden`, so
// text the user can't see isn't sent as page content (matching Blink, which
// only extracts `visibility:visible` content).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_VisibilityCollapse) {
  auto page_structure = HtmlPage(
      "RichExtraction_VisibilityCollapse",
      RawHtml("<div style='visibility:collapse'>Collapsed div text</div>"),
      RawHtml("<table>"
              "<tr style='visibility:collapse'><td>Collapsed row text</td></tr>"
              "<tr><td>Visible row text</td></tr>"
              "</table>"),
      RawHtml("<input type='text' value='collapsed input' "
              "style='visibility:collapse'>"),
      RawHtml("<div style='visibility:collapse'><p "
              "style='visibility:visible'>Visible paragraph in collapsed "
              "div</p></div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& root_node =
      response.value()->annotated_page_content().root_node();

  std::vector<std::string> annotated_texts;
  AppendAnnotatedText(root_node, annotated_texts);
  EXPECT_THAT(annotated_texts,
              testing::UnorderedElementsAre("Visible row text",
                                            "Visible paragraph in collapsed "
                                            "div"));
  EXPECT_EQ(FindFirstFormControlNode(root_node), nullptr);
}

// Tests that styles in a same-origin iframe are computed correctly.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_Visibility_OnSameOriginIframe) {
  // Use srcdoc to define same-origin content inline.
  // 1. Hidden Div (display: none) -> Should be strictly skipped/rejected.
  // 2. Visible Div (visibility: visible) -> Content should be extracted.
  std::string srcdoc_content =
      "<div style='display: none'><p>Hidden Content</p></div>"
      "<div style='visibility: visible'><p>Visible Content</p></div>";

  auto page_structure =
      HtmlPage("SameOriginIframe_StyleIsolation",
               RawHtml("<iframe srcdoc=\"" + srcdoc_content + "\"></iframe>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& root_node =
      response.value()->annotated_page_content().root_node();

  // Validate structure: Root -> Iframe.
  ASSERT_GT(root_node.children_nodes_size(), 0);
  const auto& iframe_node = root_node.children_nodes(0);
  EXPECT_EQ(iframe_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  // Validate the inner structure of the iframe based on layout changes.
  // The invisible div enclosing 'Hidden Content' gets rejected, leaving only
  // the 'Visible Content'.
  ASSERT_EQ(iframe_node.children_nodes_size(), 1);
  const auto& iframe_body_node = iframe_node.children_nodes(0);
  EXPECT_EQ(iframe_body_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);

  ASSERT_EQ(iframe_body_node.children_nodes_size(), 1);
  const auto& p_node = iframe_body_node.children_nodes(0);
  EXPECT_EQ(p_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);

  ASSERT_EQ(p_node.children_nodes_size(), 1);
  const auto& text_node = p_node.children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(),
            "Visible Content");
}

// Tests that the extraction logic respects the maximum recursion depth limit.
// Nested frames beyond the limit should not be extracted.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_DepthLimit_Saturation) {
  // Create a deeply nested structure of DIVs to test the depth limit.
  // We want to exceed the limit slightly.
  //
  // MAX_APC_RESPONSE_DEPTH = 200.
  // MAX_APC_NODE_DEPTH = 10
  // Max Apc Response Depth = MAX_APC_RESPONSE_DEPTH - MAX_APC_NODE_DEPTH =
  // 190 Min Depth Cost per node = 2
  //
  // Max apc node depth = 190/2 = 95
  std::string deep_html;
  // Pick a number of divs that will exceed the depth limit (100 > 95) where
  // truncation will occur.
  const int kDivCount = 100;
  for (int i = 1; i <= kDivCount; ++i) {
    deep_html +=
        base::StringPrintf("<div style=\"overflow:scroll\">Depth %d", i);
  }
  for (int i = 1; i <= kDivCount; ++i) {
    deep_html += "</div>";
  }

  auto page_structure = HtmlPage("Deep Page", RawHtml(deep_html));
  std::string html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  optimization_guide::proto::PageContext page_context =
      std::move(*response.value());
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Verify that the first node starting from the root is a div node.
  ASSERT_EQ(1, root_node.children_nodes_size());
  ASSERT_EQ(root_node.children_nodes(0).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);

  // Start walking from the first div node as the root so we start the depth
  // counter at 1.
  int actual_depth = 1;
  const optimization_guide::proto::ContentNode* lastDivNode =
      &root_node.children_nodes(0);
  const optimization_guide::proto::ContentNode* parentOfLastDivNode =
      lastDivNode;

  // Get the last container node (div) in the apc tree and update parent.
  while (lastDivNode->children_nodes_size() > 1) {
    parentOfLastDivNode = lastDivNode;
    lastDivNode = &lastDivNode->children_nodes(1);
    actual_depth++;
  }

  // Verify that the tree was cut off at depth 95 (190 / 2).
  EXPECT_EQ(95, actual_depth);
  EXPECT_EQ(optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
            lastDivNode->content_attributes().attribute_type());

  // The parent of the last div node should be at depth 94 (one level above).
  // We can't verify the depth id of the last div node because it was
  // truncated.
  EXPECT_EQ("Depth 94", parentOfLastDivNode->children_nodes(0)
                            .content_attributes()
                            .text_data()
                            .text_content());
}

// Tests that no truncation takes place below the depth limit.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_DepthLimit_BelowSaturation) {
  // Create a deeply nested structure of DIVs to test the depth limit.
  // We want to be slighly below the limit so no truncation occurs.
  //
  // MAX_APC_RESPONSE_DEPTH = 200.
  // MAX_APC_NODE_DEPTH = 10
  // Max Apc Response Depth = MAX_APC_RESPONSE_DEPTH - MAX_APC_NODE_DEPTH =
  // 190 Min Depth Cost per APC node object = 2
  //
  // Max apc node depth = 190/2 = 95
  std::string deep_html;
  const int kDivCount = 90;
  for (int i = 1; i <= kDivCount; ++i) {
    deep_html +=
        base::StringPrintf("<div style=\"overflow:scroll\">Depth %d", i);
  }
  deep_html += "</div>";
  for (int i = 1; i <= kDivCount; ++i) {
    deep_html += "</div>";
  }

  auto page_structure = HtmlPage("Deep Page Safe", RawHtml(deep_html));
  std::string html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  optimization_guide::proto::PageContext page_context =
      std::move(*response.value());
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Verify that the first node starting from the root is a div node.
  ASSERT_EQ(1, root_node.children_nodes_size());
  ASSERT_EQ(root_node.children_nodes(0).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);

  // Start walking from the first div node as the root so we start the depth
  // counter at 1.
  int actual_depth = 1;
  const optimization_guide::proto::ContentNode* lastDivNode =
      &root_node.children_nodes(0);
  const optimization_guide::proto::ContentNode* parentOfLastDivNode =
      lastDivNode;

  // Get the last container node (div) in the apc tree and update parent.
  while (lastDivNode->children_nodes_size() > 1) {
    parentOfLastDivNode = lastDivNode;
    lastDivNode = &lastDivNode->children_nodes(1);
    actual_depth++;
  }

  // Verify that the tree is complete reaching a depth of 90.
  EXPECT_EQ(90, actual_depth);
  EXPECT_EQ(optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER,
            lastDivNode->content_attributes().attribute_type());

  // Sanity Check: The parent of the last div node should be at depth 89 (one
  // level above).
  EXPECT_EQ("Depth 89", parentOfLastDivNode->children_nodes(0)
                            .content_attributes()
                            .text_data()
                            .text_content());

  // The last node should be complete and at depth 90, not truncated, hence
  // contain a text node.
  ASSERT_EQ(1, lastDivNode->children_nodes_size());
  EXPECT_EQ("Depth 90", lastDivNode->children_nodes(0)
                            .content_attributes()
                            .text_data()
                            .text_content());
}

// Tests that text transforms and masking are applied correctly.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_Text_PasswordMaskingAndTransforms) {
  auto page_structure = HtmlPage(
      "RichExtraction_Text_PasswordMaskingAndTransforms",
      RawHtml("<div style='text-transform: uppercase'>uppercase</div>"),
      RawHtml("<div style='-webkit-text-security: disc'>password</div>"),
      RawHtml("<div style='text-transform: uppercase; -webkit-text-security: "
              "square'>both</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(3, root_node.children_nodes_size());

  // 1. Uppercase Div
  const auto& uppercase_div = root_node.children_nodes(0);
  EXPECT_EQ("UPPERCASE",
            uppercase_div.content_attributes().text_data().text_content());

  // 2. Password Disc Div
  const auto& password_div = root_node.children_nodes(1);
  std::string bullet = "\u2022";
  std::string expected_password_mask = "";
  for (size_t i = 0; i < MASKED_TEXT_LENGTH; ++i) {
    expected_password_mask += bullet;
  }
  EXPECT_EQ(expected_password_mask,
            password_div.content_attributes().text_data().text_content());

  // 3. Both (Uppercase + Square) Div
  const auto& both_div = root_node.children_nodes(2);
  std::string square = "\u25A0";
  std::string expected_both_mask = "";
  for (size_t i = 0; i < MASKED_TEXT_LENGTH; ++i) {
    expected_both_mask += square;
  }
  EXPECT_EQ(expected_both_mask,
            both_div.content_attributes().text_data().text_content());
}

// Tests text extraction with collapsible whitespaces where whitespaces are
// collapsed in normal whitespace but preserved in pre and pre-line.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_Text_CollapsibleWhitespaces) {
  auto page_structure =
      HtmlPage("RichExtraction_Text_CollapsibleWhitespaces",
               // Should be pruned (normal whitespace collapsing)
               RawHtml("<div style='white-space: normal'>   </div>"),
               // Should be preserved
               RawHtml("<div style='white-space: pre'>   </div>"),
               // Should be preserved
               RawHtml("<div style='white-space: pre-wrap'> </div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // The first div is pruned, so we expect only 2 text nodes from the other
  // divs. The Diks themselves are generic containers and are skipped,
  // promoting text to root.
  ASSERT_EQ(2, root_node.children_nodes_size());

  // 1. Pre (3 spaces)
  const auto& pre_node = root_node.children_nodes(0);
  EXPECT_EQ("   ", pre_node.content_attributes().text_data().text_content());

  // 2. Pre-wrap (1 space)
  const auto& pre_wrap_node = root_node.children_nodes(1);
  EXPECT_EQ(" ", pre_wrap_node.content_attributes().text_data().text_content());
}

// Tests text extraction with collapsible newlines where newlines are collapsed
// with normal whitespace styles but preserved in pre and pre-line.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_Text_CollapsibleNewlines) {
  auto page_structure =
      HtmlPage("RichExtraction_Text_CollapsibleNewlines",
               // Should be pruned (normal whitespace collapsing)
               RawHtml("<div style='white-space: normal'>\n\n</div>"),
               // Should be preserved
               RawHtml("<div style='white-space: pre'>\n</div>"),
               // Should be preserved (pre-line preserves newlines)
               RawHtml("<div style='white-space: pre-line'>\n</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // The first div is pruned.
  ASSERT_EQ(2, root_node.children_nodes_size());

  // 1. Pre (\n)
  const auto& pre_node = root_node.children_nodes(0);
  EXPECT_EQ("\n", pre_node.content_attributes().text_data().text_content());

  // 2. Pre-line (\n)
  const auto& pre_line_node = root_node.children_nodes(1);
  EXPECT_EQ("\n",
            pre_line_node.content_attributes().text_data().text_content());
}

// Tests the assignment of dom node ids in a complex nested cross-origin frame
// tree. Layout: Main (M) -> Frame 1 (A) -> Frame 2 (A) -> Frame 3 (B) -> Frame
// 4 (C) -> Frame 5 (M). This verifies that each frame has its own map of dom
// node ids, even when they are on the same origin.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_DomeNodeId_ComplexFrameNesting) {
  // Layout: Main (M) -> Frame 1 (A) -> Frame 2 (A) -> Frame 3 (B) -> Frame 4
  // (C) -> Frame 5 (M)
  auto page_structure = HtmlPage(
      "Main M", Paragraph("Main M"),
      Iframe(
          TestOrigin::kCrossA,
          HtmlPage(
              "Frame 1 A", Paragraph("Frame 1 A"),
              Iframe(
                  TestOrigin::kCrossA,
                  HtmlPage(
                      "Frame 2 A", Paragraph("Frame 2 A"),
                      Iframe(TestOrigin::kCrossB,
                             HtmlPage(
                                 "Frame 3 B", Paragraph("Frame 3 B"),
                                 Iframe(TestOrigin::kCrossC,
                                        HtmlPage(
                                            "Frame 4 C", Paragraph("Frame 4 C"),
                                            Iframe(TestOrigin::kMain,
                                                   HtmlPage("Frame 5 M",
                                                            Paragraph("Frame "
                                                                      "5 M")),
                                                   "frame5_m")),
                                        "frame4_c")),
                             "frame3_b")),
                  "frame2_a")),
          "frame1_a"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Wait for 6 frames (Main + 5 iframes).
  auto* frames_manager = web_state()->GetWebFramesManager(
      extractor_feature()->GetSupportedContentWorld());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(20), ^{
    return frames_manager->GetAllWebFrames().size() == 6;
  }));

  std::unique_ptr<optimization_guide::proto::PageContext> page_context;
  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config,
      ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      },
      base::Seconds(10));

  ASSERT_TRUE(response.has_value());
  page_context = std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root = annotated_page_content.root_node();

  // Verification

  // 1. Main M
  // Expected IDs: Root(1), P(2), PText(3), Iframe(4).
  ASSERT_TRUE(root.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(root.content_attributes().common_ancestor_dom_node_id(), 1);

  ASSERT_GE(root.children_nodes_size(), 2);
  const auto& main_p = root.children_nodes(0);
  EXPECT_EQ(main_p.content_attributes().common_ancestor_dom_node_id(), 2);

  ASSERT_EQ(main_p.children_nodes_size(), 1);
  const auto& main_p_text = main_p.children_nodes(0);
  EXPECT_EQ(main_p_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(main_p_text.content_attributes().common_ancestor_dom_node_id(), 3);

  const auto& frame1_node = root.children_nodes(1);  // Iframe structure
  EXPECT_EQ(frame1_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_EQ(frame1_node.content_attributes().common_ancestor_dom_node_id(), 4);

  // 2. Frame 1 A (Resets - Isolated)
  // Expected IDs: Root(1), P(2), PText(3), Iframe(4).
  ASSERT_GE(frame1_node.children_nodes_size(), 1);
  const auto& frame1_root = frame1_node.children_nodes(0);
  EXPECT_EQ(frame1_root.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  EXPECT_EQ(frame1_root.content_attributes().common_ancestor_dom_node_id(), 1);
  ASSERT_GE(frame1_root.children_nodes_size(), 2);

  const auto& frame1_p = frame1_root.children_nodes(0);
  EXPECT_EQ(frame1_p.content_attributes().common_ancestor_dom_node_id(), 2);
  const auto& frame1_p_text = frame1_p.children_nodes(0);
  EXPECT_EQ(frame1_p_text.content_attributes().common_ancestor_dom_node_id(),
            3);

  const auto& frame2_node = frame1_root.children_nodes(1);
  EXPECT_EQ(frame2_node.content_attributes().common_ancestor_dom_node_id(), 4);

  // 3. Frame 2 A (Resets - Isolated from Frame 1 A)
  // Expected IDs: Root(1), P(2), PText(3), Iframe(4).
  ASSERT_GE(frame2_node.children_nodes_size(), 1);
  const auto& frame2_root = frame2_node.children_nodes(0);
  EXPECT_EQ(frame2_root.content_attributes().common_ancestor_dom_node_id(), 1);
  ASSERT_GE(frame2_root.children_nodes_size(), 2);
  const auto& frame2_p = frame2_root.children_nodes(0);
  EXPECT_EQ(frame2_p.content_attributes().common_ancestor_dom_node_id(), 2);
  const auto& frame2_p_text = frame2_p.children_nodes(0);
  EXPECT_EQ(frame2_p_text.content_attributes().common_ancestor_dom_node_id(),
            3);

  const auto& frame3_node = frame2_root.children_nodes(1);
  EXPECT_EQ(frame3_node.content_attributes().common_ancestor_dom_node_id(), 4);

  // 4. Frame 3 B (Resets - Isolated)
  // Expected IDs: Root(1), P(2), PText(3), Iframe(4).
  ASSERT_GE(frame3_node.children_nodes_size(), 1);
  const auto& frame3_root = frame3_node.children_nodes(0);
  EXPECT_EQ(frame3_root.content_attributes().common_ancestor_dom_node_id(), 1);
  ASSERT_GE(frame3_root.children_nodes_size(), 2);

  const auto& frame3_p = frame3_root.children_nodes(0);
  EXPECT_EQ(frame3_p.content_attributes().common_ancestor_dom_node_id(), 2);
  const auto& frame3_p_text = frame3_p.children_nodes(0);
  EXPECT_EQ(frame3_p_text.content_attributes().common_ancestor_dom_node_id(),
            3);

  const auto& frame4_node = frame3_root.children_nodes(1);
  EXPECT_EQ(frame4_node.content_attributes().common_ancestor_dom_node_id(), 4);

  // 5. Frame 4 C (Resets - Isolated)
  // Expected IDs: Root(1), P(2), PText(3), Iframe(4).
  ASSERT_GE(frame4_node.children_nodes_size(), 1);
  const auto& frame4_root = frame4_node.children_nodes(0);
  EXPECT_EQ(frame4_root.content_attributes().common_ancestor_dom_node_id(), 1);
  ASSERT_GE(frame4_root.children_nodes_size(), 2);

  const auto& frame4_p = frame4_root.children_nodes(0);
  EXPECT_EQ(frame4_p.content_attributes().common_ancestor_dom_node_id(), 2);
  const auto& frame4_p_text = frame4_p.children_nodes(0);
  EXPECT_EQ(frame4_p_text.content_attributes().common_ancestor_dom_node_id(),
            3);

  const auto& frame5_node = frame4_root.children_nodes(1);
  EXPECT_EQ(frame5_node.content_attributes().common_ancestor_dom_node_id(), 4);

  // 6. Frame 5 M (Resets - Isolated from Main M)
  // Expected IDs: Root(1), P(2), PText(3).
  ASSERT_GE(frame5_node.children_nodes_size(), 1);
  const auto& frame5_root = frame5_node.children_nodes(0);
  EXPECT_EQ(frame5_root.content_attributes().common_ancestor_dom_node_id(), 1);
  ASSERT_GE(frame5_root.children_nodes_size(), 1);

  const auto& frame5_p = frame5_root.children_nodes(0);
  EXPECT_EQ(frame5_p.content_attributes().common_ancestor_dom_node_id(), 2);
  const auto& frame5_p_text = frame5_p.children_nodes(0);
  EXPECT_EQ(frame5_p_text.content_attributes().common_ancestor_dom_node_id(),
            3);
}

// Tests that frame selections are correctly extracted from multiple frames
// simultaneously (Main frame, Same-origin iframe, Cross-origin iframe).
//
// The page layout is as follows:
//      +-----------------------------------------+
//      | Main page (Origin M)                    |
//      | - Selection: "Main frame text"          |
//      |                                         |
//      |   +--------------------------+          |
//      |   | Iframe 1 (Origin M)      |          |
//      |   | - Selection:             |          |
//      |   |   "Same origin text"     |          |
//      |   +--------------------------+          |
//      |                                         |
//      |   +--------------------------+          |
//      |   | Iframe 2 (Origin A)      |          |
//      |   | - Selection:             |          |
//      |   |   "Cross origin text"    |          |
//      |   +--------------------------+          |
//      +-----------------------------------------+
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcV2_FrameInteractionInfo) {
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kMain,
             HtmlPage("Child Same Origin", Paragraph("Same origin text")),
             "iframe_same"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin", Paragraph("Cross origin text")),
             "iframe_cross"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Wait for all 3 frames to load (Main, Same, Cross)
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(10), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 3;
  }));

  // Helper to select and focus text in a frame
  auto select_text = [](web::WebFrame* frame, const std::string& text) {
    NSString* script =
        [NSString stringWithFormat:
                      @"(function() {"
                      // Mock hasFocus() because the test web view isn't truly
                      // focused by the OS. This avoids test flakiness.
                      @"  Document.prototype.hasFocus = () => true;"
                      @"  const p = Array.from(document.querySelectorAll('p'))"
                      @"    .find(p => p.innerText.includes('%s'));"
                      @"  if (!p) return;"
                      @"  p.tabIndex = 0;"
                      @"  p.focus();"
                      @"  const range = document.createRange();"
                      @"  const node = p.firstChild;"
                      @"  range.selectNode(node);"
                      @"  const selection = window.getSelection();"
                      @"  selection.removeAllRanges();"
                      @"  selection.addRange(range);"
                      @"})()",
                      text.c_str()];
    frame->ExecuteJavaScript(base::SysNSStringToUTF16(script));
  };

  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);

  GURL iframe_same_url = page_helper_->GetUrlForId("iframe_same");
  GURL iframe_cross_url = page_helper_->GetUrlForId("iframe_cross");

  // Do selection in each frame by URL
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame->IsMainFrame()) {
      select_text(frame, "Main frame text");
    } else if (frame->GetUrl() == iframe_same_url) {
      select_text(frame, "Same origin text");
    } else if (frame->GetUrl() == iframe_cross_url) {
      select_text(frame, "Cross origin text");
    }
  }

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // 1. Verify Main Frame Selection
  const auto& main_frame_data = annotated_page_content.main_frame_data();
  EXPECT_TRUE(main_frame_data.frame_interaction_info().has_selection());
  EXPECT_EQ(
      main_frame_data.frame_interaction_info().selection().selected_text(),
      "Main frame text");
  EXPECT_TRUE(main_frame_data.frame_interaction_info().has_focused_node_id());

  const optimization_guide::proto::ContentNode* same_origin_iframe_node =
      &root_node.children_nodes(1);
  const optimization_guide::proto::ContentNode* cross_iframe_node =
      &root_node.children_nodes(2);

  ASSERT_TRUE(cross_iframe_node);
  EXPECT_TRUE(cross_iframe_node->content_attributes()
                  .iframe_data()
                  .frame_data()
                  .frame_interaction_info()
                  .has_selection());
  EXPECT_EQ(cross_iframe_node->content_attributes()
                .iframe_data()
                .frame_data()
                .frame_interaction_info()
                .selection()
                .selected_text(),
            "Cross origin text");
  EXPECT_TRUE(cross_iframe_node->content_attributes()
                  .iframe_data()
                  .frame_data()
                  .frame_interaction_info()
                  .has_focused_node_id());

  ASSERT_TRUE(same_origin_iframe_node);
  EXPECT_TRUE(same_origin_iframe_node->content_attributes()
                  .iframe_data()
                  .frame_data()
                  .frame_interaction_info()
                  .has_selection());
  EXPECT_EQ(same_origin_iframe_node->content_attributes()
                .iframe_data()
                .frame_data()
                .frame_interaction_info()
                .selection()
                .selected_text(),
            "Same origin text");
  EXPECT_TRUE(same_origin_iframe_node->content_attributes()
                  .iframe_data()
                  .frame_data()
                  .frame_interaction_info()
                  .has_focused_node_id());
}

// Tests focus extraction across frame boundaries.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_FrameData_FocusedNodeIdsMultipleFrames) {
  // Create a page where focusing an element in an iframe should also make
  // that iframe the focused element in the main frame.
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Child Cross Origin",
                      RawHtml("<p id='cross_p'>Cross origin text</p>")),
             "iframe_cross"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(10), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 2;
  }));

  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);

  GURL iframe_cross_url = page_helper_->GetUrlForId("iframe_cross");

  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  web::WebFrame* cross_frame = nullptr;

  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame->GetUrl() == iframe_cross_url) {
      cross_frame = frame;
    }
  }

  ASSERT_TRUE(main_frame);
  ASSERT_TRUE(cross_frame);

  // Focus the paragraph inside the cross-origin iframe.
  // This should:
  // 1. Set cross_frame.activeElement = paragraph
  // 2. Set main_frame.activeElement = <iframe>
  NSString* script = @"(function() { "
                     // Mock hasFocus() because the test web view isn't truly
                     // focused by the OS. This avoids test flakiness.
                     @"  Document.prototype.hasFocus = () => true; "
                     @"  const p = document.getElementById('cross_p');"
                     @"  if (!p) return;"
                     @"  p.tabIndex = 0;"
                     @"  p.focus();"
                     @"  window.focus();"
                     @"})()";
  cross_frame->ExecuteJavaScript(base::SysNSStringToUTF16(script));
  main_frame->ExecuteJavaScript(
      base::SysNSStringToUTF16(@"(function() { Document.prototype.hasFocus = "
                               @"() => true; })();"));

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  const auto& main_frame_data = annotated_page_content.main_frame_data();

  // 1. Verify Main Frame Focus (should be the iframe node)
  EXPECT_TRUE(main_frame_data.frame_interaction_info().has_focused_node_id());
  const optimization_guide::proto::ContentNode* iframe_node =
      &root_node.children_nodes(1);
  EXPECT_EQ(main_frame_data.frame_interaction_info().focused_node_id(),
            iframe_node->content_attributes().common_ancestor_dom_node_id());

  // 2. Verify Cross Origin Iframe Focus (should be the paragraph)
  EXPECT_TRUE(iframe_node->content_attributes()
                  .iframe_data()
                  .frame_data()
                  .frame_interaction_info()
                  .has_focused_node_id());
  const auto& cross_origin_root = iframe_node->children_nodes(0);
  const auto& cross_origin_p_node = cross_origin_root.children_nodes(0);
  EXPECT_EQ(
      iframe_node->content_attributes()
          .iframe_data()
          .frame_data()
          .frame_interaction_info()
          .focused_node_id(),
      cross_origin_p_node.content_attributes().common_ancestor_dom_node_id());
}

// Tests that the page interaction info is correctly populated for the main
// frame.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PageInteractionInfo) {
  auto page_structure =
      HtmlPage("Main", RawHtml("<input id='myInput' type='text'>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Focus the input.
  CallJavascript("document.getElementById('myInput').focus();");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& page_interaction_info =
      annotated_page_content.page_interaction_info();

  EXPECT_TRUE(page_interaction_info.has_focused_node_id());
  // Verify that there is a valid node ID assigned to the focused node.
  EXPECT_GT(page_interaction_info.focused_node_id(), 0);
}

// Tests that interactive nodes (focused) are forced into the APC tree even if
// they are generic containers that would normally be flattened.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_RichExtraction_GenericContainer_IncludeInteractiveNodes) {
  // A generic div is usually skipped (flattened) by the extraction logic.
  // Giving it tabindex='-1' makes it focusable.
  // We focus it, so it SHOULD be included in the tree as a CONTAINER with the
  // new logic.
  auto page_structure =
      HtmlPage("Main", RawHtml("<div id='target' tabindex='-1'>Target</div>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript("document.getElementById('target').focus();");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  const auto& interaction = apc.page_interaction_info();

  ASSERT_TRUE(interaction.has_focused_node_id());
  int focused_id = interaction.focused_node_id();
  EXPECT_GT(focused_id, 0);

  // Traverse tree to find the focused node.
  const auto& root_node = apc.root_node();
  const optimization_guide::proto::ContentNode* target_node = nullptr;
  for (const auto& child : root_node.children_nodes()) {
    if (child.content_attributes().common_ancestor_dom_node_id() ==
        focused_id) {
      target_node = &child;
      break;
    }
  }

  ASSERT_TRUE(target_node) << "Focused node with ID " << focused_id
                           << " not found in APC tree";
  EXPECT_EQ(target_node->content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);

  ASSERT_EQ(target_node->children_nodes_size(), 1);
  const auto& text_node = target_node->children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(),
            "Target");
}

// Tests that tags with annotated roles (e.g. <main>, <header>, <article>)
// are correctly identified as generic containers.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_GenericContainer_AnnotatedRoles) {
  // A generic div is usually flattened. But <main> has an annotated role
  // (kMain) so it should be preserved as a container.
  auto page_structure =
      HtmlPage("Main", RawHtml("<main id='target'>Target</main>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  const auto& root_node = apc.root_node();

  // Root should contain the <main> node as a container
  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& main_node = root_node.children_nodes(0);

  EXPECT_EQ(main_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);

  // Verify the annotated role is attached
  ASSERT_EQ(main_node.content_attributes().annotated_roles_size(), 1);
  EXPECT_EQ(main_node.content_attributes().annotated_roles(0),
            optimization_guide::proto::ANNOTATED_ROLE_MAIN);

  // The container should have the text node as a child
  ASSERT_EQ(main_node.children_nodes_size(), 1);
  const auto& text_node = main_node.children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(),
            "Target");
}

TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_Text_Size) {
  auto page_structure =
      HtmlPage("RichExtraction_Text_Size",
               RawHtml("<div style=\"font-size: 16px\">"
                       "<p style=\"font-size: 32px\">Extra Large</p>"
                       "<p style=\"font-size: 19px\">Large</p>"
                       "<p style=\"font-size: 16px\">Medium</p>"
                       "<p style=\"font-size: 11px\">Small</p>"
                       "<p style=\"font-size: 10px\">Extra Small</p>"
                       "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(5, root_node.children_nodes_size());

  const std::vector<optimization_guide::proto::TextSize> expected_sizes = {
      optimization_guide::proto::TEXT_SIZE_XL,         // "Extra Large"
      optimization_guide::proto::TEXT_SIZE_L,          // "Large"
      optimization_guide::proto::TEXT_SIZE_M_DEFAULT,  // "Medium"
      optimization_guide::proto::TEXT_SIZE_S,          // "Small"
      optimization_guide::proto::TEXT_SIZE_XS,         // "Extra Small"
  };

  for (size_t i = 0; i < expected_sizes.size(); ++i) {
    const auto& p_node = root_node.children_nodes(i);
    ASSERT_EQ(p_node.children_nodes_size(), 1);
    const auto& text_node = p_node.children_nodes(0);
    EXPECT_EQ(
        expected_sizes[i] != optimization_guide::proto::TEXT_SIZE_M_DEFAULT,
        text_node.content_attributes()
            .text_data()
            .text_style()
            .has_text_size());
    EXPECT_EQ(static_cast<int>(expected_sizes[i]),
              static_cast<int>(text_node.content_attributes()
                                   .text_data()
                                   .text_style()
                                   .text_size()));
  }
}

// Tests that rich extraction collapses inline whitespace across block, `<br>`,
// and atomic-inline boundaries, emits visible `<br>` elements as `"\n"`, and
// sets `TextStyle.preserves_whitespace` for `pre`, `pre-wrap`, and
// `break-spaces`.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_RenderedWhitespace) {
  auto page_structure =
      HtmlPage("RichExtraction_RenderedWhitespace",
               RawHtml("<p><span>Hello</span> <span>world</span></p>"
                       "<p><span>Hello</span>.</p>"
                       "<p><b>in</b>line</p>"
                       "<p>Hello <br> world</p>"
                       "<p>  foo\n  bar  </p>"
                       "<pre>  a\tb\n  c</pre>"
                       "<p style=\"white-space: pre-line\">  a   b\n  c</p>"
                       "<p style=\"white-space: pre-wrap\">  pw  </p>"
                       "<p style=\"white-space: break-spaces\">  bs  </p>"
                       "<p>a <button>  Click  </button> b</p>"
                       "<p>a <span style=\"display: none\">x</span> b</p>"
                       "<p>a <span style=\"position: absolute\"></span>b</p>"
                       "<p>Hello <br style=\"visibility: hidden\"> world</p>"
                       "<p>a <span id=\"shadow-host\"></span> b</p>"
                       "<p style=\"-webkit-text-security: disc\">\n  "
                       "<span>1234</span>\n</p>"
                       "<p style=\"-webkit-text-security: disc\">"
                       "<span>a</span> <span>b</span></p>"
                       "<div style=\"white-space: pre\">&#13;</div>"
                       "<pre>a&#13;&#10;b&#12;c</pre>"
                       "<p><input type=\"button\" "
                       "style=\"white-space: normal\" "
                       "value=\"  Click   Me  \"></p>"
                       "<p>a <span style=\"display: contents; "
                       "position: absolute\"></span> b</p>"
                       "<p>a <math><mrow><mi>x</mi></mrow></math> b</p>"
                       "<p>a <ruby>x<rt>y</rt></ruby> b</p>"
                       "<p><span>a</span>"
                       "<a href=\"#\" style=\"visibility: hidden\">"
                       "<span style=\"visibility: visible\"> </span></a>"
                       "<span style=\"position: absolute\">x</span>"
                       "<span>b</span></p>"
                       "<p><span>a</span><span id=\"shadow-host-hidden\">"
                       "</span><span>b</span></p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());
  CallJavascript("document.getElementById('shadow-host')"
                 ".attachShadow({mode: 'open'})"
                 ".innerHTML = '<span> hi </span>';"
                 "document.getElementById('shadow-host-hidden')"
                 ".attachShadow({mode: 'open'})"
                 ".innerHTML = "
                 "'<a href=\"#\" style=\"visibility: hidden\">"
                 "<span style=\"visibility: visible\"> </span></a>';");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());
  EXPECT_TRUE(
      page_context->annotated_page_content().has_emits_rendered_whitespace());
  EXPECT_TRUE(
      page_context->annotated_page_content().emits_rendered_whitespace());

  const auto& root = page_context->annotated_page_content().root_node();
  ASSERT_EQ(root.children_nodes_size(), 23);

  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(
      root.children_nodes(0), {"Hello", " ", "world"}, "spaced"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(1), {"Hello", "."}, "punct"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(2), {"in", "line"}, "intra-word"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(root.children_nodes(3),
                                             {"Hello", "\n", "world"}, "br"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(4), {"foo bar"}, "collapsed"));
  ExpectPreservesWhitespace(root.children_nodes(4).children_nodes(0), false,
                            "collapsed");
  EXPECT_EQ(
      root.children_nodes(5).content_attributes().text_data().text_content(),
      "  a\tb\n  c");
  ExpectPreservesWhitespace(root.children_nodes(5), true, "pre");
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(6), {"a b\nc"}, "pre-line"));
  ExpectPreservesWhitespace(root.children_nodes(6).children_nodes(0), false,
                            "pre-line");
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(7), {"  pw  "}, "pre-wrap"));
  ExpectPreservesWhitespace(root.children_nodes(7).children_nodes(0), true,
                            "pre-wrap");
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(8), {"  bs  "}, "break-spaces"));
  ExpectPreservesWhitespace(root.children_nodes(8).children_nodes(0), true,
                            "break-spaces");

  const auto& btn_p = root.children_nodes(9);
  ASSERT_EQ(btn_p.children_nodes_size(), 3);
  EXPECT_EQ(
      btn_p.children_nodes(0).content_attributes().text_data().text_content(),
      "a ");
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(btn_p.children_nodes(1), {"Click"}, "button"));
  EXPECT_EQ(
      btn_p.children_nodes(2).content_attributes().text_data().text_content(),
      " b");

  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(10), {"a ", "b"}, "display-none"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(11), {"a ", "b"}, "abs-pos"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(root.children_nodes(12),
                                             {"Hello", "world"}, "hidden-br"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(
      root.children_nodes(13), {"a ", "hi ", "b"}, "inline-shadow-host"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(
      root.children_nodes(14), {"\u2022\u2022\u2022\u2022\u2022\u2022\u2022"},
      "masked-indentation-dropped"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(15),
                         {"\u2022\u2022\u2022\u2022\u2022\u2022\u2022", " ",
                          "\u2022\u2022\u2022\u2022\u2022\u2022\u2022"},
                         "masked-inter-element-space"));
  // `<div style="white-space: pre">&#13;</div>` is stripped and emits no node.
  EXPECT_EQ(
      root.children_nodes(16).content_attributes().text_data().text_content(),
      "a\nbc");
  ASSERT_EQ(root.children_nodes(17).children_nodes_size(), 1);
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(
      root.children_nodes(17).children_nodes(0), {"Click Me"}, "input-button"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(root.children_nodes(18),
                                             {"a ", "b"}, "display-contents"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(19), {"a ", "x", " b"}, "math"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(root.children_nodes(20),
                                             {"a ", "x", "y", " b"}, "ruby"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(
      root.children_nodes(21), {"a", " ", "x", "b"}, "pruned-oof-space"));
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(
      root.children_nodes(22), {"a", " ", "b"}, "pruned-shadow-space"));
}

// Tests that `<br>` inside `contenteditable` in actionable mode emits a plain
// `TEXT("\n")` node with geometry and no element metadata, matching Blink's
// `BreakElementEmitsPlainTextWithoutElementData`.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ActionableBrInContentEditable) {
  auto page_structure = HtmlPage(
      "ActionableBr",
      RawHtml("<div contenteditable=\"true\">Hello"
              "<br role=\"presentation\" title=\"line\" aria-hidden=\"true\">"
              "World</div>"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value());
  const auto& root = response.value()->annotated_page_content().root_node();
  ASSERT_EQ(root.children_nodes_size(), 1);
  const auto& editable = root.children_nodes(0);
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(editable, {"Hello", "\n", "World"}, "editable-br"));
  const auto& br_attrs = editable.children_nodes(1).content_attributes();
  EXPECT_FALSE(br_attrs.has_interaction_info());
  EXPECT_TRUE(br_attrs.label().empty());
  EXPECT_FALSE(br_attrs.has_aria_role());
  EXPECT_FALSE(br_attrs.is_ad_related());
  EXPECT_TRUE(br_attrs.has_geometry());
}

// Tests that light extraction and the `kPageContextPreserveRenderedWhitespace`
// kill switch leave `emits_rendered_whitespace` unset and preserve legacy
// whitespace/break behavior.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RenderedWhitespace_LightAndKillSwitchOff) {
  auto page_structure =
      HtmlPage("RenderedWhitespaceOff",
               RawHtml("<p><span>Hello</span> <span>world</span></p>"
                       "<p>a<br>b</p>"
                       "<pre>  x</pre>"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig light_config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(false).Build();
  PageContextWrapperCallbackResponse light_response =
      RunPageContextWrapperWithConfig(
          web_state(), light_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(light_response.has_value());
  ASSERT_TRUE(light_response.value());
  EXPECT_FALSE(light_response.value()
                   ->annotated_page_content()
                   .has_emits_rendered_whitespace());

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kPageContextPreserveRenderedWhitespace);

  PageContextWrapperConfig rich_config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();
  PageContextWrapperCallbackResponse rich_response =
      RunPageContextWrapperWithConfig(
          web_state(), rich_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(rich_response.has_value());
  ASSERT_TRUE(rich_response.value());
  const auto& apc = rich_response.value()->annotated_page_content();
  EXPECT_FALSE(apc.has_emits_rendered_whitespace());
  const auto& root = apc.root_node();
  ASSERT_EQ(root.children_nodes_size(), 3);
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(0), {"Hello", "world"}, "spaced"));
  ASSERT_NO_FATAL_FAILURE(
      ExpectTextChildren(root.children_nodes(1), {"a", "b"}, "br"));
  ExpectPreservesWhitespace(root.children_nodes(2), false, "pre");
}

// Tests that active selection offsets map into collapsed text_content offsets
// when leading/internal whitespace is collapsed.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_SelectionOffsetsCollapsed) {
  auto page_structure = HtmlPage(
      "Selection", RawHtml("<p id='p' tabindex='0'>\n  Hello   world  </p>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript("const p = document.getElementById('p');"
                 "p.focus();"
                 "const range = document.createRange();"
                 "range.setStart(p.firstChild, 11);"
                 "range.setEnd(p.firstChild, 16);"
                 "const sel = window.getSelection();"
                 "sel.removeAllRanges();"
                 "sel.addRange(range);");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& apc = page_context->annotated_page_content();
  ASSERT_EQ(apc.root_node().children_nodes_size(), 1);
  ASSERT_NO_FATAL_FAILURE(ExpectTextChildren(apc.root_node().children_nodes(0),
                                             {"Hello world"}, "collapsed"));

  const auto& frame_info = apc.main_frame_data().frame_interaction_info();
  ASSERT_TRUE(frame_info.has_selection());
  EXPECT_EQ(frame_info.selection().selected_text(), "world");
  EXPECT_EQ(frame_info.selection().start_offset(), 6);
  EXPECT_EQ(frame_info.selection().end_offset(), 11);
}

// Tests that selection offsets clamp after trailing-space trimming, map into
// deferred inter-element spaces, and drop spaces before `\n` in
// `white-space: pre-line`.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_SelectionOffsetsEdgeCases) {
  auto page_structure = HtmlPage(
      "SelectionEdges",
      RawHtml("<p id='trim'>\n  Hello   world  </p>"
              "<p id='pending'><span>Hello</span>   <span>world</span></p>"
              "<p id='preline' style='white-space: pre-line'>a  \nb</p>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  struct Case {
    const char* name;
    const char* js;
    int expected_start;
    int expected_end;
  };
  static constexpr Case kCases[] = {
      {"trailing-space-clamp",
       "(() => {"
       "const n = document.getElementById('trim').firstChild;"
       "const r = document.createRange();"
       "r.setStart(n, 11); r.setEnd(n, 18);"
       "const s = window.getSelection(); s.removeAllRanges(); s.addRange(r);"
       "})();",
       6, 11},
      {"commit-pending-space",
       "(() => {"
       "const n = document.getElementById('pending').childNodes[1];"
       "const r = document.createRange();"
       "r.setStart(n, 0); r.setEnd(n, 3);"
       "const s = window.getSelection(); s.removeAllRanges(); s.addRange(r);"
       "})();",
       0, 1},
      {"pre-line-lookahead",
       "(() => {"
       "const n = document.getElementById('preline').firstChild;"
       "const r = document.createRange();"
       "r.setStart(n, 0); r.setEnd(n, 2);"
       "const s = window.getSelection(); s.removeAllRanges(); s.addRange(r);"
       "})();",
       0, 1},
  };

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();
  for (const Case& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    CallJavascript(test_case.js);
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(), config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
            });
    ASSERT_TRUE(response.has_value());
    ASSERT_TRUE(response.value());
    const auto& frame_info = response.value()
                                 ->annotated_page_content()
                                 .main_frame_data()
                                 .frame_interaction_info();
    ASSERT_TRUE(frame_info.has_selection());
    EXPECT_EQ(frame_info.selection().start_offset(), test_case.expected_start);
    EXPECT_EQ(frame_info.selection().end_offset(), test_case.expected_end);
  }
}

// Tests that the wrapper correctly extracts Viewport Geometry.
TEST_F(PageContextWrapperTest, PopulatePageContext_ViewportGeometry) {
  // Set a page that will have a viewport with a surface bigger than 0.
  auto page_structure = HtmlPage("Viewport", Paragraph("Testing Viewport"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  EXPECT_TRUE(annotated_page_content.has_viewport_geometry());
  const auto& viewport = annotated_page_content.viewport_geometry();
  EXPECT_EQ(viewport.x(), 0);
  EXPECT_EQ(viewport.y(), 0);
  // Verify that there is a window with a surface bigger than 0.
  EXPECT_GT(viewport.width(), 0);
  EXPECT_GT(viewport.height(), 0);
}

namespace {

// Viewport tag that gives test pages a mobile layout at a zoom scale of 1.
constexpr char kMobileViewportMetaTag[] =
    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">";

// Zoom scale of `kMobileViewportMetaTag`, and the maximum difference from it
// for the web view to show a page with that tag. A desktop-width layout is
// shown at a zoom scale far below it, e.g. 0.38.
constexpr CGFloat kMobileLayoutZoomScale = 1;
constexpr CGFloat kMobileLayoutZoomScaleTolerance = 0.01;

// Doctype that renders a test page in standards mode rather than quirks mode.
constexpr char kStandardsModeDoctype[] = "<!DOCTYPE html>";

// Body of a short page. `body` keeps its default margins, so its box is inset
// from the viewport.
constexpr char kShortPageBody[] = "<p>Short page</p>";

// Text of the button of the fixed-only page.
constexpr char kFixedButtonText[] = "FixedButton";

// Text of the button of the absolute-only page.
constexpr char kAbsoluteButtonText[] = "AbsoluteButton";

// Height (in CSS px) of the long page's `body`, which is taller than the
// viewport.
constexpr int kLongPageBodyHeight = 2000;

// Margin (in CSS px) above the long page's last paragraph. It is larger than
// the viewport height, which puts the paragraph below the fold.
constexpr int kBelowTheFoldMargin = 1500;

// Height (in CSS px) of the overflow-hidden `body` and top margin of its
// overflowed paragraph. Both are smaller than the viewport height so the
// paragraph sits inside the viewport but outside `body`'s box.
constexpr int kClippedBodyHeight = 50;
constexpr int kOverflowedChildMarginTop = 200;

// Texts of the long page's paragraphs above and below the fold.
constexpr char kAboveTheFoldText[] = "AboveTheFold";
constexpr char kBelowTheFoldText[] = "BelowTheFold";

// Id of the long page's paragraph above and below the fold.
constexpr char kAboveTheFoldId[] = "above-the-fold";
constexpr char kBelowTheFoldId[] = "below-the-fold";
constexpr char kFixedBelowTheFoldId[] = "fixed-below-the-fold";

// Text of the paragraph of the same-origin iframe.
constexpr char kIframeParagraphText[] = "IframeParagraph";

// Maximum difference (in points at 1x zoom) between the viewport geometry
// scaled by the zoom scale and the screenshot size; 1 pixel of viewport
// rounding scales to `kScreenshotExtentTolerancePt * ZoomScale()` points.
constexpr CGFloat kScreenshotExtentTolerancePt = 1;

// Tolerance when comparing `window.visualViewport.scale` to the scroll view's
// `zoomScale`.
constexpr CGFloat kZoomScaleTolerance = 0.01;

// Maximum difference (in pixels) between `window.visualViewport.width` (which
// WebKit rounds to whole pixels) and the layout viewport width at rest.
constexpr double kVisualViewportWidthRoundingTolerance = 1.0;

// Pinch-zoom factor applied to the scroll view in zoom tests.
constexpr CGFloat kPinchZoomScale = 2.0;

// Vertical pan fraction of the layout viewport height when zoomed to 2x,
// shifting the visual viewport to the bottom half of the layout viewport
// (`[50vh, 100vh]`).
constexpr double kZoomedPanTopFraction = 0.5;

// Vertical offset (in `vh` of the unzoomed layout viewport) that sits inside
// the unzoomed layout viewport (< 100vh) but below the fold of a 2x zoomed
// visual viewport (> 50vh).
constexpr int kZoomedOutElementTopVh = 75;

// Width and height (in `vw` / `vh` of the unzoomed layout viewport) of a
// same-origin iframe that extends beyond a 2x zoomed visual viewport (> 50%)
// while remaining inside the unzoomed layout viewport (< 100%).
constexpr int kZoomedIframeExtentPercent = 80;

// Top offset (in `vh` of the iframe's viewport) of the bottom paragraph inside
// the tall iframe, placing it inside the iframe's own viewport and inside the
// unzoomed main-frame layout viewport, but below the 2x zoomed main-frame
// visual viewport.
constexpr int kIframeBottomParagraphTopVh = 85;

// Returns the body of a single-page app whose content is all `position:
// fixed`, so that `body` has no in-flow content and a height of 0 in standards
// mode.
std::string FixedOnlyPageBody() {
  return base::StrCat({"<style>body { margin: 0; }</style>"
                       "<div style=\"position: fixed; inset: 0;\">"
                       "<button style=\"position: fixed;\">",
                       kFixedButtonText, "</button></div>"});
}

// Returns the body of a single-page app whose content is all `position:
// absolute`, so that `body` has no in-flow content and a height of 0 in
// standards mode.
std::string AbsoluteOnlyPageBody() {
  return base::StrCat({"<style>body { margin: 0; }</style>"
                       "<div style=\"position: absolute; inset: 0;\">"
                       "<button>",
                       kAbsoluteButtonText, "</button></div>"});
}

// Returns the body of a page that is `kLongPageBodyHeight` tall, with a
// paragraph at the top and another one `kBelowTheFoldMargin` further down.
std::string LongPageBody() {
  return base::StringPrintf("<style>body { height: %dpx; }</style><p>%s</p>"
                            "<p id=\"%s\" style=\"margin-top: %dpx;\">%s</p>",
                            kLongPageBodyHeight, kAboveTheFoldText,
                            kBelowTheFoldId, kBelowTheFoldMargin,
                            kBelowTheFoldText);
}

// Returns the body of a page like `LongPageBody()` whose `<html>` and `body`
// both hide their overflow, like the scroll lock of a modal dialog. In quirks
// mode, that makes `body` a scroll container, which leaves the document
// without a `scrollingElement`.
std::string ScrollLockedLongPageBody() {
  return base::StrCat(
      {"<style>html, body { overflow: hidden; }</style>", LongPageBody()});
}

// Returns the body of a standards-mode page where `body` is a short
// `overflow: hidden` container (`kClippedBodyHeight` tall) and `html` is tall
// enough that `body` does not propagate its overflow to the viewport. The
// second paragraph sits at `kOverflowedChildMarginTop` (inside the viewport,
// but below `body`'s bottom edge).
std::string OverflowHiddenBodyPageBody() {
  return base::StringPrintf(
      "<style>"
      "html { overflow: scroll; }"
      "body { height: %dpx; overflow: hidden; margin: 0; }"
      "</style>"
      "<p>%s</p>"
      "<p id=\"%s\" style=\"margin-top: %dpx;\">%s</p>",
      kClippedBodyHeight, kAboveTheFoldText, kBelowTheFoldId,
      kOverflowedChildMarginTop, kBelowTheFoldText);
}

// Returns the body of a page with a same-origin `srcdoc` iframe, whose own
// `body` keeps its default margins.
std::string SrcdocIframePageBody() {
  return base::StrCat(
      {"<iframe srcdoc=\"<p>", kIframeParagraphText, "</p>\"></iframe>"});
}

// Returns the body of a page with one paragraph at the top-left and both an
// in-flow/positioned paragraph and a `position: fixed` element at
// `kZoomedOutElementTopVh` (inside the unzoomed layout viewport, but outside
// the top half of a 2x zoomed visual viewport).
std::string ZoomablePageBody() {
  return base::StringPrintf(
      "<style>body { margin: 0; height: 100vh; }</style>"
      "<p id=\"%s\" style=\"margin: 0;\">%s</p>"
      "<p id=\"%s\" style=\"position: absolute; top: %dvh; margin: 0;\">%s</p>"
      "<p id=\"%s\" style=\"position: fixed; top: %dvh; margin: 0;\">%s</p>",
      kAboveTheFoldId, kAboveTheFoldText, kBelowTheFoldId,
      kZoomedOutElementTopVh, kBelowTheFoldText, kFixedBelowTheFoldId,
      kZoomedOutElementTopVh, kFixedButtonText);
}

// Returns the body of a page with a same-origin `srcdoc` iframe spanning
// `kZoomedIframeExtentPercent` of the unzoomed viewport, containing one
// paragraph near the top and another near the bottom of the iframe.
std::string TallSameOriginIframePageBody() {
  return base::StringPrintf(
      "<style>body { margin: 0; }</style>"
      "<iframe style=\"border: 0; width: %dvw; height: %dvh;\" "
      "srcdoc=\"<style>body { margin: 0; }</style>"
      "<p>%s</p>"
      "<p id='%s' style='margin-top: %dvh;'>%s</p>\"></iframe>",
      kZoomedIframeExtentPercent, kZoomedIframeExtentPercent, kAboveTheFoldText,
      kBelowTheFoldId, kIframeBottomParagraphTopVh, kBelowTheFoldText);
}

// Returns success if `box` is (0, 0, `viewport.width()`, `viewport.height()`).
testing::AssertionResult IsViewportBox(
    const optimization_guide::proto::BoundingRect& box,
    const optimization_guide::proto::BoundingRect& viewport) {
  if (box.x() == 0 && box.y() == 0 && box.width() == viewport.width() &&
      box.height() == viewport.height()) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << "Box (" << box.x() << ", " << box.y() << ", " << box.width() << "x"
         << box.height() << ") does not cover the " << viewport.width() << "x"
         << viewport.height() << " viewport.";
}

// Returns the first `TEXT` node of the subtree of `node` whose text is `text`,
// or nullptr if there is none.
const optimization_guide::proto::ContentNode* FindTextNode(
    const optimization_guide::proto::ContentNode& node,
    std::string_view text) {
  const auto& attributes = node.content_attributes();
  if (attributes.attribute_type() ==
          optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT &&
      attributes.text_data().text_content() == text) {
    return &node;
  }
  for (const auto& child : node.children_nodes()) {
    if (const optimization_guide::proto::ContentNode* found =
            FindTextNode(child, text)) {
      return found;
    }
  }
  return nullptr;
}

// Returns the size (in points) of the base64 PNG screenshot `encoded_png`
// captured at `display_scale`, or `CGSizeZero` if it cannot be decoded.
CGSize ScreenshotSizeInPoints(const std::string& encoded_png,
                              CGFloat display_scale) {
  std::string png_bytes;
  if (!base::Base64Decode(encoded_png, &png_bytes)) {
    return CGSizeZero;
  }
  UIImage* image =
      [UIImage imageWithData:[NSData dataWithBytes:png_bytes.data()
                                            length:png_bytes.size()]];
  // Decoded PNGs have a scale of 1, so their size is in pixels.
  return CGSizeMake(image.size.width / display_scale,
                    image.size.height / display_scale);
}

}  // namespace

// Test fixture for the viewport-aligned annotated page content geometry.
class PageContextWrapperViewportGeometryTest : public PageContextWrapperTest {
 protected:
  // Modes in which a test page renders.
  enum class DocumentMode { kStandards, kQuirks };

  void SetUp() override {
    PageContextWrapperTest::SetUp();
    // Disable UIKit's automatic safe-area content-inset adjustment so the
    // scroll view's `adjustedContentInset` matches the web view's zero
    // `obscuredContentInsets` in this unit test fixture (where
    // `FullscreenMediator` is not attached).
    web_state()
        ->GetWebViewProxy()
        .scrollViewProxy.contentInsetAdjustmentBehavior =
        UIScrollViewContentInsetAdjustmentNever;
  }

  void TearDown() override {
    // Drain autoreleased WebKit and UIKit objects (such as `CRWWebController`,
    // `WKWebView`, and `WKWebsiteDataStore`) before `temp_dir_` and
    // `task_environment_` are destroyed by `~PageContextWrapperTest()`;
    // otherwise they are held by `PlatformTest`'s outer autorelease pool and
    // tear down during the next test's initial page load.
    @autoreleasepool {
      scoped_window_.Get().rootViewController = nil;
      autofill_manager_injector_.reset();
      autofill_client_.reset();
      autofill_agent_ = nil;
      web_state_.reset();
      profile_.reset();
    }
    base::RunLoop().RunUntilIdle();
    PageContextWrapperTest::TearDown();
  }

  // Loads a page with a mobile layout, `body_html` and `mode`, and waits until
  // the web view shows it with that layout.
  void LoadMobilePage(const std::string& body_html, DocumentMode mode) {
    std::string html = base::StrCat(
        {mode == DocumentMode::kStandards ? kStandardsModeDoctype : "",
         "<html><head><title>Viewport</title>", kMobileViewportMetaTag,
         "</head><body>", body_html, "</body></html>"});
    @autoreleasepool {
      web::test::LoadHtml(base::SysUTF8ToNSString(html), web_state());
    }
    // The scroll view of the web view can lag behind the page for a few
    // presentation updates after the load, notably on the first load of a test
    // process: it can keep UIKit's default state, then show an earlier
    // desktop-width layout, e.g. at a zoom scale of 0.38. Tests read
    // `ZoomScale()` after an extraction, so the scroll view must show the page
    // by then. A wait that times out means the viewport tag did not land.
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout,
        ^{
          return IsShowingMobileLayout() &&
                 std::fabs(EvaluateNumber("window.visualViewport.scale") -
                           kMobileLayoutZoomScale) <= kZoomScaleTolerance;
        }))
        << "The web view shows the page at a zoom scale of " << ZoomScale()
        << ".";
  }

  // Runs a rich actionable extraction, optionally capturing a live screenshot
  // like the actor's tab observation.
  PageContextWrapperCallbackResponse ExtractActionablePageContext(
      bool include_snapshot = false) {
    PageContextWrapperConfigBuilder builder;
    builder.SetUseRichExtraction(true).SetUseRichExtractionWithActionable(true);
    if (include_snapshot) {
      builder.SetSnapshotCachePolicy(
          PageContextWrapperConfig::SnapshotCachePolicy::kBypassCache);
    }
    return RunPageContextWrapperWithConfig(
        web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
          wrapper.shouldGetAnnotatedPageContent = YES;
          wrapper.shouldGetSnapshot = include_snapshot;
        });
  }

  // Evaluates `expression` in the main frame. Returns NaN, which fails every
  // comparison, if the result is not a number.
  double EvaluateNumber(std::string_view expression) {
    id result = CallJavascript(expression);
    return [result isKindOfClass:[NSNumber class]]
               ? [result doubleValue]
               : std::numeric_limits<double>::quiet_NaN();
  }

  // Returns the zoom scale of the web view.
  CGFloat ZoomScale() {
    return web_state()->GetWebViewProxy().scrollViewProxy.zoomScale;
  }

  // Returns true if the scroll view of the web view shows a page laid out by
  // `kMobileViewportMetaTag`: WebKit has set a zoom range, which UIKit's
  // default state lacks (its minimum and maximum zoom scales are both 1), and
  // the zoom scale is the one of the viewport tag.
  bool IsShowingMobileLayout() {
    UIScrollView* scroll_view =
        [web_state()->GetWebViewProxy().scrollViewProxy asUIScrollView];
    return scroll_view.maximumZoomScale > scroll_view.minimumZoomScale &&
           std::fabs(scroll_view.zoomScale - kMobileLayoutZoomScale) <=
               kMobileLayoutZoomScaleTolerance;
  }

  // Returns true if the scroll view of the web view shows a desktop-layout
  // page (without `kMobileViewportMetaTag`): WebKit has set a zoom range and
  // scaled the scroll view to fit the 980 pixel desktop layout into the web
  // view (`zoomScale != kMobileLayoutZoomScale`), and `window.visualViewport`
  // matches `scroll_view.zoomScale` and `document.scrollingElement`.
  bool IsShowingDesktopLayout() {
    UIScrollView* scroll_view =
        [web_state()->GetWebViewProxy().scrollViewProxy asUIScrollView];
    return scroll_view.maximumZoomScale > scroll_view.minimumZoomScale &&
           std::fabs(scroll_view.zoomScale - kMobileLayoutZoomScale) >
               kMobileLayoutZoomScaleTolerance &&
           std::fabs(EvaluateNumber("window.visualViewport.scale") -
                     scroll_view.zoomScale) <= kZoomScaleTolerance &&
           std::fabs(EvaluateNumber("window.visualViewport.width") -
                     EvaluateNumber("document.scrollingElement.clientWidth")) <=
               kVisualViewportWidthRoundingTolerance &&
           std::fabs(
               EvaluateNumber("window.visualViewport.height") -
               EvaluateNumber("document.scrollingElement.clientHeight")) <=
               kVisualViewportWidthRoundingTolerance;
  }

  // Returns the scale of the display showing the web view.
  CGFloat DisplayScale() {
    return web_state()->GetView().traitCollection.displayScale;
  }

  // Waits until WebKit has presented any pending layer tree updates.
  bool WaitForPresentationUpdate() {
    base::test::TestFuture<UIImage*> snapshot;
    web_state()->TakeSnapshot(web_state()->GetView().bounds,
                              snapshot.GetRepeatingCallback());
    return snapshot.Wait();
  }

  // Zooms the web view's scroll view to `target_zoom_scale` at `content_offset`
  // (relative to the scroll view's top-left `adjustedContentInset` origin) and
  // waits until `window.visualViewport` (`scale`, `pageLeft`, and `pageTop`)
  // and the presented layer tree reflect both the zoom and scroll position.
  void ZoomPageToScale(CGFloat target_zoom_scale,
                       CGPoint content_offset = CGPointZero) {
    UIScrollView* scroll_view =
        [web_state()->GetWebViewProxy().scrollViewProxy asUIScrollView];
    // Wait for `window.visualViewport.scale` and `ZoomScale()` to settle before
    // calling `WaitForPresentationUpdate()` so mid-zoom snapshots do not revert
    // `UIScrollView.zoomScale`. Waiting for the presentation update before
    // applying `content_offset` prevents an in-flight zoom commit from
    // resetting the scroll offset.
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForActionTimeout, ^{
          if (std::fabs(ZoomScale() - target_zoom_scale) >
              kZoomScaleTolerance) {
            [scroll_view setZoomScale:target_zoom_scale animated:NO];
            base::RunLoop().RunUntilIdle();
          }
          const double visual_viewport_scale =
              EvaluateNumber("window.visualViewport.scale");
          return std::fabs(visual_viewport_scale - target_zoom_scale) <=
                     kZoomScaleTolerance &&
                 std::fabs(ZoomScale() - target_zoom_scale) <=
                     kZoomScaleTolerance;
        }));
    ASSERT_TRUE(WaitForPresentationUpdate());
    const double expected_page_left = content_offset.x / target_zoom_scale;
    const double expected_page_top = content_offset.y / target_zoom_scale;
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForActionTimeout, ^{
          if (std::fabs(ZoomScale() - target_zoom_scale) >
              kZoomScaleTolerance) {
            [scroll_view setZoomScale:target_zoom_scale animated:NO];
          }
          const UIEdgeInsets insets = scroll_view.adjustedContentInset;
          [scroll_view
              setContentOffset:CGPointMake(content_offset.x - insets.left,
                                           content_offset.y - insets.top)
                      animated:NO];
          base::RunLoop().RunUntilIdle();
          return std::fabs(EvaluateNumber("window.visualViewport.pageLeft") -
                           expected_page_left) <=
                     kVisualViewportWidthRoundingTolerance &&
                 std::fabs(EvaluateNumber("window.visualViewport.pageTop") -
                           expected_page_top) <=
                     kVisualViewportWidthRoundingTolerance &&
                 std::fabs(ZoomScale() - target_zoom_scale) <=
                     kZoomScaleTolerance;
        }));
    ASSERT_TRUE(WaitForPresentationUpdate());
  }

  // Loads a standards-mode page without a `<meta name="viewport">` tag. WebKit
  // lays it out at the 980 pixel desktop width and scales the scroll view to
  // fit the web view (`zoomScale != kMobileLayoutZoomScale` at rest).
  void LoadDesktopLayoutPage(const std::string& body_html) {
    const std::string html =
        base::StrCat({kStandardsModeDoctype,
                      "<html><head><title>Viewport</title></head><body>",
                      body_html, "</body></html>"});
    @autoreleasepool {
      web::test::LoadHtml(base::SysUTF8ToNSString(html), web_state());
    }
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, ^{
          return IsShowingDesktopLayout() && WaitForPresentationUpdate() &&
                 IsShowingDesktopLayout();
        }));
  }
};

// Tests that the root node of a short standards-mode page covers the viewport
// rather than the `body` box inset by its margins, and that the viewport
// geometry is the layout viewport shown in the screenshot.
TEST_F(PageContextWrapperViewportGeometryTest, ShortPageRootCoversViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(kShortPageBody, DocumentMode::kStandards));
  // `body` is inset by its default margins, so its box is not the viewport.
  ASSERT_GT(EvaluateNumber("document.body.getBoundingClientRect().left"), 0);

  PageContextWrapperCallbackResponse response =
      ExtractActionablePageContext(/*include_snapshot=*/true);

  ASSERT_TRUE(response.has_value());
  const optimization_guide::proto::PageContext& page_context =
      *response.value();
  const auto& apc = page_context.annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  const auto& viewport = apc.viewport_geometry();
  EXPECT_EQ(viewport.width(),
            EvaluateNumber("document.scrollingElement.clientWidth"));
  EXPECT_EQ(viewport.height(),
            EvaluateNumber("document.scrollingElement.clientHeight"));

  ASSERT_TRUE(apc.root_node().content_attributes().has_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(), viewport));
  EXPECT_TRUE(IsViewportBox(root_geometry.outer_bounding_box(), viewport));
  // Like Blink's `LayoutView`, the root reports an absolute position even
  // though `body` is static.
  EXPECT_EQ(root_geometry.css_position(),
            optimization_guide::proto::CSS_POSITION_ABSOLUTE);

  ASSERT_TRUE(page_context.has_tab_screenshot());
  const CGSize screenshot_size =
      ScreenshotSizeInPoints(page_context.tab_screenshot(), DisplayScale());
  EXPECT_NEAR(viewport.width() * ZoomScale(), screenshot_size.width,
              kScreenshotExtentTolerancePt);
  EXPECT_NEAR(viewport.height() * ZoomScale(), screenshot_size.height,
              kScreenshotExtentTolerancePt);
}

// Tests that the root node of a single-page app whose content is all
// `position: fixed` covers the viewport even though `body` has no height.
TEST_F(PageContextWrapperViewportGeometryTest,
       FixedOnlyPageRootCoversViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(FixedOnlyPageBody(), DocumentMode::kStandards));
  // `body` has no in-flow content, so its box has no visible area.
  ASSERT_EQ(EvaluateNumber("document.body.getBoundingClientRect().height"), 0);

  PageContextWrapperCallbackResponse response = ExtractActionablePageContext();

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  ASSERT_TRUE(apc.root_node().content_attributes().has_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(),
                            apc.viewport_geometry()));
  EXPECT_TRUE(IsViewportBox(root_geometry.outer_bounding_box(),
                            apc.viewport_geometry()));

  // Sanity check rather than a regression check, since it also holds without a
  // viewport-aligned root: fixed content is clipped by the viewport rather than
  // by the empty `body` box, so it keeps a visible box.
  const optimization_guide::proto::ContentNode* button_text =
      FindTextNode(apc.root_node(), kFixedButtonText);
  ASSERT_TRUE(button_text);
  EXPECT_TRUE(
      button_text->content_attributes().geometry().has_visible_bounding_box());
}

// Tests that the root node of a single-page app whose content is all
// `position: absolute` covers the viewport even though `body` has no height.
TEST_F(PageContextWrapperViewportGeometryTest,
       AbsoluteOnlyPageRootCoversViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(AbsoluteOnlyPageBody(), DocumentMode::kStandards));
  // `body` has no in-flow content, so its box has no visible area.
  ASSERT_EQ(EvaluateNumber("document.body.getBoundingClientRect().height"), 0);

  PageContextWrapperCallbackResponse response = ExtractActionablePageContext();

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  ASSERT_TRUE(apc.root_node().content_attributes().has_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(),
                            apc.viewport_geometry()));
  EXPECT_TRUE(IsViewportBox(root_geometry.outer_bounding_box(),
                            apc.viewport_geometry()));

  // Sanity check rather than a regression check, since it also holds without a
  // viewport-aligned root: absolute content is clipped by the viewport rather
  // than by the empty `body` box, so it keeps a visible box.
  const optimization_guide::proto::ContentNode* button_text =
      FindTextNode(apc.root_node(), kAbsoluteButtonText);
  ASSERT_TRUE(button_text);
  EXPECT_TRUE(
      button_text->content_attributes().geometry().has_visible_bounding_box());
}

// Tests that the viewport geometry of a long quirks-mode page is the layout
// viewport rather than the `<html>` box, that the root node covers it, and that
// content below the fold has no visible box.
TEST_F(PageContextWrapperViewportGeometryTest,
       LongQuirksPageViewportIsLayoutViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(LongPageBody(), DocumentMode::kQuirks));
  const double layout_viewport_width =
      EvaluateNumber("document.scrollingElement.clientWidth");
  const double layout_viewport_height =
      EvaluateNumber("document.scrollingElement.clientHeight");
  // In quirks mode, the `<html>` box is as tall as the content.
  ASSERT_LT(layout_viewport_height, kLongPageBodyHeight);
  ASSERT_GT(EvaluateNumber("document.documentElement.clientHeight"),
            layout_viewport_height);
  ASSERT_GE(EvaluateNumber(base::StringPrintf(
                "document.getElementById('%s').getBoundingClientRect().top",
                kBelowTheFoldId)),
            layout_viewport_height);

  PageContextWrapperCallbackResponse response =
      ExtractActionablePageContext(/*include_snapshot=*/true);

  ASSERT_TRUE(response.has_value());
  const optimization_guide::proto::PageContext& page_context =
      *response.value();
  const auto& apc = page_context.annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  const auto& viewport = apc.viewport_geometry();
  EXPECT_EQ(viewport.width(), layout_viewport_width);
  EXPECT_EQ(viewport.height(), layout_viewport_height);

  ASSERT_TRUE(apc.root_node().content_attributes().has_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(), viewport));
  EXPECT_TRUE(IsViewportBox(root_geometry.outer_bounding_box(), viewport));

  const optimization_guide::proto::ContentNode* above_the_fold =
      FindTextNode(apc.root_node(), kAboveTheFoldText);
  ASSERT_TRUE(above_the_fold);
  EXPECT_TRUE(above_the_fold->content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
  const optimization_guide::proto::ContentNode* below_the_fold =
      FindTextNode(apc.root_node(), kBelowTheFoldText);
  ASSERT_TRUE(below_the_fold);
  EXPECT_TRUE(
      below_the_fold->content_attributes().geometry().has_outer_bounding_box());
  EXPECT_FALSE(below_the_fold->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());

  ASSERT_TRUE(page_context.has_tab_screenshot());
  const CGSize screenshot_size =
      ScreenshotSizeInPoints(page_context.tab_screenshot(), DisplayScale());
  EXPECT_NEAR(viewport.width() * ZoomScale(), screenshot_size.width,
              kScreenshotExtentTolerancePt);
  EXPECT_NEAR(viewport.height() * ZoomScale(), screenshot_size.height,
              kScreenshotExtentTolerancePt);
}

// Tests that the viewport geometry of a long quirks-mode page whose `body` is
// a scroll container, which leaves the document without a `scrollingElement`,
// is still the layout viewport, i.e. the client size of `body`, rather than the
// `<html>` box, that the root node covers it, and that content below the fold
// has no visible box.
TEST_F(PageContextWrapperViewportGeometryTest,
       ScrollLockedQuirksPageViewportIsLayoutViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(ScrollLockedLongPageBody(), DocumentMode::kQuirks));
  // `body` is a scroll container, so the document has no scrolling element,
  // and the `<html>` box is as tall as the content.
  ASSERT_EQ(EvaluateNumber("document.scrollingElement === null ? 1 : 0"), 1);
  const double visible_height = EvaluateNumber("window.innerHeight");
  ASSERT_GT(EvaluateNumber("document.documentElement.clientHeight"),
            visible_height);
  ASSERT_GE(EvaluateNumber(base::StringPrintf(
                "document.getElementById('%s').getBoundingClientRect().top",
                kBelowTheFoldId)),
            visible_height);

  PageContextWrapperCallbackResponse response =
      ExtractActionablePageContext(/*include_snapshot=*/true);

  ASSERT_TRUE(response.has_value());
  const optimization_guide::proto::PageContext& page_context =
      *response.value();
  const auto& apc = page_context.annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  const auto& viewport = apc.viewport_geometry();
  // In quirks mode, the client size of `body` is the layout viewport even when
  // `body` is a scroll container.
  EXPECT_EQ(viewport.width(), EvaluateNumber("document.body.clientWidth"));
  EXPECT_EQ(viewport.height(), EvaluateNumber("document.body.clientHeight"));

  ASSERT_TRUE(apc.root_node().content_attributes().has_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(), viewport));
  EXPECT_TRUE(IsViewportBox(root_geometry.outer_bounding_box(), viewport));

  const optimization_guide::proto::ContentNode* below_the_fold =
      FindTextNode(apc.root_node(), kBelowTheFoldText);
  ASSERT_TRUE(below_the_fold);
  EXPECT_FALSE(below_the_fold->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());

  ASSERT_TRUE(page_context.has_tab_screenshot());
  const CGSize screenshot_size =
      ScreenshotSizeInPoints(page_context.tab_screenshot(), DisplayScale());
  EXPECT_NEAR(viewport.width() * ZoomScale(), screenshot_size.width,
              kScreenshotExtentTolerancePt);
  EXPECT_NEAR(viewport.height() * ZoomScale(), screenshot_size.height,
              kScreenshotExtentTolerancePt);
}

// Tests that the root node of a same-origin iframe covers the iframe's own
// viewport rather than its `body` inset by margins, and lies within the
// iframe's box in the main frame once moved there.
TEST_F(PageContextWrapperViewportGeometryTest,
       SameOriginIframeRootCoversIframeViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(SrcdocIframePageBody(), DocumentMode::kStandards));
  // Waits for the iframe's document, since the initial empty document of the
  // iframe also has a `body` with default margins.
  const std::string iframe_loaded_script = base::StringPrintf(
      "document.querySelector('iframe').contentDocument.body.innerText"
      ".includes('%s') ? 1 : 0",
      kIframeParagraphText);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return EvaluateNumber(iframe_loaded_script) == 1;
      }));
  // The iframe's `body` is inset by its default margins, so its box is not
  // the iframe's viewport.
  ASSERT_GT(EvaluateNumber("document.querySelector('iframe').contentDocument"
                           ".body.getBoundingClientRect().left"),
            0);
  const double iframe_viewport_width =
      EvaluateNumber("document.querySelector('iframe').contentDocument"
                     ".scrollingElement.clientWidth");
  const double iframe_viewport_height =
      EvaluateNumber("document.querySelector('iframe').contentDocument"
                     ".scrollingElement.clientHeight");
  ASSERT_GT(iframe_viewport_width, 0);
  ASSERT_GT(iframe_viewport_height, 0);

  PageContextWrapperCallbackResponse response = ExtractActionablePageContext();

  ASSERT_TRUE(response.has_value());
  const auto& root_node =
      response.value()->annotated_page_content().root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& iframe_node = root_node.children_nodes(0);
  ASSERT_EQ(iframe_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(iframe_node.children_nodes_size(), 1);
  const auto& iframe_root_attributes =
      iframe_node.children_nodes(0).content_attributes();
  ASSERT_EQ(iframe_root_attributes.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  const auto& iframe_root_box =
      iframe_root_attributes.geometry().outer_bounding_box();
  EXPECT_EQ(iframe_root_box.width(), iframe_viewport_width);
  EXPECT_EQ(iframe_root_box.height(), iframe_viewport_height);
  // The iframe is fully on screen, so its whole viewport is visible.
  ASSERT_TRUE(iframe_root_attributes.geometry().has_visible_bounding_box());
  const auto& iframe_root_visible_box =
      iframe_root_attributes.geometry().visible_bounding_box();
  EXPECT_EQ(iframe_root_visible_box.x(), iframe_root_box.x());
  EXPECT_EQ(iframe_root_visible_box.y(), iframe_root_box.y());
  EXPECT_EQ(iframe_root_visible_box.width(), iframe_root_box.width());
  EXPECT_EQ(iframe_root_visible_box.height(), iframe_root_box.height());
  // The root lies within the iframe's border box. Its exact origin is not
  // checked because the browser places it at the border box origin rather than
  // the content box origin (crbug.com/573645615).
  const auto& iframe_box =
      iframe_node.content_attributes().geometry().outer_bounding_box();
  EXPECT_GE(iframe_root_box.x(), iframe_box.x());
  EXPECT_GE(iframe_root_box.y(), iframe_box.y());
  EXPECT_LE(iframe_root_box.x() + iframe_root_box.width(),
            iframe_box.x() + iframe_box.width());
  EXPECT_LE(iframe_root_box.y() + iframe_root_box.height(),
            iframe_box.y() + iframe_box.height());
}

// Tests that non-actionable rich extraction does not attach node geometry to
// the root node.
TEST_F(PageContextWrapperViewportGeometryTest,
       NonActionableExtractionOmitsRootGeometry) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(kShortPageBody, DocumentMode::kStandards));

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(false)
          .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  EXPECT_TRUE(apc.has_viewport_geometry());
  EXPECT_FALSE(apc.root_node().content_attributes().has_geometry());
}

// Tests that when `body` is a short `overflow: hidden` container, the root node
// still covers the full viewport while `body`'s own box clips its descendants.
TEST_F(PageContextWrapperViewportGeometryTest,
       OverflowHiddenBodyClipsDescendantsWhileRootCoversViewport) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(OverflowHiddenBodyPageBody(), DocumentMode::kStandards));
  const double viewport_height =
      EvaluateNumber("document.documentElement.clientHeight");
  // The overflowed paragraph sits inside the viewport, but below `body`'s
  // 50px height.
  const double overflowed_top = EvaluateNumber(base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().top",
      kBelowTheFoldId));
  ASSERT_GT(overflowed_top, kClippedBodyHeight);
  ASSERT_LT(overflowed_top, viewport_height);

  PageContextWrapperCallbackResponse response = ExtractActionablePageContext();

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(),
                            apc.viewport_geometry()));

  const optimization_guide::proto::ContentNode* visible_child =
      FindTextNode(apc.root_node(), kAboveTheFoldText);
  ASSERT_TRUE(visible_child);
  EXPECT_TRUE(visible_child->content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
  const optimization_guide::proto::ContentNode* clipped_child =
      FindTextNode(apc.root_node(), kBelowTheFoldText);
  ASSERT_TRUE(clipped_child);
  EXPECT_TRUE(
      clipped_child->content_attributes().geometry().has_outer_bounding_box());
  EXPECT_FALSE(clipped_child->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());
}

// Tests that when the page is zoomed in, `viewport_geometry` and the root
// node's geometry match the visible (zoomed) visual viewport and the captured
// screenshot rather than the unzoomed layout viewport, and elements zoomed
// off-screen are clipped out.
TEST_F(PageContextWrapperViewportGeometryTest,
       ZoomedPageViewportMatchesVisibleAreaAndScreenshot) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(ZoomablePageBody(), DocumentMode::kStandards));
  const double unzoomed_viewport_height =
      EvaluateNumber("document.scrollingElement.clientHeight");
  const std::string lower_element_top_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().top",
      kBelowTheFoldId);
  // Before zooming, the lower paragraph sits inside the unzoomed layout
  // viewport.
  ASSERT_LT(EvaluateNumber(lower_element_top_script), unzoomed_viewport_height);

  ASSERT_NO_FATAL_FAILURE(ZoomPageToScale(kPinchZoomScale));

  const double expected_zoomed_width =
      std::ceil(EvaluateNumber("window.visualViewport.width"));
  const double expected_zoomed_height =
      std::ceil(EvaluateNumber("window.visualViewport.height"));
  const std::string top_element_top_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().top",
      kAboveTheFoldId);
  const std::string top_element_bottom_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().bottom",
      kAboveTheFoldId);
  const std::string fixed_element_top_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().top",
      kFixedBelowTheFoldId);
  // At 2x zoom, the top paragraph sits inside the zoomed visual viewport, while
  // the lower paragraphs sit below it and above `unzoomed_viewport_height`.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^{
        const double lower_top = EvaluateNumber(lower_element_top_script);
        const double fixed_top = EvaluateNumber(fixed_element_top_script);
        return EvaluateNumber(top_element_top_script) >= 0 &&
               EvaluateNumber(top_element_bottom_script) <=
                   expected_zoomed_height &&
               lower_top > expected_zoomed_height &&
               lower_top < unzoomed_viewport_height &&
               fixed_top > expected_zoomed_height &&
               fixed_top < unzoomed_viewport_height;
      }));

  PageContextWrapperCallbackResponse response =
      ExtractActionablePageContext(/*include_snapshot=*/true);

  ASSERT_TRUE(response.has_value());
  const optimization_guide::proto::PageContext& page_context =
      *response.value();
  const auto& apc = page_context.annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  const auto& viewport = apc.viewport_geometry();
  EXPECT_EQ(viewport.width(), expected_zoomed_width);
  EXPECT_EQ(viewport.height(), expected_zoomed_height);

  ASSERT_TRUE(apc.root_node().content_attributes().has_geometry());
  const auto& root_geometry = apc.root_node().content_attributes().geometry();
  ASSERT_TRUE(root_geometry.has_visible_bounding_box());
  EXPECT_TRUE(IsViewportBox(root_geometry.visible_bounding_box(), viewport));
  EXPECT_TRUE(IsViewportBox(root_geometry.outer_bounding_box(), viewport));

  ASSERT_TRUE(page_context.has_tab_screenshot());
  const CGSize screenshot_size =
      ScreenshotSizeInPoints(page_context.tab_screenshot(), DisplayScale());
  EXPECT_NEAR(viewport.width() * ZoomScale(), screenshot_size.width,
              kScreenshotExtentTolerancePt * ZoomScale());
  EXPECT_NEAR(viewport.height() * ZoomScale(), screenshot_size.height,
              kScreenshotExtentTolerancePt * ZoomScale());

  const optimization_guide::proto::ContentNode* visible_child =
      FindTextNode(apc.root_node(), kAboveTheFoldText);
  ASSERT_TRUE(visible_child);
  EXPECT_TRUE(visible_child->content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
  const optimization_guide::proto::ContentNode* zoomed_off_child =
      FindTextNode(apc.root_node(), kBelowTheFoldText);
  ASSERT_TRUE(zoomed_off_child);
  EXPECT_TRUE(zoomed_off_child->content_attributes()
                  .geometry()
                  .has_outer_bounding_box());
  EXPECT_FALSE(zoomed_off_child->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());
  const optimization_guide::proto::ContentNode* zoomed_off_fixed_child =
      FindTextNode(apc.root_node(), kFixedButtonText);
  ASSERT_TRUE(zoomed_off_fixed_child);
  EXPECT_TRUE(zoomed_off_fixed_child->content_attributes()
                  .geometry()
                  .has_outer_bounding_box());
  EXPECT_FALSE(zoomed_off_fixed_child->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());
}

// Tests that when the page is zoomed in and scrolled/panned so that
// `visualViewport.offsetTop > 0`, `getBoundingClientRect()` remains relative to
// the visual viewport at `(0, 0)`: elements panned above the visual viewport
// are clipped out, while elements panned into the visual viewport (including
// `position: fixed` elements) receive a `visible_bounding_box` inside the
// `(0, 0)` viewport rectangle.
TEST_F(PageContextWrapperViewportGeometryTest,
       ZoomedAndScrolledPageClipsToVisualViewportAtOriginZero) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(ZoomablePageBody(), DocumentMode::kStandards));
  const double unzoomed_viewport_height =
      EvaluateNumber("document.scrollingElement.clientHeight");
  // Pan the 2x-zoomed scroll view down to the bottom half of the layout
  // viewport (`[50vh, 100vh]`).
  const CGPoint pan_offset = CGPointMake(
      0, unzoomed_viewport_height * kZoomedPanTopFraction * kPinchZoomScale);
  ASSERT_NO_FATAL_FAILURE(ZoomPageToScale(kPinchZoomScale, pan_offset));

  const double expected_zoomed_width =
      std::ceil(EvaluateNumber("window.visualViewport.width"));
  const double expected_zoomed_height =
      std::ceil(EvaluateNumber("window.visualViewport.height"));
  const std::string top_element_bottom_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().bottom",
      kAboveTheFoldId);
  const std::string lower_element_top_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().top",
      kBelowTheFoldId);
  const std::string lower_element_bottom_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().bottom",
      kBelowTheFoldId);
  const std::string fixed_element_top_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().top",
      kFixedBelowTheFoldId);
  const std::string fixed_element_bottom_script = base::StringPrintf(
      "document.getElementById('%s').getBoundingClientRect().bottom",
      kFixedBelowTheFoldId);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^{
        if (EvaluateNumber("window.visualViewport.offsetTop") > 0 &&
            EvaluateNumber(top_element_bottom_script) < 0 &&
            EvaluateNumber(lower_element_top_script) >= 0 &&
            EvaluateNumber(lower_element_bottom_script) <=
                expected_zoomed_height &&
            EvaluateNumber(fixed_element_top_script) >= 0 &&
            EvaluateNumber(fixed_element_bottom_script) <=
                expected_zoomed_height) {
          return true;
        }
        WaitForPresentationUpdate();
        return false;
      }));

  PageContextWrapperCallbackResponse response = ExtractActionablePageContext();

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  ASSERT_TRUE(apc.has_viewport_geometry());
  const auto& viewport = apc.viewport_geometry();
  EXPECT_EQ(viewport.x(), 0);
  EXPECT_EQ(viewport.y(), 0);
  EXPECT_EQ(viewport.width(), expected_zoomed_width);
  EXPECT_EQ(viewport.height(), expected_zoomed_height);

  const optimization_guide::proto::ContentNode* panned_above_child =
      FindTextNode(apc.root_node(), kAboveTheFoldText);
  ASSERT_TRUE(panned_above_child);
  EXPECT_TRUE(panned_above_child->content_attributes()
                  .geometry()
                  .has_outer_bounding_box());
  EXPECT_FALSE(panned_above_child->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());

  const optimization_guide::proto::ContentNode* panned_in_child =
      FindTextNode(apc.root_node(), kBelowTheFoldText);
  ASSERT_TRUE(panned_in_child);
  EXPECT_TRUE(panned_in_child->content_attributes()
                  .geometry()
                  .has_visible_bounding_box());

  const optimization_guide::proto::ContentNode* panned_in_fixed_child =
      FindTextNode(apc.root_node(), kFixedButtonText);
  ASSERT_TRUE(panned_in_fixed_child);
  EXPECT_TRUE(panned_in_fixed_child->content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
}

// Tests that on a desktop-layout page whose resting `visualViewport.scale` is
// not 1.0, `viewport_geometry` at rest matches `visualViewport.width` and
// `visualViewport.height` (within 1 pixel of the layout viewport due to WebKit
// rounding `visualViewport` dimensions to whole pixels) rather than being
// divided by `visualViewport.scale`, and zooming in from rest scales
// `viewport_geometry` down to the zoomed `visualViewport` dimensions.
TEST_F(PageContextWrapperViewportGeometryTest,
       DesktopLayoutPageAtRestAndZoomedMatchesVisualViewport) {
  ASSERT_NO_FATAL_FAILURE(LoadDesktopLayoutPage(ZoomablePageBody()));
  const CGFloat resting_zoom_scale = ZoomScale();
  const double layout_width =
      EvaluateNumber("document.scrollingElement.clientWidth");
  const double layout_height =
      EvaluateNumber("document.scrollingElement.clientHeight");
  const double at_rest_visual_width =
      EvaluateNumber("window.visualViewport.width");
  const double at_rest_visual_height =
      EvaluateNumber("window.visualViewport.height");
  ASSERT_NEAR(at_rest_visual_width, layout_width,
              kVisualViewportWidthRoundingTolerance);
  ASSERT_NEAR(at_rest_visual_height, layout_height,
              kVisualViewportWidthRoundingTolerance);

  PageContextWrapperCallbackResponse at_rest_response =
      ExtractActionablePageContext();
  ASSERT_TRUE(at_rest_response.has_value());
  const auto& at_rest_apc = at_rest_response.value()->annotated_page_content();
  ASSERT_TRUE(at_rest_apc.has_viewport_geometry());
  EXPECT_EQ(at_rest_apc.viewport_geometry().width(),
            std::ceil(at_rest_visual_width));
  EXPECT_EQ(at_rest_apc.viewport_geometry().height(),
            std::ceil(at_rest_visual_height));

  ASSERT_NO_FATAL_FAILURE(
      ZoomPageToScale(resting_zoom_scale * kPinchZoomScale));

  const double expected_zoomed_width =
      std::ceil(EvaluateNumber("window.visualViewport.width"));
  const double expected_zoomed_height =
      std::ceil(EvaluateNumber("window.visualViewport.height"));

  PageContextWrapperCallbackResponse zoomed_response =
      ExtractActionablePageContext();
  ASSERT_TRUE(zoomed_response.has_value());
  const auto& zoomed_apc = zoomed_response.value()->annotated_page_content();
  ASSERT_TRUE(zoomed_apc.has_viewport_geometry());
  EXPECT_EQ(zoomed_apc.viewport_geometry().width(), expected_zoomed_width);
  EXPECT_EQ(zoomed_apc.viewport_geometry().height(), expected_zoomed_height);
}

// Tests that when the page is zoomed in, a same-origin iframe's local root
// `outer_bounding_box` still covers the full unscaled iframe viewport
// (`iframeWindow.visualViewport.width == iframeDoc.clientWidth`), while the
// `CONTENT_ATTRIBUTE_IFRAME` node, the iframe's `CONTENT_ATTRIBUTE_ROOT`
// `visible_bounding_box`, and iframe children below the zoomed main-frame
// viewport are clipped to the zoomed main-frame viewport.
TEST_F(PageContextWrapperViewportGeometryTest,
       SameOriginIframeClippedToZoomedViewportWhenZoomedIn) {
  ASSERT_NO_FATAL_FAILURE(
      LoadMobilePage(TallSameOriginIframePageBody(), DocumentMode::kStandards));
  const std::string iframe_loaded_script = base::StringPrintf(
      "document.querySelector('iframe').contentDocument.body.innerText"
      ".includes('%s') ? 1 : 0",
      kBelowTheFoldText);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return EvaluateNumber(iframe_loaded_script) == 1;
      }));

  const double unzoomed_main_viewport_height =
      EvaluateNumber("document.scrollingElement.clientHeight");
  const double iframe_viewport_width =
      EvaluateNumber("document.querySelector('iframe').contentDocument"
                     ".scrollingElement.clientWidth");
  const double iframe_viewport_height =
      EvaluateNumber("document.querySelector('iframe').contentDocument"
                     ".scrollingElement.clientHeight");
  ASSERT_GT(iframe_viewport_width, 0);
  ASSERT_GT(iframe_viewport_height, 0);

  ASSERT_NO_FATAL_FAILURE(ZoomPageToScale(kPinchZoomScale));
  // Subframe `visualViewport.width` remains equal to the iframe's layout
  // viewport width even when the main page is zoomed.
  EXPECT_EQ(EvaluateNumber("document.querySelector('iframe').contentWindow"
                           ".visualViewport.width"),
            iframe_viewport_width);

  const double zoomed_main_viewport_width =
      std::ceil(EvaluateNumber("window.visualViewport.width"));
  const double zoomed_main_viewport_height =
      std::ceil(EvaluateNumber("window.visualViewport.height"));
  const std::string iframe_bottom_paragraph_top_script =
      base::StringPrintf("document.querySelector('iframe').contentDocument"
                         ".getElementById('%s').getBoundingClientRect().top",
                         kBelowTheFoldId);
  // The bottom paragraph is inside the iframe's own local viewport and inside
  // the unzoomed main-frame layout viewport, but below the 2x zoomed main-frame
  // visual viewport.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^{
        const double iframe_bottom_paragraph_top =
            EvaluateNumber(iframe_bottom_paragraph_top_script);
        return iframe_bottom_paragraph_top < iframe_viewport_height &&
               iframe_bottom_paragraph_top < unzoomed_main_viewport_height &&
               iframe_bottom_paragraph_top > zoomed_main_viewport_height;
      }));

  PageContextWrapperCallbackResponse response = ExtractActionablePageContext();

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();
  ASSERT_EQ(apc.root_node().children_nodes_size(), 1);
  const auto& iframe_node = apc.root_node().children_nodes(0);
  ASSERT_EQ(iframe_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& iframe_geometry = iframe_node.content_attributes().geometry();
  EXPECT_EQ(
      iframe_geometry.outer_bounding_box().width(),
      std::ceil(EvaluateNumber(
          "document.querySelector('iframe').getBoundingClientRect().width")));
  EXPECT_EQ(
      iframe_geometry.outer_bounding_box().height(),
      std::ceil(EvaluateNumber(
          "document.querySelector('iframe').getBoundingClientRect().height")));
  ASSERT_TRUE(iframe_geometry.has_visible_bounding_box());
  EXPECT_EQ(iframe_geometry.visible_bounding_box().width(),
            zoomed_main_viewport_width);
  EXPECT_EQ(iframe_geometry.visible_bounding_box().height(),
            zoomed_main_viewport_height);

  ASSERT_EQ(iframe_node.children_nodes_size(), 1);
  const auto& iframe_root_node = iframe_node.children_nodes(0);
  ASSERT_EQ(iframe_root_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  const auto& iframe_root_geometry =
      iframe_root_node.content_attributes().geometry();
  // The iframe root's outer box retains the full unscaled iframe viewport size,
  // while its visible box is clipped to the zoomed main-frame viewport.
  EXPECT_EQ(iframe_root_geometry.outer_bounding_box().width(),
            iframe_viewport_width);
  EXPECT_EQ(iframe_root_geometry.outer_bounding_box().height(),
            iframe_viewport_height);
  ASSERT_TRUE(iframe_root_geometry.has_visible_bounding_box());
  EXPECT_EQ(iframe_root_geometry.visible_bounding_box().width(),
            zoomed_main_viewport_width);
  EXPECT_EQ(iframe_root_geometry.visible_bounding_box().height(),
            zoomed_main_viewport_height);

  const optimization_guide::proto::ContentNode* visible_iframe_child =
      FindTextNode(iframe_root_node, kAboveTheFoldText);
  ASSERT_TRUE(visible_iframe_child);
  EXPECT_TRUE(visible_iframe_child->content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
  const optimization_guide::proto::ContentNode* zoomed_off_iframe_child =
      FindTextNode(iframe_root_node, kBelowTheFoldText);
  ASSERT_TRUE(zoomed_off_iframe_child);
  EXPECT_TRUE(zoomed_off_iframe_child->content_attributes()
                  .geometry()
                  .has_outer_bounding_box());
  EXPECT_FALSE(zoomed_off_iframe_child->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());
}

// Tests that top layer elements (popovers, dialog modals, fullscreen) are
// included in the APC tree as generic containers.
TEST_F(PageContextWrapperTest, PopulatePageContext_GenericContainer_TopLayer) {
  // <dialog> elements shown via showModal() are rendered in the top layer,
  // making them generic containers that would normally be flattened (no
  // scrolling, no fixed pos).
  auto page_structure =
      HtmlPage("Main", RawHtml("<dialog id='target'>Target</dialog>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript("document.getElementById('target').showModal();");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& apc = response.value()->annotated_page_content();

  // Traverse tree to find the <dialog> node.
  const auto& root_node = apc.root_node();
  const optimization_guide::proto::ContentNode* target_node = nullptr;

  // The root node children are usually the un-flattened elements.
  for (const auto& child : root_node.children_nodes()) {
    if (child.content_attributes().attribute_type() ==
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER ||
        child.content_attributes().attribute_type() ==
            optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODAL) {
      target_node = &child;
      break;
    }
  }

  ASSERT_TRUE(target_node)
      << "Dialog node not found as a dialog modal/container in APC tree";

  ASSERT_EQ(target_node->children_nodes_size(), 1);
  const auto& text_node = target_node->children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(),
            "Target");
}

// Tests that Table Row data is extracted correctly.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_TableRow) {
  auto page_structure =
      HtmlPage("RichExtraction_TableRow", RawHtml("<table>"
                                                  "  <thead>"
                                                  "    <tr><td>Header</td></tr>"
                                                  "  </thead>"
                                                  "  <tbody>"
                                                  "    <tr><td>Body 1</td></tr>"
                                                  "    <tr><td>Body 2</td></tr>"
                                                  "  </tbody>"
                                                  "  <tfoot>"
                                                  "    <tr><td>Footer</td></tr>"
                                                  "  </tfoot>"
                                                  "</table>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Root -> Table -> TRs
  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& table_node = root_node.children_nodes(0);
  EXPECT_EQ(table_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);

  // We have 4 TRs (Header, Body 1, Body 2, Footer) under the Table if
  // thead/tbody/tfoot are pruned. We need to test the row_type.
  ASSERT_EQ(table_node.children_nodes_size(), 4);

  // TR 0 (Header)
  const auto& tr1 = table_node.children_nodes(0);
  EXPECT_EQ(tr1.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(tr1.content_attributes().table_row_data().type(),
            optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_HEADER);

  // TR 1 (Body 1)
  const auto& tr2 = table_node.children_nodes(1);
  EXPECT_EQ(tr2.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(tr2.content_attributes().table_row_data().type(),
            optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_BODY);

  // TR 2 (Body 2)
  const auto& tr3 = table_node.children_nodes(2);
  EXPECT_EQ(tr3.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(tr3.content_attributes().table_row_data().type(),
            optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_BODY);

  // TR 3 (Footer)
  const auto& tr4 = table_node.children_nodes(3);
  EXPECT_EQ(tr4.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(tr4.content_attributes().table_row_data().type(),
            optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_FOOTER);
}

// Tests that table rows are correctly classified as header, body, or footer.
TEST_F(PageContextWrapperTest, PopulatePageContext_TableRow_Sections) {
  // Load the page with standard HTML structure.
  web::test::LoadHtml(@"<html><body>"
                       "<table>"
                       "  <thead><tr><th>Header</th></tr></thead>"
                       "  <tbody><tr><td>Body</td></tr></tbody>"
                       "  <tfoot><tr><td>Footer</td></tr></tfoot>"
                       "</table>"
                       "</body></html>",
                      web_state());

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& root_node = page_context->annotated_page_content().root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 1);  // The table

  const auto& table_node = root_node.children_nodes(0);
  EXPECT_EQ(table_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);

  // Expecting 3 rows.
  ASSERT_EQ(table_node.children_nodes_size(), 3);

  // Row 1: Header
  const auto& row1 = table_node.children_nodes(0);
  EXPECT_EQ(row1.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(row1.content_attributes().table_row_data().type(),
            optimization_guide::proto::TABLE_ROW_TYPE_HEADER);

  // Row 2: Body
  const auto& row2 = table_node.children_nodes(1);
  EXPECT_EQ(row2.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(row2.content_attributes().table_row_data().type(),
            optimization_guide::proto::TABLE_ROW_TYPE_BODY);

  // Row 3: Footer
  const auto& row3 = table_node.children_nodes(2);
  EXPECT_EQ(row3.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);
  EXPECT_EQ(row3.content_attributes().table_row_data().type(),
            optimization_guide::proto::TABLE_ROW_TYPE_FOOTER);
}

// Tests that table rows are correctly classified even if nested within generic
// containers inside sections. This simulates the case where TR is not a direct
// child of THEAD/TFOOT/TBODY.
TEST_F(PageContextWrapperTest, PopulatePageContext_TableRow_NestedSections) {
  // Use JavaScript to construct the nested structure.
  // Use HtmlPage to set up a valid page state (URL, title, etc).

  // Load a blank page to initialize the WebView.
  web::test::LoadHtml(@"<html><body></body></html>", web_state());

  // Use JavaScript to construct the nested structure.
  // The HTML parser would normally "fix" invalid table structures (foster
  // parenting), moving TRs out of DIVs. By creating nodes programmatically, we
  // can force the nesting we want to test.
  //
  // DOM Structure created:
  // TABLE
  //   THEAD
  //     DIV
  //       DIV
  //         TR
  //           TD: Header Cell Nested
  //   TBODY
  //     DIV
  //       TR
  //         TD: Body Cell Nested
  //
  // This verifies that `closest` works even if the hierarchy is
  // deeper/unconventional.
  web::test::ExecuteJavaScript(base::SysUTF8ToNSString(
                                   R"(
      (function() {
        var table = document.createElement('table');
        var thead = document.createElement('thead');
        var tbody = document.createElement('tbody');
        var div1 = document.createElement('div');
        var div2 = document.createElement('div');
        var tr = document.createElement('tr');
        var td = document.createElement('td');
        td.innerText = 'Header Cell Nested';
        tr.appendChild(td);
        div2.appendChild(tr);
        div1.appendChild(div2);
        thead.appendChild(div1);
        table.appendChild(thead);
        var div_body = document.createElement('div');
        var tr2 = document.createElement('tr');
        var td2 = document.createElement('td');
        td2.innerText = 'Body Cell Nested';
        tr2.appendChild(td2);
        div_body.appendChild(tr2);
        tbody.appendChild(div_body);
        table.appendChild(tbody);
        document.body.appendChild(table);
        return true;
      })();
      )"),
                               web_state());

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  const auto& root_node = page_context->annotated_page_content().root_node();

  // We look for rows traversing the tree.
  bool found_header_row = false;
  bool found_body_row = false;

  // Helper to traverse and find rows.
  std::vector<const optimization_guide::proto::ContentNode*> stack;
  stack.push_back(&root_node);

  while (!stack.empty()) {
    const auto* node = stack.back();
    stack.pop_back();

    if (node->content_attributes().attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW) {
      if (node->content_attributes().table_row_data().type() ==
          optimization_guide::proto::TABLE_ROW_TYPE_HEADER) {
        found_header_row = true;
      } else if (node->content_attributes().table_row_data().type() ==
                 optimization_guide::proto::TABLE_ROW_TYPE_BODY) {
        found_body_row = true;
      }
    }

    for (const auto& child : node->children_nodes()) {
      stack.push_back(&child);
    }
  }
  EXPECT_TRUE(found_header_row);
  EXPECT_TRUE(found_body_row);
}

// Tests that table captions are extracted correctly.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_Table_Caption) {
  auto page_structure = HtmlPage(
      "TableMetadata", RawHtml("<table>"
                               "  <caption style=\"text-transform: "
                               "uppercase;\">My Table Name</caption>"
                               "  <thead><tr><th>Header</th></tr></thead>"
                               "  <tbody><tr><td>Body</td></tr></tbody>"
                               "</table>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& table_node = root_node.children_nodes(0);
  EXPECT_EQ(table_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);

  EXPECT_TRUE(table_node.content_attributes().has_table_data());
  EXPECT_EQ(table_node.content_attributes().table_data().table_name(),
            "MY TABLE NAME");
}

// Tests that elements with CSS table display properties (display: table,
// display: table-row, display: table-cell, display: table-header-group) are
// extracted as TABLE, TABLE_ROW, and TABLE_CELL nodes.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_CssTable) {
  auto page_structure = HtmlPage(
      "CssTable",
      RawHtml("<div style=\"display: table;\">"
              "  <div style=\"display: table-caption;\">CSS Table Caption</div>"
              "  <div style=\"display: table-header-group;\">"
              "    <div style=\"display: table-row;\">"
              "      <div style=\"display: table-cell;\">Header Cell</div>"
              "    </div>"
              "  </div>"
              "  <div style=\"display: table-row;\">"
              "    <div style=\"display: table-cell;\">Body Cell</div>"
              "  </div>"
              "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& table_node = root_node.children_nodes(0);
  EXPECT_EQ(table_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);
  EXPECT_TRUE(table_node.content_attributes().has_table_data());
  EXPECT_EQ(table_node.content_attributes().table_data().table_name(),
            "CSS Table Caption");

  bool found_caption_text = false;
  bool found_header_row = false;
  bool found_body_row = false;

  for (const auto& child : table_node.children_nodes()) {
    if (child.content_attributes().attribute_type() ==
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT &&
        child.content_attributes().text_data().text_content() ==
            "CSS Table Caption") {
      found_caption_text = true;
    } else if (child.content_attributes().attribute_type() ==
               optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW) {
      if (child.content_attributes().table_row_data().type() ==
          optimization_guide::proto::TABLE_ROW_TYPE_HEADER) {
        found_header_row = true;
        ASSERT_GE(child.children_nodes_size(), 1);
        EXPECT_EQ(child.children_nodes(0).content_attributes().attribute_type(),
                  optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_CELL);
      } else if (child.content_attributes().table_row_data().type() ==
                 optimization_guide::proto::TABLE_ROW_TYPE_BODY) {
        found_body_row = true;
        ASSERT_GE(child.children_nodes_size(), 1);
        EXPECT_EQ(child.children_nodes(0).content_attributes().attribute_type(),
                  optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_CELL);
      }
    }
  }

  EXPECT_TRUE(found_caption_text);
  EXPECT_TRUE(found_header_row);
  EXPECT_TRUE(found_body_row);
}

// Tests that elements with ARIA table roles (role="table", role="row",
// role="cell") are extracted as TABLE structures.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_AriaTable) {
  auto page_structure =
      HtmlPage("AriaTable", RawHtml("<div role=\"table\">"
                                    "  <div role=\"row\">"
                                    "    <div role=\"cell\">Aria Cell</div>"
                                    "  </div>"
                                    "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& table_node = root_node.children_nodes(0);
  EXPECT_EQ(table_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE);

  ASSERT_EQ(table_node.children_nodes_size(), 1);
  const auto& row_node = table_node.children_nodes(0);
  EXPECT_EQ(row_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW);

  ASSERT_EQ(row_node.children_nodes_size(), 1);
  const auto& cell_node = row_node.children_nodes(0);
  EXPECT_EQ(cell_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_CELL);
}

// Tests the extraction of form control attributes (input, textarea, select,
// button).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_FormControlData) {
  auto page_structure = HtmlPage(
      "Forms", RawHtml("<html><body><form name=\"f1\" action='/submit'>"
                       "  <input type=\"text\" name=\"t1\" value=\"v1\" "
                       "required placeholder=\"p1\">"
                       "  <input type=\"text\" name=\"t2\" value=\"v2\" "
                       "readonly>"
                       "  <input type=\"checkbox\" checked>"
                       "  <select name=\"s1\">"
                       "    <option value=\"o1\" selected>O1</option>"
                       "    <option disabled>O2</option>"
                       "  </select>"
                       "  <button type=\"submit\">Submit</button>"
                       "  <textarea name=\"texta\">text contents</textarea>"
                       "</form></body></html>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& form_node = root_node.children_nodes(0);

  EXPECT_TRUE(form_node.content_attributes().has_form_data());
  EXPECT_EQ(form_node.content_attributes().form_data().form_name(), "f1");
  // The full URL depends on the test server port, so we check the suffix.
  EXPECT_TRUE(base::EndsWith(
      form_node.content_attributes().form_data().action_url(), "/submit"));

  // 6 inline form controls separated by 5 " " text nodes.
  ASSERT_EQ(form_node.children_nodes_size(), 11);
  const auto* input_text_node = &form_node.children_nodes(0);
  const auto* input_readonly_node = &form_node.children_nodes(2);
  const auto* input_checkbox_node = &form_node.children_nodes(4);
  const auto* select_node = &form_node.children_nodes(6);
  const auto* button_node = &form_node.children_nodes(8);
  const auto* textarea_node = &form_node.children_nodes(10);

  ASSERT_TRUE(input_text_node);
  const auto& fc_text =
      input_text_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_text.field_name(), "t1");
  EXPECT_EQ(fc_text.field_value(), "v1");
  EXPECT_TRUE(fc_text.is_required());
  EXPECT_FALSE(fc_text.is_readonly());
  EXPECT_FALSE(input_text_node->content_attributes().has_interaction_info());
  EXPECT_EQ(fc_text.placeholder(), "p1");

  ASSERT_TRUE(input_readonly_node);
  const auto& fc_readonly =
      input_readonly_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_readonly.field_name(), "t2");
  EXPECT_EQ(fc_readonly.field_value(), "v2");
  EXPECT_FALSE(fc_readonly.is_required());
  EXPECT_TRUE(fc_readonly.is_readonly());
  EXPECT_FALSE(
      input_readonly_node->content_attributes().has_interaction_info());

  ASSERT_TRUE(input_checkbox_node);
  const auto& fc_checkbox =
      input_checkbox_node->content_attributes().form_control_data();
  EXPECT_TRUE(fc_checkbox.is_checked());

  ASSERT_TRUE(select_node);
  EXPECT_EQ(select_node->children_nodes_size(), 0);
  const auto& fc_select = select_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_select.form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_ONE);
  EXPECT_EQ(fc_select.field_name(), "s1");
  ASSERT_EQ(fc_select.select_options_size(), 2);
  EXPECT_EQ(fc_select.select_options(0).value(), "o1");
  EXPECT_EQ(fc_select.select_options(0).text(), "O1");
  EXPECT_TRUE(fc_select.select_options(0).is_selected());
  EXPECT_EQ(fc_select.select_options(1).value(), "O2");
  EXPECT_EQ(fc_select.select_options(1).text(), "O2");
  EXPECT_TRUE(fc_select.select_options(1).is_disabled());

  ASSERT_TRUE(button_node);

  ASSERT_TRUE(textarea_node);
  const auto& fc_textarea =
      textarea_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_textarea.field_name(), "texta");
}

// Tests the extraction of password fields and checks that their value is
// redacted.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_Rich_Extraction_PasswordRedaction) {
  auto page_structure =
      HtmlPage("Password Form",
               RawHtml("<html><body><form name=\"f2\" action='/login'>"
                       "  <input type=\"password\" name=\"pwd\" "
                       "value=\"v3\">"
                       "  <input type=\"password\" name=\"pwd_empty\">"
                       "  <input type=\"text\" name=\"t1\" value=\"v1\">"
                       "  <input type=\"password\" name=\"pwd_changed\" "
                       "value=\"v4\">"
                       "</form></body></html>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Simulate the user clicking a "Show Password" toggle before extraction.
  CallJavascript(
      "let changed_pwd = document.getElementsByName('pwd_changed')[0];"
      "changed_pwd.type = 'text';");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& form_node = root_node.children_nodes(0);

  EXPECT_TRUE(form_node.content_attributes().has_form_data());

  // 4 inline inputs separated by 3 " " text nodes.
  ASSERT_EQ(form_node.children_nodes_size(), 7);
  const auto* input_password_node = &form_node.children_nodes(0);
  const auto* empty_password_node = &form_node.children_nodes(2);
  const auto* input_text_node = &form_node.children_nodes(4);
  const auto* changed_password_node = &form_node.children_nodes(6);

  ASSERT_TRUE(input_password_node);
  const auto& fc_password =
      input_password_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_password.field_name(), "pwd");
  EXPECT_EQ(fc_password.field_value(), "");
  EXPECT_EQ(fc_password.redaction_decision(),
            optimization_guide::proto::RedactionDecision::
                REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);

  ASSERT_TRUE(empty_password_node);
  const auto& fc_empty_password =
      empty_password_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_empty_password.field_name(), "pwd_empty");
  EXPECT_EQ(fc_empty_password.field_value(), "");
  EXPECT_EQ(fc_empty_password.redaction_decision(),
            optimization_guide::proto::RedactionDecision::
                REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD);

  ASSERT_TRUE(input_text_node);
  const auto& fc_text =
      input_text_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_text.field_name(), "t1");
  EXPECT_EQ(fc_text.field_value(), "v1");
  EXPECT_EQ(fc_text.redaction_decision(),
            optimization_guide::proto::RedactionDecision::
                REDACTION_DECISION_NO_REDACTION_NECESSARY);

  ASSERT_TRUE(changed_password_node);
  const auto& fc_changed_password =
      changed_password_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_changed_password.field_name(), "pwd_changed");
  EXPECT_EQ(fc_changed_password.field_value(), "");
  EXPECT_EQ(fc_changed_password.redaction_decision(),
            optimization_guide::proto::RedactionDecision::
                REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
}

// Tests that input fields using CSS text security (custom passwords) are
// correctly identified and redacted.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_CustomPassword) {
  // A simple page with a custom password field (using -webkit-text-security).

  auto page_structure = HtmlPage(
      "CustomPassword",
      RawHtml("<html><body>"
              "<form>"
              "<input type='text' style='-webkit-text-security: disc;' "
              "value='secret'>"
              "</form>"
              "</body></html>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& form_node = root_node.children_nodes(0);
  ASSERT_EQ(form_node.children_nodes_size(), 1);
  const auto& input_node = form_node.children_nodes(0);

  EXPECT_TRUE(input_node.content_attributes().has_form_control_data());
  const auto& form_control_data =
      input_node.content_attributes().form_control_data();

  // Should be identified as a password due to redaction decision
  // REDACTED_CUSTOM_PASSWORD_CSS (6).
  EXPECT_EQ(form_control_data.redaction_decision(),
            optimization_guide::proto::
                REDACTION_DECISION_REDACTED_CUSTOM_PASSWORD_CSS);

  // The value should be empty because it was redacted.
  EXPECT_FALSE(form_control_data.has_field_value());
  EXPECT_EQ(form_control_data.field_value(), "");
}

// Tests that input fields using JS masking (e.g. appearing as a sequence of
// dots) are correctly identified as potential passwords and redacted.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_JSCustomPassword) {
  // A page with a JS-masked password field (e.g., "••••a").
  auto page_structure =
      HtmlPage("JSCustomPassword",
               RawHtml("<html><body>"
                       "<form>"
                       "<input type='text' value='\u2022\u2022\u2022\u2022a' "
                       "name='password_imitation'>"
                       "</form>"
                       "</body></html>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& form_node = root_node.children_nodes(0);
  ASSERT_EQ(form_node.children_nodes_size(), 1);
  const auto& input_node = form_node.children_nodes(0);

  EXPECT_TRUE(input_node.content_attributes().has_form_control_data());
  const auto& form_control_data =
      input_node.content_attributes().form_control_data();

  // Based on JS masking heuristic, this should be redacted.
  EXPECT_EQ(form_control_data.redaction_decision(),
            optimization_guide::proto::
                REDACTION_DECISION_REDACTED_CUSTOM_PASSWORD_JS);
  EXPECT_EQ(form_control_data.field_value(), "");
}

// Tests that a password field with OTP attributes (e.g., name="otp",
// autocomplete="one-time-code") is prioritized and redacted as a password
// rather than an OTP field.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PasswordOverOtpPriority) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageContextScreenshotPasswordRedaction,
                            kPageContextAutofillOtpRedactions},
      /*disabled_features=*/{});

  auto page_structure = HtmlPage(
      "PasswordOverOtp", RawHtml("<html><body>"
                                 "<form>"
                                 "<input type='password' name='otp_code' "
                                 "autocomplete='one-time-code' value='123456'>"
                                 "</form>"
                                 "</body></html>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetExtractAutofillOtpRedactions(true)
          .SetExtractPasswordScreenshotRedactions(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& form_node = root_node.children_nodes(0);
  ASSERT_EQ(form_node.children_nodes_size(), 1);
  const auto& input_node = form_node.children_nodes(0);

  EXPECT_TRUE(input_node.content_attributes().has_form_control_data());
  const auto& form_control_data =
      input_node.content_attributes().form_control_data();

  // The field should be redacted with password priority, not OTP.
  EXPECT_EQ(
      form_control_data.redaction_decision(),
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
  EXPECT_EQ(form_control_data.field_value(), "");
  EXPECT_EQ(form_control_data.form_control_type(),
            optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_PASSWORD);
}

// Tests that Autofill metadata is correctly identified and populated in the
// FormControlData when an APC extraction occurs on a page with a recognized
// Autofill form.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_FormControlData_Autofill) {
  auto page_structure = HtmlPage(
      "Forms",
      RawHtml(
          "<html><body><form name=\"f1\" action='/submit'>"
          "  <input type=\"text\" name=\"t1\" value=\"v1\" "
          "required placeholder=\"p1\">"
          "  <input type=\"text\" name=\"t2\" value=\"v2\" "
          "readonly>"
          "  <input type=\"checkbox\" checked>"
          "  <select name=\"s1\">"
          "    <option value=\"o1\" selected>O1</option>"
          "    <option disabled>O2</option>"
          "  </select>"
          "  <button type=\"submit\">Submit</button>"
          "  <textarea name=\"texta\">text contents</textarea>"
          "  <input type=\"text\" name=\"cc\" "
          "autocomplete=\"cc-number\" value=\"1234\">"  // Field intended for
                                                        // Autofill testing
          "</form></body></html>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);
  builder.SetExtractAutofill(true);
  builder.SetExtractAutofillCreditCardRedactions(true);
  PageContextWrapperConfig config = builder.Build();

  web::WebFrame* main_frame =
      autofill::GetWebFramesManagerForAutofill(web_state())->GetMainWebFrame();
  autofill::AutofillDriverIOS* driver =
      autofill::AutofillDriverIOS::FromWebStateAndWebFrame(web_state(),
                                                           main_frame);
  TestAutofillManager* test_autofill_manager =
      static_cast<TestAutofillManager*>(&driver->GetAutofillManager());

  ASSERT_TRUE(test_autofill_manager->WaitForFormsSeen(1));
  ASSERT_EQ(test_autofill_manager->seen_forms().size(), 1u);

  const autofill::FormData& form = test_autofill_manager->seen_forms()[0];
  autofill::FormStructure* form_structure =
      const_cast<autofill::FormStructure*>(
          test_autofill_manager->FindCachedFormById(form.global_id()));
  ASSERT_TRUE(form_structure);

  // Manually set the field type of 'cc' to CREDIT_CARD_NUMBER to trigger
  // redaction.
  for (auto& field : *form_structure) {
    if (field->name() == u"cc") {
      field->SetTypeTo(autofill::AutofillType(autofill::CREDIT_CARD_NUMBER),
                       /*source=*/std::nullopt);
    }
  }

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& form_node = root_node.children_nodes(0);

  EXPECT_TRUE(form_node.content_attributes().has_form_data());
  EXPECT_EQ(form_node.content_attributes().form_data().form_name(), "f1");
  EXPECT_TRUE(base::EndsWith(
      form_node.content_attributes().form_data().action_url(), "/submit"));

  // 7 inline form controls separated by 6 " " text nodes.
  ASSERT_EQ(form_node.children_nodes_size(), 13);
  const auto* input_cc_node = &form_node.children_nodes(12);
  ASSERT_TRUE(input_cc_node);

  const auto& fc_cc = input_cc_node->content_attributes().form_control_data();
  EXPECT_EQ(fc_cc.field_name(), "cc");

  // Verify Autofill metadata is populated.
  EXPECT_TRUE(fc_cc.has_autofill_section_id());
  EXPECT_EQ(fc_cc.autofill_section_id(), 2u);
  ASSERT_EQ(fc_cc.coarse_autofill_field_type_size(), 1);
  EXPECT_EQ(fc_cc.coarse_autofill_field_type(0),
            optimization_guide::proto::COARSE_AUTOFILL_FIELD_TYPE_CREDIT_CARD);

  // The field value should be cleared because it is a CREDIT_CARD field and
  // SetExtractAutofillCreditCardRedactions evaluates to true.
  EXPECT_FALSE(fc_cc.has_field_value());

  EXPECT_TRUE(fc_cc.has_redaction_decision());
  EXPECT_EQ(fc_cc.redaction_decision(),
            optimization_guide::proto::
                REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
}

// Tests that Autofill section mapping is shared across frames, resulting in
// consistent and sequential section IDs.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_RichExtraction_FormControlData_Autofill_SharedSectionMap) {
  auto page_structure = HtmlPage(
      "Forms",
      RawHtml("<html><body>"
              "  <form name=\"f1\">"
              "    <input type=\"text\" name=\"t1\" value=\"v1\" "
              "autocomplete=\"address-line1\">"
              "  </form>"
              "  <iframe id=\"child_frame\" srcdoc=\""
              "    <html><body>"
              "      <form name=&quot;f2&quot;>"
              "        <input type=&quot;text&quot; name=&quot;t2&quot; "
              "value=&quot;v2&quot; autocomplete=&quot;address-line2&quot;>"
              "      </form>"
              "    </body></html>\">"
              "  </iframe>"
              "</body></html>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Wait for frames to be registered.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(10), ^{
    return autofill::GetWebFramesManagerForAutofill(web_state())
               ->GetAllWebFrames()
               .size() == 2;
  }));

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);
  builder.SetExtractAutofill(true);
  PageContextWrapperConfig config = builder.Build();

  // Mock Autofill data for both frames.
  web::WebFramesManager* frames_manager =
      autofill::GetWebFramesManagerForAutofill(web_state());

  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    autofill::AutofillDriverIOS* driver =
        autofill::AutofillDriverIOS::FromWebStateAndWebFrame(web_state(),
                                                             frame);
    TestAutofillManager* test_autofill_manager =
        static_cast<TestAutofillManager*>(&driver->GetAutofillManager());

    ASSERT_TRUE(test_autofill_manager->WaitForFormsSeen(1));
    const autofill::FormData& form = test_autofill_manager->seen_forms()[0];
    autofill::FormStructure* form_structure =
        const_cast<autofill::FormStructure*>(
            test_autofill_manager->FindCachedFormById(form.global_id()));
    ASSERT_TRUE(form_structure);

    // Assign a section to the field.
    for (auto& field : *form_structure) {
      std::string section_name =
          frame->IsMainFrame() ? "main-section" : "child-section";
      field->set_section(
          autofill::Section::FromAutocomplete({.section = section_name}));
      field->SetTypeTo(autofill::AutofillType(autofill::ADDRESS_HOME_LINE1),
                       /*source=*/std::nullopt);
    }
  }

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Root should have form (f1) and iframe (child_frame).
  ASSERT_GE(root_node.children_nodes_size(), 2);

  const auto& form_node = root_node.children_nodes(0);

  ASSERT_GE(form_node.children_nodes_size(), 1);
  const auto& fc_main =
      form_node.children_nodes(0).content_attributes().form_control_data();

  // Verify section ID for main frame field.
  EXPECT_TRUE(fc_main.has_autofill_section_id());
  uint32_t main_section_id = fc_main.autofill_section_id();

  // Access the child frame's input field directly by index.
  // Root (0) -> Form f1
  // Root (1) -> Iframe child_frame
  const auto& iframe_node = root_node.children_nodes(1);
  ASSERT_GE(iframe_node.children_nodes_size(), 1);
  const auto& child_root = iframe_node.children_nodes(0);
  ASSERT_GE(child_root.children_nodes_size(), 1);
  const auto& child_form = child_root.children_nodes(0);
  ASSERT_GE(child_form.children_nodes_size(), 1);
  const auto& child_input = child_form.children_nodes(0);

  const auto& fc_child = child_input.content_attributes().form_control_data();
  EXPECT_EQ(fc_child.field_name(), "t2");
  EXPECT_TRUE(fc_child.has_autofill_section_id());
  uint32_t child_section_id = fc_child.autofill_section_id();

  // Verify that the section IDs are sequential across frames, proving the map
  // is shared.
  EXPECT_EQ(main_section_id, 0u);
  EXPECT_EQ(child_section_id, 1u);
}

// Tests that Canvas Metadata is extracted correctly.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_Canvas) {
  auto page_structure =
      HtmlPage("RichExtraction_Canvas",
               RawHtml("<canvas width=\"200\" height=\"100\"></canvas>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Root -> Canvas
  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& canvas_node = root_node.children_nodes(0);
  EXPECT_EQ(canvas_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CANVAS);
  EXPECT_EQ(canvas_node.content_attributes().canvas_data().layout_width(), 200);
  EXPECT_EQ(canvas_node.content_attributes().canvas_data().layout_height(),
            100);
}

// Tests that SVG inner text is extracted correctly.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_Svg) {
  auto page_structure = HtmlPage(
      "RichExtraction_Svg",
      RawHtml("<svg width=\"100\" height=\"100\"><title>Title</title><text>SVG "
              "Text</text></svg>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Root -> SVG
  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& svg_node = root_node.children_nodes(0);
  EXPECT_EQ(svg_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_SVG_ROOT);
  EXPECT_FALSE(svg_node.content_attributes().has_svg_root_data());

  // Verify that the child text was extracted.
  ASSERT_EQ(svg_node.children_nodes_size(), 1);
  const auto& text_node = svg_node.children_nodes(0);
  EXPECT_EQ(text_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(text_node.content_attributes().text_data().text_content(),
            "SVG Text");
}

// Tests that Video Metadata is extracted correctly.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_Video) {
  auto page_structure = HtmlPage(
      "RichExtraction_Video",
      RawHtml("<video src=\"https://example.com/video.mp4\"></video>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Root -> Video
  ASSERT_EQ(root_node.children_nodes_size(), 1);
  const auto& video_node = root_node.children_nodes(0);
  EXPECT_EQ(video_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_VIDEO);
  EXPECT_EQ(video_node.content_attributes().video_data().url(),
            "https://example.com/video.mp4");
}

// Tests that media data for video is correctly extracted from the page.
TEST_F(PageContextWrapperTest, PopulatePageContext_MediaData_Video) {
  // Define the page structure with a video element.
  // Note: We use a script to set properties because the fake environment
  // might not load actual media resources or update duration/currentTime.
  auto page_structure =
      HtmlPage("Media Page", RawHtml("<video id='test-video' controls>"
                                     "<source src='movie.mp4' type='video/mp4'>"
                                     "</video>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Inject JS to mock video state.
  CallJavascript(R"(
    (function() {
      const v = document.getElementById('test-video');
      if (!v) return "Video not found";

      Object.defineProperty(v, 'duration', { value: 120.5 });
      Object.defineProperty(v, 'currentTime', { value: 10.0 });
      Object.defineProperty(v, 'paused', { value: false });
      Object.defineProperty(v, 'ended', { value: false });

      const props = {
        paused: v.paused,
        ended: v.ended,
        duration: v.duration,
        currentTime: v.currentTime,
        tagName: v.tagName
      };
      return JSON.stringify(props);
    })()
  )");

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& main_frame_data =
      page_context->annotated_page_content().main_frame_data();
  ASSERT_TRUE(main_frame_data.has_media_data());

  const auto& media_data = main_frame_data.media_data();
  EXPECT_EQ(media_data.media_data_type(),
            optimization_guide::proto::MEDIA_DATA_TYPE_VIDEO);
  EXPECT_EQ(media_data.duration_milliseconds(), 120500);         // 120.5 * 1000
  EXPECT_EQ(media_data.current_position_milliseconds(), 10000);  // 10.0 * 1000
  EXPECT_TRUE(media_data.is_playing());
}

// Tests that media data for video is omitted if duration is Infinity.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_MediaData_Video_InfinityDuration) {
  auto page_structure =
      HtmlPage("Media Page", RawHtml("<video id='test-video' controls>"
                                     "<source src='movie.mp4' type='video/mp4'>"
                                     "</video>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Inject JS to mock video state with Infinity duration.
  CallJavascript(R"(
    (function() {
      const v = document.getElementById('test-video');
      if (!v) return "Video not found";

      Object.defineProperty(v, 'duration', { value: Infinity });
      Object.defineProperty(v, 'currentTime', { value: 10.0 });
      Object.defineProperty(v, 'paused', { value: false });
      Object.defineProperty(v, 'ended', { value: false });

      return "Video mocked";
    })()
  )");

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& main_frame_data =
      page_context->annotated_page_content().main_frame_data();
  // Media data should be omitted because duration is Infinity.
  EXPECT_FALSE(main_frame_data.has_media_data());
}

// Tests that media data for video is omitted if currentTime is Infinity.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_MediaData_Video_InfinityCurrentTime) {
  auto page_structure =
      HtmlPage("Media Page", RawHtml("<video id='test-video' controls>"
                                     "<source src='movie.mp4' type='video/mp4'>"
                                     "</video>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Inject JS to mock video state with Infinity currentTime.
  CallJavascript(R"(
    (function() {
      const v = document.getElementById('test-video');
      if (!v) return "Video not found";

      Object.defineProperty(v, 'duration', { value: 120.5 });
      Object.defineProperty(v, 'currentTime', { value: Infinity });
      Object.defineProperty(v, 'paused', { value: false });
      Object.defineProperty(v, 'ended', { value: false });

      return "Video mocked";
    })()
  )");

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& main_frame_data =
      page_context->annotated_page_content().main_frame_data();
  // Media data should be omitted because currentTime is Infinity.
  EXPECT_FALSE(main_frame_data.has_media_data());
}

// Tests that media data for audio is correctly extracted from the page.
TEST_F(PageContextWrapperTest, PopulatePageContext_MediaData_Audio) {
  // Define the page structure with an audio element.
  auto page_structure = HtmlPage(
      "Media Page", RawHtml("<audio id='test-audio' controls>"
                            "<source src='audio.mp3' type='audio/mpeg'>"
                            "</audio>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Inject JS to mock audio state.
  CallJavascript(R"(
    (function() {
      const a = document.getElementById('test-audio');
      if (!a) return "Audio not found";

      Object.defineProperty(a, 'duration', { value: 60.5 });
      Object.defineProperty(a, 'currentTime', { value: 15.0 });
      Object.defineProperty(a, 'paused', { value: false });
      Object.defineProperty(a, 'ended', { value: false });

      return "Audio mocked";
    })()
  )");

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(true);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& main_frame_data =
      page_context->annotated_page_content().main_frame_data();
  ASSERT_TRUE(main_frame_data.has_media_data());

  const auto& media_data = main_frame_data.media_data();
  EXPECT_EQ(media_data.media_data_type(),
            optimization_guide::proto::MEDIA_DATA_TYPE_AUDIO);
  EXPECT_EQ(media_data.duration_milliseconds(), 60500);          // 60.5 * 1000
  EXPECT_EQ(media_data.current_position_milliseconds(), 15000);  // 15.0 * 1000
  EXPECT_TRUE(media_data.is_playing());
}

// Tests that Autofill profile and payment data presence maps to the root node's
// AutofillInformation proto correctly.
TEST_F(PageContextWrapperTest, PopulatePageContext_AutofillInformation) {
  // Define a simple page structure.
  auto page_structure = HtmlPage("Autofill Page", RawHtml("<p>Hello</p>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  autofill::TestPersonalDataManager& pdm =
      static_cast<autofill::TestPersonalDataManager&>(
          autofill_client_->GetPersonalDataManager());

  // Add an address profile to the AddressDataManager.
  autofill::AutofillProfile profile = autofill::test::GetFullProfile();
  pdm.address_data_manager().AddProfile(profile);

  // Add a credit card to the PaymentsDataManager.
  autofill::CreditCard card = autofill::test::GetCreditCard();
  pdm.payments_data_manager().AddCreditCard(card);

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(false);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  ASSERT_TRUE(annotated_page_content.has_profile_information());
  ASSERT_TRUE(
      annotated_page_content.profile_information().has_autofill_information());

  const auto& autofill_info =
      annotated_page_content.profile_information().autofill_information();

  // Verify both address and credit card are present.
  EXPECT_EQ(autofill_info.fillable_data_size(), 2);
  EXPECT_THAT(
      autofill_info.fillable_data(),
      testing::UnorderedElementsAre(
          optimization_guide::proto::AutofillInformation_FillableData_ADDRESS,
          optimization_guide::proto::
              AutofillInformation_FillableData_CREDIT_CARD));
}

// Tests that when Autofill profile and payment data are unavailable, the
// autofill information is empty.
TEST_F(PageContextWrapperTest, PopulatePageContext_AutofillInformation_Empty) {
  // Define a simple page structure.
  auto page_structure = HtmlPage("Autofill Page", RawHtml("<p>Hello</p>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Note: We deliberately do NOT add any profiles or credit cards to the
  // PersonalDataManager.

  PageContextWrapperConfigBuilder builder;
  builder.SetUseRichExtraction(false);

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), builder.Build(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();

  ASSERT_TRUE(annotated_page_content.has_profile_information());
  ASSERT_TRUE(
      annotated_page_content.profile_information().has_autofill_information());

  const auto& autofill_info =
      annotated_page_content.profile_information().autofill_information();

  // Verify that the fillable data is empty.
  EXPECT_EQ(autofill_info.fillable_data_size(), 0);
}

// Tests that attempting to trigger two extractions on one wrapper fails.
TEST_F(PageContextWrapperTest, EnforcesOneTimeUse_Populate) {
  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:web_state()
                                completionCallback:base::DoNothing()];

  [wrapper populatePageContextFieldsAsync];

  EXPECT_CHECK_DEATH([wrapper populatePageContextFieldsAsync]);
}

// Tests extraction of various clickability reasons (e.g., standard controls,
// ARIA roles, event handlers, tabindex, and pseudo-classes) as well as
// focusability attributes.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_NodeInteraction_Clickable) {
  auto page_structure = HtmlPage(
      "Clickable Test",
      RawHtml("<button id='btn'>Button</button>"
              "<div role='button' id='aria_btn'>Aria Button</div>"
              "<input type='text' id='input_text'>"
              "<div style='cursor: pointer;' id='cursor_ptr'>Pointer</div>"
              "<div onclick='void(0)' id='onclick'>On Click</div>"
              "<div tabindex='0' id='tabindex'>Tab Index</div>"
              "<div contenteditable='true' id='editable'>Editable</div>"
              "<input type='text' autocomplete='name' id='autocomplete'>"
              "<div tabindex='-1' id='tabindex_minus_1'>Tab Index -1</div>"
              "<div onmousedown='void(0)' id='onmousedown'>Mouse Down</div>"
              "<div onmouseover='void(0)' id='onmouseover'>Mouse Over</div>"
              "<div onmouseenter='void(0)' id='onmouseenter'>Mouse Enter</div>"
              "<div onkeydown='void(0)' id='onkeydown'>Key Down</div>"
              "<div aria-haspopup='true' id='aria_haspopup'>Has Popup</div>"
              "<div aria-expanded='true' id='aria_expanded_true'>Expanded "
              "True</div>"
              "<div aria-expanded='false' id='aria_expanded_false'>Expanded "
              "False</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  const auto& root = page_context->annotated_page_content().root_node();

  ASSERT_EQ(16, root.children_nodes_size());

  // 1. Button (CLICKABILITY_REASON_CLICKABLE_CONTROL).
  const auto& btn = root.children_nodes(0);
  EXPECT_TRUE(btn.content_attributes().has_interaction_info());
  EXPECT_THAT(
      btn.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL));

  // 2. Aria Button (CLICKABILITY_REASON_ARIA_ROLE).
  const auto& aria = root.children_nodes(1);
  EXPECT_TRUE(aria.content_attributes().has_interaction_info());
  EXPECT_THAT(
      aria.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_ROLE));

  // 3. Input Text (CLICKABILITY_REASON_CLICKABLE_CONTROL).
  const auto& input = root.children_nodes(2);
  EXPECT_TRUE(input.content_attributes().has_interaction_info());
  EXPECT_THAT(
      input.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL));

  // 4. Pointer Cursor (CLICKABILITY_REASON_CURSOR_POINTER)
  const auto& ptr = root.children_nodes(3);
  EXPECT_TRUE(ptr.content_attributes().has_interaction_info());
  EXPECT_THAT(
      ptr.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_CURSOR_POINTER));

  // 5. OnClick (CLICKABILITY_REASON_CLICK_HANDLER).
  const auto& click = root.children_nodes(4);
  EXPECT_TRUE(click.content_attributes().has_interaction_info());
  EXPECT_THAT(
      click.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_CLICK_HANDLER));

  // 6. TabIndex (CLICKABILITY_REASON_TAB_INDEX, Focusable).
  const auto& tab = root.children_nodes(5);
  EXPECT_TRUE(tab.content_attributes().has_interaction_info());
  EXPECT_THAT(
      tab.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_TAB_INDEX));
  EXPECT_TRUE(tab.content_attributes().interaction_info().is_focusable());

  // 7. ContentEditable (CLICKABILITY_REASON_EDITABLE).
  const auto& editable = root.children_nodes(6);
  EXPECT_TRUE(editable.content_attributes().has_interaction_info());
  EXPECT_THAT(
      editable.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_EDITABLE));

  // 8. Autocomplete (CLICKABILITY_REASON_AUTOCOMPLETE).
  const auto& autocomplete = root.children_nodes(7);
  EXPECT_TRUE(autocomplete.content_attributes().has_interaction_info());
  EXPECT_THAT(autocomplete.content_attributes()
                  .interaction_info()
                  .clickability_reasons(),
              testing::Contains(
                  optimization_guide::proto::CLICKABILITY_REASON_AUTOCOMPLETE));

  // 9. TabIndex -1 (CLICKABILITY_REASON_TAB_INDEX, Focusable).
  const auto& tab_minus_1 = root.children_nodes(8);
  EXPECT_TRUE(tab_minus_1.content_attributes().has_interaction_info());
  EXPECT_THAT(tab_minus_1.content_attributes()
                  .interaction_info()
                  .clickability_reasons(),
              testing::Contains(
                  optimization_guide::proto::CLICKABILITY_REASON_TAB_INDEX));
  EXPECT_TRUE(
      tab_minus_1.content_attributes().interaction_info().is_focusable());

  // 10. Mouse Down (CLICKABILITY_REASON_MOUSE_CLICK).
  const auto& mouse_down = root.children_nodes(9);
  EXPECT_TRUE(mouse_down.content_attributes().has_interaction_info());
  EXPECT_THAT(
      mouse_down.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_MOUSE_CLICK));

  // 11. Mouse Over (CLICKABILITY_REASON_MOUSE_OVER).
  const auto& mouse_over = root.children_nodes(10);
  EXPECT_TRUE(mouse_over.content_attributes().has_interaction_info());
  EXPECT_THAT(
      mouse_over.content_attributes().interaction_info().clickability_reasons(),
      testing::AllOf(
          testing::Contains(
              optimization_guide::proto::CLICKABILITY_REASON_MOUSE_OVER),
          testing::Not(testing::Contains(
              optimization_guide::proto::CLICKABILITY_REASON_MOUSE_HOVER))));

  // 12. Mouse Enter (CLICKABILITY_REASON_MOUSE_ENTER).
  const auto& mouse_enter = root.children_nodes(11);
  EXPECT_TRUE(mouse_enter.content_attributes().has_interaction_info());
  EXPECT_THAT(
      mouse_enter.content_attributes()
          .interaction_info()
          .clickability_reasons(),
      testing::AllOf(
          testing::Contains(
              optimization_guide::proto::CLICKABILITY_REASON_MOUSE_ENTER),
          testing::Not(testing::Contains(
              optimization_guide::proto::CLICKABILITY_REASON_MOUSE_HOVER))));

  // 13. Key Down (CLICKABILITY_REASON_KEY_EVENTS).
  const auto& key_down = root.children_nodes(12);
  EXPECT_TRUE(key_down.content_attributes().has_interaction_info());
  EXPECT_THAT(
      key_down.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_KEY_EVENTS));

  // 14. Aria Has Popup (CLICKABILITY_REASON_ARIA_HAS_POPUP).
  const auto& has_popup = root.children_nodes(13);
  EXPECT_TRUE(has_popup.content_attributes().has_interaction_info());
  EXPECT_THAT(
      has_popup.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_HAS_POPUP));

  // 15. Aria Expanded True (CLICKABILITY_REASON_ARIA_EXPANDED_TRUE).
  const auto& expanded_true = root.children_nodes(14);
  EXPECT_TRUE(expanded_true.content_attributes().has_interaction_info());
  EXPECT_THAT(
      expanded_true.content_attributes()
          .interaction_info()
          .clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_TRUE));

  // 16. Aria Expanded False (CLICKABILITY_REASON_ARIA_EXPANDED_FALSE).
  const auto& expanded_false = root.children_nodes(15);
  EXPECT_TRUE(expanded_false.content_attributes().has_interaction_info());
  EXPECT_THAT(
      expanded_false.content_attributes()
          .interaction_info()
          .clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_FALSE));
}

// Tests that anchor tags are correctly evaluated for focusability
// based on the presence of the href attribute.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_NodeInteraction_AnchorFocus) {
  auto page_structure = HtmlPage(
      "Anchor Focus Test",
      RawHtml("<a href='http://foo.com' id='link_a'>Anchor With Href</a>"
              "<a id='no_href_a'>Anchor Without Href</a>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  const auto& root = page_context->annotated_page_content().root_node();

  ASSERT_EQ(2, root.children_nodes_size());

  // Verify anchor with href is focusable.
  const auto& link_a = root.children_nodes(0);
  EXPECT_TRUE(link_a.content_attributes().has_interaction_info());
  EXPECT_TRUE(link_a.content_attributes().interaction_info().is_focusable());

  // Verify anchor without href is not focusable.
  const auto& no_href_a = root.children_nodes(1);
  EXPECT_FALSE(
      no_href_a.content_attributes().interaction_info().is_focusable());
}

// Tests extraction and mapping of elements that are functionally or visually
// disabled, ensuring appropriate disabled reasons are captured.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_NodeInteraction_Disabled) {
  auto page_structure = HtmlPage(
      "Disabled Test",
      RawHtml("<button disabled id='disabled_btn'>Disabled</button>"
              "<div aria-disabled='true' id='aria_disabled'>Aria Disabled</div>"
              "<div style='cursor: not-allowed;' id='cursor_disabled'>Cursor "
              "Disabled</div>"
              "<button style='pointer-events: none;' id='pe_none_btn'>Pointer "
              "Events None</button>"
              "<button inert id='inert_btn'>Inert</button>"
              "<input type='text' readonly id='readonly_input'>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  const auto& root = page_context->annotated_page_content().root_node();
  ASSERT_EQ(root.children_nodes_size(), 6);

  // 1. Button (Disabled attribute) -> is_disabled = true, reason = DISABLED.
  const auto& btn = root.children_nodes(0);
  ASSERT_TRUE(btn.content_attributes().has_interaction_info());
  EXPECT_TRUE(btn.content_attributes().interaction_info().is_disabled());
  EXPECT_THAT(
      btn.content_attributes()
          .interaction_info()
          .interaction_disabled_reasons(),
      testing::Contains(
          optimization_guide::proto::INTERACTION_DISABLED_REASON_DISABLED));

  // 2. Aria Button (aria-disabled='true') -> is_disabled = true, reason =
  // ARIA_DISABLED.
  const auto& aria = root.children_nodes(1);
  ASSERT_TRUE(aria.content_attributes().has_interaction_info());
  EXPECT_TRUE(aria.content_attributes().interaction_info().is_disabled());
  EXPECT_THAT(aria.content_attributes()
                  .interaction_info()
                  .interaction_disabled_reasons(),
              testing::Contains(optimization_guide::proto::
                                    INTERACTION_DISABLED_REASON_ARIA_DISABLED));

  // 3. Cursor Disabled (cursor: not-allowed) -> is_disabled = false (visual
  // only), reason = CURSOR_NOT_ALLOWED.
  const auto& cursor = root.children_nodes(2);
  ASSERT_TRUE(cursor.content_attributes().has_interaction_info());
  EXPECT_FALSE(cursor.content_attributes().interaction_info().is_disabled());
  EXPECT_THAT(
      cursor.content_attributes()
          .interaction_info()
          .interaction_disabled_reasons(),
      testing::Contains(optimization_guide::proto::
                            INTERACTION_DISABLED_REASON_CURSOR_NOT_ALLOWED));

  // 4. Pointer Events None (pointer-events: none) -> reason =
  // POINTER_EVENTS_NONE.
  const auto& pe_none = root.children_nodes(3);
  ASSERT_TRUE(pe_none.content_attributes().has_interaction_info());
  EXPECT_FALSE(pe_none.content_attributes().interaction_info().is_disabled());
  EXPECT_THAT(
      pe_none.content_attributes()
          .interaction_info()
          .interaction_disabled_reasons(),
      testing::Contains(optimization_guide::proto::
                            INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE));

  // 5. Inert Button (inert) -> reason = POINTER_EVENTS_NONE.
  const auto& inert = root.children_nodes(4);
  ASSERT_TRUE(inert.content_attributes().has_interaction_info());
  EXPECT_FALSE(inert.content_attributes().interaction_info().is_disabled());
  EXPECT_THAT(
      inert.content_attributes()
          .interaction_info()
          .interaction_disabled_reasons(),
      testing::Contains(optimization_guide::proto::
                            INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE));

  // 6. Readonly input (readonly) -> is_readonly = true, is_disabled = false.
  const auto& readonly_attrs = root.children_nodes(5).content_attributes();
  ASSERT_TRUE(readonly_attrs.has_form_control_data());
  EXPECT_TRUE(readonly_attrs.form_control_data().is_readonly());
  ASSERT_TRUE(readonly_attrs.has_interaction_info());
  EXPECT_FALSE(readonly_attrs.interaction_info().is_disabled());
  EXPECT_THAT(readonly_attrs.interaction_info().interaction_disabled_reasons(),
              testing::IsEmpty());
}

// Tests that an interactive element clipped offscreen inside an overflow
// container receives INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE and has
// its positive interaction signals stripped.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_NodeInteraction_VisuallyUnreachable) {
  auto page_structure = HtmlPage(
      "Visually Unreachable Test",
      RawHtml("<div style='width: 100px; height: 100px; overflow: hidden;'>"
              "<button style='position: relative; left: -200px;' "
              "id='offscreen_btn'>Offscreen</button>"
              "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  const auto& root = page_context->annotated_page_content().root_node();
  ASSERT_GE(root.children_nodes_size(), 1);
  const auto* btn_node = FindFirstFormControlNode(root);
  ASSERT_NE(btn_node, nullptr);
  const auto& btn = *btn_node;
  ASSERT_TRUE(btn.content_attributes().has_interaction_info());
  EXPECT_FALSE(btn.content_attributes().interaction_info().is_focusable());
  EXPECT_TRUE(btn.content_attributes()
                  .interaction_info()
                  .clickability_reasons()
                  .empty());
  EXPECT_THAT(
      btn.content_attributes()
          .interaction_info()
          .interaction_disabled_reasons(),
      testing::Contains(optimization_guide::proto::
                            INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE));
}

// Tests extraction of scroller bounds and visibility mapping, including
// explicit checks for independent horizontal/vertical scrolling capabilities
// and ensuring non-scrolling overflow elements are cleanly ignored.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_NodeInteraction_Scroller) {
  auto page_structure = HtmlPage(
      "Scroller Test",
      RawHtml("<div style='width: 50px; height: 50px; overflow: auto;' "
              "id='scroller'>"
              "  <div style='width: 100px; height: 100px;'>Content</div>"
              "</div>"
              "<div style='width: 50px; height: 50px; overflow-x: scroll; "
              "overflow-y: hidden;' id='horizontal_scroller'>"
              "  <div style='width: 100px; height: 50px;'>Content</div>"
              "</div>"
              "<div style='width: 50px; height: 50px; overflow: hidden;' "
              "id='hidden'>"
              "  <div style='width: 100px; height: 100px;'>Content</div>"
              "</div>"
              "<canvas width='10' height='10'></canvas>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);
  const auto& root = page_context->annotated_page_content().root_node();

  // 1. Scroller Div (50x50 view, 100x100 content).
  const auto& scroller = root.children_nodes(0);
  ASSERT_TRUE(scroller.content_attributes().has_interaction_info());
  EXPECT_TRUE(
      scroller.content_attributes().interaction_info().has_scroller_info());

  const auto& info =
      scroller.content_attributes().interaction_info().scroller_info();
  EXPECT_GT(info.scrolling_bounds().width(), 50);
  EXPECT_GT(info.scrolling_bounds().height(), 50);
  EXPECT_TRUE(info.user_scrollable_horizontal());
  EXPECT_TRUE(info.user_scrollable_vertical());
  EXPECT_EQ(info.visible_area().x(), 0);
  EXPECT_EQ(info.visible_area().y(), 0);
  EXPECT_GT(info.visible_area().width(), 0);
  EXPECT_GT(info.visible_area().height(), 0);

  // 2. Horizontal Scroller (50x50 view, 100x50 content).
  const auto& horizontal_scroller = root.children_nodes(1);
  ASSERT_TRUE(horizontal_scroller.content_attributes().has_interaction_info());
  EXPECT_TRUE(horizontal_scroller.content_attributes()
                  .interaction_info()
                  .has_scroller_info());

  const auto& horizontal_info = horizontal_scroller.content_attributes()
                                    .interaction_info()
                                    .scroller_info();
  EXPECT_GT(horizontal_info.scrolling_bounds().width(), 50);
  // No vertical scrolling -> height might just be 50.
  EXPECT_GE(horizontal_info.scrolling_bounds().height(), 50);
  EXPECT_TRUE(horizontal_info.user_scrollable_horizontal());
  EXPECT_FALSE(horizontal_info.user_scrollable_vertical());

  // 3. Hidden Scroller (Overflow hidden, not a scroller).
  // Even though it has overflow: hidden, it is not scrollable, therefore it
  // doesn't have scroller_info. It doesn't even have interaction_info in this
  // test because it is just a generic container.
  // We check that the node is there but has no interaction info.
  const auto& hidden = root.children_nodes(2);
  EXPECT_FALSE(hidden.content_attributes().has_interaction_info());
}

// Tests that the page context extracts text color with APCv2.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_Text_Color) {
  auto page_structure =
      HtmlPage("RichExtraction_Text_Color",
               RawHtml("<p style=\"color: rgb(0, 255, 0)\">Green Text</p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 1);

  // Check Paragraph
  const auto& p_node = root_node.children_nodes(0);
  ASSERT_EQ(p_node.children_nodes_size(), 1);
  const auto& p_text_node = p_node.children_nodes(0);
  EXPECT_EQ(p_text_node.content_attributes().text_data().text_content(),
            "Green Text");

  // Check Color
  // Green: (0, 255, 0) -> (255 << 24) | (0 << 16) | (255 << 8) | 0
  // = 4278190080 | 0 | 65280 | 0 = 4278255360
  ASSERT_TRUE(p_text_node.content_attributes().text_data().has_text_style());
  EXPECT_EQ(p_text_node.content_attributes().text_data().text_style().color(),
            4278255360u);
}

// Tests the extraction of paid content metadata based on ld+json.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PaidContent_Json) {
  auto page_structure = HtmlPage("RichExtraction_PaidContent",
                                 RawHtml("<p id=\"target\">Some paid "
                                         "content here.</p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  web::test::ExecuteJavaScript(@"var s = document.createElement('script');"
                                "s.type = 'application/ld+json';"
                                "s.textContent = '{"
                                "  \"@context\": \"https://schema.org\","
                                "  \"@type\": \"NewsArticle\","
                                "  \"isAccessibleForFree\": false,"
                                "  \"hasPart\": {"
                                "    \"@type\": \"WebPageElement\","
                                "    \"isAccessibleForFree\": false,"
                                "    \"cssSelector\": \"#target\""
                                "  }"
                                "}';"
                                "document.head.appendChild(s);",
                               web_state());

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetUseRichExtraction(true)
                                        .SetExtractPaidContent(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& frame_data = annotated_page_content.main_frame_data();
  EXPECT_TRUE(frame_data.has_paid_content_metadata());
  EXPECT_TRUE(frame_data.paid_content_metadata().contains_paid_content());

  // Verify the target node received the PAID_CONTENT role from the cssSelector.
  ASSERT_EQ(annotated_page_content.root_node().children_nodes_size(), 1);
  const auto& target_node =
      annotated_page_content.root_node().children_nodes(0);
  EXPECT_EQ(target_node.content_attributes().annotated_roles_size(), 1);
  EXPECT_EQ(target_node.content_attributes().annotated_roles(0),
            optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT);
}

// Tests the extraction of paid content metadata based on malformed ld+json
// (e.g. trailing comma, unescaped newlines) using the fallback slow-path
// parser.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PaidContent_MalformedJson) {
  auto page_structure = HtmlPage("RichExtraction_PaidContent_MalformedJson",
                                 RawHtml("<p id=\"target\">Some paid "
                                         "content here.</p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  web::test::ExecuteJavaScript(@"var s = document.createElement('script');"
                                "s.type = 'application/ld+json';"
                                "s.textContent = '{"
                                "  \"@context\": \"https://schema.org\","
                                "  \"@type\": \"NewsArticle\","
                                "  \"isAccessibleForFree\": false,"
                                "  \"hasPart\": {"
                                "    \"@type\": \"WebPageElement\","
                                "    \"isAccessibleForFree\": false,"
                                "    \"cssSelector\": \"#target\""
                                "  },"  // Trailing comma!
                                "}';"
                                "document.head.appendChild(s);",
                               web_state());

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetUseRichExtraction(true)
                                        .SetExtractPaidContent(true)
                                        .SetAttemptPaidContentJsonFixing(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& frame_data = annotated_page_content.main_frame_data();
  EXPECT_TRUE(frame_data.has_paid_content_metadata());
  EXPECT_TRUE(frame_data.paid_content_metadata().contains_paid_content());

  // Verify the target node received the PAID_CONTENT role from the cssSelector.
  ASSERT_EQ(annotated_page_content.root_node().children_nodes_size(), 1);
  const auto& target_node =
      annotated_page_content.root_node().children_nodes(0);
  EXPECT_EQ(target_node.content_attributes().annotated_roles_size(), 1);
  EXPECT_EQ(target_node.content_attributes().annotated_roles(0),
            optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT);
}

// Tests that the extraction of paid content metadata based on malformed ld+json
// fails when the fallback fixing parser is explicitly disabled.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_RichExtraction_PaidContent_MalformedJson_FixingDisabled) {
  auto page_structure =
      HtmlPage("RichExtraction_PaidContent_MalformedJson_FixingDisabled",
               RawHtml("<p id=\"target\">Some paid "
                       "content here.</p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  web::test::ExecuteJavaScript(@"var s = document.createElement('script');"
                                "s.type = 'application/ld+json';"
                                "s.textContent = '{"
                                "  \"@context\": \"https://schema.org\","
                                "  \"@type\": \"NewsArticle\","
                                "  \"isAccessibleForFree\": false,"
                                "  \"hasPart\": {"
                                "    \"@type\": \"WebPageElement\","
                                "    \"isAccessibleForFree\": false,"
                                "    \"cssSelector\": \"#target\""
                                "  },"  // Trailing comma!
                                "}';"
                                "document.head.appendChild(s);",
                               web_state());

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetUseRichExtraction(true)
                                        .SetExtractPaidContent(true)
                                        .SetAttemptPaidContentJsonFixing(false)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  const auto& frame_data =
      page_context->annotated_page_content().main_frame_data();
  // Validates that the metadata doesn't exist because parsing the JSON failed.
  EXPECT_FALSE(frame_data.has_paid_content_metadata());
}

// Tests the extraction of paid content metadata based on page metadata.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PaidContent_PageMetadata) {
  auto page_structure = HtmlPage(
      "RichExtraction_PaidContent_PageMetadata",
      RawHtml("<p><meta itemprop=\"isAccessibleForFree\" content=\"false\">"
              "Some paid content here.</p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetUseRichExtraction(true)
                                        .SetExtractPaidContent(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& frame_data = annotated_page_content.main_frame_data();
  EXPECT_TRUE(frame_data.has_paid_content_metadata());
  EXPECT_TRUE(frame_data.paid_content_metadata().contains_paid_content());

  // Verify the target block received the PAID_CONTENT role from the meta
  // fallback parent element match.
  ASSERT_EQ(annotated_page_content.root_node().children_nodes_size(), 1);
  const auto& target_node =
      annotated_page_content.root_node().children_nodes(0);
  EXPECT_EQ(target_node.content_attributes().annotated_roles_size(), 1);
  EXPECT_EQ(target_node.content_attributes().annotated_roles(0),
            optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT);
}

// Tests that `extract_paid_content(false)` correctly gates the entire feature
// even if `attempt_paid_content_json_fixing` is true.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PaidContent_IndependentGating) {
  auto page_structure = HtmlPage("RichExtraction_PaidContent_IndependentGating",
                                 RawHtml("<p id=\"target\">Some paid "
                                         "content here.</p>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  web::test::ExecuteJavaScript(@"var s = document.createElement('script');"
                                "s.type = 'application/ld+json';"
                                "s.textContent = '{"
                                "  \"isAccessibleForFree\": false"
                                "}';"
                                "document.head.appendChild(s);",
                               web_state());

  // Disable extraction but enable fixing. Result should be no extraction.
  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetUseRichExtraction(true)
                                        .SetExtractPaidContent(false)
                                        .SetAttemptPaidContentJsonFixing(true)
                                        .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  const auto& frame_data =
      page_context->annotated_page_content().main_frame_data();
  EXPECT_FALSE(frame_data.has_paid_content_metadata());
}

// Tests that ARIA labels are extracted correctly.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_AriaLabel) {
  auto page_structure = HtmlPage(
      "AriaLabel",
      RawHtml("  <div id=\"label1\">Label 1</div>"
              "  <div id=\"label2\">Label 2</div>"
              "  <div id=\"label3\">Unused label</div>"
              "  <button aria-label=\"Direct Label\" aria-labelledby=\"label1 "
              "label2\">Click me</button>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 4);

  const auto& button_node = root_node.children_nodes(3);
  EXPECT_EQ(button_node.content_attributes().label(), "Label 1 Label 2");
}

// Tests that label nodes are correctly associated with their `for` elements.
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcV2_LabelForDomNodeId) {
  auto page_structure =
      HtmlPage("Label Test", RawHtml("<label for='myInput'><span>My "
                                     "<strong>Label</strong></span></"
                                     "label><input id='myInput' type='text'>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& root = page_context->annotated_page_content().root_node();
  ASSERT_EQ(root.children_nodes_size(), 2);

  const auto& label_node = root.children_nodes(0);
  const auto& input_node = root.children_nodes(1);

  ASSERT_EQ(label_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  ASSERT_EQ(input_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);

  EXPECT_TRUE(
      input_node.content_attributes().has_common_ancestor_dom_node_id());
  EXPECT_EQ(label_node.content_attributes().label_for_dom_node_id(),
            input_node.content_attributes().common_ancestor_dom_node_id());

  // The label node should have retained its underlying text child.
  ASSERT_EQ(label_node.children_nodes_size(), 2);
  EXPECT_EQ(label_node.children_nodes(0)
                    .content_attributes()
                    .text_data()
                    .text_content() +
                label_node.children_nodes(1)
                    .content_attributes()
                    .text_data()
                    .text_content(),
            "My Label");
}

// Tests that <legend>, <caption>, <figcaption>, and <label> emit
// CONTENT_ATTRIBUTE_LABEL, while explicit ARIA form-control roles take
// precedence.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_LabelLegendCaptionFigcaptionAndAriaRoles) {
  auto page_structure = HtmlPage(
      "LabelsAndRoles",
      RawHtml("<fieldset><legend>Legend text</legend></fieldset>"
              "<table><caption>Table caption</caption>"
              "<tr><td>Cell</td></tr></table>"
              "<figure><figcaption>Figure caption</figcaption></figure>"
              "<label role='checkbox'>Check</label>"
              "<label role='region'>Region label</label>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& root = response.value()->annotated_page_content().root_node();
  ASSERT_EQ(root.children_nodes_size(), 5);

  const auto& fieldset_node = root.children_nodes(0);
  ASSERT_EQ(fieldset_node.children_nodes_size(), 1);
  EXPECT_EQ(
      fieldset_node.children_nodes(0).content_attributes().attribute_type(),
      optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  EXPECT_TRUE(fieldset_node.children_nodes(0)
                  .content_attributes()
                  .annotated_roles()
                  .empty());

  const auto& table_node = root.children_nodes(1);
  ASSERT_EQ(table_node.children_nodes_size(), 2);
  EXPECT_EQ(table_node.content_attributes().table_data().table_name(),
            "Table caption");
  EXPECT_EQ(table_node.children_nodes(0).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  EXPECT_TRUE(table_node.children_nodes(0)
                  .content_attributes()
                  .annotated_roles()
                  .empty());

  const auto& figure_node = root.children_nodes(2);
  ASSERT_EQ(figure_node.children_nodes_size(), 1);
  EXPECT_EQ(figure_node.children_nodes(0).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  EXPECT_TRUE(figure_node.children_nodes(0)
                  .content_attributes()
                  .annotated_roles()
                  .empty());

  EXPECT_EQ(root.children_nodes(3).content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_TRUE(
      root.children_nodes(3).content_attributes().annotated_roles().empty());

  const auto& region_label = root.children_nodes(4);
  EXPECT_EQ(region_label.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL);
  EXPECT_THAT(
      region_label.content_attributes().annotated_roles(),
      testing::Contains(optimization_guide::proto::ANNOTATED_ROLE_SECTION));
}

// Tests that ARIA roles and content-visibility are correctly populated in the
// PageContext proto.
TEST_F(PageContextWrapperTest, PopulatePageContext_AnnotatedRoles) {
  auto page_structure = HtmlPage(
      "AnnotatedRoles",
      RawHtml("  <header role=\"banner\">Header</header>"
              "  <nav role=\"navigation\">Nav</nav>"
              "  <div role=\"search\">Search</div>"
              "  <main role=\"main\">Main</main>"
              "  <article role=\"article\">Article</article>"
              "  <section role=\"region\">Section</section>"
              "  <aside role=\"complementary\">Aside</aside>"
              "  <footer role=\"contentinfo\">Footer</footer>"
              "  <div style=\"content-visibility: hidden;\">Hidden</div>"
              "  <div role=\"unknown search\">Fallback</div>"
              "  <footer role=\"banner\">Multi</footer>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 11);

  const std::vector<std::vector<optimization_guide::proto::AnnotatedRole>>
      expected_roles = {
          {optimization_guide::proto::ANNOTATED_ROLE_HEADER},
          {optimization_guide::proto::ANNOTATED_ROLE_NAV},
          {optimization_guide::proto::ANNOTATED_ROLE_SEARCH},
          {optimization_guide::proto::ANNOTATED_ROLE_MAIN},
          {optimization_guide::proto::ANNOTATED_ROLE_ARTICLE},
          {optimization_guide::proto::ANNOTATED_ROLE_SECTION},
          {optimization_guide::proto::ANNOTATED_ROLE_ASIDE},
          {optimization_guide::proto::ANNOTATED_ROLE_FOOTER},
          {optimization_guide::proto::ANNOTATED_ROLE_CONTENT_HIDDEN},
          // Skips "unknown", maps "search"
          {optimization_guide::proto::ANNOTATED_ROLE_SEARCH},
          // Gets FOOTER from tag, and HEADER from aria
          {optimization_guide::proto::ANNOTATED_ROLE_FOOTER,
           optimization_guide::proto::ANNOTATED_ROLE_HEADER},
      };

  for (int i = 0; i < static_cast<int>(expected_roles.size()); ++i) {
    const auto& node = root_node.children_nodes(i);
    ASSERT_EQ(node.content_attributes().annotated_roles_size(),
              static_cast<int>(expected_roles[i].size()));

    for (int j = 0; j < static_cast<int>(expected_roles[i].size()); ++j) {
      EXPECT_EQ(node.content_attributes().annotated_roles(j),
                expected_roles[i][j])
          << "mismatch for child index " << i << " at role index " << j;
    }
  }
}

// Tests that the raw ARIA role is correctly mapped to the AXRole enum in the
// PageContext proto when actionable mode is enabled.
TEST_F(PageContextWrapperTest, PopulatePageContext_AriaRole_ActionableMode) {
  auto page_structure = HtmlPage(
      "AriaRoles",
      RawHtml("  <div role=\"button\">Button</div>"
              "  <div role=\"unknown_role\" tabindex=\"0\">Unknown</div>"
              "  <div tabindex=\"0\">No Role</div>"
              "  <div role=\"heading\" tabindex=\"0\">Heading</div>"
              "  <div role=\"toolbar\" tabindex=\"0\">Toolbar</div>"
              "  <div role=\"listbox\" tabindex=\"0\">ListBox</div>"
              "  <div role=\"generic\" tabindex=\"0\">Generic</div>"
              "  <div role=\"presentation\" tabindex=\"0\">Presentation</div>"
              "  <div role=\"unknown_role toolbar\" "
              "tabindex=\"0\">Fallback</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  ASSERT_EQ(root_node.children_nodes_size(), 9);

  // Button -> AX_ROLE_BUTTON.
  const auto& button_attrs = root_node.children_nodes(0).content_attributes();
  EXPECT_TRUE(button_attrs.has_aria_role());
  EXPECT_EQ(button_attrs.aria_role(),
            optimization_guide::proto::AX_ROLE_BUTTON);

  // Unknown and missing roles leave the field unset. Check presence because
  // the proto getter returns AX_ROLE_NONE for an unset field. Both nodes are
  // preserved due to tabindex.
  EXPECT_FALSE(
      root_node.children_nodes(1).content_attributes().has_aria_role());
  EXPECT_FALSE(
      root_node.children_nodes(2).content_attributes().has_aria_role());

  // Newly mapped semantic, widget, generic, presentational, and fallback roles.
  const std::array<optimization_guide::proto::AXRole, 6> expected_roles = {
      optimization_guide::proto::AX_ROLE_HEADING,
      optimization_guide::proto::AX_ROLE_TOOLBAR,
      optimization_guide::proto::AX_ROLE_LISTBOX,
      optimization_guide::proto::AX_ROLE_GENERICCONTAINER,
      optimization_guide::proto::AX_ROLE_NONE,
      optimization_guide::proto::AX_ROLE_TOOLBAR,
  };
  for (size_t i = 0; i < expected_roles.size(); ++i) {
    SCOPED_TRACE(i);
    const auto& attrs = root_node.children_nodes(i + 3).content_attributes();
    EXPECT_TRUE(attrs.has_aria_role());
    EXPECT_EQ(attrs.aria_role(), expected_roles[i]);
  }
}

// Tests that actionable mode preserves generic containers with explicit
// semantic ARIA roles or explicit ARIA labels (including `aria-labeledby` and
// `ariaLabelledByElements`), skips presentational/generic wrappers, and leaves
// default mode unchanged in the serialized APC proto.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_InterestingAriaContainers) {
  auto page_structure =
      HtmlPage("InterestingAria",
               RawHtml("<span id='ext-label' hidden>Specifications</span>"
                       "<div role='heading'>Heading</div>"
                       "<div role='toolbar'><p>Tools</p></div>"
                       "<div aria-label='Filters'><p>Price</p></div>"
                       "<div aria-labeledby='ext-label'><p>Legacy</p></div>"
                       "<div id='idl-target'><p>IDL</p></div>"
                       "<div role='none'><p>None</p></div>"
                       "<div role='presentation'><p>Presentation</p></div>"
                       "<div role='generic'><p>Generic</p></div>"));
  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());
  web::test::ExecuteJavaScript(
      @"document.getElementById('idl-target').ariaLabelledByElements = "
      @"[document.getElementById('ext-label')];",
      web_state());

  // Actionable mode emits CONTAINER nodes for semantic ARIA roles and explicit
  // ARIA labels, while unwrapping presentational and generic wrappers.
  PageContextWrapperConfig actionable_config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();
  PageContextWrapperCallbackResponse actionable_response =
      RunPageContextWrapperWithConfig(
          web_state(), actionable_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(actionable_response.has_value());
  const auto& actionable_root =
      actionable_response.value()->annotated_page_content().root_node();
  ASSERT_EQ(actionable_root.children_nodes_size(), 8);

  // 0: role="heading"
  const auto& heading_attrs =
      actionable_root.children_nodes(0).content_attributes();
  EXPECT_EQ(heading_attrs.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(heading_attrs.aria_role(),
            optimization_guide::proto::AX_ROLE_HEADING);

  // 1: role="toolbar"
  const auto& toolbar_attrs =
      actionable_root.children_nodes(1).content_attributes();
  EXPECT_EQ(toolbar_attrs.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(toolbar_attrs.aria_role(),
            optimization_guide::proto::AX_ROLE_TOOLBAR);

  // 2: aria-label="Filters"
  const auto& label_attrs =
      actionable_root.children_nodes(2).content_attributes();
  EXPECT_EQ(label_attrs.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(label_attrs.label(), "Filters");

  // 3: aria-labeledby="ext-label"
  const auto& labeledby_attrs =
      actionable_root.children_nodes(3).content_attributes();
  EXPECT_EQ(labeledby_attrs.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(labeledby_attrs.label(), "Specifications");

  // 4: IDL ariaLabelledByElements
  const auto& idl_attrs =
      actionable_root.children_nodes(4).content_attributes();
  EXPECT_EQ(idl_attrs.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  EXPECT_EQ(idl_attrs.label(), "Specifications");

  // 5-7: role="none", role="presentation", role="generic" are skipped, leaving
  // their child <p> elements directly under root.
  for (int i : {5, 6, 7}) {
    SCOPED_TRACE(i);
    EXPECT_EQ(
        actionable_root.children_nodes(i).content_attributes().attribute_type(),
        optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  }

  // Default (non-actionable) mode skips all of these ARIA-only containers.
  PageContextWrapperConfig default_config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();
  PageContextWrapperCallbackResponse default_response =
      RunPageContextWrapperWithConfig(
          web_state(), default_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(default_response.has_value());
  const auto& default_root =
      default_response.value()->annotated_page_content().root_node();
  ASSERT_EQ(default_root.children_nodes_size(), 8);
  for (int i = 0; i < default_root.children_nodes_size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_NE(
        default_root.children_nodes(i).content_attributes().attribute_type(),
        optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  }
}

// Tests extraction of geometry for fragmented elements (e.g. multi-line text).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_Geometry_Fragmentation) {
  // Create HTML with a wrapping inline element to trigger fragmentation.
  // We use a small container (50px) and large font (40px) to force wrapping.
  auto page_structure =
      HtmlPage("Fragmentation Test",
               RawHtml("<div style='width: 50px; font-size: 40px; word-break: "
                       "break-all;'>"
                       "<a href='#'>LINKS THAT WRAP MANY TIMES</a>"
                       "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());

  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& anchor = root.children_nodes(0);
  EXPECT_EQ(anchor.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);

  EXPECT_TRUE(VerifyGeometry(anchor));
  const auto& geometry = anchor.content_attributes().geometry();

  // Check for fragmentation.
  // The text "LINKS THAT WRAP MANY TIMES" in a 50px container with 40px font
  // will wrap across multiple lines, creating multiple fragments.
  EXPECT_GT(geometry.fragment_visible_bounding_boxes_size(), 1);
  for (const auto& rect : geometry.fragment_visible_bounding_boxes()) {
    EXPECT_GT(rect.width(), 0);
    EXPECT_GT(rect.height(), 0);
  }
}

// Tests that the getClientRects heuristic correctly skips calls for single-line
// elements and includes them for multi-line elements.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_Geometry_Fragmentation_LineHeuristic) {
  // Div is 50px to force the width of the inner elements so that we can
  // reliably determine if they are single or multiple lines.
  // Heuristic is multiple line if height >= font_size * 1.5.
  // 1. Single: Height will be ~20px (1 line), font-size=20px.
  //    Heuristic: 20 < (20 * 1.5) -> No fragments.
  // 2. Multi: Height will be at least ~24px (2 lines), font-size=12px.
  //    Heuristic: 24 >= (12 * 1.5) -> Has fragments.
  auto page_structure =
      HtmlPage("Heuristic Test",
               RawHtml("<div role='button' style='width: 50px;'>"
                       "<a href='#' id='single' style='display: inline; "
                       "font-size: 20px; line-height: 1.0;'>tiny</a>"
                       "<br>"
                       "<a href='#' id='multi' style='display: inline; "
                       "font-size: 12px; line-height: 1.0; word-break: "
                       "break-all;'>This is a longer text that wraps</a>"
                       "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());

  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  // Find the nodes by the structure.
  // The structure should be: Root -> Container Div -> [Anchor 'single', BR,
  // Anchor 'multi']
  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& container = root.children_nodes(0);
  ASSERT_GE(container.children_nodes_size(), 3);

  const auto& single_node = container.children_nodes(0);
  const auto& multi_node = container.children_nodes(2);

  // Verify 'single' has no fragments.
  EXPECT_EQ(single_node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            0);

  // Verify 'multi' has fragments.
  EXPECT_GT(multi_node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            1);
}

// Tests extraction of geometry for inline-block, inline-grid and inline-flex
// elements that have no fragment.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_Geometry_Fragmentation_InlineTypes) {
  auto page_structure = HtmlPage(
      "Single Fragment Test",
      RawHtml("<div role='button' style='display: inline-block; width: 50px; "
              "word-break: break-all;' id='ib'>LONG TEXT THAT WRAPS</div>"
              "<div role='button' style='display: inline-grid; width: 50px; "
              "word-break: break-all;' id='ig'>LONG TEXT THAT WRAPS</div>"
              "<div role='button' style='display: inline-flex; width: 50px; "
              "word-break: break-all;' id='if'>LONG TEXT THAT WRAPS</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());

  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 3);

  const auto& ib_node = root.children_nodes(0);
  EXPECT_TRUE(VerifyGeometry(ib_node));
  EXPECT_EQ(ib_node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            0);

  const auto& ig_node = root.children_nodes(1);
  EXPECT_TRUE(VerifyGeometry(ig_node));
  EXPECT_EQ(ig_node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            0);

  const auto& if_node = root.children_nodes(2);
  EXPECT_TRUE(VerifyGeometry(if_node));
  EXPECT_EQ(if_node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            0);
}

// Checks that zero-width or zero-height fragments are filtered out.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_Geometry_Fragmentation_ZeroSizeFilter) {
  auto page_structure =
      HtmlPage("Zero Size Filter Test",
               RawHtml("<span role='button' id='target'>Target Text</span>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Override `getClientRects()` with deterministic values to test
  // `addNodeGeometry` fragmentation filtering logic: only the non zero-width
  // and non-zero-height rects should be accepted. The bounding client rect
  // need to be override so that the line heuristic consider it multi-line.
  CallJavascript(R"(
    (function() {
      const span = document.getElementById('target');
      span.getBoundingClientRect = function() {
        return { x: 10, y: 10, width: 100, height: 100 };
      };
      span.getClientRects = function() {
        return [
          { x: 10, y: 10, width: 100, height: 20 }, // Valid
          { x: 10, y: 30, width: 0, height: 20 },   // Zero width
          { x: 10, y: 50, width: 100, height: 0 },   // Zero height
          { x: 10, y: 70, width: 50, height: 20 }   // Valid
        ];
      };
    })()
  )");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());

  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& node = root.children_nodes(0);

  // The zero-width and zero-height rects are filtered out.
  EXPECT_EQ(node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            2);

  const auto& rect0 =
      node.content_attributes().geometry().fragment_visible_bounding_boxes(0);
  EXPECT_EQ(rect0.width(), 100);
  EXPECT_EQ(rect0.height(), 20);

  const auto& rect1 =
      node.content_attributes().geometry().fragment_visible_bounding_boxes(1);
  EXPECT_EQ(rect1.width(), 50);
  EXPECT_EQ(rect1.height(), 20);
}

// Tests that only fragments that are visible in the clip rect are added.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_Geometry_Fragmentation_ClipFilter) {
  // Create a container with overflow: hidden and target span inside.
  auto page_structure = HtmlPage(
      "Clip Filter Test",
      RawHtml("<div style='width: 100px; height: 50px; overflow: hidden; "
              "position: relative;' id='clipper'>"
              "  <span role='button' style='display: inline;' "
              "id='target'>Target</span>"
              "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Override `getClientRects()` with deterministic values to test
  // `addNodeGeometry` fragmentation filtering logic: with the div's height
  // defined earlier, the third row should be clipped. The bounding client rect
  // need to be override so that the line heuristic consider it multi-line.
  CallJavascript(R"(
    (function() {
      const span = document.getElementById('target');
      span.getBoundingClientRect = function() {
        return { x: 10, y: 10, width: 100, height: 100 };
      };
      span.getClientRects = function() {
        return [
          { x: 10, y: 10, width: 50, height: 20 }, // Visible (within Y 0-50)
          { x: 10, y: 30, width: 50, height: 20 }, // Visible (within Y 0-50)
          { x: 10, y: 60, width: 50, height: 20 }  // Clipped (outside Y 0-50)
        ];
      };
    })()
  )");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());

  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& clipper_node = root.children_nodes(0);
  ASSERT_GE(clipper_node.children_nodes_size(), 1);
  const auto& node = clipper_node.children_nodes(0);

  // We expect exactly 2 fragments (the visible ones). The clipped one should be
  // filtered out.
  EXPECT_EQ(node.content_attributes()
                .geometry()
                .fragment_visible_bounding_boxes_size(),
            2);

  const auto& rect0_clip =
      node.content_attributes().geometry().fragment_visible_bounding_boxes(0);
  EXPECT_EQ(rect0_clip.y(), 10);

  const auto& rect1_clip =
      node.content_attributes().geometry().fragment_visible_bounding_boxes(1);
  EXPECT_EQ(rect1_clip.y(), 30);
}

// Tests extraction of geometry with complex clipping (scrollable containers).
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcV2_Geometry_Clipping) {
  // Layout:
  // Div (100x100, overflow:hidden)
  //   -> Div (Content, 200x200)
  //      -> Visible Element (positioned at 10,10)
  //      -> Clipped Element (positioned at 150,150 - should be clipped
  //         out/invisible)
  //      -> Partially Clipped Element (positioned at 50,60 - text overflows
  //         horizontally past the 100px clipper)
  auto page_structure = HtmlPage(
      "Clipping Test",
      RawHtml(
          "<style>body, p { margin: 0; }</style>"
          "<div style='width: 100px; height: 100px; overflow: hidden; "
          "position: "
          "relative;' id='clipper'>"
          "  <div style='position: absolute; top: 0; left: 0; width: 200px; "
          "height: 200px;'>"
          "     <p id='visible' style='position: absolute; top: 10px; left: "
          "10px; width: 50px; height: 50px;'>Visible</p>"
          "     <p id='clipped' style='position: absolute; top: 150px; left: "
          "150px; width: 50px; height: 50px;'>Clipped</p>"
          "     <p id='partially_clipped' style='position: absolute; top: "
          "60px; left: 50px; white-space: nowrap; font-size: 20px;'>"
          "Long overflowing text</p>"
          "  </div>"
          "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& clipper_div = root.children_nodes(0);
  EXPECT_EQ(clipper_div.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);

  ASSERT_GE(clipper_div.children_nodes_size(), 3);

  const auto& visible_p = clipper_div.children_nodes(0);
  EXPECT_EQ(visible_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_GE(visible_p.children_nodes_size(), 1);
  const auto& visible_text = visible_p.children_nodes(0);
  EXPECT_EQ(visible_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(visible_text.content_attributes().text_data().text_content(),
            "Visible");

  EXPECT_TRUE(VerifyGeometry(visible_p));
  const auto& vis_geo = visible_p.content_attributes().geometry();
  EXPECT_GT(vis_geo.visible_bounding_box().width(), 0);
  EXPECT_GT(vis_geo.visible_bounding_box().height(), 0);

  // Verify geometry for the visible text node inside the overflow: hidden
  // ancestor.
  ASSERT_TRUE(VerifyGeometry(visible_text));
  const auto& vis_text_geo = visible_text.content_attributes().geometry();
  EXPECT_EQ(vis_text_geo.css_position(),
            optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT);
  EXPECT_EQ(vis_text_geo.visible_bounding_box().width(),
            vis_text_geo.outer_bounding_box().width());
  EXPECT_EQ(vis_text_geo.visible_bounding_box().height(),
            vis_text_geo.outer_bounding_box().height());

  const auto& clipped_p = clipper_div.children_nodes(1);
  EXPECT_EQ(clipped_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_GE(clipped_p.children_nodes_size(), 1);
  const auto& clipped_text = clipped_p.children_nodes(0);
  EXPECT_EQ(clipped_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(clipped_text.content_attributes().text_data().text_content(),
            "Clipped");

  // The 'clipped' paragraph is fully outside the parent's clip rect.
  // visible_bounding_box should be empty or zero-sized.
  EXPECT_TRUE(VerifyGeometry(clipped_p, /*expect_visible=*/false));
  const auto& clipped_geo = clipped_p.content_attributes().geometry();

  // Expect visible bounding box to be effectively empty (width/height 0)
  // because intersection is empty.
  EXPECT_EQ(clipped_geo.visible_bounding_box().width(), 0);
  EXPECT_EQ(clipped_geo.visible_bounding_box().height(), 0);

  // Outer bounding box should still reflect dimensions (unclipped).
  // Relational geometry assertions (100% deterministic regardless of
  // screen/rendering engine).
  EXPECT_EQ(clipped_geo.outer_bounding_box().width(), 50);
  EXPECT_EQ(clipped_geo.outer_bounding_box().height(), 50);
  // It is positioned at 150, 150 but relative to its containing block.
  // We can assure it is mathematically rendered past the 100x100 parent
  // boundaries.
  EXPECT_GE(clipped_geo.outer_bounding_box().x(), 100);
  EXPECT_GE(clipped_geo.outer_bounding_box().y(), 100);

  // Verify geometry for the fully clipped text node outside the overflow:
  // hidden ancestor.
  ASSERT_TRUE(VerifyGeometry(clipped_text, /*expect_visible=*/false));
  const auto& clipped_text_geo = clipped_text.content_attributes().geometry();
  EXPECT_EQ(clipped_text_geo.css_position(),
            optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT);
  EXPECT_FALSE(clipped_text_geo.has_visible_bounding_box());
  EXPECT_GE(clipped_text_geo.outer_bounding_box().x(), 100);
  EXPECT_GE(clipped_text_geo.outer_bounding_box().y(), 100);

  // Verify geometry for the partially clipped text node overflowing the 100px
  // overflow: hidden ancestor horizontally from x=50.
  const auto& partially_clipped_p = clipper_div.children_nodes(2);
  EXPECT_EQ(partially_clipped_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_TRUE(VerifyGeometry(partially_clipped_p));
  ASSERT_GE(partially_clipped_p.children_nodes_size(), 1);
  const auto& partially_clipped_text = partially_clipped_p.children_nodes(0);
  EXPECT_EQ(partially_clipped_text.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  EXPECT_EQ(
      partially_clipped_text.content_attributes().text_data().text_content(),
      "Long overflowing text");
  ASSERT_TRUE(VerifyGeometry(partially_clipped_text));
  const auto& partially_clipped_text_geo =
      partially_clipped_text.content_attributes().geometry();
  EXPECT_EQ(partially_clipped_text_geo.css_position(),
            optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT);
  EXPECT_GT(partially_clipped_text_geo.outer_bounding_box().width(), 50);
  EXPECT_EQ(partially_clipped_text_geo.visible_bounding_box().width(), 50);
}

// Tests extraction of geometry for an average case with both visible and outer
// bounding boxes.
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcV2_Geometry_AverageCase) {
  // Layout:
  // Div (200x200, overflow:hidden)
  //   -> Target Element (positioned at -50,-50, size 100x100)
  //      This means the outer bounding box is 100x100,
  //      but the visible bounding box is only the part within the 200x200 div
  //      (i.e. x:0, y:0, w:50, h:50)
  auto page_structure = HtmlPage(
      "Average Geometry Test",
      RawHtml(
          "<style>body, p { margin: 0; }</style>"
          "<div style='width: 200px; height: 200px; overflow: hidden; "
          "position: relative;' id='clipper'>"
          "     <p id='target' style='position: absolute; top: -50px; left: "
          "-50px; width: 100px; height: 100px;'>Target</p>"
          "</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& clipper_div = root.children_nodes(0);
  EXPECT_EQ(clipper_div.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);

  ASSERT_GE(clipper_div.children_nodes_size(), 1);

  const auto& target_p = clipper_div.children_nodes(0);
  EXPECT_EQ(target_p.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH);
  ASSERT_GE(target_p.children_nodes_size(), 1);

  EXPECT_TRUE(VerifyGeometry(target_p));
  const auto& target_geo = target_p.content_attributes().geometry();

  // The outer bounding box is size 100x100, located around -50, -50.
  // We use ASSERT_GE since rendering engines can vary slightly.
  // Left side: -50ish, width: 100ish, height: 100ish
  EXPECT_LE(target_geo.outer_bounding_box().x(), -40);
  EXPECT_LE(target_geo.outer_bounding_box().y(), -40);
  EXPECT_GE(target_geo.outer_bounding_box().width(), 90);
  EXPECT_GE(target_geo.outer_bounding_box().height(), 90);

  // The visible bounding box should be clipped by the parent.
  // It should be around x: 0, y: 0, width: 50, height: 50.
  EXPECT_GE(target_geo.visible_bounding_box().x(), 0);
  EXPECT_LE(target_geo.visible_bounding_box().x(), 10);
  EXPECT_GE(target_geo.visible_bounding_box().y(), 0);
  EXPECT_LE(target_geo.visible_bounding_box().y(), 10);
  EXPECT_GE(target_geo.visible_bounding_box().width(), 40);
  EXPECT_LE(target_geo.visible_bounding_box().width(), 60);
  EXPECT_GE(target_geo.visible_bounding_box().height(), 40);
  EXPECT_LE(target_geo.visible_bounding_box().height(), 60);

  // Relational geometry assertions (100% deterministic regardless of
  // screen/rendering engine).

  // 1. The visible box MUST be strictly smaller than the outer box because it's
  // clipped.
  EXPECT_LT(target_geo.visible_bounding_box().width(),
            target_geo.outer_bounding_box().width());
  EXPECT_LT(target_geo.visible_bounding_box().height(),
            target_geo.outer_bounding_box().height());

  // 2. The visible box MUST be constrained by the parent's boundaries.
  // In this test setup, the parent starts at 0,0 and is 200x200.
  // The child is 100x100 but positioned at -50,-50.
  // So it should be clipped at exactly x=0, y=0.
  EXPECT_EQ(target_geo.visible_bounding_box().x(), 0);
  EXPECT_EQ(target_geo.visible_bounding_box().y(), 0);

  // Since it started at -50 and was 100 wide/high, it should only extend to 50.
  // We use the relational logic: visible_width = outer_width -
  // clipped_left_amount; clipped_left_amount = 0 - outer_x (which is negative).
  int clipped_width = target_geo.outer_bounding_box().width() -
                      (0 - target_geo.outer_bounding_box().x());
  int clipped_height = target_geo.outer_bounding_box().height() -
                       (0 - target_geo.outer_bounding_box().y());

  // Since layout subpixels can vary slightly, we assert that the computed
  // intersection perfectly matches the extracted visible bounding box without
  // relying on hardcoded numbers.
  EXPECT_EQ(target_geo.visible_bounding_box().width(), clipped_width);
  EXPECT_EQ(target_geo.visible_bounding_box().height(), clipped_height);
}

// Tests that the extraction pipeline prunes the entire subtree of rejected
// nodes, leaving no descendants.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PruningNodes) {
  auto page_structure = HtmlPage(
      "Pruning Check", Paragraph("Accept 1"),
      // Rejected branch 1: <script> tag containing string elements.
      // According to TAGS_TO_REJECT, <script> should be skipped completely.
      RawHtml("<script>var x = 'skip_me';</script>"),
      // Rejected branch 2: display: none div wrapped neatly.
      RawHtml("<div><div style='display: none;'><p>Nested in Display "
              "None</p></div></div>"),
      Paragraph("Accept 2"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  // Ensure only the strictly accepted top-level paragraphs survived pruning.
  ASSERT_EQ(root.children_nodes_size(), 2);

  // Validate that structural payload maps accurately.
  EXPECT_EQ(root.children_nodes(0)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Accept 1");
  EXPECT_EQ(root.children_nodes(1)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Accept 2");
}

// Tests that the extraction pipeline prunes SVG metadata and layout tags
// completely.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_PruningSvgMetadataNodes) {
  auto page_structure =
      HtmlPage("SVG Pruning Check", Paragraph("Accept 1"),
               RawHtml("<svg>"
                       "  <metadata>metadata content</metadata>"
                       "  <defs>defs content</defs>"
                       "  <symbol>symbol content</symbol>"
                       "  <mask>mask content</mask>"
                       "  <clipPath>clipPath content</clipPath>"
                       "  <pattern>pattern content</pattern>"
                       "</svg>"),
               Paragraph("Accept 2"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  ASSERT_TRUE(page_context->has_annotated_page_content());

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_EQ(root.children_nodes_size(), 3);
  EXPECT_EQ(root.children_nodes(0)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Accept 1");
  EXPECT_EQ(root.children_nodes(1).children_nodes_size(), 0);
  EXPECT_EQ(root.children_nodes(2)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Accept 2");
}

// Tests that the focused frame on cross origin is correctly identified and its
// token is populated in the PageInteractionInfo.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_FocusedFrame_CrossOrigin) {
  auto page_structure =
      HtmlPage("Main", Paragraph("Main frame text"),
               Iframe(TestOrigin::kCrossA,
                      HtmlPage("Child", RawHtml("<input id='i1' type='text'>")),
                      "iframe_cross"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(10), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 2;
  }));

  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
  GURL iframe_url = page_helper_->GetUrlForId("iframe_cross");
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  web::WebFrame* child_frame = nullptr;
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame->GetUrl() == iframe_url) {
      child_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(main_frame);
  ASSERT_TRUE(child_frame);

  // Focus the input in the iframe and mock hasFocus() to return true.
  [scoped_window_.Get() makeKeyAndVisible];
  base::test::TestFuture<const base::Value*> js_call_future;
  child_frame->ExecuteJavaScript(
      base::SysNSStringToUTF16(@"(function() {"
                               @"  Document.prototype.hasFocus = () => true;"
                               @"  document.getElementById('i1').focus();"
                               @"  window.focus();"
                               @"})();"),
      js_call_future.GetCallback());
  ASSERT_TRUE(js_call_future.Wait());

  base::test::TestFuture<const base::Value*> main_future;
  main_frame->ExecuteJavaScript(
      base::SysNSStringToUTF16(@"(function() {"
                               @"  Document.prototype.hasFocus = () => true;"
                               @"})();"),
      main_future.GetCallback());
  ASSERT_TRUE(main_future.Wait());

  [web_state_->GetView() becomeFirstResponder];

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  const auto& apc = page_context->annotated_page_content();
  EXPECT_TRUE(apc.has_page_interaction_info());
  EXPECT_TRUE(apc.page_interaction_info().has_focused_frame());

  const std::string& focused_frame_token =
      apc.page_interaction_info().focused_frame().serialized_token();

  // Find the iframe node and its token.
  const auto& root = apc.root_node();
  // root has children: [paragraph, iframe]
  ASSERT_GE(root.children_nodes_size(), 2);
  const auto& iframe_node = root.children_nodes(1);
  const std::string& iframe_token = iframe_node.content_attributes()
                                        .iframe_data()
                                        .frame_data()
                                        .document_identifier()
                                        .serialized_token();

  EXPECT_EQ(focused_frame_token, iframe_token);
}

// Tests that the focused frame on the same origin as the main frame is
// correctly identified and its token is populated in the PageInteractionInfo
// when focus is in a same-origin iframe.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_FocusedFrame_SameOrigin) {
  auto page_structure =
      HtmlPage("Main", Paragraph("Main frame text"),
               Iframe(TestOrigin::kMain,
                      HtmlPage("Child", RawHtml("<input id='i1' type='text'>")),
                      "iframe_same"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(10), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 2;
  }));

  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
  GURL iframe_url = page_helper_->GetUrlForId("iframe_same");
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  web::WebFrame* child_frame = nullptr;
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame->GetUrl() == iframe_url) {
      child_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(main_frame);
  ASSERT_TRUE(child_frame);

  // Focus the input in the iframe and mock hasFocus() to return true.
  [scoped_window_.Get() makeKeyAndVisible];
  base::test::TestFuture<const base::Value*> js_call_future;
  child_frame->ExecuteJavaScript(
      base::SysNSStringToUTF16(@"(function() {"
                               @"  Document.prototype.hasFocus = () => true;"
                               @"  document.getElementById('i1').focus();"
                               @"  window.focus();"
                               @"})();"),
      js_call_future.GetCallback());
  ASSERT_TRUE(js_call_future.Wait());

  base::test::TestFuture<const base::Value*> main_future;
  main_frame->ExecuteJavaScript(
      base::SysNSStringToUTF16(@"(function() {"
                               @"  Document.prototype.hasFocus = () => true;"
                               @"})();"),
      main_future.GetCallback());
  ASSERT_TRUE(main_future.Wait());

  [web_state_->GetView() becomeFirstResponder];

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  const auto& apc = page_context->annotated_page_content();
  EXPECT_TRUE(apc.has_page_interaction_info());
  EXPECT_TRUE(apc.page_interaction_info().has_focused_frame());

  const std::string& focused_frame_token =
      apc.page_interaction_info().focused_frame().serialized_token();

  // Find the iframe node and its token.
  const auto& root = apc.root_node();
  // root has children: [paragraph, iframe]
  ASSERT_GE(root.children_nodes_size(), 2);
  const auto& iframe_node = root.children_nodes(1);
  const std::string& iframe_token = iframe_node.content_attributes()
                                        .iframe_data()
                                        .frame_data()
                                        .document_identifier()
                                        .serialized_token();

  EXPECT_EQ(focused_frame_token, iframe_token);
}

// Tests that the main frame is correctly identified as the focused frame.
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcV2_FocusedFrame_Main) {
  auto page_structure =
      HtmlPage("Main", RawHtml("<input id='i1' type='text'>"),
               Iframe(TestOrigin::kCrossA,
                      HtmlPage("Child", Paragraph("Child text")), "iframe_1"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(10), ^{
    return web_state()
               ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
               ->GetAllWebFrames()
               .size() == 2;
  }));

  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);

  // Focus the input in the main frame and mock hasFocus() to return true.
  [scoped_window_.Get() makeKeyAndVisible];
  base::test::TestFuture<const base::Value*> main_future;
  main_frame->ExecuteJavaScript(
      base::SysNSStringToUTF16(@"(function() {"
                               @"  Document.prototype.hasFocus = () => true;"
                               @"  document.getElementById('i1').focus();"
                               @"  window.focus();"
                               @"})();"),
      main_future.GetCallback());
  ASSERT_TRUE(main_future.Wait());

  [web_state_->GetView() becomeFirstResponder];

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  const auto& apc = page_context->annotated_page_content();
  EXPECT_TRUE(apc.has_page_interaction_info());
  EXPECT_TRUE(apc.page_interaction_info().has_focused_frame());

  const std::string& focused_frame_token =
      apc.page_interaction_info().focused_frame().serialized_token();

  // The focused frame token should match the main frame token.
  const auto& main_frame_data = apc.main_frame_data();
  EXPECT_EQ(focused_frame_token,
            main_frame_data.document_identifier().serialized_token());
}

// Tests extraction of document scoped z-order for actionable elements.
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcV2_ZOrder) {
  // Layout and Expected Z-Order (Painting Order):
  //
  // +-----------------------------------+ (0. Background)     Y-axis
  // |                                   |                       | 0px
  // |  [=========] (1. Button 1)        |                       | 10px
  // |                                   |                       |
  // |                                   |                       |
  // | +-----------------------+ - - - - |                       | 90px
  // | |///////////////////////|         |                       |
  // | |//[=========]//////////|         |                       | 100px
  // | |//(2. Button 2)////////|         |                       |
  // | |///////////////////////|         |                       |
  // | +-----------------------+         |                       | 190px
  // | (3. Red Overlay - z-index: 999)   |                       |
  // |                                   |                       v
  // +-----------------------------------+
  //
  // Legend:
  // - "/": Area covered by the "opaque" overlay where the elements
  //        underneath are not reachable.
  //
  // Expectations:
  // - Background and Overlay are generic containers/divs and are thus not
  //   considered "actionable". They will not receive a Z-order in the output.
  // - Button 1 and Button 2 are actionable elements.
  // - In Z-order mode, because both buttons possess valid
  //   geometry and interaction info, they will both be processed and sorted
  //   relative to each other based on their visual stacking. Button 1 receives
  //   Z-order 1, and Button 2 receives Z-order 2.
  auto page_structure = HtmlPage(
      "Z-Order Test",
      RawHtml(
          "<style>body { margin: 0; padding: 0; }</style>"
          "<div style='width: 100vw; height: 100vh; position: absolute; top: "
          "0; left: 0; background: white;'></div>"
          "<input type='button' id='btn1' value='Click Me' style='position: "
          "absolute; top: 10px; left: 10px; width: 100px; height: 50px;'/>"
          "<input type='button' id='btn2' value='Hidden' style='position: "
          "absolute; top: 100px; left: 10px; width: 100px; height: 50px;'/>"
          "<div id='overlay' style='position: absolute; top: 90px; left: 0; "
          "width: 200px; height: 100px; background: red; z-index: "
          "999;'>Overlay</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 3);
  const auto& btn1 = root.children_nodes(0);
  const auto& btn2 = root.children_nodes(1);

  EXPECT_EQ(btn1.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(btn1.content_attributes().form_control_data().field_value(),
            "Click Me");

  EXPECT_EQ(btn2.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(btn2.content_attributes().form_control_data().field_value(),
            "Hidden");

  // Button 1 is visible and actionable.
  EXPECT_TRUE(btn1.content_attributes()
                  .interaction_info()
                  .has_document_scoped_z_order());
  EXPECT_EQ(
      btn1.content_attributes().interaction_info().document_scoped_z_order(),
      1);

  // Button 2 is obscured by the overlay, but in accurate Z-order mode it
  // receives a Z-order based on its visual stacking relative to other
  // actionable nodes.
  EXPECT_TRUE(btn2.content_attributes()
                  .interaction_info()
                  .has_document_scoped_z_order());
  EXPECT_EQ(
      btn2.content_attributes().interaction_info().document_scoped_z_order(),
      2);

  // The overlay is non-actionable. It should not receive a Z-order.
  const auto& overlay = root.children_nodes(2);
  EXPECT_FALSE(overlay.content_attributes()
                   .interaction_info()
                   .has_document_scoped_z_order());
}

// Tests that common attributes (ARIA label, role, and interaction info) are
// correctly extracted for the root node (body element).
TEST_F(PageContextWrapperTest, PopulatePageContext_RootNodeAttributes) {
  web::test::LoadHtml(@"<html><body aria-label=\"RootLabel\" role=\"button\" "
                      @"onclick=\"void(0)\"></body></html>",
                      web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& root = page_context->annotated_page_content().root_node();

  EXPECT_EQ(root.content_attributes().label(), "RootLabel");
  EXPECT_TRUE(root.content_attributes().has_interaction_info());
  EXPECT_THAT(
      root.content_attributes().interaction_info().clickability_reasons(),
      testing::Contains(
          optimization_guide::proto::CLICKABILITY_REASON_CLICK_HANDLER));
  EXPECT_EQ(root.content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_BUTTON);
}

// Tests extraction of geometry for sensitive payment fields when the
// configuration is enabled, even if actionable mode is off.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SensitivePaymentRedactionGeometry) {
  auto page_structure =
      HtmlPage("Sensitive Payment Geometry Test",
               RawHtml("<form>"
                       "  <input type='checkbox' id='normal_checkbox'>"
                       "  <input type='password' id='password_field'>"
                       "</form>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          // Intentionally disable actionable mode to test the override.
          .SetUseRichExtractionWithActionable(false)
          .SetIncludeSensitivePaymentsForRedaction(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& form = root.children_nodes(0);
  EXPECT_EQ(form.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_FORM);
  ASSERT_EQ(form.children_nodes_size(), 3);

  const auto& checkbox_input = form.children_nodes(0);
  const auto& password_input = form.children_nodes(2);

  // Normal checkbox input should NOT have geometry since actionable mode is off
  // and it's not considered sensitive payment data.
  EXPECT_FALSE(
      checkbox_input.content_attributes().geometry().has_outer_bounding_box());
  EXPECT_FALSE(checkbox_input.content_attributes()
                   .geometry()
                   .has_visible_bounding_box());

  // Password input SHOULD have geometry because it is considered sensitive
  // and the config is enabled.
  EXPECT_TRUE(
      password_input.content_attributes().geometry().has_outer_bounding_box());
  EXPECT_TRUE(password_input.content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
  // Basic validation that the geometry was indeed extracted and is non-zero.
  EXPECT_GT(password_input.content_attributes()
                .geometry()
                .outer_bounding_box()
                .width(),
            0);
  EXPECT_GT(password_input.content_attributes()
                .geometry()
                .outer_bounding_box()
                .height(),
            0);
}

// Tests that geometry is NOT extracted for sensitive payment fields when the
// configuration is disabled and actionable mode is off.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SensitivePaymentRedactionGeometry_Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{kPageContextScreenshotSensitivePaymentRedaction,
                             kPageContextScreenshotPasswordRedaction});

  auto page_structure =
      HtmlPage("Sensitive Payment Geometry Disabled Test",
               RawHtml("<form>"
                       "  <input type='text' id='normal_text'>"
                       "  <input type='password' id='password_field'>"
                       "</form>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(false)
          // Explicitly disable the feature.
          .SetIncludeSensitivePaymentsForRedaction(false)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& form = root.children_nodes(0);
  ASSERT_EQ(form.children_nodes_size(), 3);

  const auto& checkbox_input = form.children_nodes(0);
  const auto& password_input = form.children_nodes(2);

  // Neither should have geometry.
  EXPECT_FALSE(
      checkbox_input.content_attributes().geometry().has_outer_bounding_box());
  EXPECT_FALSE(
      password_input.content_attributes().geometry().has_outer_bounding_box());
}

// Test that the global kPageContextScreenshotSensitivePaymentRedaction feature
// flag overrides any local config setting for redaction geometry extraction.
// Configures a test page with a checkbox and a credit card number field with
// actionable mode off and include_sensitive_payments_for_redaction false,
// and verifies that enabling the feature flag forces geometry extraction.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SensitivePaymentRedactionGeometry_FeatureFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kPageContextScreenshotSensitivePaymentRedaction);

  auto page_structure =
      HtmlPage("Sensitive Payment Geometry Test",
               RawHtml("<form>"
                       "  <input type='checkbox' id='normal_checkbox'>"
                       "  <input type='number' id='credit_card_field'>"
                       "</form>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(false)
          .SetIncludeSensitivePaymentsForRedaction(false)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& form = root.children_nodes(0);
  ASSERT_EQ(form.children_nodes_size(), 3);

  const auto& payment_input = form.children_nodes(2);
  EXPECT_TRUE(
      payment_input.content_attributes().geometry().has_outer_bounding_box());
  EXPECT_TRUE(
      payment_input.content_attributes().geometry().has_visible_bounding_box());
}

// Test that the global kPageContextAutofillOtpRedactions feature flag enables
// redaction geometry extraction for OTP-eligible fields even when actionable
// mode is off. Configures a test page with a checkbox and a text input with
// actionable mode off, and verifies that enabling the feature flag forces
// geometry extraction for the text field while omitting geometry for the
// checkbox.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_OtpRedactionGeometry_FeatureFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kPageContextAutofillOtpRedactions);

  auto page_structure =
      HtmlPage("OTP Geometry Test",
               RawHtml("<form>"
                       "  <input type='checkbox' id='normal_checkbox'>"
                       "  <input type='text' id='otp_field'>"
                       "</form>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(false)
          .SetIncludeSensitivePaymentsForRedaction(false)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& form = root.children_nodes(0);
  ASSERT_EQ(form.children_nodes_size(), 3);

  // Non-sensitive form controls like checkboxes do not have bounding box
  // geometry extracted in non-actionable mode, while OTP-eligible fields do
  // when OTP redaction is enabled.
  const auto& checkbox_input = form.children_nodes(0);
  EXPECT_FALSE(
      checkbox_input.content_attributes().geometry().has_outer_bounding_box());

  const auto& otp_input = form.children_nodes(2);
  EXPECT_TRUE(
      otp_input.content_attributes().geometry().has_outer_bounding_box());
  EXPECT_TRUE(
      otp_input.content_attributes().geometry().has_visible_bounding_box());
}

// Test that the global kPageContextScreenshotPasswordRedaction feature flag
// enables redaction geometry extraction for password fields (standard, CSS
// masked, and JS masked) even when actionable mode is off. Configures a test
// page with a checkbox and password inputs with actionable mode off, and
// verifies that enabling the feature flag forces geometry extraction for the
// password fields while omitting geometry for the checkbox.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_PasswordRedactionGeometry_FeatureFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kPageContextScreenshotPasswordRedaction);

  auto page_structure =
      HtmlPage("Password Geometry Test",
               RawHtml("<form>"
                       "  <input type='checkbox' id='normal_checkbox'>"
                       "  <input type='password' id='password_field'>"
                       "  <input type='text' style='-webkit-text-security: "
                       "disc' id='css_password'>"
                       "  <input type='text' value='••••••••' id='js_password'>"
                       "</form>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(false)
          .SetIncludeSensitivePaymentsForRedaction(false)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& form = root.children_nodes(0);
  ASSERT_EQ(form.children_nodes_size(), 7);

  // 1. Non-password checkbox has no geometry.
  const auto& checkbox_input = form.children_nodes(0);
  EXPECT_FALSE(
      checkbox_input.content_attributes().geometry().has_outer_bounding_box());

  // 2. Standard password input has geometry.
  const auto& password_input = form.children_nodes(2);
  EXPECT_TRUE(
      password_input.content_attributes().geometry().has_outer_bounding_box());
  EXPECT_TRUE(password_input.content_attributes()
                  .geometry()
                  .has_visible_bounding_box());

  // 3. CSS custom password input has geometry.
  const auto& css_password_input = form.children_nodes(4);
  EXPECT_TRUE(css_password_input.content_attributes()
                  .geometry()
                  .has_outer_bounding_box());
  EXPECT_TRUE(css_password_input.content_attributes()
                  .geometry()
                  .has_visible_bounding_box());

  // 4. JS custom password input has geometry.
  const auto& js_password_input = form.children_nodes(6);
  EXPECT_TRUE(js_password_input.content_attributes()
                  .geometry()
                  .has_outer_bounding_box());
  EXPECT_TRUE(js_password_input.content_attributes()
                  .geometry()
                  .has_visible_bounding_box());
}

// Test that when kPageContextScreenshotPasswordRedaction is disabled and
// actionable mode is off, geometry is omitted for all password fields
// (standard, CSS masked, and JS masked).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_PasswordRedactionGeometry_DisabledFeatureFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kPageContextScreenshotPasswordRedaction);

  auto page_structure =
      HtmlPage("Password Geometry Disabled Test",
               RawHtml("<form>"
                       "  <input type='checkbox' id='normal_checkbox'>"
                       "  <input type='password' id='password_field'>"
                       "  <input type='text' style='-webkit-text-security: "
                       "disc' id='css_password'>"
                       "  <input type='text' value='••••••••' id='js_password'>"
                       "</form>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(false)
          .SetIncludeSensitivePaymentsForRedaction(false)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());
  ASSERT_TRUE(page_context);

  const auto& actual_apc = page_context->annotated_page_content();
  const auto& root = actual_apc.root_node();

  ASSERT_GE(root.children_nodes_size(), 1);
  const auto& form = root.children_nodes(0);
  ASSERT_EQ(form.children_nodes_size(), 7);

  // All fields (at even indices, separated by " " text nodes) must have
  // geometry omitted when both actionable mode and password screenshot
  // redaction are off.
  for (int i = 0; i < 7; i += 2) {
    EXPECT_FALSE(form.children_nodes(i)
                     .content_attributes()
                     .geometry()
                     .has_outer_bounding_box());
  }
}

// Tests that the version and mode fields are correctly populated in the
// AnnotatedPageContent proto based on the configured extraction mode.
TEST_F(PageContextWrapperTest, PopulatePageContext_ApcVersionAndMode) {
  auto page_structure = HtmlPage("Title", RawHtml("<div><p>Text</p></div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto verify_version_and_mode =
      [&](bool use_rich, bool use_actionable,
          optimization_guide::proto::AnnotatedPageContentVersion
              expected_version,
          optimization_guide::proto::AnnotatedPageContentMode expected_mode) {
        PageContextWrapperConfig config =
            PageContextWrapperConfigBuilder()
                .SetUseRichExtraction(use_rich)
                .SetUseRichExtractionWithActionable(use_actionable)
                .Build();

        PageContextWrapperCallbackResponse response =
            RunPageContextWrapperWithConfig(
                web_state(), config, ^(PageContextWrapper* wrapper) {
                  wrapper.shouldGetAnnotatedPageContent = YES;
                });

        ASSERT_TRUE(response.has_value());
        const auto& page_context = *response.value();
        const auto& actual_apc = page_context.annotated_page_content();

        EXPECT_EQ(actual_apc.version(), expected_version)
            << "Failed for use_rich: " << use_rich
            << ", use_actionable: " << use_actionable;
        EXPECT_EQ(actual_apc.mode(), expected_mode)
            << "Failed for use_rich: " << use_rich
            << ", use_actionable: " << use_actionable;
      };

  // Rich Extraction and Actionable Mode Enabled
  verify_version_and_mode(
      /*use_rich=*/true, /*use_actionable=*/true,
      optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0,
      optimization_guide::proto::
          ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);

  // Rich Extraction Enabled, Actionable Mode Disabled
  verify_version_and_mode(
      /*use_rich=*/true, /*use_actionable=*/false,
      optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0,
      optimization_guide::proto::ANNOTATED_PAGE_CONTENT_MODE_DEFAULT);

  // Rich Extraction Disabled
  verify_version_and_mode(
      /*use_rich=*/false, /*use_actionable=*/false,
      optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0,
      optimization_guide::proto::ANNOTATED_PAGE_CONTENT_MODE_DEFAULT);
}

// Tests that when `include_same_site_only` is enabled.
// 1. Same-site cross-origin subdomain iframes are extracted and grafted.
// 2. Cross-site iframes are not extracted.
// 3. Unresolved cross-site iframe placeholders are redacted in APCv2.
TEST_F(PageContextWrapperTest, ExtractPageContext_SameSiteOnly) {
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Subdomain", Paragraph("Subdomain iframe text")),
             "subdomain_frame"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("CrossSite", Paragraph("Cross-site iframe text")),
             "cross_site_frame"));

  std::string main_html = page_helper_->Build(page_structure);

  // Get the registered URLs for the subframes.
  GURL subdomain_url = page_helper_->GetUrlForId("subdomain_frame");
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site_frame");

  // Subdomain remains on 127.0.0.1 (same-site), while the cross-site iframe
  // is resolved to "localhost" (cross-site).
  GURL resolved_subdomain_url = subdomain_url;
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());

  // Replace the cross-site iframe URL in the main HTML.
  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  // Load the main page using the standard 127.0.0.1 test server URL.
  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(true);

  config_builder.SetUseRichExtraction(true);

  PageContextWrapperConfig config = config_builder.Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);
  EXPECT_EQ(page_context->url(), main_url.spec());

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // Root node should have:
  // 1. Text node for main frame
  // 2. Subdomain iframe node
  // 3. Redacted iframe node for cross-site
  ASSERT_EQ(root_node.children_nodes_size(), 3);

  const optimization_guide::proto::ContentNode* subdomain_node =
      &root_node.children_nodes(1);
  const optimization_guide::proto::ContentNode* cross_site_node =
      &root_node.children_nodes(2);

  // Verify Subdomain (same-site) iframe.
  // - It should have iframe_data with frame_data containing its URL.
  // - It should NOT have redacted_frame_metadata.
  // - It should have a child root node containing its extracted text.
  EXPECT_EQ(subdomain_node->content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_TRUE(
      subdomain_node->content_attributes().iframe_data().has_frame_data());
  EXPECT_EQ(
      subdomain_node->content_attributes().iframe_data().frame_data().url(),
      resolved_subdomain_url.spec());
  EXPECT_FALSE(subdomain_node->content_attributes()
                   .iframe_data()
                   .has_redacted_frame_metadata());

  // Verify nested text content at the correct nesting level (no loss in dom
  // structure).
  ASSERT_EQ(subdomain_node->children_nodes_size(),
            1);  // root PAGE node of subframe
  const auto& subframe_page = subdomain_node->children_nodes(0);
  ASSERT_EQ(subframe_page.children_nodes_size(), 1);  // PARAGRAPH node
  const auto& subframe_paragraph = subframe_page.children_nodes(0);
  ASSERT_EQ(subframe_paragraph.children_nodes_size(), 1);  // TEXT node
  EXPECT_EQ(subframe_paragraph.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Subdomain iframe text");

  // Verify Cross-site iframe.
  // - It should NOT have frame_data (it's cleared by redaction).
  // - It should have redacted_frame_metadata with reason REASON_CROSS_SITE.
  // - It should NOT have any children nodes.
  EXPECT_EQ(cross_site_node->content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_FALSE(
      cross_site_node->content_attributes().iframe_data().has_frame_data());
  EXPECT_TRUE(cross_site_node->content_attributes()
                  .iframe_data()
                  .has_redacted_frame_metadata());
  EXPECT_EQ(cross_site_node->content_attributes()
                .iframe_data()
                .redacted_frame_metadata()
                .reason(),
            optimization_guide::proto::
                IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);
  EXPECT_EQ(cross_site_node->children_nodes_size(), 0);
}

// Tests that when a same-site iframe is initially extracted/registered and then
// navigated cross-site via `contentWindow.location`, a subsequent extraction
// with `include_same_site_only` enabled redacts the navigated iframe, scrubs
// its unverified `screenshot_info` URL and `security_origin`, and keeps an
// un-navigated same-site sibling grafted.
TEST_F(PageContextWrapperTest,
       ExtractPageContext_SameSiteIframeNavigatedCrossSiteViaLocationRedacted) {
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Subdomain", Paragraph("Initial same-site text")),
             "navigated_frame"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("SiblingSubdomain", Paragraph("Staying same-site text")),
             "staying_frame"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("CrossSite", Paragraph("Cross-site target text")),
             "cross_site_target"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL subdomain_url = page_helper_->GetUrlForId("navigated_frame");
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site_target");
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());
  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(true);
  config_builder.SetUseRichExtraction(true);
  PageContextWrapperConfig config = config_builder.Build();

  ASSERT_NO_FATAL_FAILURE(LoadPageAndWaitForIframeRegistration(
      main_html, /*iframe_count=*/3, config));

  PageContextWrapperCallbackResponse initial_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(initial_response.has_value());
  const auto& initial_root =
      initial_response.value()->annotated_page_content().root_node();
  ASSERT_EQ(initial_root.children_nodes_size(), 4);
  const auto& initial_iframe_node = initial_root.children_nodes(1);
  EXPECT_TRUE(
      initial_iframe_node.content_attributes().iframe_data().has_frame_data());
  EXPECT_EQ(
      initial_iframe_node.content_attributes().iframe_data().frame_data().url(),
      subdomain_url.spec());
  ASSERT_EQ(initial_iframe_node.children_nodes_size(), 1);

  std::optional<autofill::RemoteFrameToken> navigated_remote_token =
      DeserializeFrameIdAsRemoteFrameToken(
          initial_iframe_node.content_attributes()
              .iframe_data()
              .frame_data()
              .document_identifier()
              .serialized_token());
  ASSERT_TRUE(navigated_remote_token.has_value());
  autofill::ChildFrameRegistrar* registrar =
      autofill::ChildFrameRegistrar::FromWebState(web_state());
  ASSERT_TRUE(registrar);
  EXPECT_TRUE(registrar->LookupChildFrame(*navigated_remote_token).has_value());

  ASSERT_NO_FATAL_FAILURE(NavigateFirstIframeAndWaitForEviction(
      resolved_cross_site_url, *navigated_remote_token));

  PageContextWrapperCallbackResponse second_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
            wrapper.shouldGetSnapshot = YES;
          });
  ASSERT_TRUE(second_response.has_value())
      << "error=" << static_cast<int>(second_response.error());
  const auto& second_context = *second_response.value();
  EXPECT_TRUE(second_context.has_tab_screenshot());

  const auto& annotated_page_content = second_context.annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 4);

  // 1. Navigated iframe must fail closed to `REASON_CROSS_SITE` with no grafted
  // children despite its stale same-site DOM `src` attribute.
  const auto& navigated_node = root_node.children_nodes(1);
  EXPECT_EQ(navigated_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_FALSE(
      navigated_node.content_attributes().iframe_data().has_frame_data());
  EXPECT_EQ(navigated_node.content_attributes()
                .iframe_data()
                .redacted_frame_metadata()
                .reason(),
            optimization_guide::proto::
                IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);
  EXPECT_EQ(navigated_node.children_nodes_size(), 0);

  // 2. Un-navigated same-site sibling must remain grafted and unredacted.
  const auto& staying_node = root_node.children_nodes(2);
  EXPECT_TRUE(staying_node.content_attributes().iframe_data().has_frame_data());
  EXPECT_FALSE(staying_node.content_attributes()
                   .iframe_data()
                   .has_redacted_frame_metadata());
  ASSERT_EQ(staying_node.children_nodes_size(), 1);
  ASSERT_EQ(staying_node.children_nodes(0).children_nodes_size(), 1);
  ASSERT_EQ(
      staying_node.children_nodes(0).children_nodes(0).children_nodes_size(),
      1);
  EXPECT_EQ(staying_node.children_nodes(0)
                .children_nodes(0)
                .children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Staying same-site text");

  // 3. `screenshot_info` must list every visible iframe, scrubbing `url` and
  // `security_origin` on the unmapped navigated iframe while carrying committed
  // metadata on the grafted same-site sibling and the mapped cross-site iframe.
  const auto& screenshot_info =
      annotated_page_content.gemini_in_chrome_page_metadata().screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 3);

  const auto& navigated_info = screenshot_info.iframe_info(0);
  EXPECT_GT(navigated_info.bounding_box().width(), 0);
  EXPECT_GT(navigated_info.bounding_box().height(), 0);
  EXPECT_TRUE(navigated_info.bounding_box().is_screenshot_relative());
  EXPECT_FALSE(navigated_info.has_url());
  EXPECT_FALSE(navigated_info.has_security_origin());

  GURL staying_url = page_helper_->GetUrlForId("staying_frame");
  const auto& staying_info = screenshot_info.iframe_info(1);
  EXPECT_GT(staying_info.bounding_box().width(), 0);
  EXPECT_GT(staying_info.bounding_box().height(), 0);
  EXPECT_TRUE(staying_info.bounding_box().is_screenshot_relative());
  EXPECT_EQ(staying_info.url(), staying_url.spec());
  EXPECT_EQ(staying_info.security_origin().value(),
            url::Origin::Create(staying_url).Serialize());

  const auto& mapped_cross_site_info = screenshot_info.iframe_info(2);
  EXPECT_EQ(mapped_cross_site_info.url(), resolved_cross_site_url.spec());
  EXPECT_FALSE(mapped_cross_site_info.security_origin().opaque());
  EXPECT_EQ(mapped_cross_site_info.security_origin().value(),
            url::Origin::Create(resolved_cross_site_url).Serialize());
}

// Tests that when a same-site iframe is initially extracted/registered and then
// navigated cross-site via `contentWindow.location`, a subsequent extraction
// with `include_same_site_only` disabled leaves the unresolved navigated
// iframe unredacted but without the `url` and `security_origin` of its stale
// DOM `src` attribute.
TEST_F(PageContextWrapperTest,
       ExtractPageContext_SameSiteOnlyDisabled_NavigatedIframeScrubsDomOrigin) {
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Subdomain", Paragraph("Initial same-site text")),
             "navigated_frame"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("CrossSite", Paragraph("Cross-site target text")),
             "cross_site_target"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL subdomain_url = page_helper_->GetUrlForId("navigated_frame");
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site_target");
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());
  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(false);
  config_builder.SetUseRichExtraction(true);
  PageContextWrapperConfig config = config_builder.Build();

  ASSERT_NO_FATAL_FAILURE(LoadPageAndWaitForIframeRegistration(
      main_html, /*iframe_count=*/2, config));

  PageContextWrapperCallbackResponse initial_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(initial_response.has_value());
  const auto& initial_root =
      initial_response.value()->annotated_page_content().root_node();
  ASSERT_EQ(initial_root.children_nodes_size(), 3);
  const auto& initial_iframe_node = initial_root.children_nodes(1);
  ASSERT_TRUE(
      initial_iframe_node.content_attributes().iframe_data().has_frame_data());
  ASSERT_EQ(
      initial_iframe_node.content_attributes().iframe_data().frame_data().url(),
      subdomain_url.spec());
  ASSERT_EQ(initial_iframe_node.children_nodes_size(), 1);

  std::optional<autofill::RemoteFrameToken> navigated_remote_token =
      DeserializeFrameIdAsRemoteFrameToken(
          initial_iframe_node.content_attributes()
              .iframe_data()
              .frame_data()
              .document_identifier()
              .serialized_token());
  ASSERT_TRUE(navigated_remote_token.has_value());
  autofill::ChildFrameRegistrar* registrar =
      autofill::ChildFrameRegistrar::FromWebState(web_state());
  ASSERT_TRUE(registrar);
  ASSERT_TRUE(registrar->LookupChildFrame(*navigated_remote_token).has_value());

  ASSERT_NO_FATAL_FAILURE(NavigateFirstIframeAndWaitForEviction(
      resolved_cross_site_url, *navigated_remote_token));

  PageContextWrapperCallbackResponse second_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(second_response.has_value())
      << "error=" << static_cast<int>(second_response.error());
  const auto& root_node =
      second_response.value()->annotated_page_content().root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 3);

  // The unresolved navigated iframe stays unredacted with same-site gating
  // off, but must not report its stale same-site DOM `src` as its `url` or
  // `security_origin`.
  const auto& navigated_node = root_node.children_nodes(1);
  EXPECT_EQ(navigated_node.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  const auto& navigated_iframe_data =
      navigated_node.content_attributes().iframe_data();
  ASSERT_TRUE(navigated_iframe_data.has_frame_data());
  EXPECT_FALSE(navigated_iframe_data.frame_data().has_url());
  EXPECT_FALSE(navigated_iframe_data.frame_data().has_security_origin());
  EXPECT_FALSE(navigated_iframe_data.has_redacted_frame_metadata());
  EXPECT_EQ(navigated_node.children_nodes_size(), 0);

  // The mapped cross-site iframe stays grafted with its committed metadata.
  const auto& cross_site_iframe_data =
      root_node.children_nodes(2).content_attributes().iframe_data();
  ASSERT_TRUE(cross_site_iframe_data.has_frame_data());
  EXPECT_EQ(cross_site_iframe_data.frame_data().url(),
            resolved_cross_site_url.spec());
  EXPECT_EQ(cross_site_iframe_data.frame_data().security_origin().value(),
            url::Origin::Create(resolved_cross_site_url).Serialize());
}

// Tests that when `include_same_site_only` is disabled.
// 1. Same-site cross-origin subdomain iframes are extracted and grafted.
// 2. Cross-site iframes are ALSO extracted and grafted (not skipped/redacted).
// 3. `screenshot_info` of the tab screenshot lists both iframes with their
//    committed metadata.
TEST_F(PageContextWrapperTest, ExtractPageContext_SameSiteOnlyDisabled) {
  // Password redaction makes the extractor emit iframe geometry in
  // non-actionable mode.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageContextScreenshotIframeInfoForAllFrames,
                            kPageContextScreenshotPasswordRedaction},
      /*disabled_features=*/{});

  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossA,
             HtmlPage("Subdomain", Paragraph("Subdomain iframe text")),
             "subdomain_frame"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("CrossSite", Paragraph("Cross-site iframe text")),
             "cross_site_frame"));

  std::string main_html = page_helper_->Build(page_structure);

  GURL subdomain_url = page_helper_->GetUrlForId("subdomain_frame");
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site_frame");

  GURL resolved_subdomain_url = subdomain_url;
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());

  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  GURL main_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html), main_url,
                      web_state());

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(false);

  config_builder.SetUseRichExtraction(true);

  PageContextWrapperConfig config = config_builder.Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_TRUE(response.has_value());
  std::unique_ptr<optimization_guide::proto::PageContext> page_context =
      std::move(response.value());

  ASSERT_TRUE(page_context);

  const auto& annotated_page_content = page_context->annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();

  // Both subframes should be successfully extracted/grafted.
  ASSERT_EQ(root_node.children_nodes_size(), 3);

  const optimization_guide::proto::ContentNode* subdomain_node =
      &root_node.children_nodes(1);
  const optimization_guide::proto::ContentNode* cross_site_node =
      &root_node.children_nodes(2);

  // Verify Subdomain is grafted.
  EXPECT_TRUE(
      subdomain_node->content_attributes().iframe_data().has_frame_data());
  EXPECT_FALSE(subdomain_node->content_attributes()
                   .iframe_data()
                   .has_redacted_frame_metadata());

  // Verify Cross-site is ALSO grafted.
  EXPECT_TRUE(
      cross_site_node->content_attributes().iframe_data().has_frame_data());
  EXPECT_FALSE(cross_site_node->content_attributes()
                   .iframe_data()
                   .has_redacted_frame_metadata());
  EXPECT_EQ(
      cross_site_node->content_attributes().iframe_data().frame_data().url(),
      resolved_cross_site_url.spec());

  // Verify cross-site nested text is extracted.
  ASSERT_EQ(cross_site_node->children_nodes_size(), 1);
  const auto& cross_site_page = cross_site_node->children_nodes(0);
  ASSERT_EQ(cross_site_page.children_nodes_size(), 1);
  const auto& cross_site_paragraph = cross_site_page.children_nodes(0);
  ASSERT_EQ(cross_site_paragraph.children_nodes_size(), 1);
  EXPECT_EQ(cross_site_paragraph.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Cross-site iframe text");

  const auto& screenshot_info =
      annotated_page_content.gemini_in_chrome_page_metadata().screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 2);
  const auto& subdomain_info = screenshot_info.iframe_info(0);
  EXPECT_EQ(subdomain_info.url(), resolved_subdomain_url.spec());
  EXPECT_EQ(subdomain_info.security_origin().value(),
            url::Origin::Create(resolved_subdomain_url).Serialize());
  const auto& cross_site_info = screenshot_info.iframe_info(1);
  EXPECT_EQ(cross_site_info.url(), resolved_cross_site_url.spec());
  EXPECT_EQ(cross_site_info.security_origin().value(),
            url::Origin::Create(resolved_cross_site_url).Serialize());
  for (const auto& info : screenshot_info.iframe_info()) {
    EXPECT_GT(info.bounding_box().width(), 0);
    EXPECT_GT(info.bounding_box().height(), 0);
    EXPECT_TRUE(info.bounding_box().is_screenshot_relative());
  }
}

UIImage* CreateTestImage(CGSize size, CGFloat scale) {
  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat defaultFormat];
  format.scale = scale;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:size format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [[UIColor whiteColor] setFill];
    [context fillRect:CGRectMake(0, 0, size.width, size.height)];
  }];
}

// Test that screenshot redaction masking handles empty bounding box lists
// without error. Configures a wrapper with no redaction boxes, encodes a
// synthetic test image, and verifies that a valid base64-encoded PNG screenshot
// is produced.
TEST_F(PageContextWrapperTest, ImageRedaction_EmptyArray) {
  PageContextWrapper* wrapper = [[PageContextWrapper alloc]
        initWithWebState:web_state()
                  config:PageContextWrapperConfigBuilder().Build()
      completionCallback:base::BindOnce(
                             [](PageContextWrapperCallbackResponse response) {
                             })];
  [wrapper setBoxesToRedactForTesting:{}];

  UIImage* test_image = CreateTestImage(CGSizeMake(100, 100), 2.0);

  [wrapper encodeImageAndSetTabScreenshotForTesting:test_image];

  EXPECT_TRUE([wrapper boxesToRedactForTesting].empty());

  optimization_guide::proto::PageContext* page_context =
      [wrapper pageContextForTesting];
  ASSERT_TRUE(page_context->has_tab_screenshot());
  std::string screenshot_data;
  ASSERT_TRUE(
      base::Base64Decode(page_context->tab_screenshot(), &screenshot_data));
  EXPECT_GT(screenshot_data.length(), 0u);
}

// Tests that screenshot encoding drops the image when `iframe_info` bounds are
// present under non-finite or non-positive `zoomScale`, and saturates
// overflowing `screenshot_size` and zoomed `iframe_info` bounding boxes to
// `int32` bounds under valid scales.
TEST_F(PageContextWrapperTest,
       ScreenshotIframeInfoZoomScalingSaturatesAndDropsInvalidScale) {
  FakeCRWWebViewProxy* fake_proxy = [[FakeCRWWebViewProxy alloc] init];
  FakeCRWWebViewScrollViewProxy* fake_scroll_proxy =
      [[FakeCRWWebViewScrollViewProxy alloc] init];
  fake_proxy.scrollViewProxy = fake_scroll_proxy;
  fake_web_state()->SetWebViewProxy((id<CRWWebViewProxy>)fake_proxy);

  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:fake_web_state()
                                completionCallback:base::DoNothing()];
  optimization_guide::proto::ScreenshotInfo* screenshot_info =
      [wrapper pageContextForTesting]
          ->mutable_annotated_page_content()
          ->mutable_gemini_in_chrome_page_metadata()
          ->mutable_screenshot_info();
  optimization_guide::proto::BoundingRect* box =
      screenshot_info->add_iframe_info()->mutable_bounding_box();
  box->set_x(1500000000);
  box->set_y(-1500000000);
  box->set_width(1200000000);
  box->set_height(100);

  UIImage* test_image = CreateTestImage(CGSizeMake(100, 80), 2.0);
  UIImage* oversized_point_image =
      [UIImage imageWithCGImage:test_image.CGImage
                          scale:1.0e-10
                    orientation:UIImageOrientationUp];

  for (CGFloat invalid_scale : {std::numeric_limits<CGFloat>::infinity(),
                                std::numeric_limits<CGFloat>::quiet_NaN(),
                                CGFloat{0.0}, CGFloat{-2.0}}) {
    fake_scroll_proxy.testZoomScale = invalid_scale;
    [wrapper encodeImageAndSetTabScreenshotForTesting:oversized_point_image];
    EXPECT_FALSE([wrapper pageContextForTesting]->has_tab_screenshot());
    EXPECT_EQ(box->x(), 1500000000);
    EXPECT_EQ(box->y(), -1500000000);
    EXPECT_EQ(box->width(), 1200000000);
    EXPECT_EQ(box->height(), 100);
  }

  fake_scroll_proxy.testZoomScale = 1.0;
  [wrapper encodeImageAndSetTabScreenshotForTesting:oversized_point_image];
  EXPECT_EQ(screenshot_info->screenshot_size().width(), 2147483647);
  EXPECT_EQ(screenshot_info->screenshot_size().height(), 2147483647);

  fake_scroll_proxy.testZoomScale = 2.0;
  [wrapper encodeImageAndSetTabScreenshotForTesting:test_image];
  EXPECT_EQ(screenshot_info->screenshot_size().width(), 100);
  EXPECT_EQ(screenshot_info->screenshot_size().height(), 80);
  EXPECT_EQ(box->x(), 2147483647);
  EXPECT_EQ(box->y(), -2147483648);
  EXPECT_EQ(box->width(), 2147483647);
  EXPECT_EQ(box->height(), 200);
}

// Test that redaction bounding boxes extending outside image boundaries do not
// crash. Configures negative coordinates and boxes larger than the test image,
// and verifies that the renderer safely clips drawing operations without error.
TEST_F(PageContextWrapperTest, ImageRedaction_OutOfBoundsClippingSafety) {
  PageContextWrapper* wrapper = [[PageContextWrapper alloc]
        initWithWebState:web_state()
                  config:PageContextWrapperConfigBuilder().Build()
      completionCallback:base::BindOnce(
                             [](PageContextWrapperCallbackResponse response) {
                             })];

  std::vector<CGRect> boxes = {CGRectMake(-10, -10, 50, 50),
                               CGRectMake(80, 80, 100, 100)};
  [wrapper setBoxesToRedactForTesting:boxes];

  UIImage* test_image = CreateTestImage(CGSizeMake(50, 50), 1.0);

  [wrapper encodeImageAndSetTabScreenshotForTesting:test_image];
  EXPECT_TRUE([wrapper boxesToRedactForTesting].empty());
}

// Test that `shouldRedactDecisionForScreenshot:` returns YES for OTP fields and
// NO for password fields when OTP screenshot redaction is enabled.
TEST_F(PageContextWrapperTest, ImageRedaction_AutofillOTP) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageContextAutofillOtpRedactions},
      /*disabled_features=*/{kPageContextScreenshotPasswordRedaction});

  PageContextWrapper* wrapper = [[PageContextWrapper alloc]
        initWithWebState:web_state()
                  config:PageContextWrapperConfigBuilder().Build()
      completionCallback:base::BindOnce(
                             [](PageContextWrapperCallbackResponse response) {
                             })];

  EXPECT_TRUE([wrapper
      shouldRedactDecisionForScreenshot:
          optimization_guide::proto::REDACTION_DECISION_REDACTED_IS_OTP]);
  EXPECT_FALSE([wrapper shouldRedactDecisionForScreenshot:
                            optimization_guide::proto::
                                REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD]);
}

// Test that `shouldRedactDecisionForScreenshot:` returns YES for password
// fields (including standard passwords and custom CSS/JS password heuristics)
// and NO for OTP and sensitive payment fields when only password screenshot
// redaction is enabled.
TEST_F(PageContextWrapperTest, ImageRedaction_PasswordFields) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageContextScreenshotPasswordRedaction},
      /*disabled_features=*/{kPageContextScreenshotSensitivePaymentRedaction,
                             kPageContextAutofillOtpRedactions});

  PageContextWrapper* wrapper = [[PageContextWrapper alloc]
        initWithWebState:web_state()
                  config:PageContextWrapperConfigBuilder().Build()
      completionCallback:base::BindOnce(
                             [](PageContextWrapperCallbackResponse response) {
                             })];

  EXPECT_TRUE([wrapper shouldRedactDecisionForScreenshot:
                           optimization_guide::proto::
                               REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD]);
  EXPECT_TRUE(
      [wrapper shouldRedactDecisionForScreenshot:
                   optimization_guide::proto::
                       REDACTION_DECISION_REDACTED_CUSTOM_PASSWORD_CSS]);
  EXPECT_TRUE([wrapper shouldRedactDecisionForScreenshot:
                           optimization_guide::proto::
                               REDACTION_DECISION_REDACTED_CUSTOM_PASSWORD_JS]);
  EXPECT_FALSE([wrapper
      shouldRedactDecisionForScreenshot:
          optimization_guide::proto::REDACTION_DECISION_REDACTED_IS_OTP]);
  EXPECT_FALSE(
      [wrapper shouldRedactDecisionForScreenshot:
                   optimization_guide::proto::
                       REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD]);
}

// Tests that CSS position properties (fixed, absolute, relative, sticky)
// are extracted into the node geometry.
TEST_F(PageContextWrapperTest, PopulatePageContext_RichExtraction_CssPosition) {
  auto page_structure = HtmlPage(
      "CssPosition",
      RawHtml("<div id='fixed' style='position: fixed; top: 0; left: 0; "
              "width: 100px; height: 50px;'>Fixed</div>"
              "<p id='absolute' style='position: absolute; top: 50px; left: 0; "
              "width: 100px; height: 50px;'>Absolute</p>"
              "<p id='relative' style='position: relative; width: 100px; "
              "height: 50px;'>Relative</p>"
              "<div id='sticky' style='position: sticky; top: 0; width: 100px; "
              "height: 50px;'>Sticky</div>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  bool found_fixed = false;
  bool found_absolute = false;
  bool found_relative = false;
  bool found_sticky = false;

  for (const auto& child : root_node.children_nodes()) {
    if (child.has_content_attributes() &&
        child.content_attributes().has_geometry() &&
        child.content_attributes().geometry().has_css_position()) {
      switch (child.content_attributes().geometry().css_position()) {
        case optimization_guide::proto::CSS_POSITION_FIXED:
          found_fixed = true;
          break;
        case optimization_guide::proto::CSS_POSITION_ABSOLUTE:
          found_absolute = true;
          break;
        case optimization_guide::proto::CSS_POSITION_RELATIVE:
          found_relative = true;
          break;
        case optimization_guide::proto::CSS_POSITION_STICKY:
          found_sticky = true;
          break;
        default:
          break;
      }
    }
  }

  EXPECT_TRUE(found_fixed);
  EXPECT_TRUE(found_absolute);
  EXPECT_TRUE(found_relative);
  EXPECT_TRUE(found_sticky);
}

// Tests that <dialog> elements are extracted as DIALOG_MODAL or
// DIALOG_MODELESS.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_DialogElements) {
  auto page_structure = HtmlPage(
      "DialogElements",
      RawHtml(
          "<dialog id='modeless' open>Modeless Dialog</dialog>"
          "<dialog id='modal'>Modal Dialog</dialog>"
          "<script>document.getElementById('modal').showModal();</script>"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  bool found_modeless = false;
  bool found_modal = false;

  for (const auto& child : root_node.children_nodes()) {
    if (child.has_content_attributes()) {
      if (child.content_attributes().attribute_type() ==
          optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODELESS) {
        found_modeless = true;
      } else if (child.content_attributes().attribute_type() ==
                 optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODAL) {
        found_modal = true;
      }
    }
  }

  EXPECT_TRUE(found_modeless);
  EXPECT_TRUE(found_modal);
}

// Test that fixed-position elements inside an open ShadowRoot are extracted
// with CSS_POSITION_FIXED and valid geometry.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ShadowDomFixed) {
  auto page_structure = HtmlPage("ShadowDomFixed", RawHtml(R"HTML(
        <div id="host"></div>
        <script>
          const host = document.getElementById("host");
          const shadow = host.attachShadow({mode: "open"});
          const fixedDiv = document.createElement("div");
          fixedDiv.id = "shadow-fixed";
          fixedDiv.style.cssText =
              "position: fixed; top: 10px; left: 10px; " +
              "width: 100px; height: 50px;";
          fixedDiv.textContent = "Shadow Fixed";
          shadow.appendChild(fixedDiv);
        </script>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> fixed_nodes;
  FindNodesWithCssPosition(
      root_node, optimization_guide::proto::CSS_POSITION_FIXED, &fixed_nodes);

  ASSERT_EQ(fixed_nodes.size(), 1u);
  ASSERT_TRUE(fixed_nodes[0]->has_content_attributes());
  ASSERT_TRUE(fixed_nodes[0]->content_attributes().has_geometry());
  EXPECT_EQ(fixed_nodes[0]->content_attributes().geometry().css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_TRUE(VerifyGeometry(*fixed_nodes[0]));
}

// Test that fixed position elements retain their viewport-relative geometry
// and CSS_POSITION_FIXED after the page is scrolled.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ScrollFixedBoundingBox) {
  auto page_structure = HtmlPage("ScrollFixed", RawHtml(R"HTML(
        <style>
          body { margin: 0; height: 3000px; }
        </style>
        <div id="fixed-header"
            style="position: fixed; top: 0; left: 0;
                   width: 100px; height: 50px;">Header</div>
        <div id="scrolled-content"
            style="position: absolute; top: 100px; left: 0;
                   width: 100px; height: 50px;">Content</div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Scroll down the page by 200px before extracting page context.
  CallJavascript("window.scrollTo(0, 200);");
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^{
        return [CallJavascript("Math.round(window.scrollY);") isEqual:@200];
      }));

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> fixed_nodes;
  FindNodesWithCssPosition(
      root_node, optimization_guide::proto::CSS_POSITION_FIXED, &fixed_nodes);

  ASSERT_EQ(fixed_nodes.size(), 1u);
  const auto* header = fixed_nodes[0];
  ASSERT_TRUE(header->has_content_attributes());
  ASSERT_TRUE(header->content_attributes().has_geometry());
  const auto& geo = header->content_attributes().geometry();
  EXPECT_EQ(geo.css_position(), optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_TRUE(VerifyGeometry(*header));

  // The fixed header must remain anchored at the top of the viewport (y == 0).
  EXPECT_EQ(geo.visible_bounding_box().y(), 0);
  EXPECT_EQ(geo.visible_bounding_box().height(), 50);
  EXPECT_EQ(geo.outer_bounding_box().y(), 0);
  EXPECT_EQ(geo.outer_bounding_box().height(), 50);
}

// Test that an ancestor with a CSS transform acts as a containing block for
// absolute-position descendants.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ContainingBlockTransformAbsolute) {
  auto page_structure =
      HtmlPage("TransformAbsoluteContainingBlock", RawHtml(R"HTML(
        <style>body { margin: 0; }</style>
        <div id="transform-container"
            style="transform: translate(0, 0); overflow: hidden;
                   width: 200px; height: 100px;">
          <p id="absolute-child"
              style="position: absolute; top: 0; left: 0; margin: 0;
                     width: 500px; height: 500px;">Absolute Child</p>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> absolute_nodes;
  FindNodesWithCssPosition(root_node,
                           optimization_guide::proto::CSS_POSITION_ABSOLUTE,
                           &absolute_nodes);

  ASSERT_EQ(absolute_nodes.size(), 1u);
  const auto* absolute_child = absolute_nodes[0];
  ASSERT_TRUE(absolute_child->has_content_attributes());
  ASSERT_TRUE(absolute_child->content_attributes().has_geometry());
  const auto& geo = absolute_child->content_attributes().geometry();
  EXPECT_EQ(geo.css_position(),
            optimization_guide::proto::CSS_POSITION_ABSOLUTE);
  EXPECT_EQ(geo.visible_bounding_box().width(), 200);
  EXPECT_EQ(geo.visible_bounding_box().height(), 100);
  EXPECT_EQ(geo.outer_bounding_box().width(), 500);
  EXPECT_EQ(geo.outer_bounding_box().height(), 500);
}

// Test that out-of-flow containing blocks without overflow clipping properly
// escape ancestor overflow clips so their descendants are not re-clamped.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ContainingBlockEscapesAncestorClip) {
  auto page_structure = HtmlPage("EscapedAncestorClip", RawHtml(R"HTML(
        <style>body { margin: 0; }</style>
        <div id="ancestor-clip"
            style="overflow: hidden; width: 100px; height: 100px;">
          <div id="fixed-container"
              style="position: fixed; top: 0; left: 0;
                     width: 300px; height: 300px;">
            <p id="child"
                style="position: absolute; top: 0; left: 0; margin: 0;
                       width: 250px; height: 250px;">Child</p>
          </div>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> absolute_nodes;
  FindNodesWithCssPosition(root_node,
                           optimization_guide::proto::CSS_POSITION_ABSOLUTE,
                           &absolute_nodes);

  ASSERT_EQ(absolute_nodes.size(), 1u);
  const auto* child = absolute_nodes[0];
  ASSERT_TRUE(child->has_content_attributes());
  ASSERT_TRUE(child->content_attributes().has_geometry());
  const auto& geo = child->content_attributes().geometry();
  EXPECT_EQ(geo.css_position(),
            optimization_guide::proto::CSS_POSITION_ABSOLUTE);
  EXPECT_EQ(geo.visible_bounding_box().width(), 250);
  EXPECT_EQ(geo.visible_bounding_box().height(), 250);
  EXPECT_EQ(geo.outer_bounding_box().width(), 250);
  EXPECT_EQ(geo.outer_bounding_box().height(), 250);
}

// Test that each CSS property that forms a containing block for fixed-position
// descendants (transform, translate, rotate, scale, perspective, contain and
// backdrop-filter) clips those descendants, and that a clipping container
// without any of them doesn't.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ContainingBlockProperties) {
  struct ContainerCase {
    const char* description;
    bool forms_containing_block;
  };
  // Cases are listed in the same order as the containers in the HTML below,
  // which is also the order in which the fixed children are extracted.
  constexpr auto kCases = std::to_array<ContainerCase>({
      {"transform", true},
      {"translate", true},
      {"rotate", true},
      {"scale", true},
      {"perspective", true},
      {"contain", true},
      {"backdrop-filter", true},
      {"no containing block property", false},
  });

  auto page_structure = HtmlPage("ContainingBlockProperties", RawHtml(R"HTML(
        <style>
          body { margin: 0; }
          .container { overflow: hidden; width: 100px; height: 50px; }
          .fixed-child {
            position: fixed; top: 0; left: 0; width: 150px; height: 150px;
          }
        </style>
        <div class="container" style="transform: translate(0, 0);">
          <div class="fixed-child">Transform</div>
        </div>
        <div class="container" style="translate: 0px 0px;">
          <div class="fixed-child">Translate</div>
        </div>
        <div class="container" style="rotate: 0deg;">
          <div class="fixed-child">Rotate</div>
        </div>
        <div class="container" style="scale: 1;">
          <div class="fixed-child">Scale</div>
        </div>
        <div class="container" style="perspective: 500px;">
          <div class="fixed-child">Perspective</div>
        </div>
        <div class="container" style="contain: paint;">
          <div class="fixed-child">Contain</div>
        </div>
        <div class="container"
            style="backdrop-filter: blur(0px);
                   -webkit-backdrop-filter: blur(0px);">
          <div class="fixed-child">Backdrop filter</div>
        </div>
        <div class="container">
          <div class="fixed-child">No containing block</div>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> fixed_nodes;
  FindNodesWithCssPosition(
      root_node, optimization_guide::proto::CSS_POSITION_FIXED, &fixed_nodes);

  ASSERT_EQ(fixed_nodes.size(), kCases.size());
  for (size_t i = 0; i < fixed_nodes.size(); ++i) {
    SCOPED_TRACE(kCases[i].description);
    const auto* fixed_child = fixed_nodes[i];
    ASSERT_TRUE(fixed_child->has_content_attributes());
    ASSERT_TRUE(fixed_child->content_attributes().has_geometry());
    const auto& geo = fixed_child->content_attributes().geometry();
    EXPECT_EQ(geo.css_position(),
              optimization_guide::proto::CSS_POSITION_FIXED);
    // A fixed child is clipped by its 100x50 containing block, and otherwise
    // escapes the clipping container entirely.
    if (kCases[i].forms_containing_block) {
      EXPECT_EQ(geo.visible_bounding_box().width(), 100);
      EXPECT_EQ(geo.visible_bounding_box().height(), 50);
    } else {
      EXPECT_EQ(geo.visible_bounding_box().width(), 150);
      EXPECT_EQ(geo.visible_bounding_box().height(), 150);
    }
    EXPECT_EQ(geo.outer_bounding_box().width(), 150);
    EXPECT_EQ(geo.outer_bounding_box().height(), 150);
  }
}

// Test that fixed and absolute descendants of a clipping `filter`
// container are clipped according to the actual layout. Pre-iOS 26 don't make
// `filter` establish a containing block, so these descendants are laid out
// outside of the container and must not be clipped by it.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ContainingBlockFilter) {
  // On iOS 26+, WebKit makes `filter` form a containing block, so the children
  // are clipped to the 100x50 container. Otherwise they escape the container.
  int expected_visible_width = 150;
  int expected_visible_height = 150;
  if (@available(iOS 26, *)) {
    expected_visible_width = 100;
    expected_visible_height = 50;
  }

  // The container is offset so that it doesn't overlap the children when they
  // are laid out outside of it. The absolute child is a <p> so that it is
  // extracted as a content node.
  auto page_structure = HtmlPage("FilterContainingBlock", RawHtml(R"HTML(
        <style>body { margin: 0; }</style>
        <div style="filter: blur(0px); overflow: hidden; margin-top: 300px;
                    width: 100px; height: 50px;">
          <div style="position: fixed; top: 0; left: 0;
                      width: 150px; height: 150px;">Fixed</div>
          <p style="position: absolute; top: 0; left: 0; margin: 0;
                    width: 150px; height: 150px;">Absolute</p>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  constexpr optimization_guide::proto::CssPosition kPositions[] = {
      optimization_guide::proto::CSS_POSITION_FIXED,
      optimization_guide::proto::CSS_POSITION_ABSOLUTE,
  };
  for (const auto position : kPositions) {
    SCOPED_TRACE(optimization_guide::proto::CssPosition_Name(position));
    std::vector<const optimization_guide::proto::ContentNode*> nodes;
    FindNodesWithCssPosition(root_node, position, &nodes);

    ASSERT_EQ(nodes.size(), 1u);
    ASSERT_TRUE(VerifyGeometry(*nodes[0]));
    const auto& geo = nodes[0]->content_attributes().geometry();
    EXPECT_EQ(geo.outer_bounding_box().width(), 150);
    EXPECT_EQ(geo.outer_bounding_box().height(), 150);
    EXPECT_EQ(geo.visible_bounding_box().width(), expected_visible_width);
    EXPECT_EQ(geo.visible_bounding_box().height(), expected_visible_height);
  }
}

// Test that a clipping containing block clips fixed and absolute descendants
// that are nested under static wrappers, which don't form containing blocks and
// must pass the containing block clip through to their descendants.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ContainingBlockNestedDescendants) {
  // The wrappers are <section> elements so that they are extracted as content
  // nodes (plain <div> wrappers are skipped and don't get a clipping context of
  // their own). The absolute child is a <p> for the same reason.
  auto page_structure =
      HtmlPage("NestedContainingBlockDescendants", RawHtml(R"HTML(
        <style>body { margin: 0; }</style>
        <div style="transform: translateX(0); overflow: hidden;
                    width: 100px; height: 50px;">
          <section>
            <section>
              <div style="position: fixed; top: 0; left: 0;
                          width: 150px; height: 150px;">Fixed</div>
              <p style="position: absolute; top: 0; left: 0; margin: 0;
                        width: 150px; height: 150px;">Absolute</p>
            </section>
          </section>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Verifies that the node with `position` has the expected visible and outer
  // bounding box dimensions.
  auto check_clipped_node = [&](optimization_guide::proto::CssPosition position,
                                int visible_w, int visible_h, int outer_w,
                                int outer_h) {
    std::vector<const optimization_guide::proto::ContentNode*> nodes;
    FindNodesWithCssPosition(root_node, position, &nodes);
    ASSERT_EQ(nodes.size(), 1u);
    ASSERT_TRUE(nodes[0]->has_content_attributes());
    ASSERT_TRUE(nodes[0]->content_attributes().has_geometry());
    const auto& geo = nodes[0]->content_attributes().geometry();
    EXPECT_EQ(geo.visible_bounding_box().width(), visible_w);
    EXPECT_EQ(geo.visible_bounding_box().height(), visible_h);
    EXPECT_EQ(geo.outer_bounding_box().width(), outer_w);
    EXPECT_EQ(geo.outer_bounding_box().height(), outer_h);
  };

  // Both descendants are clipped by the 100x50 containing block.
  check_clipped_node(optimization_guide::proto::CSS_POSITION_FIXED, 100, 50,
                     150, 150);
  check_clipped_node(optimization_guide::proto::CSS_POSITION_ABSOLUTE, 100, 50,
                     150, 150);
}

// Test that a containing block without overflow clipping resets the clip of
// its nested fixed and absolute descendants to the clip applied to the
// containing block itself, so they don't escape an ancestor overflow clip that
// they would otherwise escape.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_RichExtraction_ContainingBlockNestedDescendantsWithoutOverflowClip) {
  // The containing block and wrappers are <section> elements so that they are
  // extracted as content nodes (plain <div> elements without overflow clipping
  // are skipped and don't get a clipping context of their own). The absolute
  // child is a <p> for the same reason.
  auto page_structure =
      HtmlPage("NestedNonClippingContainingBlock", RawHtml(R"HTML(
        <style>body { margin: 0; }</style>
        <div style="overflow: hidden; width: 100px; height: 100px;">
          <section
              style="transform: translateX(0); width: 300px; height: 300px;">
            <section>
              <section>
                <div style="position: fixed; top: 0; left: 0;
                            width: 250px; height: 250px;">Fixed</div>
                <p style="position: absolute; top: 0; left: 0; margin: 0;
                          width: 250px; height: 250px;">Absolute</p>
              </section>
            </section>
          </section>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  // Verifies that the node with `position` has the expected visible and outer
  // bounding box dimensions.
  auto check_clipped_node = [&](optimization_guide::proto::CssPosition position,
                                int visible_w, int visible_h, int outer_w,
                                int outer_h) {
    std::vector<const optimization_guide::proto::ContentNode*> nodes;
    FindNodesWithCssPosition(root_node, position, &nodes);
    ASSERT_EQ(nodes.size(), 1u);
    ASSERT_TRUE(nodes[0]->has_content_attributes());
    ASSERT_TRUE(nodes[0]->content_attributes().has_geometry());
    const auto& geo = nodes[0]->content_attributes().geometry();
    EXPECT_EQ(geo.visible_bounding_box().width(), visible_w);
    EXPECT_EQ(geo.visible_bounding_box().height(), visible_h);
    EXPECT_EQ(geo.outer_bounding_box().width(), outer_w);
    EXPECT_EQ(geo.outer_bounding_box().height(), outer_h);
  };

  // Both descendants are clipped by the 100x100 ancestor overflow clip of their
  // containing block instead of escaping it to the viewport.
  check_clipped_node(optimization_guide::proto::CSS_POSITION_FIXED, 100, 100,
                     250, 250);
  check_clipped_node(optimization_guide::proto::CSS_POSITION_ABSOLUTE, 100, 100,
                     250, 250);
}

// Test that will-change creates a containing block for fixed elements only
// when matching containing-block properties (e.g. transform or vendor-prefixed
// -webkit-transform) and not unrelated properties with overlapping substrings
// (e.g. text-transform).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_ContainingBlockWillChange) {
  auto page_structure = HtmlPage("WillChangeContainingBlock", RawHtml(R"HTML(
        <style>body { margin: 0; }</style>
        <div id="will-change-transform"
            style="will-change: opacity, transform; overflow: hidden;
                   width: 100px; height: 50px;">
          <div id="fixed-child-1"
              style="position: fixed; top: 0; left: 0;
                     width: 150px; height: 150px;">Child 1</div>
        </div>
        <div id="will-change-text-transform"
            style="will-change: text-transform; overflow: hidden;
                   width: 100px; height: 50px;">
          <div id="fixed-child-2"
              style="position: fixed; top: 0; left: 0;
                     width: 150px; height: 150px;">Child 2</div>
        </div>
        <div id="will-change-webkit-transform"
            style="will-change: -webkit-transform; overflow: hidden;
                   width: 100px; height: 50px;">
          <div id="fixed-child-3"
              style="position: fixed; top: 0; left: 0;
                     width: 150px; height: 150px;">Child 3</div>
        </div>
        <div id="will-change-contain"
            style="will-change: contain; overflow: hidden;
                   width: 100px; height: 50px;">
          <div id="fixed-child-4"
              style="position: fixed; top: 0; left: 0;
                     width: 150px; height: 150px;">Child 4</div>
        </div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> fixed_nodes;
  FindNodesWithCssPosition(
      root_node, optimization_guide::proto::CSS_POSITION_FIXED, &fixed_nodes);

  ASSERT_EQ(fixed_nodes.size(), 4u);

  // fixed-child-1 should be clipped by will-change: transform container
  // (100x50).
  const auto* fixed_child_1 = fixed_nodes[0];
  ASSERT_TRUE(fixed_child_1->has_content_attributes());
  ASSERT_TRUE(fixed_child_1->content_attributes().has_geometry());
  const auto& geo_1 = fixed_child_1->content_attributes().geometry();
  EXPECT_EQ(geo_1.css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_EQ(geo_1.visible_bounding_box().width(), 100);
  EXPECT_EQ(geo_1.visible_bounding_box().height(), 50);
  EXPECT_EQ(geo_1.outer_bounding_box().width(), 150);
  EXPECT_EQ(geo_1.outer_bounding_box().height(), 150);

  // fixed-child-2 should NOT be clipped by will-change: text-transform
  // container (150x150).
  const auto* fixed_child_2 = fixed_nodes[1];
  ASSERT_TRUE(fixed_child_2->has_content_attributes());
  ASSERT_TRUE(fixed_child_2->content_attributes().has_geometry());
  const auto& geo_2 = fixed_child_2->content_attributes().geometry();
  EXPECT_EQ(geo_2.css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_EQ(geo_2.visible_bounding_box().width(), 150);
  EXPECT_EQ(geo_2.visible_bounding_box().height(), 150);
  EXPECT_EQ(geo_2.outer_bounding_box().width(), 150);
  EXPECT_EQ(geo_2.outer_bounding_box().height(), 150);

  // fixed-child-3 should be clipped by will-change: -webkit-transform container
  // (100x50).
  const auto* fixed_child_3 = fixed_nodes[2];
  ASSERT_TRUE(fixed_child_3->has_content_attributes());
  ASSERT_TRUE(fixed_child_3->content_attributes().has_geometry());
  const auto& geo_3 = fixed_child_3->content_attributes().geometry();
  EXPECT_EQ(geo_3.css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_EQ(geo_3.visible_bounding_box().width(), 100);
  EXPECT_EQ(geo_3.visible_bounding_box().height(), 50);
  EXPECT_EQ(geo_3.outer_bounding_box().width(), 150);
  EXPECT_EQ(geo_3.outer_bounding_box().height(), 150);

  // fixed-child-4 should be clipped by will-change: contain container (100x50).
  const auto* fixed_child_4 = fixed_nodes[3];
  ASSERT_TRUE(fixed_child_4->has_content_attributes());
  ASSERT_TRUE(fixed_child_4->content_attributes().has_geometry());
  const auto& geo_4 = fixed_child_4->content_attributes().geometry();
  EXPECT_EQ(geo_4.css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_EQ(geo_4.visible_bounding_box().width(), 100);
  EXPECT_EQ(geo_4.visible_bounding_box().height(), 50);
  EXPECT_EQ(geo_4.outer_bounding_box().width(), 150);
  EXPECT_EQ(geo_4.outer_bounding_box().height(), 150);
}

// Test that dynamically mutating an element's CSS position to fixed right
// before extraction updates its geometry and CSS_POSITION_FIXED.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_RichExtraction_DynamicPositionMutation) {
  auto page_structure = HtmlPage("DynamicPositionMutation", RawHtml(R"HTML(
        <div id="banner"
             style="position: static; width: 100px; height: 50px;">Banner</div>
      )HTML"));

  std::string main_html = page_helper_->Build(page_structure);
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  // Mutate element to position: fixed before running extraction.
  CallJavascript("document.getElementById('banner').style.position = 'fixed';");

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const auto& page_context = *response.value();
  const auto& root_node = page_context.annotated_page_content().root_node();

  std::vector<const optimization_guide::proto::ContentNode*> fixed_nodes;
  FindNodesWithCssPosition(
      root_node, optimization_guide::proto::CSS_POSITION_FIXED, &fixed_nodes);

  ASSERT_EQ(fixed_nodes.size(), 1u);
  ASSERT_TRUE(fixed_nodes[0]->has_content_attributes());
  ASSERT_TRUE(fixed_nodes[0]->content_attributes().has_geometry());
  EXPECT_EQ(fixed_nodes[0]->content_attributes().geometry().css_position(),
            optimization_guide::proto::CSS_POSITION_FIXED);
  EXPECT_TRUE(VerifyGeometry(*fixed_nodes[0]));
}

// Test that in actionable Rich APC extraction, node geometries inside both
// same-origin and cross-origin iframes are translated to top-level absolute
// coordinates rather than remaining relative to their local iframe.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_RichExtractionActionable_IframeNodeGeometriesAreAbsolute) {
  auto same_origin_child = HtmlPage(
      "Same Origin Child",
      RawHtml("<style>html, body { margin: 0; padding: 0; }</style>"
              "<button style='position: absolute; left: 10px; top: 15px; "
              "width: 80px; height: 30px; margin: 0; padding: 0; border: "
              "none;'>Same Origin Button</button>"));

  auto cross_origin_child = HtmlPage(
      "Cross Origin Child",
      RawHtml("<style>html, body { margin: 0; padding: 0; }</style>"
              "<button style='position: absolute; left: 12px; top: 18px; "
              "width: 90px; height: 35px; margin: 0; padding: 0; border: "
              "none;'>Cross Origin Button</button>"));

  auto page_structure = HtmlPage(
      "Main Frame",
      RawHtml("<style>"
              "html, body { margin: 0; padding: 0; }"
              "iframe:nth-of-type(1) { position: absolute; left: 40px; top: "
              "60px; width: 200px; height: 150px; border: none; margin: 0; "
              "padding: 0; }"
              "iframe:nth-of-type(2) { position: absolute; left: 50px; top: "
              "240px; width: 220px; height: 160px; border: none; margin: 0; "
              "padding: 0; }"
              "</style>"),
      Iframe(TestOrigin::kMain, std::move(same_origin_child), "iframe_same"),
      Iframe(TestOrigin::kCrossA, std::move(cross_origin_child),
             "iframe_cross"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL same_url = page_helper_->GetUrlForId("iframe_same");
  GURL cross_url = page_helper_->GetUrlForId("iframe_cross");

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = web_state()->GetWebFramesManager(
      extractor_feature()->GetSupportedContentWorld());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
    return frames_manager->GetAllWebFrames().size() == 3;
  }));

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  const optimization_guide::proto::ContentNode& root_node =
      response.value()->annotated_page_content().root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  // 1. Same-origin iframe at (40, 60, 200, 150) with button at local (10, 15,
  //    80, 30) -> expected top-level absolute (50, 75, 80, 30).
  const optimization_guide::proto::ContentNode& same_iframe =
      root_node.children_nodes(0);
  EXPECT_EQ(same_iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_EQ(same_iframe.content_attributes().iframe_data().frame_data().url(),
            same_url.spec());
  EXPECT_EQ(
      same_iframe.content_attributes().geometry().outer_bounding_box().x(), 40);
  EXPECT_EQ(
      same_iframe.content_attributes().geometry().outer_bounding_box().y(), 60);
  ASSERT_EQ(same_iframe.children_nodes_size(), 1);
  const optimization_guide::proto::ContentNode& same_iframe_root =
      same_iframe.children_nodes(0);
  EXPECT_EQ(
      same_iframe_root.content_attributes().geometry().outer_bounding_box().x(),
      40);
  EXPECT_EQ(
      same_iframe_root.content_attributes().geometry().outer_bounding_box().y(),
      60);
  ASSERT_EQ(same_iframe_root.children_nodes_size(), 1);
  const optimization_guide::proto::Geometry& same_button_geom =
      same_iframe_root.children_nodes(0).content_attributes().geometry();
  EXPECT_EQ(same_button_geom.outer_bounding_box().x(), 50);
  EXPECT_EQ(same_button_geom.outer_bounding_box().y(), 75);
  EXPECT_EQ(same_button_geom.outer_bounding_box().width(), 80);
  EXPECT_EQ(same_button_geom.outer_bounding_box().height(), 30);
  EXPECT_EQ(same_button_geom.visible_bounding_box().x(), 50);
  EXPECT_EQ(same_button_geom.visible_bounding_box().y(), 75);
  EXPECT_EQ(same_button_geom.visible_bounding_box().width(), 80);
  EXPECT_EQ(same_button_geom.visible_bounding_box().height(), 30);

  // 2. Cross-origin iframe at (50, 240, 220, 160) with button at local (12, 18,
  //    90, 35) -> expected top-level absolute (62, 258, 90, 35).
  const optimization_guide::proto::ContentNode& cross_iframe =
      root_node.children_nodes(1);
  EXPECT_EQ(cross_iframe.content_attributes().attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_EQ(cross_iframe.content_attributes().iframe_data().frame_data().url(),
            cross_url.spec());
  EXPECT_EQ(
      cross_iframe.content_attributes().geometry().outer_bounding_box().x(),
      50);
  EXPECT_EQ(
      cross_iframe.content_attributes().geometry().outer_bounding_box().y(),
      240);
  ASSERT_EQ(cross_iframe.children_nodes_size(), 1);
  const optimization_guide::proto::ContentNode& cross_iframe_root =
      cross_iframe.children_nodes(0);
  EXPECT_EQ(cross_iframe_root.content_attributes()
                .geometry()
                .outer_bounding_box()
                .x(),
            50);
  EXPECT_EQ(cross_iframe_root.content_attributes()
                .geometry()
                .outer_bounding_box()
                .y(),
            240);
  ASSERT_EQ(cross_iframe_root.children_nodes_size(), 1);
  const optimization_guide::proto::Geometry& cross_button_geom =
      cross_iframe_root.children_nodes(0).content_attributes().geometry();
  EXPECT_EQ(cross_button_geom.outer_bounding_box().x(), 62);
  EXPECT_EQ(cross_button_geom.outer_bounding_box().y(), 258);
  EXPECT_EQ(cross_button_geom.outer_bounding_box().width(), 90);
  EXPECT_EQ(cross_button_geom.outer_bounding_box().height(), 35);
  EXPECT_EQ(cross_button_geom.visible_bounding_box().x(), 62);
  EXPECT_EQ(cross_button_geom.visible_bounding_box().y(), 258);
  EXPECT_EQ(cross_button_geom.visible_bounding_box().width(), 90);
  EXPECT_EQ(cross_button_geom.visible_bounding_box().height(), 35);
}

// Test that a password field inside a same-origin iframe gets a screenshot
// redaction box at its main frame position, with the iframe offset applied
// exactly once, and that the field's translated geometry in the tree matches
// that box. Redaction boxes are collected from the translated tree, so this
// guards against applying the iframe offset twice.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_IframePasswordRedactionBoxMatchesTreeGeometry) {
  ExpectIframePasswordRedactionBoxAt(/*iframe_top=*/30, /*input_top=*/10,
                                     /*expected_y=*/40);
}

// Tests that a password field inside a same-origin iframe partially scrolled
// above the viewport gets a screenshot redaction box positioned by the iframe's
// outer box origin, not by its viewport-clipped visible box, matching the
// field's translated geometry in the tree.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_PartiallyScrolledIframePasswordRedactionBoxUsesOuterOrigin) {
  ExpectIframePasswordRedactionBoxAt(/*iframe_top=*/-20, /*input_top=*/30,
                                     /*expected_y=*/10);
}

// Tests that the `iframe_info` of a cross-site iframe nested in a same-origin
// iframe partially scrolled above the viewport is in main frame coordinates.
// This fails if the wrapper builds `screenshot_info` before it calls
// `TranslateIframeNodeGeometries`.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_PartiallyScrolledIframeNestedCrossSiteIframeInfoUsesOuterOrigin) {
  ASSERT_NO_FATAL_FAILURE(
      LoadPageWithNestedSandboxedIframe(/*iframe_top=*/-20));

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(true);
  // Actionable mode implies rich extraction and extracts IFRAME geometry
  // regardless of the screenshot redaction flags, so the nested placeholder is
  // always recorded.
  config_builder.SetUseRichExtractionWithActionable(true);
  PageContextWrapperConfig config = config_builder.Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value()->has_tab_screenshot());
  const optimization_guide::proto::ScreenshotInfo& screenshot_info =
      response.value()
          ->annotated_page_content()
          .gemini_in_chrome_page_metadata()
          .screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 2);

  // `PageContextWrapper` scales `iframe_info` boxes fail-closed by the web view
  // zoom scale to match the tab screenshot. This page has no viewport tag, so
  // it renders below 1x in the 100x100 web view.
  const CGFloat zoom_scale =
      web_state()->GetWebViewProxy().scrollViewProxy.zoomScale;

  // The inline same-origin iframe is listed first. It takes its url from its
  // own document and its origin from the main frame. Its visible box is its
  // outer box (20, -20, 70, 60) clipped to the top of the viewport.
  const optimization_guide::proto::IframeInfo& same_origin_info =
      screenshot_info.iframe_info(0);
  EXPECT_EQ(same_origin_info.url(),
            page_helper_->GetUrlForId("iframe_same").spec());
  EXPECT_FALSE(same_origin_info.security_origin().opaque());
  EXPECT_EQ(
      same_origin_info.security_origin().value(),
      url::Origin::Create(test_server_.GetURL(kMainPagePath)).Serialize());
  const optimization_guide::proto::BoundingRect& same_origin_box =
      same_origin_info.bounding_box();
  EXPECT_TRUE(same_origin_box.is_screenshot_relative());
  ExpectFailClosedScaledBoundingRect(same_origin_box, 20, 0, 70, 40,
                                     zoom_scale);

  // The same-origin iframe's outer box origin (20, -20) offsets the nested
  // frame at local (5, 30).
  const optimization_guide::proto::BoundingRect& box =
      screenshot_info.iframe_info(1).bounding_box();
  ExpectFailClosedScaledBoundingRect(box, 25, 10, 40, 20, zoom_scale);
}

// Tests that disabling `kPageContextScreenshotIframeInfoForAllFrames` lists
// only the recorded cross-site iframe placeholder, not its same-origin parent.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_IframeInfoListsOnlyRecordsWhenAllFramesDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kPageContextScreenshotIframeInfoForAllFrames);

  ASSERT_NO_FATAL_FAILURE(LoadPageWithNestedSandboxedIframe(/*iframe_top=*/10));

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(true);
  // Actionable mode extracts IFRAME geometry regardless of the screenshot
  // redaction flags, so both iframes have a visible box and the kill switch
  // alone decides that the same-origin parent is not listed.
  config_builder.SetUseRichExtractionWithActionable(true);
  PageContextWrapperConfig config = config_builder.Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value()->has_tab_screenshot());
  const optimization_guide::proto::ScreenshotInfo& screenshot_info =
      response.value()
          ->annotated_page_content()
          .gemini_in_chrome_page_metadata()
          .screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);

  // The same-origin iframe's outer box origin (20, 10) offsets the nested frame
  // at local (5, 30).
  // `PageContextWrapper` scales `iframe_info` boxes fail-closed by the web view
  // zoom scale to match the tab screenshot. This page has no viewport tag, so
  // it renders below 1x in the 100x100 web view.
  const CGFloat zoom_scale =
      web_state()->GetWebViewProxy().scrollViewProxy.zoomScale;
  const optimization_guide::proto::BoundingRect& box =
      screenshot_info.iframe_info(0).bounding_box();
  ExpectFailClosedScaledBoundingRect(box, 25, 40, 40, 20, zoom_scale);
}

// Tests that, like desktop, `screenshot_info` is sent only with a tab
// screenshot: the same page with visible iframes gets no `screenshot_info`
// without a snapshot, and gets its `iframe_info` with one.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ScreenshotInfoOnlyWithTabScreenshot) {
  ASSERT_NO_FATAL_FAILURE(LoadPageWithNestedSandboxedIframe(/*iframe_top=*/10));

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(true);
  // Actionable mode extracts IFRAME geometry regardless of the screenshot
  // redaction flags.
  config_builder.SetUseRichExtractionWithActionable(true);
  PageContextWrapperConfig config = config_builder.Build();

  PageContextWrapperCallbackResponse no_snapshot_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(no_snapshot_response.has_value());
  EXPECT_FALSE(no_snapshot_response.value()->has_tab_screenshot());
  EXPECT_FALSE(no_snapshot_response.value()
                   ->annotated_page_content()
                   .has_gemini_in_chrome_page_metadata());

  PageContextWrapperCallbackResponse snapshot_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
            wrapper.shouldGetSnapshot = YES;
          });
  ASSERT_TRUE(snapshot_response.has_value());
  EXPECT_TRUE(snapshot_response.value()->has_tab_screenshot());
  const optimization_guide::proto::GeminiInChromePageMetadata& metadata =
      snapshot_response.value()
          ->annotated_page_content()
          .gemini_in_chrome_page_metadata();
  ASSERT_TRUE(metadata.has_screenshot_info());
  EXPECT_EQ(metadata.screenshot_info().iframe_info_size(), 2);
}

// Tests that with `kPageContextScreenshotIframeInfoForAllFrames` and
// `include_same_site_only` both off, a grafted cross-site iframe gets no
// `iframe_info`, even with a tab screenshot: no placeholder is recorded, so
// `screenshot_info` is not written.
TEST_F(PageContextWrapperTest,
       ExtractPageContext_AllFramesAndSameSiteOnlyDisabled_NoIframeInfo) {
  // Password redaction makes the extractor emit iframe geometry in
  // non-actionable mode.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageContextScreenshotPasswordRedaction},
      /*disabled_features=*/{kPageContextScreenshotIframeInfoForAllFrames});

  auto page_structure = HtmlPage(
      "Main", Paragraph("Main frame text"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("CrossSite", Paragraph("Cross-site iframe text")),
             "cross_site_frame"));

  std::string main_html = page_helper_->Build(page_structure);
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site_frame");
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());
  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfigBuilder config_builder;
  config_builder.SetGraftCrossOriginFrameContent(true);
  config_builder.SetIncludeSameSiteOnly(false);
  config_builder.SetUseRichExtraction(true);
  PageContextWrapperConfig config = config_builder.Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_TRUE(response.has_value());
  const optimization_guide::proto::PageContext& page_context =
      *response.value();
  EXPECT_TRUE(page_context.has_tab_screenshot());

  const auto& annotated_page_content = page_context.annotated_page_content();
  const auto& root_node = annotated_page_content.root_node();
  ASSERT_EQ(root_node.children_nodes_size(), 2);

  // The cross-site iframe is grafted, unredacted, and has a visible box, so
  // `kPageContextScreenshotIframeInfoForAllFrames` would list it.
  const auto& cross_site_node = root_node.children_nodes(1);
  const auto& cross_site_attributes = cross_site_node.content_attributes();
  EXPECT_EQ(cross_site_attributes.attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  EXPECT_EQ(cross_site_attributes.iframe_data().frame_data().url(),
            resolved_cross_site_url.spec());
  EXPECT_FALSE(
      cross_site_attributes.iframe_data().has_redacted_frame_metadata());
  EXPECT_EQ(cross_site_node.children_nodes_size(), 1);
  EXPECT_TRUE(cross_site_attributes.geometry().has_visible_bounding_box());

  EXPECT_FALSE(annotated_page_content.gemini_in_chrome_page_metadata()
                   .has_screenshot_info());
}

// Tests that the main frame `DocumentIdentifier` stays the same across
// extractions of the same document, like on desktop, and changes when a new
// document loads. Consumers key element IDs on this token across turns.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ApcV2_MainFrameDocumentIdentifierIsStable) {
  test_server_.RegisterRequestHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/first.html",
      base::BindRepeating(&testing::HandlePageWithHtml,
                          "<html><body><button>First</button></body></html>")));
  test_server_.RegisterRequestHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/second.html",
      base::BindRepeating(
          &testing::HandlePageWithHtml,
          "<html><body><button>Second</button></body></html>")));
  ASSERT_TRUE(test_server_.Start());

  web::WebFramesManager* frames_manager = web_state()->GetWebFramesManager(
      extractor_feature()->GetSupportedContentWorld());
  autofill::ChildFrameRegistrar* registrar =
      autofill::ChildFrameRegistrar::GetOrCreateForWebState(web_state());

  // Waits until a page loads in a main frame other than `old_frame_id`.
  auto wait_for_new_main_frame = [&](const std::string& old_frame_id) {
    return base::test::ios::WaitUntilConditionOrTimeout(
        TestTimeouts::action_max_timeout(), /*run_message_loop=*/true, ^bool {
          web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
          return !web_state()->IsLoading() && main_frame &&
                 main_frame->GetFrameId() != old_frame_id;
        });
  };

  // Extracts the APC and returns its main frame `DocumentIdentifier` token
  // and the DOM node ID of the first node under the root.
  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();
  auto extract = [&]() -> std::pair<std::string, int32_t> {
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(), config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
            });
    if (!response.has_value()) {
      ADD_FAILURE() << "Extraction failed with error "
                    << static_cast<int>(response.error());
      return {};
    }
    const auto& apc = response.value()->annotated_page_content();
    if (apc.root_node().children_nodes_size() == 0) {
      ADD_FAILURE() << "Root node has no children";
      return {};
    }
    return {apc.main_frame_data().document_identifier().serialized_token(),
            apc.root_node()
                .children_nodes(0)
                .content_attributes()
                .common_ancestor_dom_node_id()};
  };

  // Returns the main frame that `token` resolves to through the registrar.
  auto lookup_local_token = [&](const std::string& token) {
    std::optional<autofill::RemoteFrameToken> remote_token =
        DeserializeFrameIdAsRemoteFrameToken(token);
    return remote_token ? registrar->LookupChildFrame(*remote_token)
                        : std::nullopt;
  };

  web_state()->GetNavigationManager()->LoadURLWithParams(
      web::NavigationManager::WebLoadParams(
          test_server_.GetURL("/first.html")));
  ASSERT_TRUE(wait_for_new_main_frame(""));
  const std::string first_frame_id =
      frames_manager->GetMainWebFrame()->GetFrameId();

  // Two extractions of the same document report the same token and DOM node
  // IDs, and the token resolves to the main frame.
  auto [token1, node_id1] = extract();
  auto [token2, node_id2] = extract();
  ASSERT_FALSE(token1.empty());
  EXPECT_EQ(token1, token2);
  EXPECT_NE(node_id1, 0);
  EXPECT_EQ(node_id1, node_id2);
  EXPECT_EQ(lookup_local_token(token1),
            DeserializeFrameIdAsLocalFrameToken(first_frame_id));

  // A same-document navigation keeps the document and its token. Only the
  // fragment changes, so the reload below still requests "/first.html".
  ASSERT_TRUE([web::test::ExecuteJavaScript(
      @"history.pushState({}, '', '#same-doc'); location.hash === '#same-doc';",
      web_state()) isEqual:@YES]);
  auto [same_doc_token, same_doc_node_id] = extract();
  EXPECT_EQ(same_doc_token, token1);
  EXPECT_EQ(same_doc_node_id, node_id1);

  // A reload loads a new document with a new token, and the old token no
  // longer resolves.
  web_state()->GetNavigationManager()->Reload(web::ReloadType::NORMAL,
                                              /*check_for_reposts=*/false);
  ASSERT_TRUE(wait_for_new_main_frame(first_frame_id));
  const std::string reloaded_frame_id =
      frames_manager->GetMainWebFrame()->GetFrameId();
  const std::string reload_token = extract().first;
  ASSERT_FALSE(reload_token.empty());
  EXPECT_NE(reload_token, token1);
  EXPECT_FALSE(lookup_local_token(token1).has_value());
  EXPECT_EQ(lookup_local_token(reload_token),
            DeserializeFrameIdAsLocalFrameToken(reloaded_frame_id));

  // A cross-document navigation also loads a new document with a new token.
  web_state()->GetNavigationManager()->LoadURLWithParams(
      web::NavigationManager::WebLoadParams(
          test_server_.GetURL("/second.html")));
  ASSERT_TRUE(wait_for_new_main_frame(reloaded_frame_id));
  const std::string second_frame_id =
      frames_manager->GetMainWebFrame()->GetFrameId();
  const std::string second_token = extract().first;
  ASSERT_FALSE(second_token.empty());
  EXPECT_NE(second_token, reload_token);
  EXPECT_FALSE(lookup_local_token(reload_token).has_value());
  EXPECT_EQ(lookup_local_token(second_token),
            DeserializeFrameIdAsLocalFrameToken(second_frame_id));

  // A stale result arriving after navigation gets a one-off token distinct
  // from the current and previous documents' tokens, and is not registered.
  PageContextWrapper* stale_wrapper =
      [[PageContextWrapper alloc] initWithWebState:web_state()
                                            config:config
                                completionCallback:base::DoNothing()];
  base::DictValue stale_dict;
  stale_dict.Set("rootNode", base::DictValue());
  [stale_wrapper
      populateForRichExtractionWithValue:stale_dict
                          securityOrigin:url::Origin::Create(
                                             test_server_.GetURL("/first.html"))
                             isMainFrame:YES
                         localFrameToken:DeserializeFrameIdAsLocalFrameToken(
                                             reloaded_frame_id)];
  const std::string stale_token = [stale_wrapper rootAPCNodeForTesting]
                                      ->main_frame_data()
                                      .document_identifier()
                                      .serialized_token();
  ASSERT_FALSE(stale_token.empty());
  EXPECT_NE(stale_token, second_token);
  EXPECT_NE(stale_token, reload_token);
  EXPECT_FALSE(lookup_local_token(stale_token).has_value());
}

// Tests that `PageContextWrapper` rejects extraction with `kGenericError` when
// the page navigates to another entry after the wrapper is constructed on the
// attacker page (latching its url and title), rather than pairing the
// attacker's identity with the new page's content and screenshot.
TEST_F(PageContextWrapperTest, RejectsCrossNavigationBeforeExtraction) {
  auto attacker_item = web::NavigationItem::Create();
  attacker_item->SetURL(GURL("https://attacker.test/"));
  auto victim_item = web::NavigationItem::Create();
  victim_item->SetURL(GURL("https://victim.test/"));
  web::FakeNavigationManager* navigation_manager =
      ConfigureFakeWebStateForNavigation(attacker_item.get());

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:fake_web_state()
                                completionCallback:future.GetCallback()];
  wrapper.shouldGetAnnotatedPageContent = YES;
  wrapper.shouldGetInnerText = YES;
  wrapper.shouldGetSnapshot = YES;

  CommitFakeNavigation(navigation_manager, victim_item.get());

  [wrapper populatePageContextFieldsAsync];
  // The request fails synchronously at the start of extraction.
  EXPECT_TRUE(future.IsReady());

  PageContextWrapperCallbackResponse response = future.Take();
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kGenericError);
}

// Tests that `PageContextWrapper` rejects extraction with `kGenericError` when
// another history entry commits while an async extraction task (here a held
// snapshot) is still pending.
TEST_F(PageContextWrapperTest, RejectsNavigationCommittedDuringExtraction) {
  auto attacker_item = web::NavigationItem::Create();
  attacker_item->SetURL(GURL("https://attacker.test/"));
  auto victim_item = web::NavigationItem::Create();
  victim_item->SetURL(GURL("https://victim.test/"));
  web::FakeNavigationManager* navigation_manager =
      ConfigureFakeWebStateForNavigation(attacker_item.get());

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  SnapshotHoldingPageContextWrapper* wrapper =
      [[SnapshotHoldingPageContextWrapper alloc]
            initWithWebState:fake_web_state()
          completionCallback:future.GetCallback()];
  wrapper.shouldGetSnapshot = YES;

  [wrapper populatePageContextFieldsAsyncWithTimeout:kNeverTimeOut];
  ASSERT_TRUE(wrapper.snapshotHeld);

  CommitFakeNavigation(navigation_manager, victim_item.get());
  [wrapper releaseHeldSnapshot];

  PageContextWrapperCallbackResponse response = future.Take();
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kGenericError);
}

// Tests that a navigation that never commits (e.g. one that becomes a
// download) during extraction does not reject the request, since the
// committed history entry is unchanged.
TEST_F(PageContextWrapperTest, IgnoresUncommittedNavigationDuringExtraction) {
  auto attacker_item = web::NavigationItem::Create();
  attacker_item->SetURL(GURL("https://attacker.test/"));
  ConfigureFakeWebStateForNavigation(attacker_item.get());

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  SnapshotHoldingPageContextWrapper* wrapper =
      [[SnapshotHoldingPageContextWrapper alloc]
            initWithWebState:fake_web_state()
          completionCallback:future.GetCallback()];
  wrapper.shouldGetSnapshot = YES;

  [wrapper populatePageContextFieldsAsyncWithTimeout:kNeverTimeOut];
  ASSERT_TRUE(wrapper.snapshotHeld);

  web::FakeNavigationContext download_context;
  download_context.SetWebState(fake_web_state());
  download_context.SetUrl(GURL("https://attacker.test/file.zip"));
  download_context.SetIsDownload(true);
  fake_web_state()->OnNavigationStarted(&download_context);
  fake_web_state()->OnNavigationFinished(&download_context);
  [wrapper releaseHeldSnapshot];

  PageContextWrapperCallbackResponse response = future.Take();
  EXPECT_TRUE(response.has_value());
}

// Tests that `PageContextWrapper` rejects extraction with `kGenericError` when
// the page itself navigates mid-flight using only attacker-controlled levers:
// it observes the extraction nonce attribute in the shared DOM and calls
// `history.back()` to the victim page. The snapshot is held until the victim
// page has committed, so the request can only complete after the navigation,
// which keeps the test free of timing races.
TEST_F(PageContextWrapperTest, RejectsAttackerTriggeredBackNavigation) {
  ASSERT_NO_FATAL_FAILURE(LoadVictimThenAttackerPage(
      HtmlPage("Attacker", Paragraph(std::string(kAttackerText)),
               RawHtml(std::string(kNonceTriggeredBackNavigationScript)))));

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  SnapshotHoldingPageContextWrapper* wrapper =
      [[SnapshotHoldingPageContextWrapper alloc]
            initWithWebState:web_state()
          completionCallback:future.GetCallback()];
  wrapper.shouldGetAnnotatedPageContent = YES;
  wrapper.shouldGetSnapshot = YES;

  [wrapper populatePageContextFieldsAsyncWithTimeout:kNeverTimeOut];
  ASSERT_TRUE(WaitForCommittedUrl(VictimUrl()));
  ASSERT_TRUE(wrapper.snapshotHeld);
  [wrapper releaseHeldSnapshot];

  PageContextWrapperCallbackResponse response = future.Take();
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kGenericError);
}

// Tests that native range/number inputs and ARIA range widgets populate
// `ContentAttributes.range_data`.
TEST_F(PageContextWrapperTest, PopulatePageContext_RangeData) {
  auto page_structure = HtmlPage("", RawHtml(R"HTML(
        <input id="range-default" type="range"
               style="display:block;width:40px;height:10px;">
        <input id="range" type="range" min="0" max="10" step="2" value="6"
               aria-valuetext="6 of 10"
               style="display:block;width:40px;height:10px;">
        <input id="range-padded-min" type="range" min=" 80 " max="100"
               style="display:block;width:40px;height:10px;">
        <input id="range-step-any" type="range" min="0" max="1" step="any"
               value="0.25" style="display:block;width:40px;height:10px;">
        <input id="number" type="number" min="1" max="5" step="0.5" value="2.5"
               style="display:block;width:40px;height:10px;">
        <input id="number-unbounded" type="number"
               style="display:block;width:40px;height:10px;">
        <input id="number-masked" type="number" min="0" max="9999" step="1"
               value="1234" aria-valuetext="secret"
               style="display:block;width:40px;height:10px;
                      -webkit-text-security:disc;">
        <input id="number-masked-step-any" type="number" step="any" value="1234"
               style="display:block;width:40px;height:10px;
                      -webkit-text-security:disc;">
        <div id="slider" role="slider" aria-valuemin="0" aria-valuemax="100"
             aria-valuenow="75" aria-valuetext="75%"
             style="display:block;width:40px;height:10px;"></div>
        <div id="spinbutton" role="spinbutton" aria-valuemin="-5"
             aria-valuemax="5" aria-valuenow="-2"
             style="display:block;width:40px;height:10px;"></div>
        <input id="text-spinbutton" type="text" role="spinbutton"
               aria-valuemin="1" aria-valuemax="12" aria-valuenow="6"
               value="6" style="display:block;width:40px;height:10px;">
        <input id="password-slider" type="password" role="slider"
               aria-valuemin="0" aria-valuemax="10" aria-valuenow="5"
               value="secret" style="display:block;width:40px;height:10px;">
        <input id="empty-password-slider" type="password" role="slider"
               aria-valuemin="0" aria-valuemax="10" aria-valuenow="5"
               style="display:block;width:40px;height:10px;">
        <div id="progress" role="progressbar" aria-valuemin="0"
             aria-valuemax="50" aria-valuenow="25"
             style="display:block;width:40px;height:10px;"></div>
        <div id="meter" role="meter" aria-valuemin="0" aria-valuemax="1"
             aria-valuenow="0.8"
             style="display:block;width:40px;height:10px;"></div>
        <div id="scrollbar" role="scrollbar" aria-valuemin="0"
             aria-valuemax="200" aria-valuenow="40"
             style="display:block;width:40px;height:10px;"></div>
        <div id="masked-slider" role="slider" aria-valuemin="0"
             aria-valuemax="10" aria-valuenow="7"
             style="display:block;width:40px;height:10px;
                    -webkit-text-security:disc;"></div>
        <div id="invalid-aria" role="slider" aria-valuenow="abc"
             style="display:block;width:40px;height:10px;"></div>
        <input id="number-inverted" type="number" min="10" max="5" value="7"
               style="display:block;width:40px;height:10px;">
        <div id="inverted-slider" role="slider" aria-valuemin="10"
             aria-valuemax="5" aria-valuenow="7"
             style="display:block;width:40px;height:10px;"></div>
      )HTML"));
  std::string main_html = page_helper_->Build(page_structure);

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetUseRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value()->has_annotated_page_content());

  std::vector<optimization_guide::proto::ContentNode> range_nodes;
  auto collect =
      [&](auto&& self,
          const optimization_guide::proto::ContentNode& node) -> void {
    if (node.content_attributes().has_range_data()) {
      range_nodes.push_back(node);
    }
    for (const auto& child : node.children_nodes()) {
      self(self, child);
    }
  };
  collect(collect, response.value()->annotated_page_content().root_node());

  // `#number-masked-step-any` (all fields redacted), `#password-slider`,
  // `#empty-password-slider`, `#masked-slider` (masked ARIA range widget), and
  // `#invalid-aria` (non-numeric `aria-valuenow`) omit `range_data`, leaving 15
  // nodes.
  ASSERT_EQ(range_nodes.size(), 15u);

  // Default <input type="range"> bounds (0..100, step 1, value 50).
  const auto& range_default = range_nodes[0].content_attributes().range_data();
  EXPECT_TRUE(range_default.has_min_value());
  EXPECT_EQ(range_default.min_value(), 0.0);
  EXPECT_EQ(range_default.max_value(), 100.0);
  EXPECT_EQ(range_default.step(), 1.0);
  EXPECT_EQ(range_default.current_value(), 50.0);

  const auto& range = range_nodes[1].content_attributes().range_data();
  EXPECT_TRUE(range.has_min_value());
  EXPECT_EQ(range.min_value(), 0.0);
  EXPECT_EQ(range.max_value(), 10.0);
  EXPECT_EQ(range.step(), 2.0);
  EXPECT_EQ(range.current_value(), 6.0);
  EXPECT_EQ(
      range_nodes[1].content_attributes().form_control_data().field_value(),
      "6 of 10");

  // Whitespace-padded HTML `min=" 80 "` is rejected by strict HTML float
  // parsing (matching WebKit), so bounds default to 0..100 and value to 50.
  const auto& range_padded = range_nodes[2].content_attributes().range_data();
  EXPECT_TRUE(range_padded.has_min_value());
  EXPECT_EQ(range_padded.min_value(), 0.0);
  EXPECT_EQ(range_padded.max_value(), 100.0);
  EXPECT_EQ(range_padded.current_value(), 50.0);

  // `step="any"` omits `step`.
  const auto& range_step_any = range_nodes[3].content_attributes().range_data();
  EXPECT_TRUE(range_step_any.has_min_value());
  EXPECT_EQ(range_step_any.min_value(), 0.0);
  EXPECT_EQ(range_step_any.max_value(), 1.0);
  EXPECT_FALSE(range_step_any.has_step());
  EXPECT_EQ(range_step_any.current_value(), 0.25);

  const auto& number = range_nodes[4].content_attributes().range_data();
  EXPECT_EQ(number.min_value(), 1.0);
  EXPECT_EQ(number.max_value(), 5.0);
  EXPECT_EQ(number.step(), 0.5);
  EXPECT_EQ(number.current_value(), 2.5);

  // Unbounded empty <input type="number"> emits only default step 1.
  const auto& number_unbounded =
      range_nodes[5].content_attributes().range_data();
  EXPECT_FALSE(number_unbounded.has_min_value());
  EXPECT_FALSE(number_unbounded.has_max_value());
  EXPECT_FALSE(number_unbounded.has_current_value());
  EXPECT_EQ(number_unbounded.step(), 1.0);

  // CSS-masked <input type="number"> keeps bounds/step but redacts
  // `current_value` and `field_value` (suppressing `aria-valuetext`).
  const auto& number_masked = range_nodes[6].content_attributes().range_data();
  EXPECT_TRUE(number_masked.has_min_value());
  EXPECT_EQ(number_masked.min_value(), 0.0);
  EXPECT_EQ(number_masked.max_value(), 9999.0);
  EXPECT_EQ(number_masked.step(), 1.0);
  EXPECT_FALSE(number_masked.has_current_value());
  EXPECT_FALSE(range_nodes[6]
                   .content_attributes()
                   .form_control_data()
                   .has_field_value());

  EXPECT_EQ(range_nodes[7].content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_SLIDER);
  const auto& slider = range_nodes[7].content_attributes().range_data();
  EXPECT_TRUE(slider.has_min_value());
  EXPECT_EQ(slider.min_value(), 0.0);
  EXPECT_EQ(slider.max_value(), 100.0);
  EXPECT_EQ(slider.current_value(), 75.0);

  EXPECT_EQ(range_nodes[8].content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_SPINBUTTON);
  const auto& spinbutton = range_nodes[8].content_attributes().range_data();
  EXPECT_EQ(spinbutton.min_value(), -5.0);
  EXPECT_EQ(spinbutton.max_value(), 5.0);
  EXPECT_EQ(spinbutton.current_value(), -2.0);

  // `<input type="text" role="spinbutton">` gets ARIA `range_data`, while
  // `<input type="password" role="slider">` (both non-empty and empty) omits
  // `range_data`.
  EXPECT_EQ(range_nodes[9].content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_SPINBUTTON);
  const auto& text_spinbutton =
      range_nodes[9].content_attributes().range_data();
  EXPECT_EQ(text_spinbutton.min_value(), 1.0);
  EXPECT_EQ(text_spinbutton.max_value(), 12.0);
  EXPECT_EQ(text_spinbutton.current_value(), 6.0);

  EXPECT_EQ(range_nodes[10].content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_PROGRESSINDICATOR);
  const auto& progress = range_nodes[10].content_attributes().range_data();
  EXPECT_TRUE(progress.has_min_value());
  EXPECT_EQ(progress.min_value(), 0.0);
  EXPECT_EQ(progress.max_value(), 50.0);
  EXPECT_EQ(progress.current_value(), 25.0);

  EXPECT_EQ(range_nodes[11].content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_METER);
  const auto& meter = range_nodes[11].content_attributes().range_data();
  EXPECT_TRUE(meter.has_min_value());
  EXPECT_EQ(meter.min_value(), 0.0);
  EXPECT_EQ(meter.max_value(), 1.0);
  EXPECT_EQ(meter.current_value(), 0.8);

  EXPECT_EQ(range_nodes[12].content_attributes().aria_role(),
            optimization_guide::proto::AX_ROLE_SCROLLBAR);
  const auto& scrollbar = range_nodes[12].content_attributes().range_data();
  EXPECT_TRUE(scrollbar.has_min_value());
  EXPECT_EQ(scrollbar.min_value(), 0.0);
  EXPECT_EQ(scrollbar.max_value(), 200.0);
  EXPECT_EQ(scrollbar.current_value(), 40.0);

  // Inverted bounds (`max < min`) clamp `max_value` to `min_value` for both
  // native `<input type="number">` and ARIA range widgets.
  const auto& number_inverted =
      range_nodes[13].content_attributes().range_data();
  EXPECT_EQ(number_inverted.min_value(), 10.0);
  EXPECT_EQ(number_inverted.max_value(), 10.0);
  EXPECT_EQ(number_inverted.current_value(), 7.0);

  const auto& inverted_slider =
      range_nodes[14].content_attributes().range_data();
  EXPECT_EQ(inverted_slider.min_value(), 10.0);
  EXPECT_EQ(inverted_slider.max_value(), 10.0);
  EXPECT_EQ(inverted_slider.current_value(), 7.0);
}

// Tests that default (non-actionable) mode still resolves explicit ARIA roles
// on emitted nodes such as `<input type="text" role="spinbutton">` to populate
// `range_data`.
TEST_F(PageContextWrapperTest, PopulatePageContext_RangeDataDefaultMode) {
  auto page_structure = HtmlPage("", RawHtml(R"HTML(
        <input id="text-spinbutton" type="text" role="spinbutton"
               aria-valuemin="1" aria-valuemax="12" aria-valuenow="6"
               value="6" style="display:block;width:40px;height:10px;">
      )HTML"));
  std::string main_html = page_helper_->Build(page_structure);

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build();

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response.value()->has_annotated_page_content());

  std::vector<optimization_guide::proto::ContentNode> range_nodes;
  auto collect =
      [&](auto&& self,
          const optimization_guide::proto::ContentNode& node) -> void {
    if (node.content_attributes().has_range_data()) {
      range_nodes.push_back(node);
    }
    for (const auto& child : node.children_nodes()) {
      self(self, child);
    }
  };
  collect(collect, response.value()->annotated_page_content().root_node());

  ASSERT_EQ(range_nodes.size(), 1u);
  const auto& text_spinbutton =
      range_nodes[0].content_attributes().range_data();
  EXPECT_EQ(text_spinbutton.min_value(), 1.0);
  EXPECT_EQ(text_spinbutton.max_value(), 12.0);
  EXPECT_EQ(text_spinbutton.current_value(), 6.0);
}

// Tests that snapshot-only extraction detaches on a protected main frame URL
// without crashing on unstarted APC/InnerText timers.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SnapshotOnly_DetachesOnProtectedMainUrl) {
  auto page_structure = HtmlPage("", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  ios::provider::test::SetProtectedUrlForTesting(true);
  base::HistogramTester histogram_tester;

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.Overall.PageProtected.Latency", 1);
  histogram_tester.ExpectTotalCount("IOS.PageContext.Overall.Success.Latency",
                                    0);
}

// Tests that snapshot-only extraction detaches when any subframe's URL is
// protected.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SnapshotOnly_DetachesOnProtectedSubframeUrl) {
  auto page_structure =
      HtmlPage("Main", Paragraph("Main"),
               Iframe(TestOrigin::kCrossB,
                      HtmlPage("Child", Paragraph("Child")), "child_frame"));
  std::string main_html = page_helper_->Build(page_structure);
  GURL child_url = page_helper_->GetUrlForId("child_frame");
  GURL cross_site_child_url =
      xorigin_test_server_b_.GetURL("localhost", child_url.path());
  base::ReplaceSubstringsAfterOffset(&main_html, 0, child_url.spec(),
                                     cross_site_child_url.spec());

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = extractor_feature()->GetWebFramesManager(web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
          if (frame && !frame->IsMainFrame() &&
              frame->GetUrl() == cross_site_child_url) {
            return true;
          }
        }
        return false;
      }));

  ios::provider::test::SetProtectedUrlCallbackForTesting(base::BindRepeating(
      [](const GURL& target_url, const GURL& url) { return url == target_url; },
      cross_site_child_url));

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that snapshot-only extraction detaches when the JS detach signal fires.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SnapshotOnly_DetachesOnJsSignal) {
  auto page_structure = HtmlPage("", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  EnableJsDetachSignal();

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that PDF-only extraction detaches on both protected URLs and the JS
// detach signal.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_PDFOnly_DetachesOnProtectedUrlAndJsSignal) {
  auto page_structure = HtmlPage("", Paragraph("Hello PDF"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  ios::provider::test::SetProtectedUrlForTesting(true);
  PageContextWrapperCallbackResponse protected_url_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetFullPagePDF = YES;
      });
  ASSERT_FALSE(protected_url_response.has_value());
  EXPECT_EQ(protected_url_response.error(),
            PageContextWrapperError::kForceDetachError);

  ios::provider::test::SetProtectedUrlForTesting(false);
  EnableJsDetachSignal();
  PageContextWrapperCallbackResponse js_detach_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetFullPagePDF = YES;
      });
  ASSERT_FALSE(js_detach_response.has_value());
  EXPECT_EQ(js_detach_response.error(),
            PageContextWrapperError::kForceDetachError);
}

// Tests that 0-field extraction detaches when the JS detach signal fires so
// metadata is not returned for protected pages.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_NoFields_DetachesOnJsSignal) {
  auto page_structure = HtmlPage("Secret", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  EnableJsDetachSignal();

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), nil);

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that extraction detaches in both light and rich APC modes when a hidden
// `about:blank` iframe inside an open shadow root sets the JS detach signal.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_DetachesOnHiddenAboutBlankIframeInOpenShadowDom) {
  auto page_structure = HtmlPage("Main", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript(R"(
      const host = document.createElement('div');
      document.body.appendChild(host);
      const shadow = host.attachShadow({mode: 'open'});
      const iframe = document.createElement('iframe');
      iframe.src = 'about:blank';
      iframe.style.display = 'none';
      shadow.appendChild(iframe);
      iframe.contentWindow.__gCrWeb = {pageContext: {shouldDetach: true}};
      true;
  )");

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    PageContextWrapperConfig config =
        PageContextWrapperConfigBuilder()
            .SetUseRichExtraction(use_rich_extraction)
            .Build();
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(), config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
            });
    ASSERT_FALSE(response.has_value());
    EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  }
}

// Tests that `include_same_site_only` still runs detach checks on excluded
// cross-site iframes.
TEST_F(
    PageContextWrapperTest,
    PopulatePageContext_IncludeSameSiteOnly_DetachesOnCrossSiteIframeJsSignal) {
  auto page_structure = HtmlPage(
      "Main", Paragraph("Main"),
      Iframe(TestOrigin::kCrossB, HtmlPage("CrossSite", Paragraph("CrossSite")),
             "cross_site"));
  std::string main_html = page_helper_->Build(page_structure);
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site");
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());
  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = extractor_feature()->GetWebFramesManager(web_state());
  web::WebFrame* cross_site_frame = nullptr;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
          if (frame && !frame->IsMainFrame() &&
              frame->GetSecurityOrigin().host() == "localhost") {
            return true;
          }
        }
        return false;
      }));
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame && !frame->IsMainFrame() &&
        frame->GetSecurityOrigin().host() == "localhost") {
      cross_site_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(cross_site_frame);

  base::test::TestFuture<const base::Value*> js_future;
  ASSERT_TRUE(cross_site_frame->ExecuteJavaScript(
      u"window.__gCrWeb = window.__gCrWeb || {}; "
      u"window.__gCrWeb.pageContext = {shouldDetach: true}; true;",
      js_future.GetCallback()));
  ASSERT_TRUE(js_future.Wait());

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .SetIncludeSameSiteOnly(true)
                                        .SetUseRichExtraction(true)
                                        .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that force-detach metrics are recorded as protected and never
// overwritten by success histograms.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_ForceDetachMetricsNotOverwrittenBySuccess) {
  auto page_structure = HtmlPage("Main", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  EnableJsDetachSignal();

  base::HistogramTester histogram_tester;
  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
        wrapper.shouldGetInnerText = YES;
      });

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.Overall.PageProtected.Latency", 1);
  histogram_tester.ExpectTotalCount("IOS.PageContext.Overall.Success.Latency",
                                    0);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.InnerText.PageProtected.Latency", 1);
  histogram_tester.ExpectTotalCount("IOS.PageContext.InnerText.Success.Latency",
                                    0);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.PageProtected.InnerTextOnly."
      "Latency",
      1);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.Success.InnerTextOnly.Latency", 0);
}

// Tests that a page whose URL becomes protected while extraction is in flight
// is detached before completion.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_DetachesWhenUrlBecomesProtectedMidExtraction) {
  auto item = web::NavigationItem::Create();
  item->SetURL(GURL("https://example.com/"));
  ConfigureFakeWebStateForNavigation(item.get());

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  SnapshotHoldingPageContextWrapper* wrapper =
      [[SnapshotHoldingPageContextWrapper alloc]
            initWithWebState:fake_web_state()
          completionCallback:future.GetCallback()];
  wrapper.shouldGetSnapshot = YES;

  [wrapper populatePageContextFieldsAsyncWithTimeout:kNeverTimeOut];
  ASSERT_TRUE(wrapper.snapshotHeld);

  ios::provider::test::SetProtectedUrlForTesting(true);
  [wrapper releaseHeldSnapshot];

  PageContextWrapperCallbackResponse response = future.Take();
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that extraction detaches when `GetVisibleURL()` is protected even if
// `GetLastCommittedURL()` is not.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_DetachesOnProtectedVisibleUrl) {
  const GURL safe_committed_url("https://example.com/");
  const GURL protected_visible_url("https://protected.example.com/");
  fake_web_state()->SetVisibleURL(protected_visible_url);
  fake_web_state()->SetLastCommittedURL(safe_committed_url);
  ASSERT_EQ(fake_web_state()->GetLastCommittedURL(), safe_committed_url);
  ASSERT_EQ(fake_web_state()->GetVisibleURL(), protected_visible_url);

  ios::provider::test::SetProtectedUrlCallbackForTesting(base::BindRepeating(
      [](const GURL& target_url, const GURL& url) { return url == target_url; },
      protected_visible_url));

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(fake_web_state(), nil);

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that `screenshot_info.iframe_info` bounding boxes scale fail-closed
// (`floor` on min edges, `ceil` on max edges, zeroed when non-positive) under
// fractional zoom.
TEST_F(PageContextWrapperTest, ScreenshotScalesIframeBoundsFailClosed) {
  FakeCRWWebViewProxy* fake_proxy = [[FakeCRWWebViewProxy alloc] init];
  FakeCRWWebViewScrollViewProxy* fake_scroll_proxy =
      [[FakeCRWWebViewScrollViewProxy alloc] init];
  fake_scroll_proxy.testZoomScale = 1.6;
  fake_proxy.scrollViewProxy = fake_scroll_proxy;
  fake_web_state()->SetWebViewProxy(
      static_cast<id<CRWWebViewProxy>>(fake_proxy));

  PageContextWrapper* wrapper =
      [[PageContextWrapper alloc] initWithWebState:fake_web_state()
                                completionCallback:base::DoNothing()];
  optimization_guide::proto::ScreenshotInfo* screenshot_info =
      [wrapper pageContextForTesting]
          ->mutable_annotated_page_content()
          ->mutable_gemini_in_chrome_page_metadata()
          ->mutable_screenshot_info();
  optimization_guide::proto::BoundingRect* box =
      screenshot_info->add_iframe_info()->mutable_bounding_box();
  box->set_x(11);
  box->set_y(-3);
  box->set_width(51);
  box->set_height(31);
  optimization_guide::proto::BoundingRect* non_positive_box =
      screenshot_info->add_iframe_info()->mutable_bounding_box();
  non_positive_box->set_x(6);
  non_positive_box->set_y(-3);
  non_positive_box->set_width(-5);
  non_positive_box->set_height(20);

  [wrapper
      encodeImageAndSetTabScreenshotForTesting:CreateTestImage(
                                                   CGSizeMake(320, 320), 1.0)];

  EXPECT_EQ(screenshot_info->screenshot_size().width(), 320);
  EXPECT_EQ(screenshot_info->screenshot_size().height(), 320);
  EXPECT_EQ(box->x(), 17);
  EXPECT_EQ(box->y(), -5);
  EXPECT_EQ(box->width(), 83);
  EXPECT_EQ(box->height(), 50);
  EXPECT_EQ(non_positive_box->x(), 9);
  EXPECT_EQ(non_positive_box->y(), -5);
  EXPECT_EQ(non_positive_box->width(), 0);
  EXPECT_EQ(non_positive_box->height(), 0);

  fake_scroll_proxy.testZoomScale = 1.0;
  non_positive_box->set_width(0);
  non_positive_box->set_height(20);
  [wrapper
      encodeImageAndSetTabScreenshotForTesting:CreateTestImage(
                                                   CGSizeMake(320, 320), 1.0)];
  fake_web_state()->SetWebViewProxy(nil);

  EXPECT_EQ(box->x(), 17);
  EXPECT_EQ(box->y(), -5);
  EXPECT_EQ(box->width(), 83);
  EXPECT_EQ(box->height(), 50);
  EXPECT_EQ(non_positive_box->x(), 9);
  EXPECT_EQ(non_positive_box->y(), -5);
  EXPECT_EQ(non_positive_box->width(), 0);
  EXPECT_EQ(non_positive_box->height(), 0);
}

// Tests that under fractional foreground pinch-zoom (`1.8x`) and pan, the
// 1 CSS px redaction outset masks sub-pixel main-frame and same-origin iframe
// password fields without leaving unredacted edge pixels.
TEST_F(PageContextWrapperViewportGeometryTest,
       SnapshotRedactsSubpixelIframePasswordWhenPinchZoomed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPageContextScreenshotPasswordRedaction);
  page_helper_->StartAllServers();
  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head><meta name='viewport' "
      @"content='width=device-width, initial-scale=1'></head><body "
      @"style='margin:0;height:100vh;background:#eeeeee'>"
      @"<input id='pw_visible' type='password' value='Bar' style='position:"
      @"absolute;left:60px;top:240px;width:140px;height:44px;border:0;"
      @"padding:0;appearance:none;-webkit-appearance:none;border-radius:0;"
      @"background:#ffff00;color:#ffff00'>"
      @"<iframe id='pw_iframe' style='position:absolute;left:60.2px;"
      @"top:296.2px;width:140px;height:44px;border:0;margin:0;padding:0' "
      @"srcdoc=\"<!DOCTYPE html><html><body style='margin:0'><input "
      @"type='password' value='Baz' style='position:absolute;left:0;top:0;"
      @"width:140px;height:44px;border:0;padding:0;appearance:none;"
      @"-webkit-appearance:none;border-radius:0;background:#ffff00;"
      @"color:#ffff00'></body></html>\"></iframe>"
      @"<div id='marker' style='position:absolute;left:60px;top:360px;"
      @"width:60px;height:60px;background:#0000ff'></div></body></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  web::WebFramesManager* frames_manager =
      web_state()->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return frames_manager->GetAllWebFrames().size() == 2;
      }));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return IsShowingMobileLayout() &&
               std::fabs(EvaluateNumber("window.visualViewport.scale") -
                         kMobileLayoutZoomScale) <= kZoomScaleTolerance;
      }));

  ASSERT_NO_FATAL_FAILURE(ZoomPageToScale(1.8, CGPointMake(71, 359)));

  PageContextWrapperCallbackResponse response =
      ExtractActionablePageContext(/*include_snapshot=*/true);

  ASSERT_TRUE(response.has_value());
  UIImage* snapshot = DecodeTabScreenshot(*response.value());
  ASSERT_TRUE(snapshot);
  EXPECT_EQ(CountPixelsMatchingRgb(snapshot, 0xFF, 0xFF, 0x00), 0u);
  EXPECT_GT(CountPixelsMatchingRgb(snapshot, 0x00, 0x00, 0x00), 0u);
  EXPECT_GT(CountPixelsMatchingRgb(snapshot, 0x00, 0x00, 0xFF), 0u);
}

// Tests that screenshot capture drops the image instead of returning an
// unredacted screenshot when redaction or iframe bounds require scaling and the
// scroll view `zoomScale` is non-positive or non-finite.
TEST_F(PageContextWrapperTest,
       ScreenshotDropsImageWhenRedactionZoomScaleIsUnusable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPageContextScreenshotPasswordRedaction);

  FakeCRWWebViewProxy* fake_proxy = [[FakeCRWWebViewProxy alloc] init];
  FakeCRWWebViewScrollViewProxy* fake_scroll_proxy =
      [[FakeCRWWebViewScrollViewProxy alloc] init];
  fake_proxy.scrollViewProxy = fake_scroll_proxy;
  fake_web_state()->SetWebViewProxy(
      static_cast<id<CRWWebViewProxy>>(fake_proxy));
  fake_web_state()->WasShown();
  fake_web_state()->SetCanTakeSnapshot(true);
  fake_web_state()->SetSnapshot(UIImageWithSizeAndSolidColor(
      {100, 100}, [UIColor colorWithRed:0.0 green:0.0 blue:1.0 alpha:1.0]));

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder().Build();
  constexpr CGFloat kNaN = std::numeric_limits<CGFloat>::quiet_NaN();
  constexpr CGFloat kInf = std::numeric_limits<CGFloat>::infinity();

  for (CGFloat bad_scale : {CGFloat{0.0}, CGFloat{-1.0}, kNaN, kInf}) {
    fake_scroll_proxy.testZoomScale = bad_scale;

    PageContextWrapperCallbackResponse password_response =
        RunPageContextWrapperWithConfig(
            fake_web_state(), config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetSnapshot = YES;
              [wrapper grafterForTesting].set_has_sensitive_fields_to_redact(
                  true);
              AddRedactedPasswordNode([wrapper pageContextForTesting]
                                          ->mutable_annotated_page_content(),
                                      10, 10, 40, 20);
            });
    ASSERT_FALSE(password_response.has_value());
    EXPECT_EQ(password_response.error(),
              PageContextWrapperError::kScreenshotError);

    PageContextWrapperCallbackResponse iframe_response =
        RunPageContextWrapperWithConfig(
            fake_web_state(), config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetSnapshot = YES;
              optimization_guide::proto::BoundingRect* box =
                  [wrapper pageContextForTesting]
                      ->mutable_annotated_page_content()
                      ->mutable_gemini_in_chrome_page_metadata()
                      ->mutable_screenshot_info()
                      ->add_iframe_info()
                      ->mutable_bounding_box();
              box->set_x(10);
              box->set_y(10);
              box->set_width(40);
              box->set_height(20);
            });
    ASSERT_FALSE(iframe_response.has_value());
    EXPECT_EQ(iframe_response.error(),
              PageContextWrapperError::kScreenshotError);
  }

  // Without redaction or iframe bounds, an unrealized scroll view scale (`0.0`)
  // still encodes the screenshot.
  fake_scroll_proxy.testZoomScale = 0.0;
  PageContextWrapperCallbackResponse unredacted_response =
      RunPageContextWrapperWithConfig(fake_web_state(), config,
                                      ^(PageContextWrapper* wrapper) {
                                        wrapper.shouldGetSnapshot = YES;
                                      });
  fake_web_state()->SetWebViewProxy(nil);
  ASSERT_TRUE(unredacted_response.has_value());
  EXPECT_TRUE(unredacted_response.value()->has_tab_screenshot());
}

// Tests that an HTTP(S) PDF WebState passes the eligibility gate when
// `allow_pdf_apc` is enabled (reaching APC extraction instead of failing with
// `kPageNotExtractableError`), and still fails with `kPageNotExtractableError`
// when disabled.
TEST_F(PageContextWrapperTest, AllowPdfApcPassesEligibilityGate) {
  ConfigureFakeNonHtmlWebState(web::kPDFMimeType,
                               GURL("https://example.com/annual_letter.pdf"));

  // Default config (`allow_pdf_apc == false`) rejects PDFs when
  // `shouldGetFullPagePDF` is NO.
  PageContextWrapperConfig default_config =
      PageContextWrapperConfigBuilder()
          .SetDefaultRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .Build();
  PageContextWrapperCallbackResponse rejected_response =
      RunPageContextWrapperWithConfig(
          fake_web_state(), default_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_FALSE(rejected_response.has_value());
  EXPECT_EQ(rejected_response.error(),
            PageContextWrapperError::kPageNotExtractableError);

  // With `allow_pdf_apc == true`, the PDF passes the eligibility gate and
  // attempts JS APC extraction (returning `kAPCError` on a `FakeWebState` with
  // no `WebFrame`s rather than `kPageNotExtractableError`).
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      fake_web_state(), PdfApcConfig(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kAPCError);
}

// Tests that `allow_pdf_apc` still rejects HTTP(S) PDFs when APC extraction is
// not requested and rejects unsupported non-PDF MIME types even when APC is
// requested.
TEST_F(PageContextWrapperTest, AllowPdfApcRequiresApcAndPdfMimeType) {
  const PageContextWrapperConfig pdf_apc_config = PdfApcConfig();

  // Requesting only a snapshot (without `shouldGetAnnotatedPageContent`) on an
  // HTTP(S) PDF must still fail the eligibility gate.
  ConfigureFakeNonHtmlWebState(web::kPDFMimeType,
                               GURL("https://example.com/annual_letter.pdf"));
  PageContextWrapperCallbackResponse snapshot_only_response =
      RunPageContextWrapperWithConfig(fake_web_state(), pdf_apc_config,
                                      ^(PageContextWrapper* wrapper) {
                                        wrapper.shouldGetSnapshot = YES;
                                      });
  ASSERT_FALSE(snapshot_only_response.has_value());
  EXPECT_EQ(snapshot_only_response.error(),
            PageContextWrapperError::kPageNotExtractableError);

  // An unsupported non-PDF MIME type must still fail the eligibility gate even
  // when `allow_pdf_apc` and `shouldGetAnnotatedPageContent` are enabled.
  ConfigureFakeNonHtmlWebState("application/zip",
                               GURL("https://example.com/archive.zip"));
  PageContextWrapperCallbackResponse zip_response =
      RunPageContextWrapperWithConfig(
          fake_web_state(), pdf_apc_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_FALSE(zip_response.has_value());
  EXPECT_EQ(zip_response.error(),
            PageContextWrapperError::kPageNotExtractableError);
}

// Tests that `allow_pdf_apc` still rejects non-HTTP(S) PDF URLs and detaches on
// protected PDF URLs.
TEST_F(PageContextWrapperTest, AllowPdfApcRespectsUrlAndProtectedGates) {
  const PageContextWrapperConfig pdf_apc_config = PdfApcConfig();

  ConfigureFakeNonHtmlWebState(web::kPDFMimeType,
                               GURL("file:///tmp/local.pdf"));
  PageContextWrapperCallbackResponse file_response =
      RunPageContextWrapperWithConfig(
          fake_web_state(), pdf_apc_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_FALSE(file_response.has_value());
  EXPECT_EQ(file_response.error(),
            PageContextWrapperError::kPageNotExtractableError);

  ConfigureFakeNonHtmlWebState(
      web::kPDFMimeType, GURL("https://protected.example.com/secret.pdf"));
  ios::provider::test::SetProtectedUrlForTesting(true);
  PageContextWrapperCallbackResponse protected_response =
      RunPageContextWrapperWithConfig(
          fake_web_state(), pdf_apc_config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_FALSE(protected_response.has_value());
  EXPECT_EQ(protected_response.error(),
            PageContextWrapperError::kForceDetachError);
}

// Tests that `allow_pdf_apc` succeeds end-to-end on a real `WKWebView` loading
// an HTTP PDF on iOS 26+, returning both populated `annotated_page_content` and
// `tab_screenshot` without raw `pdf_data`.
TEST_F(PageContextWrapperTest,
       AllowPdfApcExtractsApcAndScreenshotFromPdfWebView) {
  if (@available(iOS 26, *)) {
    NSData* pdf_data = [[[UIGraphicsPDFRenderer alloc]
        initWithBounds:CGRectMake(0, 0, 200, 200)]
        PDFDataWithActions:^(UIGraphicsPDFRendererContext* context) {
          [context beginPage];
          [@"Sample PDF content" drawAtPoint:CGPointMake(10, 10)
                              withAttributes:nil];
        }];
    std::string pdf_bytes(static_cast<const char*>(pdf_data.bytes),
                          pdf_data.length);

    test_server_.RegisterRequestHandler(base::BindRepeating(
        &net::test_server::HandlePrefixedRequest, "/sample.pdf",
        base::BindRepeating(
            [](const std::string& bytes,
               const net::test_server::HttpRequest& request)
                -> std::unique_ptr<net::test_server::HttpResponse> {
              auto response =
                  std::make_unique<net::test_server::BasicHttpResponse>();
              response->set_content_type(web::kPDFMimeType);
              response->set_content(bytes);
              return response;
            },
            std::move(pdf_bytes))));
    ASSERT_TRUE(test_server_.Start());

    const GURL pdf_url = test_server_.GetURL("/sample.pdf");
    web::test::LoadUrl(web_state(), pdf_url);
    ASSERT_TRUE(WaitForCommittedUrl(pdf_url));
    ASSERT_EQ(web_state()->GetContentsMimeType(), web::kPDFMimeType);

    web::WebFramesManager* frames_manager = web_state()->GetWebFramesManager(
        extractor_feature()->GetSupportedContentWorld());
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        TestTimeouts::action_max_timeout(), /*run_message_loop=*/true, ^bool {
          return frames_manager->GetMainWebFrame() != nullptr;
        }));

    // Default config (`allow_pdf_apc == false`) still rejects the live PDF tab.
    PageContextWrapperConfig default_config =
        PageContextWrapperConfigBuilder()
            .SetDefaultRichExtraction(true)
            .SetUseRichExtractionWithActionable(true)
            .Build();
    PageContextWrapperCallbackResponse rejected_response =
        RunPageContextWrapperWithConfig(
            web_state(), default_config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
              wrapper.shouldGetSnapshot = YES;
            });
    ASSERT_FALSE(rejected_response.has_value());
    EXPECT_EQ(rejected_response.error(),
              PageContextWrapperError::kPageNotExtractableError);

    // With `allow_pdf_apc == true`, extraction returns both APC and screenshot.
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(), PdfApcConfig(), ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
              wrapper.shouldGetSnapshot = YES;
            });
    ASSERT_TRUE(response.has_value());
    ASSERT_TRUE(response.value());
    const optimization_guide::proto::PageContext& page_context =
        *response.value();
    EXPECT_EQ(page_context.url(), pdf_url.spec());
    EXPECT_TRUE(page_context.has_annotated_page_content());
    EXPECT_TRUE(page_context.annotated_page_content().has_main_frame_data());
    EXPECT_EQ(page_context.annotated_page_content().main_frame_data().url(),
              pdf_url.spec());
    EXPECT_TRUE(page_context.annotated_page_content().has_root_node());
    ASSERT_TRUE(page_context.has_tab_screenshot());
    EXPECT_FALSE(page_context.tab_screenshot().empty());
    EXPECT_FALSE(page_context.has_pdf_data());
  } else {
    // Prior to iOS 26, `WKWebView` does not expose a main `WebFrame` for PDFs.
    // TODO(crbug.com/600174435): Support PDF APC extraction on iOS 18.
    GTEST_SKIP() << "WKWebView PDF main WebFrame requires iOS 26+.";
  }
}

// Fixture configuring `IdentityManager` on `TestProfileIOS` to test native
// meta-tag eligibility and signed-in account-email forwarding in
// `PageContextWrapper`.
class PageContextWrapperEligibilityTest : public PageContextWrapperTest {
 protected:
  void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) override {
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
  }

  void SignInPrimaryAccount(const std::string& email) {
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(profile_.get()), email,
        signin::ConsentLevel::kSignin);
  }

  // Configures the test provider to request `test-acct` and reject any frame
  // whose metadata is unavailable (`std::nullopt`) or carrying a `test-acct`
  // value differing case-insensitively from `account_email`, while recording
  // `observed_urls` and `observed_emails`.
  void ConfigureAccountMatchEligibility(
      std::vector<GURL>* observed_urls = nullptr,
      std::vector<std::string>* observed_emails = nullptr) {
    ios::provider::test::SetPageContextEligibilityMetaTagNamesForTesting(
        {"test-acct"});
    ios::provider::test::SetPageContextEligibilityCallbackForTesting(
        base::BindRepeating(
            [](std::vector<GURL>* urls, std::vector<std::string>* emails,
               const GURL& url,
               std::optional<
                   base::span<const ios::provider::PageContextMetaTag>> tags,
               std::string_view account_email) {
              if (urls) {
                urls->push_back(url);
              }
              if (emails) {
                emails->push_back(std::string(account_email));
              }
              if (!tags.has_value()) {
                return false;
              }
              for (const auto& tag : *tags) {
                if (tag.name == "test-acct" &&
                    !base::EqualsCaseInsensitiveASCII(tag.content,
                                                      account_email)) {
                  return false;
                }
              }
              return true;
            },
            observed_urls, observed_emails));
  }
};

// Tests that an ineligible meta tag detaches with `kForceDetachError` across
// InnerText, Light APC, Rich APC, Snapshot-only, PDF-only, and 0-field modes
// while passing the signed-in primary account email to the eligibility hook.
TEST_F(PageContextWrapperEligibilityTest,
       DetachesOnIneligibleMetaTagAcrossAllModes) {
  page_helper_->StartAllServers();
  SignInPrimaryAccount("alice@gmail.com");
  std::vector<GURL> observed_urls;
  std::vector<std::string> observed_emails;
  ConfigureAccountMatchEligibility(&observed_urls, &observed_emails);

  const GURL page_url = test_server_.GetURL(kMainPagePath);
  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head><title>Doc</title>"
      @"<meta name=\"test-acct\" content=\"alice@enterprise.example\">"
      @"</head><body><p>Secret workspace text</p></body></html>",
      page_url, web_state());

  // InnerText only.
  PageContextWrapperCallbackResponse inner_text_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetInnerText = YES;
      });
  ASSERT_FALSE(inner_text_response.has_value());
  EXPECT_EQ(inner_text_response.error(),
            PageContextWrapperError::kForceDetachError);

  // Light APC.
  PageContextWrapperCallbackResponse light_apc_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_FALSE(light_apc_response.has_value());
  EXPECT_EQ(light_apc_response.error(),
            PageContextWrapperError::kForceDetachError);

  // Rich APC.
  PageContextWrapperCallbackResponse rich_apc_response =
      RunPageContextWrapperWithConfig(
          web_state(),
          PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build(),
          ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_FALSE(rich_apc_response.has_value());
  EXPECT_EQ(rich_apc_response.error(),
            PageContextWrapperError::kForceDetachError);

  // Snapshot-only.
  PageContextWrapperCallbackResponse snapshot_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });
  ASSERT_FALSE(snapshot_response.has_value());
  EXPECT_EQ(snapshot_response.error(),
            PageContextWrapperError::kForceDetachError);

  // PDF-only.
  PageContextWrapperCallbackResponse pdf_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetFullPagePDF = YES;
      });
  ASSERT_FALSE(pdf_response.has_value());
  EXPECT_EQ(pdf_response.error(), PageContextWrapperError::kForceDetachError);

  // 0-field metadata-only.
  PageContextWrapperCallbackResponse no_field_response =
      RunPageContextWrapper(web_state(), nil);
  ASSERT_FALSE(no_field_response.has_value());
  EXPECT_EQ(no_field_response.error(),
            PageContextWrapperError::kForceDetachError);

  ASSERT_EQ(observed_urls.size(), 6u);
  ASSERT_EQ(observed_emails.size(), 6u);
  for (size_t i = 0; i < 6; ++i) {
    EXPECT_EQ(observed_urls[i], page_url);
    EXPECT_EQ(observed_emails[i], "alice@gmail.com");
  }
}

// Tests that matching account email (case-insensitively) allows extraction.
TEST_F(PageContextWrapperEligibilityTest,
       ExtractsWhenMetaTagMatchesPrimaryAccountCaseInsensitively) {
  page_helper_->StartAllServers();
  SignInPrimaryAccount("alice@enterprise.example");
  ConfigureAccountMatchEligibility();

  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head><title>Doc</title>"
      @"<meta name=\"test-acct\" content=\"Alice@Enterprise.Example\">"
      @"</head><body><p>Allowed text</p></body></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(),
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build(),
      ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());
  EXPECT_TRUE(response.value()->has_annotated_page_content());
}

// Tests that a cross-site iframe excluded by `include_same_site_only` still
// detaches via `CheckShouldDetach` when its meta tags fail eligibility.
TEST_F(PageContextWrapperEligibilityTest,
       IncludeSameSiteOnlyDetachesOnCrossSiteIframeIneligibleMetaTag) {
  SignInPrimaryAccount("alice@gmail.com");
  ConfigureAccountMatchEligibility();

  auto page_structure =
      HtmlPage("Main", Paragraph("Main"),
               Iframe(TestOrigin::kCrossB,
                      HtmlPage("CrossSite",
                               RawHtml("<meta name=\"test-acct\" "
                                       "content=\"alice@enterprise.example\">"),
                               Paragraph("CrossSite")),
                      "cross_site"));
  std::string main_html = page_helper_->Build(page_structure);
  GURL cross_site_url = page_helper_->GetUrlForId("cross_site");
  GURL resolved_cross_site_url =
      xorigin_test_server_b_.GetURL("localhost", cross_site_url.path());
  base::ReplaceSubstringsAfterOffset(&main_html, 0, cross_site_url.spec(),
                                     resolved_cross_site_url.spec());

  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = extractor_feature()->GetWebFramesManager(web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
          if (frame && !frame->IsMainFrame() &&
              frame->GetSecurityOrigin().host() == "localhost") {
            return true;
          }
        }
        return false;
      }));

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .SetIncludeSameSiteOnly(true)
                                        .SetUseRichExtraction(true)
                                        .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that an `about:blank` iframe inside open Shadow DOM carrying an
// ineligible meta tag triggers detachment.
TEST_F(PageContextWrapperEligibilityTest,
       DetachesOnOpenShadowDomAboutBlankIframeIneligibleMetaTag) {
  page_helper_->StartAllServers();
  SignInPrimaryAccount("alice@gmail.com");
  ConfigureAccountMatchEligibility();

  web::test::LoadHtml(@"<!DOCTYPE html><html><head><title>Main</title></head>"
                      @"<body><p>Hello</p></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript(R"(
      const host = document.createElement('div');
      document.body.appendChild(host);
      const shadow = host.attachShadow({mode: 'open'});
      const iframe = document.createElement('iframe');
      iframe.src = 'about:blank';
      shadow.appendChild(iframe);
      const meta = iframe.contentDocument.createElement('meta');
      meta.setAttribute('name', 'test-acct');
      meta.setAttribute('content', 'alice@enterprise.example');
      iframe.contentDocument.head.appendChild(meta);
      true;
  )");

  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(),
      PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build(),
      ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that a non-top-most same-origin iframe (`eligibilityMetaTagsOnly`)
// inside a closed shadow root (unreachable from the main-frame walk) detaches
// when ineligible and does not corrupt Light or Rich APC when eligible.
TEST_F(PageContextWrapperEligibilityTest,
       HandlesNonTopMostSameOriginIframeMetaTags) {
  SignInPrimaryAccount("alice@gmail.com");
  ConfigureAccountMatchEligibility();

  // Register `same_child` with the test server without exposing it in the
  // light DOM so the main-frame DOM walk cannot mask the child-frame path.
  // Keep `child_structure` alive for the test body because `page_helper_`
  // binds `base::Unretained` child component pointers into `test_server_`.
  auto child_structure = HtmlPage(
      "Unused", Iframe(TestOrigin::kMain,
                       HtmlPage("SameOriginChild", Paragraph("Child text")),
                       "same_child"));
  page_helper_->Build(child_structure);
  const GURL child_url = page_helper_->GetUrlForId("same_child");

  const std::string main_html = base::StringPrintf(
      "<!DOCTYPE html><html><head><title>Main</title></head>"
      "<body><p>Main text</p><div id=\"closed-host\"></div>"
      "<script>"
      "const closed = "
      "document.getElementById('closed-host').attachShadow({mode: 'closed'});"
      "const iframe = document.createElement('iframe');"
      "iframe.src = '%s';"
      "closed.appendChild(iframe);"
      "</script></body></html>",
      child_url.spec().c_str());
  web::test::LoadHtml(base::SysUTF8ToNSString(main_html),
                      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = extractor_feature()->GetWebFramesManager(web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
          if (frame && !frame->IsMainFrame() && frame->GetUrl() == child_url) {
            return true;
          }
        }
        return false;
      }));

  web::WebFrame* child_frame = nullptr;
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame && !frame->IsMainFrame()) {
      child_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(child_frame);

  // When the non-top-most same-origin iframe has no matching meta tags, it must
  // still report an empty span rather than `std::nullopt` so fail-closed
  // providers do not falsely detach.
  PageContextWrapperCallbackResponse empty_child_response =
      RunPageContextWrapperWithConfig(
          web_state(),
          PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build(),
          ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(empty_child_response.has_value());
  EXPECT_TRUE(empty_child_response.value()->has_annotated_page_content());

  // Eligible tag in non-top-most same-origin iframe must not corrupt APC or
  // append a child node in Light mode.
  base::test::TestFuture<const base::Value*> matching_future;
  ASSERT_TRUE(child_frame->ExecuteJavaScript(
      u"(() => {"
      u"  const m = document.createElement('meta');"
      u"  m.id = 'acct';"
      u"  m.name = 'test-acct';"
      u"  m.content = 'alice@gmail.com';"
      u"  document.head.appendChild(m);"
      u"  return true;"
      u"})();",
      matching_future.GetCallback()));
  ASSERT_TRUE(matching_future.Wait());

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    PageContextWrapperCallbackResponse ok_response =
        RunPageContextWrapperWithConfig(
            web_state(),
            PageContextWrapperConfigBuilder()
                .SetUseRichExtraction(use_rich_extraction)
                .Build(),
            ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
            });
    ASSERT_TRUE(ok_response.has_value());
    EXPECT_TRUE(ok_response.value()->has_annotated_page_content());
    if (!use_rich_extraction) {
      const auto& children = ok_response.value()
                                 ->annotated_page_content()
                                 .root_node()
                                 .children_nodes();
      ASSERT_EQ(children.size(), 1);
      EXPECT_EQ(children.Get(0).content_attributes().attribute_type(),
                optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
    }
  }

  // Ineligible tag in non-top-most same-origin iframe must detach.
  base::test::TestFuture<const base::Value*> mismatch_future;
  ASSERT_TRUE(child_frame->ExecuteJavaScript(
      u"document.getElementById('acct').content = 'alice@enterprise.example';"
      u"true;",
      mismatch_future.GetCallback()));
  ASSERT_TRUE(mismatch_future.Wait());

  PageContextWrapperCallbackResponse detached_response =
      RunPageContextWrapperWithConfig(
          web_state(),
          PageContextWrapperConfigBuilder().SetUseRichExtraction(true).Build(),
          ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_FALSE(detached_response.has_value());
  EXPECT_EQ(detached_response.error(),
            PageContextWrapperError::kForceDetachError);
}

// Tests that a body-less HTML document carrying an ineligible meta tag in
// `<head>` still enforces eligibility in Light and Rich APC modes.
TEST_F(PageContextWrapperEligibilityTest,
       DetachesOnBodylessDocumentInLightAndRichModes) {
  page_helper_->StartAllServers();
  SignInPrimaryAccount("alice@gmail.com");
  ConfigureAccountMatchEligibility();

  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head>"
      @"<meta name=\"test-acct\" content=\"alice@enterprise.example\">"
      @"</head></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript("document.body?.remove(); true;");

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(),
            PageContextWrapperConfigBuilder()
                .SetUseRichExtraction(use_rich_extraction)
                .Build(),
            ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
            });
    ASSERT_FALSE(response.has_value());
    EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  }
}

// Tests that an eligible body-less HTML document (`eligibilityMetaTagsOnly`)
// fails with `kAPCError` rather than crashing or spuriously detaching with
// `kForceDetachError`.
TEST_F(PageContextWrapperEligibilityTest,
       EligibleBodylessDocumentDoesNotForceDetach) {
  page_helper_->StartAllServers();
  SignInPrimaryAccount("alice@enterprise.example");
  ConfigureAccountMatchEligibility();

  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head>"
      @"<meta name=\"test-acct\" content=\"alice@enterprise.example\">"
      @"</head></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  CallJavascript("document.body?.remove(); true;");

  for (bool use_rich_extraction : {false, true}) {
    SCOPED_TRACE(use_rich_extraction);
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(),
            PageContextWrapperConfigBuilder()
                .SetUseRichExtraction(use_rich_extraction)
                .Build(),
            ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
            });
    ASSERT_FALSE(response.has_value());
    EXPECT_EQ(response.error(), PageContextWrapperError::kAPCError);
  }
}

// Tests that a signed-out profile passes an empty `account_email` to
// `IsPageContextEligible` and detaches when an account tag is present.
TEST_F(PageContextWrapperEligibilityTest,
       SignedOutProfilePassesEmptyEmailAndDetaches) {
  page_helper_->StartAllServers();
  std::vector<std::string> observed_emails;
  ConfigureAccountMatchEligibility(/*observed_urls=*/nullptr, &observed_emails);

  web::test::LoadHtml(
      @"<!DOCTYPE html><html><head><title>Doc</title>"
      @"<meta name=\"test-acct\" content=\"alice@enterprise.example\">"
      @"</head><body><p>Hello</p></body></html>",
      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  ASSERT_EQ(observed_emails.size(), 1u);
  EXPECT_EQ(observed_emails[0], "");
}

// Tests that when `CheckShouldDetach` returns `std::nullopt` (e.g., JS
// execution failed or cannot run), `PageContextWrapper` passes `std::nullopt`
// for `meta_tags` so URL-level and fail-closed providers detach with
// `kForceDetachError`.
TEST_F(PageContextWrapperEligibilityTest,
       DetachesWhenDetachCheckReturnsNulloptOnIneligibleUrl) {
  web::test::OverrideJavaScriptFeatures(profile_.get(), {extractor_feature()});
  const GURL blocked_url("https://blocked.example/secret");
  fake_web_state()->SetBrowserState(profile_.get());
  fake_web_state()->SetCurrentURL(blocked_url);
  fake_web_state()->SetVisibleURL(blocked_url);
  SetCachedSnapshot(UIImageWithSizeAndSolidColor({1, 1}, UIColor.blackColor));

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(blocked_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(blocked_url);
  // No JS result registered for `pageContextExtractor.checkShouldDetach`, so
  // `CheckShouldDetach` invokes its callback with `std::nullopt`.
  static_cast<web::FakeWebFramesManager*>(
      fake_web_state()->GetWebFramesManager(
          extractor_feature()->GetSupportedContentWorld()))
      ->AddWebFrame(std::move(main_frame));

  std::vector<GURL> observed_urls;
  std::vector<bool> observed_has_tags;
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](std::vector<GURL>* urls, std::vector<bool>* has_tags,
             const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) {
            urls->push_back(url);
            has_tags->push_back(tags.has_value());
            return tags.has_value();
          },
          &observed_urls, &observed_has_tags));

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  EXPECT_EQ(observed_urls, std::vector<GURL>{blocked_url});
  EXPECT_EQ(observed_has_tags, std::vector<bool>{false});
}

// Tests that a frameless page (e.g., PDF/image in Snapshot mode with no
// WebFrames) passes `std::nullopt` for `meta_tags` so URL-level and
// fail-closed providers enforce eligibility.
TEST_F(PageContextWrapperEligibilityTest,
       DetachesWhenFramelessPageHasIneligibleUrl) {
  web::test::OverrideJavaScriptFeatures(profile_.get(), {extractor_feature()});
  const GURL blocked_url("https://blocked.example/document.pdf");
  fake_web_state()->SetBrowserState(profile_.get());
  fake_web_state()->SetCurrentURL(blocked_url);
  fake_web_state()->SetVisibleURL(blocked_url);
  SetCachedSnapshot(UIImageWithSizeAndSolidColor({1, 1}, UIColor.blackColor));

  std::vector<GURL> observed_urls;
  std::vector<bool> observed_has_tags;
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](std::vector<GURL>* urls, std::vector<bool>* has_tags,
             const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) {
            urls->push_back(url);
            has_tags->push_back(tags.has_value());
            return url.GetHost() != "blocked.example";
          },
          &observed_urls, &observed_has_tags));

  PageContextWrapperCallbackResponse response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  EXPECT_EQ(observed_urls, std::vector<GURL>{blocked_url});
  EXPECT_EQ(observed_has_tags, std::vector<bool>{false});

  // A provider that fails closed whenever `meta_tags` is `std::nullopt` also
  // detaches a frameless page on any host it gates on metadata.
  observed_urls.clear();
  observed_has_tags.clear();
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](std::vector<GURL>* urls, std::vector<bool>* has_tags,
             const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) {
            urls->push_back(url);
            has_tags->push_back(tags.has_value());
            return tags.has_value();
          },
          &observed_urls, &observed_has_tags));

  PageContextWrapperCallbackResponse fail_closed_response =
      RunPageContextWrapper(fake_web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetSnapshot = YES;
      });
  ASSERT_FALSE(fail_closed_response.has_value());
  EXPECT_EQ(fail_closed_response.error(),
            PageContextWrapperError::kForceDetachError);
  EXPECT_EQ(observed_urls, std::vector<GURL>{blocked_url});
  EXPECT_EQ(observed_has_tags, std::vector<bool>{false});
}

// Tests that if a new uninspected frame requiring metadata appears while
// extraction is in flight, completion re-check passes `std::nullopt` for that
// frame and detaches fail-closed providers with `kForceDetachError`.
TEST_F(PageContextWrapperEligibilityTest,
       DetachesWhenNewUninspectedFrameAppearsBeforeCompletion) {
  web::test::OverrideJavaScriptFeatures(profile_.get(), {extractor_feature()});
  const GURL main_url("https://example.com/");
  const GURL uninspected_child_url("https://metadata-required.example/child");
  fake_web_state()->SetBrowserState(profile_.get());
  fake_web_state()->SetCurrentURL(main_url);
  fake_web_state()->SetVisibleURL(main_url);
  fake_web_state()->WasShown();

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  base::Value detach_result(
      base::DictValue().Set("shouldDetachPageContext", false));
  main_frame->AddJsResultForFunctionCall(
      &detach_result, "pageContextExtractor.checkShouldDetach");
  auto* frames_manager = static_cast<web::FakeWebFramesManager*>(
      fake_web_state()->GetWebFramesManager(
          extractor_feature()->GetSupportedContentWorld()));
  frames_manager->AddWebFrame(std::move(main_frame));

  bool main_inspected = false;
  base::RunLoop main_detach_run_loop;
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](bool* inspected, base::RepeatingClosure quit_closure,
             const GURL& target_main_url, const GURL& target_child_url,
             const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) {
            if (url == target_main_url) {
              *inspected = true;
              quit_closure.Run();
            }
            if (url == target_child_url && !tags.has_value()) {
              return false;
            }
            return true;
          },
          &main_inspected, main_detach_run_loop.QuitClosure(), main_url,
          uninspected_child_url));

  base::test::TestFuture<PageContextWrapperCallbackResponse> future;
  SnapshotHoldingPageContextWrapper* wrapper =
      [[SnapshotHoldingPageContextWrapper alloc]
            initWithWebState:fake_web_state()
          completionCallback:future.GetCallback()];
  wrapper.shouldGetSnapshot = YES;

  [wrapper populatePageContextFieldsAsyncWithTimeout:kNeverTimeOut];
  ASSERT_TRUE(wrapper.snapshotHeld);
  // Wait for the main frame's `checkShouldDetach` callback before adding the
  // uninspected child frame.
  main_detach_run_loop.Run();
  ASSERT_TRUE(main_inspected);

  auto child_frame = web::FakeWebFrame::Create(
      web::kChildFakeFrameId, /*is_main_frame=*/false, uninspected_child_url);
  child_frame->set_browser_state(profile_.get());
  child_frame->set_url(uninspected_child_url);
  frames_manager->AddWebFrame(std::move(child_frame));

  [wrapper releaseHeldSnapshot];

  PageContextWrapperCallbackResponse response = future.Take();
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
}

// Tests that rich APC extraction fails with `kAPCError` and skips size metrics
// when main-frame JS extraction returns null (missing `document.body`).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_MissingMainFrameBody_RichFailsWithAPCError) {
  std::unique_ptr<HtmlComponent> page_structure =
      HtmlPage("MissingBody", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());
  CallJavascript("document.body.remove();");

  base::HistogramTester histogram_tester;
  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetDefaultRichExtraction(true).Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });

  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kAPCError);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.Failure.Rich.Latency", 1);
  histogram_tester.ExpectTotalCount("IOS.PageContext.Overall.Failure.Latency",
                                    1);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.Rich.ByteSize", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.Rich.HighRangeSizeInKB", 0);
}

// Tests that both innerText-only and light APC extraction fail when main-frame
// JS extraction returns null (missing `document.body`).
TEST_F(PageContextWrapperTest,
       PopulatePageContext_MissingMainFrameBody_InnerTextAndLightAPCFail) {
  std::unique_ptr<HtmlComponent> page_structure =
      HtmlPage("MissingBody", Paragraph("Hello"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());
  CallJavascript("document.body.remove();");

  {
    base::HistogramTester histogram_tester;
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
          wrapper.shouldGetInnerText = YES;
        });
    ASSERT_FALSE(response.has_value());
    EXPECT_EQ(response.error(), PageContextWrapperError::kInnerTextError);
    histogram_tester.ExpectTotalCount(
        "IOS.PageContext.InnerText.Failure.Latency", 1);
  }

  {
    base::HistogramTester histogram_tester;
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
          wrapper.shouldGetAnnotatedPageContent = YES;
        });
    ASSERT_FALSE(response.has_value());
    EXPECT_EQ(response.error(), PageContextWrapperError::kAPCError);
    histogram_tester.ExpectTotalCount(
        "IOS.PageContext.AnnotatedPageContent.Failure.InnerTextOnly.Latency",
        1);
  }

  {
    base::HistogramTester histogram_tester;
    PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                          .SetDefaultRichExtraction(true)
                                          .Build();
    PageContextWrapperCallbackResponse response =
        RunPageContextWrapperWithConfig(
            web_state(), config, ^(PageContextWrapper* wrapper) {
              wrapper.shouldGetAnnotatedPageContent = YES;
              wrapper.shouldGetInnerText = YES;
            });
    ASSERT_FALSE(response.has_value());
    EXPECT_EQ(response.error(), PageContextWrapperError::kAPCError);
    histogram_tester.ExpectTotalCount(
        "IOS.PageContext.AnnotatedPageContent.Failure.Rich.Latency", 1);
    histogram_tester.ExpectTotalCount(
        "IOS.PageContext.InnerText.Failure.Latency", 1);
  }
}

// Tests that a valid empty HTML body still succeeds in rich APC and innerText
// modes.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_EmptyBodyHtml_StillSucceeds) {
  std::unique_ptr<HtmlComponent> page_structure =
      HtmlPage("EmptyBody", RawHtml(""));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetDefaultRichExtraction(true).Build();
  PageContextWrapperCallbackResponse rich_response =
      RunPageContextWrapperWithConfig(
          web_state(), config, ^(PageContextWrapper* wrapper) {
            wrapper.shouldGetAnnotatedPageContent = YES;
          });
  ASSERT_TRUE(rich_response.has_value());
  EXPECT_TRUE(
      rich_response.value()->annotated_page_content().has_main_frame_data());

  PageContextWrapperCallbackResponse inner_text_response =
      RunPageContextWrapper(web_state(), ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetInnerText = YES;
      });
  EXPECT_TRUE(inner_text_response.has_value());
}

// Tests that a sub-frame returning null (missing `document.body`) does not fail
// extraction when the main frame succeeds.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_SubframeMissingBody_MainFrameStillSucceeds) {
  std::unique_ptr<HtmlComponent> page_structure = HtmlPage(
      "MainWithEmptySubframe", Paragraph("MainBodyText"),
      Iframe(TestOrigin::kCrossB,
             HtmlPage("Child",
                      RawHtml("<script>document.body.remove();</script>")),
             "child_frame"));
  web::test::LoadHtml(
      base::SysUTF8ToNSString(page_helper_->Build(page_structure)),
      test_server_.GetURL(kMainPagePath), web_state());

  auto* frames_manager = extractor_feature()->GetWebFramesManager(web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
          if (frame && !frame->IsMainFrame()) {
            return true;
          }
        }
        return false;
      }));

  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .SetUseRichExtraction(true)
                                        .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_TRUE(response.has_value());
  EXPECT_TRUE(response.value()->annotated_page_content().has_main_frame_data());
  std::vector<std::string> texts;
  AppendAnnotatedText(response.value()->annotated_page_content().root_node(),
                      texts);
  EXPECT_THAT(texts, testing::Contains("MainBodyText"));
}

// Tests that a subframe JS force-detach still yields `kForceDetachError` and
// does not overwrite `PageProtected` metrics with `Failure` when the main frame
// lacks `document.body`.
TEST_F(PageContextWrapperTest,
       PopulatePageContext_MissingMainFrameBody_ForceDetachPrecedence) {
  std::unique_ptr<HtmlComponent> page_structure =
      HtmlPage("MissingBody", Paragraph("Hello"),
               Iframe(TestOrigin::kCrossB,
                      HtmlPage("Child", Paragraph("Child")), "child_frame"));
  page_helper_->Build(page_structure);
  GURL child_url = page_helper_->GetUrlForId("child_frame");
  ASSERT_TRUE(child_url.is_valid());
  web::test::LoadHtml(@"<html><body></body></html>",
                      test_server_.GetURL(kMainPagePath), web_state());
  // Remove `document.body` before attaching the iframe to `documentElement` so
  // the subframe stays alive while the main frame lacks `document.body`.
  CallJavascript(
      base::StringPrintf("document.body.remove();"
                         "const f = document.createElement('iframe');"
                         "f.src = '%s';"
                         "document.documentElement.appendChild(f);"
                         "true;",
                         child_url.spec().c_str()));
  ASSERT_TRUE([CallJavascript("document.body === null;") boolValue]);

  auto* frames_manager = extractor_feature()->GetWebFramesManager(web_state());
  web::WebFrame* child_frame = nullptr;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
          if (frame && !frame->IsMainFrame()) {
            return true;
          }
        }
        return false;
      }));
  for (web::WebFrame* frame : frames_manager->GetAllWebFrames()) {
    if (frame && !frame->IsMainFrame()) {
      child_frame = frame;
      break;
    }
  }
  ASSERT_TRUE(child_frame);

  base::test::TestFuture<const base::Value*> js_future;
  ASSERT_TRUE(child_frame->ExecuteJavaScript(
      u"window.__gCrWeb = window.__gCrWeb || {}; "
      u"window.__gCrWeb.pageContext = {shouldDetach: true}; true;",
      js_future.GetCallback()));
  ASSERT_TRUE(js_future.Wait());

  base::HistogramTester histogram_tester;
  PageContextWrapperConfig config = PageContextWrapperConfigBuilder()
                                        .SetGraftCrossOriginFrameContent(true)
                                        .SetUseRichExtraction(true)
                                        .Build();
  PageContextWrapperCallbackResponse response = RunPageContextWrapperWithConfig(
      web_state(), config, ^(PageContextWrapper* wrapper) {
        wrapper.shouldGetAnnotatedPageContent = YES;
      });
  ASSERT_FALSE(response.has_value());
  EXPECT_EQ(response.error(), PageContextWrapperError::kForceDetachError);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.PageProtected.Rich.Latency", 1);
  histogram_tester.ExpectTotalCount(
      "IOS.PageContext.AnnotatedPageContent.Failure.Rich.Latency", 0);
}
