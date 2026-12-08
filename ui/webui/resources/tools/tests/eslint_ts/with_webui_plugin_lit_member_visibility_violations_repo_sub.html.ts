// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'third_party/lit/v3_0/lit.rollup.js';

import type {WithWebuiPluginLitMemberVisibilityViolationsElement} from 'ui/webui/resources/tools/tests/eslint_ts/with_webui_plugin_lit_member_visibility_violations.js';

export function getHtml(
    this: WithWebuiPluginLitMemberVisibilityViolationsElement) {
  return html`
    <div>${this.usedInRepoSubTemplateAccessor_}</div>
    <div>${this.usedInRepoSubTemplateMethod_()}</div>
  `;
}
