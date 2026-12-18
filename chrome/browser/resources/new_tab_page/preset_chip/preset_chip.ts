// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './icons.html.js';

import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {TrackedElementManager} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {WidgetPlatformProxy} from '../modules/widget_platform/widget_platform_proxy.js';

import {getCss} from './preset_chip.css.js';
import {getHtml} from './preset_chip.html.js';

const MENU_TOP_OFFSET_PX = 6;

export interface PresetItem {
  id: string;
  label: string;
  edited?: boolean;
}

const PresetChipElementBase = I18nMixinLit(CrLitElement);

/**
 * Displays the active New Tab Page layout preset chip and its selection menu.
 */
export class PresetChipElement extends PresetChipElementBase {
  static get is() {
    return 'ntp-preset-chip';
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
      presets: {type: Array},
      activePresetId: {type: String},
      menuOpen_: {type: Boolean, state: true},
    };
  }

  accessor showBackgroundImage: boolean = false;
  accessor presets: PresetItem[] = [];
  accessor activePresetId: string = '';
  protected accessor menuOpen_: boolean = false;

  private removeStateListener_: (() => void)|null = null;
  private removePresetDetailsListener_: (() => void)|null = null;

  override connectedCallback() {
    super.connectedCallback();
    const proxy = WidgetPlatformProxy.getInstance();
    this.removeStateListener_ = proxy.addStateListener(state => {
      this.activePresetId = state.activePresetId ?? '';
    });
    this.removePresetDetailsListener_ =
        proxy.addPresetDetailsListener(presets => {
          this.presets =
              presets.map(({id, label, edited}) => ({id, label, edited}));
        });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.removePresetDetailsListener_?.();
    this.removePresetDetailsListener_ = null;
    this.removeStateListener_?.();
    this.removeStateListener_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('presets') && this.presets.length === 0) {
      this.menuOpen_ = false;
    }
  }

  private getMenu_(): CrActionMenuElement|null {
    return this.shadowRoot.querySelector<CrActionMenuElement>('#presetsMenu');
  }

  private getActivePreset_(): PresetItem|undefined {
    return this.presets.find(preset => preset.id === this.activePresetId) ??
        this.presets[0];
  }

  private getActivePresetId_(): string {
    return this.getActivePreset_()?.id ?? '';
  }

  protected getActivePresetLabel_(): string {
    return this.getActivePreset_()?.label ?? '';
  }

  protected getChipAriaLabel_(): string {
    return this.i18n('presetChipAriaLabel', this.getActivePresetLabel_());
  }

  protected isPresetActive_(presetId: string): boolean {
    const activePresetId = this.getActivePresetId_();
    return activePresetId !== '' && activePresetId === presetId;
  }

  protected onChipClick_() {
    const button =
        this.shadowRoot.querySelector<HTMLButtonElement>('#presetButton');
    const menu = this.getMenu_();
    if (!button || !menu) {
      return;
    }
    if (menu.open) {
      menu.close();
      this.menuOpen_ = false;
      return;
    }
    TrackedElementManager.getInstance().notifyElementActivated(button);
    const rect = button.getBoundingClientRect();
    menu.showAt(button, {
      anchorAlignmentX: AnchorAlignment.AFTER_START,
      anchorAlignmentY: AnchorAlignment.AFTER_END,
      noOffset: true,
      top: rect.top + MENU_TOP_OFFSET_PX,
    });
    this.menuOpen_ = true;
  }

  protected onMenuClose_() {
    this.menuOpen_ = false;
  }

  protected onPresetRowClick_(e: Event) {
    const presetId = (e.currentTarget as HTMLElement).dataset['presetId'];
    if (!presetId) {
      return;
    }
    this.getMenu_()?.close();
    this.menuOpen_ = false;
    WidgetPlatformProxy.getInstance().handler.setActiveWidgetPreset(
        presetId, /*previewing=*/ false);
  }

  protected onManagePresetsClick_() {
    this.getMenu_()?.close();
    this.menuOpen_ = false;
    this.fire('manage-presets-click');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-preset-chip': PresetChipElement;
  }
}

customElements.define(PresetChipElement.is, PresetChipElement);
