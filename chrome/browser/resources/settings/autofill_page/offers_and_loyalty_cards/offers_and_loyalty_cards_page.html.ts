// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsOffersAndLoyaltyCardsPageElement} from './offers_and_loyalty_cards_page.js';

export function getHtml(this: SettingsOffersAndLoyaltyCardsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{offersAndLoyaltyCardsCardTitle}"
    class="multi-card" route-path="${this.routePath}">
  <div class="card">
    <!-- TODO(crbug.com/582000259): Once crrev.com/c/8806023 lands, use a
         synthetic pref via policy_utils.ts (with no-set-pref and
         no-extension-indicator), like the sibling subpages, so that the toggle
         reflects enterprise policies. -->
    <settings-toggle-button id="optInToggle"
        pref-key="autofill.offers_and_loyalty_cards_enabled"
        label="$i18n{offersAndLoyaltyCardsOptInToggleLabel}"
        sub-label="$i18n{offersAndLoyaltyCardsOptInToggleSubLabel}">
    </settings-toggle-button>
  </div>
  <div class="card">
    <settings-offers-list id="offersList"></settings-offers-list>
  </div>
  <div class="card">
    <settings-loyalty-cards-list id="loyaltyCardsList">
    </settings-loyalty-cards-list>
  </div>
</settings-subpage>
<!--_html_template_end_-->`;
}
