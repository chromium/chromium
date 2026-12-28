// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'cr-expand-button' is a chrome-specific wrapper around a button that toggles
 * between an opened (expanded) and closed state.
 */
import '../cr_icon_button/cr_icon_button.js';
import '../icons.html.js';

import {focusWithoutInk} from '//resources/js/focus_without_ink.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import type {CrIconButtonElement} from '../cr_icon_button/cr_icon_button.js';

import {getCss} from './cr_expand_button.css.js';
import {getHtml} from './cr_expand_button.html.js';

export enum CrExpandButtonDirection {
  UP = 'up',
  DOWN = 'down',
  LEFT = 'left',
  RIGHT = 'right',
}

export interface CrExpandButtonElement {
  $: {
    icon: CrIconButtonElement,
  };
}

export class CrExpandButtonElement extends CrLitElement {
  static get is() {
    return 'cr-expand-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * If true, the button is in the expanded state and the chevron points in
       * the `collapseDirection`. If false, the chevron points in the
       * `expandDirection`.
       */
      expanded: {
        type: Boolean,
        notify: true,
      },

      /**
       * If true, the chevron icon will not animate when `expanded` or direction
       * changes.
       */
      noAnimation: {
        type: Boolean,
        reflect: true,
      },

      /**
       * If true, the button will be disabled and grayed out.
       */
      disabled: {
        type: Boolean,
        reflect: true,
      },

      /** A11y description and label to forward to the icon button */
      ariaDescription: {type: String},
      ariaLabel: {type: String},

      tabIndex: {type: Number},

      /**
       * The direction the chevron points when collapsed (`expanded` is false).
       * Horizontal directions (`left` and `right`) are mirrored in RTL.
       */
      expandDirection: {type: String},

      /**
       * The direction the chevron points when expanded (`expanded` is true).
       * Horizontal directions (`left` and `right`) are mirrored in RTL.
       */
      collapseDirection: {type: String},

      expandTitle: {type: String},
      collapseTitle: {type: String},
    };
  }

  accessor expanded: boolean = false;
  accessor noAnimation: boolean = false;
  accessor disabled: boolean = false;
  override accessor ariaDescription: string|null = null;
  override accessor ariaLabel: string = '';
  accessor expandDirection: CrExpandButtonDirection =
      CrExpandButtonDirection.DOWN;
  accessor collapseDirection: CrExpandButtonDirection =
      CrExpandButtonDirection.UP;
  accessor expandTitle: string|undefined;
  accessor collapseTitle: string|undefined;
  override accessor tabIndex: number = 0;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('expanded') ||
        changedProperties.has('collapseTitle') ||
        changedProperties.has('expandTitle')) {
      this.title =
          (this.expanded ? this.collapseTitle : this.expandTitle) || '';
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.addEventListener('click', this.toggleExpand_);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('ariaLabel')) {
      this.onAriaLabelChange_();
    }

    if (this.noAnimation &&
        (changedProperties.has('noAnimation') ||
         changedProperties.has('expanded') ||
         changedProperties.has('expandDirection') ||
         changedProperties.has('collapseDirection'))) {
      // Flush any pending transform change while `no-animation` is active so
      // re-enabling animations later does not transition an already-committed
      // state change.
      const crIcon = this.$.icon.shadowRoot.querySelector('cr-icon');
      if (crIcon) {
        getComputedStyle(crIcon).getPropertyValue('transform');
      }
    }
  }

  override focus(options?: FocusOptions) {
    this.$.icon.focus(options);
  }

  protected getIconDirection_(): CrExpandButtonDirection {
    return this.expanded ? this.collapseDirection : this.expandDirection;
  }

  protected getAriaExpanded_(): string {
    return this.expanded ? 'true' : 'false';
  }

  private onAriaLabelChange_() {
    if (this.ariaLabel) {
      this.$.icon.removeAttribute('aria-labelledby');
      this.$.icon.setAttribute('aria-label', this.ariaLabel);
    } else {
      this.$.icon.removeAttribute('aria-label');
      this.$.icon.setAttribute('aria-labelledby', 'label');
    }
  }

  private toggleExpand_(event: Event) {
    // Prevent |click| event from bubbling. It can cause parents of this
    // elements to erroneously re-toggle this control.
    event.stopPropagation();
    event.preventDefault();

    this.scrollIntoViewIfNeeded();
    this.expanded = !this.expanded;
    focusWithoutInk(this.$.icon);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-expand-button': CrExpandButtonElement;
  }
}

customElements.define(CrExpandButtonElement.is, CrExpandButtonElement);
