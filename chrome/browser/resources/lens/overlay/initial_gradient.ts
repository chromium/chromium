// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './initial_gradient.css.js';
import {getHtml} from './initial_gradient.html.js';

/*
 * Element responsible for showing an initial gradient.
 */
export class InitialGradientElement extends CrLitElement {
  static get is() {
    return 'initial-gradient';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      scrimVisible: {
        type: Boolean,
        reflect: true,
      },
      shouldHideScrim: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  // Whether or not the gradient scrim is visible.
  protected accessor scrimVisible: boolean = false;
  // Whether or not to prevent rendering the scrim. This uses CSS to
  // set the visibility to 0 which is required because transitioning the
  // opacity to 0 does not always completely fade out the gradient.
  protected accessor shouldHideScrim: boolean = false;

  setScrimVisible() {
    this.scrimVisible = true;
  }

  triggerHideScrimAnimation() {
    this.scrimVisible = false;
    this.shouldHideScrim = true;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'initial-gradient': InitialGradientElement;
  }
}

customElements.define(InitialGradientElement.is, InitialGradientElement);
