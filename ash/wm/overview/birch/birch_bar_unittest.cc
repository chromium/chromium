// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <memory>
#include <string>
#include <utility>

#include "ash/birch/birch_item.h"
#include "ash/birch/birch_item_remover.h"
#include "ash/birch/birch_model.h"
#include "ash/birch/coral_constants.h"
#include "ash/birch/test_birch_client.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/display/screen_orientation_controller_test_api.h"
#include "ash/public/cpp/shelf_prefs.h"
#include "ash/public/cpp/shelf_types.h"
#include "ash/public/cpp/shell_window_ids.h"
#include "ash/public/cpp/test/test_image_downloader.h"
#include "ash/resources/vector_icons/vector_icons.h"
#include "ash/root_window_controller.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shelf/shelf.h"
#include "ash/shell.h"
#include "ash/shell_observer.h"
#include "ash/style/switch.h"
#include "ash/system/time/calendar_unittest_utils.h"
#include "ash/system/toast/anchored_nudge_manager_impl.h"
#include "ash/test/ash_test_base.h"
#include "ash/wallpaper/views/wallpaper_widget_controller.h"
#include "ash/wm/coral/coral_test_util.h"
#include "ash/wm/desks/desks_util.h"
#include "ash/wm/fullscreen_window_finder.h"
#include "ash/wm/overview/birch/birch_bar_context_menu_model.h"
#include "ash/wm/overview/birch/birch_bar_controller.h"
#include "ash/wm/overview/birch/birch_bar_menu_model_adapter.h"
#include "ash/wm/overview/birch/birch_bar_view.h"
#include "ash/wm/overview/birch/birch_chip_button.h"
#include "ash/wm/overview/birch/birch_chip_context_menu_model.h"
#include "ash/wm/overview/overview_controller.h"
#include "ash/wm/overview/overview_grid.h"
#include "ash/wm/overview/overview_grid_test_api.h"
#include "ash/wm/overview/overview_session.h"
#include "ash/wm/overview/overview_test_util.h"
#include "ash/wm/overview/overview_utils.h"
#include "ash/wm/splitview/split_view_controller.h"
#include "ash/wm/splitview/split_view_types.h"
#include "ash/wm/tablet_mode/tablet_mode_controller.h"
#include "ash/wm/window_util.h"
#include "ash/wm/wm_metrics.h"
#include "base/auto_reset.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_mock_clock_override.h"
#include "base/uuid.h"
#include "components/account_id/account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/test/mock_window_observer.h"
#include "ui/aura/window.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/test/layer_animation_stopped_waiter.h"
#include "ui/display/manager/display_manager.h"
#include "ui/display/screen.h"
#include "ui/display/test/display_manager_test_api.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/core/window_util.h"

namespace ash {

using chromeos::AppType;

namespace {

// Returns the pref service to use for Birch bar prefs.
PrefService* GetPrefService() {
  return Shell::Get()->session_controller()->GetPrimaryUserPrefService();
}

// Check if given suggestion types are shown in the bar chips.
bool HasSuggestionTypes(
    const std::vector<BirchItemType>& types,
    const std::vector<raw_ptr<BirchChipButtonBase>>& chips) {
  return std::ranges::all_of(types, [&](BirchItemType type) {
    return std::ranges::any_of(chips, [&](raw_ptr<BirchChipButtonBase> chip) {
      return chip->GetItem()->GetType() == type;
    });
  });
}

void WaitLayerAnimationEnd(ui::Layer* layer) {
  ASSERT_TRUE(layer->GetAnimator()->is_animating());
  ui::LayerAnimationStoppedWaiter().Wait(layer);
}

////////////////////////////////////////////////////////////////////////////////
// TestBirchItem:
class TestBirchItem : public BirchItem {
 public:
  TestBirchItem(const std::u16string& title,
                const std::u16string& subtitle,
                const std::optional<std::u16string>& addon_label,
                float ranking = 1.0f)
      : BirchItem(title, subtitle) {
    set_ranking(ranking);
    if (addon_label) {
      set_addon_label(*addon_label);
    }
  }
  TestBirchItem(const BirchItem&) = delete;
  const BirchItem& operator=(const BirchItem&) = delete;
  ~TestBirchItem() override = default;

  // BirchItem:
  BirchItemType GetType() const override { return BirchItemType::kTest; }
  std::string ToString() const override {
    return std::string("Test item ") + base::UTF16ToUTF8(title());
  }
  void PerformAction() override {}
  void LoadIcon(LoadIconCallback callback) const override {
    std::move(callback).Run(
        PrimaryIconType::kIcon, SecondaryIconType::kNoIcon,
        ui::ImageModel::FromVectorIcon(kSettingsIcon, SK_ColorBLACK, 20));
  }
};

void ExpectUnactivatedAndActivate(aura::Window* target) {
  EXPECT_FALSE(wm::IsActiveWindow(target));
  wm::ActivateWindow(target);
  EXPECT_TRUE(wm::IsActiveWindow(target));
}

// Counts `ShellObserver::OnFullscreenStateChanged()` calls and tracks whether
// any occurred while the root had an active fullscreen window.
class FullscreenChangeCounter : public ShellObserver {
 public:
  FullscreenChangeCounter() { observation_.Observe(Shell::Get()); }
  FullscreenChangeCounter(const FullscreenChangeCounter&) = delete;
  FullscreenChangeCounter& operator=(const FullscreenChangeCounter&) = delete;
  ~FullscreenChangeCounter() override = default;

  int count() const { return count_; }
  int root_fullscreen_count() const { return root_fullscreen_count_; }

  // ShellObserver:
  void OnFullscreenStateChanged(bool is_fullscreen,
                                aura::Window* container) override {
    ++count_;
    if (is_fullscreen &&
        GetWindowForFullscreenModeInRoot(container->GetRootWindow())) {
      ++root_fullscreen_count_;
    }
  }

 private:
  int count_ = 0;
  int root_fullscreen_count_ = 0;
  base::ScopedObservation<Shell, ShellObserver> observation_{this};
};

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// BirchBarTestBase:
class BirchBarTestBase : public AshTestBase {
 public:
  BirchBarTestBase() = default;
  BirchBarTestBase(const BirchBarTestBase&) = delete;
  BirchBarTestBase& operator=(const BirchBarTestBase&) = delete;
  ~BirchBarTestBase() override = default;

  // AshTestBase:
  void SetUpInitParams(AshTestHelper::InitParams& init_params) override {
    AshTestBase::SetUpInitParams(init_params);
    // TODO(crbug.com/473653626): Migrate to AshTestHelper::LogIn().
    // ScopedCoralGenAIAvailability registers and logs in a user to
    // UserManager by itself.
    init_params.use_legacy_login = true;
  }

  void SetUp() override {
    AshTestBase::SetUp();

    // Coral's GenAI age check queries the process-wide IdentityManagerProvider,
    // which is only installed in production. Install a test double whose
    // account reports the GenAI capability, so entering overview (which fetches
    // coral data) resolves coral as available rather than crashing.
    coral_gen_ai_availability_ = std::make_unique<ScopedCoralGenAIAvailability>(
        AccountId::FromUserEmailGaiaId("coral-test@gmail.com",
                                       GaiaId("coral-test-gaia-id")));

    image_downloader_ = std::make_unique<ash::TestImageDownloader>();

    // Set prefs of all suggestion types and show suggestions enabled.
    for (const auto& pref_name :
         {prefs::kBirchShowSuggestions, prefs::kBirchUseCalendar,
          prefs::kBirchUseWeather, prefs::kBirchUseFileSuggest,
          prefs::kBirchUseChromeTabs, prefs::kBirchUseLostMedia,
          prefs::kBirchUseReleaseNotes, prefs::kBirchUseCoral}) {
      GetPrefService()->SetBoolean(pref_name, true);
    }

    // Create test birch client and weather provider.
    auto* birch_model = Shell::Get()->birch_model();
    birch_client_ = std::make_unique<TestBirchClient>(birch_model);
    birch_model->SetClientAndInit(birch_client_.get());
    auto weather_provider =
        std::make_unique<TestBirchDataProvider<BirchWeatherItem>>(
            base::BindRepeating(&BirchModel::SetWeatherItems,
                                base::Unretained(birch_model)),
            prefs::kBirchUseWeather);
    weather_provider_ = weather_provider.get();
    birch_model->OverrideWeatherProviderForTest(std::move(weather_provider));

    base::RunLoop run_loop;
    Shell::Get()
        ->birch_model()
        ->GetItemRemoverForTest()
        ->SetProtoInitCallbackForTest(run_loop.QuitClosure());
    run_loop.Run();
  }

  void TearDown() override {
    Shell::Get()->birch_model()->SetClientAndInit(nullptr);
    weather_provider_ = nullptr;
    birch_client_.reset();
    image_downloader_.reset();
    // Do not reset `coral_gen_ai_availability_` here: it installs the
    // UserManager that AshTestHelper's SessionManager observes, and that
    // SessionManager is destroyed by AshTestBase::TearDown(), so the helper
    // must outlive it. It tears down with the fixture instead.
    AshTestBase::TearDown();
  }

  std::unique_ptr<TestImageDownloader> image_downloader_;
  std::unique_ptr<ScopedCoralGenAIAvailability> coral_gen_ai_availability_;

 protected:
  // Adds a number of `num` file birch items to data source.
  void SetFileItems(size_t num) {
    std::vector<BirchFileItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(
          /*file_path=*/base::FilePath(base::StringPrintf("test path %lu", i)),
          "title",
          /*justification=*/u"suggestion",
          /*timestamp=*/base::Time(),
          /*file_id=*/base::StringPrintf("file_id_%lu", i),
          /*icon_url=*/"icon_url");
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetFileSuggestItems(item_list);
  }

  // Adds a number of `num` calendar birch items to data source.
  void SetCalendarItems(size_t num) {
    std::vector<BirchCalendarItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(
          /*title=*/u"Event " + base::NumberToString16(i),
          /*start_time=*/base::Time(),
          /*end_time=*/base::Time(),
          /*calendar_url=*/GURL(),
          /*conference_url=*/GURL(),
          /*event_id=*/base::StringPrintf("event_id_%ld", i),
          /*all_day_event=*/false);
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetCalendarItems(item_list);
  }

  // Adds a number of `num` tab birch items to data source.
  void SetTabItems(size_t num) {
    std::vector<BirchTabItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(
          /*title=*/u"tab", /*url*/ GURL("https://www.example.com/"),
          /*timestamp=*/base::Time(),
          /*favicon_url=*/GURL("https://www.favicon.com/"),
          /*session_name=*/"session",
          /*form_factor=*/BirchTabItem::DeviceFormFactor::kDesktop);
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetRecentTabsItems(item_list);
  }

  // Adds `num` last active birch items to data source.
  void SetLastActiveItems(size_t num) {
    std::vector<BirchLastActiveItem> item_list;
    for (size_t i = 0; i < num; ++i) {
      item_list.emplace_back(u"last active", GURL("https://yahoo.com/"),
                             base::Time());
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetLastActiveItems(item_list);
  }

  // Adds `num` most visited birch items to data source.
  void SetMostVisitedItems(size_t num) {
    std::vector<BirchMostVisitedItem> item_list;
    for (size_t i = 0; i < num; ++i) {
      item_list.emplace_back(u"most visited", GURL("https://google.com/"));
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetMostVisitedItems(item_list);
  }

  // Adds a number of `num` self share birch items to data source.
  void SetSelfShareItems(size_t num) {
    std::vector<BirchSelfShareItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(
          /*guid=*/u"self share guid", /*title*/ u"self share tab",
          /*url=*/GURL("https://www.exampletwo.com/"),
          /*shared_time=*/base::Time(), /*device_name=*/u"my device",
          /*secondary_icon_type=*/SecondaryIconType::kTabFromDesktop,
          /*activation_callback=*/base::DoNothing());
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetSelfShareItems(item_list);
  }

  // Adds `num` lost media items to data source.
  void SetLostMediaItems(size_t num,
                         const std::u16string& media_title = u"media title") {
    std::vector<BirchLostMediaItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(
          /*source_url=*/GURL("https://www.source.com/"),
          /*media_title=*/media_title,
          /*backup_icon=*/std::nullopt,
          /*secondary_icon_type=*/SecondaryIconType::kLostMediaVideo,
          /*activation_callback=*/base::DoNothing());
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetLostMediaItems(item_list);
  }

  // Adds a number of `num` release notes birch items to data source.
  void SetReleaseNotesItems(size_t num) {
    std::vector<BirchReleaseNotesItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(/*release_notes_title=*/u"note",
                             /*release_notes_text=*/u"explore",
                             /*url=*/GURL("https://www.example.com/"),
                             /*first_seen=*/base::Time());
      item_list.back().set_ranking(1.0f);
    }
    birch_client_->SetReleaseNotesItems(item_list);
  }

  // Adds a number of `num` weather birch items to data source.
  void SetWeatherItems(size_t num) {
    std::vector<BirchWeatherItem> item_list;
    for (size_t i = 0; i < num; i++) {
      item_list.emplace_back(/*weather_description=*/u"cloudy",
                             /*temperature=*/72.f,
                             /*icon_url=*/GURL("http://icon.com/"));
      item_list.back().set_ranking(1.0f);
    }
    weather_provider_->set_items(item_list);
  }

  // Adds `num` coral items to data source.
  void SetCoralItems(size_t num, CoralSource source = CoralSource::kUnknown) {
    // The number of coral items cannot exceed 2.
    ASSERT_GE(2u, num);

    std::vector<coral::mojom::GroupPtr> test_groups;
    if (num >= 1u) {
      auto test_group =
          CreateTestGroup({{"Reddit", GURL("https://www.reddit.com/")},
                           {"Figma", GURL("https://www.figma.com/")},
                           {"Notion", GURL("https://www.notion.so/")},
                           {"Settings", "odknhmnlageboeamepcngndbggdpaobj"}},
                          "Coral Group 1", base::Token(1, 2));
      test_groups.push_back(std::move(test_group));
    }

    if (num == 2u) {
      auto test_group =
          CreateTestGroup({{"IKEA", GURL("https://www.ikea.com/")},
                           {"NHL", GURL("https://www.nhl.com/")},
                           {"Google", GURL("https://www.google.com/")},
                           {"Files", "fkiggjmkendpmbegkagpmagjepfkpmeb"}},
                          "Coral Group 2", base::Token(2, 3));
      test_groups.push_back(std::move(test_group));
    }

    OverrideTestResponse(std::move(test_groups), source);
  }

  BirchBarMenuModelAdapter* GetBirchBarChipMenuModelAdaper() {
    auto* overview_session = GetOverviewSession();
    CHECK(overview_session);
    return overview_session->birch_bar_controller()
        ->chip_menu_model_adapter_.get();
  }

  const std::vector<std::unique_ptr<BirchItem>>& GetBirchItemsInController()
      const {
    auto* overview_session = GetOverviewSession();
    CHECK(overview_session);
    return overview_session->birch_bar_controller()->items_;
  }

  // Remove the item and its related chips from current birch bars at given
  // `pos`.
  void RemoveItem(size_t pos) {
    auto* birch_bar_controller = BirchBarController::Get();
    ASSERT_LT(pos, birch_bar_controller->items_.size());
    auto iter = birch_bar_controller->items_.begin() + pos;
    birch_bar_controller->RemoveItemChips(iter->get());
    birch_bar_controller->items_.erase(iter);
  }

  std::unique_ptr<TestBirchClient> birch_client_;
  raw_ptr<TestBirchDataProvider<BirchWeatherItem>> weather_provider_;

 private:
  base::test::ScopedFeatureList feature_list_{features::kCoralFeature};
};

// Adds a mock clock override to the test since the time may impact the ranking
// of the chips.
class BirchBarTest : public BirchBarTestBase {
 public:
  BirchBarTest() = default;
  BirchBarTest(const BirchBarTest&) = delete;
  BirchBarTest& operator=(const BirchBarTest&) = delete;
  ~BirchBarTest() override = default;

  void SetUp() override {
    BirchBarTestBase::SetUp();
    // Prepare a file item for test.
    SetFileItems(/*num=*/1);
  }

 private:
  // Ensure base::Time::Now() is a fixed value.
  base::ScopedMockClockOverride mock_clock_override_;
};

// Tests that the birch bar will be shown in the normal Overview.
TEST_F(BirchBarTest, ShowBirchBar) {
  EnterOverview();
  EXPECT_TRUE(
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).birch_bar_view());
}

TEST_F(BirchBarTest, DoNotShowBirchBarForSecondaryUser) {
  // Sign in a secondary user.
  SimulateUserLogin(AccountId::FromUserEmail("user2@test.com"));
  ASSERT_FALSE(Shell::Get()->session_controller()->IsUserPrimary());

  EnterOverview();
  EXPECT_FALSE(
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).birch_bar_view());
}

TEST_F(BirchBarTest, RecordsHistogramWhenChipsShown) {
  // Ensure a consistent timezone for this test.
  calendar_test_utils::ScopedLibcTimeZone scoped_timezone(
      "America/Los_Angeles");

  base::HistogramTester histograms;

  // Add an ongoing calendar event at the current time. This will create a
  // suggestion chip. Note that SetUp() also adds a file item.
  std::vector<BirchCalendarItem> items;
  items.emplace_back(u"Event", base::Time::Now() - base::Minutes(30),
                     base::Time::Now() + base::Minutes(30), GURL(), GURL(),
                     std::string(), /*all_day_event=*/false);
  birch_client_->SetCalendarItems(items);

  base::RunLoop data_fetch_run_loop;
  Shell::Get()->birch_model()->SetDataFetchCallbackForTest(
      data_fetch_run_loop.QuitClosure());

  // Entering overview shows the birch bar and starts the data fetch.
  EnterOverview();
  data_fetch_run_loop.Run();

  // One impression was recorded for the birch bar.
  histograms.ExpectBucketCount("Ash.Birch.Bar.Impression", true, 1);

  // Two chips were shown.
  histograms.ExpectBucketCount("Ash.Birch.ChipCount", 2, 1);

  // One impression was recorded for each chip type.
  histograms.ExpectBucketCount("Ash.Birch.Chip.Impression",
                               BirchItemType::kFile, 1);
  histograms.ExpectBucketCount("Ash.Birch.Chip.Impression",
                               BirchItemType::kCalendar, 1);
}

// Tests that we get expected records when showing/hiding/activating the coral
// chips.
TEST_F(BirchBarTest, RecordsHistogramForCoralChips) {
  birch_client_->Reset();

  base::HistogramTester histograms;

  // Add one restore chip.
  SetCoralItems(1, CoralSource::kPostLogin);

  // Entering overview shows the birch bar.
  EnterOverview();

  const auto& restore_chips =
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).GetBirchChips();
  ASSERT_EQ(restore_chips.size(), 1u);

  // One cluster count was recorded for the coral chip.
  histograms.ExpectBucketCount("Ash.Birch.Coral.ClusterCount", 1, 1);

  // Clicking on the restore chip to restore the group and exit Overview.
  LeftClickOn(restore_chips[0]);

  // One restore action was recorded.
  histograms.ExpectBucketCount("Ash.Birch.Coral.Action",
                               BirchCoralItem::ActionType::kRestore, 1);

  // One chip activation was recorded.
  histograms.ExpectBucketCount("Ash.Birch.Chip.Activate", BirchItemType::kCoral,
                               1);

  ASSERT_FALSE(IsInOverviewSession());

  // Add two in-session chips.
  SetCoralItems(2, CoralSource::kInSession);

  // Entering overview shows the birch bar.
  EnterOverview();

  const auto& in_session_chips =
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).GetBirchChips();
  ASSERT_EQ(in_session_chips.size(), 2u);

  // Two cluster count was recorded for the coral chip.
  histograms.ExpectBucketCount("Ash.Birch.Coral.ClusterCount", 2, 1);

  // Hide the one chip.
  BirchBarController::Get()->OnItemHiddenByUser(in_session_chips[0]->GetItem());
  ASSERT_EQ(in_session_chips.size(), 1u);

  // Clicking on the in-session chip to launch the group.
  LeftClickOn(in_session_chips[0]);

  // One restore action was recorded.
  histograms.ExpectBucketCount("Ash.Birch.Coral.Action",
                               BirchCoralItem::ActionType::kLaunchToNewDesk, 1);

  // Another chip activation was recorded.
  histograms.ExpectBucketCount("Ash.Birch.Chip.Activate", BirchItemType::kCoral,
                               2);
}

// Tests that the birch bar will be hidden in the partial Overview with a split
// screen.
TEST_F(BirchBarTest, HideBirchBarInPartialSplitScreen) {
  // Create two windows.
  auto window_1 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100});
  // Need another window to keep partial Overview when `window_1` is snapped in
  // Overview session.
  auto window_2 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 200});

  EnterOverview();

  // The birch bar should be shown in the normal Overview.
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);
  EXPECT_TRUE(grid_test_api.birch_bar_view());

  // Snap window 1 to create a split screen and the birch bar should be hidden.
  SplitViewController::Get(root_window)
      ->SnapWindow(window_1.get(), SnapPosition::kPrimary);
  EXPECT_FALSE(grid_test_api.birch_bar_view());

  // Dismiss the split screen, the birch bar should be shown.
  window_1.reset();
  EXPECT_TRUE(grid_test_api.birch_bar_view());
}

// Verifies that side-effect activations while updating birch or overview desk
// bar widgets outside split view do not exit overview and restore overview
// focus so selecting the window still exits overview. crbug.com/597766040.
TEST_F(BirchBarTest,
       ActivationDuringBirchAndDeskBarUpdatesDoesNotExitOverview) {
  auto window_1 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100});
  auto window_2 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 200});
  auto window_3 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 300});
  EnterOverview();

  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  aura::Window* desk_container =
      desks_util::GetActiveDeskContainerForRoot(root_window);
  OverviewController* overview_controller = OverviewController::Get();
  OverviewSession* session = GetOverviewSession();
  SplitViewController::Get(root_window)
      ->SnapWindow(window_1.get(), SnapPosition::kPrimary);
  ASSERT_TRUE(overview_controller->InOverviewSession());
  ASSERT_FALSE(OverviewGridTestApi(root_window).birch_bar_view());
  wm::ActivateWindow(session->GetOverviewFocusWindow());
  ASSERT_NE(window_util::GetActiveWindow(), window_2.get());
  ASSERT_NE(window_util::GetActiveWindow(), window_3.get());

  // Ending split view recreates `BirchBarWidget` and re-shows
  // `OverviewDeskBarWidget`; distinct targets keep both activations live.
  {
    aura::test::NiceMockWindowObserver observer(desk_container);
    EXPECT_CALL(observer, OnWindowAdded(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(observer, OnWindowVisibilityChanged(testing::_, testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(observer, OnWindowAdded(testing::Property(
                              &aura::Window::GetName, "BirchBarWidget")))
        .WillOnce([&] { ExpectUnactivatedAndActivate(window_2.get()); })
        .RetiresOnSaturation();
    EXPECT_CALL(observer, OnWindowVisibilityChanged(
                              testing::Property(&aura::Window::GetName,
                                                "OverviewDeskBarWidget"),
                              true))
        .WillOnce([&] { ExpectUnactivatedAndActivate(window_3.get()); })
        .RetiresOnSaturation();
    window_1.reset();
  }
  ASSERT_TRUE(overview_controller->InOverviewSession());
  ASSERT_TRUE(OverviewGridTestApi(root_window).birch_bar_view());

  // Destroying `BirchBarWidget` via the pref toggle must ignore side-effect
  // activations and restore `GetOverviewFocusWindow()`.
  ASSERT_NE(window_util::GetActiveWindow(), window_2.get());
  {
    aura::test::NiceMockWindowObserver observer(desk_container);
    EXPECT_CALL(observer, OnWindowRemoved(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(observer, OnWindowRemoved(testing::Property(
                              &aura::Window::GetName, "BirchBarWidget")))
        .WillOnce([&] { ExpectUnactivatedAndActivate(window_2.get()); })
        .RetiresOnSaturation();
    GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, false);
  }
  ASSERT_TRUE(overview_controller->InOverviewSession());
  EXPECT_FALSE(OverviewGridTestApi(root_window).birch_bar_view());
  EXPECT_EQ(window_util::GetActiveWindow(), session->GetOverviewFocusWindow());
  session->SelectWindow(session->GetOverviewItemForWindow(window_2.get()));
  EXPECT_FALSE(overview_controller->InOverviewSession());
}

// Verifies that creating `OverviewDeskBarWidget` on tablet-mode exit ignores
// side-effect activations and keeps desk-bar focus rather than `window`.
TEST_F(BirchBarTest, ActivationDuringMaybeInitDesksWidgetDoesNotExitOverview) {
  auto window = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100});
  TabletModeController* tablet_mode = Shell::Get()->tablet_mode_controller();
  tablet_mode->SetEnabledForTest(true);
  EnterOverview();
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  ASSERT_FALSE(GetOverviewGridForRoot(root_window)->desks_widget());
  ASSERT_NE(window_util::GetActiveWindow(), window.get());

  {
    aura::test::NiceMockWindowObserver observer(
        desks_util::GetActiveDeskContainerForRoot(root_window));
    EXPECT_CALL(observer, OnWindowVisibilityChanged(testing::_, testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(observer, OnWindowVisibilityChanged(
                              testing::Property(&aura::Window::GetName,
                                                "OverviewDeskBarWidget"),
                              true))
        .WillOnce([&] { ExpectUnactivatedAndActivate(window.get()); })
        .RetiresOnSaturation();
    tablet_mode->SetEnabledForTest(false);
  }
  ASSERT_TRUE(OverviewController::Get()->InOverviewSession());
  views::Widget* desks_widget =
      GetOverviewGridForRoot(root_window)->desks_widget();
  ASSERT_TRUE(desks_widget);
  EXPECT_EQ(window_util::GetActiveWindow(), desks_widget->GetNativeWindow());
}

// Verifies the transient-parent fullscreen scenario from crbug.com/597766040:
// adding `BirchBarWidget` on split-view exit must not trigger
// `WorkspaceLayoutManager::UpdateFullscreenState()`.
TEST_F(BirchBarTest, SplitViewExitWithFullscreenTransientChainKeepsOverview) {
  auto fullscreen_window =
      CreateWindowWithAppType(AppType::SYSTEM_APP, {0, 0, 400, 300});
  fullscreen_window->SetProperty(aura::client::kZOrderingKey,
                                 ui::ZOrderLevel::kFloatingWindow);
  fullscreen_window->SetProperty(aura::client::kShowStateKey,
                                 ui::mojom::WindowShowState::kFullscreen);
  auto snapped_window =
      CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100, 200, 200});
  auto overview_window =
      CreateWindowWithAppType(AppType::SYSTEM_APP, {120, 120, 200, 200});
  auto floating_window =
      CreateWindowWithAppType(AppType::SYSTEM_APP, {50, 50, 150, 150});
  floating_window->SetProperty(aura::client::kZOrderingKey,
                               ui::ZOrderLevel::kFloatingWindow);
  EnterOverview();

  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  SplitViewController* split_view = SplitViewController::Get(root_window);
  split_view->SnapWindow(snapped_window.get(), SnapPosition::kPrimary,
                         WindowSnapActionSource::kNotSpecified,
                         /*activate_window=*/true);
  ASSERT_FALSE(OverviewGridTestApi(root_window).birch_bar_view());
  ASSERT_TRUE(wm::IsActiveWindow(snapped_window.get()));

  // Link `snapped_window` across containers so no restack updates fullscreen
  // state early, leaving the desk's `is_fullscreen_` stale on `EndSplitView()`.
  FullscreenChangeCounter fullscreen_counter;
  ::wm::AddTransientChild(fullscreen_window.get(), snapped_window.get());
  ASSERT_EQ(0, fullscreen_counter.count());
  ASSERT_EQ(ui::ZOrderLevel::kFloatingWindow,
            floating_window->GetProperty(aura::client::kZOrderingKey));
  ASSERT_EQ(fullscreen_window.get(),
            GetWindowForFullscreenModeForContext(
                desks_util::GetActiveDeskContainerForRoot(root_window)));
  split_view->EndSplitView();

  // The only fullscreen notification fires after `OverviewModeFocusWidget` is
  // activated, when `GetWindowForFullscreenModeInRoot()` is null.
  EXPECT_EQ(1, fullscreen_counter.count());
  EXPECT_EQ(0, fullscreen_counter.root_fullscreen_count());
  ASSERT_TRUE(OverviewController::Get()->InOverviewSession());
  EXPECT_TRUE(OverviewGridTestApi(root_window).birch_bar_view());
  EXPECT_EQ(ui::ZOrderLevel::kFloatingWindow,
            floating_window->GetProperty(aura::client::kZOrderingKey));
}

// Verifies that hiding the active `saved_desk_library_widget()` on fade-out
// ignores side-effect activation and restores `GetOverviewFocusWindow()`.
TEST_F(BirchBarTest, SavedDeskFadeOutIgnoresSideEffectActivation) {
  auto window = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100});
  auto floating_window =
      CreateWindowWithAppType(AppType::SYSTEM_APP, {50, 50, 150, 150});
  floating_window->SetProperty(aura::client::kZOrderingKey,
                               ui::ZOrderLevel::kFloatingWindow);
  EnterOverview();
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  OverviewSession* session = GetOverviewSession();
  floating_window->parent()->StackChildAtTop(floating_window.get());
  session->ShowSavedDeskLibrary(base::Uuid(), u"", root_window);
  views::Widget* library =
      GetOverviewGridForRoot(root_window)->saved_desk_library_widget();
  ASSERT_TRUE(library);
  wm::ActivateWindow(library->GetNativeWindow());
  ASSERT_TRUE(library->IsActive());

  // Complete fade-out after `HideSavedDeskLibrary()` returns so
  // `OnSavedDeskGridFadedOut()` hides the active library widget on its own.
  gfx::ScopedAnimationDurationScaleMode non_zero(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);
  session->HideSavedDeskLibrary();
  ASSERT_FALSE(session->ignore_activations());
  ASSERT_TRUE(library->IsActive());
  library->GetLayer()->GetAnimator()->StopAnimating();
  EXPECT_TRUE(OverviewController::Get()->InOverviewSession());
  EXPECT_EQ(window_util::GetActiveWindow(), session->GetOverviewFocusWindow());
}

// Verifies that `AutoSnapController` skips auto-snapping while
// `OverviewSession::ignore_activations()` is set.
TEST_F(BirchBarTest, AutoSnapIgnoresActivationWhileOverviewIgnoresActivations) {
  auto window_1 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100});
  auto window_2 = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 200});
  EnterOverview();
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  OverviewController* overview_controller = OverviewController::Get();
  OverviewSession* session = GetOverviewSession();
  SplitViewController* split_view = SplitViewController::Get(root_window);
  split_view->SnapWindow(window_1.get(), SnapPosition::kPrimary);
  ASSERT_TRUE(overview_controller->InOverviewSession());
  wm::ActivateWindow(session->GetOverviewFocusWindow());
  ASSERT_NE(window_util::GetActiveWindow(), window_2.get());
  {
    const base::AutoReset<bool> ignore = session->ScopedIgnoreActivations();
    wm::ActivateWindow(window_2.get());
  }
  EXPECT_TRUE(overview_controller->InOverviewSession());
  EXPECT_EQ(SplitViewController::State::kPrimarySnapped, split_view->state());
}

// Verifies that `WindowState::DisableZOrdering()` style z-order demotion keeps
// `OverviewModeFocusWidget` in `AlwaysOnTopContainer`.
TEST_F(BirchBarTest,
       OverviewFocusWidgetStaysInAlwaysOnTopContainerOnZOrderDemotion) {
  auto window = CreateWindowWithAppType(AppType::SYSTEM_APP, {100, 100});
  EnterOverview();
  aura::Window* focus_window = GetOverviewSession()->GetOverviewFocusWindow();
  ASSERT_EQ(kShellWindowId_AlwaysOnTopContainer,
            focus_window->parent()->GetId());
  focus_window->SetProperty(aura::client::kZOrderingKey,
                            ui::ZOrderLevel::kNormal);
  EXPECT_EQ(kShellWindowId_AlwaysOnTopContainer,
            focus_window->parent()->GetId());
}

TEST_F(BirchBarTest, ShowBirchBarInTabletMode) {
  EnterOverview();
  // Convert to Tablet mode, the birch bar should be shown in Overview mode.
  auto* tablet_mode_controller = Shell::Get()->tablet_mode_controller();
  tablet_mode_controller->SetEnabledForTest(true);

  EnterOverview();
  EXPECT_TRUE(
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).birch_bar_view());
}

// Test that keyboard traversal on the birch bar works.
TEST_F(BirchBarTest, KeyboardTraversal) {
  SetCalendarItems(/*num=*/1);

  EnterOverview();
  auto birch_chips =
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).GetBirchChips();
  ASSERT_EQ(2u, birch_chips.size());

  // Tab through the default desk button and new desk button.
  PressAndReleaseKey(ui::VKEY_TAB);
  PressAndReleaseKey(ui::VKEY_TAB);

  // Tab through and verify the chips are focused.
  PressAndReleaseKey(ui::VKEY_TAB);
  EXPECT_TRUE(birch_chips[0]->HasFocus());
  PressAndReleaseKey(ui::VKEY_TAB);
  EXPECT_TRUE(birch_chips[1]->HasFocus());
}

// Test that there is no crash when SetIconImage was called after shutting down
// the chips.
TEST_F(BirchBarTest, NoCrashOnSettingIconAfterShutdown) {
  EnterOverview();
  const auto& chips =
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).GetBirchChips();
  ASSERT_EQ(1u, chips.size());

  BirchChipButton* chip = views::AsViewClass<BirchChipButton>(chips[0].get());

  gfx::ScopedAnimationDurationScaleMode non_zero_duration(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  // Create a set icon callback to simulate the case of setting icon after
  // shutting down the chip.
  auto set_icon = base::BindOnce(
      &BirchChipButton::SetIconImage, chip->weak_factory_.GetWeakPtr(),
      PrimaryIconType::kIcon, SecondaryIconType::kNoIcon, ui::ImageModel());

  ExitOverview();

  // The chip is shut down.
  EXPECT_FALSE(!!chip->GetItem());

  // Trigger setting icon.
  std::move(set_icon).Run();
}

// Tests that the lost media chip will get updated once the lost media data
// provider changed.
TEST_F(BirchBarTest, UpdateLostMediaChip) {
  // Clear all items and only add one lost media item.
  birch_client_->Reset();
  SetLostMediaItems(/*num=*/1, /*media_title=*/u"media 1");
  EnterOverview();

  // The bar have the only most media chip.
  const auto& chips =
      OverviewGridTestApi(Shell::GetPrimaryRootWindow()).GetBirchChips();
  ASSERT_EQ(1u, chips.size());

  auto* lost_media_chip = views::AsViewClass<BirchChipButton>(chips[0]);
  ASSERT_EQ(BirchItemType::kLostMedia, lost_media_chip->GetItem()->GetType());

  // The chip has expected title string.
  EXPECT_EQ(u"media 1", lost_media_chip->title_->GetText());

  // Update media item with a new title and notify the data change.
  SetLostMediaItems(/*num=*/1, /*media_title=*/u"media 2");
  auto* lost_media_provider =
      static_cast<TestBirchDataProvider<BirchLostMediaItem>*>(
          birch_client_->GetLostMediaProvider());
  lost_media_provider->RunDataProviderChangedCallback();

  // The chip title string should get updated.
  EXPECT_EQ(u"media 2", lost_media_chip->title_->GetText());

  // Clear the media item and notify data change.
  SetLostMediaItems(/*num=*/0);
  lost_media_provider->RunDataProviderChangedCallback();

  // The lost media chip should also be removed.
  EXPECT_EQ(0u, chips.size());
}

////////////////////////////////////////////////////////////////////////////////
// BirchBarMenuTest:
// The test class of birch bar context menu.
class BirchBarMenuTest : public BirchBarTest {
 public:
  BirchBarMenuTest() = default;
  BirchBarMenuTest(const BirchBarMenuTest&) = delete;
  BirchBarMenuTest& operator=(const BirchBarMenuTest&) = delete;
  ~BirchBarMenuTest() override = default;

  // BirchBarTest:
  void SetUp() override {
    BirchBarTest::SetUp();
    // Clear existing items.
    birch_client_->Reset();
    // Ensure screen is large enough to be able to click on all menu items.
    UpdateDisplay("1600x1200");
  }
};

// Tests that removing a suggestion from context menu.
TEST_F(BirchBarMenuTest, RemoveChip) {
  // Create 5 suggestions with different item types.
  SetWeatherItems(/*num=*/1);
  SetCalendarItems(/*num=*/2);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);

  // Add another screen such that we will have two synchronized bar views.
  UpdateDisplay("1000x800,1000x800");

  // Enter Overview and check the two bar views are created.
  EnterOverview();

  aura::Window::Windows root_windows = Shell::Get()->GetAllRootWindows();
  ASSERT_EQ(root_windows.size(), 2u);
  auto* root_window_1 = root_windows[0].get();
  auto grid_test_api_1 = OverviewGridTestApi(root_window_1);
  auto* root_window_2 = root_windows[1].get();
  auto grid_test_api_2 = OverviewGridTestApi(root_window_2);

  EXPECT_TRUE(grid_test_api_1.birch_bar_view());
  EXPECT_TRUE(grid_test_api_2.birch_bar_view());

  // Cache the chips on two bar views.
  const auto& bar_1_chips = grid_test_api_1.GetBirchChips();
  const auto& bar_2_chips = grid_test_api_2.GetBirchChips();

  // Cached items in birch bar controller.
  const auto& cached_items = GetBirchItemsInController();

  // A functor to check if the current number of items are as expected and the
  // chips showing on the bar match the items
  auto chips_match_items = [&](size_t expected_num) {
    for (const auto& chips : {bar_1_chips, bar_2_chips}) {
      size_t item_num = cached_items.size();
      EXPECT_EQ(item_num, expected_num);
      EXPECT_EQ(
          chips.size(),
          std::min(static_cast<size_t>(BirchBarView::kMaxChipsNum), item_num));
      for (size_t i = 0; i < chips.size(); i++) {
        EXPECT_EQ(chips[i]->GetItem(), cached_items[i].get());
      }
    }
  };

  // Initially, we should have all 5 items in controller.
  chips_match_items(5);

  // Remove the third chip on the first bar view.
  // Right clicking on the second chip of first bar view to show the context
  // menu.
  RightClickOn(bar_1_chips[2]);

  auto* model_adapter = GetBirchBarChipMenuModelAdaper();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  // Hiding the third suggestion by selecting the corresponding menu item.
  const auto* hide_suggestion_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(0);
  EXPECT_EQ(hide_suggestion_item->GetCommand(),
            std::to_underlying(
                BirchChipContextMenuModel::CommandId::kHideSuggestion));

  LeftClickOn(hide_suggestion_item);

  // Check if the item is removed and the chips on both bars get updated.
  chips_match_items(4);

  // Remove the third chips on the second bar.
  RightClickOn(bar_2_chips[2]);

  model_adapter = GetBirchBarChipMenuModelAdaper();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  hide_suggestion_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(0);

  LeftClickOn(hide_suggestion_item);
  // Check if the item is removed and the chips on both bars get updated.
  chips_match_items(3);
}

// Regression test to confirm there is no crash when removing a chip from a two
// rows bar.
TEST_F(BirchBarMenuTest, NoCrashOnRemovingChipFromTwoRowsBar) {
  // Set a narrow display whose short side can only hold two chips.
  UpdateDisplay("640x1080");

  // Add 5 calendar items.
  SetCalendarItems(/*num=*/5);

  EnterOverview();
  OverviewGridTestApi test_api =
      OverviewGridTestApi(Shell::GetPrimaryRootWindow());
  auto* birch_bar_view = test_api.birch_bar_view();

  // There should be 4 chips on two rows.
  EXPECT_EQ(4, birch_bar_view->GetChipsNum());
  EXPECT_EQ(2u, birch_bar_view->children().size());

  // Remove the second chip.
  RightClickOn(test_api.GetBirchChips()[1]);

  auto* model_adapter = GetBirchBarChipMenuModelAdaper();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  // Hiding the third suggestion by selecting the corresponding menu item.
  const auto* hide_suggestion_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(0);
  EXPECT_EQ(hide_suggestion_item->GetCommand(),
            std::to_underlying(
                BirchChipContextMenuModel::CommandId::kHideSuggestion));

  LeftClickOn(hide_suggestion_item);

  // There should still be 4 chips on two rows since the 5th item is filled in.
  EXPECT_EQ(4, birch_bar_view->GetChipsNum());
  EXPECT_EQ(2u, birch_bar_view->children().size());

  // Continue to remove the second chip.
  RightClickOn(test_api.GetBirchChips()[1]);

  model_adapter = GetBirchBarChipMenuModelAdaper();
  LeftClickOn(
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(0));

  // There should be 3 chips on two rows.
  EXPECT_EQ(3, birch_bar_view->GetChipsNum());
  EXPECT_EQ(2u, birch_bar_view->children().size());
}

// Tests showing/hiding suggestions from context menu.
TEST_F(BirchBarMenuTest, ShowHideBar) {
  // Create a suggestion for test.
  SetFileItems(/*num=*/1);

  // Add another screen such that we will have two synchronized bar views.
  UpdateDisplay("1000x800,1000x800");

  // Enter Overview and check the two bar views are created.
  EnterOverview();

  aura::Window::Windows root_windows = Shell::Get()->GetAllRootWindows();
  ASSERT_EQ(root_windows.size(), 2u);
  auto* root_window_1 = root_windows[0].get();
  auto grid_test_api_1 = std::make_unique<OverviewGridTestApi>(root_window_1);
  auto* root_window_2 = root_windows[1].get();
  auto grid_test_api_2 = std::make_unique<OverviewGridTestApi>(root_window_2);

  // The birch bars should be shown on both displays.
  EXPECT_TRUE(grid_test_api_1->birch_bar_view());
  EXPECT_TRUE(grid_test_api_2->birch_bar_view());

  auto* root_window_controller_1 =
      RootWindowController::ForWindow(root_window_1);
  // Right clicking on the wallpaper of the first display to show the context
  // menu.
  RightClickOn(root_window_controller_1->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());

  auto* model_adapter =
      root_window_controller_1->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  // Hiding the suggestions by clicking to the switch button.
  auto* hide_suggestions_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(0);
  auto switch_container = hide_suggestions_item->children()[0];
  Switch* switch_button = AsViewClass<Switch>(switch_container->children()[2]);
  EXPECT_TRUE(!!switch_button);
  EXPECT_TRUE(switch_button->GetIsOn());

  // Toggle the switch button to hide the suggestions.
  LeftClickOn(switch_button);

  // The birch bars should be hidden on both displays.
  EXPECT_FALSE(grid_test_api_1->birch_bar_view());
  EXPECT_FALSE(grid_test_api_2->birch_bar_view());

  // Exit and re-enter Overview. The birch bars should be hidden.
  grid_test_api_1.reset();
  grid_test_api_2.reset();
  ExitOverview();
  EnterOverview();

  grid_test_api_1 = std::make_unique<OverviewGridTestApi>(root_window_1);
  grid_test_api_2 = std::make_unique<OverviewGridTestApi>(root_window_2);

  // The birch bars should be shown on both displays.
  EXPECT_FALSE(grid_test_api_1->birch_bar_view());
  EXPECT_FALSE(grid_test_api_2->birch_bar_view());

  auto* root_window_controller_2 =
      RootWindowController::ForWindow(root_window_1);
  // Right clicking on the wallpaper of the second display to show the context
  // menu.
  RightClickOn(root_window_controller_2->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());

  model_adapter = root_window_controller_2->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  // Showing the suggestions by clicking to the switch button.
  hide_suggestions_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(0);
  switch_container = hide_suggestions_item->children()[0];
  switch_button = AsViewClass<Switch>(switch_container->children()[2]);
  EXPECT_FALSE(switch_button->GetIsOn());

  // Toggle the switch button to show the suggestions.
  LeftClickOn(switch_button);

  // The birch bars should be hidden on both displays.
  EXPECT_TRUE(grid_test_api_1->birch_bar_view());
  EXPECT_TRUE(grid_test_api_2->birch_bar_view());
}

// Tests customizing suggestions from context menu.
TEST_F(BirchBarMenuTest, CustomizeSuggestions) {
  // Create 4 suggestions, as the bar shows a maximum of 4 chips.
  SetWeatherItems(/*num=*/1);
  SetCalendarItems(/*num=*/1);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);

  // Set show suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  EXPECT_TRUE(grid_test_api.birch_bar_view());

  // Cache the chips.
  const auto& bar_chips = grid_test_api.GetBirchChips();

  // At the beginning, all types should be shown on the bar.
  EXPECT_TRUE(
      HasSuggestionTypes({BirchItemType::kWeather, BirchItemType::kCalendar,
                          BirchItemType::kFile, BirchItemType::kTab},
                         bar_chips));

  auto* root_window_controller = RootWindowController::ForWindow(root_window);
  // Right clicking on the wallpaper of the first display to show the context
  // menu.
  RightClickOn(root_window_controller->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());

  auto* model_adapter =
      root_window_controller->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  base::flat_map<BirchItemType, views::MenuItemView*> type_to_item;
  auto* sub_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* weather_item = sub_menu->GetMenuItemAt(2);
  EXPECT_EQ(weather_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kWeatherSuggestions));
  type_to_item[BirchItemType::kWeather] = weather_item;

  auto* calendar_item = sub_menu->GetMenuItemAt(3);
  EXPECT_EQ(calendar_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kCalendarSuggestions));
  type_to_item[BirchItemType::kCalendar] = calendar_item;

  auto* file_item = sub_menu->GetMenuItemAt(4);
  EXPECT_EQ(file_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kDriveSuggestions));
  type_to_item[BirchItemType::kFile] = file_item;

  auto* tab_item = sub_menu->GetMenuItemAt(5);
  EXPECT_EQ(tab_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kChromeTabSuggestions));
  type_to_item[BirchItemType::kTab] = tab_item;

  // Deselect all types of suggestions one by one.
  for (auto type : {BirchItemType::kWeather, BirchItemType::kCalendar,
                    BirchItemType::kFile, BirchItemType::kTab}) {
    LeftClickOn(type_to_item[type]);
    EXPECT_FALSE(HasSuggestionTypes({type}, bar_chips));
  }

  // There is no suggestions showing on the bar.
  EXPECT_TRUE(bar_chips.empty());

  // Re-select all types of suggestions one by one.
  std::vector<BirchItemType> new_types;
  for (auto type : {BirchItemType::kWeather, BirchItemType::kCalendar,
                    BirchItemType::kFile, BirchItemType::kTab}) {
    LeftClickOn(type_to_item[type]);
    EXPECT_TRUE(HasSuggestionTypes(new_types, bar_chips));
  }
}

// The bar shows a maximum of 4 suggestion chips. The above test verifies
// customizing the first 4 suggestion types; this test verifies the rest.
TEST_F(BirchBarMenuTest, CustomizeSuggestionsExtended) {
  SetLastActiveItems(/*num=*/1);
  SetMostVisitedItems(/*num=*/1);
  SetSelfShareItems(/*num=*/1);
  SetLostMediaItems(/*num=*/1);

  // Set show suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);
  const auto& bar_chips = grid_test_api.GetBirchChips();

  // At the beginning, all types should be shown on the bar.
  EXPECT_TRUE(HasSuggestionTypes(
      {BirchItemType::kLastActive, BirchItemType::kMostVisited,
       BirchItemType::kSelfShare, BirchItemType::kLostMedia},
      bar_chips));

  auto* root_window_controller = RootWindowController::ForWindow(root_window);
  // Right clicking on the wallpaper of the first display to show the context
  // menu.
  RightClickOn(root_window_controller->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());
  auto* model_adapter =
      root_window_controller->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  auto* sub_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* tab_item = sub_menu->GetMenuItemAt(5);
  EXPECT_EQ(tab_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kChromeTabSuggestions));

  // Deselect tab suggestions.
  LeftClickOn(tab_item);

  // Only media is on the bar.
  EXPECT_TRUE(HasSuggestionTypes({BirchItemType::kLostMedia}, bar_chips));
  EXPECT_FALSE(HasSuggestionTypes(
      {BirchItemType::kLastActive, BirchItemType::kMostVisited,
       BirchItemType::kSelfShare},
      bar_chips));

  // Find the media suggestions menu item.
  auto* media_item = sub_menu->GetMenuItemAt(6);
  EXPECT_EQ(media_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kMediaSuggestions));

  // Deselect media suggestions.
  LeftClickOn(media_item);

  // There are no suggestions showing on the bar.
  EXPECT_TRUE(bar_chips.empty());

  // Re-select media suggestions.
  LeftClickOn(media_item);
  EXPECT_TRUE(HasSuggestionTypes({BirchItemType::kLostMedia}, bar_chips));

  // Re-select tab suggestions.
  LeftClickOn(tab_item);
  EXPECT_TRUE(HasSuggestionTypes(
      {BirchItemType::kLastActive, BirchItemType::kMostVisited,
       BirchItemType::kSelfShare, BirchItemType::kLostMedia},
      bar_chips));
}

// The bar shows a maximum of 4 suggestion chips. The above tests verifies
// customizing the first 8 suggestion types; this test verifies the rest.
TEST_F(BirchBarMenuTest, CustomizeSuggestionsExtended2) {
  SetCoralItems(/*num=*/1);

  // Set show suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);
  const auto& bar_chips = grid_test_api.GetBirchChips();

  // At the beginning, all types should be shown on the bar.
  EXPECT_TRUE(HasSuggestionTypes({BirchItemType::kCoral}, bar_chips));

  auto* root_window_controller = RootWindowController::ForWindow(root_window);
  // Right clicking on the wallpaper of the first display to show the context
  // menu.
  RightClickOn(root_window_controller->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());
  auto* model_adapter =
      root_window_controller->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  auto* sub_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* coral_item = sub_menu->GetMenuItemAt(1);
  EXPECT_EQ(coral_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kCoralSuggestions));

  // Deselect coral suggestion.
  LeftClickOn(coral_item);
  EXPECT_FALSE(HasSuggestionTypes({BirchItemType::kCoral}, bar_chips));

  // There is no suggestions showing on the bar.
  EXPECT_TRUE(bar_chips.empty());

  // Re-select coral suggestion.
  LeftClickOn(coral_item);
  EXPECT_TRUE(HasSuggestionTypes({BirchItemType::kCoral}, bar_chips));
}

// Tests resetting suggestions from context menu.
TEST_F(BirchBarMenuTest, ResetSuggestions) {
  // Create 4 suggestions, one for each customizable suggestion type.
  SetCalendarItems(/*num=*/1);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);
  SetSelfShareItems(/*num*/ 1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  EXPECT_TRUE(grid_test_api.birch_bar_view());

  // Cache the chips.
  const auto& bar_chips = grid_test_api.GetBirchChips();

  // The functor to check if given suggestion types are shown in the bar chips.
  auto has_suggestion_types =
      [](const std::vector<BirchItemType>& types,
         const std::vector<raw_ptr<BirchChipButtonBase>>& chips) -> bool {
    return std::ranges::all_of(types, [&](BirchItemType type) {
      return std::ranges::any_of(chips, [&](raw_ptr<BirchChipButtonBase> chip) {
        return chip->GetItem()->GetType() == type;
      });
    });
  };

  // Disable the calendar and file suggestions such that only tab and
  // self share suggestions are shown.
  auto* pref_service = GetPrefService();
  pref_service->SetBoolean(prefs::kBirchUseCalendar, false);
  pref_service->SetBoolean(prefs::kBirchUseFileSuggest, false);

  EXPECT_EQ(2u, bar_chips.size());
  EXPECT_TRUE(has_suggestion_types(
      {BirchItemType::kTab, BirchItemType::kSelfShare}, bar_chips));

  auto* root_window_controller = RootWindowController::ForWindow(root_window);
  // Right clicking on the wallpaper of the first display to show the context
  // menu.
  RightClickOn(root_window_controller->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());

  auto* model_adapter =
      root_window_controller->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  auto* sub_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* reset_item = sub_menu->GetMenuItemAt(7);
  EXPECT_EQ(reset_item->GetCommand(),
            std::to_underlying(BirchBarContextMenuModel::CommandId::kReset));

  // Clicking on the reset button to enable all suggestions pref and all four
  // types of suggestion chips should be shown on the bar.
  LeftClickOn(reset_item);
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kBirchUseCalendar));
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kBirchUseFileSuggest));
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kBirchUseChromeTabs));

  EXPECT_EQ(4u, bar_chips.size());
  EXPECT_TRUE(
      has_suggestion_types({BirchItemType::kCalendar, BirchItemType::kFile,
                            BirchItemType::kTab, BirchItemType::kSelfShare},
                           bar_chips));
}

// The bar shows a maximum of 4 suggestion chips. The above test verifies
// resetting the first 4 suggestion types; this test verifies the rest.
TEST_F(BirchBarMenuTest, ResetSuggestionsExtended) {
  SetLastActiveItems(/*num=*/1);
  SetMostVisitedItems(/*num=*/1);
  SetLostMediaItems(/*num=*/1);
  SetCoralItems(/*num=*/1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);
  const auto& bar_chips = grid_test_api.GetBirchChips();

  // Disable the Chrome Tabs and media suggestions such that nothing is shown.
  auto* pref_service = GetPrefService();
  pref_service->SetBoolean(prefs::kBirchUseChromeTabs, false);
  pref_service->SetBoolean(prefs::kBirchUseLostMedia, false);
  pref_service->SetBoolean(prefs::kBirchUseCoral, false);

  EXPECT_EQ(0u, bar_chips.size());

  auto* root_window_controller = RootWindowController::ForWindow(root_window);
  // Right clicking on the wallpaper of the first display to show the context
  // menu.
  RightClickOn(root_window_controller->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());

  auto* model_adapter =
      root_window_controller->menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  auto* sub_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* reset_item = sub_menu->GetMenuItemAt(7);
  EXPECT_EQ(reset_item->GetCommand(),
            std::to_underlying(BirchBarContextMenuModel::CommandId::kReset));

  // Clicking on the reset button to enable all suggestions pref and all types
  // of suggestion chips should be shown on the bar.
  LeftClickOn(reset_item);
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kBirchUseChromeTabs));
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kBirchUseLostMedia));
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kBirchUseCoral));

  EXPECT_EQ(4u, bar_chips.size());
  EXPECT_TRUE(HasSuggestionTypes(
      {BirchItemType::kLastActive, BirchItemType::kMostVisited,
       BirchItemType::kLostMedia, BirchItemType::kCoral},
      bar_chips));
}

TEST_F(BirchBarMenuTest, ToggleFahrenheitCelsiusPref) {
  // The pref defaults to Fahrenheit.
  EXPECT_FALSE(GetPrefService()->GetBoolean(prefs::kBirchUseCelsius));

  // Show the birch bar with a weather item.
  SetWeatherItems(/*num=*/1);
  EnterOverview();

  // Get the overview grid test api.
  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);
  EXPECT_TRUE(grid_test_api.birch_bar_view());

  // Get the weather chip.
  raw_ptr<BirchChipButtonBase> chip = grid_test_api.GetBirchChips()[0];
  ASSERT_TRUE(chip);

  // Right-click on the chip to show the context menu.
  RightClickOn(chip);
  chip = nullptr;  // Avoid dangling pointer later.
  auto* model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  // Click on the menu item to toggle temperature units.
  auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* toggle_temperature_units = chip_menu->GetMenuItemAt(2);
  EXPECT_EQ(toggle_temperature_units->GetCommand(),
            std::to_underlying(
                BirchChipContextMenuModel::CommandId::kToggleTemperatureUnits));
  LeftClickOn(toggle_temperature_units);

  // The pref is now set to use celsius.
  EXPECT_TRUE(GetPrefService()->GetBoolean(prefs::kBirchUseCelsius));
}

// Tests that there is no crash if hiding the suggestions by toggle the switch
// button in chip's submenu.
TEST_F(BirchBarMenuTest, NoCrashHideSuggestionsByChipSubmenu) {
  // Set show suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Create a chip.
  SetCalendarItems(/*num=*/1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  EXPECT_TRUE(grid_test_api.birch_bar_view());

  // Right clicking on a chip to show the chip menu.
  RightClickOn(grid_test_api.GetBirchChips()[0]);
  auto* model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* customize_suggestions_item = chip_menu->GetMenuItemAt(2);
  LeftClickOn(customize_suggestions_item);

  auto* sub_menu = customize_suggestions_item->GetSubmenu();
  auto* sub_show_suggestions_item = sub_menu->GetMenuItemAt(0);
  EXPECT_EQ(sub_show_suggestions_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kShowSuggestions));
  auto switch_container = sub_show_suggestions_item->children()[0];
  auto* switch_button = AsViewClass<Switch>(switch_container->children()[2]);
  LeftClickOn(switch_button);
  EXPECT_FALSE(grid_test_api.birch_bar_view());
}

// Tests that there is no crash if customizing the suggestions by selecting the
// checkboxes in chip's submenu.
TEST_F(BirchBarMenuTest, NoCrashCustomizeSuggestionsByChipSubmenu) {
  // Set show suggestions and enable weather suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Create 3 suggestions, one for each customizable suggestion type.
  SetCalendarItems(/*num=*/1);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  EXPECT_TRUE(grid_test_api.birch_bar_view());

  // Right clicking on a chip to show the chip menu.
  RightClickOn(grid_test_api.GetBirchChips()[0]);
  auto* model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* customize_suggestions_item = chip_menu->GetMenuItemAt(2);
  LeftClickOn(customize_suggestions_item);

  auto* sub_menu = customize_suggestions_item->GetSubmenu();
  auto* calendar_item = sub_menu->GetMenuItemAt(3);
  EXPECT_EQ(calendar_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kCalendarSuggestions));
  auto* calendar_checkbox =
      views::AsViewClass<Checkbox>(calendar_item->children()[0]);

  // Deselect the calendar.
  LeftClickOn(calendar_checkbox);
  EXPECT_FALSE(GetPrefService()->GetBoolean(prefs::kBirchUseCalendar));

  // The menu will be closed after selection.
  EXPECT_FALSE(
      BirchBarController::Get()->chip_menu_model_adapter_for_testing());

  RightClickOn(grid_test_api.GetBirchChips()[0]);
  model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  EXPECT_TRUE(model_adapter->IsShowingMenu());

  customize_suggestions_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(2);
  LeftClickOn(customize_suggestions_item);

  calendar_item = customize_suggestions_item->GetSubmenu()->GetMenuItemAt(3);
  calendar_checkbox =
      views::AsViewClass<Checkbox>(calendar_item->children()[0]);

  // Select the calendar.
  LeftClickOn(calendar_checkbox);
  EXPECT_TRUE(GetPrefService()->GetBoolean(prefs::kBirchUseCalendar));
}

// Tests hiding certain types of suggestions from context menu.
TEST_F(BirchBarMenuTest, HideSuggestionTypes) {
  // Create suggestions, at least one for each customizable suggestion type.
  SetWeatherItems(/*num=*/1);
  SetCalendarItems(/*num=*/2);
  SetFileItems(/*num=*/2);
  SetTabItems(/*num=*/2);
  SetLostMediaItems(/*num=*/2);

  // Set show suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  ASSERT_TRUE(grid_test_api.birch_bar_view());

  // Cache the chips.
  const auto& bar_chips = grid_test_api.GetBirchChips();

  while (bar_chips.size()) {
    BirchChipButtonBase* chip = bar_chips[0];

    SCOPED_TRACE(testing::Message()
                 << "Hide type of suggestion: " << chip->GetItem()->ToString());

    // Manually set birch bar bounds to trigger layout.
    views::test::RunScheduledLayout(grid_test_api.birch_bar_view());

    // Right clicking on a chip to show the chip menu.
    RightClickOn(chip);
    auto* model_adapter =
        BirchBarController::Get()->chip_menu_model_adapter_for_testing();
    EXPECT_TRUE(model_adapter->IsShowingMenu());

    auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();

    const BirchItemType item_type = chip->GetItem()->GetType();
    int hide_suggestions_type_idx = 1;
    if (item_type == BirchItemType::kWeather ||
        item_type == BirchItemType::kLostMedia) {
      hide_suggestions_type_idx = 0;
    }

    auto* hide_suggestions_item =
        chip_menu->GetMenuItemAt(hide_suggestions_type_idx);

    int hide_suggestions_item_id = -1;
    std::string pref_name;
    switch (item_type) {
      case BirchItemType::kWeather:
        hide_suggestions_item_id = std::to_underlying(
            BirchChipContextMenuModel::CommandId::kHideWeatherSuggestions);
        pref_name = prefs::kBirchUseWeather;
        break;
      case BirchItemType::kCalendar:
        hide_suggestions_item_id = std::to_underlying(
            BirchChipContextMenuModel::CommandId::kHideCalendarSuggestions);
        pref_name = prefs::kBirchUseCalendar;
        break;
      case BirchItemType::kFile:
        hide_suggestions_item_id = std::to_underlying(
            BirchChipContextMenuModel::CommandId::kHideDriveSuggestions);
        pref_name = prefs::kBirchUseFileSuggest;
        break;
      case BirchItemType::kTab:
        hide_suggestions_item_id = std::to_underlying(
            BirchChipContextMenuModel::CommandId::kHideChromeTabSuggestions);
        pref_name = prefs::kBirchUseChromeTabs;
        break;
      case BirchItemType::kLostMedia:
        hide_suggestions_item_id = std::to_underlying(
            BirchChipContextMenuModel::CommandId::kHideMediaSuggestions);
        pref_name = prefs::kBirchUseLostMedia;
        break;
      default:
        break;
    }

    EXPECT_EQ(hide_suggestions_item_id, hide_suggestions_item->GetCommand());
    EXPECT_TRUE(GetPrefService()->GetBoolean(pref_name));

    LeftClickOn(hide_suggestions_item);

    // Corresponding type of suggestions should be hidden from the bar.
    EXPECT_FALSE(HasSuggestionTypes({item_type}, bar_chips));
    // Corresponding type of user prefs should be disabled.
    EXPECT_FALSE(GetPrefService()->GetBoolean(pref_name));
  }
}

// Tests that the checkboxes in the context menu have the correct accessible
// name. Regression test for http://b/354925434.
TEST_F(BirchBarMenuTest, CheckboxAccessibleName) {
  EnterOverview();

  auto* root_window_controller = Shell::GetPrimaryRootWindowController();
  // Right click on the wallpaper of the first display to show the context menu.
  RightClickOn(root_window_controller->wallpaper_widget_controller()
                   ->GetWidget()
                   ->GetContentsView());

  auto* model_adapter =
      root_window_controller->menu_model_adapter_for_testing();
  ASSERT_TRUE(model_adapter->IsShowingMenu());

  // Ensure that the second item is a checkbox.
  views::MenuItemView* item_view =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(2);
  ASSERT_TRUE(views::IsViewClass<Checkbox>(item_view->children()[0]));

  // `views::MenuItemView` calculates its accessible name by calling
  // `GetAccessibleNodeData()`. Test that it returns the correct string.
  ui::AXNodeData node_data;
  item_view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(u"Weather",
            node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
}

// Tests that hide the birch bar from chip context menu with tapping works.
TEST_F(BirchBarMenuTest, HideSuggestionsByTappingChipMenu) {
  // Set show suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Create a chip.
  SetCalendarItems(/*num=*/1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  ASSERT_TRUE(grid_test_api.birch_bar_view());

  // Right clicking on a chip to show the chip menu.
  RightClickOn(grid_test_api.GetBirchChips()[0]);
  auto* model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  ASSERT_TRUE(model_adapter->IsShowingMenu());

  auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* customize_suggestions_item = chip_menu->GetMenuItemAt(2);
  GestureTapOn(customize_suggestions_item);

  auto* sub_menu = customize_suggestions_item->GetSubmenu();
  auto* sub_show_suggestions_item = sub_menu->GetMenuItemAt(0);
  EXPECT_EQ(sub_show_suggestions_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kShowSuggestions));
  auto switch_container = sub_show_suggestions_item->children()[0];
  auto* switch_button = AsViewClass<Switch>(switch_container->children()[2]);
  GestureTapOn(switch_button);
  EXPECT_FALSE(grid_test_api.birch_bar_view());
}

// Tests that customize the birch bar from chip context menu with tapping works.
TEST_F(BirchBarMenuTest, CustomizeSuggestionsByTappingChipMenu) {
  // Set show suggestions and enable weather suggestions initially.
  GetPrefService()->SetBoolean(prefs::kBirchShowSuggestions, true);

  // Create 3 suggestions, one for each customizable suggestion type.
  SetCalendarItems(/*num=*/1);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  ASSERT_TRUE(grid_test_api.birch_bar_view());

  // Right clicking on a chip to show the chip menu.
  RightClickOn(grid_test_api.GetBirchChips()[0]);
  auto* model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  ASSERT_TRUE(model_adapter->IsShowingMenu());

  auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* customize_suggestions_item = chip_menu->GetMenuItemAt(2);
  GestureTapOn(customize_suggestions_item);

  auto* sub_menu = customize_suggestions_item->GetSubmenu();
  auto* calendar_item = sub_menu->GetMenuItemAt(3);
  EXPECT_EQ(calendar_item->GetCommand(),
            std::to_underlying(
                BirchBarContextMenuModel::CommandId::kCalendarSuggestions));
  auto* calendar_checkbox =
      views::AsViewClass<Checkbox>(calendar_item->children()[0]);

  // Deselect the calendar.
  GestureTapOn(calendar_checkbox);
  EXPECT_FALSE(GetPrefService()->GetBoolean(prefs::kBirchUseCalendar));

  // The menu will be closed after selection.
  EXPECT_FALSE(
      BirchBarController::Get()->chip_menu_model_adapter_for_testing());

  RightClickOn(grid_test_api.GetBirchChips()[0]);
  model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  ASSERT_TRUE(model_adapter->IsShowingMenu());

  customize_suggestions_item =
      model_adapter->root_for_testing()->GetSubmenu()->GetMenuItemAt(2);
  GestureTapOn(customize_suggestions_item);

  calendar_item = customize_suggestions_item->GetSubmenu()->GetMenuItemAt(3);
  calendar_checkbox =
      views::AsViewClass<Checkbox>(calendar_item->children()[0]);

  // Select the calendar.
  GestureTapOn(calendar_checkbox);
  EXPECT_TRUE(GetPrefService()->GetBoolean(prefs::kBirchUseCalendar));
}

// Tests that the coral chip can be activated from context menu.
TEST_F(BirchBarMenuTest, ActivateCoralChipWithContextMenu) {
  SetCoralItems(/*num=*/1);

  // Enter Overview and check a bar view is created.
  EnterOverview();

  auto* root_window = Shell::GetPrimaryRootWindow();
  auto grid_test_api = OverviewGridTestApi(root_window);

  // The birch bars should be shown.
  ASSERT_TRUE(grid_test_api.birch_bar_view());

  // There should be one coral chip.
  ASSERT_EQ(grid_test_api.GetBirchChips().size(), 1u);

  const auto& coral_chip = grid_test_api.GetBirchChips()[0];
  ASSERT_EQ(coral_chip->GetItem()->GetType(), BirchItemType::kCoral);

  // Right clicking on a chip to show the chip menu.
  RightClickOn(coral_chip);
  auto* model_adapter =
      BirchBarController::Get()->chip_menu_model_adapter_for_testing();
  ASSERT_TRUE(model_adapter->IsShowingMenu());

  auto* chip_menu = model_adapter->root_for_testing()->GetSubmenu();
  auto* open_chip_item = chip_menu->GetMenuItemAt(0);
  ASSERT_EQ(
      open_chip_item->GetCommand(),
      std::to_underlying(BirchChipContextMenuModel::CommandId::kCoralNewDesk));

  // There should be only one desk before activating the coral chip.
  EXPECT_EQ(DesksController::Get()->GetNumberOfDesks(), 1);

  // Clicking on the open chip item to create a new desk.
  LeftClickOn(open_chip_item);

  // There should be a new desk created.
  EXPECT_EQ(DesksController::Get()->GetNumberOfDesks(), 2);
}

// The tests run with animations. Since the mock clock will be blocked by the
// animation waiter, we don't use it in the tests.
using BirchBarAnimationTest = BirchBarTestBase;

// Tests that there is no crash when removing a chip.
TEST_F(BirchBarAnimationTest, NoCrashOnRemovingChip) {
  // Create 4 suggestions with different item types.
  SetWeatherItems(/*num=*/1);
  SetCalendarItems(/*num=*/1);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);

  // Enter Overview and check the two bar views are created.
  EnterOverview();

  aura::Window* root_window = Shell::Get()->GetPrimaryRootWindow();
  OverviewGridTestApi grid_test_api(root_window);

  ASSERT_TRUE(grid_test_api.birch_bar_view());

  // Cache the chips on the bar.
  const auto& chips = grid_test_api.GetBirchChips();

  // There should be 4 chips on the bar.
  EXPECT_EQ(4u, chips.size());

  // Cache the third chip before removing.
  auto* chip_3 = chips[2].get();

  gfx::ScopedAnimationDurationScaleMode non_zero_duration(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);
  RemoveItem(2);
  WaitLayerAnimationEnd(chip_3->layer());

  // There should be 3 chips on the bar after animation without crash.
  EXPECT_EQ(3u, chips.size());
}

// Tests that consecutively removing chips works correctly.
TEST_F(BirchBarAnimationTest, RemoveMultipleChips) {
  // Create 6 suggestions with different item types.
  SetWeatherItems(/*num=*/1);
  SetCalendarItems(/*num=*/3);
  SetFileItems(/*num=*/1);
  SetTabItems(/*num=*/1);

  // Enter Overview and check the bar view is created.
  EnterOverview();

  aura::Window* root_window = Shell::Get()->GetPrimaryRootWindow();
  OverviewGridTestApi grid_test_api(root_window);

  ASSERT_TRUE(grid_test_api.birch_bar_view());

  // There should be 6 items in the controller.
  const auto& items = GetBirchItemsInController();
  EXPECT_EQ(6u, items.size());

  // There should be 4 chips on the bar corresponding to the first 4 items.
  EXPECT_EQ(4u, grid_test_api.GetBirchChips().size());

  // The 5th and 6th items should not be on the bar.
  const auto* item_5 = items[4].get();
  EXPECT_TRUE(std::ranges::none_of(
      grid_test_api.GetBirchChips(),
      [&item_5](const auto& chip) { return chip->GetItem() == item_5; }));
  const auto* item_6 = items[5].get();
  EXPECT_TRUE(std::ranges::none_of(
      grid_test_api.GetBirchChips(),
      [&item_6](const auto& chip) { return chip->GetItem() == item_6; }));

  gfx::ScopedAnimationDurationScaleMode non_zero_duration(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  // Cache the third chip view before removing.
  auto* chip_4 = grid_test_api.GetBirchChips()[3].get();

  // Remove the chip corresponding to original second item.
  RemoveItem(1);
  // Remove the chip corresponding to original fourth item.
  RemoveItem(2);

  // Wait until the third chip fades out.
  WaitLayerAnimationEnd(chip_4->layer());

  // There should still be 4 chips on the bar.
  EXPECT_EQ(4u, grid_test_api.GetBirchChips().size());

  // The last two chips on the bar correspond to the original 5th and 6th items.
  EXPECT_EQ(grid_test_api.GetBirchChips()[2]->GetItem(), item_5);
  EXPECT_EQ(grid_test_api.GetBirchChips()[3]->GetItem(), item_6);
}

// Tests that there is no dangling ptr issue if removing the first chip with
// privacy nudge attached.
TEST_F(BirchBarAnimationTest, NoCrashOnRemovingFirstChipWithPrivacyNudge) {
  SetCalendarItems(/*num=*/2);

  // Enter Overview, the privacy nudge should show up.
  EnterOverview();
  EXPECT_TRUE(
      Shell::Get()->anchored_nudge_manager()->IsNudgeShown("BirchPrivacyId"));

  gfx::ScopedAnimationDurationScaleMode non_zero_duration(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  // Cache the first chip before removing.
  auto* first_chip = OverviewGridTestApi(Shell::GetPrimaryRootWindow())
                         .GetBirchChips()[0]
                         .get();

  // Remove the first chip. There should be no crash.
  RemoveItem(0);
  WaitLayerAnimationEnd(first_chip->layer());
}

// The parameter structure for birch bar responsive layout tests.
struct LayoutTestParams {
  gfx::Size display_size;
  ShelfAlignment shelf_alignment;
  //  Expected birch bar bounds with 1 to 4 chips in landscape mode.
  std::array<gfx::Rect, 4> expected_landscape_bounds;
  // Expected birch bar bounds with 1 to 4 chips in portrait mode.
  std::array<gfx::Rect, 4> expected_portrait_bounds;
};

////////////////////////////////////////////////////////////////////////////////
// BirchBarLayoutTest:
// The test class of birch bar layout.
class BirchBarLayoutTest
    : public BirchBarTest,
      public testing::WithParamInterface<LayoutTestParams> {
 public:
  BirchBarLayoutTest() = default;
  BirchBarLayoutTest(const BirchBarLayoutTest&) = delete;
  BirchBarLayoutTest& operator=(const BirchBarLayoutTest&) = delete;
  ~BirchBarLayoutTest() override = default;

  // BirchBarTest:
  void SetUp() override {
    BirchBarTest::SetUp();

    // Clear existing items.
    birch_client_->Reset();

    // Set display size and shelf alignment according to the parameter.
    const LayoutTestParams params = GetParam();
    UpdateDisplay(params.display_size.ToString());

    // Here, we simulate changing the shelf alignment from context menu which
    // will update the user's pref. Otherwise, it will exit the Overview and
    // reset shelf alignment when we rotate the display.
    const int64_t display_id = display::Screen::Get()->GetPrimaryDisplay().id();
    scoped_internal_display_id_ =
        std::make_unique<display::test::ScopedSetInternalDisplayId>(
            Shell::Get()->display_manager(), display_id);
    SetShelfAlignmentPref(GetPrefService(), display_id, params.shelf_alignment);
  }

 private:
  std::unique_ptr<display::test::ScopedSetInternalDisplayId>
      scoped_internal_display_id_;
};

constexpr LayoutTestParams kLayoutTestParams[] = {
    // The narrow display whose shorter side can only hold up to 2 chips.
    {/*display_size=*/gfx::Size(1080, 640),
     ShelfAlignment::kBottom,
     /*expected_landscape_bounds=*/
     {gfx::Rect(416, 512, 248, 64), gfx::Rect(288, 512, 504, 64),
      gfx::Rect(160, 512, 760, 64), gfx::Rect(32, 512, 1016, 64)},
     /*expected_portrait_bounds=*/
     {gfx::Rect(196, 952, 248, 64), gfx::Rect(68, 952, 504, 64),
      gfx::Rect(68, 880, 504, 136), gfx::Rect(68, 880, 504, 136)}},

    // The narrow display with shelf left aligned.
    {/*display_size=*/gfx::Size(1080, 640),
     ShelfAlignment::kLeft,
     /*expected_landscape_bounds=*/
     {gfx::Rect(436, 560, 240, 64), gfx::Rect(312, 560, 488, 64),
      gfx::Rect(188, 560, 736, 64), gfx::Rect(64, 560, 984, 64)},
     /*expected_portrait_bounds=*/
     {gfx::Rect(216, 1000, 240, 64), gfx::Rect(92, 1000, 488, 64),
      gfx::Rect(92, 928, 488, 136), gfx::Rect(92, 928, 488, 136)}},

    // The nearly squared display whose shorter side can hold up to 3 chips.
    {/*display_size=*/gfx::Size(1200, 1000),
     ShelfAlignment::kBottom,
     /*expected_landscape_bounds=*/
     {gfx::Rect(461, 872, 278, 64), gfx::Rect(318, 872, 564, 64),
      gfx::Rect(175, 872, 850, 64), gfx::Rect(32, 872, 1136, 64)},
     /*expected_portrait_bounds=*/
     {gfx::Rect(361, 1072, 278, 64), gfx::Rect(218, 1072, 564, 64),
      gfx::Rect(75, 1072, 850, 64), gfx::Rect(218, 1000, 564, 136)}},

    // The nearly squared display with shelf right aligned.
    {/*display_size=*/gfx::Size(1200, 1000),
     ShelfAlignment::kRight,
     /*expected_landscape_bounds=*/
     {gfx::Rect(449, 920, 270, 64), gfx::Rect(310, 920, 548, 64),
      gfx::Rect(171, 920, 826, 64), gfx::Rect(32, 920, 1104, 64)},
     /*expected_portrait_bounds=*/
     {gfx::Rect(349, 1120, 270, 64), gfx::Rect(210, 1120, 548, 64),
      gfx::Rect(71, 1120, 826, 64), gfx::Rect(210, 1048, 548, 136)}},

    // The wide display with width > 1450, which always use the optimal chip
    // size (278, 64).
    {/*display_size=*/gfx::Size(1600, 800),
     ShelfAlignment::kBottom,
     /*expected_landscape_bounds=*/
     {gfx::Rect(661, 672, 278, 64), gfx::Rect(518, 672, 564, 64),
      gfx::Rect(375, 672, 850, 64), gfx::Rect(232, 672, 1136, 64)},
     /*expected_portrait_bounds=*/
     {gfx::Rect(261, 1472, 278, 64), gfx::Rect(118, 1472, 564, 64),
      gfx::Rect(118, 1400, 564, 136), gfx::Rect(118, 1400, 564, 136)}},
};

INSTANTIATE_TEST_SUITE_P(
    All,
    BirchBarLayoutTest,
    testing::ValuesIn(kLayoutTestParams),
    [](const testing::TestParamInfo<BirchBarLayoutTest::ParamType>& info) {
      std::string test_name = info.param.display_size.ToString();

      switch (info.param.shelf_alignment) {
        case ShelfAlignment::kLeft:
          test_name += "_ShelfLeft";
          break;
        case ShelfAlignment::kRight:
          test_name = "_ShelfRight";
          break;
        case ShelfAlignment::kBottom:
        case ShelfAlignment::kBottomLocked:
          test_name += "_ShelfBottom";
      }
      return test_name;
    });

// Tests the responsive layout of a birch bar when converting from landscape
// mode to portrait mode with different number of chips.
TEST_P(BirchBarLayoutTest, ResponsiveLayout) {
  EnterOverview();

  aura::Window* root = Shell::GetPrimaryRootWindow();
  BirchBarView* birch_bar_view = OverviewGridTestApi(root).birch_bar_view();
  ASSERT_TRUE(birch_bar_view);

  const LayoutTestParams& params = GetParam();
  const views::Widget* birch_bar_widget =
      OverviewGridTestApi(root).birch_bar_widget();

  // Add test chips to the bar in landscape mode.
  std::vector<std::unique_ptr<BirchItem>> items_;
  for (int i = 0; i < 4; i++) {
    std::optional<std::u16string> addon_label;
    if (i % 2) {
      addon_label = u"add-on";
    }
    auto item =
        std::make_unique<TestBirchItem>(u"title", u"subtitle", addon_label);
    birch_bar_view->AddChip(item.get());
    items_.emplace_back(std::move(item));
    EXPECT_EQ(birch_bar_widget->GetWindowBoundsInScreen(),
              params.expected_landscape_bounds[i]);
  }

  // Convert to portrait mode.
  ScreenOrientationControllerTestApi screen_rotation_test_api(
      Shell::Get()->screen_orientation_controller());
  screen_rotation_test_api.SetDisplayRotation(
      display::Display::ROTATE_90, display::Display::RotationSource::ACTIVE);

  // Removing chips from the bar in portrait mode.
  for (int i = 4; i > 0; i--) {
    EXPECT_EQ(birch_bar_widget->GetWindowBoundsInScreen(),
              params.expected_portrait_bounds[i - 1]);
    birch_bar_view->RemoveChip(items_[i - 1].get());
  }
}

}  // namespace ash
