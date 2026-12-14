// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/voice_search_table_view_controller.h"

#import <memory>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/prefs/pref_member.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/browser/voice/model/speech_input_locale_config_impl.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/browser/voice/model/voice_search_prefs.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

class VoiceSearchTableViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  VoiceSearchTableViewControllerTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::UI) {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{kVoiceSearchEvolutionPhase1,
                               kVoiceSearchRemoveTextToSpeech});
  }

  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();
    pref_service_ = CreateLocalState();
  }

  LegacyChromeTableViewController* InstantiateController() override {
    if (source_) {
      return [[VoiceSearchTableViewController alloc]
          initWithPrefs:pref_service_.get()
                 source:*source_];
    }
    return [[VoiceSearchTableViewController alloc]
        initWithPrefs:pref_service_.get()];
  }

  // Simulates the user flipping the Auto-Search switch to `on`, the same way
  // the switch cell forwards its value-changed action to the controller.
  void ToggleAutoSearchSwitch(bool on) {
    TableViewSwitchItem* switch_item = GetTableViewItem(0, 0);
    UISwitch* switch_view = [[UISwitch alloc] init];
    [switch_view addTarget:switch_item.target
                    action:switch_item.selector
          forControlEvents:UIControlEventValueChanged];
    switch_view.on = on;
    [switch_view sendActionsForControlEvents:UIControlEventValueChanged];
  }

  std::unique_ptr<PrefService> CreateLocalState() {
    TestingPrefServiceSimple* prefs = new TestingPrefServiceSimple();
    PrefRegistrySimple* registry = prefs->registry();
    registry->RegisterBooleanPref(prefs::kVoiceSearchTTS, false);
    registry->RegisterBooleanPref(prefs::kVoiceSearchAutoSubmit, true);
    registry->RegisterStringPref(prefs::kVoiceSearchLocale, "en-US");
    return std::unique_ptr<PrefService>(prefs);
  }

  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<PrefService> pref_service_;
  // Source passed to `-initWithPrefs:source:`. When unset, the legacy
  // `-initWithPrefs:` initializer is used.
  std::optional<VoiceSearchSettingsSource> source_;
};

TEST_F(VoiceSearchTableViewControllerTest, NumberOfSectionsAndItems) {
  CreateController();
  CheckController();

  EXPECT_EQ(2, NumberOfSections());
  EXPECT_EQ(1, NumberOfItemsInSection(0));
  const std::vector<voice::SpeechInputLocale>& locales =
      voice::SpeechInputLocaleConfig::GetInstance()->GetAvailableLocales();
  // Add one to the available locale list size to account for the default locale
  // preference.
  EXPECT_EQ(locales.size() + 1,
            static_cast<unsigned int>(NumberOfItemsInSection(1)));
}

// Taps the last item in the languages list to ensure that the app does not
// crash.  This tests for a regression in crbug.com/661358.
TEST_F(VoiceSearchTableViewControllerTest, TapTheLastItemInTheList) {
  CreateController();

  const std::vector<voice::SpeechInputLocale>& locales =
      voice::SpeechInputLocaleConfig::GetInstance()->GetAvailableLocales();
  // Add one to the available locale list size to account for the default locale
  // preference.
  ASSERT_EQ(locales.size() + 1,
            static_cast<unsigned int>(NumberOfItemsInSection(1)));

  // Simulate a tap on the last item in the list.
  [controller() tableView:[controller() tableView]
      didSelectRowAtIndexPath:[NSIndexPath indexPathForItem:locales.size()
                                                  inSection:1]];
}

TEST_F(VoiceSearchTableViewControllerTest,
       TestModel_TextToSpeechOff_TTSSupported) {
  CreateController();
  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_FALSE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);
}

TEST_F(VoiceSearchTableViewControllerTest,
       TestModel_TextToSpeechOn_TTSSupported) {
  // Enable the global TTS setting.
  BooleanPrefMember textToSpeechEnabled;
  textToSpeechEnabled.Init(prefs::kVoiceSearchTTS, pref_service_.get());
  textToSpeechEnabled.SetValue(true);

  CreateController();
  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_TRUE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);
}

TEST_F(VoiceSearchTableViewControllerTest,
       TestModel_TextToSpeechOff_TTSNotSupported) {
  // Set current language to a language that doesn't support TTS.
  StringPrefMember selectedLanguage;
  selectedLanguage.Init(prefs::kVoiceSearchLocale, pref_service_.get());
  selectedLanguage.SetValue("af-ZA");

  CreateController();
  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_FALSE(switchItem.isOn);
  EXPECT_FALSE(switchItem.isEnabled);
}

TEST_F(VoiceSearchTableViewControllerTest,
       TestModel_TextToSpeechOn_TTSNotSupported) {
  // Set current language to a language that doesn't support TTS.
  StringPrefMember selectedLanguage;
  selectedLanguage.Init(prefs::kVoiceSearchLocale, pref_service_.get());
  selectedLanguage.SetValue("af-ZA");

  // Enable the global TTS setting.
  BooleanPrefMember textToSpeechEnabled;
  textToSpeechEnabled.Init(prefs::kVoiceSearchTTS, pref_service_.get());
  textToSpeechEnabled.SetValue(true);

  CreateController();
  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_FALSE(switchItem.isOn);
  EXPECT_FALSE(switchItem.isEnabled);
}

// Verifies that the TTS switch item is updated when the underlying preference
// value changes.
TEST_F(VoiceSearchTableViewControllerTest, TTSPrefToggled) {
  // Enable the global TTS setting.
  BooleanPrefMember textToSpeechEnabled;
  textToSpeechEnabled.Init(prefs::kVoiceSearchTTS, pref_service_.get());
  textToSpeechEnabled.SetValue(true);

  CreateController();
  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_TRUE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);

  // Disable the global TTS setting.
  textToSpeechEnabled.SetValue(false);
  EXPECT_FALSE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);

  // Re-enable the global TTS setting.
  textToSpeechEnabled.SetValue(true);
  EXPECT_TRUE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);
}

// Verifies that language items are updated when the underlying preference value
// changes.
TEST_F(VoiceSearchTableViewControllerTest, LanguagePrefChanged) {
  // Enable the global TTS setting and set the selected language as the
  // default language.
  BooleanPrefMember textToSpeechEnabled;
  textToSpeechEnabled.Init(prefs::kVoiceSearchTTS, pref_service_.get());
  textToSpeechEnabled.SetValue(true);
  StringPrefMember selectedLanguage;
  selectedLanguage.Init(prefs::kVoiceSearchLocale, pref_service_.get());
  selectedLanguage.SetValue("");

  CreateController();
  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_TRUE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);

  TableViewDetailTextItem* defaultLanguageItem = GetTableViewItem(1, 0);
  EXPECT_EQ(defaultLanguageItem.accessoryType,
            UITableViewCellAccessoryCheckmark);

  const std::vector<voice::SpeechInputLocale>& locales =
      voice::SpeechInputLocaleConfig::GetInstance()->GetAvailableLocales();

  // Add one to the available locale list size to account for the default locale
  // preference.
  ASSERT_EQ(locales.size() + 1,
            static_cast<unsigned int>(NumberOfItemsInSection(1)));

  TableViewDetailTextItem* lastLanguageItem =
      GetTableViewItem(1, locales.size());
  EXPECT_EQ(lastLanguageItem.accessoryType, UITableViewCellAccessoryNone);

  // Update the language preference to the last language.
  selectedLanguage.SetValue(locales[locales.size() - 1].code);
  EXPECT_EQ(defaultLanguageItem.accessoryType, UITableViewCellAccessoryNone);
  EXPECT_EQ(lastLanguageItem.accessoryType, UITableViewCellAccessoryCheckmark);

  // Update the language preference to a language that doesn't support TTS.
  selectedLanguage.SetValue("af-ZA");
  EXPECT_FALSE(switchItem.isOn);
  EXPECT_FALSE(switchItem.isEnabled);
}

// Tests that the auto-submit section is shown at the top and reflects the
// preference state when `kVoiceSearchEvolutionPhase1` is enabled.
TEST_F(VoiceSearchTableViewControllerTest, AutoSubmitPrefToggled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kVoiceSearchEvolutionPhase1);

  BooleanPrefMember autoSubmitEnabled;
  autoSubmitEnabled.Init(prefs::kVoiceSearchAutoSubmit, pref_service_.get());
  autoSubmitEnabled.SetValue(true);

  CreateController();
  EXPECT_EQ(3, NumberOfSections());
  EXPECT_EQ(1, NumberOfItemsInSection(0));
  EXPECT_EQ(1, NumberOfItemsInSection(1));

  TableViewSwitchItem* switchItem = GetTableViewItem(0, 0);
  EXPECT_TRUE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);
  CheckSwitchCellStateAndTextWithId(
      YES, IDS_IOS_VOICE_SEARCH_SETTING_AUTO_SUBMIT, 0, 0);
  CheckSectionFooterWithId(IDS_IOS_VOICE_SEARCH_SETTING_AUTO_SUBMIT_SUBTITLE,
                           0);

  // Disable the auto-submit setting.
  autoSubmitEnabled.SetValue(false);
  EXPECT_FALSE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);

  // Re-enable the auto-submit setting.
  autoSubmitEnabled.SetValue(true);
  EXPECT_TRUE(switchItem.isOn);
  EXPECT_TRUE(switchItem.isEnabled);
}

// Tests that the TTS section is hidden when `kVoiceSearchRemoveTextToSpeech` is
// enabled, leaving only the languages section.
TEST_F(VoiceSearchTableViewControllerTest, TTSRemoved) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kVoiceSearchRemoveTextToSpeech);

  CreateController();
  CheckController();

  EXPECT_EQ(1, NumberOfSections());
  const std::vector<voice::SpeechInputLocale>& locales =
      voice::SpeechInputLocaleConfig::GetInstance()->GetAvailableLocales();
  // Add one to the available locale list size to account for the default locale
  // preference.
  EXPECT_EQ(locales.size() + 1,
            static_cast<unsigned int>(NumberOfItemsInSection(0)));
}

// Tests that changing the language does not crash when the TTS section is
// removed, since language changes used to refresh the TTS switch.
TEST_F(VoiceSearchTableViewControllerTest, TTSRemovedLanguageChanged) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kVoiceSearchRemoveTextToSpeech);
  StringPrefMember selectedLanguage;
  selectedLanguage.Init(prefs::kVoiceSearchLocale, pref_service_.get());
  selectedLanguage.SetValue("");

  CreateController();
  TableViewDetailTextItem* defaultLanguageItem = GetTableViewItem(0, 0);
  EXPECT_EQ(defaultLanguageItem.accessoryType,
            UITableViewCellAccessoryCheckmark);

  // Selects the last language via the pref, then the default via a tap.
  const std::vector<voice::SpeechInputLocale>& locales =
      voice::SpeechInputLocaleConfig::GetInstance()->GetAvailableLocales();
  TableViewDetailTextItem* lastLanguageItem =
      GetTableViewItem(0, locales.size());
  selectedLanguage.SetValue(locales.back().code);
  EXPECT_EQ(defaultLanguageItem.accessoryType, UITableViewCellAccessoryNone);
  EXPECT_EQ(lastLanguageItem.accessoryType, UITableViewCellAccessoryCheckmark);

  [controller() tableView:[controller() tableView]
      didSelectRowAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]];
  EXPECT_EQ(defaultLanguageItem.accessoryType,
            UITableViewCellAccessoryCheckmark);
  EXPECT_EQ(lastLanguageItem.accessoryType, UITableViewCellAccessoryNone);
}

// Tests that with `kVoiceSearchEvolutionPhase1` enabled and TTS removed, only
// the auto-submit and languages sections are shown.
TEST_F(VoiceSearchTableViewControllerTest, TTSRemovedWithPhase1) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kVoiceSearchEvolutionPhase1,
                            kVoiceSearchRemoveTextToSpeech},
      /*disabled_features=*/{});

  CreateController();
  EXPECT_EQ(2, NumberOfSections());
  CheckSwitchCellStateAndTextWithId(
      YES, IDS_IOS_VOICE_SEARCH_SETTING_AUTO_SUBMIT, 0, 0);

  const std::vector<voice::SpeechInputLocale>& locales =
      voice::SpeechInputLocaleConfig::GetInstance()->GetAvailableLocales();
  EXPECT_EQ(locales.size() + 1,
            static_cast<unsigned int>(NumberOfItemsInSection(1)));

  // Selecting a language must not touch the removed TTS switch.
  [controller() tableView:[controller() tableView]
      didSelectRowAtIndexPath:[NSIndexPath indexPathForItem:locales.size()
                                                  inSection:1]];
  TableViewDetailTextItem* lastLanguageItem =
      GetTableViewItem(1, locales.size());
  EXPECT_EQ(lastLanguageItem.accessoryType, UITableViewCellAccessoryCheckmark);
}

// Tests that Auto-Search toggles in a screen presented from Chrome Settings are
// recorded with the Chrome Settings buckets.
TEST_F(VoiceSearchTableViewControllerTest,
       AutoSearchToggleRecordedFromChromeSettings) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kVoiceSearchEvolutionPhase1);
  source_ = VoiceSearchSettingsSource::kChromeSettings;
  base::HistogramTester histogram_tester;

  CreateController();
  ToggleAutoSearchSwitch(false);
  EXPECT_FALSE(pref_service_->GetBoolean(prefs::kVoiceSearchAutoSubmit));
  histogram_tester.ExpectUniqueSample(
      kVoiceSearchAutoSearchToggleActionHistogram,
      VoiceSearchAutoSearchToggleAction::kChromeSettingsTurnedOff, 1);

  ToggleAutoSearchSwitch(true);
  EXPECT_TRUE(pref_service_->GetBoolean(prefs::kVoiceSearchAutoSubmit));
  histogram_tester.ExpectBucketCount(
      kVoiceSearchAutoSearchToggleActionHistogram,
      VoiceSearchAutoSearchToggleAction::kChromeSettingsTurnedOn, 1);
  histogram_tester.ExpectTotalCount(kVoiceSearchAutoSearchToggleActionHistogram,
                                    2);
}

// Tests that Auto-Search toggles in a screen presented from the Voice Plate are
// recorded with the Voice Plate Settings buckets.
TEST_F(VoiceSearchTableViewControllerTest,
       AutoSearchToggleRecordedFromVoicePlate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kVoiceSearchEvolutionPhase1);
  source_ = VoiceSearchSettingsSource::kVoicePlate;
  base::HistogramTester histogram_tester;

  CreateController();
  ToggleAutoSearchSwitch(false);
  histogram_tester.ExpectUniqueSample(
      kVoiceSearchAutoSearchToggleActionHistogram,
      VoiceSearchAutoSearchToggleAction::kVoicePlateSettingsTurnedOff, 1);

  ToggleAutoSearchSwitch(true);
  histogram_tester.ExpectBucketCount(
      kVoiceSearchAutoSearchToggleActionHistogram,
      VoiceSearchAutoSearchToggleAction::kVoicePlateSettingsTurnedOn, 1);
  histogram_tester.ExpectTotalCount(kVoiceSearchAutoSearchToggleActionHistogram,
                                    2);
}

// Tests that Auto-Search pref changes made outside this screen are not
// recorded.
TEST_F(VoiceSearchTableViewControllerTest, AutoSearchPrefChangeNotRecorded) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kVoiceSearchEvolutionPhase1);
  source_ = VoiceSearchSettingsSource::kChromeSettings;
  base::HistogramTester histogram_tester;

  CreateController();
  pref_service_->SetBoolean(prefs::kVoiceSearchAutoSubmit, false);
  pref_service_->SetBoolean(prefs::kVoiceSearchAutoSubmit, true);
  histogram_tester.ExpectTotalCount(kVoiceSearchAutoSearchToggleActionHistogram,
                                    0);
}

}  // namespace
