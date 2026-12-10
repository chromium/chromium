// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';

import type {I18nMixinLitInterface} from '//resources/cr_elements/i18n_mixin_lit.js';
import {html} from '//resources/lit/v3_0/lit.rollup.js';
import type {CrLitElement, TemplateResult} from '//resources/lit/v3_0/lit.rollup.js';

export interface ShowHotkeyDropdownDetail {
  x: number;
  y: number;
  width: number;
  height: number;
}

export interface ShortcutSetupHost extends I18nMixinLitInterface {
  hotkeyTokens: string[];
  dropdownOpen: boolean;
}

function hasHotkeyTokens(hotkeyTokens: string[]): boolean {
  return Array.isArray(hotkeyTokens) && hotkeyTokens.length > 0;
}

function getShortcutDropdownAriaLabel(
    baseLabel: string, hotkeyTokens: string[]): string {
  if (hasHotkeyTokens(hotkeyTokens)) {
    return `${baseLabel}: ${hotkeyTokens.join(' ')}`;
  }
  return baseLabel;
}

function onDropdownClick(this: CrLitElement, e: MouseEvent) {
  e.stopPropagation();
  const trigger = e.currentTarget as HTMLElement;
  const rect = trigger.getBoundingClientRect();
  const detail: ShowHotkeyDropdownDetail = {
    x: Math.round(rect.left),
    y: Math.round(rect.top),
    width: Math.round(rect.width),
    height: Math.round(rect.height),
  };
  this.fire('show-hotkey-dropdown', detail);
}

export function onSettingsLinkClick(this: CrLitElement, e: MouseEvent) {
  const target = e.target as HTMLElement | null;
  if (target?.closest('.settings-link') || target?.closest('a')) {
    e.preventDefault();
    this.fire('open-settings');
  }
}

export function renderShortcutSetupControls(host: ShortcutSetupHost):
    TemplateResult {
  const ariaLabel = getShortcutDropdownAriaLabel(
      host.i18n('loomniboxFreSelectKeyboardShortcut'), host.hotkeyTokens);
  const toSearchLabelHtml =
      host.i18nAdvanced('loomniboxFreToSearchOrCustomize', {
        attrs: ['class'],
      });
  return html`
    <div class="text-container">
      <div class="dropdown-wrapper">
        <button class="dropdown-trigger" aria-label="${ariaLabel}"
            aria-haspopup="menu"
            aria-expanded="${host.dropdownOpen ? 'true' : 'false'}"
            @click="${onDropdownClick}">
          ${
      hasHotkeyTokens(host.hotkeyTokens) ? html`
            <div class="keys-container">
              ${host.hotkeyTokens.map(item => html`
                <span class="key-badge">${item}</span>
              `)}
            </div>
          ` :
                                           html`
            <span class="select-shortcut-label">
              ${host.i18n('loomniboxFreSelectShortcut')}
            </span>
          `}
          <cr-icon class="dropdown-caret" aria-hidden="true"
              icon="cr:arrow-drop-down">
          </cr-icon>
        </button>
      </div>

      <span class="to-search-label" @click="${onSettingsLinkClick}"
          .innerHTML="${toSearchLabelHtml}">
      </span>
    </div>`;
}
