// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getHtml} from './app.html.js';

export class AgentPermissionPromptAppElement extends CrLitElement {
  static get is() {
    return 'agent-permission-prompt-app';
  }

  override render() {
    return getHtml.bind(this)();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'agent-permission-prompt-app': AgentPermissionPromptAppElement;
  }
}

customElements.define(
    AgentPermissionPromptAppElement.is, AgentPermissionPromptAppElement);
