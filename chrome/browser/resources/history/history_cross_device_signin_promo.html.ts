// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {HistoryCrossDeviceSigninPromoElement} from 'chrome/browser/resources/history/history_cross_device_signin_promo.js';
import {html} from 'ui/webui/resources/cr_elements/i18n_html.js';

export function getHtml(this: HistoryCrossDeviceSigninPromoElement) {
  return html`
<div id="promo" role="dialog" aria-labelledby="title">
  <cr-icon-button id="close" iron-icon="cr:close"
      aria-label="$i18n{historyPromoClose}" @click="${this.onCloseClick_}">
  </cr-icon-button>

  <img id="sync-history-illustration" class="sync-history-illustration" alt="">

  <div class="promo-content">
    <h2 id="title" class="title">
      $i18n{signinOnPhonePromoTitle}
    </h2>

    <div class="description">
      $i18n{signinOnPhonePromoSubtitle}
    </div>

    <div class="flex-row">
      <cr-button id="actionButton" class="action-button"
          ?disabled="${this.isBubbleOpen_}"
          @click="${this.onActionButtonClick_}">
        $i18n{signinOnPhonePromoButton}
      </cr-button>
    </div>
  </div>
</div>`;
}
