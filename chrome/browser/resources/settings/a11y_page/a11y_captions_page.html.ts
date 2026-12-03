// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {A11yCaptionsPageElement} from './a11y_captions_page.js';

export function getHtml(this: A11yCaptionsPageElement) {
  return html`<!--_html_template_start_-->
<settings-section page-title="$i18n{captionsTitle}">
<if expr="is_macosx or is_win">
  ${this.enableLiveCaption_ ? html`
    <settings-live-caption></settings-live-caption>
  ` : ''}
  <cr-link-row id="captions" label="$i18n{captionsPreferencesTitle}"
      sub-label="$i18n{captionsPreferencesSubtitle}"
      @click="${this.onCaptionsClick_}"
      button-aria-description="$i18n{opensInNewTab}" external>
  </cr-link-row>
</if>
<if expr="is_linux">
  <cr-link-row id="captions" label="$i18n{captionsTitle}"
      @click="${this.onCaptionsClick_}"
      role-description="$i18n{subpageArrowRoleDescription}">
  </cr-link-row>
</if>
</settings-section>
<!--_html_template_end_-->`;
}
