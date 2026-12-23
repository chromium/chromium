// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './icons.html.js';
import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';

import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../i18n_setup.js';

import {getCss} from './module_header.css.js';
import {getHtml} from './module_header.html.js';

const MENU_TOP_OFFSET_PX = 6;
const SELECTABLE_MENU_ITEM_QUERY =
    '.dropdown-item:not([hidden]):not([disabled])';

export interface MenuItem {
  action: string;
  icon: string;
  text: string;
}

export interface WidgetResizeOption {
  colSpan: number;
  rowSpan: number;
  disabled: boolean;
  selected: boolean;
}

export interface WidgetResizeMenuState {
  // Empty when the widget cannot be resized.
  options: WidgetResizeOption[];
}

export type WidgetResizeStateRequestEvent =
    CustomEvent<{setState: (state: WidgetResizeMenuState) => void}>;
export type WidgetResizeRequestEvent =
    CustomEvent<{colSpan: number, rowSpan: number}>;

export interface ModuleHeaderElement {
  $: {
    actionMenu: CrActionMenuElement,
    menuButton: HTMLElement,
    title: HTMLElement,
  };
}

const ModuleHeaderElementBase = I18nMixinLit(CrLitElement);

/** Element that displays a header inside a module.  */
export class ModuleHeaderElement extends ModuleHeaderElementBase {
  static get is() {
    return 'ntp-module-header';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      headerText: {type: String},
      moreActionsText: {type: String},
      menuItems: {type: Array},
      hideCustomize: {type: Boolean},
      resizeState_: {type: Object, state: true},
      hasTitleActions_: {
        type: Boolean,
        reflect: true,
        attribute: 'has-title-actions',
      },
    };
  }

  accessor headerText: string|null = null;
  accessor menuItems: MenuItem[] = [];
  accessor moreActionsText: string = '';
  accessor hideCustomize: boolean = false;
  protected accessor resizeState_: WidgetResizeMenuState|null = null;
  protected accessor hasTitleActions_: boolean = false;
  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');

  override connectedCallback() {
    super.connectedCallback();
    this.toggleAttribute(
        'widget-platform-enabled', this.widgetPlatformEnabled_);
  }

  protected getSizeOptionText_(option: WidgetResizeOption): string {
    return this.i18n(
        'moduleHeaderCardSizeOption', option.colSpan, option.rowSpan);
  }

  protected getSizeOptionAriaLabel_(option: WidgetResizeOption): string {
    return this.i18n(
        'moduleHeaderCardSizeOptionAriaLabel', option.colSpan, option.rowSpan);
  }

  protected onButtonClick_(e: Event) {
    const action = (e.currentTarget as HTMLElement).dataset['action'];
    assert(action);
    e.stopPropagation();
    this.$.actionMenu.close();
    if (action === 'customize-module') {
      this.dispatchEvent(
          new Event('customize-module', {bubbles: true, composed: true}));
    } else {
      this.dispatchEvent(
          new Event(`${action}-button-click`, {bubbles: true, composed: true}));
    }
  }

  protected onSizeOptionClick_(e: Event) {
    const button = e.currentTarget as HTMLButtonElement;
    if (!this.widgetPlatformEnabled_ || button.disabled) {
      return;
    }
    const colSpan = Number(button.dataset['colSpan']);
    const rowSpan = Number(button.dataset['rowSpan']);
    assert(Number.isInteger(colSpan) && Number.isInteger(rowSpan));
    const option = this.resizeState_?.options.find(
        item => item.colSpan === colSpan && item.rowSpan === rowSpan);
    if (!option || option.disabled) {
      return;
    }
    e.stopPropagation();
    this.$.actionMenu.close();
    this.fire('widget-resize-request', {colSpan, rowSpan});
  }

  protected onSizeOptionsKeydown_(e: KeyboardEvent) {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey ||
        (e.key !== 'ArrowLeft' && e.key !== 'ArrowRight')) {
      return;
    }
    const group = e.currentTarget as HTMLElement;
    const options = Array.from(group.querySelectorAll<HTMLButtonElement>(
        'button.size-option:not([disabled])'));
    if (options.length === 0) {
      return;
    }
    const active = this.shadowRoot.activeElement as HTMLButtonElement | null;
    const currentIndex = active ? options.indexOf(active) : -1;
    if (currentIndex === -1) {
      return;
    }
    e.preventDefault();
    e.stopPropagation();
    const isRtl = getComputedStyle(this).direction === 'rtl';
    const isForward = isRtl ? e.key === 'ArrowLeft' : e.key === 'ArrowRight';
    const nextIndex =
        (currentIndex + (isForward ? 1 : -1) + options.length) % options.length;
    options[nextIndex]!.focus();
  }

  protected onActionMenuKeydown_(e: KeyboardEvent) {
    if (!this.widgetPlatformEnabled_ || e.altKey || e.ctrlKey || e.metaKey ||
        e.shiftKey || (e.key !== 'Home' && e.key !== 'End')) {
      return;
    }
    const items = Array.from(this.$.actionMenu.querySelectorAll<HTMLElement>(
        SELECTABLE_MENU_ITEM_QUERY));
    if (items.length === 0) {
      return;
    }
    e.preventDefault();
    e.stopPropagation();
    const target = e.key === 'Home' ? items[0]! : items[items.length - 1]!;
    target.focus();
  }

  // Updated imperatively on open-changed to avoid an unnecessary Lit re-render
  // of the header whenever the menu opens or closes.
  protected onActionMenuOpenChanged_(e: CustomEvent<{value: boolean}>) {
    // Ignore the initial open-changed fired synchronously while stamping
    // <cr-action-menu> before this.$ is ready (#menuButton starts collapsed).
    if (!this.hasUpdated) {
      return;
    }
    this.$.menuButton.setAttribute('aria-expanded', String(e.detail.value));
  }

  protected onTitleActionsSlotchange_(e: Event) {
    const slot = e.target as HTMLSlotElement;
    this.hasTitleActions_ = slot.assignedElements({flatten: true}).length > 0;
  }

  protected async onMenuButtonClick_(e: Event) {
    if (!this.widgetPlatformEnabled_) {
      this.$.actionMenu.showAt(e.target as HTMLElement);
      return;
    }
    const menuButton = e.currentTarget as HTMLElement;
    if (this.$.actionMenu.open) {
      this.$.actionMenu.close();
      return;
    }
    this.requestResizeState_();
    if (this.isUpdatePending) {
      await this.updateComplete;
      if (!this.isConnected || this.$.actionMenu.open) {
        return;
      }
    }
    // Pass scroll-invariant height offset instead of `top` so
    // `cr-action-menu.showAt()` uses the post-scroll anchor rect after
    // `scrollIntoViewIfNeeded()`.
    this.$.actionMenu.showAt(menuButton, {
      anchorAlignmentX: AnchorAlignment.BEFORE_END,
      anchorAlignmentY: AnchorAlignment.AFTER_END,
      noOffset: true,
      height: menuButton.getBoundingClientRect().height + MENU_TOP_OFFSET_PX,
    });
  }

  private requestResizeState_() {
    const result: {state: WidgetResizeMenuState|null} = {state: null};
    this.fire('widget-resize-state-request', {
      setState: (state: WidgetResizeMenuState) => {
        result.state = state;
      },
    });
    this.resizeState_ =
        result.state && result.state.options.length > 0 ? result.state : null;
  }

  protected showDivider_(): boolean {
    return this.menuItems?.length > 0;
  }

  protected getEditIcon_(): string {
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'modules:edit' :
        'modules:edit-old';
  }

  protected getTuneIcon_(): string {
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'modules:tune' :
        'modules:tune-old';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-module-header': ModuleHeaderElement;
  }
  interface HTMLElementEventMap {
    'widget-resize-request': WidgetResizeRequestEvent;
    'widget-resize-state-request': WidgetResizeStateRequestEvent;
  }
}

customElements.define(ModuleHeaderElement.is, ModuleHeaderElement);
