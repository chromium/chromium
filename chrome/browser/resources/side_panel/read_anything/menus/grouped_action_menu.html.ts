// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {GroupedActionMenuElement} from './grouped_action_menu.js';
import {SettingsItemType} from './menu_util.js';

export function getHtml(this: GroupedActionMenuElement) {
  return html`<!--_html_template_start_-->
<cr-lazy-render-lit id="lazyMenu"
    .template="${() => html`
      <cr-action-menu accessibility-label="${this.label}"
          role-description="$i18n{menu}" ?non-modal="${this.nonModal}"
          tabindex="-1">
        ${this.menuGroups.map((group, groupIndex) => html`
          ${group.header ? html`
            <span class="menu-group" role="group"
                aria-label="${this.getGroupAriaLabel_(group.header)}"
                aria-owns="${
                    this.getAriaOwns_(groupIndex, group.items.length)}">
            </span>
            <hr class="sp-hr has-separator-${group.header.separator}">
            <div class="header-container">
              <span class="header-style" role="heading">
                ${group.header.title}
              </span>
              ${group.header.shortcut ? html`
                <span class="shortcut-text">${group.header.shortcut}</span>
              ` : ''}
            </div>
          ` : nothing}
          ${group.items.map((item, itemIndex) => html`
            <button id="${this.getItemId_(groupIndex, itemIndex)}"
                class="dropdown-item" style="${item.style || nothing}"
                role="${this.getItemRole_(item)}" ?disabled="${!!item.disabled}"
                title="${item.ariaLabel || item.title}"
                aria-label="${item.ariaLabel || item.title}"
                aria-checked="${this.getItemAriaChecked_(group, item)}"
                aria-haspopup="${this.getItemAriaHasPopup_(item)}"
                @click="${this.onClick_}" data-group-index="${groupIndex}"
                data-item-index="${itemIndex}">
              ${item.itemType !== SettingsItemType.ACTION ? html`
                <cr-icon
                    class="button-image check-mark check-mark-showing-${
                        this.isItemSelected_(group, item)}"
                    icon="${this.getItemIcon_(item)}">
                </cr-icon>
              ` : nothing}
              <cr-icon class="button-image has-icon-${!!item.icon}"
                  icon="${item.icon || ''}">
              </cr-icon>
              ${this.getItemDisplayTitle_(item)}
            </button>
          `)}
        `)}
      </cr-action-menu>
    `}">
</cr-lazy-render-lit>
<!--_html_template_end_-->`;
}
