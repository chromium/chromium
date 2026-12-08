// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '/strings.m.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {getContextMenuPosition, getEventDispositionFlags, HelpBubbleAnchorMixin, PressHandler, roundedIconsEnabled} from '/shared/toolbar_button.js';
import {ContextMenuType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {HomeControlState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import {getHtml} from './home_button.html.js';
import type {OverflowableButtonState} from './overflowable_button.js';
import {OverflowableButtonMixin} from './overflowable_button.js';
import {getCss} from './toolbar_button.css.js';

const HomeButtonElementBase =
    HelpBubbleAnchorMixin(OverflowableButtonMixin(CrLitElement));

export class HomeButtonElement extends HomeButtonElementBase {
  static get is() {
    return 'home-button';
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
      touchUi: {type: Boolean},
    };
  }

  override accessor state: HomeControlState&OverflowableButtonState = {
    // These fields are from OverflowableButtonState (in addition to
    // HomeControlState), and are used by OverflowableButtonMixin.
    shouldBeShown: false,
    isContextMenuVisible: false,
  };

  accessor touchUi: boolean = false;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('state')) {
      this.pressHandler_.onContextMenuVisibilityChanged(
          this.state.isContextMenuVisible);
    }
  }

  protected pressHandler_: PressHandler = new PressHandler(
      this.onLongPress_.bind(this), this.onShortPress_.bind(this));

  protected getLabel_(): string {
    return loadTimeData.getString('homeButtonAccName');
  }
  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(
        loadTimeData.getString('homeButtonTooltip'));
  }

  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();

  private onLongPress_(source: MenuSourceType) {
    this.browserProxy_.toolbarUIHandler.showContextMenu(
        ContextMenuType.kHome, getContextMenuPosition(this), source,
        /*showMenuToken=*/ null);
  }

  private onShortPress_(e: PointerEvent) {
    TrackedElementManager.getInstance().notifyElementActivated(this);
    const flags = getEventDispositionFlags(e);
    this.browserProxy_.browserControlsHandler.navigateHome(flags);
  }

  protected onClick_(e: PointerEvent) {
    // Only keyboard `click` (Enter/Space) are handled here, which triggers a
    // left-click equivalent. Keyboard 'click' has detail === 0.
    if (e.detail === 0) {
      this.onShortPress_(e);
    }
  }

  protected onDragEnter_(e: DragEvent) {
    if (e.dataTransfer && e.dataTransfer.types.includes('Files')) {
      e.preventDefault();
    }
  }

  protected onDragOver_(e: DragEvent) {
    if (e.dataTransfer &&
        (e.dataTransfer.types.includes('text/uri-list') ||
         e.dataTransfer.types.includes('text/plain') ||
         e.dataTransfer.types.includes('Files'))) {
      e.preventDefault();
      e.dataTransfer.dropEffect = 'copy';
    }
  }

  protected onDrop_(e: DragEvent) {
    e.preventDefault();
    e.stopPropagation();
    if (!e.dataTransfer) {
      return;
    }

    // A type can be present with empty data, e.g. setData(type, ''). Fall
    // through to the other types then.
    if (e.dataTransfer.types.includes('Files')) {
      this.browserProxy_.toolbarUIHandler.onHomeButtonDropFile({x: e.clientX, y: e.clientY});
    } else if (
        e.dataTransfer.types.includes('text/uri-list') &&
        e.dataTransfer.getData('text/uri-list')) {
      this.browserProxy_.toolbarUIHandler.onHomeButtonDropUrl();
    } else if (e.dataTransfer.types.includes('text/plain')) {
      // Dropped text never sets the home page. The browser applies home
      // button specific platform policy, and may then search for it or
      // navigate to it.
      const text = e.dataTransfer.getData('text/plain');
      if (text) {
        this.browserProxy_.toolbarUIHandler.onHomeButtonDropText(text);
      }
    }
  }

  protected getIronIcon_(): string {
    if (roundedIconsEnabled()) {
      return 'webui-toolbar:home';
    } else {
      return this.touchUi ? 'webui-toolbar:navigate_home_touch_old' :
                            'webui-toolbar:navigate_home_chrome_refresh_old';
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'home-button': HomeButtonElement;
  }
}

customElements.define(HomeButtonElement.is, HomeButtonElement);
