// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_handler.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/hash/hash.h"
#include "base/json/json_writer.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/token.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/new_tab_page/microsoft_auth/microsoft_auth_service.h"
#include "chrome/browser/new_tab_page/microsoft_auth/microsoft_auth_service_factory.h"
#include "chrome/browser/new_tab_page/microsoft_auth/microsoft_auth_service_observer.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/search/background/ntp_custom_background_service.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/themes/theme_helper.h"
#include "chrome/browser/themes/theme_properties.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_observer.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/test/scoped_iph_feature_list.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search/ntp_features.h"
#include "components/search_provider_logos/logo_common.h"
#include "components/search_provider_logos/logo_service.h"
#include "components/segmentation_platform/embedder/default_model/device_switcher_model.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/testing/mock_segmentation_platform_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/themes/ntp_background_data.h"
#include "components/themes/ntp_custom_background_service_observer.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/theme_provider.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider_source.h"
#include "ui/color/color_recipe.h"
#include "ui/color/color_transform.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/color_palette.h"
#include "ui/native_theme/os_settings_provider.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// TODO(b/502297163): Remove this guard once these desktop-only features are
// enabled on Android.
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/views/side_panel/customize_chrome/side_panel_controller_views.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_section.h"
#include "chrome/browser/ui/webui/util/webui_util_desktop.h"
#endif

namespace {

using testing::_;
using testing::DoAll;
using testing::ElementsAre;
using testing::Optional;
using testing::SaveArg;

class MockPage : public new_tab_page::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<new_tab_page::mojom::Page> BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void, SetTheme, (new_tab_page::mojom::ThemePtr));
  MOCK_METHOD(void,
              SetDisabledModules,
              (bool, const std::vector<std::string>&));
  MOCK_METHOD(void, SetModulesLoadable, ());
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, SetModulesFreVisibility, (bool));
  MOCK_METHOD(void, SetCustomizeChromeSidePanelVisibility, (bool));
#endif
  MOCK_METHOD(void, ShowWebstoreToast, ());
  MOCK_METHOD(void, SetWallpaperSearchButtonVisibility, (bool));
  MOCK_METHOD(void, FooterVisibilityUpdated, (bool));
  MOCK_METHOD(void,
              ConnectToParentDocument,
              (mojo::PendingRemote<
                  new_tab_page::mojom::MicrosoftAuthUntrustedDocument>));

  mojo::Receiver<new_tab_page::mojom::Page> receiver_{this};
};

class MockLogoService : public search_provider_logos::LogoService {
 public:
  MOCK_METHOD(void,
              GetLogo,
              (search_provider_logos::LogoCallbacks, bool, bool));
  MOCK_METHOD(void, GetLogo, (search_provider_logos::LogoObserver*));
};

class MockColorProviderSource : public ui::ColorProviderSource {
 public:
  MockColorProviderSource() = default;
  MockColorProviderSource(const MockColorProviderSource&) = delete;
  MockColorProviderSource& operator=(const MockColorProviderSource&) = delete;
  ~MockColorProviderSource() override = default;

  const ui::ColorProvider* GetColorProvider() const override {
    return &color_provider_;
  }

  ui::RendererColorMap GetRendererColorMap(
      ui::ColorProviderKey::ColorMode color_mode,
      ui::ColorProviderKey::ForcedColors forced_colors) const override {
    auto key = GetColorProviderKey();
    key.color_mode = color_mode;
    key.forced_colors = forced_colors;
    ui::ColorProvider* color_provider =
        ui::ColorProviderManager::Get().GetColorProviderFor(key);
    CHECK(color_provider);
    return ui::CreateRendererColorMap(*color_provider);
  }

  void SetColor(ui::ColorId id, SkColor color) {
    color_provider_.SetColorForTesting(id, color);
  }

 protected:
  ui::ColorProviderKey GetColorProviderKey() const override {
    return ui::ColorProviderKey();
  }

 private:
  ui::ColorProvider color_provider_;
};

class MockNtpCustomBackgroundService : public NtpCustomBackgroundService {
 public:
  explicit MockNtpCustomBackgroundService(Profile* profile)
      : NtpCustomBackgroundService(profile) {}
  MOCK_METHOD(void, RefreshBackgroundIfNeeded, ());
  MOCK_METHOD(void, VerifyCustomBackgroundImageURL, ());
  MOCK_METHOD(std::optional<CustomBackground>, GetCustomBackground, ());
  MOCK_METHOD(void, AddObserver, (NtpCustomBackgroundServiceObserver*));
};

class MockMicrosoftAuthService : public MicrosoftAuthService {
 public:
  MOCK_METHOD0(GetAuthState, MicrosoftAuthService::AuthState());
  MOCK_METHOD(void, AddObserver, (MicrosoftAuthServiceObserver*), (override));
};

std::unique_ptr<TestingProfile> MakeTestingProfile(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(
      MicrosoftAuthServiceFactory::GetInstance(),
      base::BindRepeating([](content::BrowserContext* context)
                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<testing::NiceMock<MockMicrosoftAuthService>>();
      }));
  profile_builder.AddTestingFactory(
      OptimizationGuideKeyedServiceFactory::GetInstance(),
      base::BindRepeating([](content::BrowserContext* context)
                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<
            testing::NiceMock<MockOptimizationGuideKeyedService>>();
      }));
  profile_builder.SetSharedURLLoaderFactory(url_loader_factory);
  auto profile = profile_builder.Build();
  TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile.get(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  return profile;
}

class MockThemeProvider : public ui::ThemeProvider {
 public:
  MOCK_CONST_METHOD1(GetTint, color_utils::HSL(int));
  MOCK_CONST_METHOD1(GetDisplayProperty, int(int));
#if !BUILDFLAG(IS_ANDROID)
  MOCK_CONST_METHOD1(GetImageSkiaNamed, gfx::ImageSkia*(int));
  MOCK_CONST_METHOD0(ShouldUseNativeFrame, bool());
  MOCK_CONST_METHOD1(HasCustomImage, bool(int));
  MOCK_CONST_METHOD2(
      GetRawData,
      scoped_refptr<base::RefCountedMemory>(int, ui::ResourceScaleFactor));
#endif  // !BUILDFLAG(IS_ANDROID)
};

class MockThemeService : public ThemeService {
 public:
  MockThemeService() : ThemeService(nullptr, theme_helper_) {}
  MOCK_CONST_METHOD0(GetIsBaseline, bool());
  MOCK_CONST_METHOD0(GetThemeID, std::string());
  MOCK_CONST_METHOD0(GetUserColor, std::optional<SkColor>());
  MOCK_CONST_METHOD0(UsingAutogeneratedTheme, bool());
  MOCK_CONST_METHOD0(UsingDefaultTheme, bool());
  MOCK_CONST_METHOD0(UsingExtensionTheme, bool());
  MOCK_CONST_METHOD0(GetIsGrayscale, bool());
  MOCK_METHOD(void, AddObserver, (ThemeServiceObserver*));

 private:
  ThemeHelper theme_helper_;
};

#if !BUILDFLAG(IS_ANDROID)
class MockCustomizeChromeTabHelper
    : public customize_chrome::SidePanelController {
 public:
  ~MockCustomizeChromeTabHelper() override = default;

  MOCK_METHOD(bool, IsCustomizeChromeEntryAvailable, (), (const, override));
  MOCK_METHOD(bool, IsCustomizeChromeEntryShowing, (), (const, override));
  MOCK_METHOD(void,
              SetEntryChangedCallback,
              (StateChangedCallBack),
              (override));
  MOCK_METHOD(void,
              OpenSidePanel,
              (SidePanelOpenTrigger, std::optional<CustomizeChromeSection>),
              (override));
  MOCK_METHOD(void, CloseSidePanel, (), (override));
};

int GetDictPrefKeyCount(Profile* profile,
                        const std::string& pref_name,
                        const std::string& key) {
  const base::DictValue& counts_dict = profile->GetPrefs()->GetDict(pref_name);
  std::optional<int> count = counts_dict.FindInt(key);
  return count.has_value() ? count.value() : 0;
}
#endif

}  // namespace

class NewTabPageHandlerTest : public testing::Test {
 public:
  NewTabPageHandlerTest()
      : profile_(
            MakeTestingProfile(test_url_loader_factory_.GetSafeWeakWrapper())),
        mock_ntp_custom_background_service_(profile_.get()),
        web_contents_(factory_.CreateWebContents(profile_.get()))
#if !BUILDFLAG(IS_ANDROID)
        ,
        mock_customize_chrome_tab_helper_(
            std::make_unique<MockCustomizeChromeTabHelper>())
#endif
  {
#if !BUILDFLAG(IS_ANDROID)
    mock_hats_service_ = static_cast<MockHatsService*>(
        HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile_.get(), base::BindRepeating(&BuildMockHatsService)));
    EXPECT_CALL(*mock_hats_service(), CanShowAnySurvey(_))
        .WillRepeatedly(testing::Return(true));
#endif
  }

  ~NewTabPageHandlerTest() override = default;

  void SetUp() override {
    EXPECT_CALL(mock_theme_service_, AddObserver)
        .Times(1)
        .WillOnce(testing::SaveArg<0>(&theme_service_observer_));
    EXPECT_CALL(mock_ntp_custom_background_service_, AddObserver)
        .Times(1)
        .WillOnce(
            testing::SaveArg<0>(&ntp_custom_background_service_observer_));
    if (!base::FeatureList::IsEnabled(
            ntp_features::kNtpBackgroundImageErrorDetection)) {
      EXPECT_CALL(mock_page_, SetTheme).Times(testing::AtLeast(1));
      EXPECT_CALL(mock_ntp_custom_background_service_,
                  RefreshBackgroundIfNeeded)
          .Times(testing::AtLeast(1));
    } else {
      EXPECT_CALL(mock_ntp_custom_background_service_,
                  VerifyCustomBackgroundImageURL)
          .Times(1);
    }
    web_contents_->SetColorProviderSource(&mock_color_provider_source_);

#if !BUILDFLAG(IS_ANDROID)
    webui::SetThemeProviderForTestingDeprecated(&mock_theme_provider_);
    EXPECT_FALSE(
        mock_customize_chrome_tab_helper_->IsCustomizeChromeEntryShowing());
#endif
    handler_ = std::make_unique<NewTabPageHandler>(
        mojo::PendingReceiver<new_tab_page::mojom::PageHandler>(),
        mock_page_.BindAndGetRemote(), profile_.get(),
        &mock_ntp_custom_background_service_, &mock_theme_service_,
        &mock_logo_service_, &test_sync_service_,
        &mock_segmentation_platform_service_, web_contents_,
        &module_id_details);
    mock_page_.FlushForTesting();
    EXPECT_EQ(handler_.get(), theme_service_observer_);
    EXPECT_EQ(handler_.get(), ntp_custom_background_service_observer_);
    testing::Mock::VerifyAndClearExpectations(&mock_page_);
    testing::Mock::VerifyAndClearExpectations(
        &mock_ntp_custom_background_service_);
  }

  new_tab_page::mojom::DoodlePtr GetDoodle(
      const search_provider_logos::EncodedLogo& logo) {
    search_provider_logos::EncodedLogoCallback on_cached_encoded_logo_available;
    EXPECT_CALL(mock_logo_service_, GetLogo(testing::_, testing::_, testing::_))
        .Times(1)
        .WillOnce([&on_cached_encoded_logo_available](
                      search_provider_logos::LogoCallbacks callbacks,
                      bool for_webui_ntp, bool enable_animated_logo) {
          on_cached_encoded_logo_available =
              std::move(callbacks.on_cached_encoded_logo_available);
        });
    base::MockCallback<NewTabPageHandler::GetDoodleCallback> callback;
    new_tab_page::mojom::DoodlePtr doodle;
    EXPECT_CALL(callback, Run(testing::_))
        .Times(1)
        .WillOnce([&doodle](new_tab_page::mojom::DoodlePtr arg) {
          doodle = std::move(arg);
        });
    handler_->GetDoodle(callback.Get());

    std::move(on_cached_encoded_logo_available)
        .Run(search_provider_logos::LogoCallbackReason::DETERMINED,
             std::make_optional(logo));

    return doodle;
  }

 protected:
  ui::OsSettingsProvider os_settings_provider_{
      ui::OsSettingsProvider::PriorityLevel::kTesting};
  testing::NiceMock<MockPage> mock_page_;
  // NOTE: The initialization order of these members matters.
  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  testing::NiceMock<MockNtpCustomBackgroundService>
      mock_ntp_custom_background_service_;
  MockLogoService mock_logo_service_;
  syncer::TestSyncService test_sync_service_;
  segmentation_platform::MockSegmentationPlatformService
      mock_segmentation_platform_service_;
  MockColorProviderSource mock_color_provider_source_;
  content::TestWebContentsFactory factory_;
  raw_ptr<content::WebContents> web_contents_;  // Weak. Owned by factory_.
  base::HistogramTester histogram_tester_;

  testing::NiceMock<MockThemeService> mock_theme_service_;
  testing::NiceMock<MockThemeProvider> mock_theme_provider_;
#if !BUILDFLAG(IS_ANDROID)
  MockHatsService* mock_hats_service() { return mock_hats_service_; }
  std::unique_ptr<MockCustomizeChromeTabHelper>
      mock_customize_chrome_tab_helper_;
#endif

  std::unique_ptr<NewTabPageHandler> handler_;
  raw_ptr<ThemeServiceObserver> theme_service_observer_;
  raw_ptr<NtpCustomBackgroundServiceObserver>
      ntp_custom_background_service_observer_;

 private:
  const std::vector<ntp::ModuleIdDetail> module_id_details = {
      {ntp_modules::kDriveModuleId, IDS_NTP_MODULES_DRIVE_NAME}};
#if !BUILDFLAG(IS_ANDROID)
  raw_ptr<MockHatsService> mock_hats_service_;
#endif
};

#if !BUILDFLAG(IS_ANDROID)
class NewTabPageHandlerThemeTest : public NewTabPageHandlerTest,
                                   public ::testing::WithParamInterface<bool> {
 public:
  NewTabPageHandlerThemeTest() {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    if (BackgroundImageErrorDetection()) {
      enabled_features.push_back(
          ntp_features::kNtpBackgroundImageErrorDetection);
    } else {
      disabled_features.push_back(
          ntp_features::kNtpBackgroundImageErrorDetection);
    }

    feature_list_.InitWithFeatures(std::move(enabled_features),
                                   std::move(disabled_features));
  }

  bool BackgroundImageErrorDetection() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(NewTabPageHandlerThemeTest, SetGm2Theme) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::optional<CustomBackground>()));
  mock_color_provider_source_.SetColor(kColorNewTabPageBackground,
                                       SkColorSetRGB(0, 0, 1));
  mock_color_provider_source_.SetColor(kColorNewTabPageText,
                                       SkColorSetRGB(0, 0, 2));
  mock_color_provider_source_.SetColor(kColorNewTabPageTextUnthemed,
                                       SkColorSetRGB(0, 0, 3));
  ON_CALL(mock_theme_service_, UsingDefaultTheme())
      .WillByDefault(testing::Return(false));
  ON_CALL(mock_theme_service_, UsingAutogeneratedTheme())
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_theme_service_, GetUserColor())
      .WillByDefault(testing::Return(std::nullopt));
  ON_CALL(mock_theme_provider_,
          GetDisplayProperty(ThemeProperties::NTP_LOGO_ALTERNATE))
      .WillByDefault(testing::Return(1));
  mock_color_provider_source_.SetColor(kColorNewTabPageLogo,
                                       SkColorSetRGB(0, 0, 4));
  mock_color_provider_source_.SetColor(kColorNewTabPageLogoUnthemedLight,
                                       SkColorSetRGB(0, 0, 5));
  ON_CALL(mock_theme_service_, GetThemeID())
      .WillByDefault(testing::Return("bar"));
  ON_CALL(mock_theme_provider_,
          GetDisplayProperty(ThemeProperties::NTP_BACKGROUND_TILING))
      .WillByDefault(testing::Return(ThemeProperties::REPEAT_X));
  ON_CALL(mock_theme_provider_,
          GetDisplayProperty(ThemeProperties::NTP_BACKGROUND_ALIGNMENT))
      .WillByDefault(testing::Return(ThemeProperties::ALIGN_TOP));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_ATTRIBUTION))
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_BACKGROUND))
      .WillByDefault(testing::Return(true));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackground, SkColorSetRGB(0, 0, 6));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackgroundThemed, SkColorSetRGB(0, 0, 7));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackgroundUnthemed,
      SkColorSetRGB(0, 0, 8));

  theme_service_observer_->OnThemeChanged();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  EXPECT_EQ(SkColorSetRGB(0, 0, 1), theme->background_color);
  EXPECT_FALSE(theme->is_custom_background);
  EXPECT_FALSE(theme->is_dark);
  EXPECT_FALSE(theme->is_gm3);
  EXPECT_FALSE(theme->daily_refresh_enabled);
  ASSERT_TRUE(theme->background_image);
  EXPECT_EQ("chrome-untrusted://theme/IDR_THEME_NTP_BACKGROUND?bar",
            theme->background_image->url);
  EXPECT_EQ("chrome-untrusted://theme/IDR_THEME_NTP_BACKGROUND@2x?bar",
            theme->background_image->url_2x);
  EXPECT_EQ("chrome://theme/IDR_THEME_NTP_ATTRIBUTION?bar",
            theme->background_image->attribution_url);
  EXPECT_EQ("initial", theme->background_image->size);
  EXPECT_EQ("repeat", theme->background_image->repeat_x);
  EXPECT_EQ("no-repeat", theme->background_image->repeat_y);
  EXPECT_EQ("center", theme->background_image->position_x);
  EXPECT_EQ("top", theme->background_image->position_y);
  EXPECT_EQ(SkColorSetRGB(0, 0, 3), theme->text_color);
  EXPECT_EQ(SkColorSetRGB(0, 0, 5), theme->logo_color);
  EXPECT_FALSE(theme->background_image_attribution_1.has_value());
  EXPECT_FALSE(theme->background_image_attribution_2.has_value());
  EXPECT_FALSE(theme->background_image_attribution_url.has_value());
  EXPECT_FALSE(theme->background_image_collection_id.has_value());
  ASSERT_TRUE(theme->most_visited);
  EXPECT_EQ(SkColorSetRGB(0, 0, 6), theme->most_visited->background_color);
  EXPECT_TRUE(theme->most_visited->use_white_tile_icon);
  EXPECT_EQ(false, theme->most_visited->is_dark);
}

TEST_P(NewTabPageHandlerThemeTest, SetGm3Theme) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::optional<CustomBackground>()));
  mock_color_provider_source_.SetColor(kColorNewTabPageBackground,
                                       SkColorSetRGB(0, 0, 1));
  mock_color_provider_source_.SetColor(kColorNewTabPageText,
                                       SkColorSetRGB(0, 0, 2));
  mock_color_provider_source_.SetColor(kColorNewTabPageTextUnthemed,
                                       SkColorSetRGB(0, 0, 3));
  ON_CALL(mock_theme_service_, UsingDefaultTheme())
      .WillByDefault(testing::Return(false));
  ON_CALL(mock_theme_service_, UsingAutogeneratedTheme())
      .WillByDefault(testing::Return(false));
  ON_CALL(mock_theme_service_, GetUserColor())
      .WillByDefault(testing::Return(SK_ColorWHITE));
  ON_CALL(mock_theme_provider_,
          GetDisplayProperty(ThemeProperties::NTP_LOGO_ALTERNATE))
      .WillByDefault(testing::Return(1));
  mock_color_provider_source_.SetColor(kColorNewTabPageLogo,
                                       SkColorSetRGB(0, 0, 4));
  mock_color_provider_source_.SetColor(kColorNewTabPageLogoUnthemedLight,
                                       SkColorSetRGB(0, 0, 5));
  ON_CALL(mock_theme_service_, GetThemeID())
      .WillByDefault(testing::Return("bar"));
  ON_CALL(mock_theme_provider_,
          GetDisplayProperty(ThemeProperties::NTP_BACKGROUND_TILING))
      .WillByDefault(testing::Return(ThemeProperties::REPEAT_X));
  ON_CALL(mock_theme_provider_,
          GetDisplayProperty(ThemeProperties::NTP_BACKGROUND_ALIGNMENT))
      .WillByDefault(testing::Return(ThemeProperties::ALIGN_TOP));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_ATTRIBUTION))
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_BACKGROUND))
      .WillByDefault(testing::Return(true));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackground, SkColorSetRGB(0, 0, 6));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackgroundThemed, SkColorSetRGB(0, 0, 7));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackgroundUnthemed,
      SkColorSetRGB(0, 0, 8));

  theme_service_observer_->OnThemeChanged();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  EXPECT_EQ(SkColorSetRGB(0, 0, 1), theme->background_color);
  EXPECT_FALSE(theme->is_custom_background);
  EXPECT_FALSE(theme->is_dark);
  EXPECT_TRUE(theme->is_gm3);
  EXPECT_FALSE(theme->daily_refresh_enabled);
  ASSERT_TRUE(theme->background_image);
  EXPECT_EQ("chrome-untrusted://theme/IDR_THEME_NTP_BACKGROUND?bar",
            theme->background_image->url);
  EXPECT_EQ("chrome-untrusted://theme/IDR_THEME_NTP_BACKGROUND@2x?bar",
            theme->background_image->url_2x);
  EXPECT_EQ("chrome://theme/IDR_THEME_NTP_ATTRIBUTION?bar",
            theme->background_image->attribution_url);
  EXPECT_EQ("initial", theme->background_image->size);
  EXPECT_EQ("repeat", theme->background_image->repeat_x);
  EXPECT_EQ("no-repeat", theme->background_image->repeat_y);
  EXPECT_EQ("center", theme->background_image->position_x);
  EXPECT_EQ("top", theme->background_image->position_y);
  EXPECT_EQ(SkColorSetRGB(0, 0, 3), theme->text_color);
  EXPECT_EQ(SkColorSetRGB(0, 0, 5), theme->logo_color);
  EXPECT_FALSE(theme->background_image_attribution_1.has_value());
  EXPECT_FALSE(theme->background_image_attribution_2.has_value());
  EXPECT_FALSE(theme->background_image_attribution_url.has_value());
  EXPECT_FALSE(theme->background_image_collection_id.has_value());
  ASSERT_TRUE(theme->most_visited);
  EXPECT_EQ(SkColorSetRGB(0, 0, 6), theme->most_visited->background_color);
  EXPECT_TRUE(theme->most_visited->use_white_tile_icon);
  EXPECT_EQ(false, theme->most_visited->is_dark);
}

TEST_P(NewTabPageHandlerThemeTest, SetCustomBackground) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  CustomBackground custom_background;
  custom_background.custom_background_url = GURL("https://foo.com/img.png");
  custom_background.custom_background_attribution_line_1 = "foo line";
  custom_background.custom_background_attribution_line_2 = "bar line";
  custom_background.custom_background_attribution_action_url =
      GURL("https://foo.com/action");
  custom_background.collection_id = "baz collection";
  custom_background.daily_refresh_enabled = false;
  custom_background.is_uploaded_image = false;
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::make_optional(custom_background)));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_BACKGROUND))
      .WillByDefault(testing::Return(true));
  mock_color_provider_source_.SetColor(kColorNewTabPageBackground,
                                       SkColorSetRGB(0, 0, 1));
  mock_color_provider_source_.SetColor(kColorNewTabPageTextUnthemed,
                                       SkColorSetRGB(0, 0, 2));
  mock_color_provider_source_.SetColor(kColorNewTabPageLogoUnthemedLight,
                                       SkColorSetRGB(0, 0, 3));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackground, SkColorSetRGB(0, 0, 4));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackgroundUnthemed,
      SkColorSetRGB(0, 0, 5));

  ntp_custom_background_service_observer_->OnCustomBackgroundImageUpdated();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  EXPECT_EQ(SkColorSetRGB(0, 0, 4), theme->most_visited->background_color);
  EXPECT_FALSE(theme->is_custom_background);
  EXPECT_FALSE(theme->background_image_attribution_1.has_value());
  EXPECT_FALSE(theme->background_image_attribution_2.has_value());
  EXPECT_FALSE(theme->background_image_attribution_url.has_value());
  EXPECT_FALSE(theme->background_image_collection_id.has_value());
}

TEST_P(NewTabPageHandlerThemeTest, SetDailyRefresh) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  CustomBackground custom_background;
  custom_background.daily_refresh_enabled = true;
  custom_background.is_uploaded_image = false;
  custom_background.collection_id = "baz collection";
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::make_optional(custom_background)));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_BACKGROUND))
      .WillByDefault(testing::Return(true));

  ntp_custom_background_service_observer_->OnCustomBackgroundImageUpdated();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  EXPECT_FALSE(theme->is_custom_background);
  EXPECT_FALSE(theme->background_image_collection_id.has_value());
}

TEST_P(NewTabPageHandlerThemeTest, SetUploadedImage) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  CustomBackground custom_background;
  custom_background.custom_background_url = GURL("https://foo.com/img.png");
  custom_background.is_uploaded_image = true;
  custom_background.daily_refresh_enabled = false;
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::make_optional(custom_background)));
  ON_CALL(mock_theme_service_, UsingDefaultTheme())
      .WillByDefault(testing::Return(false));

  ntp_custom_background_service_observer_->OnCustomBackgroundImageUpdated();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  ASSERT_TRUE(theme->background_image);
  EXPECT_EQ("https://foo.com/img.png", theme->background_image->url);
  EXPECT_EQ(new_tab_page::mojom::NtpBackgroundImageSource::kUploadedImage,
            theme->background_image->image_source);
}

TEST_P(NewTabPageHandlerThemeTest, SetWallpaperSearchImage) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  CustomBackground custom_background;
  custom_background.is_uploaded_image = true;
  custom_background.local_background_id = base::Token::CreateRandom();
  custom_background.is_inspiration_image = false;
  custom_background.daily_refresh_enabled = false;
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::make_optional(custom_background)));
  ON_CALL(mock_theme_service_, UsingDefaultTheme())
      .WillByDefault(testing::Return(false));

  ntp_custom_background_service_observer_->OnCustomBackgroundImageUpdated();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  ASSERT_TRUE(theme->background_image);
  EXPECT_EQ(new_tab_page::mojom::NtpBackgroundImageSource::kWallpaperSearch,
            theme->background_image->image_source);
}

TEST_P(NewTabPageHandlerThemeTest, SetWallpaperSearchInspirationImage) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  CustomBackground custom_background;
  custom_background.is_uploaded_image = true;
  custom_background.local_background_id = base::Token::CreateRandom();
  custom_background.is_inspiration_image = true;
  custom_background.daily_refresh_enabled = false;
  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::make_optional(custom_background)));
  ON_CALL(mock_theme_service_, UsingDefaultTheme())
      .WillByDefault(testing::Return(false));

  ntp_custom_background_service_observer_->OnCustomBackgroundImageUpdated();
  mock_page_.FlushForTesting();

  ASSERT_TRUE(theme);
  ASSERT_TRUE(theme->background_image);
  EXPECT_EQ(new_tab_page::mojom::NtpBackgroundImageSource::
                kWallpaperSearchInspiration,
            theme->background_image->image_source);
}

TEST_P(NewTabPageHandlerThemeTest, SetThirdPartyTheme) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  CustomBackground custom_background;
  custom_background.custom_background_url = GURL("https://foo.com/img.png");
  custom_background.collection_id = "baz collection";
  custom_background.daily_refresh_enabled = false;
  custom_background.is_uploaded_image = false;

  ON_CALL(mock_ntp_custom_background_service_, GetCustomBackground())
      .WillByDefault(testing::Return(std::make_optional(custom_background)));
  ON_CALL(mock_theme_provider_, HasCustomImage(IDR_THEME_NTP_BACKGROUND))
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_theme_service_, UsingDefaultTheme())
      .WillByDefault(testing::Return(false));
  ON_CALL(mock_theme_service_, UsingExtensionTheme())
      .WillByDefault(testing::Return(true));
  ON_CALL(mock_theme_service_, GetThemeID())
      .WillByDefault(testing::Return("foo"));

  ntp_custom_background_service_observer_->OnCustomBackgroundImageUpdated();
  mock_page_.FlushForTesting();
  ASSERT_TRUE(theme);
  ASSERT_TRUE(theme->background_image);

  EXPECT_FALSE(theme->is_custom_background);
  EXPECT_FALSE(theme->is_gm3);
  EXPECT_FALSE(theme->background_image_collection_id.has_value());
  EXPECT_EQ(new_tab_page::mojom::NtpBackgroundImageSource::kThirdPartyTheme,
            theme->background_image->image_source);
}

INSTANTIATE_TEST_SUITE_P(All, NewTabPageHandlerThemeTest, ::testing::Bool());
#endif

TEST_F(NewTabPageHandlerTest, Histograms) {
  histogram_tester_.ExpectTotalCount(
      NewTabPageHandler::kModuleDismissedHistogram, 0);

  handler_->OnDismissModule("shopping_tasks");
  histogram_tester_.ExpectTotalCount(
      NewTabPageHandler::kModuleDismissedHistogram, 1);
  histogram_tester_.ExpectTotalCount(
      std::string(NewTabPageHandler::kModuleDismissedHistogram) +
          ".shopping_tasks",
      1);
}

TEST_F(NewTabPageHandlerTest, GetDoodleAnimatedDoodlesFlagEnabled) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpAnimatedDoodles);
  gfx::Animation::SetPrefersReducedMotionForTesting(false);

  EXPECT_CALL(mock_logo_service_, GetLogo(testing::_, testing::_, true))
      .Times(1);
  base::MockCallback<NewTabPageHandler::GetDoodleCallback> callback;
  handler_->GetDoodle(callback.Get());
}

TEST_F(NewTabPageHandlerTest,
       GetDoodleAnimatedDoodlesFlagEnabledAndPrefersReducedMotion) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpAnimatedDoodles);
  gfx::Animation::SetPrefersReducedMotionForTesting(true);

  EXPECT_CALL(mock_logo_service_, GetLogo(testing::_, testing::_, false))
      .Times(1);
  base::MockCallback<NewTabPageHandler::GetDoodleCallback> callback;
  handler_->GetDoodle(callback.Get());
}

TEST_F(NewTabPageHandlerTest, GetDoodleAnimatedDoodlesFlagDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(ntp_features::kNtpAnimatedDoodles);
  gfx::Animation::SetPrefersReducedMotionForTesting(false);

  EXPECT_CALL(mock_logo_service_, GetLogo(testing::_, testing::_, false))
      .Times(1);
  base::MockCallback<NewTabPageHandler::GetDoodleCallback> callback;
  handler_->GetDoodle(callback.Get());
}

TEST_F(NewTabPageHandlerTest,
       GetDoodleAnimatedDoodlesFlagDisabledAndPrefersReducedMotion) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(ntp_features::kNtpAnimatedDoodles);
  gfx::Animation::SetPrefersReducedMotionForTesting(true);

  EXPECT_CALL(mock_logo_service_, GetLogo(testing::_, testing::_, false))
      .Times(1);
  base::MockCallback<NewTabPageHandler::GetDoodleCallback> callback;
  handler_->GetDoodle(callback.Get());
}

TEST_F(NewTabPageHandlerTest, GetAnimatedDoodle) {
  search_provider_logos::EncodedLogo logo;
  logo.encoded_image =
      base::MakeRefCounted<base::RefCountedString>(std::string("light image"));
  logo.dark_encoded_image =
      base::MakeRefCounted<base::RefCountedString>(std::string("dark image"));
  logo.metadata.type = search_provider_logos::LogoType::ANIMATED;
  logo.metadata.on_click_url = GURL("https://doodle.com/on_click_url");
  logo.metadata.alt_text = "alt text";
  logo.metadata.mime_type = "light_mime_type";
  logo.metadata.dark_mime_type = "dark_mime_type";
  logo.metadata.dark_background_color = "#000001";
  logo.metadata.animated_url = GURL("https://doodle.com/light_animation");
  logo.metadata.dark_animated_url = GURL("https://doodle.com/dark_animation");
  logo.metadata.cta_log_url = GURL("https://doodle.com/light_cta_log_url");
  logo.metadata.dark_cta_log_url = GURL("https://doodle.com/dark_cta_log_url");
  logo.metadata.log_url = GURL("https://doodle.com/light_log_url");
  logo.metadata.dark_log_url = GURL("https://doodle.com/dark_log_url");
  logo.metadata.short_link = GURL("https://doodle.com/short_link");
  logo.metadata.width_px = 1;
  logo.metadata.height_px = 2;
  logo.metadata.dark_width_px = 3;
  logo.metadata.dark_height_px = 4;
  logo.metadata.super_g_url = GURL("https://doodle.com/light_super_g.png");
  logo.metadata.dark_super_g_url = GURL("https://doodle.com/dark_super_g.png");
  logo.metadata.small_url = GURL("https://doodle.com/light_small.png");
  logo.metadata.small_width_px = 120;
  logo.metadata.small_height_px = 44;
  logo.metadata.dark_small_url = GURL("https://doodle.com/dark_small.png");
  logo.metadata.dark_small_width_px = 240;
  logo.metadata.dark_small_height_px = 88;

  auto doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  ASSERT_TRUE(doodle->image);
  EXPECT_EQ("data:light_mime_type;base64,bGlnaHQgaW1hZ2U=",
            doodle->image->light->image_url);
  EXPECT_EQ("https://doodle.com/light_animation",
            doodle->image->light->animation_url);
  EXPECT_EQ(1u, doodle->image->light->width);
  EXPECT_EQ(2u, doodle->image->light->height);
  EXPECT_EQ(SK_ColorWHITE, doodle->image->light->background_color);
  EXPECT_EQ("https://doodle.com/light_cta_log_url",
            doodle->image->light->image_impression_log_url);
  EXPECT_EQ("https://doodle.com/light_log_url",
            doodle->image->light->animation_impression_log_url);
  EXPECT_EQ("data:dark_mime_type;base64,ZGFyayBpbWFnZQ==",
            doodle->image->dark->image_url);
  EXPECT_EQ("https://doodle.com/dark_animation",
            doodle->image->dark->animation_url);
  EXPECT_EQ(3u, doodle->image->dark->width);
  EXPECT_EQ(4u, doodle->image->dark->height);
  EXPECT_EQ(SkColorSetRGB(0, 0, 1), doodle->image->dark->background_color);
  EXPECT_EQ("https://doodle.com/dark_cta_log_url",
            doodle->image->dark->image_impression_log_url);
  EXPECT_EQ("https://doodle.com/dark_log_url",
            doodle->image->dark->animation_impression_log_url);
  EXPECT_EQ("https://doodle.com/on_click_url", doodle->image->on_click_url);
  EXPECT_EQ("https://doodle.com/short_link", doodle->image->share_url);
  EXPECT_EQ("alt text", doodle->description);
  EXPECT_EQ("https://doodle.com/light_super_g.png", doodle->super_g_url);
  EXPECT_EQ("https://doodle.com/dark_super_g.png", doodle->dark_super_g_url);
  ASSERT_TRUE(doodle->small_doodle);
  EXPECT_EQ("https://doodle.com/light_small.png",
            doodle->small_doodle->image_url);
  EXPECT_EQ(120u, doodle->small_doodle->width);
  EXPECT_EQ(44u, doodle->small_doodle->height);
  ASSERT_TRUE(doodle->dark_small_doodle);
  EXPECT_EQ("https://doodle.com/dark_small.png",
            doodle->dark_small_doodle->image_url);
  EXPECT_EQ(240u, doodle->dark_small_doodle->width);
  EXPECT_EQ(88u, doodle->dark_small_doodle->height);
}

TEST_F(NewTabPageHandlerTest, GetDoodleEncodesCachedSuperGAsDataUrl) {
  search_provider_logos::EncodedLogo logo;
  logo.encoded_image =
      base::MakeRefCounted<base::RefCountedString>("light image");
  logo.super_g_encoded_image =
      base::MakeRefCounted<base::RefCountedString>("light super g");
  logo.dark_super_g_encoded_image =
      base::MakeRefCounted<base::RefCountedString>("dark super g");
  logo.metadata.type = search_provider_logos::LogoType::SIMPLE;
  logo.metadata.mime_type = "image/png";
  logo.metadata.super_g_url = GURL("https://doodle.com/light_super_g.png");
  logo.metadata.dark_super_g_url = GURL("https://doodle.com/dark_super_g.png");

  auto doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  EXPECT_EQ("data:image/png;base64,bGlnaHQgc3VwZXIgZw==", doodle->super_g_url);
  EXPECT_EQ("data:image/png;base64,ZGFyayBzdXBlciBn", doodle->dark_super_g_url);

  // Absent cached PNG falls back to the HTTPS URL.
  logo.super_g_encoded_image = nullptr;
  logo.dark_super_g_encoded_image = nullptr;

  doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  EXPECT_EQ("https://doodle.com/light_super_g.png", doodle->super_g_url);
  EXPECT_EQ("https://doodle.com/dark_super_g.png", doodle->dark_super_g_url);

  // Oversized PNG whose base64 data URL would exceed url::kMaxURLChars falls
  // back to the HTTPS URL instead of serializing as empty over Mojo.
  logo.super_g_encoded_image = base::MakeRefCounted<base::RefCountedString>(
      std::string(url::kMaxURLChars, 'a'));

  doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  EXPECT_EQ("https://doodle.com/light_super_g.png", doodle->super_g_url);
}

TEST_F(NewTabPageHandlerTest, GetDoodleIgnoresInvalidRailDoodleFields) {
  search_provider_logos::EncodedLogo logo;
  logo.encoded_image =
      base::MakeRefCounted<base::RefCountedString>("light image");
  logo.metadata.type = search_provider_logos::LogoType::SIMPLE;
  logo.metadata.mime_type = "image/png";
  logo.metadata.super_g_url = GURL("http://doodle.com/light_super_g.png");
  logo.metadata.dark_super_g_url = GURL("javascript:alert(1)");
  logo.metadata.small_url = GURL("http://doodle.com/light_small.png");
  logo.metadata.small_width_px = 120;
  logo.metadata.small_height_px = 44;
  logo.metadata.dark_small_url = GURL("https://doodle.com/dark_small.png");
  logo.metadata.dark_small_width_px = 0;
  logo.metadata.dark_small_height_px = -1;

  auto doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  EXPECT_FALSE(doodle->super_g_url.has_value());
  EXPECT_FALSE(doodle->dark_super_g_url.has_value());
  EXPECT_FALSE(doodle->small_doodle);
  EXPECT_FALSE(doodle->dark_small_doodle);

  // Also reject non-HTTP schemes like file: and data:.
  logo.metadata.super_g_url = GURL("file:///tmp/light_super_g.png");
  logo.metadata.dark_super_g_url = GURL("data:image/png;base64,AA==");
  logo.metadata.small_url = GURL("data:image/png;base64,AA==");
  logo.metadata.dark_small_url = GURL("file:///tmp/dark_small.png");
  logo.metadata.dark_small_width_px = 120;
  logo.metadata.dark_small_height_px = 44;

  doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  EXPECT_FALSE(doodle->super_g_url.has_value());
  EXPECT_FALSE(doodle->dark_super_g_url.has_value());
  EXPECT_FALSE(doodle->small_doodle);
  EXPECT_FALSE(doodle->dark_small_doodle);
}

TEST_F(NewTabPageHandlerTest, GetDoodleWithoutShareUrl) {
  search_provider_logos::EncodedLogo logo;
  logo.encoded_image =
      base::MakeRefCounted<base::RefCountedString>(std::string("light image"));
  logo.metadata.type = search_provider_logos::LogoType::SIMPLE;
  logo.metadata.mime_type = "image/png";

  new_tab_page::mojom::DoodlePtr doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  ASSERT_TRUE(doodle->image);
  EXPECT_FALSE(doodle->image->on_click_url.has_value());
  EXPECT_FALSE(doodle->image->share_url.has_value());
}

TEST_F(NewTabPageHandlerTest, GetDoodleWithInvalidShareUrl) {
  search_provider_logos::EncodedLogo logo;
  logo.encoded_image =
      base::MakeRefCounted<base::RefCountedString>(std::string("light image"));
  logo.metadata.type = search_provider_logos::LogoType::SIMPLE;
  logo.metadata.mime_type = "image/png";
  logo.metadata.short_link = GURL("invalid");

  new_tab_page::mojom::DoodlePtr doodle = GetDoodle(logo);

  ASSERT_TRUE(doodle);
  ASSERT_TRUE(doodle->image);
  EXPECT_FALSE(doodle->image->share_url.has_value());
}

TEST_F(NewTabPageHandlerTest, OnStaticDoodleImageClicked) {
  handler_->OnDoodleImageClicked(
      /*type=*/new_tab_page::mojom::DoodleImageType::kStatic,
      /*log_url=*/std::nullopt);

  histogram_tester_.ExpectBucketCount("NewTabPage.LogoClick", 0, 1);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(NewTabPageHandlerTest, OnAnimatedDoodleImageClicked) {
  handler_->OnDoodleImageClicked(
      /*type=*/new_tab_page::mojom::DoodleImageType::kAnimation,
      /*log_url=*/GURL("https://doodle.com/log"));

  histogram_tester_.ExpectBucketCount("NewTabPage.LogoClick", 2, 1);
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://doodle.com/log", ""));
}

TEST_F(NewTabPageHandlerTest, OnStaticDoodleImageRendered) {
  base::MockCallback<NewTabPageHandler::OnDoodleImageRenderedCallback> callback;
  std::optional<std::string> image_click_params;
  std::optional<GURL> interaction_log_url;
  std::optional<std::string> shared_id;
  EXPECT_CALL(callback, Run(_, _, _))
      .Times(1)
      .WillOnce(DoAll(SaveArg<0>(&image_click_params),
                      SaveArg<1>(&interaction_log_url),
                      SaveArg<2>(&shared_id)));

  handler_->OnDoodleImageRendered(
      /*type=*/new_tab_page::mojom::DoodleImageType::kStatic,
      /*time=*/0,
      /*log_url=*/GURL("https://doodle.com/log"), callback.Get());

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://doodle.com/log", R"()]}'
  {
    "ddllog": {
      "target_url_params": "foo params",
      "interaction_log_url": "/bar_log",
      "encoded_ei": "baz ei"
    }
  })"));
  EXPECT_THAT(image_click_params, Optional(std::string("foo params")));
  EXPECT_THAT(interaction_log_url,
              Optional(GURL("https://www.google.com/bar_log")));
  EXPECT_THAT(shared_id, Optional(std::string("baz ei")));
  histogram_tester_.ExpectBucketCount("NewTabPage.LogoShown", 0, 1);
  histogram_tester_.ExpectBucketCount("NewTabPage.LogoShown.FromCache", 0, 1);
  histogram_tester_.ExpectTotalCount("NewTabPage.LogoShownTime2", 1);
}

TEST_F(NewTabPageHandlerTest, OnAnimatedDoodleImageRendered) {
  base::MockCallback<NewTabPageHandler::OnDoodleImageRenderedCallback> callback;
  std::optional<std::string> image_click_params;
  std::optional<GURL> interaction_log_url;
  std::optional<std::string> shared_id;
  EXPECT_CALL(callback, Run(_, _, _))
      .Times(1)
      .WillOnce(DoAll(SaveArg<0>(&image_click_params),
                      SaveArg<1>(&interaction_log_url),
                      SaveArg<2>(&shared_id)));

  handler_->OnDoodleImageRendered(
      /*type=*/new_tab_page::mojom::DoodleImageType::kAnimation,
      /*time=*/0,
      /*log_url=*/GURL("https://doodle.com/log"), callback.Get());

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://doodle.com/log", R"()]}'
  {
    "ddllog": {
      "target_url_params": "foo params",
      "interaction_log_url": "/bar_log",
      "encoded_ei": "baz ei"
    }
  })"));
  EXPECT_THAT(image_click_params, Optional(std::string("foo params")));
  EXPECT_THAT(interaction_log_url,
              Optional(GURL("https://www.google.com/bar_log")));
  EXPECT_THAT(shared_id, Optional(std::string("baz ei")));
  histogram_tester_.ExpectBucketCount("NewTabPage.LogoShown", 2, 1);
  histogram_tester_.ExpectBucketCount("NewTabPage.LogoShown.FromCache", 2, 1);
  histogram_tester_.ExpectTotalCount("NewTabPage.LogoShownTime2", 1);
}

TEST_F(NewTabPageHandlerTest, OnDoodleImageRenderedErrorOrMalformedResponse) {
  base::MockCallback<NewTabPageHandler::OnDoodleImageRenderedCallback>
      http_error_callback;
  EXPECT_CALL(http_error_callback,
              Run(Optional(std::string("")), testing::Eq(std::nullopt),
                  Optional(std::string(""))));

  handler_->OnDoodleImageRendered(
      /*type=*/new_tab_page::mojom::DoodleImageType::kStatic,
      /*time=*/0,
      /*log_url=*/GURL("https://doodle.com/log_error"),
      http_error_callback.Get());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://doodle.com/log_error", "", net::HTTP_INTERNAL_SERVER_ERROR));

  base::MockCallback<NewTabPageHandler::OnDoodleImageRenderedCallback>
      malformed_callback;
  EXPECT_CALL(malformed_callback,
              Run(Optional(std::string("")), testing::Eq(std::nullopt),
                  Optional(std::string(""))));

  handler_->OnDoodleImageRendered(
      /*type=*/new_tab_page::mojom::DoodleImageType::kStatic,
      /*time=*/0,
      /*log_url=*/GURL("https://doodle.com/log_malformed"),
      malformed_callback.Get());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://doodle.com/log_malformed", ")]}'[]"));
}

TEST_F(NewTabPageHandlerTest, OnDoodleShared) {
  handler_->OnDoodleShared(new_tab_page::mojom::DoodleShareChannel::kEmail,
                           "food_id", "bar_id");

  EXPECT_TRUE(test_url_loader_factory_.IsPending(
      "https://www.google.com/"
      "gen_204?atype=i&ct=doodle&ntp=2&cad=sh,5,ct:food_id&ei=bar_id"));
}

class NewTabPageHandlerMicrosoftAuthStateTest
    : public NewTabPageHandlerTest,
      public ::testing::WithParamInterface<MicrosoftAuthService::AuthState> {
 public:
  NewTabPageHandlerMicrosoftAuthStateTest() {
    profile_->GetTestingPrefService()->SetManagedPref(
        prefs::kNtpSharepointModuleVisible, base::Value(true));
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpMicrosoftAuthenticationModule,
                              ntp_features::kNtpSharepointModule,
                              ntp_features::kNtpOutlookCalendarModule},
        /*disabled_features=*/{});

    mock_microsoft_auth_service_ = static_cast<MockMicrosoftAuthService*>(
        MicrosoftAuthServiceFactory::GetForProfile(profile_.get()));
    EXPECT_CALL(*mock_microsoft_auth_service_, AddObserver)
        .Times(1)
        .WillOnce(testing::SaveArg<0>(&microsoft_auth_service_observer_));
  }

  MockMicrosoftAuthService& mock_microsoft_auth_service() {
    return *mock_microsoft_auth_service_;
  }

  MicrosoftAuthServiceObserver& microsoft_auth_service_observer() {
    return *microsoft_auth_service_observer_;
  }

  void SetAuthState(MicrosoftAuthService::AuthState state) {
    ON_CALL(mock_microsoft_auth_service(), GetAuthState())
        .WillByDefault(testing::Return(state));
  }

  MicrosoftAuthService::AuthState AuthState() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<MockMicrosoftAuthService> mock_microsoft_auth_service_;
  raw_ptr<MicrosoftAuthServiceObserver> microsoft_auth_service_observer_;
};

TEST_P(NewTabPageHandlerMicrosoftAuthStateTest, OnAuthStateUpdated) {
  SetAuthState(AuthState());

  microsoft_auth_service_observer().OnAuthStateUpdated();
  mock_page_.FlushForTesting();

  base::ListValue auth_dependent_modules;
  for (const char* id : ntp_modules::kMicrosoftAuthDependentModuleIds) {
    auth_dependent_modules.Append(id);
  }
  const std::string auth_id = ntp_modules::kMicrosoftAuthenticationModuleId;
  base::ListValue expected_disabled_modules;
  switch (AuthState()) {
    case MicrosoftAuthService::AuthState::kNone:
      break;
    case MicrosoftAuthService::AuthState::kError:
      expected_disabled_modules = std::move(auth_dependent_modules);
      break;
    case MicrosoftAuthService::AuthState::kSuccess:
      expected_disabled_modules.Append(auth_id);
      break;
  }

  EXPECT_EQ(profile_->GetPrefs()->GetList(prefs::kNtpHiddenModules),
            expected_disabled_modules);
}

TEST_P(NewTabPageHandlerMicrosoftAuthStateTest,
       UpdateModulesLoadableTriggersPageCall) {
  SetAuthState(AuthState());

  handler_->UpdateModulesLoadable();

  if (AuthState() == MicrosoftAuthService::AuthState::kNone) {
    EXPECT_CALL(mock_page_, SetModulesLoadable()).Times(0);
  } else {
    EXPECT_CALL(mock_page_, SetModulesLoadable()).Times(1);
  }

  mock_page_.FlushForTesting();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    NewTabPageHandlerMicrosoftAuthStateTest,
    ::testing::Values(MicrosoftAuthService::AuthState::kNone,
                      MicrosoftAuthService::AuthState::kError,
                      MicrosoftAuthService::AuthState::kSuccess));

TEST_F(NewTabPageHandlerTest, GetModulesIdNames) {
  std::vector<new_tab_page::mojom::ModuleIdNamePtr> modules_details;
  base::MockCallback<NewTabPageHandler::GetModulesIdNamesCallback> callback;
  EXPECT_CALL(callback, Run(_))
      .Times(1)
      .WillOnce([&modules_details](
                    std::vector<new_tab_page::mojom::ModuleIdNamePtr> arg) {
        modules_details = std::move(arg);
      });
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpDriveModule},
      /*disabled_features=*/{});
  handler_->GetModulesIdNames(callback.Get());
  EXPECT_EQ(modules_details.size(), 1u);
  EXPECT_EQ(modules_details.front()->id, ntp_modules::kDriveModuleId);
}

TEST_F(NewTabPageHandlerTest, GetModulesOrder) {
  std::vector<std::string> module_ids;
  base::MockCallback<NewTabPageHandler::GetModulesOrderCallback> callback;
  EXPECT_CALL(callback, Run(_)).Times(1).WillOnce(SaveArg<0>(&module_ids));
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpModulesOrder,
        {{ntp_features::kNtpModulesOrderParam, "bar,baz,drive"}}}},
      {});

  handler_->GetModulesOrder(callback.Get());
  EXPECT_THAT(module_ids,
              ElementsAre("bar", "baz", "drive", "microsoft_authentication",
                          "outlook_calendar", "microsoft_files",
                          "google_calendar", "tab_resumption"));
}

class NewTabPageHandlerModuleRemovalTest : public NewTabPageHandlerTest {
 public:
  // Wrapper around GetModulesEligibleForRemoval, for deduping the callback.
  std::vector<std::string> WrapGetModulesEligibleForRemoval() {
    std::vector<std::string> result;
    base::MockCallback<NewTabPageHandler::GetModulesEligibleForRemovalCallback>
        callback;
    EXPECT_CALL(callback, Run(_))
        .Times(1)
        .WillOnce([&result](std::vector<std::string> arg) {
          result = std::move(arg);
        });

    handler_->GetModulesEligibleForRemoval(callback.Get());

    return result;
  }
};

TEST_F(NewTabPageHandlerModuleRemovalTest,
       GetModulesEligibleForRemovalFeatureDisabled) {
  // Arrange.
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {}, {
              {ntp_features::kNtpFeatureOptimizationModuleRemoval},
          });

  // Act.
  std::vector<std::string> removed_modules = WrapGetModulesEligibleForRemoval();

  // Assert.
  EXPECT_EQ(0u, removed_modules.size());
}

TEST_F(NewTabPageHandlerModuleRemovalTest,
       GetModulesEligibleForRemovalIsManagedPreference) {
  // Arrange.
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpFeatureOptimizationModuleRemoval,
           {
               {"ModuleMinStalenessUpdateTimeInterval", "24h"},
               {"StaleModulesCountThreshold", "14"},
           }},
      },
      {});

  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(true));

  // Act.
  std::vector<std::string> removed_modules = WrapGetModulesEligibleForRemoval();

  // Assert.
  EXPECT_EQ(0u, removed_modules.size());
}

TEST_F(NewTabPageHandlerModuleRemovalTest,
       GetModulesEligibleForRemovalAllModulesForceDisabled) {
  // Arrange.
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpFeatureOptimizationModuleRemoval,
           {
               {"ModuleMinStalenessUpdateTimeInterval", "24h"},
               {"StaleModulesCountThreshold", "14"},
           }},
      },
      {});

  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  update->Set(ntp_modules::kAllModulesId, true);

  // Act.
  std::vector<std::string> removed_modules = WrapGetModulesEligibleForRemoval();

  // Assert.
  EXPECT_EQ(0u, removed_modules.size());
}

TEST_F(NewTabPageHandlerModuleRemovalTest,
       GetModulesEligibleForRemovalModuleForceDisabled) {
  // Arrange.
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpFeatureOptimizationModuleRemoval,
           {
               {"ModuleMinStalenessUpdateTimeInterval", "24h"},
               {"StaleModulesCountThreshold", "14"},
           }},
      },
      {});

  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  update->Set(ntp_modules::kDriveModuleId, true);

  // Act.
  std::vector<std::string> removed_modules = WrapGetModulesEligibleForRemoval();

  // Assert.
  EXPECT_EQ(0u, removed_modules.size());
}

TEST_F(NewTabPageHandlerModuleRemovalTest,
       GetModulesEligibleForRemovalModuleBelowStalenessThreshold) {
  // Arrange.
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpFeatureOptimizationModuleRemoval,
           {
               {"ModuleMinStalenessUpdateTimeInterval", "24h"},
               {"StaleModulesCountThreshold", "14"},
           }},
      },
      {});

  const int below_staleness_threshold = 1;
  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              ntp_prefs::kNtpModuleStalenessCountDict);
  update->Set(ntp_modules::kDriveModuleId, below_staleness_threshold);

  // Act.
  std::vector<std::string> removed_modules = WrapGetModulesEligibleForRemoval();

  // Assert.
  EXPECT_EQ(0u, removed_modules.size());
}

TEST_F(NewTabPageHandlerModuleRemovalTest,
       GetModulesEligibleForRemovalModuleAboveStalenessThreshold) {
  // Arrange.
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpFeatureOptimizationModuleRemoval,
           {
               {"ModuleMinStalenessUpdateTimeInterval", "24h"},
               {"StaleModulesCountThreshold", "14"},
           }},
      },
      {});

  const int above_staleness_threshold = 100;
  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              ntp_prefs::kNtpModuleStalenessCountDict);
  update->Set(ntp_modules::kDriveModuleId, above_staleness_threshold);

  // Act.
  std::vector<std::string> removed_modules = WrapGetModulesEligibleForRemoval();

  // Assert.
  EXPECT_EQ(1u, removed_modules.size());
  EXPECT_TRUE(
      std::ranges::contains(removed_modules, ntp_modules::kDriveModuleId));
}

TEST_F(NewTabPageHandlerTest, SetModulesDisabledTrueDisabledAndTrueUserAction) {
  // Arrange.
  ScopedListPrefUpdate update(profile_->GetPrefs(), prefs::kNtpDisabledModules);
  base::ListValue& initial_disabled_modules_list = update.Get();
  initial_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);

  std::vector<std::string> set_disabled_modules_true = {
      ntp_modules::kDriveModuleId,
      ntp_modules::kGoogleCalendarModuleId,
  };

  base::ListValue expected_disabled_modules_list;
  expected_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);
  expected_disabled_modules_list.Append(ntp_modules::kDriveModuleId);
  expected_disabled_modules_list.Append(ntp_modules::kGoogleCalendarModuleId);

  // Act.
  handler_->SetModulesDisabled(set_disabled_modules_true, /*disabled=*/true,
                               /*is_user_action=*/true);

  // Assert.
  EXPECT_EQ(expected_disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));

  const base::DictValue& removal_disabled_dict = profile_->GetPrefs()->GetDict(
      ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  EXPECT_TRUE(removal_disabled_dict.FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
  EXPECT_TRUE(
      removal_disabled_dict.FindBool(ntp_modules::kGoogleCalendarModuleId)
          .value_or(false));

  const base::DictValue& interacted_count_dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpModulesInteractedCountDict);
  EXPECT_EQ(
      1,
      interacted_count_dict.FindInt(ntp_modules::kDriveModuleId).value_or(0));
  EXPECT_EQ(1,
            interacted_count_dict.FindInt(ntp_modules::kGoogleCalendarModuleId)
                .value_or(0));
}

TEST_F(NewTabPageHandlerTest,
       SetModulesDisabledFalseDisabledAndTrueUserAction) {
  // Arrange.
  ScopedListPrefUpdate update(profile_->GetPrefs(), prefs::kNtpDisabledModules);
  base::ListValue& initial_disabled_modules_list = update.Get();
  initial_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);
  initial_disabled_modules_list.Append(ntp_modules::kDriveModuleId);
  initial_disabled_modules_list.Append(ntp_modules::kGoogleCalendarModuleId);

  std::vector<std::string> set_disabled_modules_false = {
      ntp_modules::kDriveModuleId,
      ntp_modules::kGoogleCalendarModuleId,
  };

  base::ListValue expected_disabled_modules_list;
  expected_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);

  // Act.
  handler_->SetModulesDisabled(set_disabled_modules_false, /*disabled=*/false,
                               /*is_user_action=*/true);

  // Assert.
  EXPECT_EQ(expected_disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));
  const base::DictValue& removal_disabled_dict = profile_->GetPrefs()->GetDict(
      ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  EXPECT_TRUE(removal_disabled_dict.FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
  EXPECT_TRUE(
      removal_disabled_dict.FindBool(ntp_modules::kGoogleCalendarModuleId)
          .value_or(false));

  const base::DictValue& interacted_count_dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpModulesInteractedCountDict);
  EXPECT_EQ(
      1,
      interacted_count_dict.FindInt(ntp_modules::kDriveModuleId).value_or(0));
  EXPECT_EQ(1,
            interacted_count_dict.FindInt(ntp_modules::kGoogleCalendarModuleId)
                .value_or(0));
}

TEST_F(NewTabPageHandlerTest,
       SetModulesDisabledTrueDisabledAndFalseUserAction) {
  // Arrange.
  ScopedListPrefUpdate update(profile_->GetPrefs(), prefs::kNtpDisabledModules);
  base::ListValue& initial_disabled_modules_list = update.Get();
  initial_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);

  std::vector<std::string> set_disabled_modules_true = {
      ntp_modules::kDriveModuleId,
      ntp_modules::kGoogleCalendarModuleId,
  };

  base::ListValue expected_disabled_modules_list;
  expected_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);
  expected_disabled_modules_list.Append(ntp_modules::kDriveModuleId);
  expected_disabled_modules_list.Append(ntp_modules::kGoogleCalendarModuleId);

  // Act.
  handler_->SetModulesDisabled(set_disabled_modules_true, /*disabled=*/true,
                               /*is_user_action=*/false);

  // Assert.
  EXPECT_EQ(expected_disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));

  const base::DictValue& removal_disabled_dict = profile_->GetPrefs()->GetDict(
      ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  EXPECT_TRUE(removal_disabled_dict.FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
  EXPECT_TRUE(
      removal_disabled_dict.FindBool(ntp_modules::kGoogleCalendarModuleId)
          .value_or(false));

  const base::DictValue& interacted_count_dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpModulesInteractedCountDict);
  EXPECT_EQ(
      0,
      interacted_count_dict.FindInt(ntp_modules::kDriveModuleId).value_or(0));
  EXPECT_EQ(0,
            interacted_count_dict.FindInt(ntp_modules::kGoogleCalendarModuleId)
                .value_or(0));
}

TEST_F(NewTabPageHandlerTest,
       SetModulesDisabledFalseDisabledAndFalseUserAction) {
  // Arrange.
  ScopedListPrefUpdate update(profile_->GetPrefs(), prefs::kNtpDisabledModules);
  base::ListValue& initial_disabled_modules_list = update.Get();
  initial_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);
  initial_disabled_modules_list.Append(ntp_modules::kDriveModuleId);
  initial_disabled_modules_list.Append(ntp_modules::kGoogleCalendarModuleId);

  std::vector<std::string> set_disabled_modules_false = {
      ntp_modules::kDriveModuleId,
      ntp_modules::kGoogleCalendarModuleId,
  };

  base::ListValue expected_disabled_modules_list;
  expected_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);

  // Act.
  handler_->SetModulesDisabled(set_disabled_modules_false, /*disabled=*/false,
                               /*is_user_action=*/false);

  // Assert.
  EXPECT_EQ(expected_disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));

  const base::DictValue& removal_disabled_dict = profile_->GetPrefs()->GetDict(
      ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  EXPECT_TRUE(removal_disabled_dict.FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
  EXPECT_TRUE(
      removal_disabled_dict.FindBool(ntp_modules::kGoogleCalendarModuleId)
          .value_or(false));

  const base::DictValue& interacted_count_dict =
      profile_->GetPrefs()->GetDict(prefs::kNtpModulesInteractedCountDict);
  EXPECT_EQ(
      0,
      interacted_count_dict.FindInt(ntp_modules::kDriveModuleId).value_or(0));
  EXPECT_EQ(0,
            interacted_count_dict.FindInt(ntp_modules::kGoogleCalendarModuleId)
                .value_or(0));
}

TEST_F(NewTabPageHandlerTest, SetModulesDisabledEmptyList) {
  // Arrange.
  ScopedListPrefUpdate update(profile_->GetPrefs(), prefs::kNtpDisabledModules);
  base::ListValue& initial_disabled_modules_list = update.Get();
  initial_disabled_modules_list.Append(ntp_modules::kDriveModuleId);
  initial_disabled_modules_list.Append(ntp_modules::kGoogleCalendarModuleId);
  initial_disabled_modules_list.Append(ntp_modules::kOutlookCalendarModuleId);

  std::vector<std::string> set_disabled_modules_empty = {};

  // Act.
  handler_->SetModulesDisabled(set_disabled_modules_empty, /*disabled=*/true,
                               /*is_user_action=*/true);

  // Assert.
  EXPECT_EQ(initial_disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(NewTabPageHandlerTest, SurveyLaunchedEligibleModulesCriteria) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {features::kHappinessTrackingSurveysForDesktopNtpModules,
           {{ntp_features::kNtpModulesEligibleForHappinessTrackingSurveyParam,
             "google_calendar,drive"}}},
      },
      {});

  EXPECT_CALL(*mock_hats_service(),
              LaunchDelayedSurveyForWebContents(_, _, _, _, _, _, _, _, _, _))
      .Times(1);
  const std::vector<std::string> module_ids = {
      ntp_modules::kGoogleCalendarModuleId,
      ntp_modules::kMostRelevantTabResumptionModuleId};
  handler_->OnModulesLoadedWithData(module_ids);

  for (const auto& module_id : module_ids) {
    EXPECT_EQ(
        1, GetDictPrefKeyCount(profile_.get(),
                               prefs::kNtpModulesLoadedCountDict, module_id));
  }
}

TEST_F(NewTabPageHandlerTest, SurveyLaunchSkippedEligibleModulesCriteria) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {features::kHappinessTrackingSurveysForDesktopNtpModules,
           {{ntp_features::kNtpModulesEligibleForHappinessTrackingSurveyParam,
             ntp_modules::kDriveModuleId}}},
      },
      {});

  EXPECT_CALL(*mock_hats_service(),
              LaunchDelayedSurveyForWebContents(_, _, _, _, _, _, _, _, _, _))
      .Times(0);
  const std::vector<std::string> module_ids = {
      ntp_modules::kGoogleCalendarModuleId};
  handler_->OnModulesLoadedWithData(module_ids);

  for (const auto& module_id : module_ids) {
    EXPECT_EQ(
        1, GetDictPrefKeyCount(profile_.get(),
                               prefs::kNtpModulesLoadedCountDict, module_id));
  }
}
#endif

TEST_F(NewTabPageHandlerTest, SetModuleDisabled) {
  base::ListValue disabled_modules_list;
  EXPECT_EQ(disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));

  std::vector<std::string> module_ids = {ntp_modules::kDriveModuleId};
  handler_->SetModulesDisabled(module_ids, /*disabled=*/true,
                               /*is_user_action=*/true);
  EXPECT_CALL(mock_page_, SetDisabledModules).Times(1);
  mock_page_.FlushForTesting();

  disabled_modules_list.Append(ntp_modules::kDriveModuleId);
  EXPECT_EQ(disabled_modules_list,
            profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules));

  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
}

TEST_F(NewTabPageHandlerTest, SetModuleHiddenAndDisabled) {
  bool all;
  std::vector<std::string> disabled_module_ids;
  EXPECT_CALL(mock_page_, SetDisabledModules)
      .Times(2)
      .WillRepeatedly(
          [&all, &disabled_module_ids](
              bool all_arg, std::vector<std::string> module_ids_arg) {
            all = all_arg;
            disabled_module_ids = std::move(module_ids_arg);
          });
  mock_page_.FlushForTesting();

  base::ListValue hidden_modules_list;
  hidden_modules_list.Append(ntp_modules::kDriveModuleId);
  profile_->GetPrefs()->SetList(prefs::kNtpHiddenModules,
                                std::move(hidden_modules_list));
  mock_page_.FlushForTesting();
  EXPECT_FALSE(all);
  EXPECT_EQ(1u, disabled_module_ids.size());
  EXPECT_EQ(disabled_module_ids[0], ntp_modules::kDriveModuleId);

  std::vector<std::string> module_ids = {ntp_modules::kDriveModuleId};
  handler_->SetModulesDisabled(module_ids, /*disabled=*/true,
                               /*is_user_action=*/true);
  mock_page_.FlushForTesting();
  // Ensure |disabled_module_ids| still only has one entry for
  // `ntp_modules::kDriveModuleId`.
  EXPECT_FALSE(all);
  EXPECT_EQ(1u, disabled_module_ids.size());
  EXPECT_EQ(disabled_module_ids[0], ntp_modules::kDriveModuleId);

  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
}

TEST_F(NewTabPageHandlerTest, SetModuleHiddenAndDisabledCardsManagedVisible) {
  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(true));
  bool all;
  std::vector<std::string> disabled_module_ids;
  EXPECT_CALL(mock_page_, SetDisabledModules)
      .Times(3)
      .WillRepeatedly(
          [&all, &disabled_module_ids](
              bool all_arg, std::vector<std::string> module_ids_arg) {
            all = all_arg;
            disabled_module_ids = std::move(module_ids_arg);
          });
  mock_page_.FlushForTesting();

  // Managed card visibility should ignore disabling of cards.
  std::vector<std::string> module_ids = {ntp_modules::kDriveModuleId};
  handler_->SetModulesDisabled(module_ids, /*disabled=*/true,
                               /*is_user_action=*/true);
  mock_page_.FlushForTesting();
  EXPECT_FALSE(all);
  EXPECT_TRUE(disabled_module_ids.empty());

  // Managed card visibility that forces display of cards should respect
  // hidden cards.
  base::ListValue hidden_modules_list;
  hidden_modules_list.Append(ntp_modules::kDriveModuleId);
  profile_->GetPrefs()->SetList(prefs::kNtpHiddenModules,
                                std::move(hidden_modules_list));
  mock_page_.FlushForTesting();
  EXPECT_FALSE(all);
  EXPECT_EQ(1u, disabled_module_ids.size());
  EXPECT_EQ(disabled_module_ids[0], ntp_modules::kDriveModuleId);

  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
}

TEST_F(NewTabPageHandlerTest,
       SetModuleHiddenAndDisabledCardsManagedNotVisible) {
  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(false));
  bool all;
  std::vector<std::string> disabled_module_ids;
  EXPECT_CALL(mock_page_, SetDisabledModules)
      .Times(3)
      .WillRepeatedly(
          [&all, &disabled_module_ids](
              bool all_arg, std::vector<std::string> module_ids_arg) {
            all = all_arg;
            disabled_module_ids = std::move(module_ids_arg);
          });
  mock_page_.FlushForTesting();

  // Managed card visibility of cards should ignore hidden and disabled cards
  // and send a value of true for all cards being disabled.
  base::ListValue hidden_modules_list;
  hidden_modules_list.Append(ntp_modules::kDriveModuleId);
  profile_->GetPrefs()->SetList(prefs::kNtpHiddenModules,
                                std::move(hidden_modules_list));
  mock_page_.FlushForTesting();
  EXPECT_TRUE(all);
  EXPECT_TRUE(disabled_module_ids.empty());

  std::vector<std::string> module_ids = {ntp_modules::kDriveModuleId};
  handler_->SetModulesDisabled(module_ids, /*disabled=*/true,
                               /*is_user_action=*/true);
  mock_page_.FlushForTesting();
  EXPECT_TRUE(all);
  EXPECT_TRUE(disabled_module_ids.empty());

  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .FindBool(ntp_modules::kDriveModuleId)
                  .value_or(false));
}

TEST_F(NewTabPageHandlerTest, SetModulesVisible) {
  handler_->SetModulesVisible(true);
  EXPECT_CALL(mock_page_, SetDisabledModules).Times(1);
  mock_page_.FlushForTesting();

  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kNtpModulesVisible));

  const std::optional<bool> all_modules_auto_removal_disabled =
      profile_->GetPrefs()
          ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
          .FindBool(ntp_modules::kAllModulesId);
  EXPECT_TRUE(all_modules_auto_removal_disabled.value_or(false));
}

TEST_F(NewTabPageHandlerTest, SetModulesNotVisible) {
  handler_->SetModulesVisible(false);
  EXPECT_CALL(mock_page_, SetDisabledModules).Times(1);
  mock_page_.FlushForTesting();

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(prefs::kNtpModulesVisible));

  const std::optional<bool> all_modules_auto_removal_disabled =
      profile_->GetPrefs()
          ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
          .FindBool(ntp_modules::kAllModulesId);
  EXPECT_TRUE(all_modules_auto_removal_disabled.value_or(false));
}

TEST_F(NewTabPageHandlerTest, ModulesVisiblePrefChangeTriggersPageCall) {
  profile_->GetPrefs()->SetBoolean(prefs::kNtpModulesVisible, true);
  EXPECT_CALL(mock_page_, SetDisabledModules).Times(1);
  mock_page_.FlushForTesting();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(NewTabPageHandlerTest, ShowWebstoreToast) {
  profile_->GetPrefs()->SetInteger(prefs::kSeedColorChangeCount, 1);

  EXPECT_CALL(mock_page_, ShowWebstoreToast).Times(1);
  mock_page_.FlushForTesting();
}

TEST_F(NewTabPageHandlerTest, DoNotShowWebstoreToastOnCountExceeded) {
  profile_->GetPrefs()->SetInteger(prefs::kSeedColorChangeCount, 4);

  EXPECT_CALL(mock_page_, ShowWebstoreToast).Times(0);
  mock_page_.FlushForTesting();
}
#endif

TEST_F(NewTabPageHandlerTest, IncrementComposeButtonShownCount) {
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kNtpComposeButtonShownCountPrefName),
            0);

  handler_->IncrementComposeButtonShownCount();

  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kNtpComposeButtonShownCountPrefName),
            1);
}

#if !BUILDFLAG(IS_ANDROID)
class NewTabPageHandlerHaTSTest : public NewTabPageHandlerTest {
 public:
  static constexpr char kSampleModuleId[] = "sample_module_id";
  static constexpr char kSampleTriggerId[] = "sample_trigger_id";
  static constexpr int kSampleDelayTimeMs = 15000;
  static constexpr int kSampleIgnoreCriteriaThreshold = 20;

  NewTabPageHandlerHaTSTest() {
    auto interaction_module_trigger_ids_dict = base::DictValue();
    const auto kInteractionNames =
        std::array<std::string, 4>{"disable", "dismiss", "ignore", "use"};
    for (const auto& interaction_name : kInteractionNames) {
      interaction_module_trigger_ids_dict.Set(
          interaction_name,
          base::DictValue().Set(kSampleModuleId, kSampleTriggerId));
    }

    base::test::ScopedFeatureList features;
    feature_list_.InitWithFeaturesAndParameters(
        {
            {features::kHappinessTrackingSurveysForDesktopNtpModules,
             {{ntp_features::kNtpModulesInteractionBasedSurveyEligibleIdsParam,
               base::WriteJson(interaction_module_trigger_ids_dict).value()},
              {ntp_features::kNtpModuleIgnoredHaTSDelayTimeParam,
               base::NumberToString(kSampleDelayTimeMs)},
              {ntp_features::kNtpModuleIgnoredCriteriaThreshold,
               base::NumberToString(kSampleIgnoreCriteriaThreshold)}}},
        },
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(NewTabPageHandlerHaTSTest, ModuleInteractionTriggersHaTS) {
  const auto& kSampleModuleId = NewTabPageHandlerHaTSTest::kSampleModuleId;
  const size_t kInteractionNamesCount = 3;
  const auto kInteractionNames =
      std::array<std::string, kInteractionNamesCount>{"disable", "dismiss",
                                                      "use"};
  for (const auto& interaction : kInteractionNames) {
    int timeout_ms;
    std::optional<std::string> supplied_trigger_id;
    EXPECT_CALL(*mock_hats_service(),
                LaunchDelayedSurveyForWebContents(kHatsSurveyTriggerNtpModules,
                                                  web_contents_.get(), _, _, _,
                                                  _, _, _, _, _))
        .Times(1)
        .WillOnce(DoAll(SaveArg<2>(&timeout_ms),
                        SaveArg<8>(&supplied_trigger_id),
                        testing::Return(HatsService::LaunchError::kNone)));

    if (interaction == "disable") {
      handler_->SetModulesDisabled({kSampleModuleId}, /*disabled=*/true,
                                   /*is_user_action=*/true);
    } else if (interaction == "dismiss") {
      handler_->OnDismissModule(kSampleModuleId);
    } else if (interaction == "use") {
      handler_->OnModuleUsed(kSampleModuleId);
    }

    const int kExpectedTimeoutMs = 0;
    EXPECT_EQ(kExpectedTimeoutMs, timeout_ms);
    EXPECT_EQ(NewTabPageHandlerHaTSTest::kSampleTriggerId,
              supplied_trigger_id.value());
  }

  EXPECT_EQ(
      static_cast<int>(kInteractionNamesCount),
      GetDictPrefKeyCount(profile_.get(), prefs::kNtpModulesInteractedCountDict,
                          kSampleModuleId));
}

TEST_F(NewTabPageHandlerHaTSTest, IgnoredModuleTriggersHaTS) {
  profile_->GetPrefs()->SetDict(
      prefs::kNtpModulesLoadedCountDict,
      base::DictValue().Set(
          NewTabPageHandlerHaTSTest::kSampleModuleId,
          NewTabPageHandlerHaTSTest::kSampleIgnoreCriteriaThreshold));
  profile_->GetPrefs()->SetDict(
      prefs::kNtpModulesInteractedCountDict,
      base::DictValue().Set(NewTabPageHandlerHaTSTest::kSampleModuleId, 0));

  int timeout_ms;
  std::optional<std::string> supplied_trigger_id;
  EXPECT_CALL(*mock_hats_service(),
              LaunchDelayedSurveyForWebContents(kHatsSurveyTriggerNtpModules,
                                                web_contents_.get(), _, _, _, _,
                                                _, _, _, _))
      .Times(1)
      .WillOnce(DoAll(SaveArg<2>(&timeout_ms), SaveArg<8>(&supplied_trigger_id),
                      testing::Return(HatsService::LaunchError::kNone)));
  const std::vector<std::string> module_ids = {
      NewTabPageHandlerHaTSTest::kSampleModuleId};
  handler_->OnModulesLoadedWithData(module_ids);
  EXPECT_EQ(NewTabPageHandlerHaTSTest::kSampleDelayTimeMs, timeout_ms);
  EXPECT_EQ(NewTabPageHandlerHaTSTest::kSampleTriggerId,
            supplied_trigger_id.value());
}

TEST_F(NewTabPageHandlerHaTSTest, InteractedModuleDoesNotTriggerIgnoredHaTS) {
  profile_->GetPrefs()->SetDict(
      prefs::kNtpModulesLoadedCountDict,
      base::DictValue().Set(
          NewTabPageHandlerHaTSTest::kSampleModuleId,
          NewTabPageHandlerHaTSTest::kSampleIgnoreCriteriaThreshold - 1));
  profile_->GetPrefs()->SetDict(
      prefs::kNtpModulesInteractedCountDict,
      base::DictValue().Set(NewTabPageHandlerHaTSTest::kSampleModuleId, 1));

  EXPECT_CALL(*mock_hats_service(),
              LaunchDelayedSurveyForWebContents(kHatsSurveyTriggerNtpModules,
                                                web_contents_.get(), _, _, _, _,
                                                _, _, _, _))
      .Times(0);
  const std::vector<std::string> module_ids = {
      NewTabPageHandlerHaTSTest::kSampleModuleId};
  handler_->OnModulesLoadedWithData(module_ids);
  EXPECT_EQ(
      kSampleIgnoreCriteriaThreshold,
      GetDictPrefKeyCount(profile_.get(), prefs::kNtpModulesLoadedCountDict,
                          NewTabPageHandlerHaTSTest::kSampleModuleId));
}
#endif

TEST_F(NewTabPageHandlerTest, RealboxContextMenuAnimation) {
  PrefService* prefs = profile_->GetPrefs();

  // 1. Initially allowed, counts are 0.
  {
    base::test::TestFuture<bool> future;
    handler_->CanShowRealboxContextMenuAnimation(future.GetCallback());
    EXPECT_TRUE(future.Take());

    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_EQ(std::nullopt, dict.FindInt("realbox_daily_count"));
    EXPECT_EQ(std::nullopt, dict.FindInt("realbox_lifetime_count"));
  }

  // 2. Record 1st impression.
  {
    handler_->RecordRealboxContextMenuAnimationImpression(/*shown=*/true);

    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_THAT(dict.FindInt("realbox_daily_count"), testing::Optional(1));
    EXPECT_THAT(dict.FindInt("realbox_lifetime_count"), testing::Optional(1));
    histogram_tester_.ExpectBucketCount(
        "Omnibox.ContextMenu.AnimationShown.NTP", true, 1);
  }

  // 3. Play 4 more times (total 5 daily impressions recorded).
  for (int i = 0; i < 4; ++i) {
    base::test::TestFuture<bool> future;
    handler_->CanShowRealboxContextMenuAnimation(future.GetCallback());
    EXPECT_TRUE(future.Take());
    handler_->RecordRealboxContextMenuAnimationImpression(/*shown=*/true);
  }

  // Verify counts are now 5 daily and 5 lifetime.
  {
    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_THAT(dict.FindInt("realbox_daily_count"), testing::Optional(5));
    EXPECT_THAT(dict.FindInt("realbox_lifetime_count"), testing::Optional(5));
    histogram_tester_.ExpectBucketCount(
        "Omnibox.ContextMenu.AnimationShown.NTP", true, 5);
  }

  // 4. The 6th time, it should not be allowed and record should do nothing to
  // prefs.
  {
    base::test::TestFuture<bool> future;
    handler_->CanShowRealboxContextMenuAnimation(future.GetCallback());
    EXPECT_FALSE(future.Take());

    handler_->RecordRealboxContextMenuAnimationImpression(/*shown=*/false);

    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_THAT(dict.FindInt("realbox_daily_count"), testing::Optional(5));
    EXPECT_THAT(dict.FindInt("realbox_lifetime_count"), testing::Optional(5));
    histogram_tester_.ExpectBucketCount(
        "Omnibox.ContextMenu.AnimationShown.NTP", false, 1);
  }

  // 5. Simulate a new day (change the date string in prefs).
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kContextMenuAnimationState);
    update->Set("realbox_last_impression_time",
                base::TimeToValue(base::Time::Now() - base::Days(1)));
  }

  // 6. Requesting now should reset daily count and allow more impressions.
  {
    base::test::TestFuture<bool> future;
    handler_->CanShowRealboxContextMenuAnimation(future.GetCallback());
    EXPECT_TRUE(future.Take());

    handler_->RecordRealboxContextMenuAnimationImpression(/*shown=*/true);

    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_THAT(dict.FindInt("realbox_daily_count"), testing::Optional(1));
    EXPECT_THAT(dict.FindInt("realbox_lifetime_count"), testing::Optional(6));
    histogram_tester_.ExpectBucketCount(
        "Omnibox.ContextMenu.AnimationShown.NTP", true, 6);
  }

  // 7. Bring lifetime count to 19 and verify it caps after 20.
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kContextMenuAnimationState);
    update->Set("realbox_lifetime_count", 19);
    update->Set("realbox_daily_count",
                0);  // Reset daily for today so we don't hit daily cap.
  }

  // 20th lifetime impression should still play.
  {
    base::test::TestFuture<bool> future;
    handler_->CanShowRealboxContextMenuAnimation(future.GetCallback());
    EXPECT_TRUE(future.Take());

    handler_->RecordRealboxContextMenuAnimationImpression(/*shown=*/true);

    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_THAT(dict.FindInt("realbox_daily_count"), testing::Optional(1));
    EXPECT_THAT(dict.FindInt("realbox_lifetime_count"), testing::Optional(20));
    histogram_tester_.ExpectBucketCount(
        "Omnibox.ContextMenu.AnimationShown.NTP", true, 7);
  }

  // 21st lifetime impression should be blocked.
  {
    base::test::TestFuture<bool> future;
    handler_->CanShowRealboxContextMenuAnimation(future.GetCallback());
    EXPECT_FALSE(future.Take());

    handler_->RecordRealboxContextMenuAnimationImpression(/*shown=*/false);

    const base::DictValue& dict =
        prefs->GetDict(prefs::kContextMenuAnimationState);
    EXPECT_THAT(dict.FindInt("realbox_daily_count"), testing::Optional(1));
    EXPECT_THAT(dict.FindInt("realbox_lifetime_count"), testing::Optional(20));
    histogram_tester_.ExpectBucketCount(
        "Omnibox.ContextMenu.AnimationShown.NTP", false, 2);
  }
}
#if BUILDFLAG(IS_ANDROID)
TEST_F(NewTabPageHandlerTest, OnColorProviderChangedUpdatesAndDeduplicates) {
  new_tab_page::mojom::ThemePtr theme;
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  ON_CALL(mock_theme_service_, GetUserColor())
      .WillByDefault(testing::Return(SkColorSetRGB(0xFF, 0x80, 0x00)));
  mock_color_provider_source_.SetColor(kColorNewTabPageBackground,
                                       SkColorSetRGB(0x4F, 0x36, 0x25));
  mock_color_provider_source_.SetColor(kColorNewTabPageLogo,
                                       SkColorSetRGB(0xFF, 0xB7, 0x87));
  mock_color_provider_source_.SetColor(
      kColorNewTabPageMostVisitedTileBackground,
      SkColorSetRGB(0x36, 0x21, 0x12));

  // ColorProvider change triggers a SetTheme() IPC with the updated colors.
  mock_color_provider_source_.NotifyColorProviderChanged();
  mock_page_.FlushForTesting();
  ASSERT_TRUE(theme);
  EXPECT_EQ(SkColorSetRGB(0x4F, 0x36, 0x25), theme->background_color);
  EXPECT_EQ(SkColorSetRGB(0xFF, 0xB7, 0x87), theme->logo_color);
  ASSERT_TRUE(theme->most_visited);
  EXPECT_EQ(SkColorSetRGB(0x36, 0x21, 0x12),
            theme->most_visited->background_color);
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // A subsequent ThemeService notification with identical colors is suppressed.
  EXPECT_CALL(mock_page_, SetTheme).Times(0);
  theme_service_observer_->OnThemeChanged();
  mock_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // A further ColorProvider change with different colors sends a new IPC.
  theme.reset();
  EXPECT_CALL(mock_page_, SetTheme)
      .Times(1)
      .WillOnce([&theme](new_tab_page::mojom::ThemePtr arg) {
        theme = std::move(arg);
      });
  mock_color_provider_source_.SetColor(kColorNewTabPageBackground,
                                       SkColorSetRGB(0x11, 0x22, 0x33));
  mock_color_provider_source_.NotifyColorProviderChanged();
  mock_page_.FlushForTesting();
  ASSERT_TRUE(theme);
  EXPECT_EQ(SkColorSetRGB(0x11, 0x22, 0x33), theme->background_color);
}
#endif  // BUILDFLAG(IS_ANDROID)

class NewTabPageHandlerWidgetPlatformTest : public NewTabPageHandlerTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);
    NewTabPageHandlerTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(NewTabPageHandlerWidgetPlatformTest,
       SetModulesDisabledUpdatesWidgetPlatformPresets) {
  // Legacy module visibility/disabled/hidden prefs are not observed when
  // `kNtpWidgetPlatform` is enabled.
  EXPECT_CALL(mock_page_, SetDisabledModules).Times(0);
  profile_->GetPrefs()->SetBoolean(prefs::kNtpModulesVisible, false);
  profile_->GetPrefs()->SetList(
      prefs::kNtpDisabledModules,
      base::ListValue().Append(ntp_modules::kDriveModuleId));
  profile_->GetPrefs()->SetList(
      prefs::kNtpHiddenModules,
      base::ListValue().Append(ntp_modules::kGoogleCalendarModuleId));
  mock_page_.FlushForTesting();

  // Toggling modules while `active_preset_id` is unset does not persist
  // changes to `kNtpWidgetPlatformPresets`, `kNtpDisabledModules`, or
  // auto-removal prefs.
  handler_->SetModulesDisabled({ntp_modules::kDriveModuleId},
                               /*disabled=*/false, /*is_user_action=*/false);
  mock_page_.FlushForTesting();
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpWidgetPlatformPresets)
                  .empty());
  EXPECT_EQ(profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules),
            base::ListValue().Append(ntp_modules::kDriveModuleId));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .empty());

  // With an active preset set, enabling a module updates
  // `kNtpWidgetPlatformPresets` without modifying `kNtpDisabledModules` or
  // auto-removal prefs.
  profile_->GetPrefs()->SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      base::DictValue()
          .Set(ntp::kWidgetPlatformActivePresetIdKey,
               ntp::kClassicWidgetPresetId)
          .Set(ntp::kWidgetPlatformPresetsKey,
               base::DictValue().Set(
                   ntp::kClassicWidgetPresetId,
                   base::DictValue().Set(ntp::kWidgetPresetLayoutKey,
                                         base::ListValue()))));

  handler_->SetModulesDisabled({ntp_modules::kDriveModuleId},
                               /*disabled=*/false, /*is_user_action=*/true);
  mock_page_.FlushForTesting();

  EXPECT_EQ(profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules),
            base::ListValue().Append(ntp_modules::kDriveModuleId));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .empty());
  const base::DictValue& presets_dict =
      profile_->GetPrefs()->GetDict(ntp_prefs::kNtpWidgetPlatformPresets);
  EXPECT_THAT(presets_dict.FindString(ntp::kWidgetPlatformActivePresetIdKey),
              testing::Pointee(testing::Eq(ntp::kClassicWidgetPresetId)));
  const base::ListValue* layout =
      presets_dict.FindDict(ntp::kWidgetPlatformPresetsKey)
          ->FindDict(ntp::kClassicWidgetPresetId)
          ->FindList(ntp::kWidgetPresetLayoutKey);
  ASSERT_TRUE(layout);
  ASSERT_EQ(layout->size(), 1u);
  EXPECT_THAT((*layout)[0].GetDict().FindString(ntp::kWidgetIdKey),
              testing::Pointee(testing::Eq(ntp_modules::kDriveModuleId)));
  EXPECT_EQ((*layout)[0].GetDict().FindBool(ntp::kWidgetEnabledKey), true);
  EXPECT_EQ(1, profile_->GetPrefs()
                   ->GetDict(prefs::kNtpModulesInteractedCountDict)
                   .FindInt(ntp_modules::kDriveModuleId)
                   .value_or(0));

  // Disabling flips `enabled` back to false in `kNtpWidgetPlatformPresets`.
  handler_->SetModulesDisabled({ntp_modules::kDriveModuleId},
                               /*disabled=*/true, /*is_user_action=*/false);
  mock_page_.FlushForTesting();

  const base::ListValue* updated_layout =
      profile_->GetPrefs()
          ->GetDict(ntp_prefs::kNtpWidgetPlatformPresets)
          .FindDict(ntp::kWidgetPlatformPresetsKey)
          ->FindDict(ntp::kClassicWidgetPresetId)
          ->FindList(ntp::kWidgetPresetLayoutKey);
  ASSERT_TRUE(updated_layout);
  ASSERT_EQ(updated_layout->size(), 1u);
  EXPECT_EQ((*updated_layout)[0].GetDict().FindBool(ntp::kWidgetEnabledKey),
            false);
}

TEST_F(NewTabPageHandlerWidgetPlatformTest, ModulesOutOfScopeForAutoRemoval) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpFeatureOptimizationModuleRemoval,
        {{"StaleModulesCountThreshold", "14"}}}},
      {});

  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                ntp_prefs::kNtpModuleStalenessCountDict);
    update->Set(ntp_modules::kDriveModuleId, 100);
  }

  // Widgets are never eligible for auto-removal even above the threshold.
  base::test::TestFuture<const std::vector<std::string>&> future;
  handler_->GetModulesEligibleForRemoval(future.GetCallback());
  EXPECT_THAT(future.Get(), testing::IsEmpty());

  // Loading widgets does not update staleness tracking, while still recording
  // loaded counts.
  handler_->OnModulesLoadedWithData({ntp_modules::kDriveModuleId});
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetTime(ntp_prefs::kNtpLastModuleStalenessUpdate)
                  .is_null());
  EXPECT_EQ(100, profile_->GetPrefs()
                     ->GetDict(ntp_prefs::kNtpModuleStalenessCountDict)
                     .FindInt(ntp_modules::kDriveModuleId)
                     .value_or(0));
  EXPECT_EQ(1, profile_->GetPrefs()
                   ->GetDict(prefs::kNtpModulesLoadedCountDict)
                   .FindInt(ntp_modules::kDriveModuleId)
                   .value_or(0));
}

class NewTabPageHandlerWidgetPlatformManagedPolicyTest
    : public NewTabPageHandlerWidgetPlatformTest {
 public:
  void SetUp() override {
    profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                      base::Value(false));
    NewTabPageHandlerWidgetPlatformTest::SetUp();
  }
};

TEST_F(NewTabPageHandlerWidgetPlatformManagedPolicyTest,
       ManagedModulesVisiblePolicyDisablesWidgetPlatform) {
  // With `prefs::kNtpModulesVisible` managed by policy, widget platform is
  // disabled and `kNtpModulesVisible` updates are still observed.
  EXPECT_CALL(mock_page_, SetDisabledModules(/*all=*/false, _)).Times(1);
  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(true));
  mock_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  EXPECT_CALL(mock_page_, SetDisabledModules(/*all=*/true, _)).Times(1);
  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(false));
  mock_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  // Module disabling falls back to `prefs::kNtpDisabledModules` instead of
  // updating widget presets.
  profile_->GetPrefs()->SetDict(
      ntp_prefs::kNtpWidgetPlatformPresets,
      base::DictValue()
          .Set(ntp::kWidgetPlatformActivePresetIdKey,
               ntp::kClassicWidgetPresetId)
          .Set(ntp::kWidgetPlatformPresetsKey,
               base::DictValue().Set(
                   ntp::kClassicWidgetPresetId,
                   base::DictValue().Set(ntp::kWidgetPresetLayoutKey,
                                         base::ListValue()))));

  EXPECT_CALL(mock_page_, SetDisabledModules(/*all=*/true, _)).Times(1);
  handler_->SetModulesDisabled({ntp_modules::kDriveModuleId},
                               /*disabled=*/true, /*is_user_action=*/false);
  mock_page_.FlushForTesting();

  EXPECT_EQ(profile_->GetPrefs()->GetList(prefs::kNtpDisabledModules),
            base::ListValue().Append(ntp_modules::kDriveModuleId));
  const base::ListValue* layout =
      profile_->GetPrefs()
          ->GetDict(ntp_prefs::kNtpWidgetPlatformPresets)
          .FindDict(ntp::kWidgetPlatformPresetsKey)
          ->FindDict(ntp::kClassicWidgetPresetId)
          ->FindList(ntp::kWidgetPresetLayoutKey);
  ASSERT_TRUE(layout);
  EXPECT_TRUE(layout->empty());
}

TEST_F(NewTabPageHandlerWidgetPlatformManagedPolicyTest,
       SetModulesVisibleFallsBackWhenModulesVisibleManaged) {
  handler_->SetModulesVisible(false);
  mock_page_.FlushForTesting();

  EXPECT_FALSE(
      profile_->GetPrefs()->GetBoolean(ntp_prefs::kNtpFocusModeEnabled));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .FindBool(ntp_modules::kAllModulesId)
                  .value_or(false));
}

TEST_F(NewTabPageHandlerWidgetPlatformTest,
       SetModulesVisibleUpdatesFocusModeEnabled) {
  EXPECT_CALL(mock_page_, SetDisabledModules).Times(0);

  handler_->SetModulesVisible(false);
  mock_page_.FlushForTesting();
  EXPECT_TRUE(
      profile_->GetPrefs()->GetBoolean(ntp_prefs::kNtpFocusModeEnabled));
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kNtpModulesVisible));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .empty());

  handler_->SetModulesVisible(true);
  mock_page_.FlushForTesting();
  EXPECT_FALSE(
      profile_->GetPrefs()->GetBoolean(ntp_prefs::kNtpFocusModeEnabled));
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kNtpModulesVisible));
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
                  .empty());
}

TEST_F(NewTabPageHandlerWidgetPlatformTest,
       UpdateDisabledModulesIgnoresUnmanagedModulesVisible) {
  profile_->GetPrefs()->SetBoolean(prefs::kNtpModulesVisible, false);
  EXPECT_CALL(mock_page_, SetDisabledModules(/*all=*/false, _)).Times(1);
  handler_->UpdateDisabledModules();
  mock_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(false));
  EXPECT_CALL(mock_page_, SetDisabledModules(/*all=*/true, testing::IsEmpty()))
      .Times(1);
  handler_->UpdateDisabledModules();
  mock_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_page_);

  profile_->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(true));
  EXPECT_CALL(mock_page_, SetDisabledModules(/*all=*/false, testing::IsEmpty()))
      .Times(1);
  handler_->UpdateDisabledModules();
  mock_page_.FlushForTesting();
}
