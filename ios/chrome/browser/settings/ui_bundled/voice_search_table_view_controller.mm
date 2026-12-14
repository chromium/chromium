// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/voice_search_table_view_controller.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/check_op.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_member.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/browser/voice/model/speech_input_locale_config.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/browser/voice/model/voice_search_prefs.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

typedef NS_ENUM(NSInteger, SectionIdentifier) {
  SectionIdentifierAutoSubmit = kSectionIdentifierEnumZero,
  SectionIdentifierTTS,
  SectionIdentifierLanguages,
};

typedef NS_ENUM(NSInteger, ItemType) {
  ItemTypeAutoSubmitEnabled = kItemTypeEnumZero,
  ItemTypeAutoSubmitFooter,
  ItemTypeTTSEnabled,
  ItemTypeLanguagesLanguageOption,
};

// Returns the Auto-Search toggle bucket for a toggle to `is_on` in a screen
// presented from `source`.
VoiceSearchAutoSearchToggleAction AutoSearchToggleAction(
    VoiceSearchSettingsSource source,
    bool is_on) {
  switch (source) {
    case VoiceSearchSettingsSource::kChromeSettings:
      return is_on
                 ? VoiceSearchAutoSearchToggleAction::kChromeSettingsTurnedOn
                 : VoiceSearchAutoSearchToggleAction::kChromeSettingsTurnedOff;
    case VoiceSearchSettingsSource::kVoicePlate:
      return is_on ? VoiceSearchAutoSearchToggleAction::
                         kVoicePlateSettingsTurnedOn
                   : VoiceSearchAutoSearchToggleAction::
                         kVoicePlateSettingsTurnedOff;
  }
  NOTREACHED();
}

}  // namespace

@interface VoiceSearchTableViewController () <PrefObserverDelegate> {
  raw_ptr<PrefService> _prefs;  // weak
  // The surface that presented this screen, or `std::nullopt` if unknown, in
  // which case Auto-Search toggles are not recorded.
  std::optional<VoiceSearchSettingsSource> _source;
  StringPrefMember _selectedLanguage;
  BooleanPrefMember _ttsEnabled;
  BooleanPrefMember _autoSubmitEnabled;

  // Pref observer to track changes to the voice search locale pref.
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
  // Registrar for pref changes notifications.
  PrefChangeRegistrar _prefChangeRegistrar;

  // Whether Settings have been dismissed and the relevant C++ objects have been
  // cleaned up. See crbug.com/40838020
  BOOL _settingsAreDismissed;
}
// Updates all cells to check the selected language and uncheck all the other.
- (void)markAsCheckedLanguageAtIndex:(NSUInteger)index;

// Returns YES if the current language supports TTS.
- (BOOL)currentLanguageSupportsTTS;
@end

@implementation VoiceSearchTableViewController

- (instancetype)initWithPrefs:(PrefService*)prefs
                       source:(VoiceSearchSettingsSource)source {
  self = [self initWithPrefs:prefs];
  if (self) {
    _source = source;
  }
  return self;
}

- (instancetype)initWithPrefs:(PrefService*)prefs {
  self = [super initWithStyle:ChromeTableViewStyle()];
  if (self) {
    self.title = l10n_util::GetNSString(IDS_IOS_VOICE_SEARCH_SETTING_TITLE);
    _prefs = prefs;
    _prefObserverBridge = std::make_unique<PrefObserverBridge>(self);
    _prefChangeRegistrar.Init(prefs);

    _selectedLanguage.Init(prefs::kVoiceSearchLocale, _prefs);
    _prefObserverBridge->ObserveChangesForPreference(prefs::kVoiceSearchLocale,
                                                     &_prefChangeRegistrar);
    if (!IsVoiceSearchTextToSpeechRemoved()) {
      _ttsEnabled.Init(prefs::kVoiceSearchTTS, _prefs);
      _prefObserverBridge->ObserveChangesForPreference(prefs::kVoiceSearchTTS,
                                                       &_prefChangeRegistrar);
    }
    if (IsVoiceSearchEvolutionPhase1Enabled()) {
      _autoSubmitEnabled.Init(prefs::kVoiceSearchAutoSubmit, _prefs);
      _prefObserverBridge->ObserveChangesForPreference(
          prefs::kVoiceSearchAutoSubmit, &_prefChangeRegistrar);
    }
  }
  return self;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.tableView.rowHeight = UITableViewAutomaticDimension;

  [self loadModel];
}

#pragma mark - LegacyChromeTableViewController

- (void)loadModel {
  [super loadModel];
  TableViewModel* model = self.tableViewModel;

  // Auto-submit section.
  if (IsVoiceSearchEvolutionPhase1Enabled()) {
    [model addSectionWithIdentifier:SectionIdentifierAutoSubmit];
    TableViewSwitchItem* autoSubmit =
        [[TableViewSwitchItem alloc] initWithType:ItemTypeAutoSubmitEnabled];
    autoSubmit.text =
        l10n_util::GetNSString(IDS_IOS_VOICE_SEARCH_SETTING_AUTO_SUBMIT);
    autoSubmit.on = _autoSubmitEnabled.GetValue();
    autoSubmit.target = self;
    autoSubmit.selector = @selector(autoSubmitSwitchToggled:);
    [model addItem:autoSubmit
        toSectionWithIdentifier:SectionIdentifierAutoSubmit];

    TableViewLinkHeaderFooterItem* autoSubmitFooter =
        [[TableViewLinkHeaderFooterItem alloc]
            initWithType:ItemTypeAutoSubmitFooter];
    autoSubmitFooter.text = l10n_util::GetNSString(
        IDS_IOS_VOICE_SEARCH_SETTING_AUTO_SUBMIT_SUBTITLE);
    [model setFooter:autoSubmitFooter
        forSectionWithIdentifier:SectionIdentifierAutoSubmit];
  }

  // TTS section. Hidden when TTS is removed because the server no longer
  // returns spoken answers, so the toggle would have no effect.
  if (!IsVoiceSearchTextToSpeechRemoved()) {
    [model addSectionWithIdentifier:SectionIdentifierTTS];
    TableViewSwitchItem* tts =
        [[TableViewSwitchItem alloc] initWithType:ItemTypeTTSEnabled];
    tts.text = l10n_util::GetNSString(IDS_IOS_VOICE_SEARCH_SETTING_TTS);
    BOOL enabled = [self currentLanguageSupportsTTS];
    tts.on = enabled && _ttsEnabled.GetValue();
    tts.target = self;
    tts.selector = @selector(TTSSwitchToggled:);
    tts.enabled = enabled;
    [model addItem:tts toSectionWithIdentifier:SectionIdentifierTTS];
  }

  // Variables used to populate the languages section.
  voice::SpeechInputLocaleConfig* localeConfig =
      voice::SpeechInputLocaleConfig::GetInstance();
  const std::vector<voice::SpeechInputLocale>& locales =
      localeConfig->GetAvailableLocales();
  std::string selectedLocaleCode = _selectedLanguage.GetValue();

  // Section with the list of voice search languages.
  [model addSectionWithIdentifier:SectionIdentifierLanguages];
  // Add default locale option.  Using an empty string for the voice search
  // locale pref indicates using the default locale.
  TableViewDetailTextItem* defaultItem = [[TableViewDetailTextItem alloc]
      initWithType:ItemTypeLanguagesLanguageOption];
  defaultItem.text =
      l10n_util::GetNSStringF(IDS_IOS_VOICE_SEARCH_SETTINGS_DEFAULT_LOCALE,
                              localeConfig->GetDefaultLocale().display_name);
  defaultItem.accessoryType = selectedLocaleCode.empty()
                                  ? UITableViewCellAccessoryCheckmark
                                  : UITableViewCellAccessoryNone;
  [model addItem:defaultItem
      toSectionWithIdentifier:SectionIdentifierLanguages];
  // Add locale list.
  for (NSUInteger ii = 0; ii < locales.size(); ii++) {
    voice::SpeechInputLocale locale = locales[ii];
    NSString* languageName = base::SysUTF16ToNSString(locale.display_name);
    BOOL checked = (locale.code == selectedLocaleCode);

    TableViewDetailTextItem* languageItem = [[TableViewDetailTextItem alloc]
        initWithType:ItemTypeLanguagesLanguageOption];
    languageItem.text = languageName;
    languageItem.accessoryType = checked ? UITableViewCellAccessoryCheckmark
                                         : UITableViewCellAccessoryNone;
    [model addItem:languageItem
        toSectionWithIdentifier:SectionIdentifierLanguages];
  }
}

#pragma mark - SettingsControllerProtocol

- (void)reportDismissalUserAction {
  base::RecordAction(base::UserMetricsAction("MobileVoiceSearchSettingsClose"));
}

- (void)reportBackUserAction {
  base::RecordAction(base::UserMetricsAction("MobileVoiceSearchSettingsBack"));
}

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  [super tableView:tableView didSelectRowAtIndexPath:indexPath];

  TableViewModel* model = self.tableViewModel;
  TableViewItem* item = [model itemAtIndexPath:indexPath];

  // Language options.
  if (item.type == ItemTypeLanguagesLanguageOption) {
    NSInteger index = [model indexInItemTypeForIndexPath:indexPath];
    std::string selectedLocaleCode;
    if (index > 0) {
      // Fetch selected locale code from locale list if non-default option was
      // selected.  Setting the preference to the empty string denotes using the
      // default locale.
      voice::SpeechInputLocaleConfig* localeConfig =
          voice::SpeechInputLocaleConfig::GetInstance();
      DCHECK_LT(static_cast<size_t>(index - 1),
                localeConfig->GetAvailableLocales().size());
      selectedLocaleCode = localeConfig->GetAvailableLocales()[index - 1].code;
    }
    _selectedLanguage.SetValue(selectedLocaleCode);

    // Update the UI.
    [self markAsCheckedLanguageAtIndex:index];
  }
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
}

#pragma mark - Actions

- (void)autoSubmitSwitchToggled:(UISwitch*)sender {
  NSIndexPath* switchPath =
      [self.tableViewModel indexPathForItemType:ItemTypeAutoSubmitEnabled
                              sectionIdentifier:SectionIdentifierAutoSubmit];

  TableViewSwitchItem* switchItem =
      base::apple::ObjCCastStrict<TableViewSwitchItem>(
          [self.tableViewModel itemAtIndexPath:switchPath]);
  BOOL isOn = sender.isOn;
  switchItem.on = isOn;
  _autoSubmitEnabled.SetValue(isOn);

  // Recorded here rather than on pref changes so that only user toggles in
  // this screen are counted.
  if (_source) {
    base::UmaHistogramEnumeration(kVoiceSearchAutoSearchToggleActionHistogram,
                                  AutoSearchToggleAction(*_source, isOn));
  }
}

- (void)TTSSwitchToggled:(UISwitch*)sender {
  NSIndexPath* switchPath =
      [self.tableViewModel indexPathForItemType:ItemTypeTTSEnabled
                              sectionIdentifier:SectionIdentifierTTS];

  TableViewSwitchItem* switchItem =
      base::apple::ObjCCastStrict<TableViewSwitchItem>(
          [self.tableViewModel itemAtIndexPath:switchPath]);
  BOOL isOn = sender.isOn;
  switchItem.on = isOn;
  _ttsEnabled.SetValue(isOn);
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName == prefs::kVoiceSearchAutoSubmit) {
    [self updateAutoSubmitSwitchState];
    return;
  }

  if (preferenceName == prefs::kVoiceSearchTTS) {
    [self updateTTSSwitchState];
    return;
  }

  DCHECK(preferenceName == prefs::kVoiceSearchLocale);
  NSUInteger indexOfSelectedLanguage = 0;
  std::string selectedLocaleCode = _selectedLanguage.GetValue();

  // The empty locale code corresponds to the default language, found at
  // position 0 in displayed list of languages.
  if (!selectedLocaleCode.empty()) {
    voice::SpeechInputLocaleConfig* localeConfig =
        voice::SpeechInputLocaleConfig::GetInstance();
    const std::vector<voice::SpeechInputLocale>& availableLocales =
        localeConfig->GetAvailableLocales();
    for (NSUInteger i = 0; i < availableLocales.size(); i++) {
      if (availableLocales[i].code == selectedLocaleCode) {
        // Offset by 1 since the displayed list of languages starts with the
        // default language, which is not part of `availableLocales`.
        indexOfSelectedLanguage = i + 1;
        break;
      }
    }
  }

  [self markAsCheckedLanguageAtIndex:indexOfSelectedLanguage];
}

#pragma mark - SettingsControllerProtocol

- (void)settingsWillBeDismissed {
  DCHECK(!_settingsAreDismissed);
  _prefObserverBridge.reset();
  _selectedLanguage.Destroy();
  _ttsEnabled.Destroy();
  _autoSubmitEnabled.Destroy();
  _prefChangeRegistrar.RemoveAll();
  _prefs = nullptr;
  _settingsAreDismissed = YES;
}

#pragma mark - Private methods

// Updates the auto-submit switch when the underlying preference changes.
- (void)updateAutoSubmitSwitchState {
  NSIndexPath* switchPath =
      [self.tableViewModel indexPathForItemType:ItemTypeAutoSubmitEnabled
                              sectionIdentifier:SectionIdentifierAutoSubmit];
  TableViewSwitchItem* switchItem =
      base::apple::ObjCCastStrict<TableViewSwitchItem>(
          [self.tableViewModel itemAtIndexPath:switchPath]);
  switchItem.on = _autoSubmitEnabled.GetValue();

  [self reconfigureCellsForItems:@[ switchItem ]];
}

- (void)markAsCheckedLanguageAtIndex:(NSUInteger)index {
  // Update the collection view model with the new selected language.
  NSArray* languageItems = [self.tableViewModel
      itemsInSectionWithIdentifier:SectionIdentifierLanguages];
  NSMutableArray* modifiedItems = [NSMutableArray array];
  for (NSUInteger ii = 0; ii < [languageItems count]; ++ii) {
    UITableViewCellAccessoryType type = (ii == index)
                                            ? UITableViewCellAccessoryCheckmark
                                            : UITableViewCellAccessoryNone;

    TableViewDetailTextItem* textItem =
        base::apple::ObjCCastStrict<TableViewDetailTextItem>(
            [languageItems objectAtIndex:ii]);
    if (textItem.accessoryType != type) {
      textItem.accessoryType = type;
      [modifiedItems addObject:textItem];
    }
  }

  [self updateTTSSwitchState];
  [self reconfigureCellsForItems:modifiedItems];
}

- (BOOL)currentLanguageSupportsTTS {
  voice::SpeechInputLocaleConfig* localeConfig =
      voice::SpeechInputLocaleConfig::GetInstance();
  std::string localeCode = _selectedLanguage.GetValue().empty()
                               ? localeConfig->GetDefaultLocale().code
                               : _selectedLanguage.GetValue();
  return localeConfig->IsTextToSpeechEnabledForCode(localeCode);
}

// Updates the TTS switch when the underlying preference changes or when the
// current language changes.
- (void)updateTTSSwitchState {
  if (IsVoiceSearchTextToSpeechRemoved()) {
    return;
  }

  NSIndexPath* switchPath =
      [self.tableViewModel indexPathForItemType:ItemTypeTTSEnabled
                              sectionIdentifier:SectionIdentifierTTS];
  // Some languages do not support TTS.  Disable the switch for those
  // languages.
  BOOL enabled = [self currentLanguageSupportsTTS];
  BOOL on = enabled && _ttsEnabled.GetValue();

  TableViewSwitchItem* switchItem =
      base::apple::ObjCCastStrict<TableViewSwitchItem>(
          [self.tableViewModel itemAtIndexPath:switchPath]);
  switchItem.enabled = enabled;
  switchItem.on = on;

  [self reconfigureCellsForItems:@[ switchItem ]];
}

@end
