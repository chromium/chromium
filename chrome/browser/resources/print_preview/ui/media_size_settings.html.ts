// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {MediaSizeSettingsElement} from 'chrome/browser/resources/print_preview/ui/media_size_settings.js';
import {html} from 'third_party/lit/v3_0/lit.rollup.js';

export function getHtml(this: MediaSizeSettingsElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<print-preview-settings-section>
  <span id="media-size-label" slot="title">$i18n{mediaSizeLabel}</span>
  <div slot="controls">
    <print-preview-settings-select aria-label="$i18n{mediaSizeLabel}"
        .capability="${this.capability}" setting-name="mediaSize"
        ?disabled="${this.disabled}">
    </print-preview-settings-select>
  </div>
</print-preview-settings-section>
<!--_html_template_end_-->`;
  // clang-format on
}
