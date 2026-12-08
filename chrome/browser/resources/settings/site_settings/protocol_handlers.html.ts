// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ProtocolHandlersElement} from './protocol_handlers.js';

export function getHtml(this: ProtocolHandlersElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryHandlers}"
    route-path="${this.routePath}">
  <div id="radioGroup">
    <div class="secondary">
      $i18n{siteSettingsProtocolHandlersDescription}
    </div>
    <h2>$i18n{siteSettingsDefaultBehavior}</h2>
    <div id="radioSubHeading" class="secondary">
      $i18n{siteSettingsDefaultBehaviorDescription}
    </div>
    <cr-radio-group id="protcolHandlersRadio"
        .selected="${this.getSelectedValue_()}"
        @selected-changed="${this.onRadioGroupSelectedChanged_}"
        selectable-elements="settings-collapse-radio-button">
      <settings-collapse-radio-button no-collapse id="protcolHandlersRadioAllow"
          label="$i18n{siteSettingsProtocolHandlersAllowed}" name="true"
          ?disabled="${this.isGuest_}" icon="privacy:protocol-handler">
      </settings-collapse-radio-button>
      <settings-collapse-radio-button no-collapse id="protcolHandlersRadioBlock"
          label="$i18n{siteSettingsProtocolHandlersBlocked}" name="false"
          ?disabled="${this.isGuest_}" icon="privacy:protocol-handler-off">
      </settings-collapse-radio-button>
    </cr-radio-group>
  </div>

  ${this.protocols_.map((protocol, protocolIndex) => html`
    <div class="column-header">${protocol.protocol_display_name}</div>

    <div class="list-frame menu-content vertical-list">
      ${protocol.handlers.map((item, index) => html`
        <div class="list-item">
          <site-favicon .url="${item.host}"></site-favicon>
          <div class="middle">
            <div class="protocol-host">
              <span class="url-directionality">${item.host}</span>
            </div>
            <div class="secondary protocol-default"
                ?hidden="${!item.is_default}">
              $i18n{handlerIsDefault}
            </div>
          </div>

          <cr-icon-button class="icon-more-vert"
              data-protocol-index="${protocolIndex}"
              data-handler-index="${index}" @click="${this.onShowMenuClick_}"
              title="$i18n{moreActions}">
          </cr-icon-button>
        </div>
      `)}
    </div>
  `)}

  <cr-action-menu role-description="$i18n{menu}">
    <button class="dropdown-item" @click="${this.onDefaultClick_}"
        id="defaultButton" ?disabled="${!!this.actionMenuModel_?.is_default}">
      $i18n{handlerSetDefault}
    </button>
    <button class="dropdown-item" @click="${this.onRemoveClick_}"
        id="removeButton">
      $i18n{handlerRemove}
    </button>
  </cr-action-menu>

  ${this.ignoredProtocols_.length ? html`
    <div class="column-header">
      $i18n{siteSettingsProtocolHandlersBlockedExceptions}
    </div>
    <div class="list-frame menu-content vertical-list">
      ${this.ignoredProtocols_.map((item, index) => html`
        <div class="list-item">
          <site-favicon .url="${item.host}"></site-favicon>
          <div class="middle">
            <div class="protocol-host">
              <span class="url-directionality">${item.host}</span>
            </div>
            <div class="secondary protocol-protocol">
              ${item.protocol_display_name}
            </div>
          </div>
          <cr-icon-button class="icon-clear" id="removeIgnoredButton"
              data-index="${index}" @click="${this.onRemoveIgnoredClick_}"
              title="$i18n{handlerRemove}">
          </cr-icon-button>
        </div>
      `)}
    </div>
  ` : ''}

  <div class="column-header"
      ?hidden="${!this.shouldShowAppsProtocolHandlersTitle_()}">
    <h2>$i18n{siteSettingsAppProtocolHandlers}</h2>
  </div>

  <div class="column-header" ?hidden="${!this.appAllowedProtocols_.length}">
    <div id="appHandlerSubHeading" class="secondary">
      $i18n{siteSettingsAppAllowedProtocolHandlersDescription}
    </div>
  </div>

  ${this.appAllowedProtocols_.map((appProtocol, protocolIndex) => html`
    <div class="column-header">${appProtocol.protocol_display_name}</div>
    <div class="list-frame menu-content vertical-list">
      ${appProtocol.handlers.map((item, index) => html`
        <div class="list-item">
          <div id="appIcon"
              style="background-image: url('chrome://app-icon/${
                  item.app_id}/16')">
          </div>
          <div class="middle protocol-app-name">
            <span class="${this.getNameCssClass_(item)}">
              ${this.getNameText_(item)}
            </span>
          </div>
          <cr-icon-button class="icon-clear" id="removeAppHandlerButton"
              data-protocol-index="${protocolIndex}"
              data-handler-index="${index}"
              @click="${this.onRemoveAppAllowedHandlerButtonClick_}"
              title="$i18n{handlerRemove}">
          </cr-icon-button>
        </div>
      `)}
    </div>
  `)}

  <div class="column-header" ?hidden="${!this.appDisallowedProtocols_.length}">
    <div id="appHandlerSubHeading" class="secondary">
      $i18n{siteSettingsAppDisallowedProtocolHandlersDescription}
    </div>
  </div>

  ${this.appDisallowedProtocols_.map((appProtocol, protocolIndex) => html`
    <div class="column-header">${appProtocol.protocol_display_name}</div>
    <div class="list-frame menu-content vertical-list">
      ${appProtocol.handlers.map((item, index) => html`
        <div class="list-item">
          <div id="appIcon"
              style="background-image: url('chrome://app-icon/${
                  item.app_id}/16')">
          </div>
          <div class="middle protocol-app-name">
            <span class="${this.getNameCssClass_(item)}">
              ${this.getNameText_(item)}
            </span>
          </div>
          <cr-icon-button class="icon-clear" id="removeAppHandlerButton"
              data-protocol-index="${protocolIndex}"
              data-handler-index="${index}"
              @click="${this.onRemoveAppDisallowedHandlerButtonClick_}"
              title="$i18n{handlerRemove}">
          </cr-icon-button>
        </div>
      `)}
    </div>
  `)}
</settings-subpage>
<!--_html_template_end_-->`;
}
