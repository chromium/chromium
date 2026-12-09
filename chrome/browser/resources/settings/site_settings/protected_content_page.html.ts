// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

// <if expr="is_chromeos or is_win">
import {ContentSettingsTypes} from './constants.js';
// </if>
import type {ProtectedContentPageElement} from './protected_content_page.js';

export function getHtml(this: ProtectedContentPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsProtectedContent}"
    search-label="${this.searchLabel_}" search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="radio-group">
    <div id="description" class="secondary">
      $i18n{siteSettingsProtectedContentDescription}
    </div>
    <h2>$i18n{siteSettingsDefaultBehavior}</h2>
    <div class="secondary radio-sub-heading">
      $i18n{siteSettingsDefaultBehaviorDescription}
    </div>
    <settings-radio-group pref-key="webkit.webprefs.encrypted_media_enabled"
        selectable-elements="settings-collapse-radio-button">
      <settings-collapse-radio-button no-collapse id="allowedButton"
          pref-key="webkit.webprefs.encrypted_media_enabled"
          label="$i18n{siteSettingsProtectedContentAllowed}"
          sub-label="${this.allowedSubLabel_}" name="true"
          ?disabled="${this.isGuest_}" icon="privacy:sync-saved-locally">
      </settings-collapse-radio-button>
      <settings-collapse-radio-button no-collapse id="blockedButton"
          pref-key="webkit.webprefs.encrypted_media_enabled"
          label="$i18n{siteSettingsProtectedContentBlocked}"
          sub-label="$i18n{siteSettingsProtectedContentBlockedSubLabel}"
          name="false" ?disabled="${this.isGuest_}"
          icon="privacy:sync-saved-locally-off">
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
<if expr="is_chromeos or is_win">
  <settings-category-default-radio-group
      header="$i18n{siteSettingsProtectedContentIdentifiers}"
      description="$i18n{siteSettingsProtectedContentIdentifiersExplanation}"
      .category="${ContentSettingsTypes.PROTECTED_CONTENT}"
      block-option-label="$i18n{siteSettingsProtectedContentIdentifiersBlocked}"
      block-option-sub-label="$i18n{siteSettingsProtectedContentIdentifiersBlockedSubLabel}"
      block-option-icon="privacy:sync-saved-locally-off"
      allow-option-label="$i18n{siteSettingsProtectedContentIdentifiersAllowed}"
      allow-option-sub-label="${this.allowOptionSubLabel_}"
      allow-option-icon="privacy:sync-saved-locally"
      ?disabled="${this.isGuest_}">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      description="$i18n{siteSettingsCustomizedBehaviorsDescriptionShort}"
      .category="${ContentSettingsTypes.PROTECTED_CONTENT}"
      allow-header="$i18n{siteSettingsProtectedContentIdentifiersAllowedExceptions}"
      block-header="$i18n{siteSettingsProtectedContentIdentifiersBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</if>
</settings-subpage>
<!--_html_template_end_-->`;
}
