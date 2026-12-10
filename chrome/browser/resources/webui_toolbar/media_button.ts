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
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {getContextMenuPosition, HelpBubbleAnchorMixin, HighlightTracker, PressHandler} from '/shared/toolbar_button.js';
import {ContextMenuType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {MediaControlState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import {getHtml} from './media_button.html.js';
import type {OverflowableButtonState} from './overflowable_button.js';
import {OverflowableButtonMixin} from './overflowable_button.js';
import {getCss} from './toolbar_button.css.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

export interface MediaButtonElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

const MediaButtonElementBase =
    HelpBubbleAnchorMixin(OverflowableButtonMixin(CrLitElement));

export class MediaButtonElement extends MediaButtonElementBase {
  static get is() {
    return 'media-button';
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

  override accessor state: MediaControlState&OverflowableButtonState = {
    enabled: true,

    // These fields are from OverflowableButtonState (in addition to
    // MediaControlState), and are used by OverflowableButtonMixin.
    shouldBeShown: false,
    isContextMenuVisible: false,
    preventOverflow: false,
  };

  protected pressHandler_: PressHandler = new PressHandler(
      this.onLongPress_.bind(this), this.onShortPress_.bind(this));

  // Like native MediaToolbarButtonView, whose accessible name comes from its
  // tooltip. Unlike the tooltip, the name isn't cleared during an IPH, as
  // native Button::OnTooltipTextChanged() keeps the name when the tooltip
  // becomes empty.
  protected getLabel_(): string {
    return loadTimeData.getString('mediaButtonTooltip');
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(
        loadTimeData.getString('mediaButtonTooltip'));
  }

  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();

  highlightTracker: HighlightTracker = new HighlightTracker();

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('state')) {
      this.pressHandler_.onContextMenuVisibilityChanged(
          this.state.isContextMenuVisible);
    }
  }

  private onLongPress_(source: MenuSourceType) {
    this.browserProxy_.toolbarUIHandler.showContextMenu(
        ContextMenuType.kMedia, getContextMenuPosition(this), source,
        /*showMenuToken=*/ null);
  }

  private onShortPress_(e: PointerEvent) {
    if (!this.highlightTracker.shouldSkipClick(e)) {
      TrackedElementManager.getInstance().notifyElementActivated(this);
      this.browserProxy_.toolbarUIHandler.onMediaButtonClicked();
    }
  }

  protected onClick_(e: PointerEvent) {
    // Only keyboard `click` (Enter/Space) are handled here, which triggers a
    // left-click equivalent. Keyboard 'click' has detail === 0.
    if (e.detail === 0) {
      this.onShortPress_(e);
    }
  }

  protected onPointerdown_(e: PointerEvent) {
    this.highlightTracker.onPointerdown(e);
    this.pressHandler_.onPointerdown(e);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'media-button': MediaButtonElement;
  }
}

customElements.define(MediaButtonElement.is, MediaButtonElement);
