// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {HistorySyncPromoElement} from 'chrome/browser/resources/history/history_sync_promo.js';
import {HistorySignInState} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
import {html} from 'ui/webui/resources/cr_elements/i18n_html.js';

export function getHtml(this: HistorySyncPromoElement) {
  return html`
${this.shown_ ? html`
  <div id="promo" role="dialog" aria-labelledby="title">
    <cr-icon-button id="close" iron-icon="cr:close"
        aria-label="$i18n{historyPromoClose}" @click="${this.onCloseClick_}">
    </cr-icon-button>

    ${!this.isSignInState_(HistorySignInState.kWebOnlySignedIn) ? html`
      <img id="sync-history-illustration" class="sync-history-illustration"
          alt="">
    ` : ''}

    <div class="promo-content">
      <h2 id="title" class="title">
        $i18n{historySyncPromoTitle}
      </h2>

      ${this.isSignInState_(HistorySignInState.kSignedOut) ? html`
        <div id="signed-out-description" class="description">
          $i18n{historySyncPromoBodySignedOut}
        </div>
      ` : ''}

      ${this.isSignInState_(HistorySignInState.kWebOnlySignedIn) ? html`
        <div id="web-only-signed-in-description"
            class="web-only-signed-in-description">
          $i18n{historySyncPromoBodyWebOnlySignedIn}
        </div>
      ` : ''}

      ${this.isSignInState_(HistorySignInState.kSignInPending) &&
              !this.isHistorySyncTurnedOn_() ?
          html`
        <div id="sign-in-pending-not-syncing-history-description"
            class="description">
          $i18n{historySyncPromoBodySignInPending}
        </div>
      ` : ''}

      ${this.isSignInState_(HistorySignInState.kSignInPending) &&
              this.isHistorySyncTurnedOn_() ?
          html`
        <div id="sign-in-pending-syncing-history-description"
            class="description">
          $i18n{historySyncPromoBodySignInPendingSyncHistoryOn}
        </div>
      ` : ''}

      ${this.isSignInState_(HistorySignInState.kSignedIn) ? html`
        <div id="signed-in-description" class="description">
          $i18n{historySyncPromoBodySignedIn}
        </div>
      ` : ''}

      <div class="flex-row">
        ${this.accountInfo_ &&
                this.isSignInState_(HistorySignInState.kWebOnlySignedIn) ?
            html`
          <div id="profile-info-row" class="profile-row">
            <img class="avatar" src="${this.accountInfo_.accountImageSrc}"
                alt="">
            <div>
              <div class="account-name">${this.accountInfo_.name}</div>
              <div class="account-email">${this.accountInfo_.email}</div>
            </div>
          </div>
        ` : ''}

        <!-- Button -->
        ${this.isSignInState_(HistorySignInState.kSignInPending) &&
                this.isHistorySyncTurnedOn_() ?
            html`
          <cr-button id="verify-its-you-button" class="action-button"
              @click="${this.onTurnOnHistorySyncClick_}">
            $i18n{verifyItsYou}
          </cr-button>
        ` : html`
          <cr-button id="sync-history-button" class="action-button"
              @click="${this.onTurnOnHistorySyncClick_}">
            $i18n{turnOnSyncHistoryButton}
          </cr-button>
        `}
      </div>

    </div>
  </div>
` : ''}`;
}
