// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory} from './actor_task_side_panel.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

export class ActorTaskAppElement extends CrLitElement {
  private actorTaskApi_ = browserProxyFactory.getInstance();

  static get is() {
    return 'actor-task-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  override connectedCallback() {
    super.connectedCallback();
    // `CrLitElement` renders synchronously in `super.connectedCallback()`, so
    // the content is ready to show.
    this.actorTaskApi_.handler.showUI();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-app': ActorTaskAppElement;
  }
}

customElements.define(ActorTaskAppElement.is, ActorTaskAppElement);
