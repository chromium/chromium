// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {AppearanceElement} from './appearance.js';

export function getHtml(this: AppearanceElement) {
  return html`<!--_html_template_start_-->
<customize-chrome-theme-snapshot id="themeSnapshot" role="button" tabindex="0"
    @keydown="${this.onThemeSnapshotKeydown_}"
    @edit-theme-click="${this.onEditThemeClick_}"
    ?hidden="${!this.showThemeSnapshot_}">
</customize-chrome-theme-snapshot>
<customize-chrome-hover-button id="thirdPartyThemeLinkButton"
    class="link-out-button theme-button" ?hidden="${!this.thirdPartyThemeId_}"
    @click="${this.onThirdPartyThemeLinkButtonClick_}"
    label="${this.thirdPartyThemeName_}"
    label-description="$i18n{currentTheme}">
</customize-chrome-hover-button>
<customize-chrome-hover-button id="uploadedImageButton" class="theme-button"
    ?hidden="${!this.showUploadedImageButton_}"
    @click="${this.onUploadedImageButtonClick_}"
    label="$i18n{yourUploadedImage}" label-description="$i18n{currentTheme}">
</customize-chrome-hover-button>
<customize-chrome-hover-button id="searchedImageButton" class="theme-button"
    ?hidden="${!this.showSearchedImageButton_}"
    @click="${this.onSearchedImageButtonClick_}"
    label="$i18n{yourSearchedImage}" label-description="$i18n{currentTheme}">
</customize-chrome-hover-button>
${this.showManagedButton_ ? html`
  <customize-chrome-hover-button id="thirdPartyManageLinkButton"
      aria-button-label="${
          this.i18n('newTabPageManagedByA11yLabel', this.managedByName_)}"
      class="link-out-button theme-button"
      @click="${this.onNewTabPageManageByButtonClick_}"
      label="${this.managedByName_}" label-description="${this.managedByDesc_}">
  </customize-chrome-hover-button>
` : ''}
<div id="editButtonsContainer" ?hidden="${!this.showEditTheme_}">
  <cr-button id="editThemeButton" @click="${this.onEditThemeClick_}"
      class="floating-button">
    <div id="editThemeIcon" class="cr-icon edit-theme-icon" slot="prefix-icon"
        ?hidden="${this.wallpaperSearchButtonEnabled_}">
    </div>
    ${this.editThemeButtonText_}
  </cr-button>
  ${this.wallpaperSearchButtonEnabled_ ? html`
    <cr-button id="wallpaperSearchButton"
        @click="${this.onWallpaperSearchClick_}" class="floating-button">
      <div id="wallpaperSearchIcon" class="cr-icon edit-theme-icon"
          slot="prefix-icon">
      </div>
      $i18n{wallpaperSearchTileLabel}
    </cr-button>
  ` : ''}
</div>
<hr class="sp-hr" ?hidden="${!this.showEditTheme_}">
<customize-color-scheme-mode></customize-color-scheme-mode>
<cr-theme-color-picker id="chromeColors" ?hidden="${!this.showColorPicker_}">
</cr-theme-color-picker>
<hr class="sp-hr" ?hidden="${!this.showBottomDivider_}">
<div id="followThemeToggle" class="sp-card-content"
    @click="${this.followThemeRowClickable_ ?
        this.onFollowThemeToggleClick_ :
        nothing}"
    ?hidden="${!this.showDeviceThemeToggle_}">
  <div id="followThemeToggleTitle"
      aria-hidden="${this.followThemeRowClickable_ ? 'true' : nothing}">
    $i18n{followThemeToggle}
  </div>
  <cr-toggle id="followThemeToggleControl" title="$i18n{followThemeToggle}"
      ?checked="${!!this.theme_ && this.theme_.followDeviceTheme}"
      @change="${this.onFollowThemeToggleChange_}">
  </cr-toggle>
</div>
${this.customizeChromeRefreshEnabled_ ? html`
  <cr-button id="setClassicChromeButton" class="floating-button"
      ?hidden="${!this.showClassicChromeButton_}"
      @click="${this.onSetClassicChromeClick_}">
    <div id="setClassicChromeIcon" class="cr-icon edit-theme-icon"
        slot="prefix-icon">
    </div>
    $i18n{resetToClassicChrome}
  </cr-button>
` : html`
  <customize-chrome-hover-button id="setClassicChromeButton"
      ?hidden="${!this.showClassicChromeButton_}"
      label="$i18n{resetToClassicChrome}"
      @click="${this.onSetClassicChromeClick_}">
  </customize-chrome-hover-button>
`}
${this.showManagedDialog_ ? html`
  <managed-dialog @close="${this.onManagedDialogClose_}"
      title="$i18n{managedColorsTitle}" body="$i18n{managedColorsBody}">
  </managed-dialog>
` : ''}
<!--_html_template_end_-->`;
}
