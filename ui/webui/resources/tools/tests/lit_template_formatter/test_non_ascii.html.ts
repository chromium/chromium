// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

export function getHtml(this: DummyTestElement) {
  return html`<!--_html_template_start_-->
<div>
  <!-- Comment with bullet • -->
  <span> ${this.label}</span>
  <div class="separator">•</div>
  <span>⚠️ 🔒</span>
  <textarea placeholder="• Line 1">• Default</textarea>
  <div>${this.attached ? '✓ Attached' : 'Attach'}</div>
  <!-- lit-template-format-off -->
  <a href="#">View</a><span> • </span><span>${this.email}</span>
  <!-- lit-template-format-on -->
</div>
<!--_html_template_end_-->`;
}
