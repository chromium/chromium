// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';

import type {CrIconElement} from '//resources/cr_elements/cr_icon/cr_icon.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {AnimationTracker} from '/shared/animation_tracker.js';
import {getContextMenuPosition, getEventDispositionFlags, HelpBubbleAnchorMixin, playIconAnimation, PressHandler, roundedIconsEnabled} from '/shared/toolbar_button.js';
import {ContextMenuType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {BackForwardButtonState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {getCss} from './back_forward_button.css.js';
import {getHtml} from './back_forward_button.html.js';
import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import type {OverflowableButtonState} from './overflowable_button.js';
import {OverflowableButtonMixin} from './overflowable_button.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

const BackForwardButtonElementBase =
    HelpBubbleAnchorMixin(OverflowableButtonMixin(CrLitElement));

export interface BackForwardButtonElement {
  $: {
    button: ToolbarChipButtonElement,
    icon: CrIconElement,
  };
}

export class BackForwardButtonElement extends BackForwardButtonElementBase {
  static get is() {
    return 'back-forward-button';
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
      direction: {type: String},
      state: {type: Object},
      windowIsMaximizedOrFullscreen: {type: Boolean},
      touchUi: {type: Boolean},
      glowUpEnabled: {type: Boolean},
    };
  }

  accessor direction: 'back'|'forward' = 'back';
  override accessor state: BackForwardButtonState&OverflowableButtonState = {
    enabled: false,

    // These fields are from OverflowableButtonState (in addition to
    // BackForwardButtonState), and are used by OverflowableButtonMixin.
    shouldBeShown: true,
    isContextMenuVisible: false,
  };
  accessor windowIsMaximizedOrFullscreen: boolean = false;
  accessor touchUi: boolean = false;
  accessor glowUpEnabled: boolean =
      loadTimeData.getBoolean('enableBackForwardGlowUp');

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('state')) {
      this.pressHandler_.onContextMenuVisibilityChanged(
          this.state.isContextMenuVisible);
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('windowIsMaximizedOrFullscreen')) {
      this.toggleAttribute(
          'window-is-maximized-or-fullscreen',
          this.windowIsMaximizedOrFullscreen);
    }
    // Show the tooltip where the inner button (which has the chip's title)
    // isn't hovered: over the leading margin, and while disabled, since a
    // disabled toolbar-chip-button ignores pointer events. Native shows
    // tooltips on disabled buttons too. During an IPH, getTooltip_() returns
    // '', and an empty title still hides any ancestor's title.
    this.title = this.getTooltip_();
  }

  // True when the button is actively playing the Glow Up click animation.
  // While true, the icon is switched to the animated version. Once the
  // animation completes, this is reset to false to fall back to the static
  // icon.
  private animating_: boolean = false;
  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();
  protected pressHandler_: PressHandler = new PressHandler(
      this.onLongPress_.bind(this), this.onShortPress_.bind(this));

  private get contextMenuType_(): ContextMenuType {
    return this.direction === 'back' ? ContextMenuType.kBack :
                                       ContextMenuType.kForward;
  }

  private onLongPress_(source: MenuSourceType) {
    if (!this.state.enabled) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.showContextMenu(
        this.contextMenuType_, getContextMenuPosition(this), source,
        /*showMenuToken=*/ null);
  }

  private onShortPress_(e: PointerEvent) {
    if (!this.state.enabled) {
      return;
    }
    TrackedElementManager.getInstance().notifyElementActivated(this);
    const flags = getEventDispositionFlags(e);
    if (this.direction === 'back') {
      this.browserProxy_.browserControlsHandler.back(flags);
    } else {
      this.browserProxy_.browserControlsHandler.forward(flags);
    }
    if (this.glowUpEnabled && AnimationTracker.showAnimations) {
      // The glow up animation should only trigger for physical mouse clicks.
      // - Keyboard interactions trigger a synthetic 'click' event (handled via
      // onClick_ -> onShortPress_).
      // - Touch interactions trigger 'pointerup' but with a pointerType of
      // 'touch' or 'pen'.
      // - We also exclude middle/right clicks (button !== 0) and touch UI mode.
      const isPointerUp = e.type === 'pointerup';
      const isMouse = isPointerUp && e.pointerType === 'mouse';
      const isLeftClick = e.button === 0;
      if (!this.touchUi && isMouse && isLeftClick) {
        if (this.animating_) {
          this.updateComplete.then(() => {
            playIconAnimation(this);
          });
        } else {
          this.animating_ = true;
          this.requestUpdate();
          this.playAnimation_();
        }
      }
    }
  }

  /**
   * Triggers the SMIL icon animation after the DOM has updated with the
   * animated SVG icon.
   */
  private async playAnimation_() {
    await this.updateComplete;
    await this.$.icon.updateComplete;
    playIconAnimation(this);
    this.listenToAnimationEnd_();
  }

  /**
   * Listens to the SMIL animation end event on the animate element.
   * Resets the animating state once the animation finishes to fall back to the
   * static icon.
   */
  private listenToAnimationEnd_() {
    // Query for either 'animate' or 'animateTransform' elements that have
    // 'begin="indefinite"', which indicates they are triggerable animations.
    const animate = this.$.icon.shadowRoot.querySelector(
        'animate[begin="indefinite"], animateTransform[begin="indefinite"]');
    if (!animate) {
      this.animating_ = false;
      this.requestUpdate();
      return;
    }
    const handler = () => {
      animate.removeEventListener('endEvent', handler);
      this.animating_ = false;
      this.requestUpdate();
    };
    animate.addEventListener('endEvent', handler);
  }

  protected getAriaLabel_(): string {
    return this.direction === 'back' ?
        loadTimeData.getString('backButtonAccName') :
        loadTimeData.getString('forwardButtonAccName');
  }

  // Like native BackForwardButton, describe the keyboard interaction rather
  // than repeating the mouse-oriented tooltip.
  protected getAriaDescription_(): string {
    return this.direction === 'back' ?
        loadTimeData.getString('backButtonAccDescription') :
        loadTimeData.getString('forwardButtonAccDescription');
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(
        this.direction === 'back' ?
            loadTimeData.getString('backButtonTooltip') :
            loadTimeData.getString('forwardButtonTooltip'));
  }

  // Note on keyboard accessibility: Since the button inside
  // `<toolbar-chip-button>` is natively focusable, keyboard navigation
  // (Space/Enter) activates it with a synthetic click (handled by `onClick_`)
  // and bypasses `onPointerdown_` entirely (Fitts' law does not apply to
  // keyboard navigation).
  //
  // In maximized windows, the Fitts' law area outside the visible button is
  // the chip's own leading margin (see back_forward_button.css), so pressing
  // or hovering it reaches these handlers on the chip and shows the button's
  // pressed and hover highlights without extra handling.
  protected onPointerdown_(e: PointerEvent) {
    if (!this.state.enabled) {
      return;
    }
    this.pressHandler_.onPointerdown(e);
  }

  protected onPointerup_(e: PointerEvent) {
    this.pressHandler_.onPointerup(e);
  }

  protected onPointercancel_(e: PointerEvent) {
    this.pressHandler_.onPointercancel(e);
  }

  protected onPointerenter_() {
    if (!this.state.enabled) {
      return;
    }
    if (this.direction === 'back') {
      this.browserProxy_.browserControlsHandler.backButtonHovered();
    }
  }

  protected onClick_(e: PointerEvent) {
    // Only handle keyboard 'click', which triggers a left-click equivalent.
    // Other events like mouse 'click' are handled in onShortPress_.
    if (e.detail === 0) {
      this.onShortPress_(e);
    }
  }

  protected getIronIcon_(): string {
    if (this.glowUpEnabled && this.animating_) {
      return this.direction === 'back' ? 'webui-toolbar:back_arrow_glow_up' :
                                         'webui-toolbar:forward_arrow_glow_up';
    }

    if (this.direction === 'back') {
      if (roundedIconsEnabled()) {
        return 'webui-toolbar:arrow_back';
      } else {
        return this.touchUi ? 'webui-toolbar:back_arrow_touch_old' :
                              'webui-toolbar:back_arrow_chrome_refresh_old';
      }
    } else {
      if (roundedIconsEnabled()) {
        return 'webui-toolbar:arrow_forward';
      } else {
        return this.touchUi ? 'webui-toolbar:forward_arrow_touch_old' :
                              'webui-toolbar:forward_arrow_chrome_refresh_old';
      }
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'back-forward-button': BackForwardButtonElement;
  }
}

customElements.define(BackForwardButtonElement.is, BackForwardButtonElement);
