// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {InvocationSource} from '../glic_enums.mojom-webui.js';
import {GlicFeature} from '../glic_provider_feature.mojom-webui.js';

import type {GlicInternalsAppElement} from './glic_internals_app.js';

export function getHtml(this: GlicInternalsAppElement) {
  return html`<!--_html_template_start_-->
<div>
  <div class="header-bar">
    <cr-tabs id="tabs" .tabNames="${this.tabNames_}"
        .selected="${this.selectedTabIndex_}"
        @selected-changed="${this.onSelectedTabIndexSelectedChanged_}"
        @click="${this.onTabsClick_}">
    </cr-tabs>
    <div class="action-bar">
      <cr-button id="copyDiagnosticsButton" class="action-button"
          @click="${this.onCopyDiagnosticsClick_}">
        ${this.copyButtonText_}
      </cr-button>
      <cr-button id="refreshButton" class="tonal-button"
          @click="${this.onRefreshClick_}">
        Refresh
      </cr-button>
    </div>
  </div>
  <div id="general-contents" class="tab-contents"
      ?hidden="${this.selectedTabIndex_ !== 0}">

    ${this.data_?.enablement ? html`
      <div id="general.status"
          class="status-banner ${
                   this.computeOverallStatus_().enabled ? 'status-ok' :
                                                          'status-blocked'}">
        <div class="status-banner-header">
          <div class="status-banner-title">
            <span
                class="badge ${this.computeOverallStatus_().enabled ?
                    'badge-success' :
                    'badge-error'}">
              ${this.computeOverallStatus_().enabled ? 'Eligible & Enabled' :
                                                     'Blocked / Ineligible'}
            </span>
            <a class="section-link" href="#general.status"
                @click="${this.onSectionLinkClick_}">
              Glic Status
            </a>
          </div>
          <div class="status-banner-chips">
            ${this.data_ ? html`
              <span class="badge badge-neutral">
                Provider: ${this.getProviderName_()}
              </span>
            ` : ''}
            ${this.data_?.debugInfo ? html`
              <span class="badge badge-neutral">
                ${this.getPlatformString_(this.data_.debugInfo.platform)}
              </span>
              <span class="badge badge-neutral">
                ${this.getFormFactorString_(this.data_.debugInfo.formFactor)}
              </span>
            ` : ''}
            ${this.data_?.tieredRolloutInfo &&
                    this.data_.enablement.geminiAccountEligibilityChecked ?
                html`
              <span class="badge badge-neutral">
                Tier: ${
                    this.data_.tieredRolloutInfo.aiSubscriptionTier ?? 'N/A'}
              </span>
              ${this.data_.tieredRolloutInfo.subscriptionBenefits.length > 0 ?
                  html`
                <span class="badge badge-neutral">
                  Benefits: ${
                      this.data_.tieredRolloutInfo.subscriptionBenefits.join(
                          ', ')}
                </span>
              ` : ''}
            ` : ''}
          </div>
        </div>
        ${!this.computeOverallStatus_().enabled &&
                this.computeOverallStatus_().reason ?
            html`
          <div class="status-banner-reason">
            <strong>Blocking reason:</strong> ${this.computeOverallStatus_().reason}
          </div>
        ` : ''}
      </div>
    ` : ''}

    <div id="general.enablement" class="card">
      <div class="card-header">
        <a class="section-link" href="#general.enablement"
            @click="${this.onSectionLinkClick_}">
          Enablement State
        </a>
      </div>
      ${this.data_?.enablement ? html`
        <table>
          <thead>
            <tr>
              <th class="status-col">Status</th>
              <th>Property</th>
            </tr>
          </thead>
          <tbody>
            ${this.getTableData_().map(item => html`
              <tr>
                <td class="status-cell-left">
                  ${item.skipped ? html`
                    <span class="badge badge-neutral">Skipped</span>
                  ` : html`
                    <span
                        class="badge ${
                            item.value ? 'badge-success' : 'badge-error'}">
                      ${item.value ? 'Passed' : 'Blocked'}
                    </span>
                  `}
                </td>
                <td class="property-name">${item.label}</td>
              </tr>
            `)}
          </tbody>
        </table>
      ` : html`
        <div style="padding: 16px;">Loading...</div>
      `}
    </div>

    <div id="general.subfeatures" class="card">
      <div class="card-header">
        <a class="section-link" href="#general.subfeatures"
            @click="${this.onSectionLinkClick_}">
          Sub-features & Actuation
        </a>
      </div>
      ${this.data_?.enablement ? html`
        <table>
          <thead>
            <tr>
              <th class="status-col">State</th>
              <th>Feature</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <td class="status-cell-left">
                ${this.supportsFeature_(GlicFeature.kLive) ? html`
                  <span
                      class="badge ${this.data_.enablement.liveAllowed ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.enablement.liveAllowed ? 'Allowed' :
                                                        'Disallowed'}
                  </span>
                ` : html`
                  <span class="badge badge-neutral">Not supported</span>
                `}
              </td>
              <td class="property-name">Account is eligible for Live</td>
            </tr>
            <tr>
              <td class="status-cell-left">
                ${this.supportsFeature_(GlicFeature.kShareImage) ? html`
                  <span
                      class="badge ${this.data_.enablement.shareImageAllowed ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.enablement.shareImageAllowed ? 'Allowed' :
                                                              'Disallowed'}
                  </span>
                ` : html`
                  <span class="badge badge-neutral">Not supported</span>
                `}
              </td>
              <td class="property-name">
                'Create Image with Gemini' Eligibility
              </td>
            </tr>
            <tr>
              <td class="status-cell-left">
                <span
                    class="badge ${this.getActuationEligibilityBadgeClass_(
                        this.data_.enablement.actuationEligibility)}">
                  ${this.getActuationEligibilityString_(
                      this.data_.enablement.actuationEligibility)}
                </span>
              </td>
              <td class="property-name">Actuation Eligibility</td>
            </tr>
            <tr>
              <td class="status-cell-left">
                <span
                    class="badge ${this.getActuationEligibilityBadgeClass_(
                        this.data_.enablement.glicApiActuationEligibility)}">
                  ${this.getActuationEligibilityString_(
                      this.data_.enablement.glicApiActuationEligibility)}
                </span>
              </td>
              <td class="property-name">Glic API Actuation Eligibility</td>
            </tr>
            <tr>
              <td class="status-cell-left">
                <span class="badge badge-neutral">
                  ${this.supportsFeature_(
                      GlicFeature.kExperimentalTriggering) ?
                      this.getExperimentalTriggeringStateString_(
                          this.data_.enablement
                              .glicExperimentalTriggeringState) :
                      'Not supported'}
                </span>
              </td>
              <td class="property-name">Experimental Triggering State</td>
            </tr>
          </tbody>
        </table>
      ` : html`
        <div style="padding: 16px;">Loading...</div>
      `}
    </div>

    <div id="general.rollout" class="card">
      <div class="card-header">
        <a class="section-link" href="#general.rollout"
            @click="${this.onSectionLinkClick_}">
          Rollout / User Tier & Benefits
        </a>
      </div>
      ${this.data_ && !this.data_.enablement.geminiAccountEligibilityChecked ?
          html`
        <div style="padding: 16px;">
          Not applicable: the provider doesn't use the Gemini account
          eligibility checks.
        </div>
      ` : html`
        ${this.data_?.tieredRolloutInfo ? html`
          <table>
            <thead>
              <tr>
                <th class="status-col">State / Value</th>
                <th>Property</th>
              </tr>
            </thead>
            <tbody>
              <tr>
                <td class="status-cell-left">
                  <span
                      class="badge ${
                          this.data_.tieredRolloutInfo.isEligibleOverall ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.tieredRolloutInfo.isEligibleOverall ?
                        'Eligible' :
                        'Ineligible'}
                  </span>
                </td>
                <td class="property-name">Is Eligible Overall (C++)</td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <span
                      class="badge ${this.data_.tieredRolloutInfo
                                   .isEligibleForTieredRolloutV1 ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.tieredRolloutInfo
                            .isEligibleForTieredRolloutV1 ?
                        'Eligible' :
                        'Ineligible'}
                  </span>
                </td>
                <td class="property-name">
                  Is Eligible for Tiered Rollout V1 (C++)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <span
                      class="badge ${this.data_.tieredRolloutInfo
                                   .isEligibleForTieredRolloutV2 ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.tieredRolloutInfo
                            .isEligibleForTieredRolloutV2 ?
                        'Eligible' :
                        'Ineligible'}
                  </span>
                </td>
                <td class="property-name">
                  Is Eligible for Tiered Rollout V2 (C++)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <span
                      class="badge ${this.data_.tieredRolloutInfo
                                   .isEligibleForBenefitBasedRollout ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.tieredRolloutInfo
                            .isEligibleForBenefitBasedRollout ?
                        'Eligible' :
                        'Ineligible'}
                  </span>
                </td>
                <td class="property-name">
                  Is Eligible for Benefit-Based Rollout (C++)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <span
                      class="badge ${this.data_.tieredRolloutInfo
                                   .glicRolloutEligibilityPref ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.tieredRolloutInfo.glicRolloutEligibilityPref ?
                        'Enabled' :
                        'Disabled'}
                  </span>
                </td>
                <td class="property-name">
                  Rollout Eligibility Pref (kGlicRolloutEligibility)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  ${this.data_.tieredRolloutInfo.aiSubscriptionTier === null ?
                      html`
                    <span class="badge badge-neutral">N/A</span>
                  ` : html`
                    <span class="badge badge-neutral">
                      Tier ${this.data_.tieredRolloutInfo.aiSubscriptionTier}
                    </span>
                  `}
                </td>
                <td class="property-name">AI Subscription Tier</td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <span class="badge badge-neutral">
                    ${this.data_.tieredRolloutInfo.preferenceSyncStatus}
                  </span>
                </td>
                <td class="property-name">
                  Preference Sync Status (Server Fetch)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <code>
                    ${this.data_.tieredRolloutInfo
                            .tieredRolloutV2EligibleTiers ||
                        'None'}
                  </code>
                </td>
                <td class="property-name">
                  Eligible Tiers for V2 Rollout (Param)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <span
                      class="badge ${
                          this.data_.debugInfo
                              ?.glicSubscriptionBenefitsEligibilityFeatureEnabled ?
                          'badge-success' :
                          'badge-error'}">
                    ${this.data_.debugInfo
                            ?.glicSubscriptionBenefitsEligibilityFeatureEnabled ?
                        'Enabled' :
                        'Disabled'}
                  </span>
                </td>
                <td class="property-name">
                  Subscription Benefits Eligibility Flag (kGlicSubscriptionBenefitsEligibility)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <code>
                    ${this.data_.tieredRolloutInfo.subscriptionBenefits.join(
                        ', ') ||
                        'None'}
                  </code>
                </td>
                <td class="property-name">
                  Subscription Benefits (sync.subscription_benefits)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <code>
                    ${this.data_.tieredRolloutInfo.eligibleBenefits || 'None'}
                  </code>
                </td>
                <td class="property-name">
                  Eligible Benefits for Glic (Param)
                </td>
              </tr>
              <tr>
                <td class="status-cell-left">
                  <code>
                    ${this.data_.tieredRolloutInfo.actorEligibleBenefits ||
                        'None'}
                  </code>
                </td>
                <td class="property-name">
                  Eligible Benefits for Autobrowse (Param)
                </td>
              </tr>
            </tbody>
          </table>
        ` : html`
          <div style="padding: 16px;">Loading...</div>
        `}
      `}
    </div>

    <div id="general.config" class="card">
      <div class="card-header">
        <a class="section-link" href="#general.config"
            @click="${this.onSectionLinkClick_}">
          Configuration
        </a>
      </div>
      ${this.data_?.config ? html`
        <table>
          <thead>
            <tr>
              <th style="width: 130px;">Name</th>
              <th>Value</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <td style="font-weight: 500;">Guest URL</td>
              <td>
                <code>${this.data_.config.guestUrl}</code>
              </td>
            </tr>
            <tr>
              <td style="font-weight: 500;">Active Guest URL Preset</td>
              <td>
                ${!this.supportsGuestUrlPresets_() ? html`
                  <code>Not supported</code>
                ` : html`
                  <code>${this.getActiveGuestUrlPresetLabel_()}</code>
                  ${this.getActiveGuestUrlPresetStatusNote_() ? html`
                    <span>${this.getActiveGuestUrlPresetStatusNote_()}</span>
                  ` : ''}
                `}
              </td>
            </tr>
            <tr>
              <td style="font-weight: 500;">UI Language Override</td>
              <td>
                <code>
                  ${this.data_.config.uiLocaleOverride ||
                      'None (Chrome UI language)'}
                </code>
                ${this.getOverridingGuestUrlHl_() ? html`
                  <span>
                    (${
                        this.data_.config.uiLocaleOverride ? 'ignored; ' : ''
                    }Guest URL sets
                    <code>${'hl=' + this.getOverridingGuestUrlHl_()}</code>)
                  </span>
                ` : ''}
              </td>
            </tr>
          </tbody>
        </table>
      ` : html`
        <div style="padding: 16px;">Loading...</div>
      `}
    </div>

    <div id="general.glicui" class="card">
      <div class="card-header">
        <a class="section-link" href="#general.glicui"
            @click="${this.onSectionLinkClick_}">
          Glic UI / Client Debug Information
        </a>
      </div>
      <div class="warning-banner">
        <span>&#x26a0;&#xfe0f;</span>
        <span>
          These settings are not dynamically observed. Click Refresh to get the latest settings.
        </span>
      </div>
      ${this.data_?.debugInfo ? html`
        <table>
          <thead>
            <tr>
              <th class="status-col">Value</th>
              <th>Setting / Flag</th>
            </tr>
          </thead>
          <tbody>
            ${this.getDebugSettingsData_().map(item => html`
              <tr>
                <td class="status-cell-left">
                  ${typeof item.value === 'boolean' ? html`
                    <span
                        class="badge ${
                            item.value ? 'badge-success' : 'badge-error'}">
                      ${item.value ? 'Enabled' : 'Disabled'}
                    </span>
                  ` : html`
                    <span class="badge badge-neutral">${item.value}</span>
                  `}
                </td>
                <td class="property-name">${item.label}</td>
              </tr>
            `)}
          </tbody>
        </table>
      ` : html`
        <div style="padding: 16px;">Loading...</div>
      `}
    </div>
  </div>

  <!-- ================= DEBUG CONTROLS TAB ================= -->
  <div id="debug-controls-contents" class="tab-contents"
      ?hidden="${this.selectedTabIndex_ !== 1}">
    <h2 id="debug.panel">
      <a class="section-link" href="#debug.panel"
          @click="${this.onSectionLinkClick_}">
        Panel
      </a>
    </h2>
    <div class="presets-container">
      <div style="display: flex; gap: 16px; align-items: center;">
        <label>
          <input type="checkbox" .checked="${!!this.data_?.showErrorAllowed}"
              @change="${this.onShowErrorAllowedChange}">
          Allow Showing Errors
        </label>
      </div>
      <label id="debug.language" for="uiLocaleInput">
        Glic UI Language
        <code>(hl)</code>
      </label>
      <div class="language-controls">
        <div class="language-row">
          <div class="ui-locale-combobox">
            <input id="uiLocaleInput" type="text" role="combobox"
                autocomplete="off" aria-autocomplete="list"
                aria-expanded="${this.uiLocaleDropdownOpen_}"
                aria-controls="uiLocaleListbox"
                aria-activedescendant="${this.getActiveUiLocaleOptionId_()}"
                placeholder="${this.getDefaultUiLocaleLabel_()}"
                .value="${this.uiLocaleQuery_}"
                @focus="${this.onUiLocaleInputFocus_}"
                @click="${this.onUiLocaleInputClick_}"
                @blur="${this.onUiLocaleInputBlur_}"
                @input="${this.onUiLocaleInput_}"
                @keydown="${this.onUiLocaleKeydown_}">
            <button id="uiLocaleToggleButton" class="ui-locale-toggle"
                type="button" tabindex="-1"
                aria-label="Toggle UI language options"
                aria-expanded="${this.uiLocaleDropdownOpen_}"
                aria-controls="uiLocaleListbox"
                @mousedown="${this.onUiLocaleToggleMousedown_}"
                @click="${this.onUiLocaleToggleClick_}">
              &#x25be;
            </button>
            ${this.uiLocaleDropdownOpen_ ? html`
              <div id="uiLocaleListbox" class="ui-locale-listbox" role="listbox"
                  aria-labelledby="debug.language">
                ${this.getFilteredUiLocaleOptions_().map(
                    (item, index) => html`
                  <div id="uiLocaleOption-${index}"
                      class="ui-locale-option ${
                          index === this.uiLocaleActiveIndex_ ? 'active' : ''}"
                      role="option" aria-selected="${
                          this.isUiLocaleOptionSelected_(item.code)}"
                      data-code="${item.code}"
                      @mousedown="${this.onUiLocaleOptionMousedown_}"
                      @click="${this.onUiLocaleOptionClick_}">
                    ${item.display}
                  </div>
                `)}
              </div>
            ` : ''}
          </div>
          ${this.isUiLocaleInputDirty_() ? html`
            <cr-button id="applyUiLocaleButton"
                @click="${this.onApplyUiLocaleClick_}">
              Apply
            </cr-button>
          ` : ''}
          ${this.hasUiLocaleOverride_() ? html`
            <cr-button id="resetUiLocaleButton"
                @click="${this.onResetUiLocaleClick_}">
              Reset to Default
            </cr-button>
          ` : ''}
        </div>
        ${this.uiLocaleError_ ? html`
          <div id="uiLocaleErrorMsg" class="error-msg">
            Invalid BCP-47 locale code (enter a code like "hi", "es-419",
            or "zh-TW", not a URL).
          </div>
        ` : ''}
        ${this.getOverridingGuestUrlHl_() ? html`
          <div id="uiLocaleIgnoredBanner"
              class="warning-banner language-warning-banner">
            <span>&#x26a0;&#xfe0f;</span>
            <span>
              Glic UI Language already overridden in guest URL
              <code>(${'hl=' + this.getOverridingGuestUrlHl_()})</code>.
            </span>
          </div>
        ` : ''}
        ${!this.getOverridingGuestUrlHl_() && this.uiLocaleReloadWarningShown_ ?
            html`
          <div id="uiLocaleReloadBanner"
              class="warning-banner language-warning-banner">
            <span>&#x26a0;&#xfe0f;</span>
            <span>
              Reload any existing conversations for it to take effect.
            </span>
            <button id="dismissUiLocaleReloadButton"
                class="banner-dismiss-button" type="button"
                aria-label="Dismiss reload warning"
                @click="${this.onDismissUiLocaleReloadClick_}">
              &#x2715;
            </button>
          </div>
        ` : ''}
      </div>
    </div>
    <h2 id="debug.invoke">
      <a class="section-link" href="#debug.invoke"
          @click="${this.onSectionLinkClick_}">
        Invoke
      </a>
    </h2>
    <div class="presets-container">
      <label for="invokePromptInput0">
        ${this.invokePrompts_.length > 1 ? 'Prompts' : 'Prompt'}
      </label>
      <div class="prompts-container">
        ${this.invokePrompts_.map((item, index) => html`
          <div class="prompt-row">
            <input id="invokePromptInput${index}" class="prompt-input"
                .value="${item}" data-index="${index}"
                aria-label="Prompt ${index + 1}"
                ?disabled="${!this.supportsClientInvoke_()}"
                @input="${this.onInvokePromptInput_}">
            ${this.invokePrompts_.length > 1 ? html`
              <cr-button class="remove-prompt-button" data-index="${index}"
                  aria-label="Remove prompt ${index + 1}"
                  ?disabled="${!this.supportsClientInvoke_()}"
                  @click="${this.onRemovePromptClick_}">
                x
              </cr-button>
            ` : html``}
          </div>
        `)}
        <cr-button id="addPromptButton" aria-label="Add prompt"
            ?disabled="${!this.supportsClientInvoke_()}"
            @click="${this.onAddPromptClick_}">
          +
        </cr-button>
      </div>
      <label for="invokeTimeoutInput">Timeout Override (ms)</label>
      <input id="invokeTimeoutInput" type="number"
          .value="${this.invokeTimeoutMs_}"
          @input="${this.onInvokeTimeoutMsInput_}">
      <div
          style="display: flex; flex-wrap: wrap; gap: 16px;
             align-items: center;">
        <label style="flex: 1 1 calc(50% - 8px);">
          <input id="invokeAutoSubmitCheckbox" type="checkbox"
              .checked="${this.autoSubmits_()}"
              ?disabled="${!this.supportsClientInvoke_()}"
              @change="${this.onInvokeAutoSubmitChange_}">
          Auto Submit
        </label>
        <label style="flex: 1 1 calc(50% - 8px);">
          <input type="checkbox" .checked="${this.invokeWaitForPanelOpen_}"
              @change="${this.onInvokeWaitForPanelOpenChange_}">
          Wait for Panel Open
        </label>
        <label style="flex: 1 1 calc(50% - 8px);">
          <input type="checkbox" .checked="${this.invokeFocusOnShow_}"
              @change="${this.onInvokeFocusOnShowChange_}">
          Focus Panel on Show
        </label>
        <label style="flex: 1 1 calc(50% - 8px);">
          <input id="invokeTakeScreenshotCheckbox" type="checkbox"
              .checked="${this.takesScreenshot_()}"
              ?disabled="${!this.supportsFeature_(
                  GlicFeature.kExperimentalTriggeringScreenshot)}"
              @change="${this.onInvokeTakeScreenshotChange_}">
          Test Take Screenshot
        </label>
        <label style="flex: 1 1 calc(50% - 8px);">
          <input type="checkbox" .checked="${this.invokeSupersedeIfInProgress_}"
              @change="${this.onInvokeSupersedeIfInProgressChange_}">
          Supersede if In Progress
        </label>
      </div>
      ${this.takesScreenshot_() ? html`
        <div
            style="display: flex; flex-direction: column; gap: 8px;
               margin: 8px 0;">
          <label for="invokePublicKeyInput">
            Public Key (Base64 - optional)
          </label>
          <input id="invokePublicKeyInput" type="text"
              .value="${this.invokePublicKey_}"
              @input="${this.onInvokePublicKeyInput_}">
          <label for="invokeAuthSecretInput">Auth Secret (optional)</label>
          <input id="invokeAuthSecretInput" type="text"
              .value="${this.invokeAuthSecret_}"
              @input="${this.onInvokeAuthSecretInput_}">
        </div>
      ` : html``}
      <div style="display: flex; gap: 16px; align-items: center;">
        ${this.autoSubmits_() ? html`
          <label style="flex: 1;">
            <input type="checkbox" .checked="${this.invokeShowPanel_}"
                @change="${this.onInvokeShowPanelChange_}">
            Show Panel
          </label>
        ` : html``}
      </div>
      <label for="invokeInvocationSourceSelect">Invocation Source</label>
      <select id="invokeInvocationSourceSelect"
          .value="${this.invokeInvocationSource_.toString()}"
          @change="${this.onInvokeInvocationSourceChange_}">
        ${this.getInvocationSourceOptions_().map(item => html`
          <option value="${item.value}"
              ?selected="${item.value === this.invokeInvocationSource_}">
            ${item.name}
          </option>
        `)}
      </select>
      ${this.invokeInvocationSource_ === InvocationSource.kUniversalCart ?
          html`
        <div class="payload-container"
            style="
                display: flex;
                flex-direction: column;
                gap: 4px;
                margin-top: 8px;">
          <h4>Universal Cart Payload</h4>
          <label for="payloadUniversalCartMetadataInput">
            Serialized Metadata
          </label>
          <input id="payloadUniversalCartMetadataInput"
              .value="${this.invokePayloadUniversalCartMetadata_}"
              ?disabled="${!this.supportsClientInvoke_()}"
              @input="${this.onPayloadUniversalCartMetadataInput_}">
        </div>
      ` : html``}
      <label for="invokeFreOverrideSelect">FRE Override</label>
      <select id="invokeFreOverrideSelect"
          .value="${this.invokeFreOverride_.toString()}"
          ?disabled="${!this.supportsClientInvoke_()}"
          @change="${this.onInvokeFreOverrideChange_}">
        <option value="0">Unspecified</option>
        <option value="1">TrustFirstText</option>
        <option value="2">TrustFirstClick</option>
        <option value="3">TrustFirstInline</option>
      </select>
      <label for="invokeFreCompletionWaitModeSelect">
        Wait for FRE Completion Mode
      </label>
      <select id="invokeFreCompletionWaitModeSelect"
          .value="${this.invokeFreCompletionWaitMode_.toString()}"
          ?disabled="${!this.supportsClientInvoke_()}"
          @change="${this.onInvokeFreCompletionWaitModeChange_}">
        ${this.freCompletionWaitModeEnumValues_.map(item => html`
          <option value="${item.value}"
              ?selected="${item.value === this.invokeFreCompletionWaitMode_}">
            ${item.name}
          </option>
        `)}
      </select>
      <label for="invokeFeatureModeSelect">Feature Mode</label>
      <select id="invokeFeatureModeSelect"
          .value="${this.invokeFeatureMode_.toString()}"
          ?disabled="${!this.supportsClientInvoke_()}"
          @change="${this.onInvokeFeatureModeChange_}">
        ${this.featureModeEnumValues_.map(item => html`
          <option value="${item.value}"
              ?selected="${item.value === this.invokeFeatureMode_}">
            ${item.name}
          </option>
        `)}
      </select>
      <label for="invokeActuationTargetSelect">Actuation Target</label>
      <select id="invokeActuationTargetSelect"
          .value="${this.invokeActuationTarget_.toString()}" ?disabled="${
              !this.isActuationSupported_() || !this.supportsClientInvoke_()}"
          @change="${this.onInvokeActuationTargetChange_}">
        ${this.actuationTargetEnumValues_.map(item => html`
          <option value="${item.value}"
              ?selected="${item.value === this.invokeActuationTarget_}">
            ${item.name}
          </option>
        `)}
      </select>
      ${this.isTargetSurfaceSelected_() ? html`
        <div style="display: flex; gap: 16px; align-items: center;">
          <label>
            <input id="invokeHeadlessActuationCheckbox" type="checkbox"
                .checked="${this.invokeHeadlessActuation_}"
                ?disabled="${!this.autoSubmits_()}"
                @change="${this.onInvokeHeadlessActuationChange_}">
            Use Headless Page
            ${!this.autoSubmits_() ? html`
              <span
                  style="color: var(--cr-secondary-text-color, #5f6368);
                    font-size: 12px; margin-left: 8px;">
                (requires Auto Submit)
              </span>
            ` : ''}
          </label>
        </div>
      ` : ''}

      <div style="display: flex; gap: 16px; align-items: center;">
        <label>
          <input id="invokeZssOverrideCheckbox" type="checkbox"
              .checked="${this.invokeZssOverride_}" ?disabled="${
                  !this.supportsFeature_(GlicFeature.kZeroStateSuggestions)}"
              @change="${this.onInvokeZssOverrideChange_}">
          ZSS Override
        </label>
      </div>
      ${this.invokeZssOverride_ ? html`
        <label for="invokeZssAdditionalContentInput">
          ZSS Additional Content
        </label>
        <input id="invokeZssAdditionalContentInput"
            .value="${this.invokeZssAdditionalContent_}"
            @input="${this.onInvokeZssAdditionalContentInput_}">
      ` : html``}

      <div style="display: flex; gap: 8px; align-items: center;">
        <label for="invokeSurfaceTypeSelect">Target Surface</label>
        <select id="invokeSurfaceTypeSelect" .value="${this.invokeSurfaceType_}"
            @change="${this.onInvokeSurfaceTypeChange_}">
          <option value="default">Default</option>
          <option value="specificTab">Specific Tab</option>
          <option value="newTab">New Tab</option>
        </select>
        ${this.invokeSurfaceType_ === 'default' ? html`
          <span style="color: gray;">(Uses this window)</span>
        ` : html``}
        ${this.invokeSurfaceType_ === 'specificTab' ? html`
          <select id="invokeSpecificTabIndexSelect"
              .value="${this.invokeSpecificTabIndex_.toString()}"
              @change="${this.onInvokeSpecificTabIndexChange_}">
            ${this.availableTabs_.map((item, index) => html`
              <option value="${index}">${index}: ${item}</option>
            `)}
          </select>
          <cr-button @click="${this.onRefreshTabsClick_}">
            Refresh
          </cr-button>
        ` : html``}
        ${this.invokeSurfaceType_ === 'newTab' ? html`
          <label style="display: flex; align-items: center; gap: 4px;">
            <input type="checkbox" .checked="${this.invokeOpenInForeground_}"
                @change="${this.onInvokeOpenInForegroundChange}">
            Open in Foreground
          </label>
        ` : html``}
      </div>

      <div
          style="display: flex; gap: 8px; align-items: flex-start;
                      margin-top: 8px;">
        ${this.invokeSpecificTabsToShareIndices_.length === 0 ? html`
          <cr-button @click="${this.onAddTabsToShareIndexClick_}">
            Add Tabs to Share
          </cr-button>
        ` : html`
          <label style="margin-top: 4px;">Tabs to Share</label>
          <div style="display: flex; flex-direction: column; gap: 4px;">
            ${this.invokeSpecificTabsToShareIndices_.map(
                (selectedIndex, indexInArray) => html`
              <div style="display: flex; gap: 4px;">
                <select .value="${selectedIndex.toString()}"
                    data-index="${indexInArray}"
                    @change="${this.onInvokeSpecificTabsToShareIndexChange_}">
                  ${this.availableTabs_.map((tabTitle, tabIndex) => html`
                    <option value="${tabIndex}">
                      ${tabIndex}: ${tabTitle}
                    </option>
                  `)}
                </select>
                <cr-button data-index="${indexInArray}"
                    @click="${this.onRemoveTabsToShareIndexClick_}">
                  x
                </cr-button>
              </div>
            `)}
            <cr-button @click="${this.onAddTabsToShareIndexClick_}"
                style="align-self: flex-start;">
              +
            </cr-button>
          </div>
          <cr-button @click="${this.onRefreshTabsClick_}">
            Refresh Tabs
          </cr-button>
        `}
      </div>

      <div
          style="display: flex; gap: 8px; align-items: center;
                      margin-top: 8px;">
        <label for="invokeConversationTypeSelect">
          Target Conversation
        </label>
        <select id="invokeConversationTypeSelect"
            .value="${this.invokeConversationType_}"
            @change="${this.onInvokeConversationTypeChange_}">
          <option value="default">Default</option>
          <option value="new">New Conversation</option>
          <option value="conversationId">Specific Conversation ID</option>
        </select>
        ${this.invokeConversationType_ === 'conversationId' ? html`
          <label for="invokeConversationIdInput" style="margin-left: 8px;">
            ID:
          </label>
          <input id="invokeConversationIdInput"
              .value="${this.invokeConversationId_}"
              @input="${this.onInvokeConversationIdInput_}">
        ` : html``}
      </div>

      <cr-button @click="${this.onTriggerInvokeClick_}">
        Trigger Invoke
      </cr-button>

      <div class="log-container"
          style="margin-top: 10px; padding: 5px; border: 1px solid #ccc;
                     max-height: 200px; overflow-y: auto;
                     font-family: monospace;">
        ${this.invokeLogs_.map(item => html`
          <pre style="margin: 0;">${item}</pre>
        `)}
      </div>
    </div>
    <h2 id="debug.consents">
      <a class="section-link" href="#debug.consents"
          @click="${this.onSectionLinkClick_}">
        Consents
      </a>
    </h2>
    <div class="presets-container">
      <div class="consents-container">
        <cr-checkbox ?checked="${!!this.data_?.enablement?.freIsConsented}"
            ?disabled="${!this.data_?.enablement?.freIsConsented}"
            @change="${this.onGlicConsentChange_}">
          Glic Consent
        </cr-checkbox>
        <cr-checkbox id="actuationConsentCheckbox"
            ?checked="${!!this.data_?.enablement?.actuationIsConsented}"
            ?disabled="${!this.isActuationSupported_() ||
                !this.data_?.enablement?.actuationIsConsented}"
            @change="${this.onActuationConsentChange_}">
          Actuation Consent
        </cr-checkbox>
        <cr-checkbox id="hotkeyGlobalScopeMigratedCheckbox"
            ?checked="${!!this.data_?.hotkeyGlobalScopeMigratedV2}"
            ?disabled="${!this.supportsFeature_(GlicFeature.kOsEntryPoints)}"
            @change="${this.onHotkeyGlobalScopeMigratedChange_}">
          Hotkey Global Scope Migrated V2
        </cr-checkbox>
        ${this.supportsFeature_(GlicFeature.kExperimentalTriggering) ? html`
          <cr-checkbox ?checked="${this.isExperimentalOptInConsentMet_()}"
              ?disabled="${!this.isExperimentalOptInConsentMet_()}"
              @change="${this.onExperimentalConsentChange_}">
            Experimental Triggering Consent
          </cr-checkbox>
          <cr-button ?disabled="${this.isAllConsentMet_()}"
              @click="${this.onExperimentalOptInClick_}">
            Show Experimental Opt-In
          </cr-button>
        ` : html``}
      </div>
    </div>
    <h2 id="debug.guesturl">
      <a class="section-link" href="#debug.guesturl"
          @click="${this.onSectionLinkClick_}">
        Guest URL
      </a>
    </h2>
    ${this.data_?.config ? html`
      <div class="presets-container">
        <label for="guestUrlPresetSelect">Active Preset</label>
        <select id="guestUrlPresetSelect"
            .value="${this.data_.config.guestUrlPreset.toString()}"
            ?disabled="${!this.supportsGuestUrlPresets_()}"
            @change="${this.onGuestUrlPresetChange_}">
          ${this.getGuestUrlPresetOptions_().map(item => html`
            <option value="${item.value}"
                ?selected="${item.value === this.data_!.config.guestUrlPreset}">
              ${item.label}
            </option>
          `)}
        </select>
        ${this.isGuestUrlOverriddenByCommandLine_() ? html`
          <div id="guestUrlCommandLineOverrideBanner" role="status"
              class="warning-banner preset-warning-banner">
            <span aria-hidden="true">&#x26a0;&#xfe0f;</span>
            <span>
              Guest URL presets are overridden by the --glic-guest-url
              command-line flag.
            </span>
          </div>
        ` : ''}
        ${this.getInvalidSelectedGuestUrlPresetLabel_() ? html`
          <div id="guestUrlPresetInvalidBanner" role="status"
              class="warning-banner preset-warning-banner">
            <span aria-hidden="true">&#x26a0;&#xfe0f;</span>
            <span>
              Selected preset
              (${this.getInvalidSelectedGuestUrlPresetLabel_()}) does not have a
              valid URL configured; ${
                  this.data_.config.guestUrlRestartRequired ?
                      'will use Default after restart.' :
                      'using Default.'}
            </span>
          </div>
        ` : ''}
        ${this.shouldShowGuestUrlPresetRestartBanner_() ? html`
          <div id="guestUrlPresetRestartBanner" role="status"
              class="warning-banner preset-warning-banner">
            <span aria-hidden="true">&#x26a0;&#xfe0f;</span>
            <span>
              Restart Chrome to apply the guest URL preset change.
            </span>
            <cr-button id="restartBrowserButton" class="banner-action-button"
                @click="${this.onRestartBrowserClick_}">
              Restart Chrome
            </cr-button>
            <button id="dismissGuestUrlPresetRestartButton"
                class="banner-dismiss-button" type="button"
                aria-label="Dismiss restart warning"
                @click="${this.onDismissGuestUrlPresetRestartClick_}">
              &#x2715;
            </button>
          </div>
        ` : ''}
        <label for="autopushInput">Autopush</label>
        <input id="autopushInput" .value="${this.autopushGuestUrlInput_}"
            ?disabled="${!this.supportsGuestUrlPresets_()}"
            @input="${this.onAutopushInput_}">
        <label for="stagingInput">Staging</label>
        <input id="stagingInput" .value="${this.stagingGuestUrlInput_}"
            ?disabled="${!this.supportsGuestUrlPresets_()}"
            @input="${this.onStagingInput_}">
        <label for="preprodInput">Preprod</label>
        <input id="preprodInput" .value="${this.preprodGuestUrlInput_}"
            ?disabled="${!this.supportsGuestUrlPresets_()}"
            @input="${this.onPreprodInput_}">
        <label for="prodInput">Prod</label>
        <input id="prodInput" .value="${this.prodGuestUrlInput_}"
            ?disabled="${!this.supportsGuestUrlPresets_()}"
            @input="${this.onProdInput_}">
        ${this.guestUrlPresetError_ ? html`
          <div id="inputErrorMsg" role="alert" class="error-msg">
            Invalid URL submitted: presets not updated (must be empty or an
            http/https URL)
          </div>
        ` : ''}
        <div class="preset-actions">
          <cr-button id="saveGuestUrlPresetsButton"
              ?disabled="${!this.supportsGuestUrlPresets_()}"
              @click="${this.onSavePresetsClick_}">
            Save
          </cr-button>
          <cr-button id="openUpdatePresetsJsonButton"
              ?disabled="${!this.supportsGuestUrlPresets_()}"
              @click="${this.onOpenUpdatePresetsJsonClick_}">
            Update Presets (JSON)
          </cr-button>
        </div>
        <label for="guestUrlQueryParamsInput">
          Guest URL Query Params (e.g. param=abc&amp;foo=bar)
        </label>
        <input id="guestUrlQueryParamsInput"
            .value="${this.data_.config.guestUrlQueryParams}"
            @change="${this.onGuestUrlQueryParamsInputChange}">
        <cr-button @click="${this.onSaveGuestUrlQueryParamsClick_}">
          Save Query Params
        </cr-button>
      </div>
      ${this.updatePresetsJsonDialogOpen_ ? html`
        <dialog id="updatePresetsJsonDialog" class="json-presets-dialog"
            aria-labelledby="updatePresetsJsonDialogTitle"
            @close="${this.onUpdatePresetsJsonDialogClose_}">
          <div class="json-presets-dialog-header">
            <div id="updatePresetsJsonDialogTitle"
                class="json-presets-dialog-title">
              Update Guest URL Presets (JSON)
            </div>
            <button id="closePresetsJsonButton" class="banner-dismiss-button"
                type="button" aria-label="Close"
                @click="${this.onCancelPresetsJsonClick_}">
              &times;
            </button>
          </div>
          <div class="json-presets-dialog-body">
            <p class="json-presets-hint">
              Edit or paste a JSON object with any subset of "autopush",
              "staging", "preprod", and "prod". Provided keys overwrite their
              slot (empty string clears); omitted keys stay unchanged. Leave
              empty or enter {} to clear all four presets.
            </p>
            <textarea id="presetsJsonTextarea" class="json-presets-textarea"
                rows="8" spellcheck="false" autofocus
                aria-label="Guest URL presets JSON"
                .value="${this.presetsJsonInput_}"
                placeholder="Leave empty to clear all presets."
                @input="${this.onPresetsJsonInput_}"></textarea>
            ${this.presetsJsonError_ ? html`
              <div id="presetsJsonErrorMsg" role="alert" class="error-msg">
                ${this.presetsJsonError_}
              </div>
            ` : ''}
          </div>
          <div class="json-presets-button-container">
            <cr-button id="copyPresetsJsonButton"
                @click="${this.onCopyPresetsJsonClick_}">
              ${this.copyPresetsJsonButtonText_}
            </cr-button>
            <div class="json-presets-button-spacer"></div>
            <cr-button id="cancelPresetsJsonButton"
                @click="${this.onCancelPresetsJsonClick_}">
              Cancel
            </cr-button>
            <cr-button id="applyPresetsJsonButton" class="action-button"
                @click="${this.onApplyPresetsJsonClick_}">
              Apply
            </cr-button>
          </div>
        </dialog>
      ` : ''}
    ` : html`
      <h3 id="loadingMsg">Loading...</h3>
    `}
    <h2 id="debug.webcontinuity">
      <a class="section-link" href="#debug.webcontinuity"
          @click="${this.onSectionLinkClick_}">
        Web Continuity URL Preset
      </a>
    </h2>
    ${this.data_?.config ? html`
      <div class="web-continuity-container">
        <label for="webContinuityInput">Web Continuity</label>
        <input id="webContinuityInput"
            .value="${this.data_.config.webContinuityOriginatingHostUrl}"
            ?disabled="${
                !this.supportsFeature_(GlicFeature.kGooglePageInvocation)}"
            @change="${this.onWebContinuityInputChange}">
        <div id="webContinuityInputErrorMsg" class="hiddenElement">
          Invalid URL submitted: presets not updated
        </div>
        <cr-button
            ?disabled="${
                !this.supportsFeature_(GlicFeature.kGooglePageInvocation)}"
            @click="${this.onSaveWebContinuityPresetClick_}">
          Save
        </cr-button>
      </div>
    ` : html`
      <h3 id="loadingMsg">Loading...</h3>
    `}
  </div>
</div>
<!--_html_template_end_-->`;
}
