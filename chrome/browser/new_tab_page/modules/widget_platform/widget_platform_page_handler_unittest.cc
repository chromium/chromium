// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/new_tab_page/prefs/ntp_prefs.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/new_tab_page_resources_map.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search/ntp_features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {

using ntp::widget_platform::mojom::PresetDetails;
using ntp::widget_platform::mojom::PresetDetailsPtr;
using ntp::widget_platform::mojom::WidgetLayoutItem;
using ntp::widget_platform::mojom::WidgetPlatformState;
using ntp::widget_platform::mojom::WidgetPlatformStatePtr;
using ntp::widget_platform::mojom::WidgetSize;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Pointee;

constexpr int kExpectedImpressionCap = 30;

class MockPage : public ntp::widget_platform::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<ntp::widget_platform::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              SetWidgetPlatformState,
              (WidgetPlatformStatePtr state),
              (override));
  MOCK_METHOD(void,
              SetWidgetPresetDetails,
              (std::vector<PresetDetailsPtr> presets),
              (override));
  MOCK_METHOD(void, SetFocusModeEnabled, (bool enabled), (override));

 private:
  mojo::Receiver<ntp::widget_platform::mojom::Page> receiver_{this};
};

auto MatchesLayoutItem(std::string_view module_id,
                       uint8_t col_span,
                       uint8_t row_span,
                       bool enabled) {
  return Pointee(
      AllOf(Field(&WidgetLayoutItem::module_id, std::string(module_id)),
            Field(&WidgetLayoutItem::size,
                  Pointee(AllOf(Field(&WidgetSize::col_span, col_span),
                                Field(&WidgetSize::row_span, row_span)))),
            Field(&WidgetLayoutItem::enabled, enabled)));
}

auto MatchesPresetDetails(std::string_view id,
                          int label_message_id,
                          int description_message_id,
                          std::string_view onboarding_thumbnail_url,
                          bool edited,
                          std::string_view side_panel_description) {
  return Pointee(AllOf(
      Field(&PresetDetails::id, std::string(id)),
      Field(&PresetDetails::label, l10n_util::GetStringUTF8(label_message_id)),
      Field(&PresetDetails::description,
            l10n_util::GetStringUTF8(description_message_id)),
      Field(&PresetDetails::onboarding_thumbnail_url,
            GURL(onboarding_thumbnail_url)),
      Field(&PresetDetails::edited, edited),
      Field(&PresetDetails::side_panel_description,
            std::string(side_panel_description))));
}

auto MatchesPresetSummary(std::string_view id,
                          bool edited,
                          std::string_view side_panel_description) {
  return Pointee(AllOf(Field(&PresetDetails::id, std::string(id)),
                       Field(&PresetDetails::edited, edited),
                       Field(&PresetDetails::side_panel_description,
                             std::string(side_panel_description))));
}

std::string EditedSidePanelDescription(std::u16string_view summary) {
  return l10n_util::GetStringFUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_EDITED_SIDE_PANEL_DESCRIPTION,
      std::u16string(summary));
}

base::DictValue MakeLayoutEntry(std::string_view id,
                                int col_span = 1,
                                int row_span = 1,
                                bool enabled = true) {
  return base::DictValue()
      .Set(ntp::kWidgetIdKey, id)
      .Set(ntp::kWidgetColSpanKey, col_span)
      .Set(ntp::kWidgetRowSpanKey, row_span)
      .Set(ntp::kWidgetEnabledKey, enabled);
}

base::DictValue MakePresetsPref(std::optional<std::string_view> active_id,
                                std::string_view preset_id,
                                base::ListValue layout) {
  base::DictValue root;
  if (active_id.has_value()) {
    root.Set(ntp::kWidgetPlatformActivePresetIdKey, *active_id);
  }
  root.Set(ntp::kWidgetPlatformPresetsKey,
           base::DictValue().Set(
               preset_id, base::DictValue().Set(ntp::kWidgetPresetLayoutKey,
                                                std::move(layout))));
  return root;
}

class WidgetPlatformPageHandlerTest : public testing::Test {
 protected:
  void SetUp() override {
    ntp_prefs::RegisterProfilePrefs(prefs_.registry());
    prefs_.registry()->RegisterBooleanPref(prefs::kNtpModulesVisible, true);
    prefs_.registry()->RegisterListPref(prefs::kNtpDisabledModules);
    prefs_.registry()->RegisterListPref(prefs::kNtpHiddenModules);
    module_id_details_ = {
        ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId,
                            IDS_NTP_MODULES_GOOGLE_CALENDAR_TITLE),
        ntp::ModuleIdDetail(ntp_modules::kDriveModuleId,
                            IDS_NTP_MODULES_DRIVE_NAME),
        ntp::ModuleIdDetail(ntp_modules::kMostRelevantTabResumptionModuleId,
                            IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_TITLE),
        ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId,
                            IDS_NTP_MODULES_TAB_GROUPS_TITLE),
        ntp::ModuleIdDetail(ntp_modules::kLaunchpadModuleId,
                            IDS_NTP_MODULES_LAUNCHPAD_TITLE),
    };
    legacy_module_ids_ = {
        ntp_modules::kGoogleCalendarModuleId,
        ntp_modules::kDriveModuleId,
        ntp_modules::kMostRelevantTabResumptionModuleId,
        ntp_modules::kTabGroupsModuleId,
    };
    CreateHandler();
  }

  WidgetPlatformPageHandler::LegacyModuleIdsGetter MakeLegacyModuleIdsGetter() {
    return base::BindRepeating(
        [](WidgetPlatformPageHandlerTest* test) {
          ++test->legacy_module_ids_getter_call_count_;
          return test->legacy_module_ids_;
        },
        base::Unretained(this));
  }

  void CreateHandler() {
    handler_.reset();
    handler_receiver_.reset();
    mock_page_ = std::make_unique<testing::StrictMock<MockPage>>();
    handler_ = std::make_unique<WidgetPlatformPageHandler>(
        handler_receiver_.BindNewPipeAndPassReceiver(),
        mock_page_->BindAndGetRemote(), &prefs_, module_id_details_,
        MakeLegacyModuleIdsGetter());
  }

  template <typename Action>
  WidgetPlatformStatePtr CapturePush(Action action, MockPage* page = nullptr) {
    MockPage* target = page ? page : mock_page_.get();
    WidgetPlatformStatePtr state;
    EXPECT_CALL(*target, SetWidgetPlatformState(_))
        .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
    action();
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(target);
    return state;
  }

  WidgetPlatformStatePtr CaptureUpdateState() {
    return CapturePush([&] { handler_->UpdateWidgetPlatformState(); });
  }

  std::vector<PresetDetailsPtr> CaptureUpdatePresetDetails() {
    std::vector<PresetDetailsPtr> presets;
    EXPECT_CALL(*mock_page_, SetWidgetPresetDetails(_))
        .WillOnce(
            [&](std::vector<PresetDetailsPtr> p) { presets = std::move(p); });
    handler_->UpdatePresetDetails();
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(mock_page_.get());
    return presets;
  }

  template <typename Action>
  std::vector<PresetDetailsPtr> CaptureStateAndPresetDetailsPush(
      Action action) {
    std::vector<PresetDetailsPtr> presets;
    EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
    EXPECT_CALL(*mock_page_, SetWidgetPresetDetails(_))
        .WillOnce(
            [&](std::vector<PresetDetailsPtr> p) { presets = std::move(p); });
    action();
    mock_page_->FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(mock_page_.get());
    return presets;
  }

  const base::ListValue* GetSavedPresetLayout(std::string_view preset_id) {
    const base::DictValue* presets =
        prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets)
            .FindDict(ntp::kWidgetPlatformPresetsKey);
    if (!presets) {
      return nullptr;
    }
    const base::DictValue* preset = presets->FindDict(preset_id);
    if (!preset) {
      return nullptr;
    }
    return preset->FindList(ntp::kWidgetPresetLayoutKey);
  }

  const base::DictValue& presets_pref() const {
    return prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  }

  int impression_count() const {
    return prefs_.GetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount);
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  std::vector<ntp::ModuleIdDetail> module_id_details_;
  std::vector<std::string> legacy_module_ids_;
  int legacy_module_ids_getter_call_count_ = 0;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> handler_receiver_;
  std::unique_ptr<testing::StrictMock<MockPage>> mock_page_;
  std::unique_ptr<WidgetPlatformPageHandler> handler_;
};

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateInitializesBuiltInPresetsOnceAndSkipsPreviewWithWidgets) {
  // First call initializes built-in presets (`presets.classic.layout` seeded
  // from enabled legacy modules excluding widget-only Launchpad, and
  // `presets.productivity.layout` to its default enabled widgets), skips
  // onboarding preview because `classic` has enabled eligible widgets, and
  // sends exactly ONE push.
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->browse_widgets_dismissed);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, true)));
  EXPECT_FALSE(state->previewing);

  const base::DictValue& root =
      prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  EXPECT_EQ(root.FindBool(ntp::kWidgetPlatformPreviewingKey), false);
  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  ASSERT_EQ(saved_classic->size(), 4u);
  EXPECT_EQ((*saved_classic)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  EXPECT_EQ((*saved_classic)[1].GetDict(),
            MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_EQ((*saved_classic)[2].GetDict(),
            MakeLayoutEntry(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true));
  EXPECT_EQ((*saved_classic)[3].GetDict(),
            MakeLayoutEntry(ntp_modules::kTabGroupsModuleId, 1, 1, true));

  const base::ListValue* saved_productivity =
      GetSavedPresetLayout(ntp::kProductivityWidgetPresetId);
  ASSERT_TRUE(saved_productivity);
  ASSERT_EQ(saved_productivity->size(), 3u);
  EXPECT_EQ((*saved_productivity)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  EXPECT_EQ((*saved_productivity)[1].GetDict(),
            MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_EQ((*saved_productivity)[2].GetDict(),
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 2, 1, true));

  // A second update still sends exactly one state snapshot.
  WidgetPlatformStatePtr second_state = CaptureUpdateState();
  ASSERT_TRUE(second_state);
  EXPECT_EQ(second_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(second_state->previewing);
}

TEST_F(WidgetPlatformPageHandlerTest, OmitsLayoutUntilUpdateSelectsClassic) {
  base::ListValue stored;
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 1, true));

  // While `active_preset_id` is unset, `layout` is omitted (empty).
  WidgetPlatformStatePtr unset_state = CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                   MakePresetsPref(std::nullopt, ntp::kClassicWidgetPresetId,
                                   std::move(stored)));
  });
  ASSERT_TRUE(unset_state);
  EXPECT_EQ(unset_state->active_preset_id, std::nullopt);
  EXPECT_THAT(unset_state->layout, IsEmpty());

  // Updating selects `classic` and pushes its stored layout.
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 2, 1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest, SanitizesCorruptedEntriesOnRead) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId, 0),
  };
  CreateHandler();

  base::ListValue raw;
  raw.Append("not_a_dict");
  raw.Append(base::DictValue().Set("other_key", "missing_id"));
  raw.Append(MakeLayoutEntry("", 2, 2, true));
  raw.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 5, true));
  // Missing span/enabled keys fall back to defaults (1x1, disabled).
  raw.Append(base::DictValue().Set(ntp::kWidgetIdKey,
                                   ntp_modules::kTabGroupsModuleId));

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(ntp::kClassicWidgetPresetId,
                                 ntp::kClassicWidgetPresetId, std::move(raw)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 2, 5, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, false)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       OmitsUnavailableIdsWithoutPruningStoredPref) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId, 0),
  };
  CreateHandler();

  base::ListValue stored;
  stored.Append(
      MakeLayoutEntry(ntp_modules::kOutlookCalendarModuleId, 2, 1, true));
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 2, true));

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(stored)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 1, 2, true)));

  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  EXPECT_EQ(saved->size(), 2u);
}

TEST_F(WidgetPlatformPageHandlerTest, EmptyModulesList) {
  module_id_details_.clear();
  CreateHandler();
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, IsEmpty());
}

TEST_F(WidgetPlatformPageHandlerTest, SetActiveWidgetPreset) {
  // Invalid/unknown preset IDs are ignored and leave pref empty.
  handler_->SetActiveWidgetPreset("unknown_preset", false);
  handler_->SetActiveWidgetPreset("", false);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets).empty());

  // Selecting `classic` when unset writes `active_preset_id` and initializes
  // `presets.classic.layout`, triggering a push.
  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  EXPECT_EQ(saved->size(), 4u);

  // Repeating the same preset ID and previewing value sends no update.
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  task_environment_.RunUntilIdle();
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetActiveWidgetPresetPreservesExistingLayout) {
  base::ListValue stored;
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(std::nullopt, ntp::kClassicWidgetPresetId,
                                 std::move(stored)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  // Size/position edits are ignored while `active_preset_id` is unset.
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(3, 1));
  handler_->SetWidgetPosition(ntp_modules::kDriveModuleId, std::nullopt);
  task_environment_.RunUntilIdle();

  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 2, 1, true)));
  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  ASSERT_EQ(saved->size(), 1u);
  EXPECT_EQ(*(*saved)[0].GetDict().FindString(ntp::kWidgetIdKey),
            ntp_modules::kDriveModuleId);
}

TEST_F(WidgetPlatformPageHandlerTest, SetActiveWidgetPresetToProductivity) {
  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 2, 1, true)));

  // Editing `productivity`, switching to `classic`, and switching back
  // preserves each preset's layout independently.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 1));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, true)));

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 2, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 2, 1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       ProductivityPresetFiltersIneligibleModulesWithoutPruningPref) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
  };
  CreateHandler();

  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true)));

  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kProductivityWidgetPresetId);
  ASSERT_TRUE(saved);
  ASSERT_EQ(saved->size(), 3u);
  EXPECT_EQ((*saved)[2].GetDict(),
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 2, 1, true));
}

TEST_F(WidgetPlatformPageHandlerTest,
       PopulatesMissingProductivityPresetWithoutOverwritingClassic) {
  base::ListValue classic_layout;
  classic_layout.Append(
      MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(classic_layout)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 2, 1, true)));

  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  ASSERT_EQ(saved_classic->size(), 1u);
  EXPECT_EQ((*saved_classic)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 1, true));

  const base::ListValue* saved_productivity =
      GetSavedPresetLayout(ntp::kProductivityWidgetPresetId);
  ASSERT_TRUE(saved_productivity);
  ASSERT_EQ(saved_productivity->size(), 3u);
  EXPECT_EQ((*saved_productivity)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  EXPECT_EQ((*saved_productivity)[1].GetDict(),
            MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_EQ((*saved_productivity)[2].GetDict(),
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 2, 1, true));
}

TEST_F(WidgetPlatformPageHandlerTest, SetWidgetSizeUpdatesAndPreservesEnabled) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId, 0),
  };
  CreateHandler();

  base::ListValue stored;
  stored.Append(
      MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, false));
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(ntp::kClassicWidgetPresetId,
                                 ntp::kClassicWidgetPresetId, std::move(stored))
                     .Set(ntp::kWidgetPlatformPreviewingKey, false));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 3));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, false),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 2, 3, true)));

  // Resizing to the same size, an unlisted eligible module, or invalid args is
  // a no-op.
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 3));
  handler_->SetWidgetSize(ntp_modules::kTabGroupsModuleId,
                          WidgetSize::New(2, 1));
  handler_->SetWidgetSize("", WidgetSize::New(3, 1));
  handler_->SetWidgetSize("not_a_module", WidgetSize::New(3, 1));
  task_environment_.RunUntilIdle();
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetWidgetPositionReordersAndPreservesSizeAndUnavailableEntries) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId, 0),
  };
  CreateHandler();

  base::ListValue stored;
  stored.Append(
      MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  stored.Append(
      MakeLayoutEntry(ntp_modules::kOutlookCalendarModuleId, 2, 1, true));
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 2, false));
  stored.Append(MakeLayoutEntry(ntp_modules::kTabGroupsModuleId, 3, 2, true));

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(ntp::kClassicWidgetPresetId,
                                 ntp::kClassicWidgetPresetId, std::move(stored))
                     .Set(ntp::kWidgetPlatformPreviewingKey, false));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  // Move `tab_groups` before `google_calendar`.
  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetWidgetPosition(ntp_modules::kTabGroupsModuleId,
                              ntp_modules::kGoogleCalendarModuleId);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 3, 2, true),
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 2, false)));

  // Temporarily unavailable `outlook_calendar` stays preserved in the pref.
  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  ASSERT_EQ(saved->size(), 4u);
  EXPECT_EQ(*(*saved)[2].GetDict().FindString(ntp::kWidgetIdKey),
            ntp_modules::kOutlookCalendarModuleId);
  EXPECT_EQ((*saved)[2].GetDict().FindInt(ntp::kWidgetColSpanKey), 2);

  // Move `tab_groups` to the end (`nullopt`).
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetWidgetPosition(ntp_modules::kTabGroupsModuleId, std::nullopt);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 2, false),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 3, 2, true)));

  // Stale anchor falls back to end (`google_calendar` moves to end).
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetWidgetPosition(ntp_modules::kGoogleCalendarModuleId, "stale");
  task_environment_.RunUntilIdle();
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 2, false),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 3, 2, true),
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest, InvalidAndNoOpEditsDoNotWritePref) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
  };
  CreateHandler();

  // Edits on empty `classic` layout (modules not yet added) are no-ops.
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 1));
  handler_->SetWidgetSize("", WidgetSize::New(2, 1));
  handler_->SetWidgetSize("not_a_module", WidgetSize::New(2, 1));
  handler_->SetWidgetPosition("", ntp_modules::kDriveModuleId);
  handler_->SetWidgetPosition("not_a_module", ntp_modules::kDriveModuleId);
  handler_->SetWidgetPosition(ntp_modules::kDriveModuleId,
                              ntp_modules::kGoogleCalendarModuleId);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets).empty());

  // With two modules stored, resizing to same size or moving to current slot
  // triggers no extra pref write or push.
  base::ListValue stored;
  stored.Append(
      MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(ntp::kClassicWidgetPresetId,
                                 ntp::kClassicWidgetPresetId, std::move(stored))
                     .Set(ntp::kWidgetPlatformPreviewingKey, false));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(1, 1));
  handler_->SetWidgetPosition(ntp_modules::kGoogleCalendarModuleId,
                              ntp_modules::kGoogleCalendarModuleId);
  handler_->SetWidgetPosition(ntp_modules::kDriveModuleId,
                              ntp_modules::kDriveModuleId);
  handler_->SetWidgetPosition(ntp_modules::kGoogleCalendarModuleId,
                              ntp_modules::kDriveModuleId);
  handler_->SetWidgetPosition(ntp_modules::kDriveModuleId, std::nullopt);
  task_environment_.RunUntilIdle();
}

TEST_F(WidgetPlatformPageHandlerTest, EditsPreserveOtherStoredPresets) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
  };
  CreateHandler();

  base::DictValue root;
  root.Set(ntp::kWidgetPlatformActivePresetIdKey, ntp::kClassicWidgetPresetId);
  root.Set(ntp::kWidgetPlatformPreviewingKey, false);
  root.Set(ntp::kWidgetPlatformPresetsKey,
           base::DictValue()
               .Set(ntp::kClassicWidgetPresetId,
                    base::DictValue().Set(
                        ntp::kWidgetPresetLayoutKey,
                        base::ListValue().Append(MakeLayoutEntry(
                            ntp_modules::kDriveModuleId, 1, 1, true))))
               .Set("other_preset",
                    base::DictValue().Set(
                        ntp::kWidgetPresetLayoutKey,
                        base::ListValue().Append(MakeLayoutEntry(
                            ntp_modules::kLaunchpadModuleId, 2, 1, true)))));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(root));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 1));
  task_environment_.RunUntilIdle();

  const base::DictValue& saved_root =
      prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  EXPECT_EQ(saved_root.FindBool(ntp::kWidgetPlatformPreviewingKey), false);
  const base::ListValue* other_saved = GetSavedPresetLayout("other_preset");
  ASSERT_TRUE(other_saved);
  ASSERT_EQ(other_saved->size(), 1u);
  EXPECT_EQ(*(*other_saved)[0].GetDict().FindString(ntp::kWidgetIdKey),
            ntp_modules::kLaunchpadModuleId);
}

TEST_F(WidgetPlatformPageHandlerTest, SyncsChangesAcrossMultipleHandlers) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
  };
  CreateHandler();

  base::ListValue stored;
  stored.Append(
      MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(ntp::kClassicWidgetPresetId,
                                 ntp::kClassicWidgetPresetId, std::move(stored))
                     .Set(ntp::kWidgetPlatformPreviewingKey, false));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  testing::StrictMock<MockPage> second_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> second_remote;
  WidgetPlatformPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter());

  WidgetPlatformStatePtr first_state;
  WidgetPlatformStatePtr second_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { first_state = std::move(s); });
  EXPECT_CALL(second_page, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { second_state = std::move(s); });

  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 2));
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(first_state);
  ASSERT_TRUE(second_state);
  EXPECT_EQ(first_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_EQ(second_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(
      second_state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 2, 2, true)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       RecordOnboardingImpressionCountsOnlyWhilePreviewing) {
  legacy_module_ids_.clear();
  // Nothing is previewed before the first update.
  handler_->RecordOnboardingImpression();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(impression_count(), 0);

  // Updating starts previewing `classic` without counting an impression.
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->previewing);
  EXPECT_EQ(impression_count(), 0);

  handler_->RecordOnboardingImpression();
  handler_->RecordOnboardingImpression();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(impression_count(), 2);

  // Keeping the preset ends the preview, so impressions stop counting.
  ASSERT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  }));
  handler_->RecordOnboardingImpression();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(impression_count(), 2);
}

TEST_F(WidgetPlatformPageHandlerTest,
       RecordOnboardingImpressionCountsNegativeCountFromZero) {
  legacy_module_ids_.clear();
  ASSERT_TRUE(CaptureUpdateState());
  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount, -5);
  handler_->RecordOnboardingImpression();
  EXPECT_EQ(impression_count(), 1);
}

TEST_F(WidgetPlatformPageHandlerTest, UpdateStopsPreviewingAtImpressionCap) {
  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount,
                    kExpectedImpressionCap - 1);
  base::DictValue stored =
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      base::ListValue());
  stored.Set(ntp::kWidgetPlatformPreviewingKey, true);
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(stored));
  }));

  // Updating below the cap keeps the preview and counts nothing.
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->previewing);
  EXPECT_EQ(impression_count(), kExpectedImpressionCap - 1);

  // Reaching the cap leaves the preview on; later impressions are ignored.
  handler_->RecordOnboardingImpression();
  handler_->RecordOnboardingImpression();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(impression_count(), kExpectedImpressionCap);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), true);

  // The next update ends the preview but keeps the previewed preset active.
  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
  EXPECT_EQ(impression_count(), kExpectedImpressionCap);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateSkipsPreviewWhenImpressionCapAlreadyReached) {
  legacy_module_ids_.clear();
  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount,
                    kExpectedImpressionCap);

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
  EXPECT_EQ(impression_count(), kExpectedImpressionCap);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateKeepsPreviewingAtImpressionCapWhenEndingDisabled) {
  legacy_module_ids_.clear();
  ASSERT_TRUE(CaptureUpdateState());

  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount,
                    kExpectedImpressionCap);

  // Updating a secondary handler keeps the preview active without mutating
  // the pref or notifying an open NTP.
  testing::StrictMock<MockPage> secondary_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> secondary_remote;
  WidgetPlatformPageHandler secondary_handler(
      secondary_remote.BindNewPipeAndPassReceiver(),
      secondary_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter(), /*end_preview_on_update=*/false);

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(0);
  WidgetPlatformStatePtr secondary_state = CapturePush(
      [&] { secondary_handler.UpdateWidgetPlatformState(); }, &secondary_page);

  ASSERT_TRUE(secondary_state);
  EXPECT_EQ(secondary_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(secondary_state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), true);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateEndsPreviewAfterSelectingPresetInOnboarding) {
  legacy_module_ids_.clear();
  ASSERT_TRUE(CaptureUpdateState());

  // Selecting a preset from onboarding keeps the preview open on the current
  // page so the user can keep or undo it.
  WidgetPlatformStatePtr state = CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, true);
  });
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_TRUE(state->previewing);
  EXPECT_EQ(
      presets_pref().FindBool(ntp::kWidgetPlatformOnboardingPresetSelectedKey),
      true);

  // The next NTP update ends the preview while keeping the selected preset.
  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateEndsPreviewAfterSwitchingBackToClassicInOnboarding) {
  legacy_module_ids_.clear();
  ASSERT_TRUE(CaptureUpdateState());

  ASSERT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, true);
  }));
  WidgetPlatformStatePtr state = CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, true);
  });
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(state->previewing);

  // Switching back to Classic still completes onboarding on the next NTP load.
  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateEndsPreviewForStoredNonClassicPresetInPreview) {
  base::DictValue stored =
      MakePresetsPref(ntp::kProductivityWidgetPresetId,
                      ntp::kProductivityWidgetPresetId, base::ListValue());
  stored.Set(ntp::kWidgetPlatformPreviewingKey, true);
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(stored));
  }));

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UndoDismissOnClassicKeepsPreviewingAcrossUpdates) {
  legacy_module_ids_.clear();
  ASSERT_TRUE(CaptureUpdateState());

  // Dismissing onboarding on Classic and undoing does not count as selecting a
  // preset.
  ASSERT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  }));
  ASSERT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, true);
  }));
  EXPECT_EQ(
      presets_pref().FindBool(ntp::kWidgetPlatformOnboardingPresetSelectedKey),
      std::nullopt);

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(state->previewing);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateKeepsInitialPreviewForIneligibleLegacyModules) {
  // Legacy modules that are ineligible on the widget platform do not suppress
  // initial onboarding preview.
  legacy_module_ids_ = {ntp_modules::kOutlookCalendarModuleId};
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(state->layout, IsEmpty());
  EXPECT_TRUE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), true);
}

TEST_F(WidgetPlatformPageHandlerTest,
       SecondaryHandlerSkipsInitialPreviewForEligibleLegacyModules) {
  handler_.reset();

  testing::StrictMock<MockPage> secondary_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> secondary_remote;
  WidgetPlatformPageHandler secondary_handler(
      secondary_remote.BindNewPipeAndPassReceiver(),
      secondary_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter(), /*end_preview_on_update=*/false);

  WidgetPlatformStatePtr state = CapturePush(
      [&] { secondary_handler.UpdateWidgetPlatformState(); }, &secondary_page);
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateEndsPreviewWhenStoredClassicHasEnabledEligibleWidget) {
  // Disabled widget tombstones in `classic` keep an active preview open.
  base::DictValue stored =
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      base::ListValue().Append(MakeLayoutEntry(
                          ntp_modules::kDriveModuleId, 1, 1, false)));
  stored.Set(ntp::kWidgetPlatformPreviewingKey, true);
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(stored));
  }));

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->previewing);

  // Enabling an eligible widget in stored `classic` while still previewing
  // keeps preview open on a secondary handler (`end_preview_on_update = false`)
  // and ends it on the next NTP update.
  base::DictValue enabled_stored = presets_pref().Clone();
  enabled_stored.EnsureDict(ntp::kWidgetPlatformPresetsKey)
      ->EnsureDict(ntp::kClassicWidgetPresetId)
      ->Set(ntp::kWidgetPresetLayoutKey,
            base::ListValue().Append(
                MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true)));
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                   std::move(enabled_stored));
  }));

  {
    testing::StrictMock<MockPage> secondary_page;
    mojo::Remote<ntp::widget_platform::mojom::PageHandler> secondary_remote;
    WidgetPlatformPageHandler secondary_handler(
        secondary_remote.BindNewPipeAndPassReceiver(),
        secondary_page.BindAndGetRemote(), &prefs_, module_id_details_,
        MakeLegacyModuleIdsGetter(), /*end_preview_on_update=*/false);

    // `StrictMock` verifies `mock_page_` receives no notification.
    WidgetPlatformStatePtr secondary_state =
        CapturePush([&] { secondary_handler.UpdateWidgetPlatformState(); },
                    &secondary_page);
    ASSERT_TRUE(secondary_state);
    EXPECT_TRUE(secondary_state->previewing);
    EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), true);
  }

  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetWidgetModulesDisabledEndsPreviewOnlyWhenEnablingOnClassic) {
  legacy_module_ids_.clear();
  ASSERT_TRUE(CaptureUpdateState());

  // Disabling a widget on `classic` does not end the onboarding preview.
  WidgetPlatformStatePtr state = CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                  /*disabled=*/true);
  });
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->previewing);

  // Enabling a widget on `classic` ends the preview immediately in one push.
  state = CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                  /*disabled=*/false);
  });
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->previewing);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 1, 1, true)));
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);

  // Re-enabling a widget while previewing a non-`classic` preset (e.g. Undo on
  // `productivity`) keeps the preview open on the current page.
  ASSERT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, true);
  }));
  ASSERT_TRUE(CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                  /*disabled=*/true);
  }));
  state = CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                  /*disabled=*/false);
  });
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_TRUE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), true);
}

TEST_F(WidgetPlatformPageHandlerTest, SetActiveWidgetPresetTogglesPreviewing) {
  // Trying a preset from onboarding previews it.
  WidgetPlatformStatePtr state = CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, true);
  });
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(state->previewing);

  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount,
                    kExpectedImpressionCap);

  // Keeping the previewed preset ends the preview.
  state = CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  });
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(state->previewing);

  // Undoing the keep resumes the preview.
  state = CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, true);
  });
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(state->previewing);
  EXPECT_EQ(impression_count(), kExpectedImpressionCap);
}

TEST_F(WidgetPlatformPageHandlerTest, IgnoresLayoutEditsWhilePreviewing) {
  base::ListValue layout;
  layout.Append(
      MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  layout.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  base::DictValue unset =
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(layout));
  base::DictValue previewing = unset.Clone();
  previewing.Set(ntp::kWidgetPlatformPreviewingKey, true);

  // Both an unset and a true `previewing` block layout edits.
  for (const base::DictValue* stored : {&unset, &previewing}) {
    SCOPED_TRACE(stored->DebugString());
    ASSERT_TRUE(CapturePush([&] {
      prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, stored->Clone());
    }));

    handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 2));
    handler_->SetWidgetPosition(ntp_modules::kDriveModuleId,
                                ntp_modules::kGoogleCalendarModuleId);
    task_environment_.RunUntilIdle();
    EXPECT_EQ(presets_pref(), *stored);
  }
}

TEST_F(WidgetPlatformPageHandlerTest, TreatsMissingPreviewingAsPreviewing) {
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kClassicWidgetPresetId,
                        ntp::kClassicWidgetPresetId, base::ListValue()));
  }));

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->previewing);
  handler_->RecordOnboardingImpression();
  EXPECT_EQ(impression_count(), 1);

  // Trying the active preset again changes nothing.
  const base::DictValue stored = presets_pref().Clone();
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, true);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(presets_pref(), stored);

  // Keeping it stores `previewing` as false.
  state = CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  });
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->previewing);
  EXPECT_EQ(presets_pref().FindBool(ntp::kWidgetPlatformPreviewingKey), false);
}

TEST_F(WidgetPlatformPageHandlerTest,
       UpdatePresetDetailsPushesBuiltInPresetsInDisplayOrder) {
  const std::string classic_default = l10n_util::GetStringUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_SIDE_PANEL_DESCRIPTION);
  // `classic` comes first so that the chip shows it when no preset is active.
  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(MatchesPresetDetails(
                      ntp::kClassicWidgetPresetId,
                      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_LABEL,
                      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_DESCRIPTION,
                      "chrome://new-tab-page/modules/widget_platform/icons/"
                      "preset_classic.png",
                      /*edited=*/false, classic_default),
                  MatchesPresetDetails(
                      ntp::kProductivityWidgetPresetId,
                      IDS_NTP_WIDGET_PLATFORM_PRESET_PRODUCTIVITY_LABEL,
                      IDS_NTP_WIDGET_PLATFORM_PRESET_PRODUCTIVITY_DESCRIPTION,
                      "chrome://new-tab-page/modules/widget_platform/icons/"
                      "preset_productivity.png",
                      /*edited=*/false,
                      "Google Calendar, Google Drive, and Chrome Launchpad")));

  // Pushing the details neither pushes state nor writes prefs.
  EXPECT_TRUE(presets_pref().empty());
  EXPECT_EQ(impression_count(), 0);
}

TEST_F(WidgetPlatformPageHandlerTest, PresetThumbnailsAreBundledResources) {
  std::vector<PresetDetailsPtr> presets = CaptureUpdatePresetDetails();
  ASSERT_FALSE(presets.empty());

  for (const PresetDetailsPtr& preset : presets) {
    std::string_view path = preset->onboarding_thumbnail_url.path();
    ASSERT_TRUE(path.starts_with('/')) << preset->onboarding_thumbnail_url;
    // Bundled resource paths have no leading slash.
    path.remove_prefix(1);
    EXPECT_TRUE(std::ranges::any_of(
        kNewTabPageResources,
        [&](const auto& resource) { return resource.path == path; }))
        << preset->onboarding_thumbnail_url;
  }
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetFocusModeEnabledIgnoredWhenFeatureDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(ntp_features::kNtpWidgetPlatform);

  EXPECT_CALL(*mock_page_, SetFocusModeEnabled).Times(0);
  handler_->SetFocusModeEnabled(true);
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(prefs_.GetBoolean(ntp_prefs::kNtpFocusModeEnabled));
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetFocusModeEnabledUpdatesPrefAndNotifiesPage) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

  EXPECT_CALL(*mock_page_, SetFocusModeEnabled(true)).Times(1);
  handler_->SetFocusModeEnabled(true);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(prefs_.GetBoolean(ntp_prefs::kNtpFocusModeEnabled));

  EXPECT_CALL(*mock_page_, SetFocusModeEnabled(false)).Times(1);
  handler_->SetFocusModeEnabled(false);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(prefs_.GetBoolean(ntp_prefs::kNtpFocusModeEnabled));
}

TEST_F(WidgetPlatformPageHandlerTest, UpdateFocusModeEnabled) {
  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

    EXPECT_CALL(*mock_page_, SetFocusModeEnabled(false)).Times(1);
    handler_->UpdateFocusModeEnabled();
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(mock_page_.get());

    EXPECT_CALL(*mock_page_, SetFocusModeEnabled(true)).Times(1);
    prefs_.SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(mock_page_.get());

    EXPECT_CALL(*mock_page_, SetFocusModeEnabled(true)).Times(1);
    handler_->UpdateFocusModeEnabled();
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  }

  {
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(ntp_features::kNtpWidgetPlatform);

    EXPECT_CALL(*mock_page_, SetFocusModeEnabled(false)).Times(1);
    handler_->UpdateFocusModeEnabled();
    task_environment_.RunUntilIdle();
  }
}

TEST_F(WidgetPlatformPageHandlerTest, FocusModePrefChangeNotifiesPage) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

  EXPECT_CALL(*mock_page_, SetFocusModeEnabled(true)).Times(1);
  prefs_.SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);
  task_environment_.RunUntilIdle();
}

TEST_F(WidgetPlatformPageHandlerTest,
       FocusModeDisabledWhenModulesVisibleManaged) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);
  prefs_.SetManagedPref(prefs::kNtpModulesVisible, base::Value(false));

  EXPECT_CALL(*mock_page_, SetFocusModeEnabled).Times(0);
  handler_->SetFocusModeEnabled(true);
  mock_page_->FlushForTesting();
  EXPECT_FALSE(prefs_.GetBoolean(ntp_prefs::kNtpFocusModeEnabled));

  // Even if the focus mode pref is already true, UpdateFocusModeEnabled reports
  // false when `prefs::kNtpModulesVisible` is managed by policy.
  EXPECT_CALL(*mock_page_, SetFocusModeEnabled(false)).Times(1);
  prefs_.SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_CALL(*mock_page_, SetFocusModeEnabled(false)).Times(1);
  handler_->UpdateFocusModeEnabled();
  mock_page_->FlushForTesting();
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetWidgetModulesDisabledNoOpWhenActivePresetUnset) {
  // Enabling, disabling, or passing an empty list while `active_preset_id` is
  // unset is a no-op and does not persist changes.
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                /*disabled=*/true);
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                /*disabled=*/false);
  ntp::SetWidgetModulesDisabled(&prefs_, {}, /*disabled=*/false);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets).empty());

  // Even when a preset layout already exists in the pref, toggling modules
  // while `active_preset_id` is unset does not activate a preset or modify the
  // stored layout.
  base::ListValue stored;
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(std::nullopt, ntp::kClassicWidgetPresetId,
                                 std::move(stored)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                /*disabled=*/true);
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kTabGroupsModuleId},
                                /*disabled=*/false);
  task_environment_.RunUntilIdle();

  const base::DictValue& root =
      prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  EXPECT_EQ(root.FindString(ntp::kWidgetPlatformActivePresetIdKey), nullptr);
  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  ASSERT_EQ(saved->size(), 1u);
  EXPECT_EQ(*(*saved)[0].GetDict().FindString(ntp::kWidgetIdKey),
            ntp_modules::kDriveModuleId);
  EXPECT_EQ((*saved)[0].GetDict().FindBool(ntp::kWidgetEnabledKey), true);
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetWidgetModulesDisabledPreservesSizeAndMovesReenabledToEnd) {
  base::DictValue root;
  root.Set(ntp::kWidgetPlatformActivePresetIdKey, ntp::kClassicWidgetPresetId);
  root.Set(
      ntp::kWidgetPlatformPresetsKey,
      base::DictValue()
          .Set(ntp::kClassicWidgetPresetId,
               base::DictValue().Set(
                   ntp::kWidgetPresetLayoutKey,
                   base::ListValue()
                       .Append(MakeLayoutEntry(
                           ntp_modules::kGoogleCalendarModuleId, 2, 1, true))
                       .Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1,
                                               2, true))))
          .Set("other_preset",
               base::DictValue().Set(
                   ntp::kWidgetPresetLayoutKey,
                   base::ListValue().Append(MakeLayoutEntry(
                       ntp_modules::kLaunchpadModuleId, 2, 1, true)))));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(root));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  // Disabling flips `enabled` while preserving size and sibling presets.
  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kGoogleCalendarModuleId},
                                /*disabled=*/true);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 2, 1, false),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 2, true)));

  // Repeating disable, re-enabling an already enabled module, or passing an
  // empty list are no-ops.
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kGoogleCalendarModuleId},
                                /*disabled=*/true);
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                /*disabled=*/false);
  ntp::SetWidgetModulesDisabled(&prefs_, {}, /*disabled=*/false);
  task_environment_.RunUntilIdle();

  // Disabling an unlisted module appends it at the end with default size
  // (`1x1`) and `enabled == false`.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kTabGroupsModuleId},
                                /*disabled=*/true);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 2, 1, false),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 2, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, false)));

  // Re-enabling preserves saved size (`2x1`) and moves the module to the end of
  // the layout, and enabling an unlisted module (even if duplicated in input)
  // appends it once at the end with its default size (`2x1` for Launchpad).
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  ntp::SetWidgetModulesDisabled(
      &prefs_,
      {ntp_modules::kGoogleCalendarModuleId, ntp_modules::kLaunchpadModuleId,
       ntp_modules::kLaunchpadModuleId},
      /*disabled=*/false);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 2, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, false),
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 2, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 2, 1, true)));

  // Re-enabling an already-enabled module that is not at the end is a no-op
  // and leaves its position unchanged.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(0);
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                /*disabled=*/false);
  task_environment_.RunUntilIdle();

  const base::ListValue* other_saved = GetSavedPresetLayout("other_preset");
  ASSERT_TRUE(other_saved);
  ASSERT_EQ(other_saved->size(), 1u);
}

TEST_F(WidgetPlatformPageHandlerTest, GetEnabledWidgetModuleIds) {
  // Empty when the pref is unset or `active_preset_id` is unset.
  EXPECT_TRUE(ntp::GetEnabledWidgetModuleIds(&prefs_).empty());

  base::ListValue stored;
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(std::nullopt, ntp::kClassicWidgetPresetId,
                                 std::move(stored)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  EXPECT_TRUE(ntp::GetEnabledWidgetModuleIds(&prefs_).empty());

  // Returns only enabled module IDs for the active preset.
  base::ListValue active_layout;
  active_layout.Append(
      MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 2, 1, true));
  active_layout.Append(
      MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, false));
  active_layout.Append(
      MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 1, 2, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kProductivityWidgetPresetId,
                      ntp::kProductivityWidgetPresetId,
                      std::move(active_layout)));
  task_environment_.RunUntilIdle();

  EXPECT_THAT(ntp::GetEnabledWidgetModuleIds(&prefs_),
              testing::UnorderedElementsAre(
                  ntp_modules::kGoogleCalendarModuleId,
                  ntp_modules::kLaunchpadModuleId));
}

TEST_F(WidgetPlatformPageHandlerTest, SetBrowseWidgetsDismissed) {
  WidgetPlatformStatePtr initial_state = CaptureUpdateState();
  ASSERT_TRUE(initial_state);
  EXPECT_FALSE(initial_state->browse_widgets_dismissed);
  EXPECT_FALSE(
      prefs_.GetBoolean(ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed));

  // No-op write (already false) does not push state.
  handler_->SetBrowseWidgetsDismissed(false);
  task_environment_.RunUntilIdle();

  // Dismissing persists the pref and pushes state.
  WidgetPlatformStatePtr dismissed_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce(
          [&](WidgetPlatformStatePtr s) { dismissed_state = std::move(s); });
  handler_->SetBrowseWidgetsDismissed(true);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(dismissed_state);
  EXPECT_TRUE(dismissed_state->browse_widgets_dismissed);
  EXPECT_TRUE(
      prefs_.GetBoolean(ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed));

  // Repeating true is a no-op.
  handler_->SetBrowseWidgetsDismissed(true);
  task_environment_.RunUntilIdle();

  // Undoing dismissal resets the pref and pushes state.
  WidgetPlatformStatePtr restored_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce(
          [&](WidgetPlatformStatePtr s) { restored_state = std::move(s); });
  handler_->SetBrowseWidgetsDismissed(false);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(restored_state);
  EXPECT_FALSE(restored_state->browse_widgets_dismissed);
  EXPECT_FALSE(
      prefs_.GetBoolean(ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed));
}

TEST_F(WidgetPlatformPageHandlerTest,
       SyncsBrowseWidgetsDismissedAcrossMultipleHandlers) {
  testing::StrictMock<MockPage> second_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> second_remote;
  WidgetPlatformPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter());

  WidgetPlatformStatePtr first_state;
  WidgetPlatformStatePtr second_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { first_state = std::move(s); });
  EXPECT_CALL(second_page, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { second_state = std::move(s); });

  handler_->SetBrowseWidgetsDismissed(true);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(first_state);
  ASSERT_TRUE(second_state);
  EXPECT_TRUE(first_state->browse_widgets_dismissed);
  EXPECT_TRUE(second_state->browse_widgets_dismissed);
}

TEST_F(WidgetPlatformPageHandlerTest, LaunchpadSizeIsFixedAtTwoByOne) {
  base::ListValue stored;
  stored.Append(MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 1, 1, true));
  WidgetPlatformStatePtr state = CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                   MakePresetsPref(ntp::kClassicWidgetPresetId,
                                   ntp::kClassicWidgetPresetId,
                                   std::move(stored))
                       .Set(ntp::kWidgetPlatformPreviewingKey, false));
  });
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kLaunchpadModuleId, 2, 1, true)));

  // Resize requests for Launchpad are ignored (StrictMock ensures no push).
  handler_->SetWidgetSize(ntp_modules::kLaunchpadModuleId,
                          WidgetSize::New(1, 1));
  handler_->SetWidgetSize(ntp_modules::kLaunchpadModuleId,
                          WidgetSize::New(3, 2));
  task_environment_.RunUntilIdle();

  WidgetPlatformStatePtr after_state = CaptureUpdateState();
  ASSERT_TRUE(after_state);
  EXPECT_THAT(after_state->layout,
              ElementsAre(MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 2,
                                            1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       SetWidgetModulesDisabledAddsLaunchpadAtTwoByOne) {
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kClassicWidgetPresetId,
                        ntp::kClassicWidgetPresetId, base::ListValue()));
  }));

  WidgetPlatformStatePtr state = CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kLaunchpadModuleId},
                                  /*disabled=*/false);
  });
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kLaunchpadModuleId, 2, 1, true)));

  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  ASSERT_EQ(saved->size(), 1u);
  EXPECT_EQ((*saved)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 2, 1, true));
}

TEST_F(WidgetPlatformPageHandlerTest,
       ClassicSeedsEmptyWhenLegacyModulesHidden) {
  prefs_.SetBoolean(prefs::kNtpModulesVisible, false);

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_TRUE(state->previewing);
  EXPECT_THAT(state->layout, IsEmpty());

  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  EXPECT_TRUE(saved_classic->empty());
}

TEST_F(WidgetPlatformPageHandlerTest,
       ClassicSeedsOnlyEnabledNonHiddenLegacyModules) {
  base::ListValue disabled;
  disabled.Append(ntp_modules::kDriveModuleId);
  disabled.Append(123);  // Non-string entries are ignored.
  prefs_.SetList(prefs::kNtpDisabledModules, std::move(disabled));

  base::ListValue hidden;
  hidden.Append(ntp_modules::kMostRelevantTabResumptionModuleId);
  prefs_.SetList(prefs::kNtpHiddenModules, std::move(hidden));

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       ClassicSeedsFromLegacyModuleIdsIndependentlyOfEligibleModules) {
  // Simulate widget-platform eligible widgets diverging from legacy modules:
  // Calendar and Launchpad are eligible on the widget platform but were not
  // enabled in legacy NTP, while Tab Resumption was enabled in legacy NTP but
  // is not currently eligible on the widget platform.
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kLaunchpadModuleId, 0),
  };
  legacy_module_ids_ = {
      ntp_modules::kDriveModuleId,
      ntp_modules::kMostRelevantTabResumptionModuleId,
      "",
      ntp_modules::kDriveModuleId,
  };
  CreateHandler();

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  // Only currently eligible widgets are pushed to the page.
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 1, 1, true)));

  // Stored pref preserves enabled legacy modules without seeding widget-only
  // entries (Calendar, Launchpad).
  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  ASSERT_EQ(saved_classic->size(), 2u);
  EXPECT_EQ((*saved_classic)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_EQ((*saved_classic)[1].GetDict(),
            MakeLayoutEntry(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true));

  // If Tab Resumption later becomes eligible on the widget platform, it is
  // surfaced from the preserved `classic` layout.
  module_id_details_.emplace_back(
      ntp_modules::kMostRelevantTabResumptionModuleId, 0);
  CreateHandler();
  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest, ClassicSeedingFollowsLegacyModuleOrder) {
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDummyModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kMostRelevantTabResumptionModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
      ntp::ModuleIdDetail(ntp_modules::kLaunchpadModuleId, 0),
  };
  legacy_module_ids_ = {
      ntp_modules::kTabGroupsModuleId,
      ntp_modules::kDummyModuleId,
      ntp_modules::kMostRelevantTabResumptionModuleId,
      ntp_modules::kDriveModuleId,
      ntp_modules::kGoogleCalendarModuleId,
  };
  CreateHandler();

  // Without Finch order: `kOrderedModuleIds` order followed by remaining
  // `legacy_module_ids_` in sorted order.
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true),
          MatchesLayoutItem(ntp_modules::kDummyModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, true)));

  // Reset presets and verify Finch `kNtpModulesOrder` takes precedence over
  // `kOrderedModuleIds` and `legacy_module_ids_`.
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, base::DictValue());
  }));
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpModulesOrder,
      {{ntp_features::kNtpModulesOrderParam,
        "tab_resumption,tab_groups,launchpad"}});

  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kMostRelevantTabResumptionModuleId, 1,
                            1, true),
          MatchesLayoutItem(ntp_modules::kTabGroupsModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDummyModuleId, 1, 1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       ClassicSeedingHappensOnlyOnceAndDoesNotOverwriteEmptyClassic) {
  // Pre-existing empty `classic` layout is preserved and never re-seeded.
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kClassicWidgetPresetId,
                        ntp::kClassicWidgetPresetId, base::ListValue()));
  }));

  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, IsEmpty());

  // Changing legacy prefs after initial seeding does not alter `classic`.
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, base::DictValue());
  }));
  prefs_.SetList(prefs::kNtpDisabledModules,
                 base::ListValue()
                     .Append(ntp_modules::kGoogleCalendarModuleId)
                     .Append(ntp_modules::kMostRelevantTabResumptionModuleId)
                     .Append(ntp_modules::kTabGroupsModuleId));

  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 1, 1, true)));

  prefs_.SetList(prefs::kNtpDisabledModules, base::ListValue());
  state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_THAT(state->layout, ElementsAre(MatchesLayoutItem(
                                 ntp_modules::kDriveModuleId, 1, 1, true)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       ClassicDefaultsEmptyWhenLegacyPrefsUnregistered) {
  TestingPrefServiceSimple minimal_prefs;
  ntp_prefs::RegisterProfilePrefs(minimal_prefs.registry());

  testing::StrictMock<MockPage> page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> remote;
  WidgetPlatformPageHandler handler(
      remote.BindNewPipeAndPassReceiver(), page.BindAndGetRemote(),
      &minimal_prefs, module_id_details_, MakeLegacyModuleIdsGetter());

  WidgetPlatformStatePtr state;
  EXPECT_CALL(page, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler.UpdateWidgetPlatformState();
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(state->layout, IsEmpty());
}

TEST_F(WidgetPlatformPageHandlerTest,
       ClassicSeedingComputesLegacyModuleIdsLazily) {
  // Constructing the handler does not invoke the getter.
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 0);

  // Pre-existing `classic` preset does not invoke the getter.
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kClassicWidgetPresetId,
                        ntp::kClassicWidgetPresetId, base::ListValue()));
  }));
  EXPECT_TRUE(CaptureUpdateState());
  EXPECT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  }));
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 0);

  // Hidden legacy modules seed an empty `classic` layout without invoking the
  // getter.
  prefs_.SetBoolean(prefs::kNtpModulesVisible, false);
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, base::DictValue());
  }));
  EXPECT_TRUE(CaptureUpdateState());
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 0);

  // When `classic` needs initial seeding with legacy modules visible, the
  // getter runs once and is not invoked again on subsequent updates.
  prefs_.SetBoolean(prefs::kNtpModulesVisible, true);
  ASSERT_TRUE(CapturePush([&] {
    prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, base::DictValue());
  }));
  EXPECT_TRUE(CaptureUpdateState());
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 1);

  EXPECT_TRUE(CaptureUpdateState());
  EXPECT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  }));
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 1);
}

TEST_F(WidgetPlatformPageHandlerTest,
       PresetDetailsRePushesOnlyWhenDetailsChange) {
  legacy_module_ids_.clear();
  const std::string classic_default = l10n_util::GetStringUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_SIDE_PANEL_DESCRIPTION);

  // Before prefs are initialized, falls back to built-in defaults.
  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(
                      ntp::kProductivityWidgetPresetId, /*edited=*/false,
                      "Google Calendar, Google Drive, and Chrome Launchpad")));

  // Initializing default prefs and switching between presets without layout
  // edits does not re-push `SetWidgetPresetDetails`.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(3);
  handler_->UpdateWidgetPlatformState();
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  // Resizing a widget in `productivity` marks it edited and re-pushes.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        handler_->SetWidgetSize(ntp_modules::kDriveModuleId,
                                WidgetSize::New(2, 1));
      }),
      ElementsAre(
          MatchesPresetSummary(ntp::kClassicWidgetPresetId, /*edited=*/false,
                               classic_default),
          MatchesPresetSummary(
              ntp::kProductivityWidgetPresetId, /*edited=*/true,
              EditedSidePanelDescription(
                  u"Google Calendar, Google Drive, and Chrome Launchpad"))));

  // Restoring the default size clears `edited` and re-pushes.
  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        handler_->SetWidgetSize(ntp_modules::kDriveModuleId,
                                WidgetSize::New(1, 1));
      }),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(
                      ntp::kProductivityWidgetPresetId, /*edited=*/false,
                      "Google Calendar, Google Drive, and Chrome Launchpad")));
}

TEST_F(WidgetPlatformPageHandlerTest,
       PresetDetailsEditedDetectionAndSidePanelDescriptionFormatting) {
  legacy_module_ids_.clear();
  const std::string classic_default = l10n_util::GetStringUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_SIDE_PANEL_DESCRIPTION);
  const std::u16string no_widgets = l10n_util::GetStringUTF16(
      IDS_NTP_WIDGET_PLATFORM_PRESET_EMPTY_SIDE_PANEL_DESCRIPTION);

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  ASSERT_EQ(CaptureUpdatePresetDetails().size(), 2u);

  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                      /*disabled=*/false);
      }),
      ElementsAre(
          MatchesPresetSummary(ntp::kClassicWidgetPresetId, /*edited=*/true,
                               EditedSidePanelDescription(u"Google Drive")),
          MatchesPresetSummary(
              ntp::kProductivityWidgetPresetId, /*edited=*/false,
              "Google Calendar, Google Drive, and Chrome Launchpad")));

  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        ntp::SetWidgetModulesDisabled(
            &prefs_, {ntp_modules::kTabGroupsModuleId}, /*disabled=*/false);
      }),
      ElementsAre(
          MatchesPresetSummary(
              ntp::kClassicWidgetPresetId, /*edited=*/true,
              EditedSidePanelDescription(u"Google Drive and Your tab groups")),
          MatchesPresetSummary(
              ntp::kProductivityWidgetPresetId, /*edited=*/false,
              "Google Calendar, Google Drive, and Chrome Launchpad")));

  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        handler_->SetWidgetPosition(ntp_modules::kTabGroupsModuleId,
                                    ntp_modules::kDriveModuleId);
      }),
      ElementsAre(
          MatchesPresetSummary(
              ntp::kClassicWidgetPresetId, /*edited=*/true,
              EditedSidePanelDescription(u"Your tab groups and Google Drive")),
          MatchesPresetSummary(
              ntp::kProductivityWidgetPresetId, /*edited=*/false,
              "Google Calendar, Google Drive, and Chrome Launchpad")));

  // Disabling all widgets on `classic` leaves disabled tombstones in the pref
  // but returns `classic` to unedited with its default description.
  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        ntp::SetWidgetModulesDisabled(
            &prefs_,
            {ntp_modules::kDriveModuleId, ntp_modules::kTabGroupsModuleId},
            /*disabled=*/true);
      }),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(
                      ntp::kProductivityWidgetPresetId, /*edited=*/false,
                      "Google Calendar, Google Drive, and Chrome Launchpad")));
  ASSERT_EQ(GetSavedPresetLayout(ntp::kClassicWidgetPresetId)->size(), 2u);

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        ntp::SetWidgetModulesDisabled(
            &prefs_,
            {ntp_modules::kGoogleCalendarModuleId, ntp_modules::kDriveModuleId,
             ntp_modules::kLaunchpadModuleId},
            /*disabled=*/true);
      }),
      ElementsAre(
          MatchesPresetSummary(ntp::kClassicWidgetPresetId, /*edited=*/false,
                               classic_default),
          MatchesPresetSummary(ntp::kProductivityWidgetPresetId,
                               /*edited=*/true,
                               EditedSidePanelDescription(no_widgets))));

  // An explicit empty `layout: []` for `productivity` does not fall back to the
  // built-in default.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kProductivityWidgetPresetId,
                      ntp::kProductivityWidgetPresetId, base::ListValue()));
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(
          MatchesPresetSummary(ntp::kClassicWidgetPresetId, /*edited=*/false,
                               classic_default),
          MatchesPresetSummary(ntp::kProductivityWidgetPresetId,
                               /*edited=*/true,
                               EditedSidePanelDescription(no_widgets))));
}

TEST_F(WidgetPlatformPageHandlerTest, PresetDetailsFiltersIneligibleModules) {
  legacy_module_ids_.clear();
  const std::string classic_default = l10n_util::GetStringUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_SIDE_PANEL_DESCRIPTION);
  const std::string no_widgets = l10n_util::GetStringUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_EMPTY_SIDE_PANEL_DESCRIPTION);

  // Managed-profile subset: `launchpad` is ineligible, so `productivity` only
  // lists Google Calendar and Google Drive.
  module_id_details_ = {
      ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId,
                          IDS_NTP_MODULES_GOOGLE_CALENDAR_TITLE),
      ntp::ModuleIdDetail(ntp_modules::kDriveModuleId,
                          IDS_NTP_MODULES_DRIVE_NAME),
  };
  CreateHandler();

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(ntp::kProductivityWidgetPresetId,
                                       /*edited=*/false,
                                       "Google Calendar and Google Drive")));

  // Reordering `drive` and moving it back restores `edited == false` even
  // though ineligible `launchpad` now sits between them in the pref.
  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        handler_->SetWidgetPosition(ntp_modules::kDriveModuleId,
                                    ntp_modules::kGoogleCalendarModuleId);
      }),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(
                      ntp::kProductivityWidgetPresetId, /*edited=*/true,
                      EditedSidePanelDescription(
                          u"Google Drive and Google Calendar"))));

  EXPECT_THAT(
      CaptureStateAndPresetDetailsPush([&] {
        handler_->SetWidgetPosition(ntp_modules::kDriveModuleId, std::nullopt);
      }),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(ntp::kProductivityWidgetPresetId,
                                       /*edited=*/false,
                                       "Google Calendar and Google Drive")));
  const base::ListValue* saved_productivity =
      GetSavedPresetLayout(ntp::kProductivityWidgetPresetId);
  ASSERT_TRUE(saved_productivity);
  ASSERT_EQ(saved_productivity->size(), 3u);
  EXPECT_EQ((*saved_productivity)[1].GetDict().FindStr(ntp::kWidgetIdKey),
            ntp_modules::kLaunchpadModuleId);

  // An enabled ineligible module in `classic` does not mark `classic` edited.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      base::ListValue().Append(MakeLayoutEntry(
                          ntp_modules::kOutlookCalendarModuleId, 1, 1, true))));
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(ntp::kProductivityWidgetPresetId,
                                       /*edited=*/false,
                                       "Google Calendar and Google Drive")));

  // With zero eligible modules (e.g. signed-out profile), unedited `classic`
  // keeps its copy and unedited `productivity` reports "No widgets".
  module_id_details_.clear();
  CreateHandler();
  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(MatchesPresetSummary(ntp::kClassicWidgetPresetId,
                                       /*edited=*/false, classic_default),
                  MatchesPresetSummary(ntp::kProductivityWidgetPresetId,
                                       /*edited=*/false, no_widgets)));
}

TEST_F(WidgetPlatformPageHandlerTest,
       PresetDetailsTracksInactiveEditedPresetsAndSyncsAcrossHandlers) {
  legacy_module_ids_.clear();
  const std::string classic_default = l10n_util::GetStringUTF8(
      IDS_NTP_WIDGET_PLATFORM_PRESET_CLASSIC_SIDE_PANEL_DESCRIPTION);

  testing::StrictMock<MockPage> second_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> second_remote;
  WidgetPlatformPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter());

  ASSERT_EQ(CaptureUpdatePresetDetails().size(), 2u);
  EXPECT_CALL(second_page, SetWidgetPresetDetails(_)).Times(1);
  second_handler.UpdatePresetDetails();
  second_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&second_page);

  // Activating `productivity` does not re-push unchanged preset details.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(second_page, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  mock_page_->FlushForTesting();
  second_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&second_page);

  std::vector<PresetDetailsPtr> first_presets;
  std::vector<PresetDetailsPtr> second_presets;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(second_page, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(*mock_page_, SetWidgetPresetDetails(_))
      .WillOnce([&](std::vector<PresetDetailsPtr> p) {
        first_presets = std::move(p);
      });
  EXPECT_CALL(second_page, SetWidgetPresetDetails(_))
      .WillOnce([&](std::vector<PresetDetailsPtr> p) {
        second_presets = std::move(p);
      });
  ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kLaunchpadModuleId},
                                /*disabled=*/true);
  mock_page_->FlushForTesting();
  second_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&second_page);

  const auto expected_after_first_edit = ElementsAre(
      MatchesPresetSummary(ntp::kClassicWidgetPresetId, /*edited=*/false,
                           classic_default),
      MatchesPresetSummary(
          ntp::kProductivityWidgetPresetId, /*edited=*/true,
          EditedSidePanelDescription(u"Google Calendar and Google Drive")));
  EXPECT_THAT(first_presets, expected_after_first_edit);
  EXPECT_THAT(second_presets, expected_after_first_edit);

  // Switching to `classic` keeps inactive `productivity` marked edited without
  // sending a redundant preset-details push.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(second_page, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId, false);
  mock_page_->FlushForTesting();
  second_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&second_page);

  EXPECT_THAT(CaptureUpdatePresetDetails(), expected_after_first_edit);

  // Mutating inactive `productivity` in prefs re-pushes to both handlers.
  base::DictValue updated_root = presets_pref().Clone();
  updated_root.EnsureDict(ntp::kWidgetPlatformPresetsKey)
      ->EnsureDict(ntp::kProductivityWidgetPresetId)
      ->Set(ntp::kWidgetPresetLayoutKey,
            base::ListValue().Append(MakeLayoutEntry(
                ntp_modules::kGoogleCalendarModuleId, 1, 1, true)));

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(second_page, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(*mock_page_, SetWidgetPresetDetails(_))
      .WillOnce([&](std::vector<PresetDetailsPtr> p) {
        first_presets = std::move(p);
      });
  EXPECT_CALL(second_page, SetWidgetPresetDetails(_))
      .WillOnce([&](std::vector<PresetDetailsPtr> p) {
        second_presets = std::move(p);
      });
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, std::move(updated_root));
  mock_page_->FlushForTesting();
  second_page.FlushForTesting();

  const auto expected_after_inactive_edit = ElementsAre(
      MatchesPresetSummary(ntp::kClassicWidgetPresetId, /*edited=*/false,
                           classic_default),
      MatchesPresetSummary(ntp::kProductivityWidgetPresetId, /*edited=*/true,
                           EditedSidePanelDescription(u"Google Calendar")));
  EXPECT_THAT(first_presets, expected_after_inactive_edit);
  EXPECT_THAT(second_presets, expected_after_inactive_edit);
}

TEST_F(WidgetPlatformPageHandlerTest,
       PresetDetailsMarksLegacySeededClassicEdited) {
  legacy_module_ids_ = {
      ntp_modules::kGoogleCalendarModuleId,
      ntp_modules::kDriveModuleId,
  };

  ASSERT_TRUE(CaptureUpdateState());
  EXPECT_THAT(
      CaptureUpdatePresetDetails(),
      ElementsAre(
          MatchesPresetSummary(
              ntp::kClassicWidgetPresetId, /*edited=*/true,
              EditedSidePanelDescription(u"Google Calendar and Google Drive")),
          MatchesPresetSummary(
              ntp::kProductivityWidgetPresetId, /*edited=*/false,
              "Google Calendar, Google Drive, and Chrome Launchpad")));
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 1);
}

TEST_F(WidgetPlatformPageHandlerTest,
       ResetWidgetPresetRestoresLegacySeededClassicAndSyncs) {
  WidgetPlatformStatePtr initial_state = CaptureUpdateState();
  ASSERT_TRUE(initial_state);
  ASSERT_EQ(initial_state->active_preset_id, ntp::kClassicWidgetPresetId);
  ASSERT_FALSE(initial_state->previewing);
  ASSERT_EQ(initial_state->layout.size(), 4u);
  ASSERT_EQ(legacy_module_ids_getter_call_count_, 1);
  const base::ListValue initial_productivity =
      GetSavedPresetLayout(ntp::kProductivityWidgetPresetId)->Clone();

  testing::StrictMock<MockPage> second_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> second_remote;
  WidgetPlatformPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter());

  WidgetPlatformStatePtr reset_state;
  WidgetPlatformStatePtr second_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { reset_state = std::move(s); });
  EXPECT_CALL(second_page, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { second_state = std::move(s); });
  handler_->ResetWidgetPreset(ntp::kClassicWidgetPresetId);
  mock_page_->FlushForTesting();
  second_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&second_page);

  ASSERT_TRUE(reset_state);
  EXPECT_EQ(reset_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(reset_state->previewing);
  EXPECT_THAT(reset_state->layout, IsEmpty());
  ASSERT_TRUE(second_state);
  EXPECT_EQ(second_state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_FALSE(second_state->previewing);
  EXPECT_THAT(second_state->layout, IsEmpty());
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 1);

  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  EXPECT_TRUE(saved_classic->empty());
  EXPECT_EQ(*GetSavedPresetLayout(ntp::kProductivityWidgetPresetId),
            initial_productivity);

  // Repeating the reset when already at the built-in default is a no-op.
  const base::DictValue after_reset = presets_pref().Clone();
  handler_->ResetWidgetPreset(ntp::kClassicWidgetPresetId);
  mock_page_->FlushForTesting();
  second_page.FlushForTesting();
  EXPECT_EQ(presets_pref(), after_reset);
}

TEST_F(WidgetPlatformPageHandlerTest,
       ResetWidgetPresetRestoresActiveAndInactiveEditedPresets) {
  ASSERT_TRUE(CaptureUpdateState());
  ASSERT_TRUE(CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kDriveModuleId},
                                  /*disabled=*/true);
  }));

  ASSERT_TRUE(CapturePush([&] {
    handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId, false);
  }));
  ASSERT_TRUE(CapturePush([&] {
    handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 1));
  }));
  ASSERT_TRUE(CapturePush([&] {
    handler_->SetWidgetPosition(ntp_modules::kDriveModuleId,
                                ntp_modules::kGoogleCalendarModuleId);
  }));
  ASSERT_TRUE(CapturePush([&] {
    ntp::SetWidgetModulesDisabled(&prefs_, {ntp_modules::kLaunchpadModuleId},
                                  /*disabled=*/true);
  }));
  const base::ListValue edited_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId)->Clone();

  // Resetting active `productivity` restores its default widgets, order, and
  // sizes without altering `classic`, `active_preset_id`, or `previewing`.
  WidgetPlatformStatePtr productivity_reset_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) {
        productivity_reset_state = std::move(s);
      });
  handler_->ResetWidgetPreset(ntp::kProductivityWidgetPresetId);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(productivity_reset_state);
  EXPECT_EQ(productivity_reset_state->active_preset_id,
            ntp::kProductivityWidgetPresetId);
  EXPECT_FALSE(productivity_reset_state->previewing);
  EXPECT_THAT(
      productivity_reset_state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 2, 1, true)));
  EXPECT_EQ(*GetSavedPresetLayout(ntp::kClassicWidgetPresetId), edited_classic);

  // Resetting inactive `classic` clears its layout without switching
  // `active_preset_id` or altering `productivity`.
  WidgetPlatformStatePtr classic_reset_state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) {
        classic_reset_state = std::move(s);
      });
  handler_->ResetWidgetPreset(ntp::kClassicWidgetPresetId);
  mock_page_->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(classic_reset_state);
  EXPECT_EQ(classic_reset_state->active_preset_id,
            ntp::kProductivityWidgetPresetId);
  EXPECT_FALSE(classic_reset_state->previewing);
  EXPECT_THAT(
      classic_reset_state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 2, 1, true)));
  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  EXPECT_TRUE(saved_classic->empty());
}

TEST_F(WidgetPlatformPageHandlerTest,
       ResetWidgetPresetIgnoresUnknownIdAndWritesOnlyTargetWhenEmpty) {
  handler_->ResetWidgetPreset("unknown");
  handler_->ResetWidgetPreset("");
  mock_page_->FlushForTesting();
  EXPECT_TRUE(presets_pref().empty());

  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->ResetWidgetPreset(ntp::kClassicWidgetPresetId);
  mock_page_->FlushForTesting();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, std::nullopt);
  EXPECT_TRUE(state->previewing);
  EXPECT_THAT(state->layout, IsEmpty());
  EXPECT_EQ(legacy_module_ids_getter_call_count_, 0);
  EXPECT_FALSE(presets_pref().contains(ntp::kWidgetPlatformActivePresetIdKey));
  EXPECT_FALSE(presets_pref().contains(ntp::kWidgetPlatformPreviewingKey));
  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  EXPECT_TRUE(saved_classic->empty());
  EXPECT_EQ(GetSavedPresetLayout(ntp::kProductivityWidgetPresetId), nullptr);
}

TEST_F(WidgetPlatformPageHandlerTest, IsEligibleForWidgetPresetsIPH) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);
  {
    base::ListValue layout;
    layout.Append(MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId));
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kClassicWidgetPresetId,
                        ntp::kClassicWidgetPresetId, std::move(layout)));
  }

  // Eligible baseline: enabled eligible widget on `classic`, no prior banner
  // impressions, Focus Mode off.
  EXPECT_TRUE(ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));

  // Focus Mode suppresses the IPH.
  prefs_.SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);
  EXPECT_FALSE(ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));
  prefs_.SetBoolean(ntp_prefs::kNtpFocusModeEnabled, false);

  // Prior onboarding banner impression suppresses the IPH.
  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount, 1);
  EXPECT_FALSE(ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));
  prefs_.SetInteger(ntp_prefs::kNtpWidgetOnboardingImpressionCount, 0);

  // Managed enterprise policy disabling widget platform suppresses the IPH.
  prefs_.SetManagedPref(prefs::kNtpModulesVisible, base::Value(false));
  EXPECT_FALSE(ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));
  prefs_.RemoveManagedPref(prefs::kNtpModulesVisible);

  // Uninitialized presets dict suppresses the IPH.
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets, base::DictValue());
  EXPECT_FALSE(ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));

  // Non-`classic` active preset suppresses the IPH.
  {
    base::ListValue layout;
    layout.Append(MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId));
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kProductivityWidgetPresetId,
                        ntp::kProductivityWidgetPresetId, std::move(layout)));
    EXPECT_FALSE(
        ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));
  }

  // Disabled or ineligible widgets do not satisfy widget eligibility.
  {
    base::ListValue layout;
    layout.Append(MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1,
                                  /*enabled=*/false));
    layout.Append(MakeLayoutEntry("ineligible_legacy_module"));
    prefs_.SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        MakePresetsPref(ntp::kClassicWidgetPresetId,
                        ntp::kClassicWidgetPresetId, std::move(layout)));
    EXPECT_FALSE(
        ntp::IsEligibleForWidgetPresetsIPH(&prefs_, module_id_details_));
  }
}

TEST_F(WidgetPlatformPageHandlerTest,
       OnActivePresetChangedCallbackRunsOnlyOnActivePresetChangeViaHandler) {
  int change_count = 0;
  testing::StrictMock<MockPage> observed_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> observed_remote;
  WidgetPlatformPageHandler observed_handler(
      observed_remote.BindNewPipeAndPassReceiver(),
      observed_page.BindAndGetRemote(), &prefs_, module_id_details_,
      MakeLegacyModuleIdsGetter(), /*end_preview_on_update=*/false,
      base::BindRepeating([](int* count) { ++(*count); }, &change_count));

  // Invalid preset IDs are ignored and do not run the callback.
  observed_handler.SetActiveWidgetPreset("unknown", /*previewing=*/false);
  mock_page_->FlushForTesting();
  observed_page.FlushForTesting();
  EXPECT_EQ(change_count, 0);

  // Initializing `classic` via `UpdateWidgetPlatformState()` does not run the
  // callback.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(observed_page, SetWidgetPlatformState(_)).Times(1);
  observed_handler.UpdateWidgetPlatformState();
  mock_page_->FlushForTesting();
  observed_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&observed_page);
  EXPECT_EQ(change_count, 0);

  // Selecting the already-active preset with the same `previewing` flag is a
  // no-op.
  observed_handler.SetActiveWidgetPreset(ntp::kClassicWidgetPresetId,
                                         /*previewing=*/false);
  mock_page_->FlushForTesting();
  observed_page.FlushForTesting();
  EXPECT_EQ(change_count, 0);

  // Toggling `previewing` without changing the active preset updates the pref
  // but does not run the callback.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(observed_page, SetWidgetPlatformState(_)).Times(1);
  observed_handler.SetActiveWidgetPreset(ntp::kClassicWidgetPresetId,
                                         /*previewing=*/true);
  mock_page_->FlushForTesting();
  observed_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&observed_page);
  EXPECT_EQ(change_count, 0);

  // Switching to a different preset through this handler runs the callback.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(observed_page, SetWidgetPlatformState(_)).Times(1);
  observed_handler.SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId,
                                         /*previewing=*/false);
  mock_page_->FlushForTesting();
  observed_page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());
  testing::Mock::VerifyAndClearExpectations(&observed_page);
  EXPECT_EQ(change_count, 1);

  // Switching the active preset through another handler does not run this
  // handler's callback.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  EXPECT_CALL(observed_page, SetWidgetPlatformState(_)).Times(1);
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId,
                                  /*previewing=*/false);
  mock_page_->FlushForTesting();
  observed_page.FlushForTesting();
  EXPECT_EQ(change_count, 1);
}

}  // namespace
