// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/other_device_tabs_sub_menu_model.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_invalidations_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder_test_helper.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/common/pref_names.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/pref_names.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/engine/commit_and_get_updates_types.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/engine/sync_protocol_error.h"
#include "components/sync/engine/sync_status.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/protocol/data_type_state.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/session_specifics.pb.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/mock_commit_queue.h"
#include "components/sync/test/mock_sync_invalidations_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_store.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_storage_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/models/menu_model_delegate.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/command_line.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

using remote_tabs_menu_util::OtherDeviceTabsMenuState;
using ::testing::ElementsAre;

namespace {

class MockMenuModelDelegate : public ui::MenuModelDelegate {
 public:
  MOCK_METHOD(void, OnIconChanged, (int command_id), (override));
  MOCK_METHOD(void, OnMenuStructureChanged, (), (override));
};

struct ModelData {
  ui::MenuModel::ItemType type;
  bool enabled;
};

void VerifyModel(const ui::MenuModel& model, base::span<const ModelData> data) {
  ASSERT_EQ(data.size(), model.GetItemCount());
  for (size_t i = 0; i < data.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_EQ(data[i].type, model.GetTypeAt(i));
    EXPECT_EQ(data[i].enabled, model.IsEnabledAt(i));
  }
}

// Title given to tab `tab_index` of device `device_index` by
// `RegisterDevices()`.
std::u16string TabTitle(size_t device_index, size_t tab_index) {
  return u"D" + base::NumberToString16(device_index) + u" Tab " +
         base::NumberToString16(tab_index + 1);
}

// Returns the labels of the items in `[begin, end)` of `model`.
std::vector<std::u16string> LabelsInRange(const ui::MenuModel& model,
                                          size_t begin,
                                          size_t end) {
  std::vector<std::u16string> labels;
  for (size_t i = begin; i < end; ++i) {
    labels.push_back(model.GetLabelAt(i));
  }
  return labels;
}

std::unique_ptr<AppMenuModel> CreateAppMenuModel(
    BrowserWindowInterface* target_browser) {
  auto app_menu_model = std::make_unique<AppMenuModel>(nullptr, target_browser);
  app_menu_model->Init();
  return app_menu_model;
}

[[nodiscard]] testing::AssertionResult VerifyAppMenuRowVisible(
    BrowserWindowInterface* target_browser,
    bool expected_visible) {
  std::unique_ptr<AppMenuModel> app_menu_model =
      CreateAppMenuModel(target_browser);
  const bool is_present =
      app_menu_model
          ->GetIndexOfCommandId(AppMenuModel::kOtherDeviceTabsMenuPlaceholder)
          .has_value();
  const bool is_enabled = app_menu_model->IsCommandIdEnabled(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  if (is_present != expected_visible || is_enabled != expected_visible) {
    return testing::AssertionFailure()
           << "is_present=" << is_present << ", is_enabled=" << is_enabled
           << ", expected=" << expected_visible;
  }
  return testing::AssertionSuccess();
}

class TestMenuModelDelegate : public ui::MenuModelDelegate {
 public:
  explicit TestMenuModelDelegate(ui::MenuModel* model) : model_(model) {
    model_->SetMenuModelDelegate(this);
  }
  TestMenuModelDelegate(const TestMenuModelDelegate&) = delete;
  TestMenuModelDelegate& operator=(const TestMenuModelDelegate&) = delete;
  ~TestMenuModelDelegate() override { model_->SetMenuModelDelegate(nullptr); }

  void OnIconChanged(int command_id) override {}
  void OnMenuStructureChanged() override { ++structure_changes_; }

  int structure_changes() const { return structure_changes_; }

 private:
  const raw_ptr<ui::MenuModel> model_;
  int structure_changes_ = 0;
};

class OtherDeviceTabsSubMenuModelTest : public InProcessBrowserTest {
 public:
  OtherDeviceTabsSubMenuModelTest()
      : OtherDeviceTabsSubMenuModelTest(/*enable_feature=*/true) {}

  // InProcessBrowserTest:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    InProcessBrowserTest::SetUpBrowserContextKeyedServices(context);
    SyncInvalidationsServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<syncer::MockSyncInvalidationsService>>();
            }));
    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::FakeDeviceInfoSyncService>();
            }));
  }

  // Starts session sync so that OpenTabsUIDelegate becomes available.
  void StartSessionSync() {
    auto* session_sync_service =
        SessionSyncServiceFactory::GetForProfile(browser()->GetProfile());

    syncer::DataTypeActivationRequest activation_request;
    activation_request.cache_guid = "test_cache_guid";
    activation_request.error_handler = base::DoNothing();

    std::unique_ptr<syncer::DataTypeActivationResponse> activation_response;
    base::RunLoop loop;
    session_sync_service->GetControllerDelegate()->OnSyncStarting(
        activation_request,
        base::BindLambdaForTesting(
            [&](std::unique_ptr<syncer::DataTypeActivationResponse> response) {
              activation_response = std::move(response);
              loop.Quit();
            }));
    loop.Run();
    ASSERT_NE(nullptr, activation_response);
    ASSERT_NE(nullptr, activation_response->type_processor);
    sync_processor_ = std::move(activation_response->type_processor);
    // ClientTagBasedDataTypeProcessor requires connecting before other
    // interactions with the worker happen.
    sync_processor_->ConnectSync(
        std::make_unique<testing::NiceMock<syncer::MockCommitQueue>>());
  }

  // Completes initial session sync with no foreign sessions so
  // `GetOpenTabsUIDelegate()` becomes non-null.
  void CompleteInitialSessionSync() {
    SendSessionSpecifics({}, base::Time::Now());
  }

  syncer::FakeDeviceInfoTracker* device_info_tracker() {
    return static_cast<syncer::FakeDeviceInfoSyncService*>(
               DeviceInfoSyncServiceFactory::GetForProfile(
                   browser()->GetProfile()))
        ->GetDeviceInfoTracker();
  }

  std::unique_ptr<syncer::DeviceInfo> BuildDeviceInfo(
      const std::string& guid,
      const std::string& client_name,
      base::Time last_updated,
      bool has_sessions,
      const std::string& user_agent = "Chrome macOS") {
    return syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kLinux)
        .WithGuid(guid)
        .WithClientName(client_name)
        .WithLastUpdatedTimestamp(last_updated)
        .WithSyncUserAgent(user_agent)
        .WithInterestedDataTypes(
            has_sessions
                ? syncer::DataTypeSet({syncer::DEVICE_INFO, syncer::SESSIONS})
                : syncer::DataTypeSet({syncer::DEVICE_INFO}))
        .Build();
  }

  void SignIn() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager, "test@gmail.com", signin::ConsentLevel::kSignin);
    // The history sync opt-in flow needs extended account info.
    signin::UpdateAccountInfoForAccount(
        identity_manager, signin::WithGeneratedUserInfo(account_info, "Test"));
  }

  void SetTabSyncSelected(bool selected) {
    SyncServiceFactory::GetForProfile(browser()->GetProfile())
        ->GetUserSettings()
        ->SetSelectedType(syncer::UserSelectableType::kTabs, selected);
  }

  void SetHistorySyncSelected(bool selected) {
    SyncServiceFactory::GetForProfile(browser()->GetProfile())
        ->GetUserSettings()
        ->SetSelectedType(syncer::UserSelectableType::kHistory, selected);
  }

  // Signs in, turns history and tab sync on and starts session sync: the
  // preconditions for the submenu to list devices.
  void SetUpSignedInWithTabSync() {
    SignIn();
    SetTabSyncSelected(true);
    SetHistorySyncSelected(true);
    StartSessionSync();
  }

  // Returns the New badge storage, with the profile moved past the new-profile
  // grace period that suppresses New badges.
  user_education::UserEducationStorageService& GetNewBadgeStorage() {
    auto& storage = UserEducationServiceFactory::GetForBrowserContext(
                        browser()->GetProfile())
                        ->user_education_storage_service();
    storage.set_profile_creation_time_for_testing(base::Time::Now() -
                                                  base::Days(30));
    return storage;
  }

  // Registers one more session (device) per entry of `num_tabs_per_device`,
  // each with one window holding that many tabs. Tab `t` of device `s` is
  // titled `TabTitle(s, t)`. Timestamps are explicit so that, within a call,
  // *later* devices and lower tab indices are strictly more recent; the last
  // registered device is therefore expected first in the menu.
  void RegisterDevices(const std::vector<int>& num_tabs_per_device) {
    const base::Time now = base::Time::Now();
    const size_t num_devices = num_tabs_per_device.size();
    const size_t first_device = recent_tabs_builder_.GetSessionCount();
    bool all_devices_have_tabs = true;
    for (size_t i = 0; i < num_devices; ++i) {
      const size_t s = first_device + i;
      recent_tabs_builder_.AddSession();
      recent_tabs_builder_.AddWindow(s);
      all_devices_have_tabs &= num_tabs_per_device[i] > 0;
      for (int t = 0; t < num_tabs_per_device[i]; ++t) {
        // Offset by at least 1 minute so a 0-tab device (whose export timestamp
        // is `base::Time::Now()`) is strictly more recent than tabbed devices.
        recent_tabs_builder_.AddTabWithInfo(
            s, 0, now - base::Minutes(100 * (num_devices - 1 - i) + t + 1),
            TabTitle(s, t));
      }
    }
    recent_tabs_builder_.ExportToSessionSync(sync_processor_.get());
    // A session without tabs is not "presentable" and never comes back from
    // GetAllForeignSessions(), which VerifyExport() would flag.
    if (all_devices_have_tabs) {
      recent_tabs_builder_.VerifyExport(
          SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
              ->GetOpenTabsUIDelegate());
    }
  }

  // Registers a single-window, single-tab foreign session with an explicit URL
  // (e.g., a non-syncable URL like `chrome://newtab`). Can also be called on an
  // existing `session_tag` to open a tab on it.
  void RegisterDeviceWithTabUrl(const std::string& session_tag,
                                const std::string& session_name,
                                const std::string& url,
                                const std::string& tab_title = "New Tab",
                                base::Time timestamp = base::Time::Now()) {
    sync_pb::SessionSpecifics header_specifics =
        BuildSessionHeaderSpecifics(session_tag, session_name);
    sync_pb::SessionWindow* window =
        header_specifics.mutable_header()->add_window();
    window->set_window_id(1);
    window->set_selected_tab_index(0);
    window->set_browser_type(sync_pb::SyncEnums_BrowserType_TYPE_TABBED);
    window->add_tab(2);

    sync_pb::SessionSpecifics tab_specifics;
    tab_specifics.set_session_tag(session_tag);
    tab_specifics.set_tab_node_id(1);
    sync_pb::SessionTab* tab = tab_specifics.mutable_tab();
    tab->set_window_id(1);
    tab->set_tab_id(2);
    tab->set_current_navigation_index(0);
    sync_pb::TabNavigation* navigation = tab->add_navigation();
    navigation->set_virtual_url(url);
    navigation->set_title(tab_title);
    navigation->set_page_transition(sync_pb::SyncEnums_PageTransition_TYPED);

    SendSessionSpecifics({tab_specifics, header_specifics}, timestamp);
  }

  // Registers a foreign session with no windows or tabs, or clears all windows
  // and tabs from an existing `session_tag`.
  void RegisterEmptyDevice(const std::string& session_tag,
                           const std::string& session_name,
                           base::Time timestamp = base::Time::Now()) {
    SendSessionSpecifics(
        {BuildSessionHeaderSpecifics(session_tag, session_name)}, timestamp);
  }

  // The device label shown for the device registered at `device_index`.
  std::u16string DeviceName(size_t device_index) {
    // Mirrors RecentTabsBuilderTestHelper's session naming.
    return u"session_name" +
           base::NumberToString16(
               recent_tabs_builder_.GetSessionID(device_index).id());
  }

  // The session tag used by RecentTabsBuilderTestHelper for `device_index`.
  std::string SessionTag(size_t device_index) {
    return "session_tag" +
           base::NumberToString(
               recent_tabs_builder_.GetSessionID(device_index).id());
  }

  // Deletes the device registered at `device_index` from session sync.
  void DeleteDevice(size_t device_index) {
    SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
        ->GetOpenTabsUIDelegate()
        ->DeleteForeignSession(SessionTag(device_index));
  }

  // Sets the visibility of `session_tag` in session sync prefs.
  void SetDeviceVisibility(std::string_view session_tag,
                           sync_sessions::SessionVisibility visibility) {
    sync_sessions::SessionSyncPrefs(browser()->GetProfile()->GetPrefs())
        .SetSessionVisibility(session_tag, visibility);
  }

  std::unique_ptr<OtherDeviceTabsSubMenuModel> CreateModel() {
    return std::make_unique<OtherDeviceTabsSubMenuModel>(browser(),
                                                         base::DoNothing());
  }

  // Verifies the menu state, app menu row visibility, and submenu contents for
  // `kHidden` (empty) and `kAllDevicesHidden` ("No devices listed" header and
  // "Manage device tabs visibility" command).
  [[nodiscard]] testing::AssertionResult VerifyMenuState(
      OtherDeviceTabsMenuState expected_state) {
    const OtherDeviceTabsMenuState actual_state =
        remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
            browser()->GetProfile());
    if (actual_state != expected_state) {
      return testing::AssertionFailure()
             << "Menu state mismatch: expected "
             << static_cast<int>(expected_state) << ", got "
             << static_cast<int>(actual_state);
    }
    const bool expected_visible =
        expected_state != OtherDeviceTabsMenuState::kHidden;
    if (testing::AssertionResult row_result =
            VerifyAppMenuRowVisible(browser(), expected_visible);
        !row_result) {
      return row_result;
    }
    if (expected_state == OtherDeviceTabsMenuState::kHidden) {
      const size_t item_count = CreateModel()->GetItemCount();
      if (item_count != 0u) {
        return testing::AssertionFailure()
               << "Expected empty model when hidden, got " << item_count
               << " items";
      }
    } else if (expected_state == OtherDeviceTabsMenuState::kAllDevicesHidden) {
      std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
      if (model->GetItemCount() != 2u) {
        return testing::AssertionFailure()
               << "Expected 2 items when all devices are hidden, got "
               << model->GetItemCount();
      }
      const std::u16string expected_header =
          l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_NO_DEVICES_LISTED);
      if (model->GetTypeAt(0) != ui::MenuModel::TYPE_TITLE ||
          model->IsEnabledAt(0) || model->GetLabelAt(0) != expected_header) {
        return testing::AssertionFailure()
               << "Unexpected header item at index 0: type="
               << static_cast<int>(model->GetTypeAt(0))
               << ", enabled=" << model->IsEnabledAt(0)
               << ", label=" << testing::PrintToString(model->GetLabelAt(0));
      }
      const std::u16string expected_manage =
          l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY);
      if (model->GetTypeAt(1) != ui::MenuModel::TYPE_COMMAND ||
          !model->IsEnabledAt(1) ||
          model->GetCommandIdAt(1) != IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY ||
          model->GetLabelAt(1) != expected_manage ||
          model->GetIconAt(1).IsEmpty()) {
        return testing::AssertionFailure()
               << "Unexpected manage visibility item at index 1: type="
               << static_cast<int>(model->GetTypeAt(1))
               << ", enabled=" << model->IsEnabledAt(1)
               << ", command_id=" << model->GetCommandIdAt(1)
               << ", label=" << testing::PrintToString(model->GetLabelAt(1))
               << ", icon_empty=" << model->GetIconAt(1).IsEmpty();
      }
    }
    return testing::AssertionSuccess();
  }

  void ExpectZeroOtherDevicesModel(const ui::MenuModel& model) {
    std::vector<ModelData> expected_items = {
        {ui::MenuModel::TYPE_TITLE, false}};
    std::vector<std::u16string> expected_labels = {l10n_util::GetStringUTF16(
        IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE)};
    if (switches::IsCrossDeviceSigninFromDesktopEnabled()) {
      expected_items.push_back({ui::MenuModel::TYPE_COMMAND, true});
      expected_labels.push_back(
          l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE));
    }
    VerifyModel(model, expected_items);
    EXPECT_THAT(LabelsInRange(model, 0, model.GetItemCount()),
                testing::ElementsAreArray(expected_labels));
  }

 protected:
  explicit OtherDeviceTabsSubMenuModelTest(
      bool enable_feature,
      bool enable_cross_device_signin = true) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    feature_list_.InitWithFeatureStates(
        {{syncer::kCrossDeviceTabsInAppMenu, enable_feature},
         {switches::kCrossDeviceSigninFromDesktop,
          enable_cross_device_signin}});
#else
    feature_list_.InitWithFeatureState(syncer::kCrossDeviceTabsInAppMenu,
                                       enable_feature);
#endif
  }

  sync_pb::SessionSpecifics BuildSessionHeaderSpecifics(
      const std::string& session_tag,
      const std::string& session_name) {
    sync_pb::SessionSpecifics header_specifics;
    header_specifics.set_session_tag(session_tag);
    sync_pb::SessionHeader* header = header_specifics.mutable_header();
    header->set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_CROS);
    header->set_device_form_factor(
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP);
    header->set_client_name(session_name);
    return header_specifics;
  }

  void SendSessionSpecifics(
      const std::vector<sync_pb::SessionSpecifics>& specifics_list,
      base::Time timestamp) {
    syncer::UpdateResponseDataList updates;
    for (const auto& specifics : specifics_list) {
      syncer::EntityData entity;
      *entity.specifics.mutable_session() = specifics;
      entity.creation_time = timestamp;
      entity.modification_time = timestamp;
      entity.client_tag_hash = syncer::ClientTagHash::FromUnhashed(
          syncer::SESSIONS,
          sync_sessions::SessionStore::GetClientTag(specifics));
      entity.id = entity.client_tag_hash.value();

      syncer::UpdateResponseData update;
      update.entity = std::move(entity);
      update.response_version = next_response_version_++;
      updates.push_back(std::move(update));
    }

    sync_pb::DataTypeState data_type_state;
    data_type_state.set_initial_sync_state(
        sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
    sync_processor_->OnUpdateReceived(data_type_state, std::move(updates),
                                      /*gc_directive=*/std::nullopt);
    base::RunLoop().RunUntilIdle();
  }

  std::unique_ptr<syncer::DataTypeProcessor> sync_processor_;
  RecentTabsBuilderTestHelper recent_tabs_builder_;
  int next_response_version_ = 1;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// --- Flag off --------------------------------------------------------------

class OtherDeviceTabsSubMenuModelFlagOffTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelFlagOffTest()
      : OtherDeviceTabsSubMenuModelTest(/*enable_feature=*/false) {}
};
IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelFlagOffTest, NoAppMenuRow) {
  SetUpSignedInWithTabSync();
  RegisterDevices({0, 1});
  device_info_tracker()->Add(BuildDeviceInfo("remote_guid_1", "iPad Air",
                                             base::Time::Now(),
                                             /*has_sessions=*/false));

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  EXPECT_FALSE(
      app_menu_model
          ->GetIndexOfCommandId(AppMenuModel::kOtherDeviceTabsMenuPlaceholder)
          .has_value());
  EXPECT_FALSE(app_menu_model->IsCommandIdEnabled(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder));
  EXPECT_FALSE(app_menu_model->IsCommandIdEnabled(IDC_OTHER_DEVICE_TABS_MENU));

  // History submenu still omits 0-tab devices when the flag is disabled.
  const std::vector<RecentTabItem> remote_entries =
      RecentTabsBuilder::BuildRemoteEntries(browser()->GetProfile());
  ASSERT_EQ(2u, remote_entries.size());
  EXPECT_EQ(DeviceName(1), remote_entries[1].title());
}

// --- Non-eligible state -----------------------------------------------------

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       AppMenuRowHiddenWhenSignedOut) {
  std::unique_ptr<syncer::DeviceInfo> off_device = BuildDeviceInfo(
      "remote_guid_1", "iPad Air", base::Time::Now(), /*has_sessions=*/false);
  const syncer::DeviceInfo* off_device_ptr = off_device.get();
  device_info_tracker()->Add(std::move(off_device));

  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  // Web-only signed-in state also hides the entry point.
  signin::MakeAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "web@gmail.com");
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  device_info_tracker()->Remove(off_device_ptr);

  // Signing in with sync allowed reveals the top-level row.
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       AppMenuRowHiddenWhenSignInPending) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));

  signin::SetInvalidRefreshTokenForPrimaryAccount(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       AppMenuRowHiddenWhenSyncPaused) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "test@gmail.com", signin::ConsentLevel::kSync);
#if !BUILDFLAG(IS_CHROMEOS)
  SyncServiceFactory::GetForProfile(browser()->GetProfile())
      ->GetUserSettings()
      ->SetInitialSyncFeatureSetupComplete();
#endif  // !BUILDFLAG(IS_CHROMEOS)
  StartSessionSync();
  RegisterDevices({1});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));

  signin::SetInvalidRefreshTokenForPrimaryAccount(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelTest,
    AppMenuRowHiddenWhenSyncingUserDisablesTabOrHistorySync) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "test@gmail.com", signin::ConsentLevel::kSync);
#if !BUILDFLAG(IS_CHROMEOS)
  SyncServiceFactory::GetForProfile(browser()->GetProfile())
      ->GetUserSettings()
      ->SetInitialSyncFeatureSetupComplete();
#endif  // !BUILDFLAG(IS_CHROMEOS)
  StartSessionSync();
  RegisterDevices({1});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));

  syncer::SyncUserSettings* user_settings =
      SyncServiceFactory::GetForProfile(browser()->GetProfile())
          ->GetUserSettings();
  user_settings->SetSelectedTypes(/*sync_everything=*/false,
                                  {syncer::UserSelectableType::kHistory});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  user_settings->SetSelectedTypes(/*sync_everything=*/false,
                                  {syncer::UserSelectableType::kTabs});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  user_settings->SetSelectedTypes(
      /*sync_everything=*/true, user_settings->GetRegisteredSelectableTypes());
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());
}

class OtherDeviceTabsSubMenuModelSyncErrorTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    OtherDeviceTabsSubMenuModelTest::SetUpBrowserContextKeyedServices(context);
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
  }

  syncer::TestSyncService* test_sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(browser()->GetProfile()));
  }
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelSyncErrorTest,
                       AppMenuRowHiddenWhenPassphraseRequired) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kShowingTabs,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  ASSERT_EQ(2u, CreateModel()->GetItemCount());

  test_sync_service()->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  test_sync_service()->GetUserSettings()->SetPassphraseRequired("passphrase");
  ASSERT_TRUE(test_sync_service()->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  ASSERT_TRUE(test_sync_service()->GetUserSettings()->SetDecryptionPassphrase(
      "passphrase"));
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kShowingTabs,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelSyncErrorTest,
    AppMenuRowHiddenWhenPassphraseRequiredAndHistorySyncOff) {
  SignIn();
  SetHistorySyncSelected(false);
  SetTabSyncSelected(false);

  // Passphrase check runs before the kHistorySyncOff check.
  test_sync_service()->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  test_sync_service()->GetUserSettings()->SetPassphraseRequired("passphrase");
  ASSERT_TRUE(test_sync_service()->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  ASSERT_TRUE(test_sync_service()->GetUserSettings()->SetDecryptionPassphrase(
      "passphrase"));
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHistorySyncOff,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());
#else
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelSyncErrorTest,
                       AppMenuRowHiddenWhenSyncingUserNeedsPassphrase) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "test@gmail.com", signin::ConsentLevel::kSync);
  test_sync_service()->SetSignedIn(signin::ConsentLevel::kSync);
  StartSessionSync();
  RegisterDevices({1});
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kShowingTabs,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  ASSERT_EQ(2u, CreateModel()->GetItemCount());

  test_sync_service()->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  test_sync_service()->GetUserSettings()->SetPassphraseRequired("passphrase");
  ASSERT_TRUE(test_sync_service()->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  ASSERT_TRUE(test_sync_service()->GetUserSettings()->SetDecryptionPassphrase(
      "passphrase"));
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kShowingTabs,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelSyncErrorTest,
                       AppMenuRowHiddenWhenUnrecoverableErrorInTransportMode) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  test_sync_service()->SetHasUnrecoverableError(true);
  ASSERT_FALSE(test_sync_service()->HasSyncConsent());
  ASSERT_EQ(syncer::SyncService::UserActionableError::kNone,
            test_sync_service()->GetUserActionableError());
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kHidden));

  test_sync_service()->SetHasUnrecoverableError(false);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelSyncErrorTest,
                       AppMenuRowHiddenWhenClientUpgradeRequired) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  syncer::SyncStatus status;
  status.sync_protocol_error.action = syncer::UPGRADE_CLIENT;
  test_sync_service()->SetDetailedSyncStatus(/*engine_available=*/true, status);
  ASSERT_EQ(syncer::SyncService::UserActionableError::kNeedsClientUpgrade,
            test_sync_service()->GetUserActionableError());
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kHidden));

  test_sync_service()->SetDetailedSyncStatus(/*engine_available=*/true,
                                             syncer::SyncStatus());
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelSyncErrorTest,
    AppMenuRowHiddenWhenTrustedVaultKeyRequiredForEverything) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  // `TestSyncUserSettings` derives `IsEncryptEverythingEnabled()` from the
  // explicit passphrase type without marking a passphrase as required.
  test_sync_service()->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  test_sync_service()->SetTrustedVaultKeyRequired(true);
  ASSERT_FALSE(test_sync_service()->GetUserSettings()->IsPassphraseRequired());
  ASSERT_EQ(syncer::SyncService::UserActionableError::
                kNeedsTrustedVaultKeyForEverything,
            test_sync_service()->GetUserActionableError());
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kHidden));

  test_sync_service()->SetTrustedVaultKeyRequired(false);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelSyncErrorTest,
                       AppMenuRowHiddenWhenSettingsConfirmationRequired) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "test@gmail.com", signin::ConsentLevel::kSync);
  test_sync_service()->SetSignedIn(signin::ConsentLevel::kSync);
  StartSessionSync();
  RegisterDevices({1});
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  test_sync_service()->SetInitialSyncFeatureSetupComplete(false);
  ASSERT_EQ(
      syncer::SyncService::UserActionableError::kNeedsSettingsConfirmation,
      test_sync_service()->GetUserActionableError());
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kHidden));

  test_sync_service()->SetInitialSyncFeatureSetupComplete(true);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelSyncErrorTest,
                       AppMenuRowShownWhenTrustedVaultKeyRequiredForPasswords) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  test_sync_service()->SetTrustedVaultKeyRequired(true);
  ASSERT_EQ(syncer::SyncService::UserActionableError::
                kNeedsTrustedVaultKeyForPasswords,
            test_sync_service()->GetUserActionableError());
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest, EmptyWhenNotEligible) {
  SetUpSignedInWithTabSync();
  RegisterDevices({3});
  ASSERT_EQ(4u, CreateModel()->GetItemCount());
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));

  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  pref_service->SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  EXPECT_EQ(0u, CreateModel()->GetItemCount());
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  pref_service->SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);
  ASSERT_EQ(4u, CreateModel()->GetItemCount());
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));

  // User-disabled tab or history sync keeps the top-level row eligible and
  // shows the history sync prompt inside the submenu on DICE platforms, and
  // hides the row on non-DICE platforms (e.g. ChromeOS).
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  constexpr remote_tabs_menu_util::OtherDeviceTabsMenuState kTypeOffState =
      remote_tabs_menu_util::OtherDeviceTabsMenuState::kHistorySyncOff;
  constexpr bool kTypeOffRowVisible = true;
  constexpr size_t kTypeOffItemCount = 2u;
#else
  constexpr remote_tabs_menu_util::OtherDeviceTabsMenuState kTypeOffState =
      remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden;
  constexpr bool kTypeOffRowVisible = false;
  constexpr size_t kTypeOffItemCount = 0u;
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  SetTabSyncSelected(false);
  EXPECT_EQ(kTypeOffState, remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                               browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(),
                                      /*expected_visible=*/kTypeOffRowVisible));
  EXPECT_EQ(kTypeOffItemCount, CreateModel()->GetItemCount());
  SetTabSyncSelected(true);
  ASSERT_EQ(4u, CreateModel()->GetItemCount());

  SetHistorySyncSelected(false);
  EXPECT_EQ(kTypeOffState, remote_tabs_menu_util::GetOtherDeviceTabsMenuState(
                               browser()->GetProfile()));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(),
                                      /*expected_visible=*/kTypeOffRowVisible));
  EXPECT_EQ(kTypeOffItemCount, CreateModel()->GetItemCount());
  SetHistorySyncSelected(true);
  ASSERT_EQ(4u, CreateModel()->GetItemCount());

  // Equivalent of the SyncDisabled enterprise policy.
  pref_service->SetBoolean(syncer::prefs::internal::kSyncManaged, true);
  EXPECT_EQ(0u, CreateModel()->GetItemCount());
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       SyncHistoryStartsOptInAndLogsMetrics) {
  SignIn();
  // Remote history-sync-off devices must not leak into the local opt-in state.
  device_info_tracker()->Add(BuildDeviceInfo("remote_guid_1", "iPad Air",
                                             base::Time::Now(),
                                             /*has_sessions=*/false));

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  const std::optional<size_t> index = app_menu_model->GetIndexOfCommandId(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(index.has_value());
  ui::MenuModel* submenu = app_menu_model->GetSubmenuModelAt(index.value());
  ASSERT_NE(nullptr, submenu);

  ASSERT_THAT(LabelsInRange(*submenu, 0, submenu->GetItemCount()),
              ElementsAre(l10n_util::GetStringUTF16(
                              IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE),
                          l10n_util::GetStringUTF16(
                              IDS_OTHER_DEVICE_TABS_SYNC_HISTORY)));
  VerifyModel(*submenu, {{ui::MenuModel::TYPE_TITLE, false},
                         {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_SYNC_HISTORY, submenu->GetCommandIdAt(1));
  EXPECT_FALSE(submenu->GetIconAt(1).IsEmpty());

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  submenu->ActivatedAt(1);

  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_OTHER_DEVICE_TABS_SYNC_HISTORY, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OtherDeviceTabsSyncHistory", 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Signin_Signin_FromOtherDeviceTabsMenu"));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class OtherDeviceTabsSubMenuModelCrossDeviceSigninOffTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelCrossDeviceSigninOffTest()
      : OtherDeviceTabsSubMenuModelTest(
            /*enable_feature=*/true,
            /*enable_cross_device_signin=*/false) {}
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelCrossDeviceSigninOffTest,
                       ShowsNoOtherDeviceFoundWhenZeroOtherDevicesAndFlagOff) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();
  ExpectZeroOtherDevicesModel(*CreateModel());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       ZeroOtherDevicesShowsSignInOnPhoneAndOpensQrBubble) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  const std::optional<size_t> index = app_menu_model->GetIndexOfCommandId(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(index.has_value());
  ui::MenuModel* submenu = app_menu_model->GetSubmenuModelAt(index.value());
  ASSERT_NE(nullptr, submenu);

  ASSERT_NO_FATAL_FAILURE(ExpectZeroOtherDevicesModel(*submenu));
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE, submenu->GetCommandIdAt(1));
  EXPECT_FALSE(submenu->GetIconAt(1).IsEmpty());

  base::HistogramTester histogram_tester;
  submenu->ActivatedAt(1);

  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE,
      1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OtherDeviceTabsSignInOnPhone", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu, 1);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsCrossDeviceSigninPromoBubbleOpen(browser()->GetProfile());
  }));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       RemoteDeviceWithHistorySyncOff) {
  SetUpSignedInWithTabSync();

  device_info_tracker()->Add(BuildDeviceInfo("remote_guid_1", "iPad Air",
                                             base::Time::Now(),
                                             /*has_sessions=*/false));

  // History-sync-off devices are omitted while session sync is not yet active;
  // only the loading placeholder is shown.
  ASSERT_EQ(nullptr,
            SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
                ->GetOpenTabsUIDelegate());
  std::unique_ptr<OtherDeviceTabsSubMenuModel> loading_model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*loading_model, {{ui::MenuModel::TYPE_TITLE, false}}));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_HISTORY_LOADING),
            loading_model->GetLabelAt(0));

  CompleteInitialSessionSync();

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air"),
            model->GetLabelAt(0));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       MixedActiveAndHistorySyncOffDevices) {
  SetUpSignedInWithTabSync();
  RegisterDevices({2});

  // A DeviceInfo matching an already-active foreign session is not duplicated.
  const std::string active_session_tag =
      "session_tag" +
      base::NumberToString(recent_tabs_builder_.GetSessionID(0).id());
  device_info_tracker()->Add(BuildDeviceInfo(active_session_tag,
                                             "Active Device", base::Time::Now(),
                                             /*has_sessions=*/false));
  device_info_tracker()->Add(BuildDeviceInfo("remote_guid_1", "iPad Air",
                                             base::Time::Now(),
                                             /*has_sessions=*/false));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_THAT(LabelsInRange(*model, 0, 3),
              ElementsAre(DeviceName(0), TabTitle(0, 0), TabTitle(0, 1)));
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air"),
            model->GetLabelAt(4));
}

class OtherDeviceTabsSubMenuModelDisambiguationTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelDisambiguationTest() {
    disambiguation_feature_.InitAndEnableFeature(
        syncer::kSyncDisambiguateDeviceNamesWithChannel);
  }

 private:
  base::test::ScopedFeatureList disambiguation_feature_;
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDisambiguationTest,
                       MultipleHistorySyncOffDevicesOrderedAndDisambiguated) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  const base::Time now = base::Time::Now();
  device_info_tracker()->Add(
      BuildDeviceInfo("guid_older", "Work Laptop", now - base::Minutes(10),
                      /*has_sessions=*/false, "Chrome macOS channel(beta)"));
  device_info_tracker()->Add(
      BuildDeviceInfo("guid_newer", "Work Laptop", now - base::Minutes(1),
                      /*has_sessions=*/false, "Chrome macOS channel(canary)"));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false}});
  const std::u16string expected_newer = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
      l10n_util::GetStringFUTF16(
          IDS_SYNC_DEVICE_NAME_WITH_DISAMBIGUATION_FORMAT, u"Work Laptop",
          l10n_util::GetStringUTF16(IDS_SYNC_DEVICE_NAME_CANARY_CHANNEL)));
  const std::u16string expected_older = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
      l10n_util::GetStringFUTF16(
          IDS_SYNC_DEVICE_NAME_WITH_DISAMBIGUATION_FORMAT, u"Work Laptop",
          l10n_util::GetStringUTF16(IDS_SYNC_DEVICE_NAME_BETA_CHANNEL)));
  EXPECT_EQ(expected_newer, model->GetLabelAt(0));
  EXPECT_EQ(expected_older, model->GetLabelAt(2));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDisambiguationTest,
                       HistorySyncOffDisambiguatedAgainstActiveDevice) {
  SetUpSignedInWithTabSync();

  const base::Time now = base::Time::Now();
  RegisterDeviceWithTabUrl("active_guid", "Work Laptop", "https://example.com",
                           "Example Tab", now);
  device_info_tracker()->Add(BuildDeviceInfo("active_guid", "Work Laptop", now,
                                             /*has_sessions=*/true,
                                             "Chrome macOS"));
  device_info_tracker()->Add(
      BuildDeviceInfo("off_guid", "Work Laptop", now - base::Minutes(1),
                      /*has_sessions=*/false, "Chrome macOS channel(canary)"));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false}});
  const std::u16string expected_off = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
      l10n_util::GetStringFUTF16(
          IDS_SYNC_DEVICE_NAME_WITH_DISAMBIGUATION_FORMAT, u"Work Laptop",
          l10n_util::GetStringUTF16(IDS_SYNC_DEVICE_NAME_CANARY_CHANNEL)));
  EXPECT_EQ(u"Work Laptop", model->GetLabelAt(0));
  EXPECT_EQ(expected_off, model->GetLabelAt(3));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDisambiguationTest,
                       HistorySyncOffDisambiguatedAgainstLocalDevice) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  static_cast<syncer::FakeDeviceInfoSyncService*>(
      DeviceInfoSyncServiceFactory::GetForProfile(browser()->GetProfile()))
      ->GetLocalDeviceInfoProvider()
      ->UpdateClientName("Work Laptop");
  device_info_tracker()->Add(
      BuildDeviceInfo("off_guid", "Work Laptop", base::Time::Now(),
                      /*has_sessions=*/false, "Chrome macOS channel(canary)"));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  const std::u16string expected_off = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
      l10n_util::GetStringFUTF16(
          IDS_SYNC_DEVICE_NAME_WITH_DISAMBIGUATION_FORMAT, u"Work Laptop",
          l10n_util::GetStringUTF16(IDS_SYNC_DEVICE_NAME_CANARY_CHANNEL)));
  EXPECT_EQ(expected_off, model->GetLabelAt(0));
}

class OtherDeviceTabsSubMenuModel14DayExpiryTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModel14DayExpiryTest() {
    expiry_feature_.InitAndEnableFeature(syncer::kSyncCrossDevice14DayExpiry);
  }

 private:
  base::test::ScopedFeatureList expiry_feature_;
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModel14DayExpiryTest,
                       HistorySyncOffUses14DayExpiry) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  const base::Time now = base::Time::Now();
  device_info_tracker()->Add(BuildDeviceInfo("stale_guid", "Old Phone",
                                             now - base::Days(15),
                                             /*has_sessions=*/false));
  device_info_tracker()->Add(BuildDeviceInfo("recent_guid", "Recent Tablet",
                                             now - base::Days(13),
                                             /*has_sessions=*/false));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"Recent Tablet"),
            model->GetLabelAt(0));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       LocalAndStaleDevicesWithHistorySyncOffExcluded) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  const base::Time now = base::Time::Now();
  device_info_tracker()->Add(BuildDeviceInfo("local_guid", "Local Laptop", now,
                                             /*has_sessions=*/false));
  device_info_tracker()->SetLocalCacheGuid("local_guid");
  device_info_tracker()->Add(BuildDeviceInfo("stale_guid", "Old Phone",
                                             now - base::Days(29),
                                             /*has_sessions=*/false));
  // Non-Chrome clients, unpopulated invalidation metadata, and blank display
  // names are omitted.
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kLinux)
          .WithGuid("non_chrome_guid")
          .WithClientName("Non-Chrome Device")
          .WithChromeVersion("")
          .WithLastUpdatedTimestamp(now)
          .WithInterestedDataTypes({syncer::DEVICE_INFO})
          .Build());
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kLinux)
          .WithGuid("uninitialized_guid")
          .WithClientName("Initializing Device")
          .WithLastUpdatedTimestamp(now)
          .WithInterestedDataTypes({})
          .Build());
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kIOS)
          .WithGuid("empty_name_guid")
          .WithClientName("")
          .WithModelName("")
          .WithLastUpdatedTimestamp(now)
          .WithInterestedDataTypes({syncer::DEVICE_INFO})
          .Build());
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kLinux)
          .WithGuid("whitespace_name_guid")
          .WithClientName("   ")
          .WithLastUpdatedTimestamp(now)
          .WithInterestedDataTypes({syncer::DEVICE_INFO})
          .Build());

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ExpectZeroOtherDevicesModel(*model);

  // A device within the 28-day window still shows the "History sync is off"
  // row.
  device_info_tracker()->Add(BuildDeviceInfo("recent_guid", "Recent Tablet",
                                             now - base::Days(27),
                                             /*has_sessions=*/false));
  model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"Recent Tablet"),
            model->GetLabelAt(0));

  // Devices are omitted while DeviceInfo sync is not syncing.
  device_info_tracker()->SetIsSyncingOverride(false);
  ExpectZeroOtherDevicesModel(*CreateModel());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       RebuildsLiveOnDeviceInfoChange) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  TestMenuModelDelegate delegate(model.get());
  const int initial_changes = delegate.structure_changes();

  const base::Time now = base::Time::Now();
  std::unique_ptr<syncer::DeviceInfo> off_device =
      BuildDeviceInfo("remote_guid_1", "iPad Air", now,
                      /*has_sessions=*/false);
  const syncer::DeviceInfo* off_device_ptr = off_device.get();
  device_info_tracker()->Add(std::move(off_device));

  EXPECT_GT(delegate.structure_changes(), initial_changes);
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air"),
            model->GetLabelAt(0));

  // Enabling SESSIONS removes the "History sync is off" row.
  const int changes_before_on = delegate.structure_changes();
  std::unique_ptr<syncer::DeviceInfo> on_device =
      BuildDeviceInfo("remote_guid_1", "iPad Air", now, /*has_sessions=*/true);
  const syncer::DeviceInfo* on_device_ptr = on_device.get();
  device_info_tracker()->Remove(off_device_ptr);
  device_info_tracker()->Add(std::move(on_device));
  EXPECT_GT(delegate.structure_changes(), changes_before_on);
  ExpectZeroOtherDevicesModel(*model);

  // Disabling SESSIONS brings it back.
  const int changes_before_off = delegate.structure_changes();
  std::unique_ptr<syncer::DeviceInfo> off_again =
      BuildDeviceInfo("remote_guid_1", "iPad Air", now,
                      /*has_sessions=*/false);
  const syncer::DeviceInfo* off_again_ptr = off_again.get();
  device_info_tracker()->Remove(on_device_ptr);
  device_info_tracker()->Add(std::move(off_again));
  EXPECT_GT(delegate.structure_changes(), changes_before_off);
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air"),
            model->GetLabelAt(0));

  // Expiring beyond 28 days removes it.
  const int changes_before_expire = delegate.structure_changes();
  device_info_tracker()->Remove(off_again_ptr);
  device_info_tracker()->Add(BuildDeviceInfo("remote_guid_1", "iPad Air",
                                             now - base::Days(29),
                                             /*has_sessions=*/false));
  EXPECT_GT(delegate.structure_changes(), changes_before_expire);
  ExpectZeroOtherDevicesModel(*model);
}

class OtherDeviceTabsSubMenuModelPolicyTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    OtherDeviceTabsSubMenuModelTest::SetUpInProcessBrowserTestFixture();
    provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(&provider_);
  }

 protected:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> provider_;
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelPolicyTest,
                       AppMenuRowHiddenWhenDisabledByPolicy) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  ASSERT_EQ(2u, CreateModel()->GetItemCount());

  auto update_disabled_types = [&](std::optional<std::string> disabled_type) {
    policy::PolicyMap policies;
    if (disabled_type.has_value()) {
      policies.Set(
          policy::key::kSyncTypesListDisabled, policy::POLICY_LEVEL_MANDATORY,
          policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
          base::Value(base::ListValue().Append(*disabled_type)), nullptr);
    }
    provider_.UpdateChromePolicy(policies);
  };

  update_disabled_types("tabs");
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  update_disabled_types(std::nullopt);
  // SyncPrefsPolicyHandler persists the disabled state in account prefs.
  SetTabSyncSelected(true);
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());

  // "typedUrls" corresponds to UserSelectableType::kHistory.
  update_disabled_types("typedUrls");
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  update_disabled_types(std::nullopt);
  // SyncPrefsPolicyHandler persists the disabled state in account prefs.
  SetHistorySyncSelected(true);
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/true));
  EXPECT_EQ(2u, CreateModel()->GetItemCount());

  policy::PolicyMap sync_disabled_policies;
  sync_disabled_policies.Set(
      policy::key::kSyncDisabled, policy::POLICY_LEVEL_MANDATORY,
      policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD, base::Value(true),
      nullptr);
  provider_.UpdateChromePolicy(sync_disabled_policies);
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());
}

// --- Active: inline device headers and tabs --------------------------------

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       DeviceWithoutTabsShowsEmptyState) {
  SetUpSignedInWithTabSync();
  RegisterDevices({0, 2});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       DeviceName(0)),
            model->GetLabelAt(0));
  EXPECT_THAT(LabelsInRange(*model, 2, model->GetItemCount()),
              ElementsAre(DeviceName(1), TabTitle(1, 0), TabTitle(1, 1)));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       SingleDeviceWithoutTabsShowsEmptyState) {
  SetUpSignedInWithTabSync();
  RegisterDevices({0});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       DeviceName(0)),
            model->GetLabelAt(0));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       DeviceWithOnlyNtpTabShowsEmptyState) {
  SetUpSignedInWithTabSync();
  RegisterDeviceWithTabUrl("ntp_session_tag", "NTP Device", "chrome://newtab");

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       u"NTP Device"),
            model->GetLabelAt(0));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       EmptyDeviceOrderedByRecency) {
  SetUpSignedInWithTabSync();
  const base::Time now = base::Time::Now();
  RegisterDeviceWithTabUrl("old_tag", "Oldest", "https://old.example.com",
                           "Oldest Tab", now - base::Minutes(30));
  RegisterEmptyDevice("empty_tag", "Empty Device", now - base::Minutes(20));
  RegisterDeviceWithTabUrl("new_tag", "Newest", "https://new.example.com",
                           "Newest Tab", now - base::Minutes(10));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(u"Newest", u"Newest Tab", u"",
                  l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                             u"Empty Device"),
                  u"", u"Oldest", u"Oldest Tab"));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       InlineTabCapIncludesDevicesWithoutTabs) {
  SetUpSignedInWithTabSync();
  RegisterDevices({0, 12});

  // Two devices total (even though one has 0 tabs) caps the active device to 5
  // inline tabs plus a "See 7 more tabs" flyout.
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SUBMENU, true}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       DeviceName(0)),
            model->GetLabelAt(0));
  EXPECT_THAT(LabelsInRange(*model, 2, 8),
              ElementsAre(DeviceName(1), TabTitle(1, 0), TabTitle(1, 1),
                          TabTitle(1, 2), TabTitle(1, 3), TabTitle(1, 4)));
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 7),
      model->GetLabelAt(8));
  EXPECT_EQ(7u, model->GetSubmenuModelAt(8)->GetItemCount());

  // Adding two more 0-tab devices crosses the 3->4 device threshold, dropping
  // the inline tab cap from 5 to 3 (9 tabs in the flyout).
  RegisterDevices({0, 0});
  model = CreateModel();
  // Three 0-tab devices (title + separator each) + 1 tabbed device (title +
  // 3 inline tabs + 1 flyout).
  ASSERT_EQ(11u, model->GetItemCount());
  EXPECT_THAT(LabelsInRange(*model, 6, 10),
              ElementsAre(DeviceName(1), TabTitle(1, 0), TabTitle(1, 1),
                          TabTitle(1, 2)));
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 9),
      model->GetLabelAt(10));
  EXPECT_EQ(9u, model->GetSubmenuModelAt(10)->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       ShowsAllDevicesWithoutTruncation) {
  SetUpSignedInWithTabSync();
  // Register 10 devices, each with 1 tab.
  constexpr size_t kNumDevices = 10;
  RegisterDevices(std::vector<int>(kNumDevices, 1));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  // Each device contributes 1 title + 1 tab, separated by kNumDevices - 1
  // dividers.
  ASSERT_EQ(3 * kNumDevices - 1, model->GetItemCount());

  // Devices should be listed most recent first (reverse registration order).
  for (size_t i = 0; i < kNumDevices; ++i) {
    EXPECT_EQ(ui::MenuModel::TYPE_TITLE, model->GetTypeAt(3 * i));
    EXPECT_EQ(DeviceName(kNumDevices - 1 - i), model->GetLabelAt(3 * i));
  }
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       DevicesAndTabsOrderedByRecency) {
  SetUpSignedInWithTabSync();
  RegisterDevices({2, 2, 2});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                           {ui::MenuModel::TYPE_COMMAND, true},
                           {ui::MenuModel::TYPE_COMMAND, true},
                           {ui::MenuModel::TYPE_SEPARATOR, true},
                           {ui::MenuModel::TYPE_TITLE, false},
                           {ui::MenuModel::TYPE_COMMAND, true},
                           {ui::MenuModel::TYPE_COMMAND, true},
                           {ui::MenuModel::TYPE_SEPARATOR, true},
                           {ui::MenuModel::TYPE_TITLE, false},
                           {ui::MenuModel::TYPE_COMMAND, true},
                           {ui::MenuModel::TYPE_COMMAND, true}}));

  // Devices are listed most recent first (reverse registration order), with
  // each device's tabs directly below its title in recency order.
  for (size_t i = 0; i < 3; ++i) {
    const size_t base = 4 * i;
    const size_t device_index = 2 - i;
    EXPECT_THAT(LabelsInRange(*model, base, base + 3),
                ElementsAre(DeviceName(device_index), TabTitle(device_index, 0),
                            TabTitle(device_index, 1)));
    EXPECT_FALSE(model->GetIconAt(base + 1).IsEmpty());
    EXPECT_FALSE(model->GetIconAt(base + 2).IsEmpty());
  }
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       DisablesMnemonicsForDeviceAndTabTitlesWithAmpersands) {
  SetUpSignedInWithTabSync();

  const base::Time now = base::Time::Now();
  recent_tabs_builder_.AddSession();
  recent_tabs_builder_.SetSessionName(0, "Work & Home");
  recent_tabs_builder_.AddWindow(0);
  // Create 12 tabs (> kMaxInlineTabsSingleDevice) so the device has both inline
  // tabs and a "More tabs" overflow submenu.
  const std::vector<std::u16string> titles = {
      u"Q&A Notes", u"Tab 2", u"Tab 3", u"Tab 4",  u"Tab 5",  u"Tab 6",
      u"Tab 7",     u"Tab 8", u"Tab 9", u"Tab 10", u"Tab 11", u"Tom & Jerry"};
  for (size_t i = 0; i < titles.size(); ++i) {
    recent_tabs_builder_.AddTabWithInfo(
        0, 0, now - base::Minutes(static_cast<int>(titles.size() - i)),
        titles[i]);
  }
  recent_tabs_builder_.ExportToSessionSync(sync_processor_.get());

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  // 1 device header, 10 inline tabs, and 1 "More tabs" overflow submenu.
  ASSERT_EQ(12u, model->GetItemCount());

  // Device header disables mnemonics and preserves '&' literally.
  EXPECT_EQ(ui::MenuModel::TYPE_TITLE, model->GetTypeAt(0));
  EXPECT_EQ(u"Work & Home", model->GetLabelAt(0));
  EXPECT_FALSE(model->MayHaveMnemonicsAt(0));

  // Inline tabs disable mnemonics; the localized "More tabs" submenu row keeps
  // mnemonics enabled.
  bool found_inline_ampersand_tab = false;
  ui::MenuModel* more_tabs_model = nullptr;
  for (size_t i = 1; i < model->GetItemCount(); ++i) {
    SCOPED_TRACE(i);
    if (model->GetTypeAt(i) == ui::MenuModel::TYPE_SUBMENU) {
      EXPECT_TRUE(model->MayHaveMnemonicsAt(i));
      more_tabs_model = model->GetSubmenuModelAt(i);
      continue;
    }
    EXPECT_FALSE(model->MayHaveMnemonicsAt(i));
    if (model->GetLabelAt(i) == u"Tom & Jerry") {
      found_inline_ampersand_tab = true;
    }
  }
  EXPECT_TRUE(found_inline_ampersand_tab);
  ASSERT_NE(more_tabs_model, nullptr);

  // Overflow tabs inside "More tabs" also disable mnemonics.
  bool found_overflow_ampersand_tab = false;
  for (size_t i = 0; i < more_tabs_model->GetItemCount(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_FALSE(more_tabs_model->MayHaveMnemonicsAt(i));
    if (more_tabs_model->GetLabelAt(i) == u"Q&A Notes") {
      found_overflow_ampersand_tab = true;
    }
  }
  EXPECT_TRUE(found_overflow_ampersand_tab);
}

// --- Active: interaction ---------------------------------------------------

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest, OpenTab) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ASSERT_EQ(2u, model->GetItemCount());
  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser());
  ASSERT_EQ(2u, items.size());
  const GURL expected_url = items[1].url();

  TabStripModel* const tab_strip = browser()->tab_strip_model();
  const int tab_count = tab_strip->count();
  content::WebContents* const initial_active_contents =
      tab_strip->GetActiveWebContents();
  base::UserActionTester user_action_tester;

  // Activating a device title header should not open a tab.
  model->ActivatedAt(0);
  EXPECT_EQ(tab_count, tab_strip->count());
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "WrenchMenu_OpenRecentTabFromDevice"));

  // Middle-click opens the tab in the background without activating it.
  model->ActivatedAt(1, ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_EQ(tab_count + 1, tab_strip->count());
  EXPECT_EQ(initial_active_contents, tab_strip->GetActiveWebContents());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "WrenchMenu_OpenRecentTabFromDevice"));

  // Activating with default flags opens the tab in the foreground.
  model->ActivatedAt(1);
  EXPECT_EQ(tab_count + 2, tab_strip->count());
  EXPECT_NE(initial_active_contents, tab_strip->GetActiveWebContents());
  EXPECT_EQ(expected_url, tab_strip->GetActiveWebContents()->GetVisibleURL());
  EXPECT_EQ(2, user_action_tester.GetActionCount(
                   "WrenchMenu_OpenRecentTabFromDevice"));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest, MoreTabsFlyout) {
  SetUpSignedInWithTabSync();
  constexpr size_t kNumTabs = 12;

  // Expects each device to show `num_inline` tabs and a flyout with the rest.
  auto expect_inline_tabs = [&](size_t num_devices, size_t num_inline) {
    std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
    // Per device: title, inline tabs, flyout and a divider (except the last).
    ASSERT_EQ(num_devices * (num_inline + 3) - 1, model->GetItemCount());
    for (size_t i = num_inline + 1; i < model->GetItemCount();
         i += num_inline + 3) {
      EXPECT_EQ(ui::MenuModel::TYPE_SUBMENU, model->GetTypeAt(i));
      EXPECT_EQ(l10n_util::GetPluralStringFUTF16(
                    IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS,
                    static_cast<int>(kNumTabs - num_inline)),
                model->GetLabelAt(i));
      EXPECT_EQ(remote_tabs_menu_util::GetDeviceFormFactorIcon(
                    syncer::DeviceInfo::FormFactor::kDesktop),
                model->GetIconAt(i));
      EXPECT_EQ(kNumTabs - num_inline,
                model->GetSubmenuModelAt(i)->GetItemCount());
    }
  };

  RegisterDevices({kNumTabs});
  expect_inline_tabs(1, 10);

  // The flyout lists the remaining tabs, which open like inline ones.
  base::MockCallback<OtherDeviceTabsSubMenuModel::LogMenuMetricsCallback>
      log_menu_metrics;
  auto model = std::make_unique<OtherDeviceTabsSubMenuModel>(
      browser(), log_menu_metrics.Get());
  ui::MenuModel* flyout = model->GetSubmenuModelAt(11);
  ASSERT_NE(nullptr, flyout);
  EXPECT_THAT(LabelsInRange(*flyout, 0, flyout->GetItemCount()),
              ElementsAre(TabTitle(0, 10), TabTitle(0, 11)));
  EXPECT_FALSE(flyout->GetIconAt(1).IsEmpty());
  const GURL expected_url = RecentTabsBuilder::BuildOtherDeviceTabs(browser())
                                .back()
                                .children()[1]
                                .url();
  TabStripModel* const tab_strip = browser()->tab_strip_model();
  const int tab_count = tab_strip->count();
  content::WebContents* const initial_active_contents =
      tab_strip->GetActiveWebContents();
  EXPECT_CALL(log_menu_metrics, Run(IDC_OPEN_OTHER_DEVICE_TAB)).Times(2);
  flyout->ActivatedAt(1, ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_EQ(tab_count + 1, tab_strip->count());
  EXPECT_EQ(initial_active_contents, tab_strip->GetActiveWebContents());
  flyout->ActivatedAt(1);
  EXPECT_EQ(tab_count + 2, tab_strip->count());
  EXPECT_EQ(expected_url, tab_strip->GetActiveWebContents()->GetVisibleURL());

  RegisterDevices({kNumTabs});
  expect_inline_tabs(2, 5);

  RegisterDevices({kNumTabs});
  expect_inline_tabs(3, 5);

  RegisterDevices({kNumTabs});
  expect_inline_tabs(4, 3);
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       MoreTabsFlyoutOnlyAboveCap) {
  SetUpSignedInWithTabSync();
  RegisterDevices({10});
  // Title and all 10 tabs inline.
  EXPECT_EQ(11u, CreateModel()->GetItemCount());

  recent_tabs_builder_.SetSessionFormFactor(
      0, syncer::DeviceInfo::FormFactor::kPhone);
  RegisterDevices({6});
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  // Per device: title, 5 tabs and a flyout, with a divider in between.
  ASSERT_EQ(15u, model->GetItemCount());
  EXPECT_EQ(u"See 1 more tab", model->GetLabelAt(6));
  EXPECT_EQ(remote_tabs_menu_util::GetDeviceFormFactorIcon(
                syncer::DeviceInfo::FormFactor::kDesktop),
            model->GetIconAt(6));
  ui::MenuModel* const singular_flyout = model->GetSubmenuModelAt(6);
  EXPECT_THAT(
      LabelsInRange(*singular_flyout, 0, singular_flyout->GetItemCount()),
      ElementsAre(TabTitle(1, 5)));
  EXPECT_EQ(u"See 5 more tabs", model->GetLabelAt(14));
  EXPECT_EQ(remote_tabs_menu_util::GetDeviceFormFactorIcon(
                syncer::DeviceInfo::FormFactor::kPhone),
            model->GetIconAt(14));
  EXPECT_EQ(5u, model->GetSubmenuModelAt(14)->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest, MoreTabsFlyoutFavicon) {
  SetUpSignedInWithTabSync();
  RegisterDevices({11});
  Profile* const profile = browser()->GetProfile();
  const GURL url = RecentTabsBuilder::BuildOtherDeviceTabs(browser())
                       .back()
                       .children()[0]
                       .url();
  HistoryServiceFactory::GetForProfile(profile,
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(gfx::kFaviconSize, gfx::kFaviconSize);
  bitmap.eraseColor(SK_ColorRED);
  FaviconServiceFactory::GetForProfile(profile,
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->SetFavicons({url}, GURL("http://foo/favicon.ico"),
                    favicon_base::IconType::kFavicon,
                    gfx::Image::CreateFrom1xBitmap(bitmap));

  // The root model's delegate is told which flyout row to refresh.
  testing::StrictMock<MockMenuModelDelegate> delegate;
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ui::MenuModel* const flyout = model->GetSubmenuModelAt(11);
  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnIconChanged(flyout->GetCommandIdAt(0)))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  model->SetMenuModelDelegate(&delegate);
  run_loop.Run();
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(
      bitmap, *flyout->GetIconAt(0).GetImage().ToSkBitmap()));
  model->SetMenuModelDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       LiveRebuildInvalidatesPendingFaviconCallback) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  Profile* const profile = browser()->GetProfile();
  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser());
  ASSERT_EQ(2u, items.size());
  const GURL url = items[1].url();
  HistoryServiceFactory::GetForProfile(profile,
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->AddPage(url, base::Time::Now(), history::SOURCE_BROWSED);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(gfx::kFaviconSize, gfx::kFaviconSize);
  bitmap.eraseColor(SK_ColorBLUE);
  favicon::FaviconService* const favicon_service =
      FaviconServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  favicon_service->SetFavicons({url}, GURL("http://foo/favicon.ico"),
                               favicon_base::IconType::kFavicon,
                               gfx::Image::CreateFrom1xBitmap(bitmap));

  // Create the model (queuing an async favicon request for the inline tab),
  // then immediately delete the device before the favicon callback fires.
  testing::StrictMock<MockMenuModelDelegate> delegate;
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  model->SetMenuModelDelegate(&delegate);

  EXPECT_CALL(delegate, OnMenuStructureChanged()).Times(1);
  // Pending favicon callback from before rebuild must be invalidated and never
  // fire OnIconChanged on the strict mock delegate.
  EXPECT_CALL(delegate, OnIconChanged(testing::_)).Times(0);
  DeleteDevice(0);
  ExpectZeroOtherDevicesModel(*model);

  // Flush the favicon DB thread via a FIFO sentinel request so the invalidated
  // callback reaches the UI thread before tearing down `delegate`.
  base::CancelableTaskTracker tracker;
  base::RunLoop run_loop;
  bool sentinel_has_image = false;
  favicon_service->GetFaviconImageForPageURL(
      url,
      base::BindLambdaForTesting(
          [&](const favicon_base::FaviconImageResult& result) {
            sentinel_has_image = !result.image.IsEmpty();
            run_loop.Quit();
          }),
      &tracker);
  run_loop.Run();
  EXPECT_TRUE(sentinel_has_image);
  model->SetMenuModelDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       LiveRebuildCrossingCapThresholdsWithOverflowSubmenus) {
  SetUpSignedInWithTabSync();
  constexpr int kNumTabs = 12;
  RegisterDevices({kNumTabs});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  TestMenuModelDelegate delegate(model.get());
  EXPECT_EQ(0, delegate.structure_changes());
  // 1 device: 10 inline tabs + 2-tab flyout.
  ASSERT_EQ(12u, model->GetItemCount());
  ASSERT_EQ(ui::MenuModel::TYPE_SUBMENU, model->GetTypeAt(11));
  EXPECT_EQ(2u, model->GetSubmenuModelAt(11)->GetItemCount());

  // Cross 1 -> 2 device threshold live: 5 inline tabs + 7-tab flyout each.
  RegisterDevices({kNumTabs});
  EXPECT_EQ(1, delegate.structure_changes());
  ASSERT_EQ(15u, model->GetItemCount());
  EXPECT_EQ(AppMenuModel::kMinOtherDeviceTabsCommandId,
            model->GetCommandIdAt(1));
  ASSERT_EQ(ui::MenuModel::TYPE_SUBMENU, model->GetTypeAt(6));
  EXPECT_EQ(7u, model->GetSubmenuModelAt(6)->GetItemCount());
  ASSERT_EQ(ui::MenuModel::TYPE_SUBMENU, model->GetTypeAt(14));
  EXPECT_EQ(7u, model->GetSubmenuModelAt(14)->GetItemCount());

  // Cross 2 -> 4 device threshold live: 3 inline tabs + 9-tab flyout each.
  RegisterDevices({kNumTabs, kNumTabs});
  EXPECT_EQ(2, delegate.structure_changes());
  ASSERT_EQ(23u, model->GetItemCount());
  EXPECT_EQ(AppMenuModel::kMinOtherDeviceTabsCommandId,
            model->GetCommandIdAt(1));
  ASSERT_EQ(ui::MenuModel::TYPE_SUBMENU, model->GetTypeAt(4));
  ui::MenuModel* const flyout = model->GetSubmenuModelAt(4);
  ASSERT_NE(nullptr, flyout);
  ASSERT_EQ(9u, flyout->GetItemCount());

  // Activating an overflow tab after live rebuild opens the tab cleanly.
  const int initial_tab_count = browser()->tab_strip_model()->count();
  flyout->ActivatedAt(0);
  EXPECT_EQ(initial_tab_count + 1, browser()->tab_strip_model()->count());

  // Shrink back from 4 -> 1 device live: returns to 10 inline + 2-tab flyout.
  DeleteDevice(3);
  DeleteDevice(2);
  DeleteDevice(1);
  EXPECT_EQ(5, delegate.structure_changes());
  ASSERT_EQ(12u, model->GetItemCount());
  EXPECT_EQ(AppMenuModel::kMinOtherDeviceTabsCommandId,
            model->GetCommandIdAt(1));
  ASSERT_EQ(ui::MenuModel::TYPE_SUBMENU, model->GetTypeAt(11));
  EXPECT_EQ(2u, model->GetSubmenuModelAt(11)->GetItemCount());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       UpdatesWhenDevicesChange) {
  SetUpSignedInWithTabSync();

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  TestMenuModelDelegate delegate(model.get());
  // Before initial session sync completes, `OpenTabsUIDelegate` is unavailable
  // and the menu shows a loading placeholder.
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}}));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_HISTORY_LOADING),
            model->GetLabelAt(0));
  EXPECT_EQ(0, delegate.structure_changes());

  // Completing initial sync with no devices transitions live from the loading
  // placeholder to the zero-device state.
  CompleteInitialSessionSync();
  EXPECT_EQ(1, delegate.structure_changes());
  ExpectZeroOtherDevicesModel(*model);

  const base::Time now = base::Time::Now();
  recent_tabs_builder_.AddSession();
  recent_tabs_builder_.AddWindow(0);
  recent_tabs_builder_.AddTabWithInfo(0, 0, now - base::Minutes(10), u"Old");
  recent_tabs_builder_.ExportToSessionSync(sync_processor_.get());

  EXPECT_EQ(2, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(DeviceName(0), u"Old"));

  recent_tabs_builder_.AddTabWithInfo(0, 0, now - base::Minutes(5), u"New");
  recent_tabs_builder_.ExportToSessionSync(sync_processor_.get());

  EXPECT_EQ(3, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(DeviceName(0), u"New", u"Old"));

  recent_tabs_builder_.AddSession();
  recent_tabs_builder_.AddWindow(1);
  recent_tabs_builder_.AddTabWithInfo(1, 0, now - base::Minutes(1), u"Other");
  recent_tabs_builder_.ExportToSessionSync(sync_processor_.get());

  EXPECT_EQ(4, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, 2),
              ElementsAre(DeviceName(1), u"Other"));
  EXPECT_THAT(LabelsInRange(*model, 3, model->GetItemCount()),
              ElementsAre(DeviceName(0), u"New", u"Old"));

  DeleteDevice(1);

  EXPECT_EQ(5, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(DeviceName(0), u"New", u"Old"));

  DeleteDevice(0);

  EXPECT_EQ(6, delegate.structure_changes());
  ExpectZeroOtherDevicesModel(*model);

  // Add a 0-tab device, open a tab on it, close its last tab, then delete it.
  RegisterEmptyDevice("empty_tag", "Empty Device", now);
  EXPECT_EQ(7, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       u"Empty Device"),
            model->GetLabelAt(0));

  RegisterDeviceWithTabUrl("empty_tag", "Empty Device", "https://example.com",
                           "Example Tab", now);
  EXPECT_EQ(8, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(u"Empty Device", u"Example Tab"));

  RegisterEmptyDevice("empty_tag", "Empty Device", now);
  EXPECT_EQ(9, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}});
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       u"Empty Device"),
            model->GetLabelAt(0));

  SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
      ->GetOpenTabsUIDelegate()
      ->DeleteForeignSession("empty_tag");
  EXPECT_EQ(10, delegate.structure_changes());
  ExpectZeroOtherDevicesModel(*model);
}

// --- App menu integration --------------------------------------------------

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest, AppMenuOpenTab) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser());
  ASSERT_EQ(2u, items.size());
  const GURL expected_url = items[1].url();

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  const std::optional<size_t> other_device_tabs_index =
      app_menu_model->GetIndexOfCommandId(
          AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(other_device_tabs_index.has_value());
  ui::MenuModel* submenu =
      app_menu_model->GetSubmenuModelAt(other_device_tabs_index.value());
  ASSERT_NE(nullptr, submenu);
  ASSERT_EQ(2u, submenu->GetItemCount());

  const int tab_count = browser()->tab_strip_model()->count();
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  submenu->ActivatedAt(1);

  EXPECT_EQ(tab_count + 1, browser()->tab_strip_model()->count());
  EXPECT_EQ(
      expected_url,
      browser()->tab_strip_model()->GetActiveWebContents()->GetVisibleURL());
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_OTHER_DEVICE_TAB, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OpenOtherDeviceTab", 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "WrenchMenu_OpenRecentTabFromDevice"));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest, AppMenuPlacement) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());

  const std::optional<size_t> other_device_tabs_index =
      app_menu_model->GetIndexOfCommandId(
          AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  const std::optional<size_t> history_index =
      app_menu_model->GetIndexOfCommandId(
          AppMenuModel::kRecentTabsMenuPlaceholder);
  ASSERT_TRUE(other_device_tabs_index.has_value());
  ASSERT_TRUE(history_index.has_value());
  // "Other device tabs" sits directly below "History".
  EXPECT_EQ(history_index.value() + 1, other_device_tabs_index.value());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU),
            app_menu_model->GetLabelAt(other_device_tabs_index.value()));
  EXPECT_FALSE(
      app_menu_model->GetIconAt(other_device_tabs_index.value()).IsEmpty());
  EXPECT_EQ(
      AppMenuModel::kOtherDeviceTabsMenuItem,
      app_menu_model->GetElementIdentifierAt(other_device_tabs_index.value()));
  // The row must be enabled or the views layer will not open the submenu.
  EXPECT_TRUE(app_menu_model->IsEnabledAt(other_device_tabs_index.value()));
  EXPECT_NE(nullptr,
            app_menu_model->GetSubmenuModelAt(other_device_tabs_index.value()));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       NoAppMenuRowInIncognito) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  std::unique_ptr<AppMenuModel> app_menu_model =
      CreateAppMenuModel(incognito_browser);

  EXPECT_FALSE(
      app_menu_model
          ->GetIndexOfCommandId(AppMenuModel::kOtherDeviceTabsMenuPlaceholder)
          .has_value());
  EXPECT_TRUE(
      RecentTabsBuilder::BuildOtherDeviceTabs(incognito_browser).empty());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class OtherDeviceTabsSubMenuModelDiceDisabledTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    OtherDeviceTabsSubMenuModelTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII("allow-browser-signin", "false");
  }
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDiceDisabledTest,
                       AppMenuRowHiddenWhenHistoryOrTabSyncOff) {
  Profile* profile = browser()->GetProfile();
  ASSERT_FALSE(AccountConsistencyModeManager::IsDiceEnabledForProfile(profile));
  SignIn();
  ASSERT_EQ(
      signin::SignedInState::kSignedIn,
      signin::GetSignedInState(IdentityManagerFactory::GetForProfile(profile)));

  SetTabSyncSelected(false);
  SetHistorySyncSelected(false);
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(profile));
  EXPECT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

  SetTabSyncSelected(true);
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(profile));

  SetTabSyncSelected(false);
  SetHistorySyncSelected(true);
  EXPECT_EQ(remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden,
            remote_tabs_menu_util::GetOtherDeviceTabsMenuState(profile));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// --- Device tab visibility filtering ---------------------------------------

class OtherDeviceTabsSubMenuModelDeviceVisibilityTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelDeviceVisibilityTest() {
    visibility_feature_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

class OtherDeviceTabsSubMenuModelDeviceVisibilityFlagOffTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelDeviceVisibilityFlagOffTest() {
    visibility_feature_.InitAndDisableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       FiltersHiddenDevicesAndKeepsZeroTabVisibleDevices) {
  SetUpSignedInWithTabSync();
  const base::Time now = base::Time::Now();
  // Register 4 sessions:
  // - visible_tabbed (1 tab)
  // - hidden_tabbed (1 tab)
  // - visible_empty (0 tabs)
  // - hidden_empty (0 tabs)
  RegisterDeviceWithTabUrl("visible_tabbed", "Visible Tabbed",
                           "https://visible.example.com", "Visible Tab",
                           now - base::Minutes(40));
  RegisterDeviceWithTabUrl("hidden_tabbed", "Hidden Tabbed",
                           "https://hidden.example.com", "Hidden Tab",
                           now - base::Minutes(30));
  RegisterEmptyDevice("visible_empty", "Visible Empty",
                      now - base::Minutes(20));
  RegisterEmptyDevice("hidden_empty", "Hidden Empty", now - base::Minutes(10));

  device_info_tracker()->Add(BuildDeviceInfo("visible_off_guid", "Visible Off",
                                             now - base::Minutes(5),
                                             /*has_sessions=*/false));
  device_info_tracker()->Add(BuildDeviceInfo("hidden_off_guid", "Hidden Off",
                                             now - base::Minutes(2),
                                             /*has_sessions=*/false));

  SetDeviceVisibility("hidden_tabbed",
                      sync_sessions::SessionVisibility::kHidden);
  SetDeviceVisibility("hidden_empty",
                      sync_sessions::SessionVisibility::kHidden);
  SetDeviceVisibility("hidden_off_guid",
                      sync_sessions::SessionVisibility::kHidden);

  const std::u16string manage_visibility_label =
      l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY);
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                             u"Visible Empty"),
                  u"", u"Visible Tabbed", u"Visible Tab", u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Visible Off"),
                  u"", manage_visibility_label));

  // Unhiding a session triggers a live rebuild and restores it to the menu.
  TestMenuModelDelegate delegate(model.get());
  const int initial_changes = delegate.structure_changes();
  SetDeviceVisibility("hidden_tabbed",
                      sync_sessions::SessionVisibility::kVisible);
  EXPECT_EQ(initial_changes + 1, delegate.structure_changes());
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                             u"Visible Empty"),
                  u"", u"Hidden Tabbed", u"Hidden Tab", u"", u"Visible Tabbed",
                  u"Visible Tab", u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Visible Off"),
                  u"", manage_visibility_label));

  // Unhiding a history-sync-off device also triggers a live rebuild and
  // restores it in recency order.
  SetDeviceVisibility("hidden_off_guid",
                      sync_sessions::SessionVisibility::kVisible);
  EXPECT_EQ(initial_changes + 2, delegate.structure_changes());
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                             u"Visible Empty"),
                  u"", u"Hidden Tabbed", u"Hidden Tab", u"", u"Visible Tabbed",
                  u"Visible Tab", u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Hidden Off"),
                  u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Visible Off"),
                  u"", manage_visibility_label));

  // Hiding a visible session triggers a live rebuild and removes it.
  SetDeviceVisibility("visible_tabbed",
                      sync_sessions::SessionVisibility::kHidden);
  EXPECT_EQ(initial_changes + 3, delegate.structure_changes());
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                             u"Visible Empty"),
                  u"", u"Hidden Tabbed", u"Hidden Tab", u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Hidden Off"),
                  u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Visible Off"),
                  u"", manage_visibility_label));

  // Hiding a visible history-sync-off device also triggers a live rebuild and
  // removes it.
  SetDeviceVisibility("visible_off_guid",
                      sync_sessions::SessionVisibility::kHidden);
  EXPECT_EQ(initial_changes + 4, delegate.structure_changes());
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                             u"Visible Empty"),
                  u"", u"Hidden Tabbed", u"Hidden Tab", u"",
                  l10n_util::GetStringFUTF16(
                      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Hidden Off"),
                  u"", manage_visibility_label));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       InlineTabCapExcludesHiddenDevices) {
  SetUpSignedInWithTabSync();
  RegisterDevices({12, 12, 12, 0});

  // Divider + "Manage device tabs visibility" footer row appended when
  // connected with `kDeviceTabVisibilitySettings` enabled.
  constexpr size_t kFooterItemCount = 2u;

  // 4 visible devices (3 tabbed + 1 empty) -> 3 inline tabs + 9 in flyout per
  // tabbed device.
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  // 0-tab device (title + divider) + 3 tabbed devices (title + 3 inline +
  // flyout + divider each, minus trailing divider) + footer.
  ASSERT_EQ(2u + 3u * (3u + 3u) - 1u + kFooterItemCount, model->GetItemCount());
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 9),
      model->GetLabelAt(6));

  // Hide the 0-open-tab device -> 3 visible devices -> 5 inline tabs + 7 in
  // flyout.
  SetDeviceVisibility(SessionTag(3), sync_sessions::SessionVisibility::kHidden);
  model = CreateModel();
  ASSERT_EQ(3u * (5u + 3u) - 1u + kFooterItemCount, model->GetItemCount());
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 7),
      model->GetLabelAt(6));

  // Hide 1 tabbed device -> 2 visible devices -> still 5 inline tabs + 7 in
  // flyout.
  SetDeviceVisibility(SessionTag(0), sync_sessions::SessionVisibility::kHidden);
  model = CreateModel();
  ASSERT_EQ(2u * (5u + 3u) - 1u + kFooterItemCount, model->GetItemCount());
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 7),
      model->GetLabelAt(6));

  // Hide 1 more tabbed device -> 1 visible device -> 10 inline tabs + 2 in
  // flyout.
  SetDeviceVisibility(SessionTag(1), sync_sessions::SessionVisibility::kHidden);
  model = CreateModel();
  ASSERT_EQ(12u + kFooterItemCount, model->GetItemCount());
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 2),
      model->GetLabelAt(11));
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
    AllDevicesHiddenShowsNoDevicesListedAndManageVisibility) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1, 0});

  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  // Hiding one device keeps showing tabs.
  SetDeviceVisibility(SessionTag(0), sync_sessions::SessionVisibility::kHidden);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  // Hiding the remaining device keeps the row visible with the all-hidden
  // placeholder and manage visibility command.
  SetDeviceVisibility(SessionTag(1), sync_sessions::SessionVisibility::kHidden);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));

  // A newly signed-in visible device switches back to showing tabs.
  RegisterDeviceWithTabUrl("new_device_tag", "New Laptop",
                           "https://new.example.com", "New Tab");
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(u"New Laptop", u"New Tab", u"",
                  l10n_util::GetStringUTF16(
                      IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY)));

  // Hiding the newly added device returns to the all-hidden state.
  SetDeviceVisibility("new_device_tag",
                      sync_sessions::SessionVisibility::kHidden);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));

  // A visible history-sync-off device returns to showing tabs.
  device_info_tracker()->Add(BuildDeviceInfo(
      "off_guid", "iPad Air", base::Time::Now(), /*has_sessions=*/false));
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
  // Header + divider + manage visibility footer.
  EXPECT_EQ(3u, CreateModel()->GetItemCount());

  // Hiding that history-sync-off device returns to the all-hidden state.
  SetDeviceVisibility("off_guid", sync_sessions::SessionVisibility::kHidden);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));

  // Deleting the last visible device while hidden devices remain returns to
  // the all-hidden state.
  SetDeviceVisibility(SessionTag(0),
                      sync_sessions::SessionVisibility::kVisible);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
  DeleteDevice(0);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       HistorySyncOffOnlyAllHiddenShowsNoDevicesListed) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  // With 0 remote devices, the state stays `kShowingTabs`.
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  std::unique_ptr<syncer::DeviceInfo> off_device = BuildDeviceInfo(
      "off_guid", "iPad Air", base::Time::Now(), /*has_sessions=*/false);
  const syncer::DeviceInfo* off_device_ptr = off_device.get();
  device_info_tracker()->Add(std::move(off_device));
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  SetDeviceVisibility("off_guid", sync_sessions::SessionVisibility::kHidden);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));

  SetDeviceVisibility("off_guid", sync_sessions::SessionVisibility::kVisible);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  // Removing the last hidden device without clearing its visibility pref
  // returns to the 0-device `kShowingTabs` state.
  SetDeviceVisibility("off_guid", sync_sessions::SessionVisibility::kHidden);
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));
  device_info_tracker()->Remove(off_device_ptr);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
  ExpectZeroOtherDevicesModel(*CreateModel());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       DeletingLastHiddenSessionTransitionsToZeroDevices) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  SetDeviceVisibility(SessionTag(0), sync_sessions::SessionVisibility::kHidden);
  ASSERT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));

  // Deleting the last hidden session without clearing its visibility pref
  // returns to the 0-device `kShowingTabs` state.
  DeleteDevice(0);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));
  ExpectZeroOtherDevicesModel(*CreateModel());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       RebuildsLiveAcrossAllDevicesHiddenTransitions) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  TestMenuModelDelegate delegate(model.get());
  const int initial_changes = delegate.structure_changes();
  const std::u16string manage_visibility_label =
      l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY);

  ASSERT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(DeviceName(0), TabTitle(0, 0), u"", manage_visibility_label));

  // Hiding the only device transitions `kShowingTabs` -> `kAllDevicesHidden`
  // and rebuilds the existing model in place.
  SetDeviceVisibility(SessionTag(0), sync_sessions::SessionVisibility::kHidden);
  EXPECT_EQ(initial_changes + 1, delegate.structure_changes());
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                           {ui::MenuModel::TYPE_COMMAND, true}}));
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(l10n_util::GetStringUTF16(
                              IDS_OTHER_DEVICE_TABS_NO_DEVICES_LISTED),
                          manage_visibility_label));
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY, model->GetCommandIdAt(1));

  // Unhiding it transitions `kAllDevicesHidden` -> `kShowingTabs` and restores
  // the device rows and footer in place.
  SetDeviceVisibility(SessionTag(0),
                      sync_sessions::SessionVisibility::kVisible);
  EXPECT_EQ(initial_changes + 2, delegate.structure_changes());
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(
      LabelsInRange(*model, 0, model->GetItemCount()),
      ElementsAre(DeviceName(0), TabTitle(0, 0), u"", manage_visibility_label));
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
    StaleAndWhitespaceHistorySyncOffDevicesIgnoredWhenAllHidden) {
  SetUpSignedInWithTabSync();
  const base::Time now = base::Time::Now();
  RegisterDeviceWithTabUrl("hidden_session", "Hidden Device",
                           "https://hidden.example.com", "Hidden Tab", now);
  SetDeviceVisibility("hidden_session",
                      sync_sessions::SessionVisibility::kHidden);

  device_info_tracker()->Add(BuildDeviceInfo("stale_guid", "Old Phone",
                                             now - base::Days(29),
                                             /*has_sessions=*/false));
  device_info_tracker()->Add(BuildDeviceInfo("whitespace_name_guid", "   ", now,
                                             /*has_sessions=*/false));

  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));
}

class OtherDeviceTabsSubMenuModelDeviceVisibilityDisambiguationTest
    : public OtherDeviceTabsSubMenuModelDeviceVisibilityTest {
 public:
  OtherDeviceTabsSubMenuModelDeviceVisibilityDisambiguationTest() {
    disambiguation_feature_.InitAndEnableFeature(
        syncer::kSyncDisambiguateDeviceNamesWithChannel);
  }

 private:
  base::test::ScopedFeatureList disambiguation_feature_;
};

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelDeviceVisibilityDisambiguationTest,
    HidingCollidingActiveSessionRemovesChannelSuffix) {
  SetUpSignedInWithTabSync();
  const base::Time now = base::Time::Now();
  RegisterDeviceWithTabUrl("active_guid", "Work Laptop", "https://example.com",
                           "Example Tab", now);
  device_info_tracker()->Add(BuildDeviceInfo("active_guid", "Work Laptop", now,
                                             /*has_sessions=*/true,
                                             "Chrome macOS"));
  device_info_tracker()->Add(
      BuildDeviceInfo("off_guid", "Work Laptop", now - base::Minutes(1),
                      /*has_sessions=*/false, "Chrome macOS channel(canary)"));

  const std::u16string expected_disambiguated = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
      l10n_util::GetStringFUTF16(
          IDS_SYNC_DEVICE_NAME_WITH_DISAMBIGUATION_FORMAT, u"Work Laptop",
          l10n_util::GetStringUTF16(IDS_SYNC_DEVICE_NAME_CANARY_CHANNEL)));
  const std::u16string expected_plain = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Work Laptop");

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(u"Work Laptop", model->GetLabelAt(0));
  EXPECT_EQ(expected_disambiguated, model->GetLabelAt(3));

  // Hiding the colliding active session removes the channel suffix from the
  // visible history-sync-off device.
  SetDeviceVisibility("active_guid", sync_sessions::SessionVisibility::kHidden);
  model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(expected_plain, model->GetLabelAt(0));

  // Unhiding the colliding active session restores the channel suffix.
  SetDeviceVisibility("active_guid",
                      sync_sessions::SessionVisibility::kVisible);
  model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(u"Work Laptop", model->GetLabelAt(0));
  EXPECT_EQ(expected_disambiguated, model->GetLabelAt(3));
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelDeviceVisibilityDisambiguationTest,
    HidingCollidingHistorySyncOffDeviceRemovesChannelSuffix) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();
  const base::Time now = base::Time::Now();
  device_info_tracker()->Add(BuildDeviceInfo("off_stable_guid", "Work Laptop",
                                             now, /*has_sessions=*/false,
                                             "Chrome macOS"));
  device_info_tracker()->Add(
      BuildDeviceInfo("off_canary_guid", "Work Laptop", now - base::Minutes(1),
                      /*has_sessions=*/false, "Chrome macOS channel(canary)"));

  const std::u16string expected_disambiguated = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
      l10n_util::GetStringFUTF16(
          IDS_SYNC_DEVICE_NAME_WITH_DISAMBIGUATION_FORMAT, u"Work Laptop",
          l10n_util::GetStringUTF16(IDS_SYNC_DEVICE_NAME_CANARY_CHANNEL)));
  const std::u16string expected_plain = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"Work Laptop");

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(expected_plain, model->GetLabelAt(0));
  EXPECT_EQ(expected_disambiguated, model->GetLabelAt(2));

  // Hiding the colliding history-sync-off device removes the channel suffix
  // from the remaining visible history-sync-off device.
  SetDeviceVisibility("off_stable_guid",
                      sync_sessions::SessionVisibility::kHidden);
  model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(expected_plain, model->GetLabelAt(0));

  // Unhiding it restores the channel suffix.
  SetDeviceVisibility("off_stable_guid",
                      sync_sessions::SessionVisibility::kVisible);
  model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(expected_plain, model->GetLabelAt(0));
  EXPECT_EQ(expected_disambiguated, model->GetLabelAt(2));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityFlagOffTest,
                       FlagOffIgnoresHiddenVisibilityPrefs) {
  SetUpSignedInWithTabSync();
  RegisterDevices({12, 12, 12, 0});
  device_info_tracker()->Add(BuildDeviceInfo(
      "off_guid", "iPad Air", base::Time::Now(), /*has_sessions=*/false));

  // Mark every device hidden in prefs.
  for (size_t i = 0; i < 4; ++i) {
    SetDeviceVisibility(SessionTag(i),
                        sync_sessions::SessionVisibility::kHidden);
  }
  SetDeviceVisibility("off_guid", sync_sessions::SessionVisibility::kHidden);

  // With the feature flag disabled, the row stays visible, all devices are
  // shown, and the 4-device inline tab cap (3) is unchanged.
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kShowingTabs));

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  // 0-tab device (title + divider) + 3 tabbed devices (title + 3 inline +
  // flyout + divider each) + history-sync-off device (title).
  ASSERT_EQ(2u + 3u * 6u + 1u, model->GetItemCount());
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       DeviceName(3)),
            model->GetLabelAt(0));
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 9),
      model->GetLabelAt(6));
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air"),
            model->GetLabelAt(model->GetItemCount() - 1));
}

// --- Footer row: "Manage device tabs visibility" ---------------------------

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       ManageDeviceTabsVisibilityFooterRowWhenConnected) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  const std::optional<size_t> index = app_menu_model->GetIndexOfCommandId(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(index.has_value());
  ui::MenuModel* submenu = app_menu_model->GetSubmenuModelAt(index.value());
  ASSERT_NE(nullptr, submenu);

  VerifyModel(*submenu, {{ui::MenuModel::TYPE_TITLE, false},
                         {ui::MenuModel::TYPE_COMMAND, true},
                         {ui::MenuModel::TYPE_SEPARATOR, true},
                         {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*submenu, 0, 2),
              ElementsAre(DeviceName(0), TabTitle(0, 0)));
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY,
            submenu->GetCommandIdAt(3));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY),
            submenu->GetLabelAt(3));
  EXPECT_FALSE(submenu->GetIconAt(3).IsEmpty());

  const GURL expected_url(chrome::kChromeUIDeviceTabVisibilitySettingsURL);
  content::TestNavigationObserver navigation_observer(expected_url);
  navigation_observer.StartWatchingNewWebContents();
  navigation_observer.WatchExistingWebContents();

  base::HistogramTester histogram_tester;
  submenu->ActivatedAt(3);
  navigation_observer.Wait();

  EXPECT_EQ(expected_url, browser()
                              ->tab_strip_model()
                              ->GetActiveWebContents()
                              ->GetLastCommittedURL());
  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_OTHER_DEVICE_TABS_MANAGE_VISIBILITY,
      1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OtherDeviceTabsManageVisibility", 1);
}

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
    ManageDeviceTabsVisibilityOmittedWhenHiddenOrHistorySyncOff) {
  // Signed out (`kHidden`): submenu is empty.
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Signed in with history sync off (`kHistorySyncOff`): only the opt-in
  // prompt is shown, without the manage visibility footer row.
  SignIn();
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_SYNC_HISTORY, model->GetCommandIdAt(1));
  EXPECT_FALSE(
      model->GetIndexOfCommandId(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY)
          .has_value());
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityTest,
                       ManageDeviceTabsVisibilityOmittedWhenNoDevices) {
  SetUpSignedInWithTabSync();

  // Before initial session sync completes, only the loading placeholder is
  // shown, without the manage visibility footer or a divider.
  std::unique_ptr<OtherDeviceTabsSubMenuModel> loading_model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*loading_model, {{ui::MenuModel::TYPE_TITLE, false}}));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_HISTORY_LOADING),
            loading_model->GetLabelAt(0));

  CompleteInitialSessionSync();

  ExpectZeroOtherDevicesModel(*CreateModel());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class OtherDeviceTabsSubMenuModelDeviceVisibilityCrossDeviceSigninOffTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelDeviceVisibilityCrossDeviceSigninOffTest()
      : OtherDeviceTabsSubMenuModelTest(
            /*enable_feature=*/true,
            /*enable_cross_device_signin=*/false) {
    visibility_feature_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelDeviceVisibilityCrossDeviceSigninOffTest,
    ManageDeviceTabsVisibilityOmittedWhenNoDevices) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();

  ExpectZeroOtherDevicesModel(*CreateModel());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelDeviceVisibilityFlagOffTest,
                       ManageDeviceTabsVisibilityOmittedWhenFlagDisabled) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(DeviceName(0), TabTitle(0, 0)));
  EXPECT_FALSE(
      model->GetIndexOfCommandId(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY)
          .has_value());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelTest,
                       NewBadgeShownWhenRowVisibleAndUsedOnOpenTab) {
  auto& storage = GetNewBadgeStorage();

  // Hidden row (signed out): no impression is recorded.
  ASSERT_TRUE(VerifyAppMenuRowVisible(browser(), /*expected_visible=*/false));
  EXPECT_EQ(
      0,
      storage.ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu).show_count);

  // Visible row: the badge is shown. Building the submenu does not mark the
  // feature used; opening a tab does.
  SetUpSignedInWithTabSync();
  RegisterDevices({1});
  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  const std::optional<size_t> index = app_menu_model->GetIndexOfCommandId(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(index.has_value());
  EXPECT_EQ(ui::NewBadgeType::kNew,
            app_menu_model->GetNewBadgeTypeAt(index.value()));
  ui::MenuModel* submenu = app_menu_model->GetSubmenuModelAt(index.value());
  ASSERT_NE(nullptr, submenu);
  EXPECT_EQ(
      0,
      storage.ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu).used_count);

  ASSERT_EQ(TabTitle(0, 0), submenu->GetLabelAt(1));
  submenu->ActivatedAt(1);
  EXPECT_EQ(
      1,
      storage.ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu).used_count);
}

// --- Top row: "Show tabs from other devices in side panel" -----------------

class OtherDeviceTabsSubMenuModelWithSidePanelTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelWithSidePanelTest() {
    side_panel_feature_.InitAndEnableFeature(
        features::kTabsFromOtherDevicesSidePanel);
  }

 private:
  base::test::ScopedFeatureList side_panel_feature_;
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithSidePanelTest,
                       ShowInSidePanelTopRowWhenConnected) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<AppMenuModel> app_menu_model = CreateAppMenuModel(browser());
  const std::optional<size_t> index = app_menu_model->GetIndexOfCommandId(
      AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(index.has_value());
  ui::MenuModel* submenu = app_menu_model->GetSubmenuModelAt(index.value());
  ASSERT_NE(nullptr, submenu);

  VerifyModel(*submenu, {{ui::MenuModel::TYPE_COMMAND, true},
                         {ui::MenuModel::TYPE_SEPARATOR, true},
                         {ui::MenuModel::TYPE_TITLE, false},
                         {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
            submenu->GetCommandIdAt(0));
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_SHOW_TABS_FROM_OTHER_DEVICES),
      submenu->GetLabelAt(0));
  EXPECT_FALSE(submenu->GetIconAt(0).IsEmpty());
  EXPECT_THAT(LabelsInRange(*submenu, 2, submenu->GetItemCount()),
              ElementsAre(DeviceName(0), TabTitle(0, 0)));

  base::HistogramTester histogram_tester;
  submenu->ActivatedAt(0);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_NE(nullptr, side_panel_ui);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kTabsFromOtherDevices));
  }));
  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction",
      MENU_ACTION_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ShowTabsFromOtherDevicesSidePanel", 1);
  histogram_tester.ExpectUniqueSample("SidePanel.OpenTrigger",
                                      SidePanelOpenTrigger::kAppMenu, 1);
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithSidePanelTest,
                       ShowInSidePanelOmittedWhenHiddenOrHistorySyncOff) {
  // Signed out (`kHidden`): submenu is empty.
  EXPECT_EQ(0u, CreateModel()->GetItemCount());

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Signed in with history sync off (`kHistorySyncOff`): only the opt-in
  // prompt is shown, without the side panel row.
  SignIn();
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_SYNC_HISTORY, model->GetCommandIdAt(1));
  EXPECT_FALSE(
      model->GetIndexOfCommandId(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL)
          .has_value());
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithSidePanelTest,
                       ShowInSidePanelOmittedWhenNoDevices) {
  SetUpSignedInWithTabSync();
  // Before initial session sync completes, only the loading placeholder is
  // shown, without the side panel row or a divider.
  std::unique_ptr<OtherDeviceTabsSubMenuModel> loading_model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*loading_model, {{ui::MenuModel::TYPE_TITLE, false}}));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_HISTORY_LOADING),
            loading_model->GetLabelAt(0));

  CompleteInitialSessionSync();
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(ExpectZeroOtherDevicesModel(*model));
  if (switches::IsCrossDeviceSigninFromDesktopEnabled()) {
    EXPECT_EQ(IDC_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE, model->GetCommandIdAt(1));
  }
  EXPECT_FALSE(
      model->GetIndexOfCommandId(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL)
          .has_value());
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithSidePanelTest,
                       ShowInSidePanelOmittedWhenOnlyRemoteHistorySyncOff) {
  SetUpSignedInWithTabSync();
  CompleteInitialSessionSync();
  device_info_tracker()->Add(BuildDeviceInfo("remote_guid_1", "iPad Air",
                                             base::Time::Now(),
                                             /*has_sessions=*/false));

  // When only remote history-sync-off devices are listed, omit the side panel
  // row and divider so only the device header shows.
  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false}}));
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air"),
            model->GetLabelAt(0));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithSidePanelTest,
                       ShowInSidePanelShownWhenDeviceHasNoOpenTabs) {
  SetUpSignedInWithTabSync();
  RegisterDevices({0});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  ASSERT_NO_FATAL_FAILURE(
      VerifyModel(*model, {{ui::MenuModel::TYPE_COMMAND, true},
                           {ui::MenuModel::TYPE_SEPARATOR, true},
                           {ui::MenuModel::TYPE_TITLE, false}}));
  EXPECT_EQ(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
            model->GetCommandIdAt(0));
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                                       DeviceName(0)),
            model->GetLabelAt(2));
}

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithSidePanelTest,
                       BuildOtherDeviceTabsOmitsSidePanelWithoutSidePanelUI) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  testing::NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(mock_browser, GetProfile())
      .WillByDefault(testing::Return(browser()->GetProfile()));
  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(&mock_browser);
  ASSERT_EQ(2u, items.size());
  EXPECT_EQ(RecentTabItem::Type::kHeader, items[0].type());
  EXPECT_EQ(DeviceName(0), items[0].title());
  EXPECT_EQ(RecentTabItem::Type::kTab, items[1].type());
  EXPECT_EQ(TabTitle(0, 0), items[1].title());
}

class OtherDeviceTabsSubMenuModelWithSidePanelAndVisibilityTest
    : public OtherDeviceTabsSubMenuModelWithSidePanelTest {
 public:
  OtherDeviceTabsSubMenuModelWithSidePanelAndVisibilityTest() {
    visibility_feature_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

IN_PROC_BROWSER_TEST_F(
    OtherDeviceTabsSubMenuModelWithSidePanelAndVisibilityTest,
    OrdersSidePanelRowAndVisibilityFooter) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true},
                       {ui::MenuModel::TYPE_SEPARATOR, true},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_EQ(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
            model->GetCommandIdAt(0));
  EXPECT_THAT(LabelsInRange(*model, 2, 4),
              ElementsAre(DeviceName(0), TabTitle(0, 0)));
  EXPECT_EQ(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY, model->GetCommandIdAt(5));

  // Hiding the only device omits the side panel row and divider, leaving only
  // the all-hidden placeholder and manage visibility command.
  SetDeviceVisibility(SessionTag(0), sync_sessions::SessionVisibility::kHidden);
  EXPECT_TRUE(VerifyMenuState(OtherDeviceTabsMenuState::kAllDevicesHidden));
}

class OtherDeviceTabsSubMenuModelWithoutSidePanelTest
    : public OtherDeviceTabsSubMenuModelTest {
 public:
  OtherDeviceTabsSubMenuModelWithoutSidePanelTest() {
    side_panel_feature_.InitAndDisableFeature(
        features::kTabsFromOtherDevicesSidePanel);
  }

 private:
  base::test::ScopedFeatureList side_panel_feature_;
};

IN_PROC_BROWSER_TEST_F(OtherDeviceTabsSubMenuModelWithoutSidePanelTest,
                       ShowInSidePanelOmittedWhenFlagDisabled) {
  SetUpSignedInWithTabSync();
  RegisterDevices({1});

  std::unique_ptr<OtherDeviceTabsSubMenuModel> model = CreateModel();
  VerifyModel(*model, {{ui::MenuModel::TYPE_TITLE, false},
                       {ui::MenuModel::TYPE_COMMAND, true}});
  EXPECT_THAT(LabelsInRange(*model, 0, model->GetItemCount()),
              ElementsAre(DeviceName(0), TabTitle(0, 0)));
  EXPECT_FALSE(
      model->GetIndexOfCommandId(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL)
          .has_value());
}

}  // namespace
