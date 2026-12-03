// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_ripple/cr_ripple.js';

import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {Route} from '../router.js';
import {Router} from '../router.js';

import {getCss} from './related_settings_button.css.js';
import {getHtml} from './related_settings_button.html.js';

export interface RelatedSettingsButtonElement {
  $: {
    button: HTMLButtonElement,
    label: HTMLElement,
  };
}

export class RelatedSettingsButtonElement extends CrLitElement {
  static get is() {
    return 'related-settings-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      icon: {type: String},
      label: {type: String},
    };
  }

  accessor icon: string = '';
  accessor label: string = '';

  route: Route|null = null;

  protected onClick_() {
    assert(this.route);
    Router.getInstance().navigateTo(
        this.route, /* dynamicParams= */ undefined, /* removeSearch= */ true);
  }

  protected onMouseenter_() {
    this.$.button.title =
        this.$.label.scrollHeight > this.$.label.clientHeight ? this.label : '';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'related-settings-button': RelatedSettingsButtonElement;
  }
}

customElements.define(
    RelatedSettingsButtonElement.is, RelatedSettingsButtonElement);
