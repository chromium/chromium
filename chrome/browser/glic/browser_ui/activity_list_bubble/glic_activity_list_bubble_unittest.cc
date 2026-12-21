// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble.h"

#include <memory>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/resources/grit/actor_browser_resources.h"
#include "chrome/browser/actor/ui/actor_ui_metrics.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble_controller.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble_row_button.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/public/service/glic_activity_manager.h"
#include "chrome/browser/glic/public/service/legacy_glic_activity_manager.h"
#include "chrome/browser/glic/service/glic_activity_manager_impl.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/views/controls/rich_hover_button.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/color/color_id.h"
#include "ui/color/color_variant.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/unique_widget_ptr.h"
#include "ui/views/widget/widget_delegate.h"

namespace glic {

using ::tabs::MockTabInterface;

namespace {

template <typename T>
T* FindChildOfType(views::View* parent) {
  for (views::View* child : parent->children()) {
    if (auto* typed_child = views::AsViewClass<T>(child)) {
      return typed_child;
    }
  }
  return nullptr;
}

}  // namespace

class GlicActivityListBubbleTest : public ChromeViewsTestBase {
 public:
  GlicActivityListBubbleTest() : GlicActivityListBubbleTest(false) {}
  explicit GlicActivityListBubbleTest(bool enable_activity_hub) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicActor, {}},
        {features::kGlicActorPolicyControlExemption, {}}};
    std::vector<base::test::FeatureRef> disabled_features;
    if (enable_activity_hub) {
      enabled_features.push_back({features::kGlicActivityHub, {}});
    } else {
      disabled_features.push_back(features::kGlicActivityHub);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    testing_profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(testing_profile_manager_->SetUp());

    profile_ = testing_profile_manager_->CreateTestingProfile(
        "profile",
        TestingProfile::TestingFactories{
            TestingProfile::TestingFactory{
                actor::ActorKeyedServiceFactory::GetInstance(),
                base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<actor::ActorKeyedServiceFake>(
                      Profile::FromBrowserContext(context));
                })},
            TestingProfile::TestingFactory{
                glic::GlicKeyedServiceFactory::GetInstance(),
                base::BindRepeating(
                    &GlicActivityListBubbleTest::BuildMockGlicKeyedService,
                    base::Unretained(this))}});

    glic_test_env_.SetupProfile(profile_);

    actor_service_ = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile_));

    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    anchor_widget_->Show();

    mock_tab_ = std::make_unique<MockTabInterface>();
    ON_CALL(*mock_tab_, GetProfile()).WillByDefault(testing::Return(profile_));
    actor_service_->GetSurfaceRegistry().OnTabCreated(*mock_tab_);

    browser_window_interface_ = std::make_unique<MockBrowserWindowInterface>();
    ON_CALL(*browser_window_interface_, GetUnownedUserDataHost)
        .WillByDefault(::testing::ReturnRef(user_data_host_));
    ON_CALL(*browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_));
    ON_CALL(*browser_window_interface_, IsActive())
        .WillByDefault(testing::Return(true));
    mock_glic_service_ = static_cast<glic::MockGlicKeyedService*>(
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile_));
    glic_split_button_controller_ =
        std::make_unique<glic::GlicSplitButtonController>(
            browser_window_interface_.get(), mock_glic_service_);
    controller_ =
        GlicActivityListBubbleController::From(browser_window_interface_.get());
    ASSERT_TRUE(controller_);
  }

  std::unique_ptr<KeyedService> BuildMockGlicKeyedService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto mock_service =
        std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
            profile, identity_test_env_.identity_manager(),
            testing_profile_manager_->profile_manager(), &glic_profile_manager_,
            /*contextual_cueing_service=*/nullptr,
            actor::ActorKeyedServiceFactory::GetActorKeyedService(profile));
    return mock_service;
  }

  void TearDown() override {
    bubble_.reset();
    controller_ = nullptr;
    glic_split_button_controller_.reset();
    mock_glic_service_ = nullptr;
    browser_window_interface_.reset();
    mock_tabs_.clear();
    mock_tab_.reset();
    anchor_widget_.reset();
    actor_service_ = nullptr;
    profile_ = nullptr;
    testing_profile_manager_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  TestingProfile* profile() { return profile_; }

  // Mock callback for task clicks.
  void OnTaskClicked(actor::TaskId task_id) {}

  MockTabInterface& CreateMockTab() {
    auto tab = std::make_unique<MockTabInterface>();
    ON_CALL(*tab, GetProfile()).WillByDefault(testing::Return(profile_));
    actor_service_->GetSurfaceRegistry().OnTabCreated(*tab);
    mock_tabs_.push_back(std::move(tab));
    return *mock_tabs_.back();
  }

  actor::TaskId CreatePausedTask() {
    actor::TaskId id = actor_service_->CreateTaskForTesting();
    base::RunLoop loop;
    actor_service_->GetTask(id)->AddActorSurface(
        actor::ActorSurfaceHandle::From(CreateMockTab().GetHandle()),
        /*stop_task_on_detach=*/true,
        base::BindLambdaForTesting([&](actor::mojom::ActionResultPtr result) {
          EXPECT_TRUE(actor::IsOk(*result));
          loop.Quit();
        }));
    loop.Run();
    actor_service_->GetTask(id)->Pause(/*from_actor=*/true);
    return id;
  }

  views::Widget* CreateBubbleView(
      absl::flat_hash_map<actor::TaskId, bool> task_list) {
    std::vector<GlicActivityRowViewModel> rows =
        GlicActivityListBubbleController::GetActorTaskRowViewModels(
            profile_.get(), task_list,
            base::BindRepeating(&GlicActivityListBubbleTest::OnTaskClicked,
                                base::Unretained(this)));

    bubble_ = std::make_unique<GlicActivityListBubble>(std::move(rows));
    bubble_->Show(views::BubbleAnchor(anchor_widget_->GetContentsView()));
    return bubble_->widget();
  }

  views::View* GetContentViewInGlicActivityListBubble(
      views::Widget* activity_list_bubble) {
    const ui::ElementContext context =
        views::ElementTrackerViews::GetContextForView(
            activity_list_bubble->widget_delegate()
                ->AsBubbleDialogDelegate()
                ->GetAnchorView());
    return views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
        kActorTaskListBubbleView, context);
  }

 protected:
  MockTabInterface& mock_tab() { return *mock_tab_; }

  raw_ptr<actor::ActorKeyedServiceFake> actor_service_;

  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      scoped_glic_bypass_;
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<TestingProfileManager> testing_profile_manager_;
  signin::IdentityTestEnvironment identity_test_env_;
  glic::GlicProfileManager glic_profile_manager_;
  glic::GlicUnitTestEnvironment glic_test_env_;
  std::unique_ptr<MockTabInterface> mock_tab_;
  std::vector<std::unique_ptr<MockTabInterface>> mock_tabs_;
  views::UniqueWidgetPtr anchor_widget_;
  std::unique_ptr<MockBrowserWindowInterface> browser_window_interface_;
  ui::UnownedUserDataHost user_data_host_;
  raw_ptr<glic::MockGlicKeyedService> mock_glic_service_ = nullptr;
  std::unique_ptr<glic::GlicSplitButtonController>
      glic_split_button_controller_;
  raw_ptr<GlicActivityListBubbleController> controller_ = nullptr;
  std::unique_ptr<GlicActivityListBubble> bubble_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(GlicActivityListBubbleTest, CreateAndShowBubbleWithTasks) {
  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[CreatePausedTask()] = true;
  task_list[CreatePausedTask()] = false;
  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));

  EXPECT_TRUE(actor_task_list_bubble->IsVisible());

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(std::move(actor_task_list_bubble));

  EXPECT_EQ(2u, content_view->children().size());
  EXPECT_EQ(u"Test Task", static_cast<GlicActivityListBubbleRowButton*>(
                              content_view->children().front())
                              ->GetTitleText());
  EXPECT_EQ(u"Test Task", static_cast<GlicActivityListBubbleRowButton*>(
                              content_view->children().back())
                              ->GetTitleText());
}

// TODO(crbug.com/469817191): Handle non-existent task_ids alongside completed
// task ids.
TEST_F(GlicActivityListBubbleTest, CreateShowBubbleWithInvalidTask) {
  base::HistogramTester histogram_tester;
  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[actor::TaskId(1)] = true;

  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));
  EXPECT_FALSE(actor_task_list_bubble);
  histogram_tester.ExpectUniqueSample(
      "Actor.Ui.TaskIcon.Error",
      actor::ui::ActorUiTaskIconError::kBubbleTaskDoesntExist, 1);
}

TEST_F(GlicActivityListBubbleTest, CreateAndShowBubbleWithClosedTabTask) {
  actor::TaskId id = actor_service_->CreateTaskForTesting();
  actor_service_->GetTask(id)->Pause(/*from_actor=*/true);
  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[id] = false;

  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));

  EXPECT_TRUE(actor_task_list_bubble->IsVisible());

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(std::move(actor_task_list_bubble));

  // Check for correct subtitle
  EXPECT_EQ(1u, content_view->children().size());
  EXPECT_EQ(u"Tab closed", static_cast<GlicActivityListBubbleRowButton*>(
                               content_view->children().front())
                               ->GetSubtitleText());
  // Check for disabled state correctly set (requires_processing is set to
  // false)
  EXPECT_FALSE(static_cast<GlicActivityListBubbleRowButton*>(
                   content_view->children().front())
                   ->GetEnabled());
}

TEST_F(GlicActivityListBubbleTest, CreateAndShowBubbleWithTasksInOrder) {
  actor::TaskId id_1 = CreatePausedTask();
  actor::TaskId id_2 = CreatePausedTask();
  actor::TaskId id_3 = CreatePausedTask();
  actor::TaskId id_4 = actor_service_->CreateTaskForTesting();

  actor_service_->StopTaskForTesting(
      id_3, actor::ActorTask::StoppedReason::kTaskComplete);

  base::RunLoop loop;
  actor_service_->GetTask(id_4)->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab().GetHandle()),
      /*stop_task_on_detach=*/true,
      base::BindLambdaForTesting([&](actor::mojom::ActionResultPtr result) {
        EXPECT_TRUE(actor::IsOk(*result));
        loop.Quit();
      }));
  loop.Run();

  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[id_1] = true;   // Paused, requires processing.
  task_list[id_2] = false;  // Paused, does not require processing.
  task_list[id_3] = true;   // Completed, does require processing.
  task_list[id_4] = false;  // Active, does not require processing.

  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));

  EXPECT_TRUE(actor_task_list_bubble->IsVisible());

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(std::move(actor_task_list_bubble));

  // Check for correct subtitles.
  EXPECT_EQ(4u, content_view->children().size());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_CHECK_TASK_SUBTITLE),
            static_cast<GlicActivityListBubbleRowButton*>(
                content_view->children().at(0))
                ->GetSubtitleText());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_CHECK_TASK_SUBTITLE),
            static_cast<GlicActivityListBubbleRowButton*>(
                content_view->children().at(1))
                ->GetSubtitleText());
  // Last tab is removed on Stop, so the finished task will have a tab closed
  // subtitle.
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_TAB_CLOSED_SUBTITLE),
            static_cast<GlicActivityListBubbleRowButton*>(
                content_view->children().at(2))
                ->GetSubtitleText());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_ACTING_TASK_SUBTITLE),
            static_cast<GlicActivityListBubbleRowButton*>(
                content_view->children().at(3))
                ->GetSubtitleText());
}

TEST_F(GlicActivityListBubbleTest, RowButtonDisplaysTitleAndSubtitle) {
  GlicActivityRowViewModel model;
  model.title = u"Custom Task Title";
  model.has_tab = true;
  model.subtitle = u"Custom Subtitle";
  auto button = std::make_unique<GlicActivityListBubbleRowButton>(model);

  EXPECT_EQ(u"Custom Task Title", button->GetTitleText());
  EXPECT_EQ(u"Custom Subtitle", button->GetSubtitleText());
}

TEST_F(GlicActivityListBubbleTest,
       ExperimentalTriggeringCompletedTaskSubtitleText) {
  GlicActivityRowViewModel model;
  model.title = u"title";
  model.has_tab = true;
  model.subtitle = l10n_util::GetStringUTF16(
      IDS_EXPERIMENTAL_TRIGGERING_TASK_LIST_BUBBLE_ROW_COMPLETED_TASK_SUBTITLE);
  auto button = std::make_unique<GlicActivityListBubbleRowButton>(model);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(
          IDS_EXPERIMENTAL_TRIGGERING_TASK_LIST_BUBBLE_ROW_COMPLETED_TASK_SUBTITLE),
      button->GetSubtitleText());

  model.subtitle = l10n_util::GetStringUTF16(
      IDS_ACTOR_TASK_LIST_BUBBLE_ROW_COMPLETED_TASK_SUBTITLE);
  button = std::make_unique<GlicActivityListBubbleRowButton>(model);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_COMPLETED_TASK_SUBTITLE),
            button->GetSubtitleText());
}

// The bubble is shown activated in response to a task update. It has no dialog
// buttons, so unless it explicitly focuses one of its rows the widget is
// activated with nothing focused inside it, and screen readers are left with no
// way into the bubble.
TEST_F(GlicActivityListBubbleTest, ShowBubbleFocusesFirstRow) {
  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[CreatePausedTask()] = true;
  task_list[CreatePausedTask()] = false;

  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));
  ASSERT_TRUE(actor_task_list_bubble);

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(actor_task_list_bubble);
  ASSERT_EQ(2u, content_view->children().size());

  views::WidgetDelegate* delegate = actor_task_list_bubble->widget_delegate();
  EXPECT_EQ(content_view->children().front(),
            delegate->GetInitiallyFocusedView());
  // Having a focused view makes the bubble expose the dialog role instead of
  // the alert dialog role, which is what makes screen readers announce it as a
  // dialog when focus moves into it.
  EXPECT_EQ(ax::mojom::Role::kDialog, delegate->GetAccessibleWindowRole());
}

// Rows for tasks whose tab was closed are disabled and cannot take focus, so
// initial focus must skip past them.
TEST_F(GlicActivityListBubbleTest, ShowBubbleSkipsDisabledRowsForInitialFocus) {
  // Paused task with no tab. Sorts first because it requires attention, but is
  // rendered as a disabled "Tab closed" row.
  actor::TaskId closed_tab_task = actor_service_->CreateTaskForTesting();
  actor_service_->GetTask(closed_tab_task)->Pause(/*from_actor=*/true);

  // Acting task with a tab. Sorts last but is the first enabled row.
  actor::TaskId acting_task = actor_service_->CreateTaskForTesting();
  base::RunLoop loop;
  actor_service_->GetTask(acting_task)
      ->AddActorSurface(
          actor::ActorSurfaceHandle::From(mock_tab().GetHandle()),
          /*stop_task_on_detach=*/true,
          base::BindLambdaForTesting([&](actor::mojom::ActionResultPtr result) {
            EXPECT_TRUE(actor::IsOk(*result));
            loop.Quit();
          }));
  loop.Run();

  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[closed_tab_task] = false;
  task_list[acting_task] = false;

  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));
  ASSERT_TRUE(actor_task_list_bubble);

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(actor_task_list_bubble);
  ASSERT_EQ(2u, content_view->children().size());
  ASSERT_FALSE(content_view->children().front()->GetEnabled());
  ASSERT_TRUE(content_view->children().back()->GetEnabled());

  EXPECT_EQ(
      content_view->children().back(),
      actor_task_list_bubble->widget_delegate()->GetInitiallyFocusedView());
}

// When nothing in the bubble can take focus, it must keep the alert dialog role
// so that its contents are still announced when it appears.
TEST_F(GlicActivityListBubbleTest, BubbleWithOnlyDisabledRowsKeepsAlertRole) {
  actor::TaskId id = actor_service_->CreateTaskForTesting();
  actor_service_->GetTask(id)->Pause(/*from_actor=*/true);
  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[id] = false;

  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));
  ASSERT_TRUE(actor_task_list_bubble);

  views::WidgetDelegate* delegate = actor_task_list_bubble->widget_delegate();
  EXPECT_EQ(nullptr, delegate->GetInitiallyFocusedView());
  EXPECT_EQ(ax::mojom::Role::kAlertDialog, delegate->GetAccessibleWindowRole());
}

TEST_F(GlicActivityListBubbleTest, ActivityHubDisabled_OnlyActorTasksInBubble) {
  EXPECT_EQ(nullptr, GlicActivityManager::Get(profile()));

  absl::flat_hash_map<actor::TaskId, bool> task_list;
  task_list[CreatePausedTask()] = true;
  views::Widget* actor_task_list_bubble =
      CreateBubbleView(std::move(task_list));
  ASSERT_TRUE(actor_task_list_bubble);

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(actor_task_list_bubble);
  // Only the Actor task is present when Activity Hub is disabled.
  EXPECT_EQ(1u, content_view->children().size());
  EXPECT_EQ(u"Test Task", static_cast<GlicActivityListBubbleRowButton*>(
                              content_view->children().front())
                              ->GetTitleText());
}

class GlicActivityListBubbleActivityHubTest
    : public GlicActivityListBubbleTest {
 public:
  GlicActivityListBubbleActivityHubTest()
      : GlicActivityListBubbleTest(/*enable_activity_hub=*/true) {}
};

TEST_F(GlicActivityListBubbleActivityHubTest,
       ActivityHubEnabled_HeterogeneousActivitiesInBubble) {
  auto* activity_manager = &mock_glic_service_->activity_manager_impl();
  ASSERT_TRUE(activity_manager);
  activity_manager->OnConversationActivityStateChanged(
      "conv-1", {.state = glic::GlicActivityState::kCompleted,
                 .title = "Gemini Chat",
                 .preview_snippet = "Response preview"});
  activity_manager->OnTabAddedToTask(CreatePausedTask());

  bubble_ = std::make_unique<GlicActivityListBubble>(
      controller_->CreateRowViewModels());
  bubble_->Show(views::BubbleAnchor(anchor_widget_->GetContentsView()));
  views::Widget* actor_task_list_bubble = bubble_->widget();
  ASSERT_TRUE(actor_task_list_bubble);

  views::View* content_view =
      GetContentViewInGlicActivityListBubble(actor_task_list_bubble);
  // Both Actor task and Conversation activity are present.
  EXPECT_EQ(2u, content_view->children().size());

  auto* task_button = static_cast<GlicActivityListBubbleRowButton*>(
      content_view->children().front());
  EXPECT_EQ(u"Test Task", task_button->GetTitleText());

  auto* conv_button = static_cast<GlicActivityListBubbleRowButton*>(
      content_view->children().back());
  EXPECT_EQ(u"Gemini Chat", conv_button->GetTitleText());
  EXPECT_EQ(u"Response preview", conv_button->GetSubtitleText());

  // Click the conversation row.
  ui::MouseEvent click_event(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(conv_button).NotifyClick(click_event);

  // Verify activity is marked as seen.
  glic::GlicActivityKey key{glic::GlicActivityType::kConversationResponse,
                            "conv-1"};
  auto it = activity_manager->activities().find(key);
  ASSERT_TRUE(it != activity_manager->activities().end());
  EXPECT_TRUE(it->second.has_been_seen);
}

TEST_F(GlicActivityListBubbleTest, RowButtonResolvesSemanticIcons) {
  {
    GlicActivityRowViewModel model;
    model.icon = GlicActivityIcon::kNone;
    model.title = u"Title";
    auto button = std::make_unique<GlicActivityListBubbleRowButton>(model);
    EXPECT_EQ(nullptr, FindChildOfType<views::ImageView>(button.get()));
  }

  struct TestCase {
    GlicActivityIcon icon;
    raw_ptr<const gfx::VectorIcon> expected_vector_icon;
  };
  const TestCase kTestCases[] = {
      {GlicActivityIcon::kCursorSpark, &kCursorSparkIcon},
      {GlicActivityIcon::kAutoBrowse,
       &GlicVectorIconManager::GetVectorIcon(IDR_ACTOR_AUTO_BROWSE_ICON)},
      {GlicActivityIcon::kHourglass,
       &(features::IsRoundedIconsEnabled() ? kHourglassIcon
                                           : kHourglassOldIcon)},
      {GlicActivityIcon::kTaskSpark,
       &(features::IsRoundedIconsEnabled() ? kTaskSparkIcon
                                           : kTaskSparkOldIcon)},
      {GlicActivityIcon::kChatSpark, &vector_icons::kChatSparkIcon},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(std::to_underlying(test_case.icon));
    GlicActivityRowViewModel model;
    model.icon = test_case.icon;
    model.title = u"Title";
    auto button = std::make_unique<GlicActivityListBubbleRowButton>(model);
    auto* image_view = FindChildOfType<views::ImageView>(button.get());
    ASSERT_TRUE(image_view);
    EXPECT_EQ(test_case.expected_vector_icon.get(),
              image_view->GetImageModel().GetVectorIcon().vector_icon());
  }
}

TEST_F(GlicActivityListBubbleTest, RowButtonAppliesHighlightAndDisabledColors) {
  struct TestCase {
    bool is_enabled;
    bool is_highlighted;
    ui::ColorId expected_color;
  };
  constexpr TestCase kTestCases[] = {
      {false, true, ui::kColorSysStateDisabled},
      {true, true, ui::kColorSysPrimary},
      {true, false, ui::kColorMenuIcon},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "is_enabled=" << test_case.is_enabled
                 << ", is_highlighted=" << test_case.is_highlighted);
    GlicActivityRowViewModel model;
    model.icon = GlicActivityIcon::kCursorSpark;
    model.title = u"Title";
    model.subtitle = u"Subtitle";
    model.is_enabled = test_case.is_enabled;
    model.is_highlighted = test_case.is_highlighted;
    auto button = std::make_unique<GlicActivityListBubbleRowButton>(model);

    auto* image_view = FindChildOfType<views::ImageView>(button.get());
    ASSERT_TRUE(image_view);
    EXPECT_EQ(ui::ColorVariant(test_case.expected_color),
              image_view->GetImageModel().GetVectorIcon().color());

    auto* labels_container =
        FindChildOfType<views::FlexLayoutView>(button.get());
    ASSERT_TRUE(labels_container);
    ASSERT_GE(labels_container->children().size(), 2u);
    auto* subtitle =
        views::AsViewClass<views::Label>(labels_container->children()[1]);
    ASSERT_TRUE(subtitle);
    EXPECT_EQ(ui::ColorVariant(test_case.expected_color),
              subtitle->GetRequestedEnabledColor());
  }
}

TEST_F(GlicActivityListBubbleTest, RowButtonHeightStableOnHover) {
  for (const std::u16string& subtitle : {u"", u"Working..."}) {
    SCOPED_TRACE(subtitle.empty() ? "single_line" : "two_line");
    GlicActivityRowViewModel model;
    model.icon = GlicActivityIcon::kChatSpark;
    model.title = u"Trip Planner";
    model.subtitle = subtitle;
    model.has_tab = true;
    model.is_enabled = true;

    auto button = std::make_unique<GlicActivityListBubbleRowButton>(model);
    EXPECT_FALSE(button->GetInstallFocusRingOnFocus());
    ASSERT_FALSE(button->GetRedirectIconForTesting()->GetVisible());

    constexpr int kRowWidth = 320;
    const int initial_preferred_height = button->GetPreferredSize().height();
    const int initial_height_for_width = button->GetHeightForWidth(kRowWidth);

    if (subtitle.empty()) {
      button->SetBounds(0, 0, kRowWidth, initial_height_for_width);
      button->InvalidateLayout();
      views::test::RunScheduledLayout(button.get());
      auto* labels_container =
          FindChildOfType<views::FlexLayoutView>(button.get());
      ASSERT_TRUE(labels_container);
      const int top_padding = labels_container->y();
      const int bottom_padding =
          button->height() - labels_container->bounds().bottom();
      EXPECT_LE(std::abs(top_padding - bottom_padding), 1);
    }

    ui::MouseEvent enter_event(ui::EventType::kMouseEntered, gfx::Point(),
                               gfx::Point(), base::TimeTicks(), 0, 0);
    button->OnMouseEntered(enter_event);
    EXPECT_TRUE(button->GetRedirectIconForTesting()->GetVisible());
    EXPECT_EQ(button->GetPreferredSize().height(), initial_preferred_height);
    EXPECT_EQ(button->GetHeightForWidth(kRowWidth), initial_height_for_width);

    ui::MouseEvent exit_event(ui::EventType::kMouseExited, gfx::Point(),
                              gfx::Point(), base::TimeTicks(), 0, 0);
    button->OnMouseExited(exit_event);
    EXPECT_FALSE(button->GetRedirectIconForTesting()->GetVisible());
    EXPECT_EQ(button->GetPreferredSize().height(), initial_preferred_height);
    EXPECT_EQ(button->GetHeightForWidth(kRowWidth), initial_height_for_width);
  }
}

TEST_F(GlicActivityListBubbleTest, UpdateRowsInPlaceWithoutRecreatingWidget) {
  GlicActivityRowViewModel row1;
  row1.task_id = actor::TaskId(1);
  row1.icon = GlicActivityIcon::kAutoBrowse;
  row1.title = u"Book tickets";
  row1.subtitle = u"Working on your task...";
  row1.has_tab = true;
  row1.is_enabled = true;

  bool destroyed = false;
  bubble_ = std::make_unique<GlicActivityListBubble>(
      std::vector<GlicActivityRowViewModel>{row1},
      base::BindLambdaForTesting([&]() { destroyed = true; }));
  bubble_->Show(views::BubbleAnchor(anchor_widget_->GetContentsView()));
  views::Widget* widget = bubble_->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(bubble_->IsShowing());

  views::View* content_view = GetContentViewInGlicActivityListBubble(widget);
  ASSERT_TRUE(content_view);
  ASSERT_EQ(1u, content_view->children().size());
  views::View* initial_row_view = content_view->children().front();

  // Identical display state is a no-op: widget and row views remain intact.
  EXPECT_TRUE(bubble_->UpdateRows({row1}));
  EXPECT_FALSE(destroyed);
  EXPECT_EQ(widget, bubble_->widget());
  EXPECT_TRUE(bubble_->IsShowing());
  ASSERT_EQ(1u, content_view->children().size());
  EXPECT_EQ(initial_row_view, content_view->children().front());

  // Changing display state updates children in-place on the same widget.
  row1.subtitle = u"Check task";
  row1.needs_review = true;
  row1.is_highlighted = true;
  GlicActivityRowViewModel row2;
  row2.conversation_id = "conv-2";
  row2.icon = GlicActivityIcon::kChatSpark;
  row2.title = u"Trip Planner";
  row2.has_tab = true;
  row2.is_enabled = true;

  EXPECT_TRUE(bubble_->UpdateRows({row1, row2}));
  EXPECT_FALSE(destroyed);
  EXPECT_EQ(widget, bubble_->widget());
  EXPECT_TRUE(bubble_->IsShowing());
  ASSERT_EQ(2u, content_view->children().size());
  EXPECT_EQ(u"Check task", static_cast<GlicActivityListBubbleRowButton*>(
                               content_view->children()[0])
                               ->GetSubtitleText());
  EXPECT_EQ(u"Trip Planner", static_cast<GlicActivityListBubbleRowButton*>(
                                 content_view->children()[1])
                                 ->GetTitleText());

  // Updating with no rows closes the bubble.
  views::test::WidgetDestroyedWaiter waiter(widget);
  EXPECT_FALSE(bubble_->UpdateRows({}));
  waiter.Wait();
  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(bubble_->IsShowing());
}
}  // namespace glic
