// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_expand_button/cr_expand_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';

import {AnchorAlignment} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrExpandButtonElement} from '//resources/cr_elements/cr_expand_button/cr_expand_button.js';
import type {CrIconElement} from '//resources/cr_elements/cr_icon/cr_icon.js';
import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {MouseHoverableMixinLit} from '//resources/cr_elements/mouse_hoverable_mixin_lit.js';
import {FocusOutlineManager} from '//resources/js/focus_outline_manager.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {hasKeyModifiers, isRTL} from '//resources/js/util.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './organizer_list_section_header.css.js';
import {getHtml} from './organizer_list_section_header.html.js';

// LINT.IfChange(OrganizerSectionMenuOption)
/**
 * These values are persisted to logs and should not be renumbered or reused.
 * See tools/metrics/histograms/metadata/tab/enums.xml.
 */
export enum OrganizerSectionMenuOption {
  SHOW_SOME = 0,
  SHOW_ALL = 1,
  COUNT = SHOW_ALL + 1,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:OrganizerSectionMenuOption)

export interface OrganizerListSectionHeaderElement {
  $: {
    expandButton: CrExpandButtonElement,
    headerTitle: HTMLElement,
    menu: CrActionMenuElement,
    menuButton: CrIconButtonElement,
    showAllButton: HTMLButtonElement,
    showAllCheck: CrIconElement,
    showSomeButton: HTMLButtonElement,
    showSomeCheck: CrIconElement,
  };
}

const OrganizerListSectionHeaderElementBase =
    MouseHoverableMixinLit(CrLitElement);

export class OrganizerListSectionHeaderElement extends
    OrganizerListSectionHeaderElementBase {
  static get is() {
    return 'organizer-list-section-header';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      disabled: {
        type: Boolean,
        reflect: true,
      },
      expanded: {
        type: Boolean,
        notify: true,
        reflect: true,
      },
      menuOpen_: {
        type: Boolean,
        reflect: true,
      },
      noAnimation: {
        type: Boolean,
      },
      showAll: {
        type: Boolean,
        reflect: true,
      },
      title: {
        type: String,
      },
    };
  }

  accessor disabled: boolean = false;
  accessor expanded: boolean = false;
  protected accessor menuOpen_: boolean = false;
  accessor noAnimation: boolean = false;
  accessor showAll: boolean = false;
  override accessor title: string = '';

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    // Clicking the header label focuses the inner icon button via script, which
    // still triggers :focus-visible; track keyboard vs mouse input so CSS can
    // hide the focus ring on mouse clicks.
    FocusOutlineManager.forDocument(document);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('disabled')) {
      if (this.disabled) {
        this.setAttribute('tabindex', '0');
        this.setAttribute(
            'aria-description',
            loadTimeData.getString('sectionNavigationHint'));
      } else {
        this.removeAttribute('tabindex');
        this.removeAttribute('aria-description');
      }
    }
    if (changedProperties.has('disabled') || changedProperties.has('title')) {
      if (this.disabled && this.title) {
        this.setAttribute('aria-label', this.title);
      } else {
        this.removeAttribute('aria-label');
      }
    }
  }

  override focus() {
    if (this.disabled) {
      super.focus();
    } else {
      this.$.expandButton.focus();
    }
  }

  focusMenuButton() {
    this.$.menuButton.focus();
  }

  isMenuButtonVisible(): boolean {
    return this.expanded && !this.disabled;
  }

  protected getExpandButtonAriaDescription_(): string|null {
    return this.expanded && !this.disabled ?
        loadTimeData.getString('sectionNavigationHint') :
        null;
  }

  protected getMenuAriaLabel_(): string {
    return this.title ? loadTimeData.getStringF('sectionOptions', this.title) :
                        loadTimeData.getString('options');
  }

  protected onExpandButtonKeydown_(e: KeyboardEvent) {
    if (!hasKeyModifiers(e)) {
      const isRtl = isRTL();
      const forwardKey = isRtl ? 'ArrowLeft' : 'ArrowRight';
      const backwardKey = isRtl ? 'ArrowRight' : 'ArrowLeft';

      if (e.key === forwardKey) {
        if (!this.disabled && !this.expanded) {
          this.setExpandedFromUser_(true);
          e.preventDefault();
          e.stopPropagation();
        }
        return;
      }

      if (e.key === backwardKey) {
        if (!this.disabled && this.expanded) {
          this.setExpandedFromUser_(false);
          e.preventDefault();
          e.stopPropagation();
        }
        return;
      }
    }

    if (e.key === 'Tab') {
      if (!e.shiftKey) {
        if (this.isMenuButtonVisible()) {
          this.focusMenuButton();
          e.preventDefault();
          e.stopPropagation();
        } else {
          this.fire('focus-next-section', {sourceEvent: e});
        }
      } else {
        this.fire('focus-previous-section', {sourceEvent: e});
      }
    }
  }

  protected onMenuButtonKeydown_(e: KeyboardEvent) {
    if (e.key === 'Tab') {
      if (!e.shiftKey) {
        this.fire('focus-next-section', {sourceEvent: e});
      } else {
        this.focus();
        e.preventDefault();
        e.stopPropagation();
      }
    }
  }

  protected onExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    if (this.disabled || this.expanded === e.detail.value) {
      return;
    }
    this.setExpandedFromUser_(e.detail.value);
  }

  private setExpandedFromUser_(expanded: boolean) {
    this.expanded = expanded;
    chrome.metricsPrivate.recordUserAction(
        expanded ? 'OrganizerPanel.ExpandSection' :
                   'OrganizerPanel.CollapseSection');
    this.fire('toggle-action', {expanded});
  }

  protected onMenuButtonClick_(e: Event) {
    e.stopPropagation();
    chrome.metricsPrivate.recordUserAction('OrganizerPanel.OpenSectionMenu');
    this.$.menu.showAt(this.$.menuButton, {
      anchorAlignmentY: AnchorAlignment.AFTER_END,
      noOffset: true,
    });
  }

  protected onMenuOpenChanged_(e: CustomEvent<{value: boolean}>) {
    this.menuOpen_ = e.detail.value;
  }

  protected onShowSomeClick_() {
    this.$.menu.close();
    this.fire('menu-action', {option: OrganizerSectionMenuOption.SHOW_SOME});
  }

  protected onShowAllClick_() {
    this.$.menu.close();
    this.fire('menu-action', {option: OrganizerSectionMenuOption.SHOW_ALL});
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'organizer-list-section-header': OrganizerListSectionHeaderElement;
  }
}

customElements.define(
    OrganizerListSectionHeaderElement.is, OrganizerListSectionHeaderElement);
