// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import 'chrome://resources/cr_components/help_bubble/help_bubble.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_menu_selector/cr_menu_selector.js';
import 'chrome://resources/cr_elements/cr_page_selector/cr_page_selector.js';
import 'chrome://resources/cr_elements/cr_tabs/cr_tabs.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
import 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar_search_field.js';
import '//resources/cr_elements/cr_input/cr_input.js';
import '//resources/cr_elements/icons.html.js';
import './user_education_internals_card.js';
import './user_education_whats_new_internals_card.js';

// <if expr="not is_chromeos">
import type {CrInputElement} from '//resources/cr_elements/cr_input/cr_input.js';
// </if>

import {ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
import {HelpBubbleMixinLit} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import type {CrMenuSelectorElement} from 'chrome://resources/cr_elements/cr_menu_selector/cr_menu_selector.js';
import type {CrPageSelectorElement} from 'chrome://resources/cr_elements/cr_page_selector/cr_page_selector.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {assertNotReached} from 'chrome://resources/js/assert.js';
// <if expr="not is_chromeos">
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
// </if>
import {TrackedElementManager} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {browserProxyFactory as userEducationProxyFactory, FeaturePromoFeatureUsedAction} from 'chrome://resources/mojo/components/user_education/webui/user_education.mojom-webui.js';
import type {UserEducationMixedTrustHandlerInterface} from 'chrome://resources/mojo/components/user_education/webui/user_education.mojom-webui.js';

import {getCss} from './user_education_internals.css.js';
import {getHtml} from './user_education_internals.html.js';
import {browserProxyFactory} from './user_education_internals.mojom-webui.js';
import type {FeaturePromoDemoPageData, FeaturePromoDemoPageInfo, UserEducationInternalsPageHandlerInterface, WhatsNewEditionDemoPageInfo, WhatsNewModuleDemoPageInfo} from './user_education_internals.mojom-webui.js';
import type {PromoAction, PromoActionDescription} from './user_education_internals_card.js';

const CLEAR_PROMO_DATA_WARNING =
    'Clear all data associated with this promo?\n' +
    'Note: because of session tracking and event constraints, ' +
    'Feature Engagement may still disallow some promos.';

const CLEAR_NEW_BADGE_DATA_WARNING =
    'Clear all data associated with this "New" Badge?';

const CLEAR_NTP_PROMO_WARNING =
    'Clear all data associated with this NTP promo?';

enum PromoActions {
  LAUNCH_PROMO,
  LAUNCH_TUTORIAL,
  TEST_NEW_BADGE,
  NOTIFY_PROMO_FEATURE_USED,
  CLEAR_FEATURE_PROMO_DATA,
  NOTIFY_NEW_BADGE_FEATURE_USED,
  CLEAR_NEW_BADGE_DATA,
  CLEAR_NON_IPH_PROMO_DATA,
  CLEAR_NTP_PROMO_DATA,
}

const PROMO_ACTIONS: PromoActionDescription[] = [
  {
    caption: 'Launch',
    isLaunch: true,
    key: PromoActions.LAUNCH_PROMO,
  },
  {
    caption: 'Notify Feature Used',
    isLaunch: false,
    key: PromoActions.NOTIFY_PROMO_FEATURE_USED,
  },
  {
    caption: 'Clear Promo Data',
    isLaunch: false,
    key: PromoActions.CLEAR_FEATURE_PROMO_DATA,
    warning: CLEAR_PROMO_DATA_WARNING,
  },
];

const TUTORIAL_ACTIONS: PromoActionDescription[] = [{
  caption: 'Launch',
  isLaunch: true,
  key: PromoActions.LAUNCH_TUTORIAL,
}];

const NON_IPH_PROMO_ACTIONS: PromoActionDescription[] = [{
  caption: 'Clear Promo Data',
  isLaunch: false,
  key: PromoActions.CLEAR_NON_IPH_PROMO_DATA,
  warning: CLEAR_PROMO_DATA_WARNING,
}];

const NTP_PROMO_ACTIONS: PromoActionDescription[] = [{
  caption: 'Clear Promo Data',
  isLaunch: false,
  key: PromoActions.CLEAR_NTP_PROMO_DATA,
  warning: CLEAR_NTP_PROMO_WARNING,
}];

const NEW_BADGE_ACTIONS: PromoActionDescription[] = [
  {
    caption: 'Test',
    isLaunch: true,
    key: PromoActions.TEST_NEW_BADGE,
  },
  {
    caption: 'Notify Feature Used',
    isLaunch: false,
    key: PromoActions.NOTIFY_NEW_BADGE_FEATURE_USED,
  },
  {
    caption: 'Clear New Badge Data',
    isLaunch: false,
    key: PromoActions.CLEAR_NEW_BADGE_DATA,
    warning: CLEAR_NEW_BADGE_DATA_WARNING,
  },
];

export interface UserEducationInternalsElement {
  $: {
    content: HTMLElement,
    errorMessageToast: CrToastElement,
    menu: CrMenuSelectorElement,
    selector: CrPageSelectorElement,
    toolbar: HTMLElement,
    // <if expr="not is_chromeos">
    whatsNewVersionOverride: CrInputElement,
    // </if>
  };
}

const UserEducationInternalsElementBase = HelpBubbleMixinLit(CrLitElement);

export class UserEducationInternalsElement extends
    UserEducationInternalsElementBase {
  static get is() {
    return 'user-education-internals';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * Substring filter that (when set) shows only entries containing
       * `filter`.
       */
      filter: {type: String},
      /**
       * Index of the selected "tab" determining which data to show. -1 means
       * show all.
       */
      selectedTabIndex: {type: Number},
      /**
       * List of tutorials and feature_promos that can be started.
       * Each tutorial has a string identifier.
       */
      tutorials_: {type: Array},
      featurePromos_: {type: Array},
      featurePromoErrorMessage_: {type: String},
      narrow_: {type: Boolean},
      newBadges_: {type: Array},
      nonIphPromos_: {type: Array},

      /**
       * Indicates if the information about session data is expanded or
       * collapsed.
       */
      sessionExpanded_: {
        type: Boolean,
        value: false,
      },

      ntpPromoPreferencesExpanded_: {
        type: Boolean,
        value: false,
      },

      // <if expr="not is_chromeos">
      /**
       * The current version used to request the What's New page.
       */
      whatsNewVersionToRequest_: {
        type: Number,
      },
      currentChromeVersion_: {type: Number},
      // </if>
      whatsNewModules_: {type: Array},
      whatsNewEditions_: {type: Array},
      ntpPromos_: {type: Array},
      ntpPromoPreferences_: {type: Array},
      sessionData_: {type: Array},
      initialized_: {type: Boolean},
    };
  }

  accessor filter: string = '';
  accessor selectedTabIndex = -1;
  protected accessor tutorials_: FeaturePromoDemoPageInfo[] = [];
  protected accessor featurePromos_: FeaturePromoDemoPageInfo[] = [];
  protected accessor newBadges_: FeaturePromoDemoPageInfo[] = [];
  protected accessor nonIphPromos_: FeaturePromoDemoPageInfo[] = [];
  protected accessor whatsNewModules_: WhatsNewModuleDemoPageInfo[] = [];
  protected accessor whatsNewEditions_: WhatsNewEditionDemoPageInfo[] = [];
  protected accessor ntpPromos_: FeaturePromoDemoPageInfo[] = [];
  protected accessor ntpPromoPreferences_: FeaturePromoDemoPageData[] = [];
  protected accessor ntpPromoPreferencesExpanded_: boolean = false;
  protected accessor featurePromoErrorMessage_: string = '';
  protected accessor narrow_: boolean = false;
  protected accessor sessionExpanded_: boolean = false;
  protected accessor sessionData_: FeaturePromoDemoPageData[] = [];
  // <if expr="not is_chromeos">
  protected accessor whatsNewVersionToRequest_: number =
      loadTimeData.getInteger('whatsNewVersionToRequest');
  protected accessor currentChromeVersion_: number =
      loadTimeData.getInteger('currentChromeVersion');
  // </if>
  protected accessor initialized_ = false;

  private handler_: UserEducationInternalsPageHandlerInterface;
  private userEducation_: UserEducationMixedTrustHandlerInterface;

  constructor() {
    super();
    this.handler_ = browserProxyFactory.getInstance().handler;
    this.userEducation_ = userEducationProxyFactory.getInstance().handler;
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    ColorChangeUpdater.forDocument().start();

    this.checkInitializedAndReadAllData_();

    // These are used in tests of the TrackedElementManager and its handler.
    const manager = TrackedElementManager.getInstance();
    manager.startTracking(
        this.$.toolbar, 'UserEducationInternalsUI::kToolbarElementId');
    manager.startTracking(
        this.$.menu, 'UserEducationInternalsUI::kMenuElementId');
    for (const child of this.$.menu.children) {
      if (child instanceof HTMLElement && child.getAttribute('index')) {
        manager.startTracking(
            child, 'UserEducationInternalsUI::kMenuItemElementId',
            {secondaryId: 'index:' + child.getAttribute('index')});
      }
    }
  }

  // If data is read from the backend before the Feature Engagement system is
  // initialized, certain information will be missing (including all Non-IPH
  // Promos). This method polls the backend until initialization is complete and
  // then loads the data.
  private checkInitializedAndReadAllData_() {
    this.handler_.isFeatureEngagementInitialized().then(({isInitialized}) => {
      if (isInitialized) {
        this.initialized_ = true;
        this.readAllData_();
      } else {
        setTimeout(() => {
          this.checkInitializedAndReadAllData_();
        }, 1000);
      }
    });
  }

  private readAllData_() {
    this.handler_.getTutorials().then(({tutorialInfos}) => {
      this.tutorials_ = tutorialInfos;
    });

    this.handler_.getSessionData().then(({sessionData}) => {
      this.sessionData_ = sessionData;
    });

    this.handler_.getFeaturePromos().then(({featurePromos}) => {
      this.featurePromos_ = featurePromos;
    });

    this.handler_.getNewBadges().then(({newBadges}) => {
      this.newBadges_ = newBadges;
    });

    this.handler_.getNonIphPromos().then(({nonIphPromos}) => {
      this.nonIphPromos_ = nonIphPromos;
    });

    this.handler_.getWhatsNewModules().then(({whatsNewModules}) => {
      this.whatsNewModules_ = whatsNewModules;
    });

    this.handler_.getWhatsNewEditions().then(({whatsNewEditions}) => {
      this.whatsNewEditions_ = whatsNewEditions;
    });

    this.handler_.getNtpPromos().then(({ntpPromos}) => {
      this.ntpPromos_ = ntpPromos;
    });

    this.handler_.getNtpPromoPreferences().then(({ntpPromoPreferences}) => {
      this.ntpPromoPreferences_ = ntpPromoPreferences;
    });
  }

  override updated(changedProperties: PropertyValues) {
    super.updated(changedProperties as PropertyValues<this>);

    // There is a self-referential demo IPH for showing a help bubble in a
    // WebUI (specifically, this WebUI). Because of that, the target anchor for
    // the help bubble needs to be registered.
    //
    // However, because we want to attach the help bubble to an element
    // dynamically created, we have to wait until after the element is
    // populated to register the anchor element.
    if (changedProperties.has('featurePromos_')) {
      if (this.shadowRoot.querySelector('#IPH_WebUiHelpBubbleTest')) {
        this.registerHelpBubble(
            'kWebUIIPHDemoElementIdentifier',
            ['#IPH_WebUiHelpBubbleTest', '#launch']);
      }
    }
  }

  protected getPromoActions_() {
    return PROMO_ACTIONS;
  }

  protected getTutorialActions_() {
    return TUTORIAL_ACTIONS;
  }

  protected getNonIphPromoActions_() {
    return NON_IPH_PROMO_ACTIONS;
  }

  protected getNtpPromoActions_() {
    return NTP_PROMO_ACTIONS;
  }

  protected getNewBadgeActions_() {
    return NEW_BADGE_ACTIONS;
  }

  protected onSearchChanged_(e: CustomEvent<string>) {
    this.filter = e.detail.toLowerCase();
  }

  protected onPromoAction_(e: CustomEvent<PromoAction>) {
    switch (e.detail.key) {
      case PromoActions.LAUNCH_PROMO:
        this.onFeaturePromoLaunch_(e.detail.promo);
        break;
      case PromoActions.NOTIFY_PROMO_FEATURE_USED:
        this.onNotifyFeaturePromoFeatureUsed_(e.detail.promo);
        break;
      case PromoActions.CLEAR_FEATURE_PROMO_DATA:
        this.onFeaturePromoClearPromoData_(e.detail.promo);
        break;
      case PromoActions.LAUNCH_TUTORIAL:
        this.onTutorialLaunch_(e.detail.promo);
        break;
      case PromoActions.CLEAR_NON_IPH_PROMO_DATA:
        this.onNonIphClearPromoData_(e.detail.promo);
        break;
      case PromoActions.TEST_NEW_BADGE:
        this.onTestNewBadge_(e.detail.promo);
        break;
      case PromoActions.NOTIFY_NEW_BADGE_FEATURE_USED:
        this.onNotifyNewBadgeFeatureUsed_(e.detail.promo);
        break;
      case PromoActions.CLEAR_NEW_BADGE_DATA:
        this.onNewBadgeClearPromoData_(e.detail.promo);
        break;
      case PromoActions.CLEAR_NTP_PROMO_DATA:
        this.onNtpPromoClearPromoData_(e.detail.promo);
        break;
      default:
        assertNotReached('Unexpected enum value: ' + e.detail.key);
    }
  }

  private onTutorialLaunch_(id: string) {
    this.featurePromoErrorMessage_ = '';

    this.handler_.startTutorial(id).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      }
    });
  }

  private onFeaturePromoLaunch_(id: string) {
    this.featurePromoErrorMessage_ = '';

    // Promos may go into a queue, so notify the user that the promo is waiting
    // to show. If an error occurs, the toast will be updated with the error
    // message.
    this.featurePromoErrorMessage_ = 'Waiting to show promo...';
    this.$.errorMessageToast.show();

    this.handler_.showFeaturePromo(id).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      }
    });
  }

  private onNotifyFeaturePromoFeatureUsed_(id: string) {
    this.userEducation_.notifyFeaturePromoFeatureUsed(
        id, FeaturePromoFeatureUsedAction.kClosePromoIfPresent);
    this.handler_.getFeaturePromos().then(({featurePromos}) => {
      this.featurePromos_ = featurePromos;
    });
  }

  protected onClearSessionDataClick_() {
    if (!confirm(
            'This will reset the browser to a "fresh profile" state,' +
            ' which may trigger multiple grace periods. Proceed?')) {
      return;
    }
    this.handler_.clearSessionData().then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getSessionData().then(({sessionData}) => {
          this.sessionData_ = sessionData;
          this.requestUpdate();
        });
      }
    });
  }

  protected onForceNewSessionClick_() {
    this.handler_.forceNewSession().then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getSessionData().then(({sessionData}) => {
          this.sessionData_ = sessionData;
          this.requestUpdate();
        });
      }
    });
  }

  protected onRemoveGracePeriodsClick_() {
    this.handler_.removeGracePeriods().then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getSessionData().then(({sessionData}) => {
          this.sessionData_ = sessionData;
          this.requestUpdate();
        });
      }
    });
  }

  private onFeaturePromoClearPromoData_(id: string) {
    this.featurePromoErrorMessage_ = '';

    this.handler_.clearFeaturePromoData(id).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getFeaturePromos().then(({featurePromos}) => {
          this.featurePromos_ = featurePromos;
          this.requestUpdate();
        });
      }
    });
  }

  private onTestNewBadge_(id: string) {
    this.featurePromoErrorMessage_ = '';

    this.userEducation_.maybeShowNewBadgeFor(id).then(({shouldShow}) => {
      this.featurePromoErrorMessage_ =
          shouldShow ? 'Badge would show!' : 'Badge would NOT show.';
      this.$.errorMessageToast.show();
      this.handler_.getNewBadges().then(({newBadges}) => {
        this.newBadges_ = newBadges;
      });
    });
  }

  private onNotifyNewBadgeFeatureUsed_(id: string) {
    this.userEducation_.notifyNewBadgeFeatureUsed(id);
    this.handler_.getNewBadges().then(({newBadges}) => {
      this.newBadges_ = newBadges;
    });
  }

  private onNewBadgeClearPromoData_(id: string) {
    this.featurePromoErrorMessage_ = '';

    this.handler_.clearNewBadgeData(id).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getNewBadges().then(({newBadges}) => {
          this.newBadges_ = newBadges;
          this.requestUpdate();
        });
      }
    });
  }

  private onNonIphClearPromoData_(id: string) {
    this.featurePromoErrorMessage_ = '';

    this.handler_.clearNonIphPromoData(id).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getNonIphPromos().then(({nonIphPromos}) => {
          this.nonIphPromos_ = nonIphPromos;
          this.requestUpdate();
        });
      }
    });
  }

  private onNtpPromoClearPromoData_(id: string) {
    this.featurePromoErrorMessage_ = '';
    this.handler_.clearNtpPromoData(id).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getNtpPromos().then(({ntpPromos}) => {
          this.ntpPromos_ = ntpPromos;
          this.requestUpdate();
        });
      }
    });
  }

  // <if expr="not is_chromeos">
  private onClearWhatsNewData_() {
    this.featurePromoErrorMessage_ = '';

    this.handler_.clearWhatsNewData().then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getWhatsNewModules().then(({whatsNewModules}) => {
          this.whatsNewModules_ = whatsNewModules;
        });
        this.handler_.getWhatsNewEditions().then(({whatsNewEditions}) => {
          this.whatsNewEditions_ = whatsNewEditions;
        });
      }
    });
  }
  // </if>

  protected onModuleClearWhatsNewData_(e: CustomEvent<string>) {
    this.featurePromoErrorMessage_ = '';

    this.handler_.clearWhatsNewModuleData(e.detail).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getWhatsNewModules().then(({whatsNewModules}) => {
          this.whatsNewModules_ = whatsNewModules;
        });
      }
    });
  }

  protected onEditionClearWhatsNewData_(e: CustomEvent<string>) {
    this.featurePromoErrorMessage_ = '';

    this.handler_.clearWhatsNewEditionData(e.detail).then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getWhatsNewEditions().then(({whatsNewEditions}) => {
          this.whatsNewEditions_ = whatsNewEditions;
        });
      }
    });
  }

  protected onClearNtpPromoPreferencesClick_() {
    this.handler_.clearNtpPromoPreferences().then(({errorMessage}) => {
      this.featurePromoErrorMessage_ = errorMessage;
      if (errorMessage !== '') {
        this.$.errorMessageToast.show();
      } else {
        this.handler_.getNtpPromoPreferences().then(({ntpPromoPreferences}) => {
          this.ntpPromoPreferences_ = ntpPromoPreferences;
          this.requestUpdate();
        });
      }
    });
  }

  protected promoFilter_(promo: FeaturePromoDemoPageInfo) {
    return this.filter === '' ||
        promo.displayTitle.toLowerCase().includes(this.filter) ||
        promo.displayDescription.toLowerCase().includes(this.filter) ||
        promo.instructions.find(
            (instruction: string) =>
                instruction.toLowerCase().includes(this.filter)) ||
        promo.supportedPlatforms.find(
            (platform: string) => platform.toLowerCase().includes(this.filter));
  }

  protected whatsNewFilter_(item: (WhatsNewModuleDemoPageInfo|
                                   WhatsNewEditionDemoPageInfo)) {
    return this.filter === '' ||
        item.displayTitle.toLowerCase().includes(this.filter);
  }

  /**
   * Prevent clicks on sidebar items from navigating.
   */
  protected onLinkClick_(event: Event) {
    event.preventDefault();
  }

  protected onSelectorIronActivate_(event: CustomEvent<{selected: string}>) {
    this.$.menu.selected = event.detail.selected;
    const index = Number(event.detail.selected);
    if (index >= 0) {
      this.$.selector.removeAttribute('show-all');
      this.selectedTabIndex = index;
    } else {
      this.$.selector.setAttribute('show-all', 'true');
    }
  }

  protected onNarrowChanged_(e: CustomEvent<{value: boolean}>) {
    this.narrow_ = e.detail.value;
  }

  protected onSessionExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    this.sessionExpanded_ = e.detail.value;
  }

  protected onNtpPromoPreferencesExpandedChanged_(
      e: CustomEvent<{value: boolean}>) {
    this.ntpPromoPreferencesExpanded_ = e.detail.value;
  }

  // <if expr="not is_chromeos">
  protected onClearWhatsNewDataClick_() {
    if (!confirm(
            'Clear all What\'s New data?\n' +
            'This affects module order, edition use, and version history' +
            ' data.')) {
      return;
    }
    this.onClearWhatsNewData_();
  }

  protected onLaunchWhatsNewStagingClick_() {
    this.handler_.launchWhatsNewStaging();
  }

  protected onWhatsNewVersionOverrideClick_() {
    if (!this.$.whatsNewVersionOverride.validate()) {
      return;
    }
    const versionOverride: number =
        Number.parseInt(this.$.whatsNewVersionOverride.value);
    if (Number.isNaN(versionOverride)) {
      return;
    }
    this.handler_.updateWhatsNewVersionOverride(versionOverride);
    this.whatsNewVersionToRequest_ = versionOverride;
  }
  // </if>
}

declare global {
  interface HTMLElementTagNameMap {
    'user-education-internals': UserEducationInternalsElement;
  }
}

customElements.define(
    UserEducationInternalsElement.is, UserEducationInternalsElement);
