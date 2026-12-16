// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ContextualTasksInternalsAppElement} from './app.js';

export function getHtml(this: ContextualTasksInternalsAppElement) {
  return html`
<h1>Contextual Tasks Internals</h1>
<cr-tab-box>
  <div slot="tab">Model Selection</div>
  <div slot="panel">
    <div class="card">
      <h2>Model Configuration</h2>
      <div class="model-options">
        <div class="container">
          <span class="mode-label">Tab selection mode: </span>
          <select id="tabSelectionModeSelect" class="md-select"
              value="${this.tabSelectionMode_}"
              @change="${this.onTabSelectionModeChange_}">
            <option value="kEmbeddingsMatch">Embeddings Match</option>
            <option value="kMultiSignalScoring">Multi Signal Scoring</option>
            <option value="kStaticSignalsOnly">Static Signals Scoring</option>
            <option value="kStaticSignalsMlModel">
              Static Signals ML Model
            </option>
          </select>
        </div>
        <div class="container">
          <span class="slider-percentage">
            Min model score: ${this.minModelScore_}
          </span>
          <cr-slider id="minModelScoreSlider" aria-label="Min model score"
              min="0" max="1.0" .value="${this.minModelScore_}"
              @cr-slider-value-changed="${
                  this.onMinModelScoreCrSliderValueChanged_}">
          </cr-slider>
        </div>
      </div>
    </div>

    <div class="card">
      <h2>Query Testing</h2>
      <cr-textarea type="text" id="textInput" label=""
          placeholder="Type query here..." .value="${this.query_}"
          @value-changed="${this.onQueryValueChanged_}">
      </cr-textarea>
      <cr-button class="action-button" ?disabled="${this.isQueryPending_}"
          @click="${this.onSubmitClick_}">
        Submit Query
      </cr-button>
    </div>

    <div class="card">
      <h2>Relevant Tabs</h2>
      <ul>
        ${this.relevantTabs_.map(item => html`
          <li>
            <a href="${item.url}" target="_blank">${item.title}</a>
          </li>
        `)}
      </ul>
    </div>

    <div class="card">
      <h2>Event Logs</h2>
      <table>
        <thead>
          <tr>
            <th class="time">Time</th>
            <th class="source-location">Source Location</th>
            <th class="message">Log Message</th>
          </tr>
        </thead>
        <tbody>
          ${this.eventLogMessages_.map(item => html`
            <tr>
              <td class="time">${item.eventTime.toLocaleTimeString()}</td>
              <td class="source-location">
                <a href="${item.sourceLinkURL}">${item.sourceLinkText}</a>
              </td>
              <td class="message">${item.message}</td>
            </tr>
          `)}
        </tbody>
      </table>
    </div>
  </div>

  <div slot="tab">Debugging</div>
  <div slot="panel">
    <div class="card debug-section">
      <div class="overrides-header">
        <h2>Side Panel URL Overrides</h2>
        <cr-button id="resetAllOverridesButton"
            @click="${this.onResetAllOverridesClick_}">
          Reset All
        </cr-button>
      </div>
      <div class="debug-row">
        <span class="debug-label">Forced Host:</span>
        <cr-input id="forcedHostInput" label=""
            placeholder="e.g. gws-prod.corp.google.com"
            .value="${this.forcedHost_}"
            @value-changed="${this.onForcedHostValueChanged_}"
            @keydown="${this.onForcedHostKeydown_}">
        </cr-input>
        <cr-button id="setForcedHostButton" class="action-button inline-button"
            @click="${this.onSetForcedHostClick_}">
          Set Host
        </cr-button>
        <cr-button id="clearForcedHostButton" class="inline-button"
            ?hidden="${!this.currentHost_}"
            @click="${this.onResetForcedHostClick_}">
          Clear
        </cr-button>
      </div>
      ${this.forcedHostError_ ? html`
        <div class="override-error">${this.forcedHostError_}</div>
      ` : ''}
      <div class="host-presets-row" role="group"
          aria-labelledby="hostPresetsLabel">
        <span id="hostPresetsLabel" class="host-presets-label">
          Quick toggles:
        </span>
        ${this.getForcedHostPresets_().map(item => html`
          <cr-chip id="${item.id}"
              ?selected="${this.isForcedHostPresetActive_(item.host)}"
              chip-aria-label="${item.label} (${item.host})"
              title="${item.host}" data-host="${item.host}"
              @click="${this.onForcedHostPresetClick_}">
            ${this.isForcedHostPresetActive_(item.host) ? html`
              <cr-icon icon="cr:check" aria-hidden="true"></cr-icon>
            ` : ''}
            ${item.label}
          </cr-chip>
        `)}
      </div>
      <div class="debug-row">
        <span class="debug-label">Forced Params:</span>
        <div class="param-inputs">
          <cr-input id="paramKeyInput" class="param-key-input" label=""
              placeholder="key or key=value" .value="${this.paramKey_}"
              @value-changed="${this.onParamKeyValueChanged_}"
              @keydown="${this.onParamInputKeydown_}"
              @paste="${this.onParamKeyPaste_}">
          </cr-input>
          <span class="param-equals">=</span>
          <cr-input id="paramValueInput" class="param-value-input" label=""
              placeholder="value" .value="${this.paramValue_}"
              @value-changed="${this.onParamValueChanged_}"
              @keydown="${this.onParamInputKeydown_}"
              @paste="${this.onParamValuePaste_}">
          </cr-input>
        </div>
        <cr-button id="addForcedParamButton" class="action-button inline-button"
            @click="${this.onAddForcedParamClick_}">
          Add
        </cr-button>
      </div>
      ${this.forcedParamsError_ ? html`
        <div class="override-error">${this.forcedParamsError_}</div>
      ` : ''}
      ${this.getForcedParamEntries_().length > 0 ? html`
        <div class="param-chips-row">
          ${this.getForcedParamEntries_().map(([key, value]) => html`
            <span class="param-chip">
              <button type="button" class="param-chip-edit"
                  title="Click to edit" data-key="${key}" data-value="${value}"
                  @click="${this.onEditForcedParamClick_}">
                <span class="param-chip-key">${key}</span><!--
                --><span class="param-chip-sep">=</span><!--
                --><span class="param-chip-val">${value}</span>
              </button>
              <button type="button" class="param-chip-remove"
                  aria-label="Remove ${key}" title="Remove ${key}"
                  data-key="${key}" @click="${this.onRemoveForcedParamClick_}">
                &times;
              </button>
            </span>
          `)}
        </div>
      ` : ''}
      <div class="debug-row effective-url-row">
        <span class="debug-label">Effective URL:</span>
        <div id="effectiveUrlDisplay" class="effective-url-display"><!--
          --><span class="url-muted">https://</span><!--
          --><span class="${this.getEffectiveHostClass_()}"
              .textContent="${this.getEffectiveHost_()}">
          </span><!--
          --><span class="url-muted">/search?...</span><!--
          --><span class="url-params-override"
              .textContent="${this.getForcedParamsSuffix_()}">
          </span><!--
        --></div>
      </div>
    </div>
<if expr="not is_android">
    ${this.eligibilityState_?.isRearchitectureEnabled ? html`
      <div class="card debug-section">
        <h2>Visual Debugging</h2>
        <div class="debug-toggle-row">
          <div class="debug-toggle-text">
            <span id="debugUiBordersLabel" class="debug-toggle-title">
              Highlight Chrome-rendered UI
            </span>
            <span id="debugUiBordersDescription"
                class="debug-toggle-description">
              Show a dashed red border around Chrome-rendered Contextual Tasks
              surfaces on new side panel opens (extension iframes and top
              toolbar).
            </span>
          </div>
          <cr-toggle id="debugUiBordersToggle"
              aria-labelledby="debugUiBordersLabel"
              aria-describedby="debugUiBordersDescription"
              ?checked="${this.debugUiBordersEnabled_}"
              @change="${this.onDebugUiBordersChange_}">
          </cr-toggle>
        </div>
      </div>
    ` : ''}
</if>
  </div>
  <div slot="tab">Eligibility</div>
  <div slot="panel">
    ${this.eligibilityState_?.isRearchitectureEnabled ? html`
      <div class="card eligibility-section">
        <h2>Chrome Client Eligibility for the Tabs Picker in AIM</h2>
        <div
            class="eligibility-status ${
                     this.eligibilityState_?.isAimTabsPickerEligible ?
                'eligible' :
                'ineligible'}">
          ${this.eligibilityState_?.isAimTabsPickerEligible ? 'Eligible' :
                                                            'Not Eligible'}
        </div>
        ${!this.eligibilityState_?.isAimTabsPickerEligible ? html`
          <div class="eligibility-reasons">
            <h3>Reasons for Ineligibility:</h3>
            <ul>
              ${!this.eligibilityState_
                      ?.isContextualTasksRearchitectureEnabled ?
                  html`
                <li>
                  Feature flag (kContextualTasksRearchitecture) is not enabled.
                  <strong>Tip:</strong> Enable it in chrome://flags.
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isApiContextualTasksPrivateEnabled ?
                  html`
                <li>
                  Feature flag (kApiContextualTasksPrivate) is not enabled.
                  <strong>Tip:</strong> Enable it in chrome://flags.
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isDefaultSearchEngineGoogle ? html`
                <li>
                  Google is not the default search engine.
                  <strong>Tip:</strong> Set Google as your default search engine
                  in settings.
                </li>
              ` : html`
                ${!this.eligibilityState_?.isAimEligible ? html`
                  <li>
                    User is not eligible for AI mode.
                    <strong>Tip:</strong> Are you in a region when AIM is not
                    allowed?
                  </li>
                ` : ''}
              `}
              ${!this.eligibilityState_?.isFuseboxEligible ? html`
                <li>
                  User is not eligible for Fusebox.
                  <strong>Tip:</strong> The AimEligibilityService is disabling
                  Fusebox. Debug at
                  <a href="chrome://omnibox-internals/aim-eligibility"
                      target="_blank">
                    chrome://omnibox-internals/aim-eligibility
                  </a>
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isAimAllowedByPolicy ? html`
                <li>AIM is not allowed by enterprise policy.</li>
              ` : ''}
              ${!this.eligibilityState_?.isContextSharingEnabled ? html`
                <li>Page context sharing enterprise policy is disabled.</li>
              ` : ''}
            </ul>
          </div>
        ` : ''}
      </div>
      <div class="card eligibility-section">
        <h2>Chrome Client Eligibility for the Rearchitected Side Panel</h2>
        <div
            class="eligibility-status ${
                this.eligibilityState_?.isRearchitectedSidePanelEligible ?
                'eligible' :
                'ineligible'}">
          ${this.eligibilityState_?.isRearchitectedSidePanelEligible ?
              'Eligible' :
              'Not Eligible'}
        </div>
        ${!this.eligibilityState_?.isRearchitectedSidePanelEligible ? html`
          <div class="eligibility-reasons">
            <h3>Reasons for Ineligibility:</h3>
            <ul>
              ${!this.eligibilityState_?.isSidePanelRearchitectureEnabled ?
                  html`
                <li>
                  Feature flag (kContextualTasksSidePanelRearchitecture) is not
                  enabled.
                  <strong>Tip:</strong> Enable it in chrome://flags.
                </li>
              ` : ''}
              ${!this.eligibilityState_
                      ?.isContextualTasksRearchitectureEnabled ?
                  html`
                <li>
                  Feature flag (kContextualTasksRearchitecture) is not enabled.
                  <strong>Tip:</strong> Enable it in chrome://flags.
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isApiContextualTasksPrivateEnabled ?
                  html`
                <li>
                  Feature flag (kApiContextualTasksPrivate) is not enabled.
                  <strong>Tip:</strong> Enable it in chrome://flags.
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isDefaultSearchEngineGoogle ? html`
                <li>
                  Google is not the default search engine.
                  <strong>Tip:</strong> Set Google as your default search engine
                  in settings.
                </li>
              ` : html`
                ${!this.eligibilityState_?.isAimEligible ? html`
                  <li>
                    User is not eligible for AI mode.
                    <strong>Tip:</strong> Are you in a region when AIM is not
                    allowed?
                  </li>
                ` : ''}
              `}
              ${!this.eligibilityState_?.isFuseboxEligible ? html`
                <li>
                  User is not eligible for Fusebox.
                  <strong>Tip:</strong> The AimEligibilityService is disabling
                  Fusebox. Debug at
                  <a href="chrome://omnibox-internals/aim-eligibility"
                      target="_blank">
                    chrome://omnibox-internals/aim-eligibility
                  </a>
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isAimAllowedByPolicy ? html`
                <li>AIM is not allowed by enterprise policy.</li>
              ` : ''}
              ${!this.eligibilityState_?.isContextSharingEnabled ? html`
                <li>Page context sharing enterprise policy is disabled.</li>
              ` : ''}
            </ul>
          </div>
        ` : ''}
      </div>
    ` : html`
      <div class="card eligibility-section">
        <div
            class="eligibility-status ${
                     this.eligibilityState_?.isEligible ? 'eligible' :
                                                          'ineligible'}">
          ${this.eligibilityState_?.isEligible ? 'Eligible' : 'Not Eligible'}
        </div>
        ${!this.eligibilityState_?.isEligible ? html`
          <div class="eligibility-reasons">
            <h3>Reasons for Ineligibility:</h3>
            <ul>
              ${!this.eligibilityState_?.isContextualTasksEnabled ? html`
                <li>
                  Feature flag (kContextualTasks) is not enabled.
                  <strong>Tip:</strong> Enable it in chrome://flags.
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isSignedIn ? html`
                <li>
                  User is not signed in with valid credentials.
                  <strong>Tip:</strong> Sign in to the browser.
                </li>
              ` : ''}
              ${!this.eligibilityState_?.primaryAccountInCookieJar ? html`
                <li>
                  Primary account is not in the cookie jar.
                  <strong>Tip:</strong> Are you signed in to google.com? Are you
                  using multiple accounts?
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isDefaultSearchEngineGoogle ? html`
                <li>
                  Google is not the default search engine.
                  <strong>Tip:</strong> Set Google as your default search engine
                  in settings.
                </li>
              ` : html`
                ${!this.eligibilityState_?.isAimEligible ? html`
                  <li>
                    User is not eligible for AI mode.
                    <strong>Tip:</strong> Are you in a region when AIM is not
                    allowed?
                  </li>
                ` : ''}
              `}
              ${!this.eligibilityState_?.isCobrowseEligible ? html`
                <li>
                  User is not eligible for Co-Browse.
                  <strong>Tip:</strong> The AimEligibilityService is disabling
                  Cobrowsing. Debug at
                  <a href="chrome://omnibox-internals/aim-eligibility"
                      target="_blank">
                    chrome://omnibox-internals/aim-eligibility
                  </a>
                </li>
              ` : ''}
              ${!this.eligibilityState_?.isAimAllowedByPolicy ? html`
                <li>AIM is not allowed by enterprise policy.</li>
              ` : ''}
              ${!this.eligibilityState_?.isContextSharingEnabled ? html`
                <li>Page context sharing enterprise policy is disabled.</li>
              ` : ''}
            </ul>
          </div>
        ` : ''}
      </div>
    `}
  </div>
  <div slot="tab">Session & User Data</div>
  <div slot="panel">
    <contextual-tasks-session-state-tab id="sessionStateTab">
    </contextual-tasks-session-state-tab>
  </div>
</cr-tab-box>`;
}
