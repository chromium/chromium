// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/font_size/font_size_tab_helper.h"

#import <UIKit/UIKit.h>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "ios/chrome/browser/shared/model/prefs/browser_prefs.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/web/model/font_size/font_size_java_script_feature.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/origin.h"

using sync_preferences::PrefServiceMockFactory;
using sync_preferences::PrefServiceSyncable;
using user_prefs::PrefRegistrySyncable;

// Test fixture for FontSizeTabHelper class which creates a FakeWebState.
class FontSizeTabHelperFakeWebStateTest : public PlatformTest {
 public:
  FontSizeTabHelperFakeWebStateTest() {
    profile_ = TestProfileIOS::Builder().Build();
    web::test::OverrideJavaScriptFeatures(
        profile_.get(), {FontSizeJavaScriptFeature::GetInstance()});
    web_state_.SetBrowserState(profile_.get());

    // FontSizeTabHelper requires a web frames manager.
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = frames_manager.get();
    web_state_.SetWebFramesManager(
        FontSizeJavaScriptFeature::GetInstance()->GetSupportedContentWorld(),
        std::move(frames_manager));
    FontSizeTabHelper::CreateForWebState(&web_state_);
  }

  FontSizeTabHelperFakeWebStateTest(const FontSizeTabHelperFakeWebStateTest&) =
      delete;
  FontSizeTabHelperFakeWebStateTest& operator=(
      const FontSizeTabHelperFakeWebStateTest&) = delete;

  ~FontSizeTabHelperFakeWebStateTest() override {}

  void StoreZoomMultiplier(const GURL& url, double multiplier) {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kIosUserZoomMultipliers);
    update->SetByDottedPath(
        base::StringPrintf(
            "%s.%s",
            base::SysNSStringToUTF8(UIContentSizeCategoryLarge).c_str(),
            url.GetHost().c_str()),
        multiplier);
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  base::test::ScopedFeatureList scoped_feature_list_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> frames_manager_ = nullptr;
};

// Tests that zoom is only enabled if the page content is html.
TEST_F(FontSizeTabHelperFakeWebStateTest, CanZoomContent) {
  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(&web_state_);

  web_state_.SetContentIsHTML(false);
  EXPECT_FALSE(font_size_tab_helper->CurrentPageSupportsTextZoom());

  web_state_.SetContentIsHTML(true);
  EXPECT_TRUE(font_size_tab_helper->CurrentPageSupportsTextZoom());
}

// Tests that newly available frames skip JavaScript font size adjustment when
// native web view zoom succeeds, and reset native zoom on a subsequent unzoomed
// host even before `PageLoaded`.
TEST_F(FontSizeTabHelperFakeWebStateTest,
       WebFrameBecameAvailableSkipsJavaScriptWhenNativeZoomSucceeds) {
  id mock_web_view_proxy = OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_.SetWebViewProxy(mock_web_view_proxy);

  // Default zoom before any zooming has occurred should not call `setZoomSize:`
  // or inject JavaScript.
  const GURL default_url("https://default.url/");
  web_state_.SetCurrentURL(default_url);
  auto initial_frame =
      web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(default_url));
  initial_frame->set_browser_state(profile_.get());
  web::FakeWebFrame* initial_frame_ptr = initial_frame.get();
  frames_manager_->AddWebFrame(std::move(initial_frame));
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
  EXPECT_TRUE(initial_frame_ptr->GetJavaScriptCallHistory().empty());
  frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);

  const GURL zoomed_url("https://zoomed.url/");
  StoreZoomMultiplier(zoomed_url, 1.1);
  web_state_.SetCurrentURL(zoomed_url);

  // Main frame uses native zoom and does not call JavaScript.
  OCMExpect([mock_web_view_proxy setZoomSize:110]).andReturn(YES);
  auto main_frame =
      web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(zoomed_url));
  main_frame->set_browser_state(profile_.get());
  web::FakeWebFrame* main_frame_ptr = main_frame.get();
  frames_manager_->AddWebFrame(std::move(main_frame));
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());

  // Subframes on the zoomed page also skip JavaScript zoom.
  OCMExpect([mock_web_view_proxy setZoomSize:110]).andReturn(YES);
  auto child_frame =
      web::FakeWebFrame::CreateChildWebFrame(url::Origin::Create(zoomed_url));
  child_frame->set_browser_state(profile_.get());
  web::FakeWebFrame* child_frame_ptr = child_frame.get();
  frames_manager_->AddWebFrame(std::move(child_frame));
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());

  // Navigating back to an unzoomed host before `PageLoaded` resets native zoom
  // without injecting JavaScript.
  frames_manager_->RemoveWebFrame(web::kChildFakeFrameId);
  frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
  web_state_.SetCurrentURL(default_url);
  OCMExpect([mock_web_view_proxy setZoomSize:100]).andReturn(YES);
  auto next_frame =
      web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(default_url));
  next_frame->set_browser_state(profile_.get());
  web::FakeWebFrame* next_frame_ptr = next_frame.get();
  frames_manager_->AddWebFrame(std::move(next_frame));
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
  EXPECT_TRUE(next_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that newly available frames fall back to JavaScript font size
// adjustment when native web view zoom is not supported.
TEST_F(FontSizeTabHelperFakeWebStateTest,
       WebFrameBecameAvailableFallsBackToJavaScriptWhenNativeZoomFails) {
  const GURL zoomed_url("https://zoomed.url/");
  StoreZoomMultiplier(zoomed_url, 1.1);
  web_state_.SetCurrentURL(zoomed_url);

  id mock_web_view_proxy = OCMStrictProtocolMock(@protocol(CRWWebViewProxy));
  web_state_.SetWebViewProxy(mock_web_view_proxy);
  OCMExpect([mock_web_view_proxy setZoomSize:110]).andReturn(NO);

  auto frame =
      web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(zoomed_url));
  frame->set_browser_state(profile_.get());
  web::FakeWebFrame* frame_ptr = frame.get();
  frames_manager_->AddWebFrame(std::move(frame));

  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
  EXPECT_EQ(1u, frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_NE(std::u16string::npos,
            frame_ptr->GetLastJavaScriptCall().find(u"adjustFontSize"));
}

// Test fixture for FontSizeTabHelper class with a real WebState.
class FontSizeTabHelperTest : public PlatformTest {
 public:
  FontSizeTabHelperTest()
      : web_client_(std::make_unique<web::FakeWebClient>()),
        application_(OCMPartialMock([UIApplication sharedApplication])) {
    OCMStub([application_ preferredContentSizeCategory])
        .andDo(^(NSInvocation* invocation) {
          [invocation setReturnValue:&preferred_content_size_category_];
        });
  }

  FontSizeTabHelperTest(const FontSizeTabHelperTest&) = delete;
  FontSizeTabHelperTest& operator=(const FontSizeTabHelperTest&) = delete;

  ~FontSizeTabHelperTest() override { [application_ stopMocking]; }

  void SetUp() override {
    PlatformTest::SetUp();

    profile_ = TestProfileIOS::Builder().Build();

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);

    web::FakeWebClient* web_client =
        static_cast<web::FakeWebClient*>(web_client_.Get());
    web_client->SetJavaScriptFeatures(
        {FontSizeJavaScriptFeature::GetInstance()});

    FontSizeTabHelper::CreateForWebState(web_state());
  }

  void SetPreferredContentSizeCategory(UIContentSizeCategory category) {
    preferred_content_size_category_ = category;
  }

  void SendUIContentSizeCategoryDidChangeNotification() {
    [NSNotificationCenter.defaultCenter
        postNotificationName:UIContentSizeCategoryDidChangeNotification
                      object:nil
                    userInfo:nil];

    base::test::ios::SpinRunLoopWithMinDelay(
        base::test::ios::kSpinDelaySeconds);
  }

  std::string ZoomMultiplierPrefKey(UIContentSizeCategory category, GURL url) {
    return base::StringPrintf("%s.%s",
                              base::SysNSStringToUTF8(category).c_str(),
                              url.GetHost().c_str());
  }

  std::unique_ptr<PrefServiceSyncable> CreatePrefService() {
    scoped_refptr<PrefRegistrySyncable> registry =
        base::MakeRefCounted<PrefRegistrySyncable>();
    // Registers Translate and Language related prefs.
    RegisterProfilePrefs(registry.get());
    PrefServiceMockFactory factory;
    return factory.CreateSyncable(registry.get());
  }

  void LoadWebpage() {
    GURL test_url("https://test.url/");
    LoadWebpage(test_url);
  }

  void LoadWebpage(const GURL& url) {
    web::test::LoadHtml(@"<html><body>Content</body></html>", url, web_state());

    base::test::ios::SpinRunLoopWithMinDelay(
        base::test::ios::kSpinDelaySeconds);
  }

  // Returns the current value of the WebKit text size adjustment style.
  NSString* GetMainFrameTextSizeAdjustment() {
    id result = web::test::ExecuteJavaScript(
        @"document.body.style.webkitTextSizeAdjust", web_state());
    return static_cast<NSString*>(result);
  }

  // Returns the current value of the WebKit text size adjustment style.
  NSString* GetIframeTextSizeAdjusment() {
    id result = web::test::ExecuteJavaScript(
        @"window.frames[0].document.body.style.webkitTextSizeAdjust",
        web_state());
    return static_cast<NSString*>(result);
  }

  int GetCurrentFontSizeFromString(NSString* adjustment) {
    if (!adjustment || !adjustment.length) {
      return 0;
    }
    NSRange percentCharRange = NSMakeRange(adjustment.length - 1, 1);
    NSString* fontSizePercentage =
        [adjustment stringByReplacingCharactersInRange:percentCharRange
                                            withString:@""];
    return [fontSizePercentage intValue];
  }

  // Waits for the text size adjustment value of the main frame to be
  // `adjustment`. Returns true if the value matches `adjustment` within
  // `kWaitForJSCompletionTimeout`, false otherwise.
  bool WaitForMainFrameTextSizeAdjustmentEqualTo(int adjustment) {
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForJSCompletionTimeout, ^bool {
          return GetCurrentFontSizeFromString(
                     GetMainFrameTextSizeAdjustment()) == adjustment;
        });
  }

 protected:
  web::WebState* web_state() { return web_state_.get(); }

  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;

  base::test::ScopedFeatureList scoped_feature_list_;
  UIContentSizeCategory preferred_content_size_category_ =
      UIContentSizeCategoryLarge;
  id application_ = nil;
};

// Tests that the font size is changed in all frames on the page.
TEST_F(FontSizeTabHelperTest, ZoomInAllFrames) {
  web::test::LoadHtml(@"<html><body>Content<iframe srcdoc=\"<html>iFrame "
                      @"Content</html>\"></iframe></body></html>",
                      web_state());

  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(web_state());
  font_size_tab_helper->UserZoom(ZOOM_IN);

  EXPECT_TRUE(WaitForMainFrameTextSizeAdjustmentEqualTo(110));

  EXPECT_EQ(110, GetCurrentFontSizeFromString(GetIframeTextSizeAdjusment()));
}

// Tests that the user can zoom in, and that after zooming in, the correct
// Javascript has been executed, and the zoom value is stored in the user pref
// under the correct key.
TEST_F(FontSizeTabHelperTest, ZoomIn) {
  GURL test_url("https://test.url/");
  LoadWebpage(test_url);

  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(web_state());
  font_size_tab_helper->UserZoom(ZOOM_IN);

  EXPECT_TRUE(font_size_tab_helper->CanUserZoomIn());

  EXPECT_TRUE(WaitForMainFrameTextSizeAdjustmentEqualTo(110));

  // Check that new zoom value is also saved in the pref under the right key.
  std::string pref_key =
      ZoomMultiplierPrefKey(preferred_content_size_category_, test_url);
  const base::DictValue& pref =
      profile_->GetPrefs()->GetDict(prefs::kIosUserZoomMultipliers);
  EXPECT_EQ(1.1, pref.FindDoubleByDottedPath(pref_key));
}

// Tests that the user can zoom out, and that after zooming out, the correct
// Javascript has been executed, and the zoom value is stored in the user pref
// under the correct key.
TEST_F(FontSizeTabHelperTest, ZoomOut) {
  GURL test_url("https://test.url/");
  LoadWebpage(test_url);

  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(web_state());
  font_size_tab_helper->UserZoom(ZOOM_OUT);

  EXPECT_TRUE(font_size_tab_helper->CanUserZoomOut());

  EXPECT_TRUE(WaitForMainFrameTextSizeAdjustmentEqualTo(90));

  // Check that new zoom value is also saved in the pref under the right key.
  std::string pref_key =
      ZoomMultiplierPrefKey(preferred_content_size_category_, test_url);
  const base::DictValue& pref =
      profile_->GetPrefs()->GetDict(prefs::kIosUserZoomMultipliers);
  EXPECT_EQ(0.9, pref.FindDoubleByDottedPath(pref_key));
}

// Tests after resetting the zoom level, the correct Javascript has been
// executed, and the value in the user prefs for the key has ben cleared.
TEST_F(FontSizeTabHelperTest, ResetZoom) {
  GURL test_url("https://test.url/");
  LoadWebpage(test_url);

  // First zoom in to setup the reset.
  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(web_state());
  font_size_tab_helper->UserZoom(ZOOM_IN);
  std::string pref_key =
      ZoomMultiplierPrefKey(preferred_content_size_category_, test_url);
  const base::DictValue& pref =
      profile_->GetPrefs()->GetDict(prefs::kIosUserZoomMultipliers);
  EXPECT_EQ(1.1, pref.FindDoubleByDottedPath(pref_key));

  // Then reset. The pref key should be removed from the dictionary.
  font_size_tab_helper->UserZoom(ZOOM_RESET);

  EXPECT_TRUE(WaitForMainFrameTextSizeAdjustmentEqualTo(100));
  EXPECT_FALSE(pref.FindDoubleByDottedPath(pref_key));
}

// Tests that the user pref is cleared when requested.
TEST_F(FontSizeTabHelperTest, ClearUserZoomPrefs) {
  GURL test_url("https://test.url/");
  LoadWebpage(test_url);

  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(web_state());
  font_size_tab_helper->UserZoom(ZOOM_IN);
  base::test::ios::SpinRunLoopWithMinDelay(base::test::ios::kSpinDelaySeconds);

  // Make sure the first value is stored in the pref store.
  const base::DictValue& pref =
      profile_->GetPrefs()->GetDict(prefs::kIosUserZoomMultipliers);
  std::string pref_key =
      ZoomMultiplierPrefKey(preferred_content_size_category_, test_url);
  EXPECT_EQ(1.1, pref.FindDoubleByDottedPath(pref_key));

  FontSizeTabHelper::ClearUserZoomPrefs(profile_->GetPrefs());

  EXPECT_TRUE(profile_.get()
                  ->GetPrefs()
                  ->GetDict(prefs::kIosUserZoomMultipliers)
                  .empty());
}

TEST_F(FontSizeTabHelperTest, GoogleCachedAMPPageHasSeparateKey) {
  // First, zoom in on a regular Google url.
  GURL google_url("https://www.google.com/");
  LoadWebpage(google_url);
  FontSizeTabHelper* font_size_tab_helper =
      FontSizeTabHelper::FromWebState(web_state());
  font_size_tab_helper->UserZoom(ZOOM_IN);
  std::string google_pref_key =
      ZoomMultiplierPrefKey(preferred_content_size_category_, google_url);

  // Next, zoom out on a Google AMP url and make sure both states are saved
  // separately.
  GURL google_amp_url("https://www.google.com/amp/s/www.france24.com");
  LoadWebpage(google_amp_url);
  font_size_tab_helper->UserZoom(ZOOM_OUT);
  // Google AMP pages use a different key for the URL part.
  std::string google_amp_pref_key = base::StringPrintf(
      "%s.%s",
      base::SysNSStringToUTF8(preferred_content_size_category_).c_str(),
      "www.google.com/amp");

  EXPECT_NE(google_pref_key, google_amp_pref_key);

  const base::DictValue& pref =
      profile_->GetPrefs()->GetDict(prefs::kIosUserZoomMultipliers);
  EXPECT_EQ(1.1, pref.FindDoubleByDottedPath(google_pref_key));
  EXPECT_EQ(0.9, pref.FindDoubleByDottedPath(google_amp_pref_key));
}

// Tests that the hosts with a stored zoom level are returned for all content
// size categories, with the Google AMP cache suffix removed.
TEST_F(FontSizeTabHelperTest, GetHostsWithUserZoom) {
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kIosUserZoomMultipliers);
    update->SetByDottedPath(
        base::StringPrintf(
            "%s.%s",
            base::SysNSStringToUTF8(UIContentSizeCategoryLarge).c_str(),
            "www.example.com"),
        1.1);
    update->SetByDottedPath(
        base::StringPrintf(
            "%s.%s",
            base::SysNSStringToUTF8(UIContentSizeCategoryExtraLarge).c_str(),
            "test.url"),
        0.9);
    update->SetByDottedPath(
        base::StringPrintf(
            "%s.%s",
            base::SysNSStringToUTF8(UIContentSizeCategoryLarge).c_str(),
            "www.google.com/amp"),
        1.2);
  }

  EXPECT_EQ(
      (std::set<std::string>{"test.url", "www.example.com", "www.google.com"}),
      FontSizeTabHelper::GetHostsWithUserZoom(profile_->GetPrefs()));
}
