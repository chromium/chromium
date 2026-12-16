// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ChromeShortcutsWidgetElement} from './chrome_shortcuts_widget.js';

export function getHtml(this: ChromeShortcutsWidgetElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<ntp-module-header id="moduleHeader"
    header-text="${this.i18n('modulesChromeShortcutsTitle')}"
    .menuItems="${this.getMenuItems_()}"
    more-actions-text="${this.i18nRecursive(
        '', 'modulesMoreActions', 'modulesChromeShortcutsTitle')}"
    @disable-button-click="${this.onDisableButtonClick_}">
</ntp-module-header>
<div id="shortcutsGrid"
    data-count="${this.getEnabledShortcuts_().length}">
  ${this.getEnabledShortcuts_().map(item => html`
    <button class="shortcut-tile" type="button"
        data-type="${item.type}"
        aria-label="${this.getTileAriaLabel_(item)}"
        @click="${this.onShortcutClick_}">
      <div class="tile-header">
        <span class="icon-badge" aria-hidden="true">
          <cr-icon class="badge-shape" icon="chrome_shortcuts:badge-shape">
          </cr-icon>
          <cr-icon class="tile-icon"
              icon="${this.getShortcutIcon_(item.type)}">
          </cr-icon>
        </span>
        ${this.hasItemCount_(item) ? html`
          <span class="tile-count" aria-hidden="true">${item.itemCount}</span>
        ` : ''}
      </div>
      <span class="tile-label" aria-hidden="true">${item.title}</span>
    </button>
  `)}
</div>
<div id="footer">
  <button id="editShortcutsButton" type="button"
      aria-haspopup="dialog"
      aria-expanded="${this.isEditDialogOpen_}"
      @click="${this.onEditShortcutsClick_}">
    ${this.i18n('modulesChromeShortcutsEdit')}
  </button>
</div>
<dialog id="editDialog"
    aria-labelledby="editDialogTitle"
    @click="${this.onEditDialogClick_}"
    @close="${this.onEditDialogClose_}"
    @pointerdown="${this.onEditDialogPointerdown_}">
  <div id="editDialogContent">
    <h2 id="editDialogTitle">${this.i18n('modulesChromeShortcutsEdit')}</h2>
    <div id="editShortcutsList">
      ${this.shortcuts.map(item => html`
        <div class="edit-row"
            ?disabled="${this.isShortcutToggleDisabled_(item)}"
            data-type="${item.type}"
            @click="${this.onEditRowClick_}">
          <span class="edit-icon-badge" aria-hidden="true">
            <cr-icon class="badge-shape" icon="chrome_shortcuts:badge-shape">
            </cr-icon>
            <cr-icon class="edit-row-icon"
                icon="${this.getShortcutIcon_(item.type)}">
            </cr-icon>
          </span>
          <span class="edit-row-label">${item.title}</span>
          <cr-checkbox class="no-label edit-checkbox"
              data-type="${item.type}"
              .checked="${item.enabled}"
              ?disabled="${this.isShortcutToggleDisabled_(item)}"
              aria-label-override="${item.title}"
              @change="${this.onShortcutCheckboxChange_}">
          </cr-checkbox>
        </div>
      `)}
    </div>
    <div id="editDialogActions">
      <cr-button id="resetButton" @click="${this.onResetClick_}">
        ${this.i18n('modulesChromeShortcutsReset')}
      </cr-button>
      <cr-button id="doneButton" class="tonal-button"
          @click="${this.onDoneClick_}">
        ${this.i18n('doneButton')}
      </cr-button>
    </div>
  </div>
</dialog>
<!--_html_template_end_-->`;
  // clang-format on
}
