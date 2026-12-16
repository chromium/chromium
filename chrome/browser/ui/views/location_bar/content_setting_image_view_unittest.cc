// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_view_delegate.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/color/color_id.h"
#include "ui/color/color_variant.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

using ::testing::_;

class TestDelegate : public IconLabelBubbleView::Delegate,
                     public ContentSettingImageViewDelegate {
 public:
  explicit TestDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {}

  void set_web_contents(content::WebContents* web_contents) {
    web_contents_ = web_contents;
  }

  // IconLabelBubbleView::Delegate:
  SkColor GetIconLabelBubbleSurroundingForegroundColor() const override {
    return SK_ColorBLACK;
  }
  SkColor GetIconLabelBubbleBackgroundColor() const override {
    return SK_ColorWHITE;
  }

  // ContentSettingImageViewDelegate:
  bool ShouldHideContentSettingImage() override { return false; }
  content::WebContents* GetContentSettingWebContents() override {
    return web_contents_;
  }
  ContentSettingBubbleModelDelegate* GetContentSettingBubbleModelDelegate()
      override {
    return nullptr;
  }

 private:
  raw_ptr<content::WebContents> web_contents_;
};

class FakeBubbleModel : public ContentSettingBubbleModel {
 public:
  FakeBubbleModel(Delegate* delegate, content::Page& page)
      : ContentSettingBubbleModel(delegate, page) {}
};

class FakeContentSettingImageModel : public ContentSettingSimpleImageModel {
 public:
  FakeContentSettingImageModel()
      : ContentSettingSimpleImageModel(
            ImageType::kNotifications,
            ContentSettingsType::NOTIFICATIONS,
            /*image_type_should_notify_accessibility=*/true) {
    SetIcon(ContentSettingsType::NOTIFICATIONS, /*blocked=*/false);
    set_accessibility_string_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  }

  void set_visible(bool visible) { visible_ = visible; }
  void set_label_string_id(int string_id) { label_string_id_ = string_id; }
  void set_accessibility_id(int string_id) { accessibility_id_ = string_id; }
  void set_tooltip_text(const std::u16string& tooltip) {
    tooltip_text_ = tooltip;
  }
  void set_promo_key(std::optional<std::string> promo_key) {
    promo_key_ = std::move(promo_key);
  }

 protected:
  bool UpdateAndGetVisibility(content::WebContents* web_contents) override {
    set_explanatory_string_id(0);
    set_accessibility_string_id(0);
    set_tooltip(std::u16string());
    if (!visible_) {
      return false;
    }
    set_explanatory_string_id(label_string_id_);
    set_accessibility_string_id(accessibility_id_);
    set_tooltip(tooltip_text_);
    if (promo_key_) {
      set_promo_params(user_education::FeaturePromoParams(
          feature_engagement::kIPHPwaQuietNotificationFeature, *promo_key_));
    }
    return true;
  }

  std::unique_ptr<ContentSettingBubbleModel> CreateBubbleModelImpl(
      ContentSettingBubbleModel::Delegate* delegate,
      content::Page& page) override {
    return std::make_unique<FakeBubbleModel>(delegate, page);
  }

 private:
  bool visible_ = false;
  int label_string_id_ = 0;
  int accessibility_id_ = IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT;
  std::u16string tooltip_text_;
  std::optional<std::string> promo_key_;
};

class ContentSettingImageViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    delegate_ = std::make_unique<TestDelegate>(web_contents_.get());
    browser_window_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    user_education_ =
        std::make_unique<testing::NiceMock<MockBrowserUserEducationInterface>>(
            browser_window_.get());

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    container_ = widget_->SetContentsView(std::make_unique<views::View>());
    widget_->Show();
  }

  void TearDown() override {
    container_ = nullptr;
    widget_.reset();
    user_education_.reset();
    browser_window_.reset();
    delegate_.reset();
    web_contents_.reset();
    ChromeViewsTestBase::TearDown();
  }

  std::pair<ContentSettingImageView*, FakeContentSettingImageModel*>
  AddContentSettingImageView() {
    auto model = std::make_unique<FakeContentSettingImageModel>();
    FakeContentSettingImageModel* model_ptr = model.get();
    ContentSettingImageView* view =
        container_->AddChildView(std::make_unique<ContentSettingImageView>(
            std::move(model), delegate_.get(), delegate_.get(),
            browser_window_.get(), gfx::FontList()));
    return {view, model_ptr};
  }

 protected:
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<TestDelegate> delegate_;
  std::unique_ptr<MockBrowserWindowInterface> browser_window_;
  std::unique_ptr<MockBrowserUserEducationInterface> user_education_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> container_ = nullptr;
};

// When an icon has a promo and no explanatory label, the promo is shown
// immediately in Update() and not requested again until the icon hides.
TEST_F(ContentSettingImageViewTest, PromoShownImmediatelyWithoutAnimation) {
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);
  model->set_promo_key("test_app_id");

  EXPECT_CALL(*user_education_, MaybeShowFeaturePromo(_))
      .WillOnce([](user_education::FeaturePromoParams params) {
        EXPECT_EQ(&params.feature.get(),
                  &feature_engagement::kIPHPwaQuietNotificationFeature);
        EXPECT_EQ(params.key, "test_app_id");
        return true;
      });
  view->Update();
  EXPECT_TRUE(view->GetVisible());
  EXPECT_FALSE(view->ShouldShowLabel());
  testing::Mock::VerifyAndClearExpectations(user_education_.get());

  // Subsequent updates while the icon stays visible do not re-trigger the
  // promo.
  EXPECT_CALL(*user_education_, MaybeShowFeaturePromo(_)).Times(0);
  view->Update();
  testing::Mock::VerifyAndClearExpectations(user_education_.get());

  // Hiding and re-showing the icon allows the promo to be requested again.
  model->set_visible(false);
  view->Update();
  EXPECT_FALSE(view->GetVisible());

  model->set_visible(true);
  EXPECT_CALL(*user_education_, MaybeShowFeaturePromo(_)).Times(1);
  view->Update();
}

// When an icon has both an explanatory label animation and a promo, the promo
// waits for the label animation to finish (and is not prematurely triggered by
// a second view sharing the same WebContents, such as a PWA's hidden location
// bar).
TEST_F(ContentSettingImageViewTest, PromoDeferredUntilAnimationEnds) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  auto reduced_motion_reset =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(false);

  auto [primary_view, primary_model] = AddContentSettingImageView();
  auto [secondary_view, secondary_model] = AddContentSettingImageView();
  for (FakeContentSettingImageModel* model : {primary_model, secondary_model}) {
    model->set_visible(true);
    model->set_label_string_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
    model->set_promo_key("test_app_id");
  }

  EXPECT_CALL(*user_education_, MaybeShowFeaturePromo(_)).Times(0);
  primary_view->Update();
  secondary_view->Update();
  EXPECT_TRUE(primary_view->is_animating_label());
  EXPECT_TRUE(primary_view->ShouldShowLabel());
  testing::Mock::VerifyAndClearExpectations(user_education_.get());

  EXPECT_CALL(*user_education_, MaybeShowFeaturePromo(_))
      .WillOnce([](user_education::FeaturePromoParams params) {
        EXPECT_EQ(&params.feature.get(),
                  &feature_engagement::kIPHPwaQuietNotificationFeature);
        EXPECT_EQ(params.key, "test_app_id");
        return true;
      });
  gfx::AnimationTestApi animation(&primary_view->slide_animation_for_testing());
  base::TimeTicks now = base::TimeTicks::Now();
  animation.SetStartTime(now);
  animation.Step(now + base::Seconds(5));
  EXPECT_FALSE(primary_view->is_animating_label());
  EXPECT_FALSE(primary_view->ShouldShowLabel());
}

// When animations are disabled on the view, the promo is shown immediately in
// Update() even if the model specifies an explanatory label.
TEST_F(ContentSettingImageViewTest,
       PromoShownImmediatelyWhenAnimationDisabled) {
  auto [view, model] = AddContentSettingImageView();
  view->disable_animation();
  model->set_visible(true);
  model->set_label_string_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  model->set_promo_key("test_app_id");

  EXPECT_CALL(*user_education_, MaybeShowFeaturePromo(_)).Times(1);
  view->Update();
  EXPECT_TRUE(view->GetVisible());
  EXPECT_FALSE(view->ShouldShowLabel());
}

TEST_F(ContentSettingImageViewTest, SetIconColorWithColorVariant) {
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);
  view->Update();

  const ui::ColorVariant color = ui::kColorDialogBackground;
  view->SetIconColor(color);
  EXPECT_EQ(view->GetIconColor(), color);
}

TEST_F(ContentSettingImageViewTest, SetIconColorWithColorVariantPreWidget) {
  auto model = std::make_unique<FakeContentSettingImageModel>();
  model->set_visible(true);
  ContentSettingImageView unparented_view(
      std::move(model), delegate_.get(), delegate_.get(), browser_window_.get(),
      gfx::FontList());
  EXPECT_FALSE(unparented_view.GetWidget());
  unparented_view.Update();
  // Calling `SetIconColor()` with a logical `ColorId` when unparented
  // (`GetColorProvider()` is null) falls back to the default foreground color
  // without crashing.
  unparented_view.SetIconColor(ui::kColorDialogBackground);
  EXPECT_EQ(unparented_view.GetIconColor(), ui::kColorDialogBackground);
  std::optional<ui::ImageModel> image_model =
      unparented_view.GetImageModel(views::Button::STATE_NORMAL);
  ASSERT_TRUE(image_model.has_value());
  EXPECT_FALSE(image_model->IsEmpty());
}

TEST_F(ContentSettingImageViewTest, AutoCloseBubbleWhenHidden) {
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);
  view->Update();
  ASSERT_TRUE(view->ShowBubbleImpl());
  ASSERT_TRUE(view->IsBubbleShowing());

  views::test::WidgetDestroyedWaiter bubble_destroyed_waiter(
      view->GetBubbleWidget());
  model->set_visible(false);
  view->Update();
  bubble_destroyed_waiter.Wait();
  EXPECT_FALSE(view->IsBubbleShowing());
}

TEST_F(ContentSettingImageViewTest, PaddingIncreasesInTouchMode) {
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);
  view->Update();
  ASSERT_TRUE(view->GetVisible());
  ASSERT_FALSE(view->ShouldShowLabel());

  const gfx::Insets non_touch_insets =
      GetLayoutInsets(LOCATION_BAR_PAGE_ACTION_ICON_PADDING);
  const gfx::Size expected_non_touch_size(20 + non_touch_insets.width(),
                                          20 + non_touch_insets.height());
  EXPECT_EQ(view->GetInsets(), non_touch_insets);
  EXPECT_EQ(view->GetPreferredSize(), expected_non_touch_size);
  EXPECT_EQ(view->GetMinimumSize(), expected_non_touch_size);

  {
    ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(true);
    const gfx::Insets touch_insets =
        GetLayoutInsets(LOCATION_BAR_PAGE_ACTION_ICON_PADDING);
    const gfx::Size expected_touch_size(20 + touch_insets.width(),
                                        20 + touch_insets.height());
    EXPECT_EQ(view->GetInsets(), touch_insets);
    EXPECT_EQ(view->GetPreferredSize(), expected_touch_size);
    EXPECT_EQ(view->GetMinimumSize(), expected_touch_size);

    // Also verify a newly constructed view in touch mode initializes its
    // border insets properly.
    auto [touch_view, touch_model] = AddContentSettingImageView();
    touch_model->set_visible(true);
    touch_view->Update();
    EXPECT_EQ(touch_view->GetInsets(), touch_insets);
    EXPECT_EQ(touch_view->GetPreferredSize(), expected_touch_size);
    EXPECT_EQ(touch_view->GetMinimumSize(), expected_touch_size);
  }

  EXPECT_EQ(view->GetInsets(), non_touch_insets);
  EXPECT_EQ(view->GetPreferredSize(), expected_non_touch_size);
  EXPECT_EQ(view->GetMinimumSize(), expected_non_touch_size);
}

TEST_F(ContentSettingImageViewTest, CustomBorderNotOverwritten) {
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);
  view->Update();

  // Non-location-bar hosts (e.g. PiP frames and web app titlebars) set a fixed
  // custom border.
  constexpr gfx::Insets kCustomInsets(4);
  view->SetBorder(views::CreateEmptyBorder(kCustomInsets));
  EXPECT_EQ(view->GetInsets(), kCustomInsets);

  // Calling UpdateBorder() explicitly or toggling touch mode must not overwrite
  // the custom border.
  view->UpdateBorder();
  EXPECT_EQ(view->GetInsets(), kCustomInsets);

  {
    ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(true);
    view->UpdateBorder();
    EXPECT_EQ(view->GetInsets(), kCustomInsets);
  }
}

TEST_F(ContentSettingImageViewTest,
       AccessibleNameUpdatesWhenExplanatoryLabelClears) {
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);
  model->set_accessibility_id(0);
  model->set_label_string_id(IDS_BLOCKED_DOWNLOADS_EXPLANATION);
  model->set_tooltip_text(
      l10n_util::GetStringUTF16(IDS_BLOCKED_DOWNLOAD_TITLE));

  view->Update();
  EXPECT_EQ(view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_BLOCKED_DOWNLOADS_EXPLANATION));

  model->set_label_string_id(0);
  model->set_tooltip_text(
      l10n_util::GetStringUTF16(IDS_ALLOWED_DOWNLOAD_TITLE));
  view->Update();
  EXPECT_EQ(view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_ALLOWED_DOWNLOAD_TITLE));
}

TEST_F(ContentSettingImageViewTest,
       AccessibleNameUpdatesAfterNotificationAndTabSwitch) {
  auto second_web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  auto [view, model] = AddContentSettingImageView();
  model->set_visible(true);

  model->set_accessibility_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  model->set_label_string_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  model->set_tooltip_text(
      l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));
  view->Update();
  EXPECT_EQ(view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT));

  // Same tab transitions to a different announcement ID after already being
  // notified.
  model->set_accessibility_id(IDS_ALLOWED_GEOLOCATION_MESSAGE);
  model->set_label_string_id(0);
  model->set_tooltip_text(
      l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
  view->Update();
  EXPECT_EQ(view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));

  // Tab B shows a different state.
  delegate_->set_web_contents(second_web_contents.get());
  model->set_accessibility_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  model->set_label_string_id(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT);
  model->set_tooltip_text(
      l10n_util::GetStringUTF16(IDS_BLOCKED_GEOLOCATION_MESSAGE));
  view->Update();
  EXPECT_EQ(view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_NOTIFICATIONS_OFF_EXPLANATORY_TEXT));

  // Switching back to Tab A (already notified) restores Tab A's accessible
  // name instead of keeping Tab B's stale name.
  delegate_->set_web_contents(web_contents_.get());
  model->set_accessibility_id(IDS_ALLOWED_GEOLOCATION_MESSAGE);
  model->set_label_string_id(0);
  model->set_tooltip_text(
      l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
  view->Update();
  EXPECT_EQ(view->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_ALLOWED_GEOLOCATION_MESSAGE));
}

}  // namespace
