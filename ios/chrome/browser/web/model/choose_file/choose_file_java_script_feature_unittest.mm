// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/choose_file/choose_file_java_script_feature.h"

#import <limits>
#import <utility>

#import "base/functional/callback.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_event.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/test/web_view_interaction_test_util.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {
// A page template that contains a file input in different states.
const char kPageHtml[] =
    "<html><body>"
    "<input type=\"file\" id=\"choose_file\" "
    "ACCEPT_PLACEHOLDER MULTIPLE_PLACEHOLDER WEBKITDIRECTORY_PLACEHOLDER "
    "CAPTURE_PLACEHOLDER/>"
    "<script>"
    "const input = document.getElementById(\"choose_file\");"
    "SET_FILE_PLACEHOLDER"
    "</script>"
    "</body></html>";

// A page template that contains a button which, when clicked, creates a file
// input in different states and calls `click()` on it.
const char kPageHtmlForSimulatedClick[] =
    "<html><body>"
    "<button id=\"choose_file\" onclick=\"createInput()\"/>Choose file</button>"
    "<script>"
    "function createInput() {"
    "  const input = document.createElement('input');"
    "  input.type = 'file';"
    "  ACCEPT_PLACEHOLDER"
    "  MULTIPLE_PLACEHOLDER"
    "  WEBKITDIRECTORY_PLACEHOLDER"
    "  CAPTURE_PLACEHOLDER"
    "  SET_FILE_PLACEHOLDER"
    "  input.click();"
    "}"
    "</script>"
    "</body></html>";

// A script that adds a dummy file to the input.
const char kSetFileScript[] = "f = new File([], \"bar\");"
                              "dt = new DataTransfer();"
                              "dt.items.add(f);"
                              "input.files = dt.files;";

// A page with t normal (not file) button.
const char kPageHtmlWithButton[] = "<html><body>"
                                   "<input type=\"button\" id=\"button\"/>"
                                   "</body></html>";

// A `FakeWebClient` that intercepts file open panels and cancels them
// immediately so WebKit does not spawn `WKFileUploadPanel` and out-of-process
// `DocumentManager` XPC during unit tests.
class ChooseFileFakeWebClient : public web::FakeWebClient {
 public:
  bool CanRunOpenPanel(web::WebState* web_state) const override
      API_AVAILABLE(ios(18.4)) {
    return true;
  }

  void RunOpenPanel(web::WebState* web_state,
                    WKOpenPanelParameters* parameters,
                    const url::Origin& frame_origin,
                    bool is_main_frame,
                    base::OnceCallback<void(NSArray<NSURL*>*)> completion)
      const override API_AVAILABLE(ios(18.4)) {
    std::move(completion).Run(nil);
  }
};
}  // namespace

struct FeatureParam {
  bool test_simulated_click;
};

// Tests metrics are logged when tapping choose file input.
class ChooseFileJavaScriptFeatureTest
    : public testing::WithParamInterface<FeatureParam>,
      public PlatformTest {
 protected:
  ChooseFileJavaScriptFeatureTest()
      : web_client_(std::make_unique<ChooseFileFakeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();

    profile_ = TestProfileIOS::Builder().Build();

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);

    ChooseFileTabHelper::CreateForWebState(web_state_.get());
    java_script_feature_ = std::make_unique<ChooseFileJavaScriptFeature>();
    GetWebClient()->SetJavaScriptFeatures({java_script_feature_.get()});
  }

  web::FakeWebClient* GetWebClient() {
    return static_cast<web::FakeWebClient*>(web_client_.Get());
  }

  web::WebState* web_state() { return web_state_.get(); }

  void LoadHtml(bool has_multiple,
                bool has_accept,
                NSString* accept_value,
                BOOL already_has_file,
                bool has_webkitdirectory,
                NSString* capture_value = nil) {
    NSString* html = GetParam().test_simulated_click
                         ? @(kPageHtmlForSimulatedClick)
                         : @(kPageHtml);
    if (has_multiple) {
      NSString* replacement = GetParam().test_simulated_click
                                  ? @"input.setAttribute('multiple', true);"
                                  : @"multiple";
      html = [html stringByReplacingOccurrencesOfString:@"MULTIPLE_PLACEHOLDER"
                                             withString:replacement];
    } else {
      html = [html stringByReplacingOccurrencesOfString:@"MULTIPLE_PLACEHOLDER"
                                             withString:@""];
    }
    if (has_webkitdirectory) {
      NSString* replacement =
          GetParam().test_simulated_click
              ? @"input.setAttribute('webkitdirectory', true);"
              : @"webkitdirectory";
      html = [html
          stringByReplacingOccurrencesOfString:@"WEBKITDIRECTORY_PLACEHOLDER"
                                    withString:replacement];
    } else {
      html = [html
          stringByReplacingOccurrencesOfString:@"WEBKITDIRECTORY_PLACEHOLDER"
                                    withString:@""];
    }
    if (has_accept) {
      NSString* replacement_template =
          GetParam().test_simulated_click
              ? @"input.setAttribute('accept', '%@');"
              : @"accept=\"%@\"";
      html = [html
          stringByReplacingOccurrencesOfString:@"ACCEPT_PLACEHOLDER"
                                    withString:[NSString
                                                   stringWithFormat:
                                                       replacement_template,
                                                       accept_value]];

    } else {
      html = [html stringByReplacingOccurrencesOfString:@"ACCEPT_PLACEHOLDER"
                                             withString:@""];
    }
    if (capture_value) {
      NSString* replacement_template =
          GetParam().test_simulated_click
              ? @"input.setAttribute('capture', '%@');"
              : @"capture=\"%@\"";
      html = [html
          stringByReplacingOccurrencesOfString:@"CAPTURE_PLACEHOLDER"
                                    withString:[NSString
                                                   stringWithFormat:
                                                       replacement_template,
                                                       capture_value]];
    } else {
      html = [html stringByReplacingOccurrencesOfString:@"CAPTURE_PLACEHOLDER"
                                             withString:@""];
    }
    if (already_has_file) {
      html = [html stringByReplacingOccurrencesOfString:@"SET_FILE_PLACEHOLDER"
                                             withString:base::SysUTF8ToNSString(
                                                            kSetFileScript)];
    } else {
      html = [html stringByReplacingOccurrencesOfString:@"SET_FILE_PLACEHOLDER"
                                             withString:@""];
    }
    web::test::LoadHtml(html, web_state());
  }

  std::optional<ChooseFileEvent> ResetLastChooseFileEvent() {
    ChooseFileTabHelper* tab_helper =
        ChooseFileTabHelper::FromWebState(web_state());
    return tab_helper ? tab_helper->ResetLastChooseFileEvent() : std::nullopt;
  }

  // Triggers a direct composed click or `input.click()` (per `GetParam()`) on
  // the element returned by `target_expression` and verifies that a single PDF
  // `ChooseFileEvent` is recorded.
  void TriggerClickAndExpectPdfEvent(NSString* target_expression) {
    base::HistogramTester histogram_tester;
    NSString* action =
        GetParam().test_simulated_click
            ? @"input.click();"
            : @"input.dispatchEvent("
              @"new PointerEvent('click', {bubbles: true, composed: true}));";
    NSString* script =
        [NSString stringWithFormat:@"(() => { const input = %@; %@ })();",
                                   target_expression, action];
    web::test::ExecuteJavaScriptForFeature(web_state(), script,
                                           java_script_feature_.get());
    histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);
    const std::optional<ChooseFileEvent> event = ResetLastChooseFileEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(std::vector<std::string>{"application/pdf"},
              event->accept_mime_types);
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ChooseFileJavaScriptFeature> java_script_feature_;
  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;
};

// Tests that metrics are logged with correct bucket when tapping on an input
// file. One case for each bucket.
TEST_P(ChooseFileJavaScriptFeatureTest, TestMetricsLogging) {
  // See definitions of ChooseFileAccept enum in
  // choose_file_javascript_feature.mm for the order and values.
  NSArray* accept_attributes = @[
    @"", @".pdf,.jpg", @".invalid", @".jpg", @".avi", @".mp3", @".zip", @".pdf",
    @".doc", @".pkpass"
  ];
  NSArray* bool_attributes = @[ @NO, @YES ];

  for (int accept_index = 0; accept_index < 9; accept_index++) {
    for (int multiple_index = 0; multiple_index < 2; multiple_index++) {
      for (int has_file_index = 0; has_file_index < 2; has_file_index++) {
        for (int webkitdirectory_index = 0; webkitdirectory_index < 2;
             webkitdirectory_index++) {
          base::HistogramTester histogram_tester;
          LoadHtml([bool_attributes[multiple_index] boolValue], true,
                   accept_attributes[accept_index],
                   [bool_attributes[has_file_index] boolValue],
                   [bool_attributes[webkitdirectory_index] boolValue]);
          ASSERT_TRUE(
              web::test::TapWebViewElementWithId(web_state(), "choose_file"));
          histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);
          histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                             2 * accept_index + multiple_index,
                                             1);
          histogram_tester.ExpectTotalCount("IOS.Web.FileInput.ContentState",
                                            1);
          histogram_tester.ExpectBucketCount(
              "IOS.Web.FileInput.ContentState",
              2 * multiple_index + has_file_index, 1);
        }
      }
    }
  }
}

// Extra test cases for metrics logging that test corner cases.
TEST_P(ChooseFileJavaScriptFeatureTest, TestMetricsLoggingExtra) {
  base::HistogramTester histogram_tester;
  int total_count = 0;
  // No accept, no multiple
  LoadHtml(false, false, @"", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kNoAccept*/ 0, 1);

  // No accept, multiple
  LoadHtml(true, false, @"", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kNoAcceptMultiple*/ 1, 1);

  // Multiple empty
  LoadHtml(false, true, @",,,  ,  ,", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kNoAccept*/ 0, 2);

  // Image extension with a dot
  LoadHtml(false, true, @".png", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kImageAccept*/ 6, 1);

  // Image extension without a dot
  LoadHtml(false, true, @"jpg", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kImageAccept*/ 6, 2);

  // Image mime
  LoadHtml(false, true, @"image/png", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kImageAccept*/ 6, 3);

  // Generic Image mime
  LoadHtml(false, true, @"image/*", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kImageAccept*/ 6, 4);

  // Two Image types
  LoadHtml(false, true, @"png, jpg", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kImageAccept*/ 6, 5);

  // Video with spaces
  LoadHtml(false, true, @"  .mp4  ", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kVideoAccept*/ 8, 1);

  // Audio without dot
  LoadHtml(false, true, @"mp3", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kAudioAccept*/ 10, 1);

  // Archive
  LoadHtml(false, true, @"zip , rar ", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kArchiveAccept*/ 12, 1);

  // Unknown and image
  LoadHtml(false, true, @"unknown, jpg", false, false);
  total_count++;
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", total_count);
  histogram_tester.ExpectBucketCount("IOS.Web.FileInput.Clicked",
                                     /*kImageAccept*/ 6, 6);
}

// Tests that no metrics are logged when tapping on a normal button.
TEST_P(ChooseFileJavaScriptFeatureTest, TestNoMetricsLoggingOnButtonClick) {
  base::HistogramTester histogram_tester;
  web::test::LoadHtml(base::SysUTF8ToNSString(kPageHtmlWithButton),
                      web_state());
  ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "button"));
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 0);
}

// Tests that no metrics are logged when tapping on a normal button.
TEST_P(ChooseFileJavaScriptFeatureTest, TestInvalidPayload) {
  base::HistogramTester histogram_tester;
  web::test::LoadHtml(base::SysUTF8ToNSString(kPageHtmlWithButton),
                      web_state());
  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':0,'hasMultiple':true,'hasSelectedFile':false,"
      @"'hasWebkitdirectory':false, 'capture': 0});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage({});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':-2, 'hasMultiple':true,'hasSelectedFile':false, "
      @"'capture': 0});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':37, 'hasMultiple':true,'hasSelectedFile':false, "
      @"'capture': 0});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':'invalid', 'hasMultiple':true,'hasSelectedFile':false, "
      @"'capture': 0});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'missing':'invalid', 'hasMultiple':true,'hasSelectedFile':false, "
      @"'capture': 0});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':0,'hasMultiple':true,'hasSelectedFile':false,"
      @"'hasWebkitdirectory':false, 'capture': -1});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':0,'hasMultiple':true,'hasSelectedFile':false,"
      @"'hasWebkitdirectory':false, 'capture': 3});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':0,'hasMultiple':true,'hasSelectedFile':false,"
      @"'hasWebkitdirectory':false, 'capture': 'invalid'});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 1);

  // Test synchronisation
  web::test::ExecuteJavaScriptForFeature(
      web_state_.get(),
      @"window.webkit.messageHandlers['ChooseFileHandler'].postMessage("
      @"{'acceptType':0,'hasMultiple':true,'hasSelectedFile':false,"
      @"'hasWebkitdirectory':false, 'capture': 0});",
      java_script_feature_.get());
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 2);
}

// Tests that `ResetLastChooseFileEvent()` returns the expected file extensions
// and resets the last event.
TEST_P(ChooseFileJavaScriptFeatureTest,
       TestResetLastChooseFileEventFileExtensions) {
  const std::map<std::string, std::vector<std::string>>
      accept_attributes_file_extensions = {
          {"", {}},
          {".jpg", {".jpg"}},
          {".pdf,.jpg", {".pdf", ".jpg"}},
          {".avi", {".avi"}},
          {".zip, .rar", {".zip", ".rar"}},
          {".zip, .rar, .jpg", {".zip", ".rar", ".jpg"}},
          {"video/mp4", {}},
          {"video/mp4, .jpg", {".jpg"}},
          {"video/mp4, .pdf, .jpg", {".pdf", ".jpg"}},
          {"audio/*", {}},
          {"application/zip", {}},
          {".jpg,,,", {".jpg"}},
          {".b,. b,.\",/(,.),./,.;,.=,.?,.[],.{}", {".b"}},
      };
  constexpr bool bool_attributes[] = {false, true};

  for (const auto& [accept_attribute, expected_file_extensions] :
       accept_attributes_file_extensions) {
    for (const auto& multiple_attribute : bool_attributes) {
      for (const auto& has_file_attributes : bool_attributes) {
        for (const auto& only_allow_directory : bool_attributes) {
          const bool has_accept = accept_attribute.empty() == false;
          LoadHtml(multiple_attribute, has_accept, @(accept_attribute.c_str()),
                   has_file_attributes, only_allow_directory);
          ASSERT_TRUE(
              web::test::TapWebViewElementWithId(web_state(), "choose_file"));
          const std::optional<ChooseFileEvent> event =
              ResetLastChooseFileEvent();
          ASSERT_TRUE(event.has_value());
          EXPECT_EQ(expected_file_extensions, event->accept_file_extensions);
          EXPECT_EQ(multiple_attribute, event->allow_multiple_files);
          EXPECT_EQ(only_allow_directory, event->only_allow_directory);
          EXPECT_EQ(has_file_attributes, event->has_selected_file);
          EXPECT_FALSE(ResetLastChooseFileEvent());
        }
      }
    }
  }
}

// Tests that `ResetLastChooseFileEvent()` returns the expected MIME types and
// resets the last event.
TEST_P(ChooseFileJavaScriptFeatureTest, TestResetLastChooseFileEventMimeTypes) {
  const std::map<std::string, std::vector<std::string>>
      accept_attributes_mime_types = {
          {"", {}},
          {".jpg", {}},
          {".pdf,.jpg", {}},
          {".avi", {}},
          {".zip, .rar", {}},
          {".zip, .rar, .jpg", {}},
          {"video/mp4", {"video/mp4"}},
          {"video/mp4, .jpg", {"video/mp4"}},
          {"video/mp4, .pdf, .jpg", {"video/mp4"}},
          {"audio/*", {"audio/*"}},
          {"application/zip", {"application/zip"}},
          {"application/zip,  image/*", {"application/zip", "image/*"}},
          {"application/zip, .jpg, image/*", {"application/zip", "image/*"}},
          {"application/application/", {}},
          {".jpg,,,", {}},
          {"a/b,a/ b,a/\",a/(,a/),a//,a/;,a/=,a/?,a/[],a/{}", {"a/b"}},
      };
  constexpr bool bool_attributes[] = {false, true};

  for (const auto& [accept_attribute, expected_mime_types] :
       accept_attributes_mime_types) {
    for (const auto& multiple_attribute : bool_attributes) {
      for (const auto& has_file_attributes : bool_attributes) {
        for (const auto& only_allow_directory : bool_attributes) {
          const bool has_accept = accept_attribute.empty() == false;
          LoadHtml(multiple_attribute, has_accept, @(accept_attribute.c_str()),
                   has_file_attributes, only_allow_directory);
          ASSERT_TRUE(
              web::test::TapWebViewElementWithId(web_state(), "choose_file"));
          const std::optional<ChooseFileEvent> event =
              ResetLastChooseFileEvent();
          ASSERT_TRUE(event.has_value());
          EXPECT_EQ(expected_mime_types, event->accept_mime_types);
          EXPECT_EQ(multiple_attribute, event->allow_multiple_files);
          EXPECT_EQ(only_allow_directory, event->only_allow_directory);
          EXPECT_EQ(has_file_attributes, event->has_selected_file);
          EXPECT_FALSE(ResetLastChooseFileEvent());
        }
      }
    }
  }
}

// Tests that `ResetLastChooseFileEvent()` returns the expected event and resets
// it.
TEST_P(ChooseFileJavaScriptFeatureTest,
       TestResetLastChooseFileEventCustomMenu) {
  ChooseFileTabHelper* tab_helper =
      ChooseFileTabHelper::FromWebState(web_state());

  for (const bool only_allow_directory : {false, true}) {
    LoadHtml(/*has_multiple=*/true, /*has_accept=*/true, @".jpg",
             /*already_has_file=*/true, only_allow_directory);
    ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));

    EXPECT_TRUE(tab_helper->HasLastChooseFileEvent());
    const std::optional<ChooseFileEvent> event =
        tab_helper->ResetLastChooseFileEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(std::vector<std::string>{".jpg"}, event->accept_file_extensions);
    EXPECT_EQ(true, event->allow_multiple_files);
    EXPECT_EQ(only_allow_directory, event->only_allow_directory);
    EXPECT_EQ(true, event->has_selected_file);
    EXPECT_FALSE(tab_helper->HasLastChooseFileEvent());
  }
}

// Tests that `ResetLastChooseFileEvent()` returns the expected capture type and
// resets the last event.
TEST_P(ChooseFileJavaScriptFeatureTest, TestResetLastChooseFileEventCapture) {
  const std::map<std::optional<std::string>, ChooseFileCaptureType>
      capture_attributes_capture_types = {
          {std::nullopt, ChooseFileCaptureType::kNone},
          {"", ChooseFileCaptureType::kEnvironment},
          {"user", ChooseFileCaptureType::kUser},
          {"environment", ChooseFileCaptureType::kEnvironment},
          {"invalid", ChooseFileCaptureType::kEnvironment},
      };

  for (const auto& [capture_attribute, expected_capture_type] :
       capture_attributes_capture_types) {
    LoadHtml(
        /*has_multiple=*/false, /*has_accept=*/false, @"",
        /*already_has_file=*/false, /*has_webkitdirectory=*/false,
        capture_attribute ? base::SysUTF8ToNSString(*capture_attribute) : nil);
    ASSERT_TRUE(web::test::TapWebViewElementWithId(web_state(), "choose_file"));
    const std::optional<ChooseFileEvent> event = ResetLastChooseFileEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(expected_capture_type, event->capture);
    EXPECT_FALSE(ResetLastChooseFileEvent());
  }
}

// Tests that a click on a file input inside an open shadow root is recorded
// once with its `accept` filter.
TEST_P(ChooseFileJavaScriptFeatureTest, RecordsClickInOpenShadowDom) {
  NSString* html =
      @"<html><body><div id='host'></div><script>"
      @"const root = "
      @"  document.getElementById('host').attachShadow({mode: 'open'});"
      @"root.innerHTML = "
      @"  '<input type=\"file\" id=\"choose_file\" "
      @"          accept=\"application/pdf\"/>';"
      @"</script></body></html>";
  web::test::LoadHtml(html, web_state());
  TriggerClickAndExpectPdfEvent(@"document.getElementById('host').shadowRoot"
                                @".getElementById('choose_file')");
}

// Tests that a click on a file input is recorded with its `accept` filter even
// when a script in `<head>` stops immediate propagation of `click` events on
// `window` in the capture phase.
TEST_P(ChooseFileJavaScriptFeatureTest,
       RecordsClickDespiteEarlyStopImmediatePropagation) {
  NSString* html =
      @"<html><head><script>"
      @"window.addEventListener('click', "
      @"  e => e.stopImmediatePropagation(), {capture: true});"
      @"</script></head><body>"
      @"<input type='file' id='choose_file' accept='application/pdf'/>"
      @"</body></html>";
  web::test::LoadHtml(html, web_state());
  TriggerClickAndExpectPdfEvent(@"document.getElementById('choose_file')");
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    ChooseFileJavaScriptFeatureTest,
    testing::Values(FeatureParam{/* test_simulated_click= */ false},
                    FeatureParam{/* test_simulated_click= */ true}));

// Focused unit tests for ChooseFileJavaScriptFeature::ScriptMessageReceived.
class ChooseFileJavaScriptFeatureMessageTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    web_state_ = std::make_unique<web::FakeWebState>();
    ChooseFileTabHelper::CreateForWebState(web_state_.get());
  }

  std::optional<ChooseFileEvent> SendMessage(
      NSDictionary* overrides,
      bool is_main_frame = true,
      const url::Origin& origin =
          url::Origin::Create(GURL("https://example.com"))) {
    NSMutableDictionary* body = [@{
      @"acceptType" : @0,
      @"hasMultiple" : @NO,
      @"hasWebkitdirectory" : @NO,
      @"hasSelectedFile" : @NO,
      @"capture" : @0,
    } mutableCopy];
    [body addEntriesFromDictionary:overrides];
    web::ScriptMessage message(web::ScriptMessageValue(body),
                               /*is_user_interacting=*/true, is_main_frame,
                               origin.GetURL(), origin);
    feature_.ScriptMessageReceived(web_state_.get(), message);
    return ChooseFileTabHelper::FromWebState(web_state_.get())
        ->ResetLastChooseFileEvent();
  }

  web::WebTaskEnvironment task_environment_;
  ChooseFileJavaScriptFeature feature_;
  std::unique_ptr<web::FakeWebState> web_state_;
  UIScrollView* mock_scroll_view_ = nil;
};

// Tests that out-of-range acceptType/capture doubles (including values outside
// `int` range like DBL_MAX) are rejected without recording metrics or storing
// an event.
TEST_F(ChooseFileJavaScriptFeatureMessageTest, RejectsOutOfRangeEnums) {
  base::HistogramTester histogram_tester;
  const double max_val = std::numeric_limits<double>::max();
  for (double invalid : {max_val, -max_val, 1e20, -1e20, -1.0, 9.5, 10.0}) {
    EXPECT_FALSE(SendMessage(@{@"acceptType" : @(invalid)}).has_value());
    EXPECT_FALSE(SendMessage(@{@"capture" : @(invalid)}).has_value());
  }
  histogram_tester.ExpectTotalCount("IOS.Web.FileInput.Clicked", 0);
}

// Tests screenLocation bounds, mouse zoom overflow (including non-finite
// post-transform values), nil scrollViewProxy, and Split View coordinates.
TEST_F(ChooseFileJavaScriptFeatureMessageTest,
       BoundsScreenLocationAndMouseTransform) {
  const double max_val = std::numeric_limits<double>::max();
  auto expect_location = [&](NSDictionary* overrides, CGPoint expected) {
    std::optional<ChooseFileEvent> event = SendMessage(overrides);
    ASSERT_TRUE(event.has_value());
    EXPECT_TRUE(CGPointEqualToPoint(expected, event->screen_location));
  };
  auto set_scroll_proxy = [&](CGFloat zoom, CGPoint offset) {
    mock_scroll_view_ = OCMClassMock([UIScrollView class]);
    OCMStub([mock_scroll_view_ zoomScale]).andReturn(zoom);
    OCMStub([mock_scroll_view_ contentOffset]).andReturn(offset);
    CRWWebViewScrollViewProxy* scroll_proxy =
        [[CRWWebViewScrollViewProxy alloc] init];
    [scroll_proxy setScrollView:mock_scroll_view_];
    id web_view_proxy = OCMProtocolMock(@protocol(CRWWebViewProxy));
    OCMStub([web_view_proxy scrollViewProxy]).andReturn(scroll_proxy);
    web_state_->SetWebViewProxy(web_view_proxy);
  };

  for (CGPoint bad : {CGPointMake(max_val, 100), CGPointMake(100, -max_val),
                      CGPointMake(-1e7, 100)}) {
    expect_location(
        @{@"screenLocation" : @{@"x" : @(bad.x), @"y" : @(bad.y)}},
        CGPointZero);
  }
  expect_location(@{@"screenLocation" : @{@"x" : @(100.0)}}, CGPointZero);
  // Generous cap preserves valid coordinates outside empty view bounds.
  expect_location(
      @{@"screenLocation" : @{@"x" : @(2000.0), @"y" : @(1500.0)}},
      CGPointMake(2000.0, 1500.0));

  NSDictionary* mouse_valid = @{
    @"pointerType" : @"mouse",
    @"screenLocation" : @{@"x" : @(120.0), @"y" : @(240.0)},
  };
  set_scroll_proxy(2.0, CGPointMake(10.0, 20.0));
  expect_location(mouse_valid, CGPointMake(230.0, 460.0));
  expect_location(
      @{
        @"pointerType" : @"mouse",
        @"screenLocation" : @{@"x" : @(6e5), @"y" : @(100.0)},
      },
      CGPointZero);
  set_scroll_proxy(std::numeric_limits<CGFloat>::infinity(), CGPointZero);
  expect_location(mouse_valid, CGPointZero);
  web_state_->SetWebViewProxy(nil);
  expect_location(mouse_valid, CGPointZero);
}

// Verifies that ScriptMessageReceived records sender frame origin and
// main-frame state on ChooseFileEvent.
TEST_F(ChooseFileJavaScriptFeatureMessageTest, RecordsFrameOriginAndMainFrame) {
  const struct {
    bool is_main_frame;
    const char* url;
  } cases[] = {
      {true, "https://example.com"},
      {false, "https://iframe.example.test:8443"},
  };
  for (const auto& test_case : cases) {
    const url::Origin origin = url::Origin::Create(GURL(test_case.url));
    std::optional<ChooseFileEvent> event =
        SendMessage(@{}, test_case.is_main_frame, origin);
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(test_case.is_main_frame, event->is_main_frame);
    EXPECT_TRUE(event->frame_origin.IsSameOriginWith(origin));
  }
}
