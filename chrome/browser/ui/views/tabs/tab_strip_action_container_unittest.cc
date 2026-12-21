// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/paint/display_item_list.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/call_to_action/call_to_action_lock.h"
#include "chrome/browser/ui/tabs/tab_list_bridge.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/glic/wayfinding_cue.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_nudge_button.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/paint_context.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/animation/animation_container.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_highlight.h"
#include "ui/views/animation/ink_drop_impl.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/animation/test/ink_drop_impl_test_api.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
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
constexpr int kExpectedSeparatorWidth = BUILDFLAG(IS_MAC) ? 0 : 12;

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

class SecondaryButtonAnimationStepper {
 public:
  SecondaryButtonAnimationStepper(
      glic::TabStripGlicActorTaskIcon* secondary_button,
      views::LabelButton* primary_button = nullptr)
      : secondary_button_(secondary_button),
        anim_container_(base::MakeRefCounted<gfx::AnimationContainer>()) {
    secondary_button_->GetExpansionAnimationForTesting()->SetContainer(
        anim_container_.get());
    if (auto* nudge_primary =
            views::AsViewClass<TabStripNudgeButton>(primary_button)) {
      nudge_primary->GetExpansionAnimationForTesting()->SetContainer(
          anim_container_.get());
    }
  }

  void Step(base::TimeDelta delta) {
    ASSERT_TRUE(secondary_button_->IsAnimating());
    gfx::AnimationContainerTestApi api(anim_container_.get());
    api.IncrementTime(delta);
  }

 private:
  raw_ptr<glic::TabStripGlicActorTaskIcon> secondary_button_;
  scoped_refptr<gfx::AnimationContainer> anim_container_;
};

// Returns the agent tab strip buttons in `container`.
std::vector<agents::AgentTabStripButton*> GetAgentButtons(
    views::View* container) {
  std::vector<agents::AgentTabStripButton*> buttons;
  for (views::View* child : container->children()) {
    if (auto* button = views::AsViewClass<agents::AgentTabStripButton>(child)) {
      buttons.push_back(button);
    }
  }
  return buttons;
}
}  // namespace

class TabStripActionContainerTest : public ChromeViewsTestBase {
 public:
  explicit TabStripActionContainerTest(
      const std::vector<base::test::FeatureRefAndParams>& additional_features =
          {},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED)) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlic, {}},
        {features::kGlicActor, {}},
        {features::kGlicActorUi,
         {{features::kGlicActorUiTaskIconName, "true"}}}};
    for (const auto& feature : additional_features) {
      enabled_features.push_back(feature);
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
      SizeIs(1));
  ASSERT_EQ(tab_strip_action_container_->glic_secondary_button(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[0]);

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
      SizeIs(2));

  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[0]);
  ASSERT_EQ(tab_strip_action_container_->glic_secondary_button(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[1]);

#endif  // !BUILDFLAG(IS_MAC)
}

class TabStripActionContainerActivityHubTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerActivityHubTest()
      : TabStripActionContainerTest({{features::kGlicActivityHub, {}},
                                     {features::kRoundedIcons, {}}}) {}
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
      SizeIs(2));
  ASSERT_EQ(tab_strip_action_container_->GetGlicButtonForTesting(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[0]);
  ASSERT_EQ(tab_strip_action_container_->glic_secondary_button(),
            tab_strip_action_container_->glic_actor_button_container()
                ->children()[1]);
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
            {{features::kGlicActivityHub, {}}},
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
  SecondaryButtonAnimationStepper stepper(secondary_button, primary_button);
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);

  // 1. Transition hidden -> kChevron: starts at GetInsets().width() (0 painted
  // pill width) so the outer right border remains intact from frame 0.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(secondary_button->width(), secondary_button->GetInsets().width());
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  stepper.Step(base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  stepper.Step(base::Milliseconds(250));
  EXPECT_FALSE(secondary_button->IsAnimating());
  const int icon_width = secondary_button->GetPreferredSize().width();
  EXPECT_GT(icon_width, 0);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(125));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);

  stepper.Step(base::Milliseconds(125));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(primary_button->parent(), container);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 2. Smooth pixel-width reversal kShow -> kHide must continue from the
  // current interpolated width without snapping.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  stepper.Step(base::Milliseconds(250));
  const int mid_show_width = secondary_button->GetPreferredSize().width();
  EXPECT_GT(mid_show_width, 0);
  EXPECT_LT(mid_show_width, icon_width);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  EXPECT_EQ(secondary_button->target_width_state(),
            glic::TabStripGlicActorTaskIcon::WidthState::kHidden);
  EXPECT_TRUE(secondary_button->IsAnimating());
  EXPECT_EQ(secondary_button->GetPreferredSize().width(), mid_show_width);
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);

  stepper.Step(base::Milliseconds(250));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 3. Hover-locked kWillShow cancelled by kNone must not collapse the primary
  // button, set secondary text, or fire after mouse exit.
  ui::test::EventGenerator event_generator(GetContext(),
                                           widget->GetNativeWindow());
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_label = u"Check task";
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_FALSE(secondary_button->IsAnimating());
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_TRUE(secondary_button->GetText().empty());
  EXPECT_FALSE(primary_button->GetText().empty());

  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kNone;
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_FALSE(secondary_button->IsAnimating());
  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 4. External modal UI lock snaps icon show/hide without animation and blocks
  // secondary nudge expansion and primary button collapse.
  {
    std::unique_ptr<ScopedTabStripModalUI> external_lock =
        tab_strip_model_->ShowModalUI();
    ASSERT_FALSE(tab_strip_model_->CanShowModalUI());

    UpdateSplitUi(container,
                  glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
    EXPECT_FALSE(secondary_button->IsAnimating());
    EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
    EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
    widget->LayoutRootViewIfNecessary();
    EXPECT_TRUE(secondary_button->GetVisible());
    EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

    UpdateSplitUi(container,
                  glic::GlicSplitButtonUiState::SecondaryAction::kText,
                  u"Blocked nudge");
    EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
    EXPECT_FALSE(secondary_button->IsAnimating());
    EXPECT_TRUE(secondary_button->GetText().empty());
    EXPECT_EQ(GetButtonVectorIcon(secondary_button),
              &vector_icons::kKeyboardArrowDownIcon);
    EXPECT_FALSE(primary_button->GetText().empty());

    UpdateSplitUi(container,
                  glic::GlicSplitButtonUiState::SecondaryAction::kNone);
    EXPECT_FALSE(secondary_button->IsAnimating());
    EXPECT_FALSE(secondary_button->GetVisible());
    EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  }
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 5. Transition hidden -> kText ("Check task"), collapse mid-slide via
  // UpdateSplitButtonUi(kChevron), then re-trigger kText ("Response ready")
  // mid-collapse. Verify label opacity fade, deferred icon swap, and smooth
  // primary button width reversal without snapping.
  const int full_primary_width = primary_button->GetPreferredSize().width();
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Check task");
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(secondary_button->width(), secondary_button->GetInsets().width());
  EXPECT_FLOAT_EQ(secondary_button->GetLabelOpacityForTesting(), 0.0f);

  stepper.Step(base::Milliseconds(500));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Check task");
  EXPECT_FLOAT_EQ(secondary_button->GetLabelOpacityForTesting(), 1.0f);
  const std::optional<ui::ImageModel> nudge_icon_model =
      secondary_button->GetImageModel(views::Button::STATE_NORMAL);
  const int collapsed_primary_width =
      primary_button->GetPreferredSize().width();
  EXPECT_LT(collapsed_primary_width, full_primary_width);
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);
  const int nudge_width = secondary_button->GetPreferredSize().width();
  EXPECT_GT(nudge_width, icon_width);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  EXPECT_EQ(secondary_button->target_width_state(),
            glic::TabStripGlicActorTaskIcon::WidthState::kIcon);
  EXPECT_TRUE(secondary_button->IsAnimating());
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
  // Leading icon stays on the nudge icon while collapsing to kIcon.
  EXPECT_EQ(secondary_button->GetImageModel(views::Button::STATE_NORMAL),
            nudge_icon_model);
  stepper.Step(base::Milliseconds(100));
  EXPECT_TRUE(secondary_button->IsAnimating());
  EXPECT_FLOAT_EQ(secondary_button->GetLabelOpacityForTesting(), 0.0f);
  EXPECT_EQ(secondary_button->GetImageModel(views::Button::STATE_NORMAL),
            nudge_icon_model);
  const int mid_collapse_width = secondary_button->GetPreferredSize().width();
  EXPECT_GT(mid_collapse_width, icon_width);
  EXPECT_LT(mid_collapse_width, nudge_width);
  const int mid_expand_primary_width =
      primary_button->GetPreferredSize().width();
  EXPECT_GT(mid_expand_primary_width, collapsed_primary_width);
  EXPECT_LT(mid_expand_primary_width, full_primary_width);

  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Response ready");
  EXPECT_EQ(secondary_button->GetPreferredSize().width(), mid_collapse_width);
  EXPECT_EQ(primary_button->GetPreferredSize().width(),
            mid_expand_primary_width);
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_TRUE(primary_button->GetText().empty());
  EXPECT_EQ(secondary_button->GetText(), u"Response ready");
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);

  stepper.Step(base::Milliseconds(500));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Response ready");
  EXPECT_FLOAT_EQ(secondary_button->GetLabelOpacityForTesting(), 1.0f);
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  // Full kText -> kChevron collapse applies the chevron icon upon completion.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  stepper.Step(base::Milliseconds(500));
  EXPECT_FALSE(secondary_button->IsAnimating());
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(primary_button->parent(), container);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 6. Hiding right after kChevron starts at 0 painted width finalizes
  // synchronously.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(secondary_button->width(), secondary_button->GetInsets().width());
  EXPECT_EQ(primary_button->parent(), container->glic_actor_button_container());

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  EXPECT_FALSE(secondary_button->IsAnimating());
  EXPECT_EQ(primary_button->parent(), container);
  EXPECT_FALSE(container->glic_actor_button_container()->GetVisible());
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 7. Smooth pixel-width reversal kHide -> kShow preserves current width.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  stepper.Step(base::Milliseconds(500));
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(125));
  const int mid_hide_width = secondary_button->GetPreferredSize().width();
  EXPECT_GT(mid_hide_width, 0);
  EXPECT_LT(mid_hide_width, icon_width);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  EXPECT_EQ(secondary_button->target_width_state(),
            glic::TabStripGlicActorTaskIcon::WidthState::kIcon);
  EXPECT_TRUE(secondary_button->IsAnimating());
  EXPECT_EQ(secondary_button->GetPreferredSize().width(), mid_hide_width);
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);

  stepper.Step(base::Milliseconds(500));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 8. Mid-kShow kText -> kChevron -> kText ("Updated label") transitions
  // cleanly without leaking the modal UI lock.
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Check task");
  stepper.Step(base::Milliseconds(100));
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Updated label");
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Updated label");
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);

  stepper.Step(base::Milliseconds(500));
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 9. Interrupting an active primary nudge with secondary kText under normal
  // animations hides primary close_button immediately.
  auto* nudge_primary = views::AsViewClass<TabStripNudgeButton>(primary_button);
  ASSERT_TRUE(nudge_primary);
  glic_nudge_controller()->UpdateNudgeLabel(
      web_contents(), "Summarize", /*prompt_suggestion=*/"Summarize",
      /*activity=*/std::nullopt, base::NullCallback());
  ASSERT_TRUE(nudge_primary->close_button_for_testing()->GetVisible());
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Check task");
  EXPECT_FALSE(nudge_primary->close_button_for_testing()->GetVisible());
  stepper.Step(base::Milliseconds(500));

  // 10. Staging kWillShow while hovered during a kNudge -> kIcon collapse
  // preserves the staged nudge label and icon after collapse finishes.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  stepper.Step(base::Milliseconds(100));
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_label = u"Deferred nudge";
    container->UpdateGlicSplitButtonUi(state);
  }
  stepper.Step(base::Milliseconds(400));
  EXPECT_FALSE(secondary_button->IsAnimating());
  EXPECT_TRUE(secondary_button->GetText().empty());
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);

  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Deferred nudge");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);
  stepper.Step(base::Milliseconds(500));

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());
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
  EXPECT_FALSE(secondary_button->IsAnimating());
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);

  widget->GetRootView()->SetVisible(true);
  widget->Show();
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(container->IsDrawn());
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // Same-turn kText -> kChevron -> kText completes synchronously and leaves the
  // replacement nudge displayed with 2dp split borders.
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Check task");
  EXPECT_EQ(secondary_button->GetText(), u"Check task");
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Response ready");
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Response ready");
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  EXPECT_FALSE(secondary_button->IsAnimating());
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());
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
  SecondaryButtonAnimationStepper stepper(secondary_button);
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);

  container->ShowGlicSecondaryButton();
  EXPECT_TRUE(primary_button->GetText().empty());
  EXPECT_EQ(primary_button->GetInsets(), kSplitPrimaryInsets);
  EXPECT_EQ(secondary_button->GetInsets(), kSplitSecondaryInsets);

  stepper.Step(base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(PaintedPillGap(primary_button, secondary_button), 2);

  stepper.Step(base::Milliseconds(250));
  container->HideGlicSecondaryButton();
  stepper.Step(base::Milliseconds(250));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(primary_button->GetInsets(), kUnsplitInsets);
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());
}

TEST_F(TabStripActionContainerActivityHubTest,
       SecondaryNudgeHoverAndModalUiLockPreserveVisualState) {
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
  SecondaryButtonAnimationStepper stepper(secondary_button);
  ui::test::EventGenerator event_generator(GetContext(),
                                           widget->GetNativeWindow());

  // 1. Already showing kChevron: triggering kText while hover-locked preserves
  // the chevron icon and does not expand until the mouse leaves.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kChevron);
  stepper.Step(base::Milliseconds(500));
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);

  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
    state.secondary_label = u"Response ready";
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_TRUE(secondary_button->GetText().empty());
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_FALSE(primary_button->GetText().empty());

  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  stepper.Step(base::Milliseconds(500));
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Response ready");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kChatSparkIcon);

  // 2. Already in kNudge while hover-locked: updating to a new kText label
  // (SetGlicSecondaryNudgeLabel) defers label, icon, and width changes.
  const int initial_nudge_width = secondary_button->GetPreferredSize().width();
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kTaskSpark;
    state.secondary_label = u"2 tasks done";
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_EQ(secondary_button->GetText(), u"Response ready");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kChatSparkIcon);
  EXPECT_EQ(secondary_button->GetPreferredSize().width(), initial_nudge_width);

  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  EXPECT_EQ(secondary_button->GetText(), u"2 tasks done");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kTaskSparkIcon);

  // 3. Already in kNudge with hover-locked kWillHide: modal UI lock stays held,
  // tooltip stays synced to the visible nudge, primary nudges stay blocked, and
  // re-triggering kText (ShowGlicSecondaryNudge) still defers label, icon,
  // tooltip, and width changes until mouse exit.
  const int second_nudge_width = secondary_button->GetPreferredSize().width();
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_FALSE(tab_strip_model_->CanShowModalUI());
  EXPECT_EQ(secondary_button->GetTooltipText(), u"2 tasks done");
  glic_nudge_controller()->UpdateNudgeLabel(
      web_contents(), "Blocked primary", /*prompt_suggestion=*/std::nullopt,
      /*activity=*/std::nullopt, base::NullCallback());
  EXPECT_FALSE(container->GetIsShowingGlicNudge());
  // Unrelated primary nudge hide must not clobber the secondary hover lock.
  container->OnHideGlicNudgeUI();
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kCursorSpark;
    state.secondary_label = u"Check your task";
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_EQ(secondary_button->GetText(), u"2 tasks done");
  EXPECT_EQ(secondary_button->GetTooltipText(), u"2 tasks done");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kTaskSparkIcon);
  EXPECT_EQ(secondary_button->GetPreferredSize().width(), second_nudge_width);

  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Check your task");
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Check your task");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);

  // 3b. In kNudge with hover-locked kWillShow, moving the mouse out before
  // MouseWatcher fires MouseMovedOutOfHost() and receiving kChevron collapses
  // immediately instead of stranding the chevron with stale nudge text.
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
    state.secondary_label = u"Response ready";
    container->UpdateGlicSplitButtonUi(state);
  }
  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  ASSERT_FALSE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
    container->UpdateGlicSplitButtonUi(state);
  }
  container->MouseMovedOutOfHost();
  stepper.Step(base::Milliseconds(500));
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_TRUE(secondary_button->GetText().empty());
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));
  EXPECT_TRUE(tab_strip_model_->CanShowModalUI());

  // 3c. Staging kWillHide while kNudge expansion is still animating keeps the
  // modal UI lock held even after the expansion animation completes.
  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Old nudge");
  stepper.Step(base::Milliseconds(100));
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kChevron;
    container->UpdateGlicSplitButtonUi(state);
  }
  stepper.Step(base::Milliseconds(400));
  EXPECT_FALSE(secondary_button->IsAnimating());
  EXPECT_FALSE(tab_strip_model_->CanShowModalUI());
  EXPECT_EQ(secondary_button->GetText(), u"Old nudge");
  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));

  // 4. Mid-exit (kHidden animating) while hovered: staging kText preserves the
  // deferred nudge after exit finalization, resets stale tooltip while hidden,
  // and shows the deferred nudge on mouse exit.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(100));
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
    state.secondary_label = u"Mid-exit nudge";
    container->UpdateGlicSplitButtonUi(state);
  }
  stepper.Step(base::Milliseconds(200));
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));

  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  stepper.Step(base::Milliseconds(500));
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Mid-exit nudge");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kChatSparkIcon);

  // 4b. Active primary nudge + hovered secondary kText defers primary dismissal
  // until mouse exit, then hides the primary nudge and expands secondary kText.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  glic_nudge_controller()->UpdateNudgeLabel(
      web_contents(), "Summarize", /*prompt_suggestion=*/"Summarize",
      /*activity=*/std::nullopt, base::NullCallback());
  ASSERT_TRUE(container->GetIsShowingGlicNudge());
  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kCursorSpark;
    state.secondary_label = u"Check task";
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_TRUE(container->GetIsShowingGlicNudge());
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());

  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  EXPECT_FALSE(container->GetIsShowingGlicNudge());
  EXPECT_TRUE(container->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Check task");
  stepper.Step(base::Milliseconds(500));

  // 5. Fully hidden while hovered: staging kText then receiving kNone cancels
  // the pending show so mouse exit leaves the button hidden.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  ASSERT_FALSE(secondary_button->GetVisible());

  event_generator.MoveMouseTo(container->GetBoundsInScreen().CenterPoint());
  ASSERT_TRUE(container->IsMouseHovered());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
    state.secondary_label = u"Canceled nudge";
    container->UpdateGlicSplitButtonUi(state);
  }
  EXPECT_FALSE(secondary_button->GetVisible());
  {
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kNone;
    container->UpdateGlicSplitButtonUi(state);
  }
  event_generator.MoveMouseTo(widget->GetWindowBoundsInScreen().bottom_right() +
                              gfx::Vector2d(10, 10));
  container->MouseMovedOutOfHost();
  EXPECT_FALSE(secondary_button->GetVisible());
  EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());

  // 6. Fully hidden under an external modal UI lock: kText still snaps the
  // indicator icon visible without expanding text.
  {
    std::unique_ptr<ScopedTabStripModalUI> external_lock =
        tab_strip_model_->ShowModalUI();
    glic::GlicSplitButtonUiState state;
    state.secondary_action =
        glic::GlicSplitButtonUiState::SecondaryAction::kText;
    state.secondary_icon =
        glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
    state.secondary_label = u"Blocked";
    container->UpdateGlicSplitButtonUi(state);
    EXPECT_TRUE(secondary_button->GetVisible());
    EXPECT_FALSE(container->GetIsShowingGlicSecondaryNudge());
    EXPECT_TRUE(secondary_button->GetText().empty());
    EXPECT_EQ(GetButtonVectorIcon(secondary_button),
              &vector_icons::kChatSparkIcon);
    UpdateSplitUi(container,
                  glic::GlicSplitButtonUiState::SecondaryAction::kNone);
    EXPECT_FALSE(secondary_button->GetVisible());
  }
}

TEST_F(TabStripActionContainerActivityHubTest, HideClearsPendingSecondaryIcon) {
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

  auto* secondary_button = container->glic_secondary_button();
  ASSERT_TRUE(secondary_button);
  SecondaryButtonAnimationStepper stepper(secondary_button);

  glic::GlicSplitButtonUiState state;
  state.secondary_action = glic::GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon =
      glic::GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
  state.secondary_label = u"Response ready";
  container->UpdateGlicSplitButtonUi(state);
  container->MouseMovedOutOfHost();
  stepper.Step(base::Milliseconds(500));
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kChatSparkIcon);

  // Hiding clears pending_icon_ so a subsequent SetTaskIconToDefault() and
  // direct ShowGlicSecondaryButton() does not resurrect the old nudge icon.
  UpdateSplitUi(container,
                glic::GlicSplitButtonUiState::SecondaryAction::kNone);
  stepper.Step(base::Milliseconds(250));
  EXPECT_FALSE(secondary_button->GetVisible());

  secondary_button->SetVectorIcon(vector_icons::kKeyboardArrowDownIcon);
  secondary_button->SetTaskIconToDefault();
  container->ShowGlicSecondaryButton();
  stepper.Step(base::Milliseconds(500));
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
}

TEST_F(TabStripActionContainerActivityHubTest,
       DestroyContainerDuringPrimaryButtonAnimation) {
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

  auto* primary_button = views::AsViewClass<TabStripNudgeButton>(
      container->GetGlicButtonForTesting());
  auto* secondary_button = container->glic_secondary_button();
  ASSERT_TRUE(primary_button);
  ASSERT_TRUE(secondary_button);

  UpdateSplitUi(container, glic::GlicSplitButtonUiState::SecondaryAction::kText,
                u"Check task");
  ASSERT_TRUE(
      primary_button->GetExpansionAnimationForTesting()->is_animating());
  ASSERT_TRUE(secondary_button->IsAnimating());
  // Destroy the widget while GlicButton's Collapse() animation and the
  // secondary button's width animation are both running.
  widget.reset();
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

class TabStripActionContainerWayfindingTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerWayfindingTest()
      : TabStripActionContainerTest(
            {{features::kGlicAskGeminiWayfinding, {}}}) {}

  void SetUp() override {
    TabStripActionContainerTest::SetUp();
    // Views tests finish animations at once by default.
    normal_animations_.emplace(
        gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  }

  void TearDown() override {
    container_ = nullptr;
    widget_.reset();
    normal_animations_.reset();
    TabStripActionContainerTest::TearDown();
  }

 protected:
  // Shows the container in a widget and returns its Ask Gemini button.
  glic::TabStripGlicButton* ShowGlicButton() {
    BuildGlicContainer(/*use_otr_profile=*/false);
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    container_ =
        widget_->SetContentsView(std::move(tab_strip_action_container_));
    widget_->Show();
    return static_cast<glic::TabStripGlicButton*>(
        container_->GetGlicButtonForTesting());
  }

  // Closes Glic and plays the cue, the way the Wayfinding controller does.
  void CloseGlicAndCue(glic::TabStripGlicButton* button) {
    container_->SetGlicPanelIsOpen(false);
    container_->PlayGlicWayfindingCue();
    gfx::AnimationTestApi(&GetCueAnimation(button)).SetStartTime(cue_start_);
  }

  static gfx::LinearAnimation& GetCueAnimation(
      glic::TabStripGlicButton* button) {
    return button->wayfinding_cue_for_testing()->animation_for_testing();
  }

  // Moves the cue to `elapsed` after it started.
  void StepCueTo(glic::TabStripGlicButton* button, base::TimeDelta elapsed) {
    gfx::AnimationTestApi(&GetCueAnimation(button)).Step(cue_start_ + elapsed);
  }

  // Whether the button's own icon is see-through, as while the cue's icons
  // turn.
  static bool IsIconHidden(const glic::TabStripGlicButton* button) {
    const std::optional<ui::ImageModel>& model =
        button->GetImageModel(views::Button::STATE_NORMAL);
    if (!model || !model->IsImage()) {
      return false;
    }
    const SkBitmap* icon = model->GetImage().ToSkBitmap();
    if (icon->empty()) {
      return false;
    }
    for (int y = 0; y < icon->height(); ++y) {
      for (int x = 0; x < icon->width(); ++x) {
        if (SkColorGetA(icon->getColor(x, y)) != 0) {
          return false;
        }
      }
    }
    return true;
  }

  static bool IsHighlighted(glic::TabStripGlicButton* button) {
    return views::InkDrop::Get(button->ink_drop_view())
               ->GetInkDrop()
               ->GetTargetInkDropState() == views::InkDropState::ACTIVATED;
  }

  std::unique_ptr<views::Widget> widget_;
  raw_ptr<TabStripActionContainer> container_ = nullptr;
  const base::TimeTicks cue_start_ = base::TimeTicks::Now();

 private:
  std::optional<gfx::ScopedAnimationDurationScaleMode> normal_animations_;
};

TEST_F(TabStripActionContainerWayfindingTest, MAYBE(CueFadesOutOpenHighlight)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  ASSERT_TRUE(IsHighlighted(button));

  CloseGlicAndCue(button);
  EXPECT_TRUE(IsHighlighted(button));

  StepCueTo(button, base::Seconds(1));
  EXPECT_FALSE(GetCueAnimation(button).is_animating());
  EXPECT_FALSE(IsHighlighted(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(CueEndsWithNoHighlightShowing)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);

  StepCueTo(button, base::Seconds(1));
  ASSERT_FALSE(GetCueAnimation(button).is_animating());
  const views::InkDropHighlight* highlight =
      views::test::InkDropImplTestApi(
          static_cast<views::InkDropImpl*>(
              views::InkDrop::Get(button->ink_drop_view())->GetInkDrop()))
          .highlight();
  EXPECT_TRUE(!highlight || !highlight->layer()->visible());
}

TEST_F(TabStripActionContainerWayfindingTest, MAYBE(ReopeningGlicStopsCue)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);
  StepCueTo(button, base::Milliseconds(300));
  EXPECT_LT(button->GetOpenHighlightOpacityForTesting(), 1.0f);

  container_->SetGlicPanelIsOpen(true);
  EXPECT_FALSE(GetCueAnimation(button).is_animating());
  EXPECT_TRUE(IsHighlighted(button));
  EXPECT_EQ(button->GetOpenHighlightOpacityForTesting(), 1.0f);
}

TEST_F(TabStripActionContainerWayfindingTest, MAYBE(CueEndsOnNormalIcon)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);
  EXPECT_TRUE(IsIconHidden(button));

  // Mid-turn, both icons show and turn as the open one fades out.
  StepCueTo(button, base::Milliseconds(100));
  glic::WayfindingCue* cue = button->wayfinding_cue_for_testing();
  views::View* spark = &cue->spark_for_testing();
  views::View* open_spark = &cue->open_spark_for_testing();
  EXPECT_TRUE(spark->GetVisible());
  EXPECT_TRUE(open_spark->GetVisible());
  EXPECT_FALSE(spark->layer()->transform().IsIdentity());
  EXPECT_FALSE(open_spark->layer()->transform().IsIdentity());
  EXPECT_GT(spark->layer()->opacity(), 0.0f);
  EXPECT_LT(open_spark->layer()->opacity(), 1.0f);

  // Just after the 350ms turn, the button's own icon is back while the
  // highlight is still fading.
  StepCueTo(button, base::Milliseconds(360));
  EXPECT_FALSE(spark->GetVisible());
  EXPECT_FALSE(open_spark->GetVisible());
  EXPECT_FALSE(IsIconHidden(button));
  EXPECT_TRUE(GetCueAnimation(button).is_animating());

  StepCueTo(button, base::Seconds(1));
  EXPECT_FALSE(IsIconHidden(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(CueWithReducedMotionEndsOnNormalIcon)) {
  auto reduced_motion =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);

  // Mid-crossfade, both icons stay upright.
  StepCueTo(button, base::Milliseconds(100));
  glic::WayfindingCue* cue = button->wayfinding_cue_for_testing();
  EXPECT_TRUE(cue->spark_for_testing().layer()->transform().IsIdentity());
  EXPECT_TRUE(cue->open_spark_for_testing().layer()->transform().IsIdentity());

  StepCueTo(button, base::Seconds(1));
  EXPECT_FALSE(GetCueAnimation(button).is_animating());
  EXPECT_FALSE(IsIconHidden(button));
}

TEST_F(TabStripActionContainerWayfindingTest, MAYBE(CueIconsSitOverIconInRtl)) {
  base::test::ScopedRestoreICUDefaultLocale rtl_locale("he");
  ASSERT_TRUE(base::i18n::IsRTL());
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);

  // In RTL the button's icon shows at its right end, so the cue's icons must
  // too.
  glic::WayfindingCue* cue = button->wayfinding_cue_for_testing();
  EXPECT_GT(cue->spark_for_testing().GetMirroredBounds().CenterPoint().x(),
            button->width() / 2);
  EXPECT_GT(cue->open_spark_for_testing().GetMirroredBounds().CenterPoint().x(),
            button->width() / 2);
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(ReopeningGlicShowsIconAgain)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);
  StepCueTo(button, base::Milliseconds(100));

  container_->SetGlicPanelIsOpen(true);
  EXPECT_FALSE(IsIconHidden(button));
  glic::WayfindingCue* cue = button->wayfinding_cue_for_testing();
  EXPECT_FALSE(cue->spark_for_testing().GetVisible());
  EXPECT_FALSE(cue->open_spark_for_testing().GetVisible());
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(ClosingWithoutCueEndsHighlightAfterATask)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);

  container_->SetGlicPanelIsOpen(false);
  EXPECT_TRUE(IsHighlighted(button));

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(IsHighlighted(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(ReopeningCancelsPendingClose)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  container_->SetGlicPanelIsOpen(false);
  container_->SetGlicPanelIsOpen(true);
  // Runs after the first close's task and before the second close's.
  bool highlighted_between_closes = false;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        highlighted_between_closes = IsHighlighted(button);
      }));
  container_->SetGlicPanelIsOpen(false);

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(highlighted_between_closes);
  EXPECT_FALSE(IsHighlighted(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(CueAfterAppliedCloseStartsFromHighlight)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  container_->SetGlicPanelIsOpen(false);
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(IsHighlighted(button));

  container_->PlayGlicWayfindingCue();
  EXPECT_TRUE(IsHighlighted(button));
  // The icons still turn from the open icon, a vector icon, not the normal
  // one.
  EXPECT_TRUE(
      views::AsViewClass<views::ImageView>(
          &button->wayfinding_cue_for_testing()->open_spark_for_testing())
          ->GetImageModel()
          .IsVectorIcon());
}

TEST_F(TabStripActionContainerWayfindingTest, MAYBE(ContextMenuStopsCue)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);
  StepCueTo(button, base::Milliseconds(300));

  button->ShowContextMenu(button->GetBoundsInScreen().CenterPoint(),
                          ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(button->IsContextMenuShowingForTest());
  EXPECT_FALSE(GetCueAnimation(button).is_animating());
  EXPECT_EQ(button->GetOpenHighlightOpacityForTesting(), 1.0f);
  EXPECT_TRUE(IsHighlighted(button));
}

namespace {

// Highlight path generator that returns an empty path, as before layout.
class EmptyHighlightPathGenerator : public views::HighlightPathGenerator {
 public:
  SkPath GetHighlightPath(const views::View* view) override { return SkPath(); }
};

// The glow's pixels, the only saturated ones on the button, inside and
// outside `shape`. Antialiased edge pixels count as inside.
struct GlowPixels {
  int inside = 0;
  int outside = 0;
};

GlowPixels CountGlowPixels(glic::TabStripGlicButton* button, SkRRect shape) {
  auto list = base::MakeRefCounted<cc::DisplayItemList>();
  button->Paint(views::PaintInfo::CreateRootPaintInfo(
      ui::PaintContext(list.get(), 1.0f, button->GetLocalBounds(),
                       /*is_pixel_canvas=*/false),
      button->size()));
  list->Finalize();
  SkBitmap bitmap;
  bitmap.allocN32Pixels(button->width(), button->height());
  bitmap.eraseColor(SK_ColorTRANSPARENT);
  SkCanvas canvas(bitmap);
  list->Raster(&canvas);

  shape.outset(1, 1);
  GlowPixels pixels;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      const SkColor color = bitmap.getColor(x, y);
      const int r = SkColorGetR(color);
      const int g = SkColorGetG(color);
      const int b = SkColorGetB(color);
      if (SkColorGetA(color) == 0 ||
          std::max({r, g, b}) - std::min({r, g, b}) < 64) {
        continue;
      }
      if (shape.contains(SkRect::MakeXYWH(x + 0.4f, y + 0.4f, 0.2f, 0.2f))) {
        ++pixels.inside;
      } else {
        ++pixels.outside;
      }
    }
  }
  return pixels;
}

}  // namespace

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(GlowPaintsInsideHighlightShape)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  views::test::RunScheduledLayout(widget_.get());
  SkRRect shape;
  ASSERT_TRUE(button->GetProperty(views::kHighlightPathGeneratorKey)
                  ->GetHighlightPath(button)
                  .isRRect(&shape));
  // The tab strip's highlight is inset from the button's bounds.
  ASSERT_LT(shape.rect().width(), button->width());

  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);
  StepCueTo(button, base::Milliseconds(400));
  const GlowPixels pixels = CountGlowPixels(button, shape);
  EXPECT_GT(pixels.inside, 0);
  EXPECT_EQ(pixels.outside, 0);
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(NoGlowWithEmptyHighlightPath)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  views::test::RunScheduledLayout(widget_.get());
  views::HighlightPathGenerator::Install(
      button, std::make_unique<EmptyHighlightPathGenerator>());

  container_->SetGlicPanelIsOpen(true);
  CloseGlicAndCue(button);
  StepCueTo(button, base::Milliseconds(400));
  const GlowPixels pixels = CountGlowPixels(
      button, SkRRect::MakeRect(gfx::RectToSkRect(button->GetLocalBounds())));
  EXPECT_EQ(pixels.inside + pixels.outside, 0);
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(HoldingOpenLookKeepsHighlightUntilCuePlays)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  ASSERT_TRUE(IsHighlighted(button));

  container_->SetGlicPanelIsOpen(false);
  container_->SetHoldingGlicWayfindingOpenLook(true);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(IsHighlighted(button));

  container_->PlayGlicWayfindingCue();
  gfx::AnimationTestApi(&GetCueAnimation(button)).SetStartTime(cue_start_);
  EXPECT_TRUE(IsHighlighted(button));

  StepCueTo(button, base::Seconds(1));
  EXPECT_FALSE(GetCueAnimation(button).is_animating());
  EXPECT_FALSE(IsHighlighted(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(ReleasingHeldOpenLookClearsHighlight)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  ASSERT_TRUE(IsHighlighted(button));

  container_->SetGlicPanelIsOpen(false);
  container_->SetHoldingGlicWayfindingOpenLook(true);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(IsHighlighted(button));

  container_->SetHoldingGlicWayfindingOpenLook(false);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(IsHighlighted(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(ReopeningCancelsReleasedHold)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  container_->SetGlicPanelIsOpen(true);
  container_->SetGlicPanelIsOpen(false);
  container_->SetHoldingGlicWayfindingOpenLook(true);
  task_environment()->RunUntilIdle();

  container_->SetHoldingGlicWayfindingOpenLook(false);
  // Runs after the release's task and before the second close's.
  bool highlighted_before_second_close_applies = false;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        highlighted_before_second_close_applies = IsHighlighted(button);
      }));
  container_->SetGlicPanelIsOpen(true);
  container_->SetGlicPanelIsOpen(false);

  task_environment()->RunUntilIdle();
  EXPECT_TRUE(highlighted_before_second_close_applies);
  EXPECT_FALSE(IsHighlighted(button));
}

TEST_F(TabStripActionContainerWayfindingTest,
       MAYBE(ReparentingWhileHeldAppliesPendingClose)) {
  glic::TabStripGlicButton* button = ShowGlicButton();
  const std::u16string closed_tooltip = button->GetTooltipText();
  ASSERT_TRUE(button->GetImageModel(views::Button::STATE_NORMAL)->IsImage());

  container_->SetGlicPanelIsOpen(true);
  ASSERT_TRUE(IsHighlighted(button));
  ASSERT_EQ(button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE));
  ASSERT_TRUE(
      button->GetImageModel(views::Button::STATE_NORMAL)->IsVectorIcon());

  container_->SetGlicPanelIsOpen(false);
  container_->SetHoldingGlicWayfindingOpenLook(true);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(IsHighlighted(button));

  // Reparent the container into a new widget (as macOS immersive fullscreen
  // does), triggering RemovedFromWidget() followed by AddedToWidget().
  std::unique_ptr<views::Widget> old_widget = std::move(widget_);
  std::unique_ptr<views::View> detached_container =
      container_->parent()->RemoveChildViewT(container_.get());
  old_widget.reset();
  widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget_->SetContentsView(std::move(detached_container));
  widget_->Show();

  // Reparenting alone must release the hold and apply the pending close so the
  // button returns to its closed highlight, tooltip, and normal icon.
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(IsHighlighted(button));
  EXPECT_EQ(button->GetTooltipText(), closed_tooltip);
  EXPECT_TRUE(button->GetImageModel(views::Button::STATE_NORMAL)->IsImage());
}

class TabStripActionContainerWithToolbarButtonTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerWithToolbarButtonTest()
      : TabStripActionContainerTest(
            {{features::kGlicHorizontalTabToolbarButton, {}}},
            {features::kGlicHorizontalTabToolbarButtonWhitespace,
             features::kAgents}) {}
};

class TabStripActionContainerWithSpacingDefaultParamTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerWithSpacingDefaultParamTest()
      : TabStripActionContainerTest(
            {{features::kGlicHorizontalTabToolbarButtonWhitespace, {}}},
            {features::kGlicHorizontalTabToolbarButton, features::kAgents}) {}
};

class TabStripActionContainerWithSpacingNoSpaceTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerWithSpacingNoSpaceTest()
      : TabStripActionContainerTest(
            {{features::kGlicHorizontalTabToolbarButtonWhitespace,
              {{features::kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
                "false"}}}},
            {features::kGlicHorizontalTabToolbarButton, features::kAgents}) {}
};

class TabStripActionContainerWithSpacingExtraSpaceTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerWithSpacingExtraSpaceTest()
      : TabStripActionContainerTest(
            {{features::kGlicHorizontalTabToolbarButtonWhitespace,
              {{features::kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
                "true"}}}},
            {features::kGlicHorizontalTabToolbarButton, features::kAgents}) {}
};

class TabStripActionContainerTabStripButtonTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerTabStripButtonTest()
      : TabStripActionContainerTest(
            {},
            {features::kGlicHorizontalTabToolbarButton,
             features::kGlicHorizontalTabToolbarButtonWhitespace,
             features::kAgents}) {}
};

class TabStripActionContainerAgentsWithSpacingExtraSpaceTest
    : public TabStripActionContainerTest {
 public:
  TabStripActionContainerAgentsWithSpacingExtraSpaceTest()
      : TabStripActionContainerTest(
            {{features::kAgents, {}},
             {features::kGlicHorizontalTabToolbarButtonWhitespace,
              {{features::kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
                "true"}}}},
            {features::kGlicHorizontalTabToolbarButton}) {}
};

#if !BUILDFLAG(IS_MAC)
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

TEST_F(TabStripActionContainerTabStripButtonTest,
       CalculateNormalPreferredWidthMatchesActualButtonAndContainer) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);
  widget->Show();
  widget->LayoutRootViewIfNecessary();
  auto* glic_button = container->GetGlicButtonForTesting();
  ASSERT_TRUE(glic_button);
  ASSERT_FALSE(glic_button->GetText().empty());

  const int calculated_width =
      glic::TabStripGlicButton::CalculateNormalPreferredWidth(
          glic_button->GetInsets());

  EXPECT_EQ(glic_button->GetInsets(), kUnsplitInsets);
  EXPECT_EQ(calculated_width, glic_button->GetPreferredSize().width());
  EXPECT_EQ(container->GetSeparatorForTesting() == nullptr, BUILDFLAG(IS_MAC));
  EXPECT_EQ(container->GetPreferredSize().width(),
            calculated_width + kExpectedSeparatorWidth);
  EXPECT_EQ(container->reserved_glic_width(), 0);
}

TEST_F(TabStripActionContainerTabStripButtonTest,
       CalculateNormalPreferredWidthMatchesActualButtonInRtl) {
  base::test::ScopedRestoreICUDefaultLocale restore_locale("ar");
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);
  widget->Show();
  widget->LayoutRootViewIfNecessary();
  auto* glic_button = container->GetGlicButtonForTesting();
  ASSERT_TRUE(glic_button);

  const int calculated_width =
      glic::TabStripGlicButton::CalculateNormalPreferredWidth(
          glic_button->GetInsets());

  EXPECT_EQ(calculated_width, glic_button->GetPreferredSize().width());
}

TEST_F(TabStripActionContainerWithToolbarButtonTest,
       ReservedGlicWidthIsZeroForLegacyToolbarButtonFlag) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);

  EXPECT_EQ(container->GetGlicButtonForTesting(), nullptr);
  EXPECT_EQ(container->GetPreferredSize().width(), 0);
  EXPECT_EQ(container->reserved_glic_width(), 0);
}

TEST_F(TabStripActionContainerWithSpacingDefaultParamTest,
       DefaultParamDoesNotReserveSpace) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);

  EXPECT_EQ(container->GetGlicButtonForTesting(), nullptr);
  EXPECT_EQ(container->GetPreferredSize().width(), 0);
  EXPECT_EQ(container->reserved_glic_width(), 0);
}

TEST_F(TabStripActionContainerWithSpacingNoSpaceTest,
       ToolbarButtonEnabledWithoutReservedSpace) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);

  EXPECT_EQ(container->GetGlicButtonForTesting(), nullptr);
  EXPECT_EQ(container->GetPreferredSize().width(), 0);
  EXPECT_EQ(container->reserved_glic_width(), 0);
}

TEST_F(TabStripActionContainerWithSpacingExtraSpaceTest,
       ReservedGlicWidthMatchesExpectedButtonAndSeparatorWidth) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);

  const int expected_width =
      glic::TabStripGlicButton::CalculateNormalPreferredWidth(kUnsplitInsets) +
      kExpectedSeparatorWidth;
  EXPECT_EQ(container->GetPreferredSize().width(), 0);
  EXPECT_EQ(container->reserved_glic_width(), expected_width);
}

TEST_F(TabStripActionContainerWithSpacingExtraSpaceTest,
       SetGlicShowStateUpdatesReservedGlicWidthAndDeduplicates) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);
  widget->Show();
  widget->LayoutRootViewIfNecessary();
  const int shown_width = container->reserved_glic_width();
  ASSERT_GT(shown_width, 0);
  std::vector<int> notified_widths;
  auto subscription =
      container->RegisterReservedGlicWidthChangedCallback(base::BindRepeating(
          [](std::vector<int>* widths, int width) { widths->push_back(width); },
          &notified_widths));

  container->SetGlicShowState(true);
  container->SetGlicShowState(false);
  container->SetGlicShowState(false);
  container->SetGlicShowState(true);

  EXPECT_EQ(container->reserved_glic_width(), shown_width);
  EXPECT_THAT(notified_widths, testing::ElementsAre(0, shown_width));
}

TEST_F(TabStripActionContainerWithSpacingExtraSpaceTest,
       UpdateButtonBordersUpdatesReservedGlicWidthAndDeduplicates) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);
  widget->Show();
  widget->LayoutRootViewIfNecessary();
  const int initial_width = container->reserved_glic_width();
  ASSERT_GT(initial_width, 0);
  std::vector<int> notified_widths;
  auto subscription =
      container->RegisterReservedGlicWidthChangedCallback(base::BindRepeating(
          [](std::vector<int>* widths, int width) { widths->push_back(width); },
          &notified_widths));

  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->UpdateButtonBorders(gfx::Insets::TLBR(10, 0, 11, 0));

  const int expected_updated_width = initial_width + 8;
  EXPECT_EQ(container->reserved_glic_width(), expected_updated_width);
  EXPECT_THAT(notified_widths, testing::ElementsAre(expected_updated_width));
}

TEST_F(TabStripActionContainerWithSpacingExtraSpaceTest,
       ReservedGlicWidthIsZeroForOffTheRecordProfile) {
  BuildGlicContainer(/*use_otr_profile=*/true);
  tab_strip_action_container_->UpdateButtonBorders(kTabStripBorderInsets);

  tab_strip_action_container_->SetGlicShowState(true);

  EXPECT_EQ(tab_strip_action_container_->reserved_glic_width(), 0);
}

TEST_F(TabStripActionContainerAgentsWithSpacingExtraSpaceTest,
       ReservedGlicWidthMatchesIconOnlyButton) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);

  const int expected_width = TabStripControlButton::kButtonSize.width() +
                             kUnsplitInsets.width() + kExpectedSeparatorWidth;
  EXPECT_EQ(container->reserved_glic_width(), expected_width);
}

TEST_F(TabStripActionContainerTest,
       ShowGlicSecondaryButtonDoesNotUnhideDisallowedGlicButton) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  auto* glic_button = tab_strip_action_container_->GetGlicButtonForTesting();
  ASSERT_TRUE(glic_button);

  Profile* profile = GetProfile(/*use_otr_profile=*/false);
  profile->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  ASSERT_FALSE(glic::GlicEnabling::ShouldShowGlicButton(profile));
  EXPECT_FALSE(glic_button->GetVisible());
  EXPECT_FALSE(
      tab_strip_action_container_->glic_actor_button_container()->GetVisible());

  tab_strip_action_container_->ShowGlicSecondaryButton();
  EXPECT_FALSE(glic_button->GetVisible());
  EXPECT_FALSE(
      tab_strip_action_container_->glic_actor_button_container()->GetVisible());
}

class TabStripActionContainerAgentsTest : public TabStripActionContainerTest {
 public:
  TabStripActionContainerAgentsTest()
      : TabStripActionContainerTest(
            {{features::kAgents, {}}},
            {features::kGlicHorizontalTabToolbarButton,
             features::kGlicHorizontalTabToolbarButtonWhitespace}) {}
};

TEST_F(TabStripActionContainerAgentsTest,
       GlicButtonIsIconOnlyAndMatchesTabSearchShape) {
  base::AutoReset<bool> disable_hover_lock =
      TabStripActionContainer::DisableHoverLockForTesting();
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  auto* glic_button = views::AsViewClass<glic::TabStripGlicButton>(
      container->GetGlicButtonForTesting());
  ASSERT_TRUE(glic_button);

  // Default state has no "Ask Gemini" text and matches the square 28x28
  // rounded-square shape of the tab search button.
  EXPECT_TRUE(glic_button->GetText().empty());
  EXPECT_EQ(glic_button->GetInsets(), kUnsplitInsets);
  EXPECT_EQ(glic_button->GetContentsBounds().size(),
            TabStripControlButton::kButtonSize);
  EXPECT_EQ(glic_button->GetLeftCornerRadius(), 10);
  EXPECT_EQ(glic_button->GetRightCornerRadius(), 10);

  // Accessible name falls back to the tooltip instead of becoming empty.
  EXPECT_EQ(glic_button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP));
  glic_button->SetGlicPanelIsOpen(true);
  EXPECT_EQ(glic_button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE));
  glic_button->SetGlicPanelIsOpen(false);
  EXPECT_EQ(glic_button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP));

  // Showing a contextual nudge expands to show the nudge text, and hiding it
  // returns to the icon-only square shape.
  const int icon_only_width = glic_button->GetPreferredSize().width();
  container->OnTriggerGlicNudgeUI(glic::NudgeParams("Ask about this page"));
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(glic_button->GetIsShowingNudge());
  EXPECT_EQ(glic_button->GetText(), u"Ask about this page");
  const int first_nudge_width = glic_button->GetPreferredSize().width();
  EXPECT_GT(first_nudge_width, icon_only_width);

  container->OnHideGlicNudgeUI();
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(glic_button->GetIsShowingNudge());
  EXPECT_TRUE(glic_button->GetText().empty());
  EXPECT_EQ(glic_button->GetPreferredSize().width(), icon_only_width);
  EXPECT_EQ(glic_button->GetContentsBounds().size(),
            TabStripControlButton::kButtonSize);

  // Triggering a second nudge after hiding still re-expands to the full nudge
  // width (not subtracting stale hidden label bounds).
  container->OnTriggerGlicNudgeUI(glic::NudgeParams("Ask about this page"));
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(glic_button->GetIsShowingNudge());
  EXPECT_EQ(glic_button->GetText(), u"Ask about this page");
  EXPECT_EQ(glic_button->GetPreferredSize().width(), first_nudge_width);

  container->OnHideGlicNudgeUI();
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(glic_button->GetIsShowingNudge());
  EXPECT_TRUE(glic_button->GetText().empty());
  EXPECT_EQ(glic_button->GetPreferredSize().width(), icon_only_width);

  // Returning from split secondary button mode stays icon-only without
  // restoring "Ask Gemini".
  container->ShowGlicSecondaryButton();
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(glic_button->GetText().empty());
  container->HideGlicSecondaryButton();
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(glic_button->GetText().empty());
  EXPECT_EQ(glic_button->GetContentsBounds().size(),
            TabStripControlButton::kButtonSize);
}

TEST_F(TabStripActionContainerAgentsTest,
       AgentButtonsAppearLeftOfGlicButtonWhenGlicShown) {
  base::AutoReset<bool> disable_hover_lock =
      TabStripActionContainer::DisableHoverLockForTesting();
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  BuildGlicContainer(/*use_otr_profile=*/false);

  agents::AgentService* agent_service =
      agents::AgentServiceFactory::GetForProfile(
          browser_window_interface_->GetProfile());
  ASSERT_TRUE(agent_service);
  agents::Agent agent_a("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  agent_a.title = u"Agent A";
  agent_a.icon = agents::Agent::GetPlaceholderIcon();
  agents::Agent agent_b("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
  agent_b.title = u"Agent B";
  agent_b.icon = agents::Agent::GetPlaceholderIcon();
  agent_service->SetAgentsForTesting({std::move(agent_a), std::move(agent_b)});

  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  agents::AgentToolbarButtonsContainer* agent_container =
      container->agent_buttons_container();
  auto* glic_button = views::AsViewClass<glic::TabStripGlicButton>(
      container->GetGlicButtonForTesting());
  ASSERT_TRUE(agent_container);
  ASSERT_TRUE(glic_button);

  // Agent container visibility is controlled independently of Glic via
  // SetCanShow() (driven by ToolbarView from the entry-point position pref).
  EXPECT_FALSE(agent_container->GetVisible());
  agent_container->SetCanShow(true);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(glic_button->GetVisible());
  EXPECT_TRUE(agent_container->GetVisible());
  ASSERT_EQ(2u, GetAgentButtons(agent_container).size());

  const std::optional<size_t> agent_index =
      container->GetIndexOf(agent_container);
  const std::optional<size_t> glic_index = container->GetIndexOf(glic_button);
  ASSERT_TRUE(agent_index.has_value());
  ASSERT_TRUE(glic_index.has_value());
  EXPECT_LT(*agent_index, *glic_index);
  EXPECT_LE(agent_container->bounds().right(), glic_button->x());
  for (size_t i = *agent_index + 1; i < *glic_index; ++i) {
    EXPECT_FALSE(container->children()[i]->GetVisible());
  }

  agents::AgentTabStripButton* agent_button =
      GetAgentButtons(agent_container)[0];
  ASSERT_TRUE(agent_button);
  EXPECT_EQ(agent_button->GetContentsBounds().size(),
            glic_button->GetContentsBounds().size());
  EXPECT_EQ(agent_button->GetLeftCornerRadius(),
            glic_button->GetLeftCornerRadius());
  EXPECT_EQ(agent_button->GetRightCornerRadius(),
            glic_button->GetRightCornerRadius());

  // Toggling split secondary button preserves left-of-Glic ordering.
  container->ShowGlicSecondaryButton();
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_LT(*container->GetIndexOf(agent_container),
            *container->GetIndexOf(container->glic_actor_button_container()));
  container->HideGlicSecondaryButton();
  glic_button->GetExpansionAnimationForTesting()->End();
  widget->LayoutRootViewIfNecessary();
  EXPECT_LT(*container->GetIndexOf(agent_container),
            *container->GetIndexOf(glic_button));

  // While Glic is visible to the right, its left border provides the gap, so
  // the agent container has no trailing margin.
  const int expected_outer_inset =
      std::min(kTabStripBorderInsets.top(), kTabStripBorderInsets.bottom());
  ASSERT_TRUE(agent_container->GetProperty(views::kMarginsKey));
  EXPECT_EQ(agent_container->GetProperty(views::kMarginsKey)->right(), 0);

  // Hiding Glic leaves tab strip agent buttons visible (and separator visible)
  // and adds trailing margin matching GlicButton's right border inset.
  container->SetGlicShowState(false);
  EXPECT_TRUE(agent_container->GetVisible());
  EXPECT_EQ(agent_container->GetProperty(views::kMarginsKey)->right(),
            expected_outer_inset);
#if !BUILDFLAG(IS_MAC)
  ASSERT_TRUE(container->GetSeparatorForTesting());
  EXPECT_TRUE(container->GetSeparatorForTesting()->GetVisible());
#endif  // !BUILDFLAG(IS_MAC)
  agent_container->SetCanShow(false);
  EXPECT_FALSE(agent_container->GetVisible());
#if !BUILDFLAG(IS_MAC)
  EXPECT_FALSE(container->GetSeparatorForTesting()->GetVisible());
#endif  // !BUILDFLAG(IS_MAC)
}

TEST_F(TabStripActionContainerAgentsTest,
       CalculateNormalPreferredWidthMatchesIconOnlyButton) {
  BuildGlicContainer(/*use_otr_profile=*/false);
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 50));
  auto* container =
      widget->SetContentsView(std::move(tab_strip_action_container_));
  container->UpdateButtonBorders(kTabStripBorderInsets);
  container->SetGlicShowState(true);
  widget->Show();
  widget->LayoutRootViewIfNecessary();
  auto* glic_button = container->GetGlicButtonForTesting();
  ASSERT_TRUE(glic_button);

  const int calculated_width =
      glic::TabStripGlicButton::CalculateNormalPreferredWidth(
          glic_button->GetInsets());

  EXPECT_EQ(calculated_width, glic_button->GetPreferredSize().width());
}

TEST_F(TabStripActionContainerAgentsTest,
       CalculateNormalPreferredWidthClampsToMinimumHeight) {
  const gfx::Insets vertical_only_insets = gfx::Insets::TLBR(10, 0, 10, 0);

  const int calculated_width =
      glic::TabStripGlicButton::CalculateNormalPreferredWidth(
          vertical_only_insets);

  EXPECT_EQ(calculated_width, TabStripControlButton::kButtonSize.height() +
                                  vertical_only_insets.height());
}
