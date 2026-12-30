// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {AgentsElement} from './agents.js';

export function getHtml(this: AgentsElement) {
  return html`<!--_html_template_start_-->
<div class="sp-card">
  <sp-heading id="heading" @back-button-click="${this.onBackButtonClick_}"
      back-button-aria-label="$i18n{backButton}"
      back-button-title="$i18n{backButton}">
    <h2 slot="heading">$i18n{agentsSectionHeader}</h2>
  </sp-heading>
  <cr-button id="resetToDefaultButton" class="floating-button"
      @click="${this.onResetToDefaultClick_}"
      ?disabled="${this.resetToDefaultDisabled_}">
    <div id="resetToDefaultIcon" class="cr-icon" slot="prefix-icon"></div>
    $i18n{resetToDefaultButtonLabel}
  </cr-button>
</div>
<hr class="sp-cards-separator">
<div class="sp-card" id="agentsCard">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsPositionLabel">
      $i18n{agentsPositionLabel}
    </div>
    <cr-radio-group id="agentPositionGroup"
        aria-labelledby="agentsPositionLabel"
        .selected="${this.getAgentPositionName_()}"
        @selected-changed="${this.onAgentPositionSelectedChanged_}">
      <cr-radio-button name="left-of-omnibox"
          label="$i18n{agentsPositionLeftOfOmnibox}">
      </cr-radio-button>
      <cr-radio-button name="right-of-omnibox"
          label="$i18n{agentsPositionRightOfOmnibox}">
      </cr-radio-button>
      <cr-radio-button name="tab-strip" label="$i18n{agentsPositionTabStrip}">
      </cr-radio-button>
      ${this.agentFollowGlicSupported_ ? html`
        <cr-radio-button name="follow-glic"
            label="$i18n{agentsPositionFollowGlic}">
        </cr-radio-button>
      ` : ''}
    </cr-radio-group>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsLeftClickLabel">
      $i18n{agentsLeftClickLabel}
    </div>
    <cr-radio-group id="agentLeftClickGroup"
        aria-labelledby="agentsLeftClickLabel"
        .selected="${this.getAgentLeftClickName_()}"
        @selected-changed="${this.onAgentLeftClickSelectedChanged_}">
      <cr-radio-button name="open-flyout"
          label="$i18n{agentsLeftClickOpenFlyout}">
      </cr-radio-button>
      <cr-radio-button name="new-full-screen-chat"
          label="$i18n{agentsLeftClickNewChat}">
      </cr-radio-button>
      <cr-radio-button name="chat-about-current-tab"
          label="$i18n{agentsLeftClickChatAboutTab}">
      </cr-radio-button>
    </cr-radio-group>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsSidePanelPositionLabel">
      $i18n{agentsSidePanelPositionLabel}
    </div>
    <cr-radio-group id="agentSidePanelPositionGroup"
        aria-labelledby="agentsSidePanelPositionLabel"
        .selected="${this.getAgentSidePanelPositionName_()}"
        @selected-changed="${this.onAgentSidePanelPositionSelectedChanged_}">
      <cr-radio-button name="left" label="$i18n{agentsSidePanelLeft}">
      </cr-radio-button>
      <cr-radio-button name="right" label="$i18n{agentsSidePanelRight}">
      </cr-radio-button>
    </cr-radio-group>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsHoverLabel">
      $i18n{agentsHoverLabel}
    </div>
    <cr-radio-group id="agentHoverGroup" aria-labelledby="agentsHoverLabel"
        .selected="${this.getAgentHoverBehaviorName_()}"
        @selected-changed="${this.onAgentHoverBehaviorSelectedChanged_}">
      <cr-radio-button name="off" label="$i18n{agentsHoverOff}">
      </cr-radio-button>
      <cr-radio-button name="open-flyout-not-persistent"
          label="$i18n{agentsHoverNotPersistent}">
      </cr-radio-button>
      <cr-radio-button name="open-flyout-permanent"
          label="$i18n{agentsHoverPermanent}">
      </cr-radio-button>
    </cr-radio-group>
    <div id="agentHoverDelayRow" class="agents-slider-row"
        ?hidden="${!this.showAgentHoverDelay_()}">
      <div class="agents-slider-header">
        <span id="agentHoverDelayLabel">$i18n{agentsHoverDelayLabel}</span>
        <span id="agentHoverDelayValue">${this.getHoverDelayLabel_()}</span>
      </div>
      <cr-slider id="agentHoverDelaySlider"
          aria-labelledby="agentHoverDelayLabel"
          .ticks="${this.hoverDelayTicks_}"
          .value="${this.getHoverDelayTickIndex_()}"
          @cr-slider-value-changed="${
              this.onAgentHoverDelayCrSliderValueChanged_}"
          @dragging-changed="${this.onAgentHoverDelayDraggingChanged_}"
          @updating-from-key-changed="${
              this.onAgentHoverDelayUpdatingFromKeyChanged_}">
      </cr-slider>
      <div class="agents-slider-bounds" aria-hidden="true">
        <span>0s</span>
        <span>1s</span>
      </div>
    </div>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsTabIndicatorLabel">
      $i18n{agentsTabIndicatorLabel}
    </div>
    <cr-radio-group id="agentTabIndicatorGroup"
        aria-labelledby="agentsTabIndicatorLabel"
        .selected="${this.getAgentTabIndicatorStyleName_()}"
        @selected-changed="${this.onAgentTabIndicatorStyleSelectedChanged_}">
      <cr-radio-button name="right-of-tab"
          label="$i18n{agentsTabIndicatorRightOfTab}">
      </cr-radio-button>
      <cr-radio-button name="left-of-favicon"
          label="$i18n{agentsTabIndicatorLeftOfFavicon}">
      </cr-radio-button>
      <cr-radio-button name="around-favicon"
          label="$i18n{agentsTabIndicatorAroundFavicon}">
      </cr-radio-button>
      ${this.agentAroundTabSupported_ ? html`
        <cr-radio-button name="around-tab"
            label="$i18n{agentsTabIndicatorAroundTab}">
        </cr-radio-button>
      ` : ''}
    </cr-radio-group>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsFlyoutContentLabel">
      $i18n{agentsFlyoutContentLabel}
    </div>
    <cr-radio-group id="agentFlyoutContentGroup"
        aria-labelledby="agentsFlyoutContentLabel"
        .selected="${this.getAgentFlyoutContentName_()}"
        @selected-changed="${this.onAgentFlyoutContentSelectedChanged_}">
      <cr-radio-button name="chrome" label="$i18n{agentsFlyoutContentChrome}">
      </cr-radio-button>
      <cr-radio-button name="agent" label="$i18n{agentsFlyoutContentAgent}">
      </cr-radio-button>
    </cr-radio-group>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsNotificationCenterButtonLabel">
      $i18n{agentsNotificationCenterButtonLabel}
    </div>
    <cr-radio-group id="agentNotificationCenterButtonGroup"
        aria-labelledby="agentsNotificationCenterButtonLabel"
        .selected="${this.getShowNotificationCenterButtonName_()}"
        @selected-changed="${
            this.onShowNotificationCenterButtonSelectedChanged_}">
      <cr-radio-button name="off"
          label="$i18n{agentsNotificationCenterButtonOff}">
      </cr-radio-button>
      <cr-radio-button name="on"
          label="$i18n{agentsNotificationCenterButtonOn}">
      </cr-radio-button>
    </cr-radio-group>
  </div>
  <hr class="sp-hr">
  <div class="agents-group">
    <div class="agents-group-label" id="agentsActuationOverlayLabel">
      $i18n{agentsActuationOverlayLabel}
    </div>
    <cr-radio-group id="agentActuationOverlayGroup"
        aria-labelledby="agentsActuationOverlayLabel"
        .selected="${this.getShowActuationOverlayName_()}"
        @selected-changed="${this.onShowActuationOverlaySelectedChanged_}">
      <cr-radio-button name="off" label="$i18n{agentsActuationOverlayOff}">
      </cr-radio-button>
      <cr-radio-button name="on" label="$i18n{agentsActuationOverlayOn}">
      </cr-radio-button>
    </cr-radio-group>
  </div>
</div>
<!--_html_template_end_-->`;
}
