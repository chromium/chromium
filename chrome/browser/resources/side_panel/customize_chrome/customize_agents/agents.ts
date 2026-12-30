// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/shared/sp_heading.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
import 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
import 'chrome://resources/cr_elements/cr_slider/cr_slider.js';
import '/strings.m.js';

import type {SpHeadingElement} from 'chrome://customize-chrome-side-panel.top-chrome/shared/sp_heading.js';
import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrSliderElement, SliderTick} from 'chrome://resources/cr_elements/cr_slider/cr_slider.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AgentSettings, BrowserProxy} from '../customize_toolbar.mojom-webui.js';
import {AgentEntryPointPosition, AgentFlyoutContent, AgentHoverBehavior, AgentLeftClickAction, AgentSidePanelPosition, AgentTabIndicatorStyle, browserProxyFactory} from '../customize_toolbar.mojom-webui.js';

import {getCss} from './agents.css.js';
import {getHtml} from './agents.html.js';

const AgentsElementBase = I18nMixinLit(CrLitElement);

const HOVER_DELAY_STEP_MS = 100;
const HOVER_DELAY_TICKS: SliderTick[] = Array.from({length: 11}, (_, i) => {
  return {
    value: i * HOVER_DELAY_STEP_MS,
    label: `${(i / 10).toFixed(1)}s`,
    ariaValue: i / 10,
  };
});

const POSITION_NAME_TO_ENUM: Record<string, AgentEntryPointPosition> = {
  'left-of-omnibox': AgentEntryPointPosition.kLeftOfOmnibox,
  'right-of-omnibox': AgentEntryPointPosition.kRightOfOmnibox,
  'tab-strip': AgentEntryPointPosition.kTabStrip,
  'follow-glic': AgentEntryPointPosition.kFollowGlic,
};

const POSITION_ENUM_TO_NAME: Record<AgentEntryPointPosition, string> = {
  [AgentEntryPointPosition.kLeftOfOmnibox]: 'left-of-omnibox',
  [AgentEntryPointPosition.kRightOfOmnibox]: 'right-of-omnibox',
  [AgentEntryPointPosition.kTabStrip]: 'tab-strip',
  [AgentEntryPointPosition.kFollowGlic]: 'follow-glic',
};

const LEFT_CLICK_NAME_TO_ENUM: Record<string, AgentLeftClickAction> = {
  'open-flyout': AgentLeftClickAction.kOpenFlyout,
  'new-full-screen-chat': AgentLeftClickAction.kNewFullScreenChat,
  'chat-about-current-tab': AgentLeftClickAction.kChatAboutCurrentTab,
};

const LEFT_CLICK_ENUM_TO_NAME: Record<AgentLeftClickAction, string> = {
  [AgentLeftClickAction.kOpenFlyout]: 'open-flyout',
  [AgentLeftClickAction.kNewFullScreenChat]: 'new-full-screen-chat',
  [AgentLeftClickAction.kChatAboutCurrentTab]: 'chat-about-current-tab',
};

const SIDE_PANEL_POSITION_NAME_TO_ENUM:
    Record<string, AgentSidePanelPosition> = {
      'left': AgentSidePanelPosition.kLeft,
      'right': AgentSidePanelPosition.kRight,
    };

const SIDE_PANEL_POSITION_ENUM_TO_NAME:
    Record<AgentSidePanelPosition, string> = {
      [AgentSidePanelPosition.kLeft]: 'left',
      [AgentSidePanelPosition.kRight]: 'right',
    };

const HOVER_NAME_TO_ENUM: Record<string, AgentHoverBehavior> = {
  'off': AgentHoverBehavior.kOff,
  'open-flyout-not-persistent': AgentHoverBehavior.kOpenFlyoutNotPersistent,
  'open-flyout-permanent': AgentHoverBehavior.kOpenFlyoutPermanent,
};

const HOVER_ENUM_TO_NAME: Record<AgentHoverBehavior, string> = {
  [AgentHoverBehavior.kOff]: 'off',
  [AgentHoverBehavior.kOpenFlyoutNotPersistent]: 'open-flyout-not-persistent',
  [AgentHoverBehavior.kOpenFlyoutPermanent]: 'open-flyout-permanent',
};

const TAB_INDICATOR_NAME_TO_ENUM: Record<string, AgentTabIndicatorStyle> = {
  'right-of-tab': AgentTabIndicatorStyle.kRightOfTab,
  'left-of-favicon': AgentTabIndicatorStyle.kLeftOfFavicon,
  'around-favicon': AgentTabIndicatorStyle.kAroundFavicon,
  'around-tab': AgentTabIndicatorStyle.kAroundTab,
};

const TAB_INDICATOR_ENUM_TO_NAME: Record<AgentTabIndicatorStyle, string> = {
  [AgentTabIndicatorStyle.kRightOfTab]: 'right-of-tab',
  [AgentTabIndicatorStyle.kLeftOfFavicon]: 'left-of-favicon',
  [AgentTabIndicatorStyle.kAroundFavicon]: 'around-favicon',
  [AgentTabIndicatorStyle.kAroundTab]: 'around-tab',
};

const FLYOUT_CONTENT_NAME_TO_ENUM: Record<string, AgentFlyoutContent> = {
  'chrome': AgentFlyoutContent.kChrome,
  'agent': AgentFlyoutContent.kAgent,
};

const FLYOUT_CONTENT_ENUM_TO_NAME: Record<AgentFlyoutContent, string> = {
  [AgentFlyoutContent.kChrome]: 'chrome',
  [AgentFlyoutContent.kAgent]: 'agent',
};

export interface AgentsElement {
  $: {
    heading: SpHeadingElement,
    agentsCard: HTMLElement,
  };
}

export class AgentsElement extends AgentsElementBase {
  static get is() {
    return 'customize-chrome-agents';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      resetToDefaultDisabled_: {type: Boolean},
      agentEntryPointPosition_: {type: Number},
      agentFollowGlicSupported_: {type: Boolean},
      agentLeftClickAction_: {type: Number},
      agentSidePanelPosition_: {type: Number},
      agentHoverBehavior_: {type: Number},
      agentHoverDelayMs_: {type: Number},
      agentTabIndicatorStyle_: {type: Number},
      agentAroundTabSupported_: {type: Boolean},
      agentFlyoutContent_: {type: Number},
      showNotificationCenterButton_: {type: Boolean},
      showActuationOverlay_: {type: Boolean},
    };
  }

  protected readonly hoverDelayTicks_: SliderTick[] = HOVER_DELAY_TICKS;
  private apiProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private listenerIds_: number[] = [];
  private hasReceivedAgentSettingsPush_: boolean = false;
  private pendingHoverDelayMs_: number|null = null;

  protected accessor resetToDefaultDisabled_: boolean = true;
  private accessor agentEntryPointPosition_: AgentEntryPointPosition =
      AgentEntryPointPosition.kRightOfOmnibox;
  protected accessor agentFollowGlicSupported_: boolean = false;
  private accessor agentLeftClickAction_: AgentLeftClickAction =
      AgentLeftClickAction.kOpenFlyout;
  private accessor agentSidePanelPosition_: AgentSidePanelPosition =
      AgentSidePanelPosition.kLeft;
  private accessor agentHoverBehavior_: AgentHoverBehavior =
      AgentHoverBehavior.kOff;
  private accessor agentHoverDelayMs_: number = 300;
  private accessor agentTabIndicatorStyle_: AgentTabIndicatorStyle =
      AgentTabIndicatorStyle.kRightOfTab;
  protected accessor agentAroundTabSupported_: boolean = false;
  private accessor agentFlyoutContent_: AgentFlyoutContent =
      AgentFlyoutContent.kChrome;
  private accessor showNotificationCenterButton_: boolean = false;
  private accessor showActuationOverlay_: boolean = true;

  constructor() {
    super();
    this.apiProxy_.handler.getAgentSettings().then(({settings}) => {
      if (!this.hasReceivedAgentSettingsPush_) {
        this.applyAgentSettings_(settings);
      }
    });
    this.updateResetToDefaultDisabled_();
  }

  override connectedCallback() {
    super.connectedCallback();

    this.listenerIds_ = [
      this.apiProxy_.callbackRouter.setAgentSettings.addListener(
          this.setAgentSettings_.bind(this)),
    ];
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.listenerIds_.forEach(
        id => this.apiProxy_.callbackRouter.removeListener(id));
    this.listenerIds_ = [];
  }

  focusOnBackButton() {
    this.$.heading.getBackButton().focus();
  }

  protected onBackButtonClick_() {
    this.fire('back-click');
  }

  protected onResetToDefaultClick_() {
    this.apiProxy_.handler.resetAgentSettingsToDefault();
    const announcer = getAnnouncerInstance();
    announcer.announce(this.i18n('agentsResetToDefaultAnnouncement'));
  }

  protected getAgentPositionName_(): string {
    return POSITION_ENUM_TO_NAME[this.agentEntryPointPosition_];
  }

  protected getAgentLeftClickName_(): string {
    return LEFT_CLICK_ENUM_TO_NAME[this.agentLeftClickAction_];
  }

  protected getAgentSidePanelPositionName_(): string {
    return SIDE_PANEL_POSITION_ENUM_TO_NAME[this.agentSidePanelPosition_];
  }

  protected getAgentHoverBehaviorName_(): string {
    return HOVER_ENUM_TO_NAME[this.agentHoverBehavior_];
  }

  protected getAgentTabIndicatorStyleName_(): string {
    if (!this.agentAroundTabSupported_ &&
        this.agentTabIndicatorStyle_ === AgentTabIndicatorStyle.kAroundTab) {
      return TAB_INDICATOR_ENUM_TO_NAME[AgentTabIndicatorStyle.kRightOfTab];
    }
    return TAB_INDICATOR_ENUM_TO_NAME[this.agentTabIndicatorStyle_];
  }

  protected getAgentFlyoutContentName_(): string {
    return FLYOUT_CONTENT_ENUM_TO_NAME[this.agentFlyoutContent_];
  }

  protected getShowNotificationCenterButtonName_(): string {
    return this.showNotificationCenterButton_ ? 'on' : 'off';
  }

  protected getShowActuationOverlayName_(): string {
    return this.showActuationOverlay_ ? 'on' : 'off';
  }

  protected showAgentHoverDelay_(): boolean {
    return this.agentHoverBehavior_ !== AgentHoverBehavior.kOff;
  }

  protected getHoverDelayTickIndex_(): number {
    return Math.min(
        this.hoverDelayTicks_.length - 1,
        Math.max(0, Math.round(this.agentHoverDelayMs_ / HOVER_DELAY_STEP_MS)));
  }

  protected getHoverDelayLabel_(): string {
    return this.hoverDelayTicks_[this.getHoverDelayTickIndex_()]!.label;
  }

  protected onAgentPositionSelectedChanged_(e: CustomEvent<{value: string}>) {
    const position = POSITION_NAME_TO_ENUM[e.detail.value];
    if (position === undefined || position === this.agentEntryPointPosition_) {
      return;
    }
    this.agentEntryPointPosition_ = position;
    this.apiProxy_.handler.setAgentEntryPointPosition(position);
  }

  protected onAgentLeftClickSelectedChanged_(e: CustomEvent<{value: string}>) {
    const action = LEFT_CLICK_NAME_TO_ENUM[e.detail.value];
    if (action === undefined || action === this.agentLeftClickAction_) {
      return;
    }
    this.agentLeftClickAction_ = action;
    this.apiProxy_.handler.setAgentLeftClickAction(action);
  }

  protected onAgentSidePanelPositionSelectedChanged_(
      e: CustomEvent<{value: string}>) {
    const position = SIDE_PANEL_POSITION_NAME_TO_ENUM[e.detail.value];
    if (position === undefined || position === this.agentSidePanelPosition_) {
      return;
    }
    this.agentSidePanelPosition_ = position;
    this.apiProxy_.handler.setAgentSidePanelPosition(position);
  }

  protected onAgentHoverBehaviorSelectedChanged_(
      e: CustomEvent<{value: string}>) {
    const behavior = HOVER_NAME_TO_ENUM[e.detail.value];
    if (behavior === undefined || behavior === this.agentHoverBehavior_) {
      return;
    }
    this.agentHoverBehavior_ = behavior;
    this.apiProxy_.handler.setAgentHoverBehavior(behavior);
  }

  protected onAgentTabIndicatorStyleSelectedChanged_(
      e: CustomEvent<{value: string}>) {
    const style = TAB_INDICATOR_NAME_TO_ENUM[e.detail.value];
    if (style === undefined || style === this.agentTabIndicatorStyle_) {
      return;
    }
    this.agentTabIndicatorStyle_ = style;
    this.apiProxy_.handler.setAgentTabIndicatorStyle(style);
  }

  protected onAgentFlyoutContentSelectedChanged_(
      e: CustomEvent<{value: string}>) {
    const content = FLYOUT_CONTENT_NAME_TO_ENUM[e.detail.value];
    if (content === undefined || content === this.agentFlyoutContent_) {
      return;
    }
    this.agentFlyoutContent_ = content;
    this.apiProxy_.handler.setAgentFlyoutContent(content);
  }

  protected onShowNotificationCenterButtonSelectedChanged_(
      e: CustomEvent<{value: string}>) {
    if (e.detail.value !== 'on' && e.detail.value !== 'off') {
      return;
    }
    const show = e.detail.value === 'on';
    if (show === this.showNotificationCenterButton_) {
      return;
    }
    this.showNotificationCenterButton_ = show;
    this.apiProxy_.handler.setAgentShowNotificationCenterButton(show);
  }

  protected onShowActuationOverlaySelectedChanged_(
      e: CustomEvent<{value: string}>) {
    if (e.detail.value !== 'on' && e.detail.value !== 'off') {
      return;
    }
    const show = e.detail.value === 'on';
    if (show === this.showActuationOverlay_) {
      return;
    }
    this.showActuationOverlay_ = show;
    this.apiProxy_.handler.setAgentShowActuationOverlay(show);
  }

  protected onAgentHoverDelayCrSliderValueChanged_(e: Event) {
    const slider = e.target as CrSliderElement;
    const tick = this.hoverDelayTicks_[slider.value];
    if (!tick || tick.value === this.agentHoverDelayMs_) {
      return;
    }
    this.pendingHoverDelayMs_ = null;
    this.agentHoverDelayMs_ = tick.value;
    this.apiProxy_.handler.setAgentHoverDelay(
        {microseconds: BigInt(tick.value) * 1000n});
  }

  protected onAgentHoverDelayDraggingChanged_(e: Event) {
    this.maybeApplyPendingHoverDelay_(e.target as CrSliderElement);
  }

  protected onAgentHoverDelayUpdatingFromKeyChanged_(e: Event) {
    this.maybeApplyPendingHoverDelay_(e.target as CrSliderElement);
  }

  private maybeApplyPendingHoverDelay_(slider: CrSliderElement) {
    if (this.pendingHoverDelayMs_ !== null && !slider.dragging &&
        !slider.updatingFromKey) {
      this.agentHoverDelayMs_ = this.pendingHoverDelayMs_;
      this.pendingHoverDelayMs_ = null;
    }
  }

  private applyAgentSettings_(settings: AgentSettings) {
    this.agentEntryPointPosition_ = settings.entryPointPosition;
    this.agentFollowGlicSupported_ = settings.followGlicPositionSupported;
    this.agentLeftClickAction_ = settings.leftClickAction;
    this.agentSidePanelPosition_ = settings.sidePanelPosition;
    this.agentHoverBehavior_ = settings.hoverBehavior;
    this.agentTabIndicatorStyle_ = settings.tabIndicatorStyle;
    this.agentAroundTabSupported_ = settings.aroundTabIndicatorSupported;
    this.agentFlyoutContent_ = settings.flyoutContent;
    this.showNotificationCenterButton_ = settings.showNotificationCenterButton;
    this.showActuationOverlay_ = settings.showActuationOverlay;
    const incomingDelayMs = Number(settings.hoverDelay.microseconds / 1000n);
    const slider = this.shadowRoot.querySelector<CrSliderElement>(
        '#agentHoverDelaySlider');
    if (this.showAgentHoverDelay_() && slider &&
        (slider.dragging || slider.updatingFromKey)) {
      this.pendingHoverDelayMs_ = incomingDelayMs;
    } else {
      this.agentHoverDelayMs_ = incomingDelayMs;
      this.pendingHoverDelayMs_ = null;
    }
  }

  private setAgentSettings_(settings: AgentSettings) {
    this.hasReceivedAgentSettingsPush_ = true;
    this.applyAgentSettings_(settings);
    this.updateResetToDefaultDisabled_();
  }

  private updateResetToDefaultDisabled_() {
    this.apiProxy_.handler.getIsAgentsCustomized().then(({customized}) => {
      this.resetToDefaultDisabled_ = !customized;
    });
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'customize-chrome-agents': AgentsElement;
  }
}

customElements.define(AgentsElement.is, AgentsElement);
