// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';
import {getHtml as getRepoSubHtml} from 'ui/webui/resources/tools/tests/eslint_ts/with_webui_plugin_lit_member_visibility_violations_repo_sub.html.js';

import type {WithWebuiPluginLitMemberVisibilityViolationsElement} from './with_webui_plugin_lit_member_visibility_violations.js';
import {getHtml as getSubHtml} from './with_webui_plugin_lit_member_visibility_violations_sub.html.js';

export function getHtml(
    this: WithWebuiPluginLitMemberVisibilityViolationsElement) {
  return html`
    <div>${this.usedProtectedAccessor_}</div>
    <div>${this.usedProtectedProp_}</div>
    <div>${this.usedInNestedExpr_.label}</div>
    <div>${this.usedProtectedMethod_()}</div>
    <button @click="${this.onButtonClick_}"></button>
    ${getSubHtml.bind(this)()}
    ${getRepoSubHtml.bind(this)()}
  `;
}
