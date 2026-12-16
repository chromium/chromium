// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
import 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
import '/strings.m.js';
import './button_label.js';

import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './presets.css.js';
import {getHtml} from './presets.html.js';
import type {BrowserProxy, PresetDetails, WidgetPlatformState} from './widget_platform.mojom-webui.js';
import {browserProxyFactory} from './widget_platform.mojom-webui.js';

export interface PresetsElement {
  $: {
    menu: CrActionMenuElement,
  };
}

const PresetsElementBase = I18nMixinLit(CrLitElement);

export class PresetsElement extends PresetsElementBase {
  static get is() {
    return 'customize-chrome-presets';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      presets_: {type: Array},
      activePresetId_: {type: String},
    };
  }

  protected accessor presets_: PresetDetails[] = [];
  protected accessor activePresetId_: string|undefined = undefined;

  private apiProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private listenerIds_: number[] = [];
  private menuPresetId_: string|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.listenerIds_ = [
      this.apiProxy_.callbackRouter.setWidgetPresetDetails.addListener(
          (presets: PresetDetails[]) => {
            this.presets_ = presets;
          }),
      this.apiProxy_.callbackRouter.setWidgetPlatformState.addListener(
          (state: WidgetPlatformState) => {
            this.activePresetId_ = state.activePresetId ?? undefined;
          }),
    ];
    this.apiProxy_.handler.updateWidgetPlatformState();
    this.apiProxy_.handler.updatePresetDetails();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    for (const id of this.listenerIds_) {
      assert(this.apiProxy_.callbackRouter.removeListener(id));
    }
    this.listenerIds_ = [];
  }

  private selectPreset_(presetId: string|undefined) {
    if (!presetId || presetId === this.activePresetId_) {
      return;
    }
    this.activePresetId_ = presetId;
    this.apiProxy_.handler.setActiveWidgetPreset(
        presetId, /*previewing=*/ false);
  }

  private focusPresetRadio_(presetId: string) {
    const radio =
        Array.from(this.shadowRoot.querySelectorAll('cr-radio-button'))
            .find(button => button.name === presetId);
    assert(radio);
    focusWithoutInk(radio);
  }

  protected onRadioSelectionSelectedChanged_(
      e: CustomEvent<{value: string | undefined}>) {
    this.selectPreset_(e.detail.value);
  }

  protected onOptionClick_(e: Event) {
    const presetId = (e.currentTarget as HTMLElement).dataset['presetId'];
    this.selectPreset_(presetId);
  }

  protected onMoreActionsClick_(e: Event) {
    e.stopPropagation();
    const button = e.currentTarget as HTMLElement;
    const presetId = button.dataset['presetId'];
    assert(presetId);
    this.menuPresetId_ = presetId;
    this.$.menu.showAt(button, {
      anchorAlignmentY: AnchorAlignment.AFTER_END,
      noOffset: true,
    });
  }

  protected onResetToDefaultClick_() {
    this.$.menu.close();
    const preset = this.presets_.find(item => item.id === this.menuPresetId_);
    assert(preset);
    this.apiProxy_.handler.resetWidgetPreset(preset.id);
    getAnnouncerInstance().announce(
        this.i18n('presetResetToDefaultAnnouncement', preset.label));
    this.focusPresetRadio_(preset.id);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'customize-chrome-presets': PresetsElement;
  }
}

customElements.define(PresetsElement.is, PresetsElement);
