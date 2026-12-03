// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/webui_content_setting_image_control.h"

#include <memory>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_view_delegate.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/toolbar/mock_webui_toolbar_control_delegate.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/content_settings/core/common/features.h"
#include "content/public/browser/page.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

using ImageType = ContentSettingImageModel::ImageType;

class FakeBubbleModel : public ContentSettingBubbleModel {
 public:
  FakeBubbleModel(Delegate* delegate, content::Page& page)
      : ContentSettingBubbleModel(delegate, page) {}
};

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElements(BrowserWindowInterface& browser,
                      ui::ElementContext context)
      : BrowserElements(browser), context_(context) {}
  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class TestDelegate : public ContentSettingImageViewDelegate {
 public:
  TestDelegate() = default;
  ~TestDelegate() override = default;

  bool ShouldHideContentSettingImage() override { return should_hide_; }
  content::WebContents* GetContentSettingWebContents() override {
    return web_contents_;
  }
  ContentSettingBubbleModelDelegate* GetContentSettingBubbleModelDelegate()
      override {
    return nullptr;
  }

  void SetWebContents(content::WebContents* web_contents) {
    web_contents_ = web_contents;
  }

  void set_should_hide(bool v) { should_hide_ = v; }

 private:
  bool should_hide_ = false;

  // Safe, this delegate is destroyed in TearDown(), before the WebContents.
  raw_ptr<content::WebContents> web_contents_ = nullptr;
};

class FakeContentSettingImageModel : public ContentSettingSimpleImageModel {
 public:
  FakeContentSettingImageModel(
      ImageType image_type,
      ContentSettingsType content_type,
      bool image_type_should_notify_accessibility = false)
      : ContentSettingSimpleImageModel(
            image_type,
            content_type,
            /*image_type_should_notify_accessibility=*/
            image_type_should_notify_accessibility) {}

  bool UpdateAndGetVisibility(content::WebContents* web_contents) override {
    return visible_;
  }

  void set_visible(bool visible) { visible_ = visible; }
  void set_blocked(bool blocked) { SetIcon(content_type(), blocked); }
  using ContentSettingImageModel::set_accessibility_string_id;
  using ContentSettingImageModel::set_explanatory_string_id;
  using ContentSettingImageModel::set_should_auto_open_bubble;
  using ContentSettingImageModel::set_should_keep_label_expanded;
  using ContentSettingImageModel::set_tooltip;

 private:
  bool visible_ = false;
};

class MockContentSettingImageModel : public FakeContentSettingImageModel {
 public:
  MockContentSettingImageModel(ImageType image_type,
                               ContentSettingsType content_type)
      : FakeContentSettingImageModel(image_type, content_type) {}

  MOCK_METHOD(std::unique_ptr<ContentSettingBubbleModel>,
              CreateBubbleModelImpl,
              (ContentSettingBubbleModel::Delegate*, content::Page&),
              (override));
};

}  // namespace

class WebUIContentSettingImageControlTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    delegate_ = std::make_unique<TestDelegate>();
    delegate_->SetWebContents(web_contents_.get());
    control_ =
        std::make_unique<WebUIContentSettingImageControl>(delegate_.get());
  }

  void TearDown() override {
    if (web_contents_) {
      webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
    }
    control_.reset();
    delegate_.reset();
    web_contents_.reset();
    ChromeViewsTestBase::TearDown();
  }

  struct DeferredAutoOpenTestContext {
    raw_ptr<content::WebContents> web_contents = nullptr;
    testing::NiceMock<MockBrowserWindowInterface> mock_browser;
    std::unique_ptr<views::Widget> widget;
    std::unique_ptr<TestBrowserElements> browser_elements;
    raw_ptr<MockContentSettingImageModel> cookies_model = nullptr;

    explicit DeferredAutoOpenTestContext(
        WebUIContentSettingImageControlTest* fixture)
        : web_contents(fixture->web_contents()),
          widget(fixture->CreateTestWidget(
              views::Widget::InitParams::CLIENT_OWNS_WIDGET)),
          browser_elements(std::make_unique<TestBrowserElements>(
              mock_browser,
              views::ElementTrackerViews::GetContextForWidget(widget.get()))) {
      webui::SetBrowserWindowInterface(web_contents, &mock_browser);

      std::vector<std::unique_ptr<ContentSettingImageModel>> models;
      auto cookies_model_ptr = std::make_unique<MockContentSettingImageModel>(
          ImageType::kCookies, ContentSettingsType::COOKIES);
      cookies_model = cookies_model_ptr.get();
      cookies_model->set_visible(true);
      cookies_model->set_should_auto_open_bubble(true);
      models.push_back(std::move(cookies_model_ptr));

      fixture->control_->InitForTesting(std::move(models));
      fixture->SetUpMockBubbleModel(cookies_model);
    }

    ~DeferredAutoOpenTestContext() {
      if (web_contents) {
        webui::SetBrowserWindowInterface(web_contents, nullptr);
      }
    }
  };

  content::WebContents* web_contents() { return web_contents_.get(); }

  void CloseBubble() { control_->bubble_reopen_suppressor_.CloseForTesting(); }
  void ObserveBubbleWidget(views::Widget* widget, ImageType type) {
    control_->bubble_reopen_suppressor_.Observe(widget);
    control_->last_tracked_bubble_type_ = type;
  }
  void SetCurrentBubbleType(std::optional<ImageType> type) {
    control_->last_tracked_bubble_type_ = type;
  }
  std::optional<ImageType> pending_bubble_type() const {
    return control_->pending_bubble_
               ? std::make_optional(control_->pending_bubble_->type)
               : std::nullopt;
  }
  void SetUpMockBubbleModel(MockContentSettingImageModel* model) {
    EXPECT_CALL(*model, CreateBubbleModelImpl(
                            delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
        .WillRepeatedly([](ContentSettingBubbleModel::Delegate* delegate,
                           content::Page& page) {
          return std::make_unique<FakeBubbleModel>(delegate, page);
        });
  }

 protected:
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<TestDelegate> delegate_;
  std::unique_ptr<WebUIContentSettingImageControl> control_;
};

TEST_F(WebUIContentSettingImageControlTest, ProcessContentSettingState_Empty) {
  control_->InitForTesting({});
  auto state = control_->ProcessContentSettingState(web_contents());
  EXPECT_EQ(0u, state.size());
}

TEST_F(WebUIContentSettingImageControlTest,
       ProcessContentSettingState_Mapping) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  models.push_back(std::move(cookies_model_ptr));

  control_->InitForTesting(std::move(models));

  // Test hidden state.
  cookies_model->set_visible(false);
  auto state = control_->ProcessContentSettingState(web_contents());
  EXPECT_EQ(0u, state.size());

  // Test visible and blocked state.
  cookies_model->set_visible(true);
  cookies_model->set_blocked(true);
  cookies_model->set_tooltip(u"Cookie Tooltip");
  cookies_model->set_explanatory_string_id(
      IDS_BLOCKED_DISPLAYING_INSECURE_CONTENT);
  cookies_model->set_accessibility_string_id(IDS_BLOCKED_POPUPS_TOOLTIP);

  state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state.size());
  const auto& cookie_state = state[0];

  EXPECT_EQ(ImageType::kCookies, cookie_state->type);
  EXPECT_TRUE(cookie_state->is_blocked);
  EXPECT_EQ(u"Cookie Tooltip", cookie_state->tooltip);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_BLOCKED_DISPLAYING_INSECURE_CONTENT),
            cookie_state->explanatory_string);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_BLOCKED_POPUPS_TOOLTIP),
            cookie_state->accessibility_string);
  EXPECT_FALSE(cookie_state->should_keep_label_expanded);

  // Turn off via delegate.
  delegate_->set_should_hide(true);
  state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(0u, state.size());
}

TEST_F(WebUIContentSettingImageControlTest,
       ProcessContentSettingState_KeepLabelExpanded) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto notifications_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kNotifications, ContentSettingsType::NOTIFICATIONS);
  auto* notifications_model = notifications_model_ptr.get();
  models.push_back(std::move(notifications_model_ptr));
  control_->InitForTesting(std::move(models));

  notifications_model->set_visible(true);
  notifications_model->set_explanatory_string_id(
      IDS_BLOCKED_DISPLAYING_INSECURE_CONTENT);
  notifications_model->set_should_keep_label_expanded(true);

  // First update animates and keeps the label expanded for `web_contents()`.
  auto state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state.size());
  EXPECT_TRUE(state[0]->should_run_animation);
  EXPECT_TRUE(state[0]->should_keep_label_expanded);

  // Subsequent updates on the same tab keep `should_keep_label_expanded` true.
  state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state.size());
  EXPECT_FALSE(state[0]->should_run_animation);
  EXPECT_TRUE(state[0]->should_keep_label_expanded);

  // Switching to another tab where the animation already ran collapses the
  // kept-expanded label rather than carrying it over from the previous tab.
  std::unique_ptr<content::WebContents> other_web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  notifications_model->SetAnimationHasRun(other_web_contents.get());
  state = control_->ProcessContentSettingState(other_web_contents.get());
  ASSERT_EQ(1u, state.size());
  EXPECT_FALSE(state[0]->should_run_animation);
  EXPECT_FALSE(state[0]->should_keep_label_expanded);

  // Returning to the original tab does not re-expand it.
  state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state.size());
  EXPECT_FALSE(state[0]->should_run_animation);
  EXPECT_FALSE(state[0]->should_keep_label_expanded);

  // Stopping keep-expanded on the same tab clears `should_keep_label_expanded`.
  std::unique_ptr<content::WebContents> third_web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  state = control_->ProcessContentSettingState(third_web_contents.get());
  ASSERT_EQ(1u, state.size());
  EXPECT_TRUE(state[0]->should_keep_label_expanded);

  notifications_model->set_should_keep_label_expanded(false);
  state = control_->ProcessContentSettingState(third_web_contents.get());
  ASSERT_EQ(1u, state.size());
  EXPECT_FALSE(state[0]->should_keep_label_expanded);
}

TEST_F(WebUIContentSettingImageControlTest,
       ProcessContentSettingState_Mapping_Multiple) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  models.push_back(std::move(cookies_model_ptr));
  auto popup_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS);
  auto* popup_model = popup_model_ptr.get();
  models.push_back(std::move(popup_model_ptr));

  control_->InitForTesting(std::move(models));

  // Test hidden state.
  cookies_model->set_visible(false);
  popup_model->set_visible(true);
  auto state = control_->ProcessContentSettingState(web_contents());
  EXPECT_EQ(1u, state.size());

  // Test visible and blocked state.
  cookies_model->set_visible(true);
  cookies_model->set_blocked(true);
  cookies_model->set_tooltip(u"Cookie Tooltip");

  popup_model->set_visible(true);
  popup_model->set_blocked(false);
  popup_model->set_tooltip(u"Popup Tooltip");

  state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(2u, state.size());
  const auto& cookie_state = state[0];
  const auto& popup_state = state[1];

  EXPECT_EQ(ImageType::kCookies, cookie_state->type);
  EXPECT_TRUE(cookie_state->is_blocked);
  EXPECT_EQ(u"Cookie Tooltip", cookie_state->tooltip);

  EXPECT_EQ(ImageType::kPopups, popup_state->type);
  EXPECT_FALSE(popup_state->is_blocked);
  EXPECT_EQ(u"Popup Tooltip", popup_state->tooltip);
}

// The camera/mic indicator is always drawn by the Permissions Dashboard on the
// left-hand side, while the sensor indicator is drawn on the left-hand side
// only while the corresponding feature is enabled (falling back to a
// right-hand-side content setting image when disabled).
TEST_F(WebUIContentSettingImageControlTest,
       ProcessContentSettingState_ActivityIndicators) {
  const struct TestCase {
    bool enable_lhs_indicators;
    std::vector<ImageType> expected_types;
  } kTestCases[] = {
      {false, {ImageType::kSensors}},
      {true, {}},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.enable_lhs_indicators);

    // A `ScopedFeatureList` can only be initialized once, so it has to be
    // re-created on every iteration.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(
        content_settings::features::kLeftHandSideSensorActivityIndicators,
        test_case.enable_lhs_indicators);

    std::vector<std::unique_ptr<ContentSettingImageModel>> models;
    auto media_model_ptr = std::make_unique<FakeContentSettingImageModel>(
        ImageType::kMediaStream, ContentSettingsType::MEDIASTREAM_CAMERA);
    auto* media_model = media_model_ptr.get();
    models.push_back(std::move(media_model_ptr));
    auto sensors_model_ptr = std::make_unique<FakeContentSettingImageModel>(
        ImageType::kSensors, ContentSettingsType::SENSORS);
    auto* sensors_model = sensors_model_ptr.get();
    models.push_back(std::move(sensors_model_ptr));

    control_->InitForTesting(std::move(models));

    media_model->set_visible(true);
    sensors_model->set_visible(true);

    auto state = control_->ProcessContentSettingState(web_contents());
    ASSERT_EQ(test_case.expected_types.size(), state.size());
    for (size_t i = 0; i < state.size(); ++i) {
      EXPECT_EQ(test_case.expected_types[i], state[i]->type);
    }
  }
}

TEST_F(WebUIContentSettingImageControlTest, ShowContentSettingsBubble) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  cookies_model->set_visible(true);
  models.push_back(std::move(cookies_model_ptr));

  auto popups_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS);
  auto* popups_model = popups_model_ptr.get();
  popups_model->set_visible(true);
  models.push_back(std::move(popups_model_ptr));

  control_->InitForTesting(std::move(models));

  // The cookies model should be called.
  EXPECT_CALL(
      *cookies_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));

  // The popups model should NOT be called.
  EXPECT_CALL(*popups_model, CreateBubbleModelImpl(testing::_, testing::_))
      .Times(0);

  control_->ShowContentSettingsBubble(
      ImageType::kCookies, /*is_pointer_interaction=*/true, base::DoNothing());
}

TEST_F(WebUIContentSettingImageControlTest, AutoOpenBubble) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  cookies_model->set_visible(true);
  cookies_model->set_should_auto_open_bubble(true);
  models.push_back(std::move(cookies_model_ptr));

  auto popups_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS);
  auto* popups_model = popups_model_ptr.get();
  popups_model->set_visible(true);
  models.push_back(std::move(popups_model_ptr));

  control_->InitForTesting(std::move(models));

  // The cookies model should be called.
  EXPECT_CALL(
      *cookies_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));

  // The popups model should NOT be called.
  EXPECT_CALL(*popups_model, CreateBubbleModelImpl(testing::_, testing::_))
      .Times(0);

  auto state = control_->ProcessContentSettingState(web_contents());
  EXPECT_EQ(2u, state.size());
}

TEST_F(WebUIContentSettingImageControlTest, AccessibilityAnnouncement) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES,
      /*image_type_should_notify_accessibility=*/true);
  auto* cookies_model = cookies_model_ptr.get();
  cookies_model->set_visible(true);
  cookies_model->set_accessibility_string_id(IDS_BLOCKED_POPUPS_TOOLTIP);
  models.push_back(std::move(cookies_model_ptr));

  MockWebUIToolbarControlDelegate webui_delegate;
  control_->InitForTesting(std::move(models), &webui_delegate);

  std::u16string name = l10n_util::GetStringUTF16(IDS_BLOCKED_POPUPS_TOOLTIP);
  std::u16string expected_announcement = l10n_util::GetStringFUTF16(
      IDS_A11Y_INDICATORS_ANNOUNCEMENT, name,
      l10n_util::GetStringUTF16(IDS_A11Y_OMNIBOX_CHIP_HINT));

  EXPECT_CALL(webui_delegate, AnnounceAlert(expected_announcement)).Times(1);

  auto state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state.size());
}

TEST_F(WebUIContentSettingImageControlTest, AnimationAnnouncement) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto popups_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS,
      /*image_type_should_notify_accessibility=*/false);
  auto* popups_model = popups_model_ptr.get();
  popups_model->set_visible(true);
  popups_model->set_explanatory_string_id(IDS_BLOCKED_POPUPS_EXPLANATORY_TEXT);
  models.push_back(std::move(popups_model_ptr));

  MockWebUIToolbarControlDelegate webui_delegate;
  control_->InitForTesting(std::move(models), &webui_delegate);

  std::u16string expected_announcement =
      l10n_util::GetStringUTF16(IDS_BLOCKED_POPUPS_EXPLANATORY_TEXT);

  EXPECT_CALL(webui_delegate, AnnounceAlert(expected_announcement)).Times(1);

  auto state = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state.size());
  EXPECT_EQ(expected_announcement, state[0]->explanatory_string);
  EXPECT_TRUE(state[0]->should_run_animation);
}

TEST_F(WebUIContentSettingImageControlTest,
       NoAnimationAnnounceOnSubsequentUpdates) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto popups_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS,
      /*image_type_should_notify_accessibility=*/false);
  auto* popups_model = popups_model_ptr.get();
  popups_model->set_visible(true);
  popups_model->set_explanatory_string_id(IDS_BLOCKED_POPUPS_EXPLANATORY_TEXT);
  models.push_back(std::move(popups_model_ptr));

  testing::StrictMock<MockWebUIToolbarControlDelegate> webui_delegate;
  control_->InitForTesting(std::move(models), &webui_delegate);

  std::u16string expected_announcement =
      l10n_util::GetStringUTF16(IDS_BLOCKED_POPUPS_EXPLANATORY_TEXT);

  // The alert should only be announced once during the first update when the
  // animation actually runs.
  EXPECT_CALL(webui_delegate, AnnounceAlert(expected_announcement)).Times(1);

  auto state1 = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state1.size());
  EXPECT_TRUE(state1[0]->should_run_animation);

  // Second update: animation has already run, so AnnounceAlert should not be
  // called again.
  auto state2 = control_->ProcessContentSettingState(web_contents());
  ASSERT_EQ(1u, state2.size());
  EXPECT_FALSE(state2[0]->should_run_animation);
}

TEST_F(WebUIContentSettingImageControlTest, MouseClickSuppression) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  cookies_model->set_visible(true);
  models.push_back(std::move(cookies_model_ptr));

  auto popups_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS);
  auto* popups_model = popups_model_ptr.get();
  popups_model->set_visible(true);
  models.push_back(std::move(popups_model_ptr));

  control_->InitForTesting(std::move(models));
  control_->SetSuppressionThresholdForTesting(base::Seconds(1));

  // A mouse press on the chip should NOT suppress if the bubble wasn't just
  // closed.
  control_->OnContentSettingImagePointerDown(ImageType::kCookies);

  // Show the bubble for Cookies.
  EXPECT_CALL(
      *cookies_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));

  control_->ShowContentSettingsBubble(
      ImageType::kCookies, /*is_pointer_interaction=*/true, base::DoNothing());

  // A mouse press immediately after closing should trigger suppression.
  // We mock last_tracked_bubble_type_ because in the pure test environment
  // lacking a native window, ShowContentSettingsBubbleImpl won't successfully
  // spawn a Widget, thus failing to set last_tracked_bubble_type_ organically.
  SetCurrentBubbleType(ImageType::kCookies);
  CloseBubble();
  control_->OnContentSettingImagePointerDown(ImageType::kCookies);

  // A non-mouse click (e.g., keyboard Enter) should NOT consume the suppression
  // flag and should successfully open the bubble (since keyboard interactions
  // always open the bubble and never trigger suppression).
  EXPECT_CALL(
      *cookies_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));
  control_->ShowContentSettingsBubble(
      ImageType::kCookies, /*is_pointer_interaction=*/false, base::DoNothing());

  // A true mouse click SHOULD consume the suppression flag and return early,
  // without calling CreateBubbleModelImpl.
  SetCurrentBubbleType(ImageType::kCookies);
  CloseBubble();
  control_->OnContentSettingImagePointerDown(ImageType::kCookies);
  EXPECT_CALL(*cookies_model, CreateBubbleModelImpl(testing::_, testing::_))
      .Times(0);
  base::test::TestFuture<
      base::expected<std::monostate, mojo_base::mojom::ErrorPtr>>
      future;
  control_->ShowContentSettingsBubble(ImageType::kCookies,
                                      /*is_pointer_interaction=*/true,
                                      future.GetCallback());
  // The callback should immediately complete with std::monostate without
  // showing anything.
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().has_value());

  // Clicking on a DIFFERENT chip should NOT suppress the new chip's bubble,
  // even if the previous chip's bubble was just closed.
  // We simulate opening kCookies, closing it, and then clicking kPopups.
  EXPECT_CALL(
      *cookies_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));
  control_->ShowContentSettingsBubble(
      ImageType::kCookies, /*is_pointer_interaction=*/true, base::DoNothing());
  SetCurrentBubbleType(ImageType::kCookies);
  CloseBubble();

  // Mouse press on kPopups. Since last_tracked_bubble_type_ is kCookies, it
  // should NOT suppress.
  control_->OnContentSettingImagePointerDown(ImageType::kPopups);

  // And the popups chip should successfully open.
  EXPECT_CALL(
      *popups_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));
  control_->ShowContentSettingsBubble(
      ImageType::kPopups, /*is_pointer_interaction=*/true, base::DoNothing());
}

TEST_F(WebUIContentSettingImageControlTest, TestPressed) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  models.push_back(std::move(cookies_model_ptr));

  auto popups_model_ptr = std::make_unique<MockContentSettingImageModel>(
      ImageType::kPopups, ContentSettingsType::POPUPS);
  models.push_back(std::move(popups_model_ptr));

  control_->InitForTesting(std::move(models));

  // Out of bounds index should return false.
  EXPECT_FALSE(control_->TestPressed(2));

  // Hidden model should return false.
  cookies_model->set_visible(false);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(control_->TestPressed(0));

  // When delegate specifies the image should be hidden, should return false.
  cookies_model->set_visible(true);
  delegate_->set_should_hide(true);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(control_->TestPressed(0));
  delegate_->set_should_hide(false);

  // Visible model should attempt to show bubble and return true.
  cookies_model->set_visible(true);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_CALL(
      *cookies_model,
      CreateBubbleModelImpl(delegate_->GetContentSettingBubbleModelDelegate(),
                            testing::Ref(web_contents()->GetPrimaryPage())))
      .WillOnce(testing::Return(
          testing::ByMove(std::unique_ptr<ContentSettingBubbleModel>())));
  EXPECT_TRUE(control_->TestPressed(0));
}

TEST_F(WebUIContentSettingImageControlTest, IsContentSettingImageVisible) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  models.push_back(std::move(cookies_model_ptr));

  control_->InitForTesting(std::move(models));

  // Out of bounds index should return false.
  EXPECT_FALSE(control_->IsContentSettingImageVisible(1));

  // Hidden model should return false.
  cookies_model->set_visible(false);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(control_->IsContentSettingImageVisible(0));

  // Visible model should return true.
  cookies_model->set_visible(true);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_TRUE(control_->IsContentSettingImageVisible(0));

  // When delegate specifies the image should be hidden, should return false.
  delegate_->set_should_hide(true);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(control_->IsContentSettingImageVisible(0));
}

TEST_F(WebUIContentSettingImageControlTest, AutoCloseBubbleWhenHidden) {
  std::vector<std::unique_ptr<ContentSettingImageModel>> models;
  auto cookies_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kCookies, ContentSettingsType::COOKIES);
  auto* cookies_model = cookies_model_ptr.get();
  cookies_model->set_visible(true);
  models.push_back(std::move(cookies_model_ptr));

  auto notifications_model_ptr = std::make_unique<FakeContentSettingImageModel>(
      ImageType::kNotifications, ContentSettingsType::NOTIFICATIONS);
  auto* notifications_model = notifications_model_ptr.get();
  notifications_model->set_visible(true);
  models.push_back(std::move(notifications_model_ptr));

  control_->InitForTesting(std::move(models));
  control_->ProcessContentSettingState(web_contents());

  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->Show();

  // Hiding one model does not close a different model's bubble.
  ObserveBubbleWidget(widget.get(), ImageType::kCookies);
  ASSERT_TRUE(control_->IsBubbleShowing(0));
  notifications_model->set_visible(false);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(widget->IsClosed());
  EXPECT_TRUE(control_->IsBubbleShowing(0));

  // Hiding the model whose bubble is open closes that bubble.
  notifications_model->set_visible(true);
  control_->ProcessContentSettingState(web_contents());
  ObserveBubbleWidget(widget.get(), ImageType::kNotifications);
  ASSERT_TRUE(control_->IsBubbleShowing(1));

  views::test::WidgetDestroyedWaiter bubble_destroyed_waiter(widget.get());
  notifications_model->set_visible(false);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_TRUE(widget->IsClosed());
  bubble_destroyed_waiter.Wait();
  EXPECT_FALSE(control_->IsBubbleShowing(1));
}

TEST_F(WebUIContentSettingImageControlTest,
       AutoOpenBubble_DeferredUntilLocationBarElementShown) {
  DeferredAutoOpenTestContext ctx(this);

  // Process state: kLocationBarElementId is not yet shown, so bubble show is
  // deferred.
  auto state = control_->ProcessContentSettingState(web_contents());
  EXPECT_EQ(1u, state.size());
  EXPECT_TRUE(pending_bubble_type().has_value());
  EXPECT_EQ(ImageType::kCookies, *pending_bubble_type());
  EXPECT_FALSE(control_->IsBubbleShowing(0));

  // Now show the location bar view with kLocationBarElementId.
  auto* location_bar_view =
      ctx.widget->SetContentsView(std::make_unique<views::View>());
  location_bar_view->SetProperty(views::kElementIdentifierKey,
                                 kLocationBarElementId);
  ctx.widget->Show();

  // Once shown, the deferred callback should have executed and opened the
  // bubble.
  EXPECT_FALSE(pending_bubble_type().has_value());
  EXPECT_TRUE(control_->IsBubbleShowing(0));
}

TEST_F(WebUIContentSettingImageControlTest,
       AutoOpenBubble_DeferredCanceledOnTabSwitch) {
  DeferredAutoOpenTestContext ctx(this);

  control_->ProcessContentSettingState(web_contents());
  EXPECT_TRUE(pending_bubble_type().has_value());

  // Switch to another WebContents which does not request auto-open.
  ctx.cookies_model->set_should_auto_open_bubble(false);
  std::unique_ptr<content::WebContents> other_web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  control_->ProcessContentSettingState(other_web_contents.get());
  EXPECT_FALSE(pending_bubble_type().has_value());
}

TEST_F(WebUIContentSettingImageControlTest,
       AutoOpenBubble_DeferredCanceledWhenIconHidden) {
  DeferredAutoOpenTestContext ctx(this);

  control_->ProcessContentSettingState(web_contents());
  EXPECT_TRUE(pending_bubble_type().has_value());

  // Hide the model.
  ctx.cookies_model->set_visible(false);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(pending_bubble_type().has_value());
}

TEST_F(WebUIContentSettingImageControlTest,
       AutoOpenBubble_DeferredCanceledWhenAutoOpenBecomesFalse) {
  DeferredAutoOpenTestContext ctx(this);

  control_->ProcessContentSettingState(web_contents());
  EXPECT_TRUE(pending_bubble_type().has_value());

  // The model remains visible, but no longer requests auto-open.
  ctx.cookies_model->set_should_auto_open_bubble(false);
  control_->ProcessContentSettingState(web_contents());
  EXPECT_FALSE(pending_bubble_type().has_value());
}
