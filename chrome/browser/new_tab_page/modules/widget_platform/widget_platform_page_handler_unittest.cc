// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search/ntp_features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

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

class MockPage : public ntp::widget_platform::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<ntp::widget_platform::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  MOCK_METHOD(void,
              SetWidgetPlatformState,
              (WidgetPlatformStatePtr state),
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
    prefs_.registry()->RegisterDictionaryPref(
        ntp_prefs::kNtpWidgetPlatformPresets);
    prefs_.registry()->RegisterBooleanPref(ntp_prefs::kNtpFocusModeEnabled,
                                           false);
    module_id_details_ = {
        ntp::ModuleIdDetail(ntp_modules::kGoogleCalendarModuleId, 0),
        ntp::ModuleIdDetail(ntp_modules::kDriveModuleId, 0),
        ntp::ModuleIdDetail(ntp_modules::kMostRelevantTabResumptionModuleId, 0),
        ntp::ModuleIdDetail(ntp_modules::kTabGroupsModuleId, 0),
        ntp::ModuleIdDetail(ntp_modules::kLaunchpadModuleId, 0),
    };
    CreateHandler();
  }

  void CreateHandler() {
    handler_.reset();
    handler_receiver_.reset();
    mock_page_ = std::make_unique<testing::StrictMock<MockPage>>();
    handler_ = std::make_unique<WidgetPlatformPageHandler>(
        handler_receiver_.BindNewPipeAndPassReceiver(),
        mock_page_->BindAndGetRemote(), &prefs_, module_id_details_);
  }

  WidgetPlatformStatePtr CaptureUpdateState() {
    WidgetPlatformStatePtr state;
    EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
        .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
    handler_->UpdateWidgetPlatformState();
    task_environment_.RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(mock_page_.get());
    return state;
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

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  std::vector<ntp::ModuleIdDetail> module_id_details_;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> handler_receiver_;
  std::unique_ptr<testing::StrictMock<MockPage>> mock_page_;
  std::unique_ptr<WidgetPlatformPageHandler> handler_;
};

TEST_F(WidgetPlatformPageHandlerTest,
       UpdateInitializesBuiltInPresetsOnceWithUnsetActivePreset) {
  // First call initializes built-in presets (`presets.classic.layout` to `[]`
  // and `presets.productivity.layout` to its default enabled widgets) while
  // leaving `active_preset_id` unset for onboarding, and sends exactly ONE
  // push.
  WidgetPlatformStatePtr state = CaptureUpdateState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, std::nullopt);
  EXPECT_THAT(state->presets, ElementsAre(ntp::kClassicWidgetPresetId,
                                          ntp::kProductivityWidgetPresetId));
  EXPECT_THAT(state->layout, IsEmpty());

  const base::DictValue& root =
      prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  EXPECT_EQ(root.FindString(ntp::kWidgetPlatformActivePresetIdKey), nullptr);
  const base::ListValue* saved_classic =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved_classic);
  EXPECT_TRUE(saved_classic->empty());

  const base::ListValue* saved_productivity =
      GetSavedPresetLayout(ntp::kProductivityWidgetPresetId);
  ASSERT_TRUE(saved_productivity);
  ASSERT_EQ(saved_productivity->size(), 3u);
  EXPECT_EQ((*saved_productivity)[0].GetDict(),
            MakeLayoutEntry(ntp_modules::kGoogleCalendarModuleId, 1, 1, true));
  EXPECT_EQ((*saved_productivity)[1].GetDict(),
            MakeLayoutEntry(ntp_modules::kDriveModuleId, 1, 1, true));
  EXPECT_EQ((*saved_productivity)[2].GetDict(),
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 1, 1, true));

  // Subsequent calls also send exactly one push without duplicating writes.
  WidgetPlatformStatePtr second_state = CaptureUpdateState();
  ASSERT_TRUE(second_state);
  EXPECT_EQ(second_state->active_preset_id, std::nullopt);
  EXPECT_THAT(second_state->presets,
              ElementsAre(ntp::kClassicWidgetPresetId,
                          ntp::kProductivityWidgetPresetId));
}

TEST_F(WidgetPlatformPageHandlerTest, OmitsLayoutWhenActivePresetIsUnset) {
  base::ListValue stored;
  stored.Append(MakeLayoutEntry(ntp_modules::kDriveModuleId, 2, 1, true));
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  prefs_.SetDict(ntp_prefs::kNtpWidgetPlatformPresets,
                 MakePresetsPref(std::nullopt, ntp::kClassicWidgetPresetId,
                                 std::move(stored)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  // While `active_preset_id` is unset, `layout` is omitted (empty) so the UI
  // renders onboarding instead of widgets.
  WidgetPlatformStatePtr onboarding_state = CaptureUpdateState();
  ASSERT_TRUE(onboarding_state);
  EXPECT_EQ(onboarding_state->active_preset_id, std::nullopt);
  EXPECT_THAT(onboarding_state->presets,
              ElementsAre(ntp::kClassicWidgetPresetId,
                          ntp::kProductivityWidgetPresetId));
  EXPECT_THAT(onboarding_state->layout, IsEmpty());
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
  EXPECT_THAT(state->presets, ElementsAre(ntp::kClassicWidgetPresetId,
                                          ntp::kProductivityWidgetPresetId));
}

TEST_F(WidgetPlatformPageHandlerTest, SetActiveWidgetPreset) {
  // Invalid/unknown preset IDs are ignored and leave pref empty.
  handler_->SetActiveWidgetPreset("unknown_preset");
  handler_->SetActiveWidgetPreset("");
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(prefs_.GetDict(ntp_prefs::kNtpWidgetPlatformPresets).empty());

  // Selecting `classic` when unset writes `active_preset_id` and initializes
  // `presets.classic.layout`, triggering a push.
  WidgetPlatformStatePtr state;
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  const base::ListValue* saved =
      GetSavedPresetLayout(ntp::kClassicWidgetPresetId);
  ASSERT_TRUE(saved);
  EXPECT_TRUE(saved->empty());

  // Repeating the same preset is a no-op (no pref update or push).
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId);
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
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId);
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
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_THAT(state->presets, ElementsAre(ntp::kClassicWidgetPresetId,
                                          ntp::kProductivityWidgetPresetId));
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 1, 1, true)));

  // Editing `productivity`, switching to `classic`, and switching back
  // preserves each preset's layout independently.
  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_)).Times(1);
  handler_->SetWidgetSize(ntp_modules::kDriveModuleId, WidgetSize::New(2, 1));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kClassicWidgetPresetId);
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kClassicWidgetPresetId);
  EXPECT_THAT(state->layout, IsEmpty());

  EXPECT_CALL(*mock_page_, SetWidgetPlatformState(_))
      .WillOnce([&](WidgetPlatformStatePtr s) { state = std::move(s); });
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId);
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->active_preset_id, ntp::kProductivityWidgetPresetId);
  EXPECT_THAT(
      state->layout,
      ElementsAre(
          MatchesLayoutItem(ntp_modules::kGoogleCalendarModuleId, 1, 1, true),
          MatchesLayoutItem(ntp_modules::kDriveModuleId, 2, 1, true),
          MatchesLayoutItem(ntp_modules::kLaunchpadModuleId, 1, 1, true)));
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
  handler_->SetActiveWidgetPreset(ntp::kProductivityWidgetPresetId);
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
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 1, 1, true));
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
  EXPECT_THAT(state->presets, ElementsAre(ntp::kClassicWidgetPresetId,
                                          ntp::kProductivityWidgetPresetId));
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
            MakeLayoutEntry(ntp_modules::kLaunchpadModuleId, 1, 1, true));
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
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(stored)));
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
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(stored)));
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
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(stored)));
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
  prefs_.SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      MakePresetsPref(ntp::kClassicWidgetPresetId, ntp::kClassicWidgetPresetId,
                      std::move(stored)));
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(mock_page_.get());

  testing::StrictMock<MockPage> second_page;
  mojo::Remote<ntp::widget_platform::mojom::PageHandler> second_remote;
  WidgetPlatformPageHandler second_handler(
      second_remote.BindNewPipeAndPassReceiver(),
      second_page.BindAndGetRemote(), &prefs_, module_id_details_);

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

}  // namespace
