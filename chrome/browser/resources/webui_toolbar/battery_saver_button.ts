// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '/strings.m.js';
import './icons.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {getContextMenuPosition, getContextMenuSourceType, HelpBubbleAnchorMixin} from '/shared/toolbar_button.js';
import {ContextMenuType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {BatterySaverControlState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {getHtml} from './battery_saver_button.html.js';
import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import type {OverflowableButtonState} from './overflowable_button.js';
import {OverflowableButtonMixin} from './overflowable_button.js';
import {getCss} from './toolbar_button.css.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

export interface BatterySaverButtonElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

const BatterySaverButtonElementBase =
    HelpBubbleAnchorMixin(OverflowableButtonMixin(CrLitElement));

export class BatterySaverButtonElement extends BatterySaverButtonElementBase {
  static get is() {
    return 'battery-saver-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      ...super.properties,
      state: {type: Object},
    };
  }

  override accessor state: BatterySaverControlState&OverflowableButtonState = {
    // These fields are from OverflowableButtonState (in addition to
    // BatterySaverControlState), and are used by OverflowableButtonMixin.
    shouldBeShown: false,
    preventOverflow: false,
  };

  protected getLabel_(): string {
    return loadTimeData.getString('batterySaverButtonAccName');
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(
        loadTimeData.getString('batterySaverButtonTooltip'));
  }

  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();

  protected onClick_(e: MouseEvent) {
    TrackedElementManager.getInstance().notifyElementActivated(this);
    this.browserProxy_.toolbarUIHandler.showContextMenu(
        ContextMenuType.kBatterySaver, getContextMenuPosition(this),
        getContextMenuSourceType(e), /*showMenuToken=*/ null);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'battery-saver-button': BatterySaverButtonElement;
  }
}

customElements.define(BatterySaverButtonElement.is, BatterySaverButtonElement);
