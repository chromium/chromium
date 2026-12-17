// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ntp_customization/ntp_android_custom_background_service.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/files/scoped_temp_dir.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ntp_customization/android_theme_color_payload_utils.h"
#include "chrome/browser/ntp_customization/ntp_android_background_service_factory.h"
#include "chrome/browser/ntp_customization/ntp_synced_theme_bridge.h"
#include "chrome/browser/ntp_customization/ntp_theme_collection_bridge.h"
#include "chrome/browser/themes/android/theme_utils_android.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync/base/features.h"
#include "components/sync/model/data_type_store.h"
#include "components/sync/protocol/theme_android_specifics.pb.h"
#include "components/sync/protocol/theme_types.pb.h"
#include "components/sync/test/data_type_store_test_util.h"
#include "components/themes/ntp_background_service.h"
#include "components/themes/ntp_custom_background_service_constants.h"
#include "components/themes/ntp_custom_background_service_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"
#include "url/gurl.h"

namespace {

constexpr char kTestBackgroundUrl[] = "https://example.com/bg.png";
constexpr char kTestThumbnailUrl[] = "https://example.com/thumb.png";
constexpr char kTestAttribution1[] = "Attribution 1";
constexpr char kTestAttribution2[] = "Attribution 2";
constexpr char kTestActionUrl[] = "https://example.com/action";
constexpr char kTestCollectionId[] = "collection_id";
constexpr char kTestInvalidUrl[] = "foo";
constexpr char kTestPrefUrl[] = "https://example.com/pref.png";
constexpr char kTestSomeId[] = "some_id";
constexpr char kTestBackdropCollectionId[] = "backdrop_collection";
constexpr char kTestValidUrl[] = "https://example.com/valid.png";
constexpr char kTestValidUrl2[] = "https://example.com/2.png";
constexpr char kTestCollectionIdA[] = "collection_A";
constexpr char kAndroidThemeStorageKey[] = "current_android_theme";
constexpr char kTestImageFileName[] = "test.png";
// Valid theme color IDs (NtpThemeColorId.NTP_COLORS_BLUE and _AQUA).
constexpr int kTestColorId = 1;
// Customize Chrome seed color for `kTestColorId` (Blue).
constexpr SkColor kTestColorSeed = SkColorSetRGB(140, 171, 228);
constexpr int kOtherColorId = 2;
// Any non-zero value marks a synced Chrome color or background as refreshed
// daily.
constexpr int64_t kTestDailyRefreshTimestamp = 1234;
constexpr SkColor kTestCustomColor = SkColorSetRGB(0x12, 0x34, 0x56);

class MockThemeCollectionBridge : public NtpThemeCollectionBridge {
 public:
  MockThemeCollectionBridge() = default;
  ~MockThemeCollectionBridge() override = default;
  MOCK_METHOD(void, OnCustomBackgroundImageUpdated, (), (override));
};

class MockSyncedThemeBridge : public NtpSyncedThemeBridge {
 public:
  MockSyncedThemeBridge() = default;
  ~MockSyncedThemeBridge() override = default;
  MOCK_METHOD(void, OnThemeCollectionUpdated, (bool), (override));
  MOCK_METHOD(void, OnChromeColorSynced, (int, bool), (override));
  MOCK_METHOD(void,
              OnCustomColorSynced,
              (const AndroidCustomThemeColors&),
              (override));
  MOCK_METHOD(void, OnDefaultThemeSynced, (), (override));
  MOCK_METHOD(void, OnThemeSyncReady, (), (override));
};

class MockObserver : public NtpCustomBackgroundServiceObserver {
 public:
  MOCK_METHOD(void, OnCustomBackgroundImageUpdated, (), (override));
  MOCK_METHOD(void, OnNtpCustomBackgroundServiceShuttingDown, (), (override));
};

class MockNtpBackgroundService : public NtpBackgroundService {
 public:
  MockNtpBackgroundService(
      ApplicationLocaleStorage* locale_storage,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
      : NtpBackgroundService(locale_storage, url_loader_factory) {}
  MOCK_METHOD(bool,
              IsValidBackdropCollection,
              (const std::string&),
              (const, override));
};

std::unique_ptr<TestingProfile> MakeTestingProfile(
    ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(
      NtpAndroidBackgroundServiceFactory::GetInstance(),
      base::BindRepeating(
          [](ApplicationLocaleStorage* application_locale_storage,
             scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            return std::make_unique<
                testing::NiceMock<MockNtpBackgroundService>>(
                application_locale_storage, url_loader_factory);
          },
          application_locale_storage, url_loader_factory));
  profile_builder.SetSharedURLLoaderFactory(url_loader_factory);
  return profile_builder.Build();
}

class NtpAndroidCustomBackgroundServiceTest : public testing::Test {
 protected:
  NtpAndroidCustomBackgroundServiceTest()
      : store_(syncer::DataTypeStoreTestUtil::CreateInMemoryStoreForTest()) {}
  ~NtpAndroidCustomBackgroundServiceTest() override = default;

  void SetUp() override {
    profile_ = MakeTestingProfile(
        &locale_storage_,
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_));

    mock_background_service_ = static_cast<MockNtpBackgroundService*>(
        NtpAndroidBackgroundServiceFactory::GetForProfile(profile_.get()));

    service_ = std::make_unique<NtpAndroidCustomBackgroundService>(
        profile_.get(),
        syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(store_.get()));
    service_->AddObserver(&observer_);

    mock_background_service_->AddValidBackdropUrlForTesting(
        GURL(kTestValidUrl));
    mock_background_service_->AddValidBackdropUrlForTesting(
        GURL(kTestValidUrl2));
    EXPECT_CALL(*mock_background_service_,
                IsValidBackdropCollection(testing::_))
        .WillRepeatedly(testing::Return(true));
  }

  void TearDown() override { service_->RemoveObserver(&observer_); }

  sync_pb::ThemeAndroidSpecifics CreateTestThemeSpecifics(
      const std::string& url = kTestValidUrl,
      const std::string& collection_id = kTestCollectionId,
      bool daily_refresh_enabled = false) {
    sync_pb::ThemeAndroidSpecifics specifics;
    specifics.mutable_ntp_background()->set_url(url);
    specifics.mutable_ntp_background()->set_collection_id(collection_id);
    if (daily_refresh_enabled) {
      specifics.mutable_ntp_background()
          ->set_refresh_timestamp_unix_epoch_seconds(
              kTestDailyRefreshTimestamp);
    }
    return specifics;
  }

  sync_pb::ThemeAndroidSpecifics CreateChromeColorSpecifics(
      int color_id,
      bool daily_refresh_enabled = false) {
    sync_pb::ThemeAndroidSpecifics specifics;
    specifics.mutable_chrome_color_info()->set_theme_color_id(color_id);
    if (daily_refresh_enabled) {
      specifics.mutable_chrome_color_info()
          ->set_last_daily_update_timestamp_unix_epoch_millis(
              kTestDailyRefreshTimestamp);
    }
    return specifics;
  }

  // Creates the specifics of a theme that only has the custom color
  // `kTestCustomColor`.
  sync_pb::ThemeAndroidSpecifics CreateCustomColorSpecifics(
      sync_pb::UserColorTheme::BrowserColorVariant variant =
          sync_pb::UserColorTheme::TONAL_SPOT) {
    sync_pb::ThemeAndroidSpecifics specifics;
    specifics.mutable_user_color_theme()->set_color(kTestCustomColor);
    specifics.mutable_user_color_theme()->set_browser_color_variant(variant);
    return specifics;
  }

  // Returns the custom color stored in preferences, if any.
  std::optional<sync_pb::UserColorTheme> GetStoredCustomColor() {
    std::optional<std::string_view> color_payload =
        GetChromeColorDict().FindStr(kNtpAndroidColorPayloadKey);
    return color_payload ? ntp_customization::DecodeColorPayload(*color_payload)
                         : std::nullopt;
  }

  std::unique_ptr<NtpAndroidCustomBackgroundService>
  CreateServiceWithThemeSyncEnabled() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeature(
        syncer::kNewTabPageCustomizationThemeSync);
    return std::make_unique<NtpAndroidCustomBackgroundService>(
        profile_.get(),
        syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(store_.get()));
  }

  // Installs a mock synced theme bridge on `service`, which owns it, and
  // returns it. `service` destroys the mock with itself or when
  // SetSyncedThemeBridgeForTesting(nullptr) detaches it.
  template <typename MockBridge = MockSyncedThemeBridge>
  MockBridge* InstallMockSyncedBridge(
      NtpAndroidCustomBackgroundService* service) {
    std::unique_ptr<MockBridge> bridge = std::make_unique<MockBridge>();
    MockBridge* bridge_ptr = bridge.get();
    service->SetSyncedThemeBridgeForTesting(std::move(bridge));
    return bridge_ptr;
  }

  // Installs a StrictMock synced theme bridge on `service`, so any callback a
  // test doesn't expect fails it.
  testing::StrictMock<MockSyncedThemeBridge>* InstallStrictMockSyncedBridge(
      NtpAndroidCustomBackgroundService* service) {
    return InstallMockSyncedBridge<testing::StrictMock<MockSyncedThemeBridge>>(
        service);
  }

  // Selects kTestValidUrl of kTestCollectionId on this device, as the theme
  // collection picker does once the image's color is known.
  void SelectThemeCollectionImage(bool is_daily_refresh) {
    service_->UpdateThemeCollectionPrefsWithColor(
        GURL(kTestValidUrl), kTestCollectionId,
        /*attribution_line_1=*/std::string(),
        /*attribution_line_2=*/std::string(), /*attribution_action_url=*/GURL(),
        SK_ColorBLUE, is_daily_refresh);
  }

  std::map<std::string, sync_pb::ThemeAndroidSpecifics> ReadAllSyncData() {
    return syncer::DataTypeStoreTestUtil::ReadAllDataAsProtoAndWait<
        sync_pb::ThemeAndroidSpecifics>(*store_);
  }

  // Returns the single theme the service has handed to the sync bridge.
  sync_pb::ThemeAndroidSpecifics ReadSyncedTheme() {
    std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
        ReadAllSyncData();
    EXPECT_EQ(1u, specifics_map.size());
    return specifics_map[kAndroidThemeStorageKey];
  }

  // Returns the preference dictionary describing the current custom
  // background.
  const base::DictValue& GetCustomBackgroundDict() {
    return profile_->GetPrefs()->GetDict(
        prefs::kNtpAndroidCustomBackgroundDict);
  }

  // Returns the preference dictionary describing the current Chrome color or
  // custom color.
  const base::DictValue& GetChromeColorDict() {
    return profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict);
  }

  void AssertSyncResetsToDefault(
      const sync_pb::ThemeAndroidSpecifics& specifics) {
    service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);

    MockSyncedThemeBridge* mock_synced_bridge =
        InstallMockSyncedBridge(service_.get());

    EXPECT_CALL(*mock_synced_bridge, OnDefaultThemeSynced()).Times(1);
    EXPECT_CALL(*mock_synced_bridge, OnChromeColorSynced).Times(0);

    service_->OnThemeChangedFromSync(specifics);

    EXPECT_TRUE(profile_->GetPrefs()
                    ->GetDict(prefs::kNtpAndroidChromeColorDict)
                    .empty());
    EXPECT_FALSE(service_->GetCustomBackground().has_value());

    service_->SetSyncedThemeBridgeForTesting(nullptr);
  }

  // Stores `kTestColorId` with the given daily refresh setting and checks that
  // GetStoredContinuousThemeAndNotify() replays it to the synced theme bridge.
  void ExpectStoredChromeColorReplayed(bool daily_refresh_enabled) {
    std::unique_ptr<NtpAndroidCustomBackgroundService> service =
        CreateServiceWithThemeSyncEnabled();
    service->SetChromeColor(kTestColorId, daily_refresh_enabled);

    testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
        InstallStrictMockSyncedBridge(service.get());
    // Java tells a daily replay apart from a new static color by the daily
    // bit: the local daily refresh may have rotated away from the stored color
    // since.
    EXPECT_CALL(*mock_synced_bridge,
                OnChromeColorSynced(kTestColorId, daily_refresh_enabled));

    service->GetStoredContinuousThemeAndNotify();
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  MockObserver observer_;
  ApplicationLocaleStorage locale_storage_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<syncer::DataTypeStore> store_;
  raw_ptr<MockNtpBackgroundService> mock_background_service_;
  std::unique_ptr<NtpAndroidCustomBackgroundService> service_;
};

TEST_F(NtpAndroidCustomBackgroundServiceTest, RegisterAllPrefs) {
  EXPECT_TRUE(profile_->GetPrefs()->FindPreference(
      prefs::kNtpAndroidCustomBackgroundDict));
  EXPECT_TRUE(profile_->GetPrefs()->FindPreference(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  const PrefService::Preference* pref =
      profile_->GetPrefs()->FindPreference(prefs::kNtpAndroidChromeColorDict);
  EXPECT_TRUE(pref);
  EXPECT_TRUE(pref->GetValue()->is_dict());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest, SetCustomBackgroundInfo) {
  GURL bg_url(kTestBackgroundUrl);
  GURL thumb_url(kTestThumbnailUrl);
  std::string attr1 = kTestAttribution1;
  std::string attr2 = kTestAttribution2;
  GURL action_url(kTestActionUrl);
  std::string collection_id = kTestCollectionId;

  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);
  mock_background_service_->AddValidBackdropUrlForTesting(bg_url);

  service_->SetCustomBackgroundInfo(bg_url, thumb_url, attr1, attr2, action_url,
                                    collection_id);

  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, bg_url);
  EXPECT_EQ(bg->collection_id, collection_id);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SetCustomBackgroundURLInvalidURL) {
  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(2);

  const GURL kInvalidUrl(kTestInvalidUrl);
  const GURL kValidUrl(kTestValidUrl);

  mock_background_service_->AddValidBackdropUrlForTesting(kValidUrl);

  service_->SetCustomBackgroundInfo(kValidUrl, GURL(), "", "", GURL(), "");
  EXPECT_TRUE(service_->GetCustomBackground().has_value());

  service_->SetCustomBackgroundInfo(kInvalidUrl, GURL(), "", "", GURL(), "");
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest, UpdatingPrefUpdatesNtpTheme) {
  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);

  const GURL kUrl(kTestPrefUrl);
  base::DictValue background_info;
  background_info.Set(kNtpCustomBackgroundURL, kUrl.spec());
  background_info.Set(kNtpCustomBackgroundCollectionId, kTestSomeId);
  background_info.Set(kNtpCustomBackgroundRefreshTimestamp, 1);

  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(background_info));

  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, kUrl);
  EXPECT_EQ(bg->collection_id, kTestSomeId);
  EXPECT_TRUE(bg->daily_refresh_enabled);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest, ResetCustomBackgroundInfo) {
  GURL bg_url(kTestBackgroundUrl);
  mock_background_service_->AddValidBackdropUrlForTesting(bg_url);
  service_->SetCustomBackgroundInfo(bg_url, GURL(), "", "", GURL(), "");

  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);
  service_->ResetCustomBackgroundInfo();

  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  EXPECT_FALSE(bg.has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest, SelectLocalBackgroundImage) {
  service_->SelectLocalBackgroundImage(base::FilePath());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest, UpdateBackgroundFromSync) {
  profile_->GetPrefs()->SetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice, true);

  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);
  service_->UpdateBackgroundFromSync();

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SetCustomBackgroundInfo_BackdropCollection) {
  std::string collection_id = kTestBackdropCollectionId;
  EXPECT_CALL(*mock_background_service_,
              IsValidBackdropCollection(collection_id))
      .WillOnce(testing::Return(true));

  service_->SetCustomBackgroundInfo(GURL(), GURL(), "", "", GURL(),
                                    collection_id);

  GURL expected_url = mock_background_service_->GetNextImageURLForTesting();
  EXPECT_TRUE(test_url_loader_factory_.IsPending(expected_url.spec()));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SetCustomBackgroundInfo_ForcedRefresh) {
  profile_->GetPrefs()->SetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice, true);
  profile_->GetPrefs()->ClearPref(prefs::kNtpAndroidCustomBackgroundDict);

  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);
  service_->SetCustomBackgroundInfo(GURL(), GURL(), "", "", GURL(), "");

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       RefreshBackgroundIfNeeded_EmptyPrefs) {
  profile_->GetPrefs()->ClearPref(prefs::kNtpAndroidCustomBackgroundDict);
  // This should safely early-return and NOT crash.
  service_->RefreshBackgroundIfNeeded();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       RefreshBackgroundIfNeeded_FetchesNextImage_ForDailyRefresh) {
  service_->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId, kTestAttribution1,
      kTestAttribution2, GURL(kTestActionUrl), SK_ColorRED,
      /*is_daily_refresh=*/true);
  ASSERT_TRUE(service_->GetCustomBackground().has_value());
  ASSERT_TRUE(service_->GetCustomBackground()->daily_refresh_enabled);

  service_->RefreshBackgroundIfNeeded();

  GURL expected_url = mock_background_service_->GetNextImageURLForTesting();
  EXPECT_TRUE(test_url_loader_factory_.IsPending(expected_url.spec()));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       RefreshBackgroundIfNeeded_DoesNotFetch_ForSyncedStaticImage) {
  // Java requests the next image based on SharedPreferences, which may still
  // hold the local daily refresh while the synced static image downloads. The
  // stored background has no next image, so no request is made.
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());
  ASSERT_TRUE(service_->GetCustomBackground().has_value());
  ASSERT_FALSE(service_->GetCustomBackground()->daily_refresh_enabled);

  service_->RefreshBackgroundIfNeeded();

  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifyAboutBackgrounds_RoutesToThemeCollectionBridge_OnStaticImage) {
  MockThemeCollectionBridge mock_theme_bridge;
  service_->SetThemeCollectionBridge(&mock_theme_bridge);
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  EXPECT_CALL(mock_theme_bridge, OnCustomBackgroundImageUpdated()).Times(1);
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(testing::_))
      .Times(0);

  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    NotifyAboutBackgrounds_RoutesToThemeCollectionBridge_OnInitialDailyRefreshSetup) {
  MockThemeCollectionBridge mock_theme_bridge;
  service_->SetThemeCollectionBridge(&mock_theme_bridge);
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  EXPECT_CALL(mock_theme_bridge, OnCustomBackgroundImageUpdated()).Times(1);
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(testing::_))
      .Times(0);

  // Initial setup sets an empty URL for the collection.
  service_->SetCustomBackgroundInfo(GURL(), GURL(), "", "", GURL(),
                                    kTestCollectionId);

  // Simulate arrival of first collection image. Since initial URL was empty,
  // IsNextThemeCollectionImage returns false, routing to
  // theme_collection_bridge_.
  base::DictValue background_info;
  background_info.Set(kNtpCustomBackgroundURL, kTestValidUrl);
  background_info.Set(kNtpCustomBackgroundCollectionId, kTestCollectionId);
  background_info.Set(kNtpCustomBackgroundRefreshTimestamp, 1);
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(background_info));

  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    NotifyAboutBackgrounds_RoutesToSyncedThemeBridge_OnNextDailyRefreshCycle) {
  MockThemeCollectionBridge mock_theme_bridge;
  service_->SetThemeCollectionBridge(&mock_theme_bridge);
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  // Setup initial active daily refresh with an empty URL first.
  service_->SetCustomBackgroundInfo(GURL(), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  base::DictValue initial_info;
  initial_info.Set(kNtpCustomBackgroundURL, kTestValidUrl);
  initial_info.Set(kNtpCustomBackgroundCollectionId, kTestCollectionId);
  initial_info.Set(kNtpCustomBackgroundRefreshTimestamp, 1);
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(initial_info));

  testing::Mock::VerifyAndClearExpectations(&mock_theme_bridge);
  testing::Mock::VerifyAndClearExpectations(mock_synced_bridge);

  EXPECT_CALL(mock_theme_bridge, OnCustomBackgroundImageUpdated()).Times(0);
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/false))
      .Times(1);

  // Simulate subsequent daily refresh cycle image arrival.
  base::DictValue background_info;
  background_info.Set(kNtpCustomBackgroundURL, kTestValidUrl2);
  background_info.Set(kNtpCustomBackgroundCollectionId, kTestCollectionId);
  background_info.Set(kNtpCustomBackgroundRefreshTimestamp, 2);
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(background_info));

  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifyAboutBackgrounds_NullBridgesSafety) {
  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
  // Should safely execute without crashing.
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnNextCollectionImageAvailable_IgnoredWhenNoActiveBackground) {
  service_->ResetCustomBackgroundInfo();
  service_->OnNextCollectionImageAvailable();
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnNextCollectionImageAvailable_IgnoredWhenDailyRefreshDisabled) {
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  CollectionImage next_img;
  next_img.collection_id = kTestCollectionId;
  next_img.image_url = GURL(kTestValidUrl2);
  mock_background_service_->SetNextCollectionImageForTesting(next_img);

  service_->OnNextCollectionImageAvailable();
  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, GURL(kTestValidUrl));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnNextCollectionImageAvailable_IgnoredWhenCollectionIdMismatch) {
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  CollectionImage next_img;
  next_img.collection_id = kTestCollectionIdA;
  next_img.image_url = GURL(kTestValidUrl2);
  mock_background_service_->SetNextCollectionImageForTesting(next_img);

  service_->OnNextCollectionImageAvailable();
  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->collection_id, kTestCollectionId);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       ActiveCustomBackground_StateTransitionsAndReset) {
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  EXPECT_TRUE(service_->GetCustomBackground().has_value());

  service_->SelectLocalBackgroundImage(base::FilePath());
  // Local selection should clear theme collection background.
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest, GetNextRefreshTimestamp) {
  EXPECT_EQ(INT_MAX, service_->GetNextRefreshTimestamp());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_WithValidBackgroundSpecifics) {
  sync_pb::ThemeAndroidSpecifics specifics;
  specifics.mutable_ntp_background()->set_url(kTestValidUrl);
  specifics.mutable_ntp_background()->set_collection_id(kTestCollectionId);
  specifics.mutable_ntp_background()->set_attribution_line_1(kTestAttribution1);
  specifics.mutable_ntp_background()->set_attribution_line_2(kTestAttribution2);
  specifics.mutable_ntp_background()->set_attribution_action_url(
      kTestActionUrl);

  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);

  service_->OnThemeChangedFromSync(specifics);

  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, GURL(kTestValidUrl));
  EXPECT_EQ(bg->collection_id, kTestCollectionId);
  EXPECT_EQ(bg->custom_background_attribution_line_1, kTestAttribution1);
  EXPECT_EQ(bg->custom_background_attribution_line_2, kTestAttribution2);
  EXPECT_EQ(bg->custom_background_attribution_action_url, GURL(kTestActionUrl));
  EXPECT_FALSE(bg->daily_refresh_enabled);

  const base::Value* pref = profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict);
  ASSERT_TRUE(pref != nullptr && pref->is_dict());
  EXPECT_EQ(kTestValidUrl,
            *pref->GetDict().FindString(kNtpCustomBackgroundURL));
  EXPECT_EQ(kTestCollectionId,
            *pref->GetDict().FindString(kNtpCustomBackgroundCollectionId));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_WithEmptyBackgroundSpecifics_ClearsPref) {
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  EXPECT_TRUE(service_->GetCustomBackground().has_value());

  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(1);

  sync_pb::ThemeAndroidSpecifics empty_specifics;
  service_->OnThemeChangedFromSync(empty_specifics);

  EXPECT_FALSE(service_->GetCustomBackground().has_value());
  const base::Value* pref = profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict);
  EXPECT_TRUE(pref == nullptr || pref->GetDict().empty());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_SameBackground_KeepsActiveBackground) {
  sync_pb::ThemeAndroidSpecifics specifics = CreateTestThemeSpecifics();
  specifics.mutable_ntp_background()->set_attribution_line_1(kTestAttribution1);
  service_->OnThemeChangedFromSync(specifics);

  // E.g. MergeFullSyncData() handing over the theme that was already applied.
  // Re-applying it would drop the active background, so the color update
  // below would rebuild the preference dictionary and lose the attribution.
  service_->OnThemeChangedFromSync(specifics);

  SelectThemeCollectionImage(/*is_daily_refresh=*/false);

  const base::DictValue& dict = GetCustomBackgroundDict();
  EXPECT_EQ(kTestAttribution1,
            *dict.FindString(kNtpCustomBackgroundAttributionLine1));
  EXPECT_EQ(SK_ColorBLUE,
            static_cast<SkColor>(*dict.FindInt(kNtpCustomBackgroundMainColor)));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_DailyBackgroundOtherImage_DoesNotNotifyBridge) {
  SelectThemeCollectionImage(/*is_daily_refresh=*/true);

  InstallStrictMockSyncedBridge(service_.get());

  // Daily refresh rotates the image on each device, so a daily collection
  // replayed by sync, or chosen on another device, is the same theme whichever
  // image and main color it currently shows.
  sync_pb::ThemeAndroidSpecifics specifics = CreateTestThemeSpecifics(
      kTestValidUrl2, kTestCollectionId, /*daily_refresh_enabled=*/true);
  specifics.mutable_ntp_background()->set_main_color(SK_ColorRED);
  service_->OnThemeChangedFromSync(specifics);

  const base::DictValue& dict = GetCustomBackgroundDict();
  EXPECT_EQ(kTestValidUrl, *dict.FindString(kNtpCustomBackgroundURL));
  EXPECT_EQ(SK_ColorBLUE,
            static_cast<SkColor>(*dict.FindInt(kNtpCustomBackgroundMainColor)));
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    OnThemeChangedFromSync_SameBackgroundDailyRefreshChanged_NotifiesBridge) {
  SelectThemeCollectionImage(/*is_daily_refresh=*/false);

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());

  // Turning daily refresh on for the current image on another device.
  sync_pb::ThemeAndroidSpecifics specifics = CreateTestThemeSpecifics(
      kTestValidUrl, kTestCollectionId, /*daily_refresh_enabled=*/true);
  specifics.mutable_ntp_background()->set_main_color(SK_ColorBLUE);
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));
  service_->OnThemeChangedFromSync(specifics);
  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_TRUE(bg->daily_refresh_enabled);
  testing::Mock::VerifyAndClearExpectations(mock_synced_bridge);

  // Turning it off again.
  specifics.mutable_ntp_background()
      ->clear_refresh_timestamp_unix_epoch_seconds();
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));
  service_->OnThemeChangedFromSync(specifics);
  bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_FALSE(bg->daily_refresh_enabled);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_DailyBackgroundOtherCollection_NotifiesBridge) {
  SelectThemeCollectionImage(/*is_daily_refresh=*/true);

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());

  // Another collection is another theme, with daily refresh as well.
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics(
      kTestValidUrl, kTestCollectionIdA, /*daily_refresh_enabled=*/true));

  std::optional<CustomBackground> bg = service_->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(kTestCollectionIdA, bg->collection_id);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_SameBackgroundAfterLocalImage_KeepsLocalImage) {
  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());
  testing::Mock::VerifyAndClearExpectations(mock_synced_bridge);

  // A local image is not pushed to sync and leaves the last synced theme in
  // preferences, so MergeFullSyncData() handing over that same server theme
  // must not overwrite the local image.
  service_->SelectLocalBackgroundImage(base::FilePath());
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));

  // A background newly chosen on another device does.
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));
  sync_pb::ThemeAndroidSpecifics other_specifics = CreateTestThemeSpecifics();
  other_specifics.mutable_ntp_background()->set_url(kTestValidUrl2);
  service_->OnThemeChangedFromSync(other_specifics);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_SameChromeColor_DoesNotNotifyBridge) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);

  InstallStrictMockSyncedBridge(service_.get());

  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kTestColorId));

  EXPECT_EQ(profile_->GetPrefs()
                ->GetDict(prefs::kNtpAndroidChromeColorDict)
                .FindInt(kNtpAndroidThemeColorIdKey),
            kTestColorId);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_DailyChromeColorOtherColor_DoesNotNotifyBridge) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/true);

  InstallStrictMockSyncedBridge(service_.get());

  // Daily refresh rotates the color on each device, so a daily color replayed
  // by sync, or chosen on another device, is the same theme whichever color it
  // currently shows.
  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(
      kOtherColorId, /*daily_refresh_enabled=*/true));

  EXPECT_EQ(GetChromeColorDict().FindInt(kNtpAndroidThemeColorIdKey),
            kTestColorId);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    OnThemeChangedFromSync_SameChromeColorDailyRefreshChanged_NotifiesBridge) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());

  // Turning daily refresh on for the current color on another device.
  EXPECT_CALL(
      *mock_synced_bridge,
      OnChromeColorSynced(kTestColorId, /*daily_refresh_enabled=*/true));
  service_->OnThemeChangedFromSync(
      CreateChromeColorSpecifics(kTestColorId, /*daily_refresh_enabled=*/true));
  EXPECT_TRUE(GetChromeColorDict().contains(
      kNtpAndroidThemeColorDailyRefreshTimestampKey));

  // Turning it off again.
  EXPECT_CALL(
      *mock_synced_bridge,
      OnChromeColorSynced(kTestColorId, /*daily_refresh_enabled=*/false));
  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kTestColorId));
  EXPECT_FALSE(GetChromeColorDict().contains(
      kNtpAndroidThemeColorDailyRefreshTimestampKey));
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_SameChromeColorAfterLocalImage_KeepsLocalImage) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  service_->SelectLocalBackgroundImage(base::FilePath());

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());

  // A local image is not pushed to sync, so MergeFullSyncData() hands over the
  // color chosen before it. That must not overwrite the local image.
  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kTestColorId));
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));

  // A color newly chosen on another device does.
  EXPECT_CALL(
      *mock_synced_bridge,
      OnChromeColorSynced(kOtherColorId, /*daily_refresh_enabled=*/false));
  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kOtherColorId));
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_DefaultThemeAfterLocalImage_KeepsLocalImage) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  service_->SelectLocalBackgroundImage(base::FilePath());

  InstallStrictMockSyncedBridge(service_.get());

  // Like a replay of the color chosen before the local image, the default
  // theme must not overwrite it, whichever theme the local image replaced.
  service_->OnThemeChangedFromSync(sync_pb::ThemeAndroidSpecifics());

  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_DefaultThemeAlreadyApplied_DoesNotNotifyBridge) {
  InstallStrictMockSyncedBridge(service_.get());

  service_->OnThemeChangedFromSync(sync_pb::ThemeAndroidSpecifics());

  EXPECT_FALSE(service_->GetCustomBackground().has_value());
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifyAboutBackgrounds_RoutesToSyncedThemeBridge_OnSyncUpdate) {
  MockThemeCollectionBridge mock_theme_bridge;
  service_->SetThemeCollectionBridge(&mock_theme_bridge);
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  EXPECT_CALL(mock_theme_bridge, OnCustomBackgroundImageUpdated()).Times(0);
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true))
      .Times(1);

  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());

  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_ThemeCollection) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();

  // Simulate an existing synced background already saved in preferences.
  service->OnThemeChangedFromSync(CreateTestThemeSpecifics());
  ASSERT_TRUE(service->GetCustomBackground().has_value());

  // Nothing changed in preferences, so the generic observers aren't notified.
  service->AddObserver(&observer_);
  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service.get());
  EXPECT_CALL(observer_, OnCustomBackgroundImageUpdated()).Times(0);
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));

  service->GetStoredContinuousThemeAndNotify();

  service->RemoveObserver(&observer_);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_ChromeColor) {
  ExpectStoredChromeColorReplayed(/*daily_refresh_enabled=*/false);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_DailyChromeColor) {
  ExpectStoredChromeColorReplayed(/*daily_refresh_enabled=*/true);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_DefaultTheme) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();

  // A reset from sync leaves no user value in either dictionary.
  service->OnThemeChangedFromSync(sync_pb::ThemeAndroidSpecifics());
  ASSERT_FALSE(profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict));

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service.get());
  EXPECT_CALL(*mock_synced_bridge, OnDefaultThemeSynced());

  service->GetStoredContinuousThemeAndNotify();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_InvalidBackgroundDict_DoesNotNotify) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();

  // A dictionary that exists but doesn't describe a valid background (e.g.
  // partially written) is neither a theme collection nor the default theme.
  base::DictValue invalid_info;
  invalid_info.Set(kNtpCustomBackgroundURL, kTestInvalidUrl);
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(invalid_info));
  ASSERT_FALSE(service->GetCustomBackground().has_value());

  InstallStrictMockSyncedBridge(service.get());
  service->GetStoredContinuousThemeAndNotify();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_LocalToDevice_DoesNotNotify) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();

  service->SelectLocalBackgroundImage(base::FilePath());
  ASSERT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));

  InstallStrictMockSyncedBridge(service.get());
  service->GetStoredContinuousThemeAndNotify();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_CustomColor) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();
  service->OnThemeChangedFromSync(
      CreateCustomColorSpecifics(sync_pb::UserColorTheme::NEUTRAL));
  ASSERT_TRUE(GetStoredCustomColor().has_value());

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service.get());
  EXPECT_CALL(*mock_synced_bridge,
              OnCustomColorSynced(GenerateAndroidCustomThemeColors(
                  kTestCustomColor, ui::mojom::BrowserColorVariant::kNeutral)));

  service->GetStoredContinuousThemeAndNotify();
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    GetStoredContinuousThemeAndNotify_UndecodableCustomColor_IsDefaultTheme) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();
  base::DictValue color_dict;
  color_dict.Set(kNtpAndroidColorPayloadKey, "not a payload");
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidChromeColorDict,
                                std::move(color_dict));

  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service.get());
  EXPECT_CALL(*mock_synced_bridge, OnDefaultThemeSynced());

  service->GetStoredContinuousThemeAndNotify();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       GetStoredContinuousThemeAndNotify_FeatureDisabled_DoesNotNotify) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(syncer::kNewTabPageCustomizationThemeSync);
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      std::make_unique<NtpAndroidCustomBackgroundService>(
          profile_.get(),
          syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(
              store_.get()));

  // Simulate an existing background already saved in preferences.
  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                   kTestCollectionId);
  ASSERT_TRUE(service->GetCustomBackground().has_value());

  InstallStrictMockSyncedBridge(service.get());
  service->GetStoredContinuousThemeAndNotify();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifyAboutBackgrounds_RoutesPrefetchAfterSync_AsNotSync) {
  MockThemeCollectionBridge mock_theme_bridge;
  service_->SetThemeCollectionBridge(&mock_theme_bridge);
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true))
      .Times(1);
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());
  testing::Mock::VerifyAndClearExpectations(mock_synced_bridge);

  // The user then enables daily refresh for another collection locally. The
  // first image is the initial setup, the second one is a pre-fetch. Neither
  // may be reported as a sync update.
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true))
      .Times(0);
  EXPECT_CALL(mock_theme_bridge, OnCustomBackgroundImageUpdated()).Times(1);
  base::DictValue first_image;
  first_image.Set(kNtpCustomBackgroundURL, kTestValidUrl);
  first_image.Set(kNtpCustomBackgroundCollectionId, kTestCollectionIdA);
  first_image.Set(kNtpCustomBackgroundRefreshTimestamp, 1);
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(first_image));

  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/false))
      .Times(1);
  base::DictValue next_image;
  next_image.Set(kNtpCustomBackgroundURL, kTestValidUrl2);
  next_image.Set(kNtpCustomBackgroundCollectionId, kTestCollectionIdA);
  next_image.Set(kNtpCustomBackgroundRefreshTimestamp, 2);
  profile_->GetPrefs()->SetDict(prefs::kNtpAndroidCustomBackgroundDict,
                                std::move(next_image));

  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifyAboutBackgrounds_RoutesLocalStaticImageAfterSync_ToThemeBridge) {
  MockThemeCollectionBridge mock_theme_bridge;
  service_->SetThemeCollectionBridge(&mock_theme_bridge);
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true))
      .Times(1);
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());
  testing::Mock::VerifyAndClearExpectations(mock_synced_bridge);

  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(testing::_))
      .Times(0);
  EXPECT_CALL(mock_theme_bridge, OnCustomBackgroundImageUpdated()).Times(1);
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl2), GURL(), "", "",
                                    GURL(), kTestCollectionIdA);
  EXPECT_TRUE(service_->GetCustomBackground().has_value());

  service_->SetThemeCollectionBridge(nullptr);
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SyncBridgeIntegration_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(syncer::kNewTabPageCustomizationThemeSync);

  auto service = std::make_unique<NtpAndroidCustomBackgroundService>(
      profile_.get(),
      syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(store_.get()));
  EXPECT_EQ(nullptr, service->GetSyncControllerDelegate());

  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                   kTestCollectionId);
  service->SelectLocalBackgroundImage(base::FilePath());
  service->ResetCustomBackgroundInfo();
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SyncBridgeIntegration_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(syncer::kNewTabPageCustomizationThemeSync);

  auto service = std::make_unique<NtpAndroidCustomBackgroundService>(
      profile_.get(),
      syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(store_.get()));
  EXPECT_NE(nullptr, service->GetSyncControllerDelegate());
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    SelectLocalBackgroundImage_AfterSync_SetsLocalToDeviceAndClearsBackground) {
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());

  service_->SelectLocalBackgroundImage(base::FilePath());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       ResetCustomBackgroundInfo_AfterSync_ClearsBackground) {
  service_->OnThemeChangedFromSync(CreateTestThemeSpecifics());

  service_->ResetCustomBackgroundInfo();
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SetCustomBackgroundInfo_DoesNotImmediatelyNotifySyncBridge) {
  auto service = CreateServiceWithThemeSyncEnabled();

  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                   kTestCollectionId);

  std::optional<CustomBackground> bg = service->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, GURL(kTestValidUrl));
  EXPECT_EQ(bg->collection_id, kTestCollectionId);

  // Sync bridge should not be notified yet because color extraction is
  // deferred.
  std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
      ReadAllSyncData();
  EXPECT_TRUE(specifics_map.empty());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       UpdateThemeCollectionPrefsWithColor_UpdatesPrefAndSyncBridge) {
  auto service = CreateServiceWithThemeSyncEnabled();

  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                   kTestCollectionId);

  constexpr SkColor kTestColor = SK_ColorRED;
  service->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId,
      /*attribution_line_1=*/std::string(),
      /*attribution_line_2=*/std::string(), /*attribution_action_url=*/GURL(),
      kTestColor,
      /*is_daily_refresh=*/false);

  const base::Value* pref = profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict);
  ASSERT_TRUE(pref != nullptr && pref->is_dict());
  EXPECT_EQ(static_cast<int>(kTestColor),
            pref->GetDict().FindInt(kNtpCustomBackgroundMainColor));

  std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
      ReadAllSyncData();
  ASSERT_EQ(1u, specifics_map.size());
  const sync_pb::ThemeAndroidSpecifics& specifics =
      specifics_map[kAndroidThemeStorageKey];
  EXPECT_TRUE(specifics.has_ntp_background());
  EXPECT_EQ(kTestValidUrl, specifics.ntp_background().url());
  EXPECT_EQ(kTestCollectionId, specifics.ntp_background().collection_id());
  EXPECT_EQ(kTestColor, specifics.ntp_background().main_color());
  EXPECT_TRUE(specifics.has_user_color_theme());
  EXPECT_EQ(kTestColor, specifics.user_color_theme().color());
  EXPECT_EQ(sync_pb::UserColorTheme::TONAL_SPOT,
            specifics.user_color_theme().browser_color_variant());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       UpdateThemeCollectionPrefsWithColor_ZeroColor_DoesNotSyncColor) {
  auto service = CreateServiceWithThemeSyncEnabled();

  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                   kTestCollectionId);
  // Set up the test so that the theme collection has no primary color. When the
  // Java primary color is null, NtpSyncedThemeBridge passes 0 across JNI, so
  // this is what the service receives.
  service->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId,
      /*attribution_line_1=*/std::string(),
      /*attribution_line_2=*/std::string(), /*attribution_action_url=*/GURL(),
      /*color=*/0, /*is_daily_refresh=*/false);

  // The 0 is stored in the local pref as is.
  const base::DictValue& dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidCustomBackgroundDict);
  EXPECT_EQ(dict.FindInt(kNtpCustomBackgroundMainColor), 0);

  // But the outgoing sync data treats 0 as "no color": both color fields are
  // left unset (as iOS does), so other devices don't use 0 as a real seed
  // color.
  std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
      ReadAllSyncData();
  ASSERT_EQ(1u, specifics_map.size());
  const sync_pb::ThemeAndroidSpecifics& specifics =
      specifics_map[kAndroidThemeStorageKey];
  ASSERT_TRUE(specifics.has_ntp_background());
  EXPECT_FALSE(specifics.ntp_background().has_main_color());
  EXPECT_FALSE(specifics.has_user_color_theme());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       UpdateThemeCollectionPrefsWithColor_DoesNotNotifyObserversOrBridge) {
  MockThemeCollectionBridge bridge;
  MockObserver observer;
  service_->SetThemeCollectionBridge(&bridge);
  service_->AddObserver(&observer);

  // Initial background selection notifies both the bridge and observers.
  EXPECT_CALL(bridge, OnCustomBackgroundImageUpdated).Times(1);
  EXPECT_CALL(observer, OnCustomBackgroundImageUpdated).Times(1);
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  testing::Mock::VerifyAndClearExpectations(&bridge);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Updating the primary color suppresses re-entrant notifications so observers
  // and the bridge should NOT be called.
  EXPECT_CALL(bridge, OnCustomBackgroundImageUpdated).Times(0);
  EXPECT_CALL(observer, OnCustomBackgroundImageUpdated).Times(0);
  constexpr SkColor kTestColor = SK_ColorRED;
  service_->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId,
      /*attribution_line_1=*/std::string(),
      /*attribution_line_2=*/std::string(), /*attribution_action_url=*/GURL(),
      kTestColor,
      /*is_daily_refresh=*/false);

  service_->RemoveObserver(&observer);
  service_->SetThemeCollectionBridge(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SetChromeColor_StoresInSeparatePrefAndClearsBackground) {
  // Set an image background first.
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  EXPECT_TRUE(service_->GetCustomBackground().has_value());

  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);

  const base::DictValue& color_dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict);
  EXPECT_EQ(color_dict.FindInt(kNtpAndroidThemeColorIdKey), kTestColorId);
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
  const base::Value* pref = profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict);
  EXPECT_TRUE(pref == nullptr || pref->GetDict().empty());
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SetCustomBackgroundInfo_ClearsChromeColorPref) {
  service_->SetChromeColor(42, /*daily_refresh_enabled=*/false);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());

  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);

  EXPECT_TRUE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  EXPECT_TRUE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SelectLocalBackgroundImage_KeepsChromeColorPref) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath test_file = temp_dir.GetPath().AppendASCII(kTestImageFileName);
  service_->SelectLocalBackgroundImage(test_file);

  // The color stays in preferences so that sync replaying it can be told from
  // a new color; the local-to-device flag marks it as not current.
  EXPECT_EQ(profile_->GetPrefs()
                ->GetDict(prefs::kNtpAndroidChromeColorDict)
                .FindInt(kNtpAndroidThemeColorIdKey),
            kTestColorId);
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       ResetCustomBackgroundInfo_ClearsBothPrefs) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());

  service_->ResetCustomBackgroundInfo();
  EXPECT_TRUE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
  const base::Value* pref = profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict);
  EXPECT_TRUE(pref == nullptr || pref->GetDict().empty());

  // Also test when image background was set.
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  EXPECT_TRUE(service_->GetCustomBackground().has_value());
  service_->ResetCustomBackgroundInfo();
  EXPECT_TRUE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifySyncBridge_SerializesChromeColorInfo) {
  auto service = CreateServiceWithThemeSyncEnabled();

  service->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);

  std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
      ReadAllSyncData();
  ASSERT_EQ(1u, specifics_map.size());
  const sync_pb::ThemeAndroidSpecifics& specifics =
      specifics_map[kAndroidThemeStorageKey];
  EXPECT_TRUE(specifics.has_chrome_color_info());
  EXPECT_EQ(specifics.chrome_color_info().theme_color_id(), kTestColorId);
  EXPECT_FALSE(specifics.chrome_color_info()
                   .has_last_daily_update_timestamp_unix_epoch_millis());
  EXPECT_TRUE(specifics.has_user_color_theme());
  EXPECT_EQ(specifics.user_color_theme().color(), kTestColorSeed);
  EXPECT_EQ(specifics.user_color_theme().browser_color_variant(),
            sync_pb::UserColorTheme::TONAL_SPOT);
  EXPECT_FALSE(specifics.has_ntp_background());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifySyncBridge_SerializesDailyChromeColorInfo) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();

  service->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/true);

  // The time daily refresh was enabled is stored with the color and synced as
  // the daily update timestamp, whose presence marks the color as daily.
  std::optional<base::Time> daily_refresh_time = base::ValueToTime(
      GetChromeColorDict().Find(kNtpAndroidThemeColorDailyRefreshTimestampKey));
  ASSERT_TRUE(daily_refresh_time.has_value());
  sync_pb::ThemeAndroidSpecifics specifics = ReadSyncedTheme();
  EXPECT_EQ(specifics.chrome_color_info().theme_color_id(), kTestColorId);
  EXPECT_EQ(specifics.chrome_color_info()
                .last_daily_update_timestamp_unix_epoch_millis(),
            daily_refresh_time->InMillisecondsSinceUnixEpoch());
  EXPECT_TRUE(specifics.has_user_color_theme());
  EXPECT_EQ(specifics.user_color_theme().color(), kTestColorSeed);
  EXPECT_EQ(specifics.user_color_theme().browser_color_variant(),
            sync_pb::UserColorTheme::TONAL_SPOT);

  // Turning daily refresh off drops the timestamp again.
  service->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  EXPECT_FALSE(GetChromeColorDict().contains(
      kNtpAndroidThemeColorDailyRefreshTimestampKey));
  EXPECT_FALSE(ReadSyncedTheme()
                   .chrome_color_info()
                   .has_last_daily_update_timestamp_unix_epoch_millis());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifySyncBridge_UnknownChromeColorId_OmitsSeed) {
  // Not an Android Chrome color.
  constexpr int kUnknownColorId = 15;
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();

  service->SetChromeColor(kUnknownColorId, /*daily_refresh_enabled=*/false);

  sync_pb::ThemeAndroidSpecifics specifics = ReadSyncedTheme();
  EXPECT_EQ(specifics.chrome_color_info().theme_color_id(), kUnknownColorId);
  EXPECT_FALSE(specifics.has_user_color_theme());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       NotifySyncBridge_SerializesDefaultTheme) {
  auto service = CreateServiceWithThemeSyncEnabled();

  service->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  service->ResetCustomBackgroundInfo();

  std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
      ReadAllSyncData();
  ASSERT_EQ(1u, specifics_map.size());
  const sync_pb::ThemeAndroidSpecifics& specifics =
      specifics_map[kAndroidThemeStorageKey];
  EXPECT_FALSE(specifics.has_chrome_color_info());
  EXPECT_FALSE(specifics.has_user_color_theme());
  EXPECT_FALSE(specifics.has_ntp_background());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       SelectLocalBackgroundImage_DoesNotNotifySyncBridge) {
  auto service = CreateServiceWithThemeSyncEnabled();

  service->SelectLocalBackgroundImage(base::FilePath());

  std::map<std::string, sync_pb::ThemeAndroidSpecifics> specifics_map =
      ReadAllSyncData();
  EXPECT_TRUE(specifics_map.empty());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_WithChromeColorSpecifics) {
  // Set an image background first.
  service_->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                    kTestCollectionId);
  EXPECT_TRUE(service_->GetCustomBackground().has_value());

  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());

  EXPECT_CALL(
      *mock_synced_bridge,
      OnChromeColorSynced(kTestColorId, /*daily_refresh_enabled=*/false));
  EXPECT_CALL(*mock_synced_bridge, OnDefaultThemeSynced()).Times(0);

  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kTestColorId));

  const base::DictValue& color_dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict);
  EXPECT_EQ(color_dict.FindInt(kNtpAndroidThemeColorIdKey), kTestColorId);
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
  const base::Value* pref = profile_->GetPrefs()->GetUserPrefValue(
      prefs::kNtpAndroidCustomBackgroundDict);
  EXPECT_TRUE(pref == nullptr || pref->GetDict().empty());

  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_WithNtpBackground_ClearsChromeColor) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());

  sync_pb::ThemeAndroidSpecifics specifics;
  sync_pb::NtpCustomBackground* bg = specifics.mutable_ntp_background();
  bg->set_url(kTestValidUrl);
  bg->set_collection_id(kTestCollectionId);

  service_->OnThemeChangedFromSync(specifics);

  EXPECT_TRUE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  EXPECT_TRUE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_WithEmptySpecifics_ResetsToDefault) {
  sync_pb::ThemeAndroidSpecifics empty_specifics;
  AssertSyncResetsToDefault(empty_specifics);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_WithZeroOrMissingColorId_ResetsToDefault) {
  AssertSyncResetsToDefault(CreateChromeColorSpecifics(/*color_id=*/0));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_CustomColorWithoutColor_ResetsToDefault) {
  sync_pb::ThemeAndroidSpecifics specifics;
  specifics.mutable_user_color_theme()->set_browser_color_variant(
      sync_pb::UserColorTheme::TONAL_SPOT);
  AssertSyncResetsToDefault(specifics);
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    OnThemeChangedFromSync_InvalidChromeColorWithCustomColor_FallsBackToCustomColor) {
  sync_pb::ThemeAndroidSpecifics specifics = CreateChromeColorSpecifics(
      /*color_id=*/0, /*daily_refresh_enabled=*/true);
  specifics.mutable_user_color_theme()->set_color(kTestCustomColor);
  specifics.mutable_user_color_theme()->set_browser_color_variant(
      sync_pb::UserColorTheme::NEUTRAL);

  service_->OnThemeChangedFromSync(specifics);

  std::optional<sync_pb::UserColorTheme> stored_color = GetStoredCustomColor();
  ASSERT_TRUE(stored_color.has_value());
  EXPECT_EQ(stored_color->color(), kTestCustomColor);
  EXPECT_EQ(stored_color->browser_color_variant(),
            sync_pb::UserColorTheme::NEUTRAL);
  EXPECT_FALSE(GetChromeColorDict().contains(kNtpAndroidThemeColorIdKey));

  // Replaying the same fallback specifics after selecting a local image must be
  // treated as already applied.
  service_->SelectLocalBackgroundImage(base::FilePath());
  service_->OnThemeChangedFromSync(specifics);
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_ChromeColorWithCustomColor_AppliesChromeColor) {
  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());
  EXPECT_CALL(
      *mock_synced_bridge,
      OnChromeColorSynced(kTestColorId, /*daily_refresh_enabled=*/false));

  sync_pb::ThemeAndroidSpecifics specifics =
      CreateChromeColorSpecifics(kTestColorId);
  specifics.mutable_user_color_theme()->set_color(kTestCustomColor);
  specifics.mutable_user_color_theme()->set_browser_color_variant(
      sync_pb::UserColorTheme::TONAL_SPOT);

  service_->OnThemeChangedFromSync(specifics);

  EXPECT_EQ(GetChromeColorDict().FindInt(kNtpAndroidThemeColorIdKey),
            kTestColorId);
  EXPECT_FALSE(GetChromeColorDict().contains(kNtpAndroidColorPayloadKey));
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    OnThemeChangedFromSync_NtpBackgroundWithCustomColor_AppliesThemeCollection) {
  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());
  EXPECT_CALL(*mock_synced_bridge, OnThemeCollectionUpdated(/*is_sync=*/true));

  sync_pb::ThemeAndroidSpecifics specifics = CreateTestThemeSpecifics();
  specifics.mutable_user_color_theme()->set_color(kTestCustomColor);
  specifics.mutable_user_color_theme()->set_browser_color_variant(
      sync_pb::UserColorTheme::TONAL_SPOT);

  service_->OnThemeChangedFromSync(specifics);

  EXPECT_TRUE(service_->GetCustomBackground().has_value());
  EXPECT_TRUE(GetChromeColorDict().empty());
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_ResetsLocalToDevicePref) {
  service_->SelectLocalBackgroundImage(base::FilePath());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));

  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kTestColorId));

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_CustomColor_ReplacesThemeCollection) {
  SelectThemeCollectionImage(/*is_daily_refresh=*/false);
  ASSERT_TRUE(service_->GetCustomBackground().has_value());

  service_->OnThemeChangedFromSync(
      CreateCustomColorSpecifics(sync_pb::UserColorTheme::NEUTRAL));

  std::optional<sync_pb::UserColorTheme> stored_color = GetStoredCustomColor();
  ASSERT_TRUE(stored_color.has_value());
  EXPECT_EQ(stored_color->color(), kTestCustomColor);
  EXPECT_EQ(stored_color->browser_color_variant(),
            sync_pb::UserColorTheme::NEUTRAL);
  EXPECT_FALSE(service_->GetCustomBackground().has_value());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_CustomColor_NotifiesSyncedBridgeOnce) {
  testing::StrictMock<MockSyncedThemeBridge>* mock_synced_bridge =
      InstallStrictMockSyncedBridge(service_.get());
  EXPECT_CALL(*mock_synced_bridge,
              OnCustomColorSynced(GenerateAndroidCustomThemeColors(
                  kTestCustomColor, ui::mojom::BrowserColorVariant::kNeutral)));

  // The second update is the theme that is already applied.
  service_->OnThemeChangedFromSync(
      CreateCustomColorSpecifics(sync_pb::UserColorTheme::NEUTRAL));
  service_->OnThemeChangedFromSync(
      CreateCustomColorSpecifics(sync_pb::UserColorTheme::NEUTRAL));

  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_CustomColor_ReplacesChromeColor) {
  service_->SetChromeColor(kTestColorId, /*daily_refresh_enabled=*/false);

  service_->OnThemeChangedFromSync(CreateCustomColorSpecifics());

  EXPECT_TRUE(GetStoredCustomColor().has_value());
  EXPECT_FALSE(GetChromeColorDict().contains(kNtpAndroidThemeColorIdKey));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_CustomColor_ReplacesLocalImage) {
  service_->SelectLocalBackgroundImage(base::FilePath());

  service_->OnThemeChangedFromSync(CreateCustomColorSpecifics());

  EXPECT_TRUE(GetStoredCustomColor().has_value());
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_SameCustomColorAfterLocalImage_KeepsLocalImage) {
  sync_pb::ThemeAndroidSpecifics specifics = CreateCustomColorSpecifics();
  service_->OnThemeChangedFromSync(specifics);
  service_->SelectLocalBackgroundImage(base::FilePath());

  // Replaying the same custom color must not overwrite the local image.
  service_->OnThemeChangedFromSync(specifics);
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_CustomColorWithOtherVariant_ReplacesCustomColor) {
  service_->OnThemeChangedFromSync(
      CreateCustomColorSpecifics(sync_pb::UserColorTheme::TONAL_SPOT));

  service_->OnThemeChangedFromSync(
      CreateCustomColorSpecifics(sync_pb::UserColorTheme::VIBRANT));

  std::optional<sync_pb::UserColorTheme> stored_color = GetStoredCustomColor();
  ASSERT_TRUE(stored_color.has_value());
  EXPECT_EQ(stored_color->browser_color_variant(),
            sync_pb::UserColorTheme::VIBRANT);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_OtherCustomColor_ReplacesCustomColor) {
  service_->OnThemeChangedFromSync(CreateCustomColorSpecifics());
  sync_pb::ThemeAndroidSpecifics other_specifics = CreateCustomColorSpecifics();
  other_specifics.mutable_user_color_theme()->set_color(SK_ColorRED);

  service_->OnThemeChangedFromSync(other_specifics);

  std::optional<sync_pb::UserColorTheme> stored_color = GetStoredCustomColor();
  ASSERT_TRUE(stored_color.has_value());
  EXPECT_EQ(stored_color->color(), SK_ColorRED);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_DefaultTheme_ReplacesCustomColor) {
  service_->OnThemeChangedFromSync(CreateCustomColorSpecifics());
  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service_.get());
  EXPECT_CALL(*mock_synced_bridge, OnDefaultThemeSynced());

  service_->OnThemeChangedFromSync(sync_pb::ThemeAndroidSpecifics());

  EXPECT_TRUE(GetChromeColorDict().empty());
  service_->SetSyncedThemeBridgeForTesting(nullptr);
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeChangedFromSync_ChromeColor_ReplacesCustomColor) {
  service_->OnThemeChangedFromSync(CreateCustomColorSpecifics());
  ASSERT_TRUE(GetStoredCustomColor().has_value());

  service_->OnThemeChangedFromSync(CreateChromeColorSpecifics(kTestColorId));

  EXPECT_EQ(GetChromeColorDict().FindInt(kNtpAndroidThemeColorIdKey),
            kTestColorId);
  EXPECT_FALSE(GetChromeColorDict().contains(kNtpAndroidColorPayloadKey));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       UpdateThemeCollectionPrefsWithColor_HistoryFlow_SetsDictAndSyncs) {
  auto service = CreateServiceWithThemeSyncEnabled();

  // Start with a Chrome color selected.
  service->SetChromeColor(5, /*daily_refresh_enabled=*/false);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());

  // Re-selecting a theme collection from history updates preferences and sync.
  service->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId,
      /*attribution_line_1=*/std::string(),
      /*attribution_line_2=*/std::string(), GURL(kTestActionUrl), SK_ColorBLUE,
      /*is_daily_refresh=*/false);

  EXPECT_TRUE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));

  std::optional<CustomBackground> bg = service->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, GURL(kTestValidUrl));
  EXPECT_EQ(bg->collection_id, kTestCollectionId);
  EXPECT_FALSE(bg->daily_refresh_enabled);
  EXPECT_EQ(SK_ColorBLUE, bg->custom_background_main_color);
  EXPECT_EQ(GURL(kTestActionUrl), bg->custom_background_attribution_action_url);

  const sync_pb::ThemeAndroidSpecifics specifics = ReadSyncedTheme();
  EXPECT_TRUE(specifics.has_ntp_background());
  EXPECT_EQ(kTestValidUrl, specifics.ntp_background().url());
  EXPECT_EQ(kTestCollectionId, specifics.ntp_background().collection_id());
  EXPECT_EQ(kTestActionUrl,
            specifics.ntp_background().attribution_action_url());
  EXPECT_EQ(SK_ColorBLUE, specifics.ntp_background().main_color());
  EXPECT_TRUE(specifics.has_user_color_theme());
  EXPECT_EQ(SK_ColorBLUE, specifics.user_color_theme().color());
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    UpdateThemeCollectionPrefsWithColor_HistoryFlow_WritesAttributionAndRefreshKeys) {
  service_->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId, kTestAttribution1,
      kTestAttribution2, GURL(kTestActionUrl), SK_ColorBLUE,
      /*is_daily_refresh=*/false);

  const base::DictValue& dict = GetCustomBackgroundDict();

  // Both attribution lines provided by the local theme history entry are
  // stored, so they stay on separate lines on platforms that render them
  // separately.
  EXPECT_EQ(kTestAttribution1,
            *dict.FindString(kNtpCustomBackgroundAttributionLine1));
  EXPECT_EQ(kTestAttribution2,
            *dict.FindString(kNtpCustomBackgroundAttributionLine2));
  EXPECT_EQ(kTestActionUrl,
            *dict.FindString(kNtpCustomBackgroundAttributionActionURL));

  // RefreshBackgroundIfNeeded() dereferences these two without a null check,
  // so they must always be present.
  ASSERT_TRUE(dict.FindString(kNtpCustomBackgroundCollectionId));
  ASSERT_TRUE(dict.FindString(kNtpCustomBackgroundResumeToken));
  EXPECT_EQ(kTestCollectionId,
            *dict.FindString(kNtpCustomBackgroundCollectionId));
  EXPECT_EQ("", *dict.FindString(kNtpCustomBackgroundResumeToken));
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       UpdateThemeCollectionPrefsWithColor_MatchingUrl_PreservesAttributions) {
  auto service = CreateServiceWithThemeSyncEnabled();

  // The online gallery flow stores the attributions coming from the backdrop
  // server first; the color only arrives once it has been extracted from the
  // downloaded image.
  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(),
                                   kTestAttribution1, kTestAttribution2,
                                   GURL(kTestActionUrl), kTestCollectionId);

  service->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId,
      /*attribution_line_1=*/std::string(),
      /*attribution_line_2=*/std::string(), /*attribution_action_url=*/GURL(),
      SK_ColorGREEN,
      /*is_daily_refresh=*/false);

  // The empty attribution must patch in the color instead of replacing what
  // the gallery flow stored.
  const base::DictValue& dict = GetCustomBackgroundDict();
  EXPECT_EQ(kTestAttribution1,
            *dict.FindString(kNtpCustomBackgroundAttributionLine1));
  EXPECT_EQ(kTestAttribution2,
            *dict.FindString(kNtpCustomBackgroundAttributionLine2));
  EXPECT_EQ(kTestActionUrl,
            *dict.FindString(kNtpCustomBackgroundAttributionActionURL));
  EXPECT_EQ(static_cast<int>(SK_ColorGREEN),
            dict.FindInt(kNtpCustomBackgroundMainColor));

  const sync_pb::ThemeAndroidSpecifics specifics = ReadSyncedTheme();
  EXPECT_TRUE(specifics.has_ntp_background());
  EXPECT_EQ(kTestAttribution1, specifics.ntp_background().attribution_line_1());
  EXPECT_EQ(kTestAttribution2, specifics.ntp_background().attribution_line_2());
  EXPECT_EQ(kTestActionUrl,
            specifics.ntp_background().attribution_action_url());
  EXPECT_EQ(SK_ColorGREEN, specifics.ntp_background().main_color());
}

TEST_F(
    NtpAndroidCustomBackgroundServiceTest,
    UpdateThemeCollectionPrefsWithColor_AfterLocalImageSelection_ClearsLocalAndSyncs) {
  auto service = CreateServiceWithThemeSyncEnabled();

  // 1. Initial online theme collection selection.
  service->SetCustomBackgroundInfo(GURL(kTestValidUrl), GURL(), "", "", GURL(),
                                   kTestCollectionId);
  EXPECT_TRUE(service->GetCustomBackground().has_value());

  // 2. User selects local photo.
  service->SelectLocalBackgroundImage(base::FilePath());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  EXPECT_FALSE(service->GetCustomBackground().has_value());

  // 3. Re-selecting the same URL from history clears local_to_device and syncs.
  service->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestValidUrl), kTestCollectionId,
      /*attribution_line_1=*/std::string(),
      /*attribution_line_2=*/std::string(), /*attribution_action_url=*/GURL(),
      SK_ColorBLUE,
      /*is_daily_refresh=*/false);

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      prefs::kNtpAndroidCustomBackgroundLocalToDevice));
  std::optional<CustomBackground> bg = service->GetCustomBackground();
  ASSERT_TRUE(bg.has_value());
  EXPECT_EQ(bg->custom_background_url, GURL(kTestValidUrl));

  EXPECT_TRUE(ReadSyncedTheme().has_ntp_background());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       UpdateThemeCollectionPrefsWithColor_InvalidUrl_DoesNothing) {
  auto service = CreateServiceWithThemeSyncEnabled();

  // A Chrome color is active, so any of the unconditional writes at the top of
  // UpdateThemeCollectionPrefsWithColor() would be observable.
  service->SetChromeColor(5, /*daily_refresh_enabled=*/false);
  ASSERT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  ASSERT_EQ(1u, ReadAllSyncData().size());

  service->UpdateThemeCollectionPrefsWithColor(
      GURL(kTestInvalidUrl), kTestCollectionId, kTestAttribution1,
      kTestAttribution2, GURL(kTestActionUrl), SK_ColorBLUE,
      /*is_daily_refresh=*/false);

  // Neither the preferences nor sync were touched.
  EXPECT_FALSE(
      profile_->GetPrefs()->GetDict(prefs::kNtpAndroidChromeColorDict).empty());
  EXPECT_EQ(nullptr, profile_->GetPrefs()->GetUserPrefValue(
                         prefs::kNtpAndroidCustomBackgroundDict));
  EXPECT_FALSE(service->GetCustomBackground().has_value());
  EXPECT_TRUE(ReadSyncedTheme().has_chrome_color_info());
}

TEST_F(NtpAndroidCustomBackgroundServiceTest,
       OnThemeSyncReady_NotifiesSyncedThemeBridge) {
  std::unique_ptr<NtpAndroidCustomBackgroundService> service =
      CreateServiceWithThemeSyncEnabled();
  EXPECT_FALSE(service->IsThemeSyncReady());

  MockSyncedThemeBridge* mock_synced_bridge =
      InstallMockSyncedBridge(service.get());
  EXPECT_CALL(*mock_synced_bridge, OnThemeSyncReady()).Times(1);
  service->OnThemeSyncReady();
  EXPECT_TRUE(service->IsThemeSyncReady());
  service->SetSyncedThemeBridgeForTesting(nullptr);
}

}  // namespace
