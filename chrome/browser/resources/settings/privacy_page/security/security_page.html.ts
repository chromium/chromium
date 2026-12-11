// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {SettingId} from '../../setting_id.mojom-webui.js';

import {SafeBrowsingSetting} from './safe_browsing_types.js';
import {HttpsFirstModeSetting} from './security_page.js';
import type {SettingsSecurityPageElement} from './security_page.js';

export function getHtml(this: SettingsSecurityPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{securityPageTitle}"
    learn-more-url="$i18n{safeBrowsingHelpCenterURL}"
    route-path="${this.routePath}">
  <div id="safeBrowsingSection">
    <h2 class="cr-title-text">$i18n{safeBrowsingSectionLabel}</h2>
    <settings-radio-group id="safeBrowsingRadioGroup" no-set-pref
        data-setting-id="${SettingId.kSafeBrowsing}"
        pref-key="generated.safe_browsing"
        selectable-elements="cr-radio-button, settings-collapse-radio-button"
        @change="${this.onSafeBrowsingRadioChange_}">
      <settings-collapse-radio-button id="safeBrowsingEnhanced"
          name="${SafeBrowsingSetting.ENHANCED}"
          pref-key="generated.safe_browsing" label="$i18n{safeBrowsingEnhanced}"
          sub-label="$i18n{safeBrowsingEnhancedDescUpdated}"
          indicator-aria-label="$i18n{controlledSettingPolicy}"
          expand-aria-label="$i18n{safeBrowsingEnhancedExpandA11yLabel}"
          @expand-clicked="${this.onEnhancedProtectionExpandClicked_}"
          no-automatic-collapse>
        <div slot="collapse">
          <div id="enhancedProtectionDescContainer"
              class="settings-columned-section">
            <div class="column">
              <h3 class="description-header">
                $i18n{columnHeadingWhenOn}
              </h3>
              <ul class="icon-bulleted-list">
                <li>
                  <cr-icon icon="settings20:bar-chart" aria-hidden="true">
                  </cr-icon>
                  <div class="secondary">
                    $i18n{safeBrowsingEnhancedWhenOnBulOne}
                  </div>
                </li>
                <li>
                  <cr-icon icon="settings20:download" aria-hidden="true">
                  </cr-icon>
                  <div class="secondary">
                    $i18n{safeBrowsingEnhancedWhenOnBulTwo}
                  </div>
                </li>
                <li>
                  <cr-icon icon="settings20:gshield" aria-hidden="true">
                  </cr-icon>
                  <div class="secondary">
                    $i18n{safeBrowsingEnhancedWhenOnBulThree}
                  </div>
                </li>
                <li>
                  <cr-icon icon="settings:language" aria-hidden="true">
                  </cr-icon>
                  <div class="secondary">
                    $i18n{safeBrowsingEnhancedWhenOnBulFour}
                  </div>
                </li>
              </ul>
            </div>
            <div class="column">
              <h3 class="description-header">
                $i18n{columnHeadingConsider}
              </h3>
              <ul class="icon-bulleted-list">
                <li>
                  <cr-icon icon="settings20:link"></cr-icon>
                  <div class="cr-secondary-text">
                    $i18n{safeBrowsingEnhancedThingsToConsiderBulOne}
                  </div>
                </li>
                <li>
                  <cr-icon icon="settings20:account-circle"></cr-icon>
                  <div class="cr-secondary-text">
                    $i18n{safeBrowsingEnhancedThingsToConsiderBulTwo}
                  </div>
                </li>
                <li>
                  <cr-icon icon="settings:speed"></cr-icon>
                  <div class="cr-secondary-text">
                    $i18n{safeBrowsingEnhancedThingsToConsiderBulThree}
                  </div>
                </li>
              </ul>
            </div>
          </div>
          <div id="learnMoreLabelContainer"
              @click="${this.onEnhancedProtectionLearnMoreClick_}">
            <div class="cr-secondary-text">
              $i18nRaw{safeBrowsingEnhancedLearnMoreLabel}
            </div>
          </div>
        </div>
      </settings-collapse-radio-button>
      <settings-collapse-radio-button id="safeBrowsingStandard"
          ?no-collapse="${this.hideExtendedReportingRadioButton_}"
          name="${SafeBrowsingSetting.STANDARD}"
          pref-key="generated.safe_browsing" label="$i18n{safeBrowsingStandard}"
          sub-label="${this.getSafeBrowsingStandardSubLabel_()}"
          indicator-aria-label="$i18n{controlledSettingPolicy}"
          expand-aria-label="$i18n{safeBrowsingStandardExpandA11yLabel}"
          @expand-clicked="${this.onStandardProtectionExpandClicked_}"
          no-automatic-collapse>
        <div slot="noSelectionCollapse">
          ${!this.hideExtendedReportingRadioButton_ ? html`
            <settings-toggle-button id="safeBrowsingReportingToggle"
                pref-key="safebrowsing.scout_reporting_enabled"
                label="$i18n{safeBrowsingStandardReportingLabel}"
                sub-label="$i18n{safeBrowsingEnableExtendedReportingDesc}"
                @change="${this.onSafeBrowsingExtendedReportingChange_}"
                ?disabled="${this.getDisabledExtendedSafeBrowsing_()}">
            </settings-toggle-button>
          ` : ''}
        </div>
      </settings-collapse-radio-button>
      <settings-collapse-radio-button id="safeBrowsingDisabled" no-collapse
          name="${SafeBrowsingSetting.DISABLED}"
          pref-key="generated.safe_browsing" label="$i18n{safeBrowsingNone}"
          sub-label="$i18n{safeBrowsingNoneDesc}"
          indicator-aria-label="$i18n{controlledSettingPolicy}">
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
  ${this.enableHttpsFirstModeNewSettings_ ? html`
    <div id="secureConnectionsSection">
      <h2 class="cr-title-text">$i18n{secureConnectionsSectionTitle}</h2>
      <settings-toggle-button id="httpsFirstModeToggle" class="cr-row first"
          data-setting-id="${SettingId.kAlwaysUseSecureConnections}"
          pref-key="generated.https_first_mode_enabled"
          label="$i18n{httpsOnlyModeTitle}"
          sub-label="${this.getHttpsFirstModeSubLabel_()}"
          .numericUncheckedValues="${this.httpsFirstModeUncheckedValues_}"
          .numericCheckedValue="${HttpsFirstModeSetting.ENABLED_BALANCED}">
      </settings-toggle-button>
      <cr-collapse id="httpsFirstModeRadioGroupCollapse"
          ?opened="${this.isHttpsFirstModeExpanded_()}">
        <div class="cr-row continuation https-first-mode-radio-group">
          <settings-radio-group id="httpsFirstModeRadioGroup"
              pref-key="generated.https_first_mode_enabled">
            <controlled-radio-button id="httpsFirstModeEnabledBalanced"
                name="${this.getName_(HttpsFirstModeSetting.ENABLED_BALANCED)}"
                pref-key="generated.https_first_mode_enabled"
                label="$i18n{httpsFirstModeEnabledBalancedLabel}"
                class="list-item">
            </controlled-radio-button>
            <controlled-radio-button id="httpsFirstModeEnabledStrict"
                name="${this.getName_(HttpsFirstModeSetting.ENABLED_FULL)}"
                pref-key="generated.https_first_mode_enabled"
                label="$i18n{httpsFirstModeEnabledStrictLabel}"
                class="list-item">
              <div class="cr-secondary-text">
                $i18n{httpsFirstModeEnabledStrictSubLabel}
              </div>
            </controlled-radio-button>
          </settings-radio-group>
        </div>
      </cr-collapse>
    </div>
  ` : ''}
  <div class="cr-row first">
    <h2 class="cr-title-text">$i18n{advancedPageTitle}</h2>
  </div>
  <settings-toggle-button id="passwordsLeakToggle"
      data-setting-id="${SettingId.kPasswordLeakDetection}"
      label="$i18n{passwordsLeakDetectionLabel}"
      pref-key="generated.password_leak_detection"
      sub-label="${this.getPasswordsLeakToggleSubLabel_()}">
  </settings-toggle-button>
  ${!this.enableHttpsFirstModeNewSettings_ ? html`
    <settings-toggle-button id="httpsOnlyModeToggle"
        data-setting-id="${SettingId.kAlwaysUseSecureConnections}"
        pref-key="generated.https_first_mode_enabled"
        label="$i18n{httpsOnlyModeTitle}"
        sub-label="${this.getHttpsFirstModeSubLabel_()}"
        .numericCheckedValue="${HttpsFirstModeSetting.ENABLED_FULL}">
    </settings-toggle-button>
<if expr="not is_chromeos">
    ${this.showSecureDnsSetting_ ? html`
      <settings-secure-dns id="secureDnsSettingOld"></settings-secure-dns>
    ` : ''}
</if>
  ` : ''}
<if expr="not is_chromeos">
  ${this.enableHttpsFirstModeNewSettings_ && this.showSecureDnsSetting_ ?
      html`
    <settings-secure-dns class="hr" id="secureDnsSettingNew">
    </settings-secure-dns>
  ` : ''}
</if>
<if expr="is_chromeos">
  ${this.showSecureDnsSettingLink_ ? html`
    <cr-link-row id="openChromeOSSecureDnsSettings"
        data-setting-id="${SettingId.kOpenChromeOsSecureDnsSettings}"
        @click="${this.onOpenChromeOsSecureDnsSettingsClick_}"
        label="$i18n{openChromeOSSecureDnsSettingsLabel}" external>
    </cr-link-row>
  ` : ''}
</if>
  <cr-link-row id="javascriptOptimizerSettingLink" class="hr"
      data-setting-id="${SettingId.kSiteSettingsJavascriptOptimizer}"
      @click="${this.onJavascriptOptimizerSettingsClick_}"
      label="$i18n{securityJavascriptOptimizerLinkTitle}"
      sub-label="${this.javascriptOptimizerSubLabel_}"
      role-description="$i18n{subpageArrowRoleDescription}">
  </cr-link-row>
  ${this.enableSecurityKeysSubpage_ ? html`
    <cr-link-row id="securityKeysSubpageTrigger" class="hr"
        label="$i18n{securityKeysTitle}" sub-label="$i18n{securityKeysDesc}"
        @click="${this.onSecurityKeysClick_}"
        role-description="$i18n{subpageArrowRoleDescription}">
    </cr-link-row>
  ` : ''}

  <cr-link-row id="manageCertificatesLinkRow" class="hr"
      data-setting-id="${SettingId.kManageCertificates}"
      role-description="$i18n{subpageArrowRoleDescription}"
      label="$i18n{manageCertificates}"
      sub-label="$i18n{manageCertificatesDescription}"
      @click="${this.onManageCertificatesClick_}" external>
  </cr-link-row>

  <cr-link-row id="advancedProtectionProgramLink" class="hr"
      data-setting-id="${SettingId.kAdvancedProtectionProgram}"
      label="$i18n{advancedProtectionProgramTitle}"
      sub-label="$i18n{advancedProtectionProgramDesc}"
      @click="${this.onAdvancedProtectionProgramLinkClick_}" external>
  </cr-link-row>
  ${this.showDisableSafebrowsingDialog_ ? html`
    <settings-simple-confirmation-dialog
        title-text="$i18n{safeBrowsingDisableDialog}"
        body-text="$i18n{safeBrowsingDisableDialogDesc}"
        confirm-text="$i18n{safeBrowsingDisableDialogConfirm}"
        @close="${this.onDisableSafebrowsingDialogClose_}">
    </settings-simple-confirmation-dialog>
  ` : ''}
</settings-subpage>
<!--_html_template_end_-->`;
}
