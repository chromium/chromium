// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview 'settings-contact-info-page' is the page containing saved
 * addresses for use in autofill and payments APIs.
 */

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '/shared/settings/controls/extension_controlled_indicator.js';
import '../../controls/settings_toggle_button.js';
import '../../icons.html.js';
import '../../settings_page/settings_subpage.js';
import '../../simple_confirmation_dialog.js';
import './address_edit_dialog.js';
import './address_remove_confirmation_dialog.js';
import './email_issuer_icon.js';
import './gmail_otp_disclaimer_dialog.js';

import {getInstance as getAnnouncerInstance} from '//resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {PrefService} from '/shared/settings/prefs2/pref_service.js';
import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsToggleButtonElement} from '../../controls/settings_toggle_button.js';
import {loadTimeData} from '../../i18n_setup.js';
import {SettingsViewMixinLit} from '../../settings_page/settings_view_mixin_lit.js';
import type {SettingsSimpleConfirmationDialogElement} from '../../simple_confirmation_dialog.js';
import type {AutofillManagerProxy, PersonalDataChangedListener} from '../autofill_manager_proxy.js';
import {AutofillManagerImpl} from '../autofill_manager_proxy.js';
import {AutofillPolicyDataCategory, computeEffectiveAutofillPref} from '../policy_utils.js';
import type {TypesBlockedEntry} from '../policy_utils.js';

import {getCss} from './contact_info_page.css.js';
import {getHtml} from './contact_info_page.html.js';

const ConsentState = chrome.autofillPrivate.UserDataProcessingConsentState;

/**
 * The enum values for the Autofill.Address.IsEnabled.Change metric.
 * These values are persisted to logs. Entries should not be renumbered and
 * numeric values should never be reused.
 */
// LINT.IfChange(AutofillAddressOptInChange)
export enum AutofillAddressOptInChange {
  OPT_IN = 0,
  OPT_OUT = 1,

  // Must be last.
  COUNT = 2,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/autofill/enums.xml:AutofillAddressOptInChange)

// LINT.IfChange(AutofillGmailOtpFillingPref)
export const AUTOFILL_GMAIL_OTP_FILLING_ENABLED_PREF =
    'autofill.gmail_otp_filling.enabled';
// LINT.ThenChange(//components/autofill/core/common/autofill_prefs.h:AutofillGmailOtpFillingPref)

/**
 * The outcome of toggling the Gmail OTP filling setting.
 * These values are persisted to logs. Entries should not be renumbered and
 * numeric values should never be reused.
 */
// LINT.IfChange(GmailOtpSettingsChangeOutcome)
export enum GmailOtpSettingsChangeOutcome {
  TURNED_OFF = 0,
  TURNED_ON_SUCCESS = 1,
  TURNED_ON_BLOCKED_BY_COMMS_APPS_CONSENT = 2,
  TURNED_ON_BLOCKED_BY_GOOGLE_APPS_CONSENT = 3,
  TURNED_ON_BLOCKED_BY_BOTH_CONSENTS = 4,
  TURNED_ON_FAILED_CONSENT_FETCH_ERROR = 5,

  // Must be last.
  COUNT = 6,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/one_time_tokens/enums.xml:GmailOtpSettingsChangeOutcome)

export const GMAIL_OTP_OPT_IN_SETTINGS_CHANGE_METRIC =
    'OneTimeTokens.Gmail.OptIn.SettingsChange';

function getBlockedTurnOnOutcome(
    commsAppsEnabled: boolean,
    googleAppsEnabled: boolean): GmailOtpSettingsChangeOutcome {
  assert(!commsAppsEnabled || !googleAppsEnabled);
  if (!commsAppsEnabled && !googleAppsEnabled) {
    return GmailOtpSettingsChangeOutcome.TURNED_ON_BLOCKED_BY_BOTH_CONSENTS;
  }
  return commsAppsEnabled ?
      GmailOtpSettingsChangeOutcome.TURNED_ON_BLOCKED_BY_GOOGLE_APPS_CONSENT :
      GmailOtpSettingsChangeOutcome.TURNED_ON_BLOCKED_BY_COMMS_APPS_CONSENT;
}

// Subset of fields from an `autofill.email_verification_state` entry used by
// this page. See `kAutofillEmailVerificationState` in
// components/autofill/core/common/autofill_prefs.h for the full schema.
interface EmailVerificationStateEntry {
  issuer_site?: string;
  issuer_logo_url?: string;
}

const PROFILE_ENABLED_SYNTHETIC_PREF_KEY =
    'synthetic.settings.autofill.profile_enabled';
const OTP_FILLING_SYNTHETIC_PREF_KEY =
    'synthetic.settings.autofill.otp_filling';

declare global {
  interface HTMLElementEventMap {
    'save-address': CustomEvent<chrome.autofillPrivate.AddressEntry>;
  }
}

export interface SettingsContactInfoPageElement {
  $: {
    addAddress: CrButtonElement,
    addressList: HTMLElement,
    addressSharedMenu: CrActionMenuElement,
    autofillOtpFillingToggle: SettingsToggleButtonElement,
    autofillProfileToggle: SettingsToggleButtonElement,
    emailSharedMenu: CrActionMenuElement,
    menuRemoveEmail: HTMLElement,
    noAddressesLabel: HTMLElement,
    otpFillingLoadingRow: HTMLElement,
    otpFillingLoadingSpinner: HTMLElement,
    otpFillingLoadingSubLabelWithLink: HTMLElement,
  };
}

const SettingsContactInfoPageElementBase = PrefServiceObserverMixinLit(
    SettingsViewMixinLit(I18nMixinLit(CrLitElement)));

export class SettingsContactInfoPageElement extends
    SettingsContactInfoPageElementBase {
  static get is() {
    return 'settings-contact-info-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      accountInfo_: {type: Object},

      /** An array of saved addresses. */
      addresses: {type: Array},

      /** The model for any address related action menus or dialogs. */
      activeAddress: {type: Object},

      showAddressDialog_: {type: Boolean},
      showAddressRemoveConfirmationDialog_: {type: Boolean},
      showEmailRemoveConfirmationDialog_: {type: Boolean},
      showGmailOtpDisclaimerDialog_: {type: Boolean},
      activeEmailIssuer_: {type: String},
      emailVerificationStatePref_: {type: Object},
      emailVerificationAddresses_: {type: Array},
      emailVerificationExpanded_: {type: Boolean},

      /**
       * Computed field that determines if the Gmail OTP filling toggle should
       * be shown.
       */
      showGmailOtpFillingToggle_: {type: Boolean},

      gmailOtpFillingEnabledPref_: {type: Object},
      profileEnabledSyntheticPref_: {type: Object},
      isOtpConsentLoading_: {type: Boolean},
    };
  }

  accessor addresses: chrome.autofillPrivate.AddressEntry[] = [];
  accessor activeAddress: chrome.autofillPrivate.AddressEntry|null = null;
  protected accessor accountInfo_: chrome.autofillPrivate.AccountInfo|undefined;
  protected accessor showAddressDialog_: boolean = false;
  protected accessor showAddressRemoveConfirmationDialog_: boolean = false;
  protected accessor showEmailRemoveConfirmationDialog_: boolean = false;
  protected accessor showGmailOtpDisclaimerDialog_: boolean = false;
  private accessor activeEmailIssuer_: string = '';
  protected readonly isEmailVerificationProtocolEnabled_: boolean =
      loadTimeData.getBoolean('emailVerificationProtocolEnabled');
  private accessor emailVerificationStatePref_: chrome.settingsPrivate
      .PrefObject<Record<string, EmailVerificationStateEntry>>|undefined;
  protected accessor emailVerificationAddresses_: string[] = [];
  protected accessor emailVerificationExpanded_: boolean = false;
  private accessor showGmailOtpFillingToggle_: boolean = false;
  private accessor gmailOtpFillingEnabledPref_:
      chrome.settingsPrivate.PrefObject<boolean>|undefined;
  protected accessor profileEnabledSyntheticPref_:
      chrome.settingsPrivate.PrefObject<boolean>|undefined;
  private accessor isOtpConsentLoading_: boolean = false;
  private lastCheckedAccountEmail_: string|null = null;
  minOtpConsentSpinnerDurationMs: number = 200;
  private emailSharedMenuModel_: string = '';

  /**
   * Computes a synthetic preference that overlays the wildcard
   * `autofill.types_blocked` enterprise policy onto the user's
   * `autofill.profile_enabled` preference.
   */
  private updateProfileEnabledSyntheticPref_() {
    const effectivePref = computeEffectiveAutofillPref(
        PrefService.getInstance().getPref<boolean>('autofill.profile_enabled'),
        PrefService.getInstance().getPref<TypesBlockedEntry[]>(
            'autofill.types_blocked'),
        AutofillPolicyDataCategory.CONTACT_INFO);
    PrefService.getInstance().setSyntheticPref({
      ...effectivePref,
      key: PROFILE_ENABLED_SYNTHETIC_PREF_KEY,
    });
  }

  /**
   * Handles user toggle changes on the address autofill toggle. Since the
   * toggle is one-way bound to `profileEnabledSyntheticPref_`, we explicitly
   * update the underlying `autofill.profile_enabled` pref and record metrics,
   * guarding against changes when policy is enforced.
   */
  protected onAutofillProfileToggleSettingsBooleanControlChange_(event: Event) {
    // If the preference is enforced by enterprise policy, do not allow the user
    // to toggle or mutate the underlying preference value.
    if (this.profileEnabledSyntheticPref_?.enforcement ===
        chrome.settingsPrivate.Enforcement.ENFORCED) {
      return;
    }
    const toggle = event.target as SettingsToggleButtonElement;
    PrefService.getInstance().setPrefValue(
        'autofill.profile_enabled', toggle.checked);

    const value = toggle.checked ? AutofillAddressOptInChange.OPT_IN :
                                   AutofillAddressOptInChange.OPT_OUT;
    chrome.metricsPrivate.recordEnumerationValue(
        'Autofill.Address.IsEnabled.Change', value,
        AutofillAddressOptInChange.COUNT);
  }

  private autofillManager_: AutofillManagerProxy =
      AutofillManagerImpl.getInstance();
  private setPersonalDataListener_: PersonalDataChangedListener|null = null;

  override connectedCallback() {
    super.connectedCallback();

    this.addPrefObserver(
        'autofill.profile_enabled',
        () => this.updateProfileEnabledSyntheticPref_());
    this.addPrefObserver(
        'autofill.types_blocked',
        () => this.updateProfileEnabledSyntheticPref_());
    this.mirrorPrefs({
      'autofill.email_verification_state': 'emailVerificationStatePref_',
      [AUTOFILL_GMAIL_OTP_FILLING_ENABLED_PREF]: 'gmailOtpFillingEnabledPref_',
      [PROFILE_ENABLED_SYNTHETIC_PREF_KEY]: 'profileEnabledSyntheticPref_',
    });

    // Create listener functions.
    const setAddressesListener =
        (addressList: chrome.autofillPrivate.AddressEntry[]) => {
          this.addresses = addressList;
        };
    const setAccountListener =
        (accountInfo?: chrome.autofillPrivate.AccountInfo) => {
          this.accountInfo_ = accountInfo;
        };
    const setPersonalDataListener: PersonalDataChangedListener =
        (addressList, _cardList, _ibans, _payOverTimeIssuerList,
         accountInfo?) => {
          this.addresses = addressList;
          this.accountInfo_ = accountInfo;
        };

    // Remember the bound reference in order to detach.
    this.setPersonalDataListener_ = setPersonalDataListener;

    // Request initial data.
    this.autofillManager_.getAddressList().then(setAddressesListener);
    this.autofillManager_.getAccountInfo().then(setAccountListener);

    // Listen for changes.
    this.autofillManager_.setPersonalDataManagerListener(
        setPersonalDataListener);

    // Record that the user opened the address settings.
    chrome.metricsPrivate.recordUserAction('AutofillAddressesViewed');
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.autofillManager_.removePersonalDataManagerListener(
        this.setPersonalDataListener_!);
    this.setPersonalDataListener_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('emailVerificationStatePref_')) {
      this.emailVerificationAddresses_ =
          this.computeEmailVerificationAddresses_();
    }
    if (changedPrivateProperties.has('accountInfo_')) {
      this.showGmailOtpFillingToggle_ =
          this.computeShowGmailOtpFillingToggle_();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.addEventListener('save-address', this.saveAddress_);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('showGmailOtpFillingToggle_') ||
        changedPrivateProperties.has('accountInfo_') ||
        changedPrivateProperties.has('gmailOtpFillingEnabledPref_')) {
      this.onGmailOtpFillingPrefOrAccountChange_();
    }
  }

  /**
   * Returns the text for the remove button in the action menu.
   */
  protected getMenuRemoveAddressLabel_(): string {
    return this.i18n(
        this.isGoogleProfileAddress_() ? 'removeFromChrome' : 'removeAddress');
  }

  /**
   * Open the address action menu.
   */
  protected onAddressMenuClick_(e: Event) {
    const dotsButton = e.currentTarget as HTMLElement;
    const index = Number(dotsButton.dataset['index']);
    const item = this.addresses[index];

    // Copy item so dialog won't update model on cancel.
    this.activeAddress = Object.assign({}, item);

    this.$.addressSharedMenu.showAt(dotsButton);
  }

  /**
   * Handles tapping on the "Add address" button.
   */
  protected onAddAddressClick_(e: Event) {
    e.preventDefault();
    this.activeAddress = {fields: []};
    this.showAddressDialog_ = true;
  }

  protected onAddressDialogClose_() {
    this.showAddressDialog_ = false;
  }

  /**
   * Handles tapping on the "Edit" address button.
   */
  protected onMenuEditAddressClick_(e: Event) {
    e.preventDefault();
    if (this.isAccountHomeAddress_(this.activeAddress!)) {
      this.onAccountHomeAddressClick_();
    } else if (this.isAccountWorkAddress_(this.activeAddress!)) {
      this.onAccountWorkAddressClick_();
    } else if (this.isAccountNameEmailAddress_(this.activeAddress!)) {
      this.onAccountNameEmailAddressClick_();
    } else {
      this.showAddressDialog_ = true;
    }
    this.$.addressSharedMenu.close();
  }

  protected onAddressRemoveConfirmationDialogClose_() {
    // Check if the dialog was confirmed before closing it.
    const wasDeletionConfirmed =
        this.shadowRoot
            .querySelector(
                'settings-address-remove-confirmation-dialog')!.wasConfirmed();
    const isHomeOrWorkAddress =
        this.isAccountHomeAddress_(this.activeAddress!) ||
        this.isAccountWorkAddress_(this.activeAddress!);
    const recordType = this.activeAddress?.metadata?.recordType;
    if (wasDeletionConfirmed) {
      // Two corner cases are handled:
      // 1. removing the only address: the focus goes to the Add button
      // 2. removing the last address: the focus goes to the previous address
      // In other cases the focus remaining on the same node (reused in
      // subsequently updated address list), but the next address, works fine.
      if (this.addresses.length === 1) {
        focusWithoutInk(this.$.addAddress);
      } else {
        const lastIndex = this.addresses.length - 1;
        const lastAddress = this.addresses[lastIndex];
        assert(lastAddress);
        if (this.activeAddress!.guid === lastAddress.guid) {
          const toFocus = this.$.addressList.querySelectorAll<HTMLElement>(
              '.address-menu')[lastIndex - 1];
          assert(toFocus);
          focusWithoutInk(toFocus);
        }
      }

      this.autofillManager_.removeAddress(this.activeAddress!.guid as string);
      if (isHomeOrWorkAddress) {
        getAnnouncerInstance().announce(
            loadTimeData.getString('homeAndWorkAddressRemovedMessage'));
      } else if (this.isAccountNameEmailAddress_(this.activeAddress!)) {
        getAnnouncerInstance().announce(
            loadTimeData.getString('nameEmailAddressRemovedMessage'));
      } else {
        getAnnouncerInstance().announce(
            loadTimeData.getString('addressRemovedMessage'));
      }
    }
    if (recordType) {
      this.recordDeletionMetrics_(wasDeletionConfirmed, recordType);
    }
    this.showAddressRemoveConfirmationDialog_ = false;
  }

  /**
   * Handles tapping on the "Remove" address button.
   */
  protected onMenuRemoveAddressClick_() {
    this.showAddressRemoveConfirmationDialog_ = true;
    this.$.addressSharedMenu.close();
  }

  /**
   * Listens for the save-address event, and calls the private API.
   */
  private saveAddress_(
      event: CustomEvent<chrome.autofillPrivate.AddressEntry>) {
    this.autofillManager_.saveAddress(event.detail);
  }

  private isAccountHomeAddress_(address: chrome.autofillPrivate.AddressEntry):
      boolean {
    return address.metadata?.recordType ===
        chrome.autofillPrivate.AddressRecordType.ACCOUNT_HOME;
  }

  private isAccountWorkAddress_(address: chrome.autofillPrivate.AddressEntry):
      boolean {
    return address.metadata?.recordType ===
        chrome.autofillPrivate.AddressRecordType.ACCOUNT_WORK;
  }

  private isAccountNameEmailAddress_(
      address: chrome.autofillPrivate.AddressEntry): boolean {
    return address.metadata?.recordType ===
        chrome.autofillPrivate.AddressRecordType.ACCOUNT_NAME_EMAIL;
  }

  protected isGoogleProfileAddress_(): boolean {
    if (!this.activeAddress) {
      return false;
    }

    return this.isAccountHomeAddress_(this.activeAddress) ||
        this.isAccountWorkAddress_(this.activeAddress) ||
        this.isAccountNameEmailAddress_(this.activeAddress);
  }

  private computeEmailVerificationAddresses_(): string[] {
    return Object.keys(this.emailVerificationStatePref_?.value || {});
  }

  protected onEmailVerificationExpandClick_() {
    this.emailVerificationExpanded_ = !this.emailVerificationExpanded_;
  }

  protected onEmailVerificationExpandedChanged_(
      e: CustomEvent<{value: boolean}>) {
    this.emailVerificationExpanded_ = e.detail.value;
  }

  private onAccountHomeAddressClick_() {
    OpenWindowProxyImpl.getInstance().openUrl(
        this.i18n('googleAccountHomeAddressUrl'));
  }

  private onAccountWorkAddressClick_() {
    OpenWindowProxyImpl.getInstance().openUrl(
        this.i18n('googleAccountWorkAddressUrl'));
  }

  private onAccountNameEmailAddressClick_() {
    OpenWindowProxyImpl.getInstance().openUrl(
        this.i18n('googleAccountNameEmailAddressEditUrl'));
  }

  protected onEmailMenuClick_(e: Event) {
    const dotsButton = e.currentTarget as HTMLElement;
    const index = Number(dotsButton.dataset['index']);
    const email = this.emailVerificationAddresses_[index];
    assert(email);
    this.emailSharedMenuModel_ = email;
    this.$.emailSharedMenu.showAt(dotsButton);
  }

  protected onMenuRemoveEmailClick_() {
    this.$.emailSharedMenu.close();
    const email = this.emailSharedMenuModel_;
    const emailData = this.getEmailVerificationStateEntry_(email);
    assert(emailData);
    const issuerSite = emailData.issuer_site;
    assert(issuerSite);
    const hostname = new URL(issuerSite).hostname;
    this.activeEmailIssuer_ = hostname;
    this.showEmailRemoveConfirmationDialog_ = true;
  }

  protected onEmailRemoveConfirmationDialogClose_(e: Event) {
    const confirmationDialog =
        e.target as SettingsSimpleConfirmationDialogElement;
    assert(confirmationDialog);
    const wasDeletionConfirmed = confirmationDialog.wasConfirmed();
    if (wasDeletionConfirmed) {
      const email = this.emailSharedMenuModel_;
      PrefService.getInstance().deletePrefDictEntry(
          'autofill.email_verification_state', email);
    }
    this.showEmailRemoveConfirmationDialog_ = false;
  }

  protected getEmailRemoveConfirmationDescription_(): string {
    return this.i18n(
        'removeVerifiedEmailPermissionBody', this.activeEmailIssuer_);
  }

  protected getIssuerSite_(email: string): string {
    return this.getEmailVerificationStateEntry_(email)?.issuer_site || '';
  }

  protected getIssuerLogoUrl_(email: string): string {
    return this.getEmailVerificationStateEntry_(email)?.issuer_logo_url || '';
  }

  protected getEmailMoreActionsTitle_(email: string): string {
    return this.i18n('moreActionsFor', email);
  }

  private getEmailVerificationStateEntry_(email: string):
      EmailVerificationStateEntry|undefined {
    return this.emailVerificationStatePref_?.value?.[email];
  }

  private isCloudOffVisible_(address: chrome.autofillPrivate.AddressEntry):
      boolean {
    if (address.metadata?.recordType ===
            chrome.autofillPrivate.AddressRecordType.ACCOUNT ||
        address.metadata?.recordType ===
            chrome.autofillPrivate.AddressRecordType.ACCOUNT_HOME ||
        address.metadata?.recordType ===
            chrome.autofillPrivate.AddressRecordType.ACCOUNT_WORK ||
        address.metadata?.recordType ===
            chrome.autofillPrivate.AddressRecordType.ACCOUNT_NAME_EMAIL) {
      return false;
    }

    if (!this.accountInfo_) {
      return false;
    }

    if (this.accountInfo_.isSyncEnabledForAutofillProfiles) {
      return false;
    }

    // Local profile of a logged-in user with disabled address sync and
    // enabled feature.
    return true;
  }

  /**
   * Determines if an icon is to be shown for the given address.
   */
  protected shouldShowAddressIcon_(
      address: chrome.autofillPrivate.AddressEntry): boolean {
    return this.getAddressIcon_(address).length > 0;
  }

  /**
   * Determines which icon to show for a given address.
   *
   * @return The icon string or an empty string.
   */
  protected getAddressIcon_(address: chrome.autofillPrivate.AddressEntry):
      string {
    if (this.isAccountHomeAddress_(address)) {
      return 'settings20:home';
    }
    if (this.isAccountWorkAddress_(address)) {
      return 'settings20:work';
    }
    if (this.isCloudOffVisible_(address)) {
      return 'cr20:cloud-off';
    }
    return '';
  }

  /**
   * Determines which a11y string to announce for a given address.
   *
   * @return The a11y string or an empty string.
   */
  protected getA11yLabelForIcon_(address: chrome.autofillPrivate.AddressEntry):
      string {
    if (this.isCloudOffVisible_(address)) {
      return this.i18n('localAddressIconA11yLabel');
    }
    if (this.isAccountHomeAddress_(address)) {
      return this.i18n('homeAddressIconA11yLabel');
    }
    if (this.isAccountWorkAddress_(address)) {
      return this.i18n('workAddressIconA11yLabel');
    }
    return '';
  }

  /**
   * @returns the title for the More Actions button corresponding to the address
   */
  protected moreActionsTitle_(address: chrome.autofillPrivate.AddressEntry):
      string {
    const label = address.metadata?.summaryLabel;
    const subLabel = address.metadata?.summarySublabel;
    const fullLabel = label + (subLabel ?? '');

    let messageKey: string;
    if (this.isAccountHomeAddress_(address)) {
      messageKey = 'moreOptionsForHomeAddress';
    } else if (this.isAccountWorkAddress_(address)) {
      messageKey = 'moreOptionsForWorkAddress';
    } else {
      messageKey = 'moreActionsForAddress';
    }

    return this.i18n(messageKey, fullLabel);
  }

  // LINT.IfChange(ShowGmailOtpFillingToggle)
  private computeShowGmailOtpFillingToggle_(): boolean {
    return !!this.accountInfo_ &&
        loadTimeData.getBoolean('autofillGmailOtpFillingEnabled');
  }
  // LINT.ThenChange(//chrome/browser/ui/webui/settings/search/autofill_section.cc:ShowGmailOtpFillingToggle)

  private getRecordTypeSuffix_(
      recordType: chrome.autofillPrivate.AddressRecordType): string {
    switch (recordType) {
      case chrome.autofillPrivate.AddressRecordType.LOCAL_OR_SYNCABLE:
        return 'LocalOrSyncable';
      case chrome.autofillPrivate.AddressRecordType.ACCOUNT:
        return 'Account';
      case chrome.autofillPrivate.AddressRecordType.ACCOUNT_HOME:
        return 'AccountHome';
      case chrome.autofillPrivate.AddressRecordType.ACCOUNT_WORK:
        return 'AccountWork';
      case chrome.autofillPrivate.AddressRecordType.ACCOUNT_NAME_EMAIL:
        return 'AccountNameEmail';
      default:
        assertNotReachedCase(recordType);
    }
  }

  private recordDeletionMetrics_(
      wasDeletionConfirmed: boolean,
      recordType: chrome.autofillPrivate.AddressRecordType) {
    const suffix = this.getRecordTypeSuffix_(recordType);

    chrome.metricsPrivate.recordBoolean(
        'Autofill.ProfileDeleted.Settings.Total', wasDeletionConfirmed);
    chrome.metricsPrivate.recordBoolean(
        'Autofill.ProfileDeleted.Any.Total', wasDeletionConfirmed);
    chrome.metricsPrivate.recordBoolean(
        'Autofill.ProfileDeleted.Settings.' + suffix, wasDeletionConfirmed);
    chrome.metricsPrivate.recordBoolean(
        'Autofill.ProfileDeleted.Any.' + suffix, wasDeletionConfirmed);
  }

  private fetchConsentWithMinDuration_():
      Promise<chrome.autofillPrivate.UserDataProcessingConsentStates> {
    const delayPromise = new Promise(
        resolve => setTimeout(resolve, this.minOtpConsentSpinnerDurationMs));

    // Wait at least minOtpConsentSpinnerDurationMs before resolving to prevent
    // UI flickering.
    return this.autofillManager_.fetchUserDataProcessingConsent().finally(
        () => delayPromise);
  }

  fetchConsentWithMinDurationForTesting():
      Promise<chrome.autofillPrivate.UserDataProcessingConsentStates> {
    return this.fetchConsentWithMinDuration_();
  }

  protected getGmailOtpFillingDescription_(): TrustedHTML {
    return this.i18nAdvanced('enableGmailOtpFillingDescription', {
      attrs: [
        'aria-description',
        'aria-hidden',
        'aria-label',
        'aria-labelledby',
        'tabindex',
      ],
    });
  }

  protected shouldShowOtpFillingLoadingRow_(): boolean {
    return this.showGmailOtpFillingToggle_ && this.isOtpConsentLoading_;
  }

  protected shouldShowOtpFillingToggle_(): boolean {
    return this.showGmailOtpFillingToggle_ && !this.isOtpConsentLoading_;
  }

  private setOtpFillingToggleChecked_(checked: boolean) {
    PrefService.getInstance().setPrefValue(
        OTP_FILLING_SYNTHETIC_PREF_KEY, checked);
    this.$.autofillOtpFillingToggle.checked = checked;
  }

  private resetOtpFillingState_() {
    this.lastCheckedAccountEmail_ = null;
    this.isOtpConsentLoading_ = false;
    this.setOtpFillingToggleChecked_(false);
  }

  private enableOtpFilling_(email?: string) {
    if (email) {
      this.lastCheckedAccountEmail_ = email;
    }
    this.setOtpFillingToggleChecked_(true);
    PrefService.getInstance().setPrefValue(
        AUTOFILL_GMAIL_OTP_FILLING_ENABLED_PREF, true);
  }

  private recordGmailOtpSettingsChange_(
      outcome: GmailOtpSettingsChangeOutcome) {
    chrome.metricsPrivate.recordEnumerationValue(
        GMAIL_OTP_OPT_IN_SETTINGS_CHANGE_METRIC, outcome,
        GmailOtpSettingsChangeOutcome.COUNT);
  }

  private focusOtpFillingToggle_() {
    if (!this.isConnected) {
      return;
    }
    focusWithoutInk(this.$.autofillOtpFillingToggle);
  }

  private onGmailOtpConsentBackendNetworkError_() {
    // If fetching consent fails (e.g., due to a network error or API
    // timeout), fall back to enabling the UI toggle to avoid blocking users and
    // rely on backend enforcement when autofill is performed.
    this.setOtpFillingToggleChecked_(true);
  }

  private async onGmailOtpFillingPrefOrAccountChange_() {
    // Early return to avoid setting a pref when PrefService is not
    // yet initialized.
    if (!this.gmailOtpFillingEnabledPref_) {
      return;
    }

    const currentEmail =
        (this.showGmailOtpFillingToggle_ && this.accountInfo_) ?
        this.accountInfo_.email :
        null;

    if (!this.showGmailOtpFillingToggle_ || !currentEmail ||
        !this.gmailOtpFillingEnabledPref_.value) {
      this.resetOtpFillingState_();
      return;
    }

    // Guard against re-running the initial consent check and showing an
    // unexpected spinner on subsequent pref changes or user interactions during
    // the session if the account has not changed.
    if (currentEmail === this.lastCheckedAccountEmail_) {
      this.setOtpFillingToggleChecked_(this.gmailOtpFillingEnabledPref_.value);
      return;
    }

    this.lastCheckedAccountEmail_ = currentEmail;
    this.isOtpConsentLoading_ = true;

    const fetchEmail = currentEmail;
    try {
      const consent = await this.fetchConsentWithMinDuration_();
      // Check whether the page is still connected to the DOM and the
      // account has not changed or state reset in case the user navigated
      // away, switched accounts, or turned off the pref during the RPC.
      if (!this.isConnected || this.lastCheckedAccountEmail_ !== fetchEmail) {
        return;
      }
      if (consent?.commsApps === ConsentState.ENABLED &&
          consent?.googleApps === ConsentState.ENABLED) {
        this.setOtpFillingToggleChecked_(true);
      } else {
        // We explicitly don't align the preference value with the
        // current UI state, since an `UNKNOWN` value could be a temporary
        // result from the service. Furthermore, the user could re-consent
        // and then the original preference value is preserved in this way.
        this.setOtpFillingToggleChecked_(false);
      }
    } catch {
      // Check whether the page is still connected to the DOM and the
      // account has not changed or state reset in case the user navigated
      // away, switched accounts, or turned off the pref during the RPC.
      if (!this.isConnected || this.lastCheckedAccountEmail_ !== fetchEmail) {
        return;
      }
      this.onGmailOtpConsentBackendNetworkError_();
    } finally {
      if (this.isConnected && this.lastCheckedAccountEmail_ === fetchEmail) {
        this.isOtpConsentLoading_ = false;
      }
    }
  }

  /**
   * Handles click events for the "Learn more" link inside the description.
   * This implements standard WebUI event delegation and navigation handling:
   * 1. Filtering plain text clicks: Because the HTML with the anchor tag is
   *    injected dynamically and the listener is attached to the parent
   *    container, `target.tagName !== 'A'` ensures clicks on surrounding text
   *    are ignored.
   * 2. Allowing synthetic events: CustomEvents dispatched programmatically
   *    (e.g., keyboard activation on custom elements) bypass the tagName check.
   * 3. Preventing native navigation: `preventDefault()` prevents navigating the
   *    privileged chrome:// settings tab. URL opening is delegated to
   *    `OpenWindowProxyImpl`.
   * 4. Stopping bubbling: `stopPropagation()` prevents parent rows or toggles
   *    from triggering when the link is clicked.
   */
  protected onGmailOtpFillingLinkClick_(e: Event) {
    if (!(e instanceof CustomEvent)) {
      const target = e.target as HTMLElement;
      if (target.tagName !== 'A') {
        return;
      }
      e.preventDefault();
      e.stopPropagation();
    }

    this.openGmailOtpFillingLearnMoreUrl_();
  }

  protected onGmailOtpFillingSubLabelLinkClicked_() {
    this.openGmailOtpFillingLearnMoreUrl_();
  }

  private openGmailOtpFillingLearnMoreUrl_() {
    OpenWindowProxyImpl.getInstance().openUrl(
        loadTimeData.getString('gmailOtpFillingLearnMoreUrl'));
  }

  protected async onAutofillOtpFillingToggleSettingsBooleanControlChange_(
      event: Event) {
    const toggle = event.target as SettingsToggleButtonElement;
    if (!toggle.checked) {
      this.resetOtpFillingState_();
      PrefService.getInstance().setPrefValue(
          AUTOFILL_GMAIL_OTP_FILLING_ENABLED_PREF, false);
      this.recordGmailOtpSettingsChange_(
          GmailOtpSettingsChangeOutcome.TURNED_OFF);
      return;
    }

    this.isOtpConsentLoading_ = true;
    const currentEmail = this.accountInfo_?.email;

    try {
      const consent = await this.fetchConsentWithMinDuration_();
      if (!this.isConnected || this.accountInfo_?.email !== currentEmail) {
        return;
      }
      const commsAppsEnabled = consent?.commsApps === ConsentState.ENABLED;
      const googleAppsEnabled = consent?.googleApps === ConsentState.ENABLED;
      if (commsAppsEnabled && googleAppsEnabled) {
        this.enableOtpFilling_(currentEmail);
        this.recordGmailOtpSettingsChange_(
            GmailOtpSettingsChangeOutcome.TURNED_ON_SUCCESS);
      } else {
        this.setOtpFillingToggleChecked_(false);
        this.showGmailOtpDisclaimerDialog_ = true;
        this.recordGmailOtpSettingsChange_(
            getBlockedTurnOnOutcome(commsAppsEnabled, googleAppsEnabled));
      }
    } catch {
      if (!this.isConnected || this.accountInfo_?.email !== currentEmail) {
        return;
      }
      this.onGmailOtpConsentBackendNetworkError_();
      this.recordGmailOtpSettingsChange_(
          GmailOtpSettingsChangeOutcome.TURNED_ON_FAILED_CONSENT_FETCH_ERROR);
    } finally {
      this.isOtpConsentLoading_ = false;
      // Restore focus to the toggle once it is unhidden if no disclaimer
      // dialog was displayed.
      if (this.isConnected && this.accountInfo_?.email === currentEmail &&
          !this.showGmailOtpDisclaimerDialog_) {
        await this.updateComplete;
        this.focusOtpFillingToggle_();
      }
    }
  }

  protected onGmailOtpDisclaimerDialogClose_() {
    this.showGmailOtpDisclaimerDialog_ = false;
    this.setOtpFillingToggleChecked_(false);
    this.focusOtpFillingToggle_();
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-contact-info-page': SettingsContactInfoPageElement;
  }
}

customElements.define(
    SettingsContactInfoPageElement.is, SettingsContactInfoPageElement);
