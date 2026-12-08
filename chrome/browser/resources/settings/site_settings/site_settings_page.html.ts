// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsSiteSettingsPageElement} from './site_settings_page.js';

export function getHtml(this: SettingsSiteSettingsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettings}"
    learn-more-url="$i18n{exceptionsLearnMoreURL}"
    route-path="${this.routePath}">
  ${this.showUnusedSitePermissions_ ? html`
    <div class="cr-row first">
      <h2>$i18n{safetyHub}</h2>
    </div>
    <settings-safety-hub-module id="safetyHubModule"
        .header="${this.unusedSitePermissionsHeader_}"
        .subheader="${this.unusedSitePermissionsSubheader_}"
        header-icon="cr:security" header-icon-color="blue">
      <cr-button id="safetyHubButton" slot="button-container"
          class="action-button" @click="${this.onSafetyHubButtonClick_}">
        $i18n{safetyHubEntryPointButtonLabel}
      </cr-button>
    </settings-safety-hub-module>
  ` : ''}
  <div class="cr-row first">
    <h2>$i18n{siteSettingsRecentPermissionsSectionLabel}</h2>
  </div>
  <settings-recent-site-permissions id="recentSitePermissions"
      @no-recent-permissions-changed="${this.onNoRecentPermissionsChanged_}">
  </settings-recent-site-permissions>

  <cr-link-row id="allSites" class="${this.getClassForSiteSettingsAllLink_()}"
      label="$i18n{siteSettingsAllSitesDescription}"
      @click="${this.onSiteSettingsAllClick_}"
      role-description="$i18n{subpageArrowRoleDescription}">
  </cr-link-row>
  <div class="cr-row first line-only">
    <h2>$i18n{siteSettingsPermissions}</h2>
  </div>

  <settings-site-settings-list id="basicPermissionsList"
      .categoryList="${this.lists_.permissionsBasic}">
  </settings-site-settings-list>
  <cr-expand-button class="cr-row" ?expanded="${this.permissionsExpanded_}"
      @expanded-changed="${this.onPermissionsExpandedChanged_}">
    <div>$i18n{siteSettingsPermissionsMore}</div>
  </cr-expand-button>
  <cr-collapse ?opened="${this.permissionsExpanded_}">
    <settings-site-settings-list id="advancedPermissionsList"
        .categoryList="${this.lists_.permissionsAdvanced}">
    </settings-site-settings-list>
  </cr-collapse>

  <div class="cr-row first line-only">
    <h2>$i18n{siteSettingsContent}</h2>
  </div>
  <settings-site-settings-list id="basicContentList"
      .categoryList="${this.lists_.contentBasic}">
  </settings-site-settings-list>
  <cr-expand-button id="expandContent" class="cr-row"
      ?expanded="${this.contentExpanded_}"
      @expanded-changed="${this.onContentExpandedChanged_}">
    <div>$i18n{siteSettingsContentMore}</div>
  </cr-expand-button>
  <cr-collapse ?opened="${this.contentExpanded_}">
    <settings-site-settings-list id="advancedContentList"
        .categoryList="${this.lists_.contentAdvanced}">
    </settings-site-settings-list>
  </cr-collapse>
  <settings-toggle-button id="unusedSitePermissionsRevocationToggle"
      pref-key="safety_hub.unused_site_permissions_revocation.enabled"
      label="$i18n{safetyHubUnusedSitePermissionsSettingLabel}"
      sub-label="$i18n{safetyHubUnusedSitePermissionsSettingSublabel}">
  </settings-toggle-button>
</settings-subpage>
<!--_html_template_end_-->`;
}
