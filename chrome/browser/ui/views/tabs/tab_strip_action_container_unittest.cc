// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/call_to_action/call_to_action_lock.h"
#include "chrome/browser/ui/tabs/tab_list_bridge.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_nudge_button.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/animation/animation_container.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/test/glic_user_session_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

// TODO(crbug.com/461140208): Re-enable failing tests on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE(test_name) DISABLED_##test_name
#else
#define MAYBE(test_name) test_name
#endif

namespace {
using testing::SizeIs;
const gfx::VectorIcon* GetButtonVectorIcon(const views::LabelButton* button) {
  const std::optional<ui::ImageModel>& image_model =
      button->GetImageModel(views::Button::STATE_NORMAL);
  if (!image_model.has_value() || !image_model->IsVectorIcon()) {
    return nullptr;
  }
  return image_model->GetVectorIcon().vector_icon();
}

constexpr gfx::Insets kTabStripBorderInsets = gfx::Insets::TLBR(6, 0, 7, 0);
constexpr gfx::Insets kUnsplitInsets = gfx::Insets::TLBR(6, 6, 6, 6);
constexpr gfx::Insets kSplitPrimaryInsets = gfx::Insets::TLBR(6, 11, 6, 2);
constexpr gfx::Insets kSplitSecondaryInsets = gfx::Insets::TLBR(6, 0, 6, 11);

int PaintedPillGap(const views::View* primary, const views::View* secondary) {
  return (secondary->x() + secondary->GetInsets().left()) -
         (primary->bounds().right() - primary->GetInsets().right());
}

void UpdateSplitUi(TabStripActionContainer* container,
                   glic::GlicSplitButtonUiState::SecondaryAction action,
                   std::u16string label = {}) {
  glic::GlicSplitButtonUiState state;
  state.secondary_action = action;
  state.secondary_label = std::move(label);
  container->UpdateGlicSplitButtonUi(state);
  container->MouseMovedOutOfHost();
}

void StepContainerExpansion(TabStripActionContainer* container,
                            base::TimeDelta delta) {
  ASSERT_TRUE(container->animation_session_for_testing());
  scoped_refptr<gfx::AnimationContainer> anim_container(container->container());
  ASSERT_TRUE(anim_container);
  gfx::AnimationContainerTestApi api(anim_container.get());
  api.IncrementTime(delta);
}
}  // namespace

class TabStripActionContainerTest : public ChromeViewsTestBase {
 public:
  explicit TabStripActionContainerTest(
      const std::vector<base::test::FeatureRef>& additional_features = {},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED)) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlic, {}},
        {features::kGlicActor, {}},
        {features::kGlicActorUi,
         {{features::kGlicActorUiTaskIconName, "true"}}}};
    for (const auto& feature : additional_features) {
      enabled_features.emplace_back(*feature, base::FieldTrialParams{});
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }
  TabStripActionContainerTest(const TabStripActionContainerTest&) = delete;
  TabStripActionContainerTest& operator=(const TabStripActionContainerTest&) =
      delete;
  ~TabStripActionContainerTest() override = default;

  void SetUp() override {
    raw_ptr<TestingProfileManager> testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PreProfileSetUp(
        testing_profile_manager->profile_manager());
#endif  // BUILDFLAG(IS_CHROMEOS)
    ChromeViewsTestBase::SetUp();
    profile_ = testing_profile_manager->CreateTestingProfile(
        TestingProfile::kDefaultProfileUserName);
    glic_test_environment_.SetupProfile(profile_.get());
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
  }

  void TearDown() override {
    tab_strip_action_container_.reset();
    glic_split_button_controller_.reset();
    browser_window_interface_.reset();
    tab_interface_.reset();
    tab_list_bridge_.reset();
    raw_web_contents_ = nullptr;
    tab_strip_model_.reset();

    web_contents_.reset();
    profile_ = nullptr;

    ChromeViewsTestBase::TearDown();

    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PostProfileTearDown();
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  Profile* GetProfile(bool use_otr_profile) {
    if (use_otr_profile) {
      return TestingProfile::Builder().BuildOffTheRecord(
          profile_.get(), Profile::OTRProfileID::CreateUniqueForTesting());
    }
    return profile_.get();
  }

  void BuildGlicContainer(bool use_otr_profile) {
    Profile* profile = GetProfile(use_otr_profile);

    tab_strip_model_ =
        std::make_unique<TabStripModel>(&tab_strip_model_delegate_, profile);

    tab_list_bridge_ =
        std::make_unique<TabListBridge>(*tab_strip_model_, data_host_);

    tab_interface_ = std::make_unique<tabs::MockTabInterface>();

    browser_window_interface_ = std::make_unique<MockBrowserWindowInterface>();
    ON_CALL(*browser_window_interface_, GetTabStripModel())
        .WillByDefault(::testing::Return(tab_strip_model_.get()));
    ON_CALL(*browser_window_interface_, GetProfile())
        .WillByDefault(::testing::Return(profile));
    ON_CALL(*browser_window_interface_, GetActiveTabInterface)
        .WillByDefault(::testing::Return(tab_interface_.get()));
    ON_CALL(*browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(data_host_));

    call_to_action_ =
        std::make_unique<CallToActionLock>(browser_window_interface_.get());

    ON_CALL(*tab_interface_, GetContents)
        .WillByDefault(::testing::Return(web_contents_.get()));

    raw_web_contents_ = web_contents_.get();
    tab_strip_model_->AppendWebContents(std::move(web_contents_),
                                        /*foreground=*/true);

    if (auto* glic_service = glic::GlicKeyedService::Get(profile)) {
      glic_split_button_controller_ =
          std::make_unique<glic::GlicSplitButtonController>(
              browser_window_interface_.get(), glic_service);
    }

    tab_strip_action_container_ = std::make_unique<TabStripActionContainer>(
        browser_window_interface_.get());
  }

 protected:
  glic::GlicUnitTestEnvironment glic_test_environment_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<TabListBridge> tab_list_bridge_;
  std::unique_ptr<glic::GlicSplitButtonController>
      glic_split_button_controller_;

  glic::GlicNudgeController* glic_nudge_controller() {
    return glic_split_button_controller_
               ? glic_split_button_controller_->nudge_controller()
               : nullptr;
  }
  std::unique_ptr<tabs::MockTabInterface> tab_interface_;
  std::unique_ptr<MockBrowserWindowInterface> browser_window_interface_;
  ui::UnownedUserDataHost data_host_;
  std::unique_ptr<CallToActionLock> call_to_action_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<views::View> locked_expansion_view_;
  std::unique_ptr<TabStripActionContainer> tab_strip_action_container_;

  content::WebContents* web_contents() { return raw_web_contents_; }

  void SimulateActiveTabChanged() {
    auto new_contents = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    tab_strip_model_->AppendWebContents(std::move(new_contents),
                                        /*foreground=*/true);
  }

 private:
  // Owned by TabStrip.

  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
#if BUILDFLAG(IS_CHROMEOS)
  ash::GlicUserSessionTestHelper glic_user_session_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  raw_ptr<content::WebContents> raw_web_contents_ = nullptr;
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
  tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_feature_initialization_;
};

TEST_F(TabStripActionContainerTest, MAYBE(GlicButtonDrawing)) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  EXPECT_TRUE(tab_strip_action_container_->GetGlicButtonForTesting());
}

TEST_F(TabStripActionContainerTest, GlicButtonUnsupportedProfile) {
  BuildGlicContainer(/*use_otr_profile=*/true);
  EXPECT_FALSE(tab_strip_action_container_->GetGlicButtonForTesting());
}

TEST_F(TabStripActionContainerTest,
       MAYBE(OrdersButtonsCorrectlyAtConstruction)) {
  BuildGlicContainer(/*use_otr_profile=*/false);

// TODO(crbug.com/437141881): Fix flaky tests on Mac.
// Mac doesn't have a separator, so the children sizes are different.
#if !BUILDFLAG(IS_MAC)
  ASSERT_THAT(tab_strip_action_container_->children(), SizeIs(3));

  ASSERT_EQ(tab_strip_action_container_->glic_actor_button_container(),
            tab_strip_action_container_->children()[0]);

  ASSERT_THAT(
      tab_strip_action_container_->glic_actor_button_container()->children(),
      SizeIs(2));
  ASSERT_EQ(tab_strip_action_container_->glic_secondary_button(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[1]);

  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting(),
            tab_strip_action_container_->children()[1]);
#endif  // !BUILDFLAG(IS_MAC)
}

TEST_F(TabStripActionContainerTest, MAYBE(OrdersButtonsCorrectlyWhenShown)) {
  BuildGlicContainer(/*use_otr_profile=*/false);

// TODO(crbug.com/437141881): Fix flaky tests on Mac.
// Mac doesn't have a separator, so the children sizes are different.
#if !BUILDFLAG(IS_MAC)

  // Before `ShowGlicSecondaryButton()` is called, `glic_button` is a direct
  // child `tab_strip_action_container_`. When `ShowGlicSecondaryButton()` is
  // called, `glic_button` is moved from being a direct child of
  // `tab_strip_action_container_` to being a child of
  // `glic_actor_button_container()`.
  tab_strip_action_container_->ShowGlicSecondaryButton();
  ASSERT_THAT(tab_strip_action_container_->children(), SizeIs(2));

  ASSERT_EQ(tab_strip_action_container_->glic_actor_button_container(),
            tab_strip_action_container_->children()[0]);

  ASSERT_THAT(
      tab_strip_action_container_->glic_actor_button_container()->children(),
      SizeIs(3));

  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[1]);
  ASSERT_EQ(tab_strip_action_container_->glic_secondary_button(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[2]);

#endif  // !BUILDFLAG(IS_MAC)
}

class TabStripActionContainerActivityHubTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerActivityHubTest()
      : TabStripActionContainerTest(
            {features::kGlicActivityHub, features::kRoundedIcons}) {}
};

TEST_F(TabStripActionContainerActivityHubTest,
       OrdersButtonsCorrectlyWhenChevronShown) {
  BuildGlicContainer(/*use_otr_profile=*/false);

  glic::GlicSplitButtonUiState state;
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);

  EXPECT_TRUE(
      tab_strip_action_container_->glic_secondary_button()->GetVisible());
  // Mac omits the trailing FrameSeparator in TabStripActionContainer.
  ASSERT_THAT(tab_strip_action_container_->children(),
              SizeIs(BUILDFLAG(IS_MAC) ? 1 : 2));
  ASSERT_EQ(tab_strip_action_container_->glic_actor_button_container(),
            tab_strip_action_container_->children()[0]);

  ASSERT_THAT(
      tab_strip_action_container_->glic_actor_button_container()->children(),
      SizeIs(3));
  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[1]);
  ASSERT_EQ(tab_strip_action_container_->glic_secondary_button(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[2]);
}

TEST_F(TabStripActionContainerActivityHubTest,
       UpdateGlicSplitButtonUiTransitions) {
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);

  auto* primary_button = tab_strip_action_container_->GetGlicButtonForTesting();
  ASSERT_TRUE(primary_button);
  const std::u16string default_label(primary_button->GetText());
  ASSERT_FALSE(default_label.empty());
  auto* secondary_button = tab_strip_action_container_->glic_secondary_button();
  ASSERT_TRUE(secondary_button);

  // 1. Show kChevron while a primary prompt suggestion nudge is active: the
  // primary nudge stays intact alongside the chevron.
  glic_nudge_controller()->UpdateNudgeLabel(
      web_contents(), "Summarize", /*prompt_suggestion=*/"Summarize",
      /*activity=*/std::nullopt, base::NullCallback());
  ASSERT_TRUE(tab_strip_action_container_->GetIsShowingGlicNudge());
  ASSERT_EQ(primary_button->GetText(), u"Summarize");

  glic::GlicSplitButtonUiState state;
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(secondary_button->GetText(), u"");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));
  EXPECT_TRUE(tab_strip_action_container_->GetIsShowingGlicNudge());
  EXPECT_EQ(primary_button->GetText(), u"Summarize");

  // 2. Transition from kChevron to kText dismisses the primary nudge and
  // collapses the primary button.
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kCursorSpark;
  state.secondary_label = u"Check task";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(tab_strip_action_container_->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Check task");
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Check task");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);
  EXPECT_FALSE(tab_strip_action_container_->GetIsShowingGlicNudge());
  EXPECT_EQ(primary_button->GetText(), u"");

  // 3. Transition from kText back to kChevron clears the secondary label and
  // expands the primary button back to its default label.
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
  state.secondary_icon = glic::GlicSplitButtonUiState::SecondaryIcon::kNone;
  state.secondary_label = u"";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(secondary_button->GetText(), u"");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));
  EXPECT_EQ(primary_button->GetText(), default_label);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !tab_strip_action_container_->GetIsShowingGlicSecondaryNudge();
  }));

  // 4. Transition from kChevron to kNone hides the secondary button.
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kNone;
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !secondary_button->GetVisible(); }));
}

TEST_F(TabStripActionContainerActivityHubTest,
       UpdateGlicSplitButtonUiPerAlertIconsAndTooltips) {
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);

  auto* secondary_button = tab_strip_action_container_->glic_secondary_button();
  ASSERT_TRUE(secondary_button);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));

  // Transition directly across kText alerts while the nudge remains open.
  glic::GlicSplitButtonUiState state;
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
  state.secondary_label = u"Response ready";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(tab_strip_action_container_->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kChatSparkIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Response ready");

  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kTaskSpark;
  state.secondary_label = u"2 tasks done";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kTaskSparkIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(), u"2 tasks done");

  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kCursorSpark;
  state.secondary_label = u"Check your task";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Check your task");

  // Reverting to kChevron restores chevron icon and Activity Hub tooltip.
  state.secondary_action =
      glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
  state.secondary_icon = glic::GlicSplitButtonUiState::SecondaryIcon::kNone;
  state.secondary_label = u"";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));
}

class TabStripActionContainerActivityHubLegacyIconsTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerActivityHubLegacyIconsTest()
      : TabStripActionContainerTest(
            {features::kGlicActivityHub},
            {features::kRoundedIcons, features::kDesktopGlowUp}) {}
};

TEST_F(TabStripActionContainerActivityHubLegacyIconsTest,
       TaskSparkUsesOldIconWhenRoundedIconsDisabled) {
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);

  auto* secondary_button = tab_strip_action_container_->glic_secondary_button();
  ASSERT_TRUE(secondary_button);

  glic::GlicSplitButtonUiState state;
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kTaskSpark;
  state.secondary_label = u"Task done";
  tab_strip_action_container_->UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(tab_strip_action_container_->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kTaskSparkOldIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Task done");
}

TEST_F(TabStripActionContainerTest,
       LegacySecondaryButtonDefaultIconAndTooltip) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  auto* secondary_button = tab_strip_action_container_->glic_secondary_button();
  ASSERT_TRUE(secondary_button);
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_ACTOR_TASK_INDICATOR_TOOLTIP));

  tab_strip_action_container_->ShowGlicSecondaryButton();
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_ACTOR_TASK_INDICATOR_TOOLTIP));
}

TEST_F(TabStripActionContainerActivityHubTest,
       SplitButtonBordersWithNormalAnimations) {
  gfx::ScopedAnimationDurationScaleMode normal_animations(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  auto* primary_button = container->GetGlicButtonForTesting();
  auto* secondary_button = container->glic_secondary_button();
  ASSERT_TRUE(primary_button);
  ASSERT_TRUE(secondary_button);
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);

  // Transition hidden -> kChevron: FlexLayout hides the 0-width secondary
  // button, and HorizontalTabStripRegionView calls UpdateButtonBorders() before
  // LayoutRootViewIfNecessary().
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(secondary_button->GetVisible());

  StepContainerExpansion(container, base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  StepContainerExpansion(container, base::Milliseconds(250));
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  StepContainerExpansion(container, base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());

  // Transition hidden -> kText ("Check task") -> kNone.
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Check task");
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);
  StepContainerExpansion(container, base::Milliseconds(500));

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  EXPECT_FALSE(container->animation_session_for_testing());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
}

TEST_F(TabStripActionContainerActivityHubTest,
       SplitButtonBordersWithZeroDurationAnimations) {
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  widget->GetRootView()->SetVisible(false);
  container->UpdateButtonBorders(kTabStripBorderInsets);

  auto* primary_button = container->GetGlicButtonForTesting();
  auto* secondary_button = container->glic_secondary_button();
  ASSERT_TRUE(primary_button);
  ASSERT_TRUE(secondary_button);
  EXPECT_FALSE(container->IsDrawn());
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  EXPECT_FALSE(secondary_button->IsDrawn());
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);

  widget->GetRootView()->SetVisible(true);
  widget->Show();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return container->animation_session_for_testing() == nullptr; }));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return container->animation_session_for_testing() == nullptr; }));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);

  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Response ready");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return container->animation_session_for_testing() == nullptr; }));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return container->animation_session_for_testing() == nullptr; }));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
}

TEST_F(TabStripActionContainerTest, SplitButtonBordersWithoutActivityHub) {
  gfx::ScopedAnimationDurationScaleMode normal_animations(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  auto* primary_button = container->GetGlicButtonForTesting();
  auto* secondary_button = container->glic_secondary_button();
  ASSERT_TRUE(primary_button);
  ASSERT_TRUE(secondary_button);
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);

  container->ShowGlicSecondaryButton();
  EXPECT_TRUE(primary_button->GetText().empty());
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);

  StepContainerExpansion(container, base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  StepContainerExpansion(container, base::Milliseconds(250));
  container->HideGlicSecondaryButton();
  StepContainerExpansion(container, base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
}
TEST_F(TabStripActionContainerTest, MAYBE(GlicButtonUpdateLabel)) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  glic_nudge_controller()->UpdateNudgeLabel(
      web_contents(), "TEST", /*prompt_suggestion=*/std::nullopt,
      /*activity=*/std::nullopt, base::NullCallback());
  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting()->GetText(),
            u"TEST");
}

TEST_F(TabStripActionContainerTest, MAYBE(GlicButtonHideNudgeOnTabChange)) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  ASSERT_FALSE(tab_strip_action_container_->GetIsShowingGlicNudge());

  glic_nudge_controller()->UpdateNudgeLabel(
      web_contents(), "TEST", /*prompt_suggestion=*/std::nullopt,
      /*activity=*/std::nullopt, base::NullCallback());
  ASSERT_TRUE(tab_strip_action_container_->GetIsShowingGlicNudge());
  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting()->GetText(),
            u"TEST");

  SimulateActiveTabChanged();
  ASSERT_FALSE(tab_strip_action_container_->GetIsShowingGlicNudge());
  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting()->GetText(),
            u"Ask Gemini");
}

#if !BUILDFLAG(IS_MAC)
class TabStripActionContainerWithToolbarButtonTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerWithToolbarButtonTest()
      : TabStripActionContainerTest(
            {features::kGlicHorizontalTabToolbarButton}) {}
};

TEST_F(TabStripActionContainerWithToolbarButtonTest,
       SeparatorHiddenWhenToolbarButtonEnabled) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  EXPECT_EQ(tab_strip_action_container_->GetGlicButtonForTesting(), nullptr);
  ASSERT_TRUE(tab_strip_action_container_->GetSeparatorForTesting());
  EXPECT_FALSE(
      tab_strip_action_container_->GetSeparatorForTesting()->GetVisible());
  tab_strip_action_container_->SetGlicShowState(true);
  EXPECT_FALSE(
      tab_strip_action_container_->GetSeparatorForTesting()->GetVisible());
}

TEST_F(TabStripActionContainerTest, SeparatorVisibilityFollowsGlicButton) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  ASSERT_TRUE(tab_strip_action_container_->GetSeparatorForTesting());
  tab_strip_action_container_->SetGlicShowState(true);
  EXPECT_TRUE(
      tab_strip_action_container_->GetSeparatorForTesting()->GetVisible());

  tab_strip_action_container_->SetGlicShowState(false);
  EXPECT_FALSE(
      tab_strip_action_container_->GetSeparatorForTesting()->GetVisible());
}
#endif  // !BUILDFLAG(IS_MAC)
