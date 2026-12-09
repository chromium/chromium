// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import './browse_widgets_icons.html.js';

import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit} from '../../i18n_setup.js';

import {getCss} from './browse_widgets.css.js';
import {getHtml} from './browse_widgets.html.js';

export interface BrowseWidgetsElement {
  $: {
    art: SVGSVGElement,
    browseButton: HTMLElement,
    closeButton: CrIconButtonElement,
    container: HTMLElement,
    copy: HTMLElement,
    description: HTMLElement,
  };
}

const BrowseWidgetsElementBase = I18nMixinLit(CrLitElement);

/**
 * Widget card shown on the New Tab Page until dismissed, inviting the user to
 * browse widgets in Customize Chrome.
 */
export class BrowseWidgetsElement extends BrowseWidgetsElementBase {
  static get is() {
    return 'ntp-browse-widgets';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      showBackgroundImage: {type: Boolean, reflect: true},
      showHeading: {type: Boolean},
    };
  }

  accessor showBackgroundImage: boolean = false;
  accessor showHeading: boolean = true;

  protected onContainerClick_() {
    this.fire('browse-widgets-click');
  }

  protected onContainerKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter' || e.key === ' ') {
      e.preventDefault();
      this.fire('browse-widgets-click');
    }
  }

  protected onCloseClick_(e: Event) {
    e.stopPropagation();
    this.fire('dismiss-click');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-browse-widgets': BrowseWidgetsElement;
  }
}

customElements.define(BrowseWidgetsElement.is, BrowseWidgetsElement);
