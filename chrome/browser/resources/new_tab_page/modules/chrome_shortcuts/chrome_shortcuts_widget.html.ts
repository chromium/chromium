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
<!--_html_template_end_-->`;
  // clang-format on
}
