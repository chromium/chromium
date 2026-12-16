// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/cr_elements/i18n_html.js';

import type {ExtensionsDropOverlayElement} from './drop_overlay.js';

export function getHtml(this: ExtensionsDropOverlayElement) {
  return html`
<div id="container">
  <cr-icon icon="cr:chrome-extension-filled"></cr-icon>
  <div id="text">$i18n{dropToInstall}</div>
</div>`;
}
