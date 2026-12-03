// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {RelatedSettingsSectionElement} from './related_settings_section.js';

export function getHtml(this: RelatedSettingsSectionElement) {
  return html`<!--_html_template_start_-->
<h2 id="title" class="section-header">$i18n{relatedSettingsTitle}</h2>
<div id="grid">
  <slot></slot>
</div>
<!--_html_template_end_-->`;
}
