// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './related_settings_section.css.js';
import {getHtml} from './related_settings_section.html.js';

export class RelatedSettingsSectionElement extends CrLitElement {
  static get is() {
    return 'related-settings-section';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'related-settings-section': RelatedSettingsSectionElement;
  }
}

customElements.define(
    RelatedSettingsSectionElement.is, RelatedSettingsSectionElement);
