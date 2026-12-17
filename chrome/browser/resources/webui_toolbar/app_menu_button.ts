// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import './icons.js';
import '//resources/cr_elements/icons.html.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {AnimationTracker} from '/shared/animation_tracker.js';
import {TimerHelper} from '/shared/timer_helper.js';
import {getClickSourceType, getContextMenuPosition, HelpBubbleAnchorMixin, HighlightTracker, isPrimaryClick} from '/shared/toolbar_button.js';
import {AppMenuIconType, AppMenuSeverity, ContextMenuType, FocusRequestTarget} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {AppMenuControlState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {getCss} from './app_menu_button.css.js';
import {getHtml} from './app_menu_button.html.js';
import {BrowserProxyImpl, INVALID_FOCUS_REQUEST_HANDLE} from './browser_proxy.js';
import type {FocusRequestHandle} from './browser_proxy.js';
import {CollapsibleLabelButtonMixin} from './collapsible_label_button.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

// Matches the 250ms animation in icons.ts and Views BrowserAppMenuButton.
const APP_MENU_GLOW_UP_DURATION_MS = 250;

const AppMenuButtonElementBase =
    HelpBubbleAnchorMixin(CollapsibleLabelButtonMixin(CrLitElement));

export interface AppMenuButtonElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

export class AppMenuButtonElement extends AppMenuButtonElementBase {
  static get is() {
    return 'app-menu-button';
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
      glowUpEnabled: {type: Boolean},
      glowUpActive: {
        type: Boolean,
        reflect: true,
        attribute: 'glow-up-active',
      },
      isAnimating_: {type: Boolean, state: true},
    };
  }

  accessor state: AppMenuControlState = {
    // Note: iconType is used by the backend to determine strings/labels
    // The frontend icon glyph remains a constant three-dot menu.
    iconType: AppMenuIconType.kNone,
    severity: AppMenuSeverity.kNone,
    labelText: null,
    accessibilityText: '',
    tooltip: '',
    isContextMenuVisible: false,
    windowIsMaximizedOrFullscreen: false,
  };

  accessor glowUpEnabled: boolean = loadTimeData.getBoolean('enableGlowUp');

  accessor glowUpActive: boolean = false;

  get isAnimating(): boolean {
    return this.isAnimating_;
  }

  private browserProxy_ = BrowserProxyImpl.getInstance();
  private focusRequestHandle_: FocusRequestHandle =
      INVALID_FOCUS_REQUEST_HANDLE;
  private accessor isAnimating_: boolean = false;
  private animationTimer_: TimerHelper = new TimerHelper();

  // Tracks whether the app menu is showing, to avoid reopening it when the
  // click that dismissed it is reposted on Windows.
  private menuTracker_: HighlightTracker = new HighlightTracker();

  // Manage the lifecycle of the focus listener.
  override connectedCallback() {
    super.connectedCallback();
    this.focusRequestHandle_ = this.browserProxy_.addFocusRequestListener(
        this.onFocusRequest_.bind(this));
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.browserProxy_.removeFocusRequestListener(this.focusRequestHandle_);
    this.finishAnimation_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('state')) {
      this.menuTracker_.onHighlightChanged(this.state.isContextMenuVisible);
    }
    if (changedProperties.has('glowUpEnabled') && !this.glowUpEnabled) {
      this.finishAnimation_();
    }
    this.glowUpActive = this.computeGlowUpActive_(changedProperties);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('state')) {
      this.toggleAttribute(
          'window-is-maximized-or-fullscreen',
          this.state.windowIsMaximizedOrFullscreen);

      const oldState = changedProperties.get('state');
      if (!oldState || oldState.labelText !== this.state.labelText) {
        this.fire('request-layout');
      }
      const oldShowing = oldState ? oldState.isContextMenuVisible : false;
      const newShowing = this.state.isContextMenuVisible;
      if (oldShowing !== newShowing) {
        this.onContextMenuVisibleChanged_();
      }
    }
  }

  protected override hasLabel_(): boolean {
    return !!this.state.labelText;
  }

  private computeGlowUpActive_(changedProperties: PropertyValues<this>):
      boolean {
    if (!this.glowUpEnabled || !AnimationTracker.showAnimations) {
      return false;
    }

    const oldState = changedProperties.get('state');
    const wasContextMenuVisible =
        oldState ? oldState.isContextMenuVisible : false;
    const isContextMenuClosing = wasContextMenuVisible &&
        !this.state.isContextMenuVisible && this.glowUpActive;

    return this.state.isContextMenuVisible || this.isAnimating_ ||
        isContextMenuClosing;
  }

  private onContextMenuVisibleChanged_() {
    if (!this.glowUpEnabled || !AnimationTracker.showAnimations ||
        !this.glowUpActive) {
      this.finishAnimation_();
      return;
    }

    this.animationTimer_.clearTimeout();
    this.isAnimating_ = true;

    this.animationTimer_.setTimeout(() => {
      this.finishAnimation_();
    }, APP_MENU_GLOW_UP_DURATION_MS);
  }

  private finishAnimation_() {
    this.animationTimer_.clearTimeout();
    this.isAnimating_ = false;
  }

  protected getAnimatedIcon_(): string {
    return this.state.isContextMenuVisible ?
        'webui-toolbar:app_menu_glow_up' :
        'webui-toolbar:app_menu_glow_up_end';
  }

  override focus(options?: FocusOptions) {
    this.$.button.focus(options);
  }

  // Handles focus requests from the C++ side.
  private onFocusRequest_(target: FocusRequestTarget) {
    if (target === FocusRequestTarget.kAppMenu) {
      // The internal WebView gets views focus directly rather than through tab
      // traversal, so request a focus ring explicitly, as keyboard focus (e.g.
      // F10 or Alt) should show one even after a mouse click in the toolbar.
      this.focus({focusVisible: true});
    }
  }

  // Reports focus changes to the C++ side.
  protected onFocusin_() {
    this.browserProxy_.toolbarUIHandler.onAppMenuFocusChanged(true);
  }

  protected onFocusout_() {
    this.browserProxy_.toolbarUIHandler.onAppMenuFocusChanged(false);
  }

  protected onPointerdown_(e: PointerEvent) {
    // We don't want to take focus; in particular that can unselect the
    // location bar, breaking the Cut/Copy/Paste menu items.
    e.preventDefault();

    this.menuTracker_.onPointerdown(e);

    // To match Views' MenuButtonController behavior:
    // Mouse events trigger the menu immediately on press.
    // Touch/Gesture events are ignored on press and instead trigger on tap
    // (release).
    if (e.pointerType !== 'mouse' || !isPrimaryClick(e)) {
      return;
    }
    if (this.menuTracker_.shouldSkipClick(e)) {
      return;
    }
    this.handleMenuClick_(e);
  }

  // We don't want middle-click here to paste into omnibox when we rejected
  // taking focus from it. (X11/Wayland).
  protected onPointerup_(e: PointerEvent) {
    if (e.button === 1) {
      e.preventDefault();
    }
  }

  protected onClick_(e: PointerEvent) {
    // Handle keyboard (detail === 0) and touch clicks (tap/release) here.
    // Mouse clicks (detail > 0) are ignored here because they were already
    // handled immediately on pointerdown to match Views' behavior.
    if (e.detail === 0) {
      this.handleMenuClick_(e);
    } else if (e.pointerType && e.pointerType !== 'mouse') {
      if (this.menuTracker_.shouldSkipClick(e)) {
        return;
      }
      this.handleMenuClick_(e);
    }
  }

  protected onKeydown_(e: KeyboardEvent) {
    // To match Views' MenuButtonController::OnKeyPressed behavior, Up and Down
    // arrow keys open the menu on keydown. (Enter and Space already synthesize
    // a click event with detail === 0 on the inner <button>.)
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      this.handleMenuClick_(e);
    }
  }

  private handleMenuClick_(e: Event) {
    this.browserProxy_.toolbarUIHandler.showContextMenu(
        ContextMenuType.kAppMenu, getContextMenuPosition(this),
        getClickSourceType(e), /*showMenuToken=*/ null);
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(this.state.tooltip);
  }

  protected getHighlightClass_(): string {
    const classes = [];
    if (this.hasHelpBubble) {
      classes.push('help-anchor-highlight');
    }
    if (this.state.severity !== AppMenuSeverity.kNone) {
      classes.push('has-severity');
    }
    return classes.join(' ');
  }
}

customElements.define(AppMenuButtonElement.is, AppMenuButtonElement);

declare global {
  interface HTMLElementTagNameMap {
    'app-menu-button': AppMenuButtonElement;
  }
}
