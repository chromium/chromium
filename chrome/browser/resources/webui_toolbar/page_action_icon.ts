// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/shared/icon_from_table.js';
import './icons.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import './toolbar_chip_button.js';

import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {skColorToRgba} from '//resources/js/color_utils.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {ensureTransitionEndEvent} from '//resources/js/util.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {AnimationTracker} from '/shared/animation_tracker.js';
import {IconTable} from '/shared/icon_table.js';
import {getClickSourceType, playIconAnimation} from '/shared/toolbar_button.js';
import type {PageActionState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import {PageActionAnimationStyle, PageActionId, PageActionTrigger} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import {getCss} from './page_action_icon.css.js';
import {getHtml} from './page_action_icon.html.js';
import {ToolbarActionMixin} from './toolbar_action_mixin.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

export interface PageActionIconElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

const initialState: PageActionState = {
  pageActionId: PageActionId.kActionAiMode,
  accessibleName: '',
  tooltipText: '',
  icon: {handleId: 0n},
  text: '',
  shouldShowChip: false,
  shouldAnimateChipIn: false,
  shouldAnimateChipOut: false,
  backgroundColorOverride: null,
  foregroundColorOverride: null,
  identifier: {
    nativeIdentifier: '',
    secondaryIdentifier: '',
  },
  isActive: false,
  tabSwitchToken: 0,
  animationStyle: PageActionAnimationStyle.kStandard,
  trailingIcon: null,
  showTrailingIcon: false,
  isAnchoredMessageVisible: false,
};

const PageActionIconElementBase =
    ToolbarActionMixin(CrLitElement, initialState);

export class PageActionIconElement extends PageActionIconElementBase {
  static get is() {
    return 'page-action-icon';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // Draw a focus ring as if focused (e.g., the AI mode chip when the user
      // tabs through the Omnibox suggestions, keeping real focus in the text
      // field).
      forceFocusRing: {type: Boolean},

      // Some additional style attributes for the chip element.
      chipStyleOverride_: {type: String, state: true},

      glowUpEnabled: {type: Boolean},

      activeIconAnimation_: {type: String, state: true},

      buttonTabIndex: {type: Number},
    };
  }

  override getElementId(state: PageActionState): string|undefined {
    return state.identifier?.nativeIdentifier || undefined;
  }

  accessor forceFocusRing: boolean = false;
  accessor buttonTabIndex: number = 0;

  protected accessor chipStyleOverride_: string|null = null;

  accessor glowUpEnabled: boolean =
      loadTimeData.getBoolean('enableBookmarkGlowUp');

  private accessor activeIconAnimation_: 'start'|'end'|'none' = 'none';
  private currentIconName_: string = '';
  private animatedIconColor_: string = '';
  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();
  private wasShowingChip_: boolean = false;
  // Tracks the active 'endEvent' handler for the SVG animation to allow
  // cleanup.
  private animationEndHandler_: (() => void)|null = null;
  // Reference to the SVG animation element that currently has a listener
  // attached.
  private animationElement_: Element|null = null;
  // Pending requestAnimationFrame ID scheduled to start the SVG animation.
  private animationFrameId_: number|null = null;
  // Monotonically increasing token used to invalidate in-flight async
  // playIconAnimation_() continuations on tab switch, navigation, or detach.
  private animationGeneration_: number = 0;

  override focus() {
    this.$.button.focus();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    // Cancel any pending or active icon animation on disconnect so detached
    // elements do not leak listeners or fire stale requestAnimationFrame
    // callbacks after <cr-icon id="animatedIcon"> unmounts.
    this.cancelIconAnimation_();
  }

  override willUpdate(changedProperties: PropertyValues<this>): void {
    super.willUpdate(changedProperties);

    if (changedProperties.has('state')) {
      // Sync host attributes before render() and super.updated() so style and
      // layout reads in ToolbarActionMixin (getAnimations() / layout-now) see
      // the final mode attributes and do not start spurious
      // slide-and-crossfade transitions on initial render.
      const isSlideAndCrossfade = this.state.animationStyle ===
          PageActionAnimationStyle.kSlideAndCrossfade;
      this.toggleAttribute(
          'is-aim', this.state.pageActionId === PageActionId.kActionAiMode);
      this.toggleAttribute('slide-and-crossfade', isSlideAndCrossfade);
      this.toggleAttribute(
          'show-trailing-icon',
          this.hasTrailingIcon_() && this.state.showTrailingIcon);
      this.toggleAttribute(
          'anchored-message-visible', this.state.isAnchoredMessageVisible);

      const oldState = changedProperties.get('state');
      this.wasShowingChip_ =
          oldState?.pageActionId === this.state.pageActionId &&
          (oldState?.shouldShowChip ?? false);
      // If the tab switch token changed, it indicates a tab switch or
      // navigation. In this case, we suppress any transition icon animations
      // and reset the animation state to avoid carrying over animations.
      const isTabSwitch =
          !oldState || this.state.tabSwitchToken !== oldState.tabSwitchToken;
      const resetIconAnimation =
          isTabSwitch || oldState.pageActionId !== this.state.pageActionId;

      if (resetIconAnimation) {
        this.cancelIconAnimation_();
        this.currentIconName_ = '';
      }
      const styleOverrides: string[] = [];
      if (this.state.backgroundColorOverride) {
        styleOverrides.push(`--toolbar-chip-bg-color: ${
            skColorToRgba(this.state.backgroundColorOverride)};`);
      }
      if (this.state.foregroundColorOverride) {
        styleOverrides.push(`--toolbar-chip-fg-color: ${
            skColorToRgba(this.state.foregroundColorOverride)};`);
      }
      this.chipStyleOverride_ =
          styleOverrides.length > 0 ? styleOverrides.join(' ') : null;

      this.updateIconAnimationState_();
    }
  }

  private updateIconAnimationState_() {
    const newIconName =
        IconTable.getInstance().getIconName(this.state.icon) || '';
    const newIconColor =
        IconTable.getInstance().getIconColor(this.state.icon) || '';
    const oldIconName = this.currentIconName_;

    this.animatedIconColor_ = newIconColor;

    if (newIconName) {
      this.currentIconName_ = newIconName;
    }

    // Only play the bookmark transition icon animation while connected if we
    // have a previous icon state on the same tab and action to compare against.
    if (!oldIconName || oldIconName === newIconName) {
      return;
    }
    const canGlowUp = this.isConnected && this.glowUpEnabled &&
        AnimationTracker.showAnimations &&
        this.state.pageActionId === PageActionId.kActionBookmarkThisTab;
    if (canGlowUp && oldIconName === 'webui-toolbar:star' &&
        newIconName === 'webui-toolbar:star_filled') {
      this.playIconAnimation_('start');
    } else if (
        canGlowUp && oldIconName === 'webui-toolbar:star_filled' &&
        newIconName === 'webui-toolbar:star') {
      this.playIconAnimation_('end');
    } else {
      this.cancelIconAnimation_();
    }
  }
  protected shouldShowLabel_(): boolean {
    return this.state.shouldShowChip && !!this.state.text;
  }

  protected shouldAnimate_(): boolean {
    if (!this.state.text || !AnimationTracker.showAnimations) {
      return false;
    }
    return this.state.shouldShowChip ?
        this.state.shouldAnimateChipIn :
        (this.wasShowingChip_ && this.state.shouldAnimateChipOut);
  }
  // Returns whether a trailing icon should be rendered in the DOM. For chips
  // using kSlideAndCrossfade (such as AIM), the controller sets a persistent
  // trailing icon handle up front, keeping the element mounted in the DOM so
  // CSS transitions (opacity and transform) play smoothly as `showTrailingIcon`
  // toggles during user typing.
  protected hasTrailingIcon_(): boolean {
    const {animationStyle, trailingIcon} = this.state;
    return animationStyle === PageActionAnimationStyle.kSlideAndCrossfade &&
        Boolean(trailingIcon?.handleId);
  }

  override updated(changedProperties: PropertyValues<this>): void {
    super.updated(changedProperties);
    if (changedProperties.has('forceFocusRing')) {
      this.$.button.toggleAttribute('force-focus-ring', this.forceFocusRing);
    }
    if (changedProperties.has('state')) {
      const oldState = changedProperties.get('state');
      const isTabSwitch =
          !oldState || this.state.tabSwitchToken !== oldState.tabSwitchToken;
      if (isTabSwitch ||
          oldState?.shouldShowChip !== this.state.shouldShowChip) {
        const fireIpc = () => {
          this.browserProxy_.toolbarUIHandler.onPageActionChipShowingChanged(
              this.state.pageActionId, this.shouldShowLabel_());
        };

        if (isTabSwitch || !this.shouldAnimate_()) {
          fireIpc();
        } else {
          const button = this.$.button;
          button.addEventListener('transitionend', fireIpc, {once: true});
          ensureTransitionEndEvent(button);
        }
      }
    }
  }

  protected effectiveTabIndex_(): number {
    // The AIM button is always tab-focusable, regardless of global
    // keyboard navigation setting.
    if (this.state.pageActionId === PageActionId.kActionAiMode) {
      return 0;
    }

    return this.buttonTabIndex;
  }

  protected isIconAnimating_(): boolean {
    return this.activeIconAnimation_ !== 'none';
  }

  protected getAnimatedIcon_(): string {
    return this.activeIconAnimation_ === 'start' ?
        'webui-toolbar:star_glow_up' :
        'webui-toolbar:star_filled_glow_up';
  }

  protected getAnimatedIconStyle_(): string|undefined {
    const color = this.animatedIconColor_;
    return color ? `color: ${color};` : undefined;
  }

  private cancelIconAnimation_() {
    ++this.animationGeneration_;
    if (this.animationFrameId_ !== null) {
      cancelAnimationFrame(this.animationFrameId_);
      this.animationFrameId_ = null;
    }
    this.cleanupAnimationListener_();
    this.activeIconAnimation_ = 'none';
  }

  private async playIconAnimation_(animation: 'start'|'end') {
    this.cancelIconAnimation_();
    this.activeIconAnimation_ = animation;
    const generation = this.animationGeneration_;

    // Wait for Lit update to complete so the DOM has rendered the new
    // <cr-icon> containing the animated SVG, then wait for the cr-icon's
    // own update if necessary, and finally trigger the SVG animation.
    await this.updateComplete;
    if (generation !== this.animationGeneration_) {
      return;
    }
    const crIcon = this.shadowRoot.querySelector<CrLitElement>('#animatedIcon');
    assert(crIcon);
    await crIcon.updateComplete;
    if (generation !== this.animationGeneration_) {
      return;
    }
    this.animationFrameId_ = requestAnimationFrame(() => {
      // Explicit cancellation is only needed before the animation starts (while
      // awaiting Lit updates or this requestAnimationFrame), because unmounting
      // #animatedIcon before playIconAnimation() runs would fail the
      // assert(crIcon) inside playIconAnimation(). Once the SMIL animation has
      // started,
      // cancelIconAnimation_() removes the 'endEvent' listener and sets
      // activeIconAnimation_ = 'none', which unmounts #animatedIcon from the
      // shadow DOM and stops the SVG animation automatically.
      this.animationFrameId_ = null;
      playIconAnimation(this);
      this.listenToAnimationEnd_();
    });
  }

  /**
   * Listens to the SMIL animation end event on the SVG element and resets
   * the animation state to 'none' once finished, switching back to the static
   * icon.
   */
  private listenToAnimationEnd_() {
    this.cleanupAnimationListener_();

    const animationElement =
        this.shadowRoot.querySelector('#animatedIcon')
            ?.shadowRoot?.querySelector('animate, animateTransform');
    if (!animationElement) {
      this.activeIconAnimation_ = 'none';
      return;
    }
    this.animationElement_ = animationElement;
    this.animationEndHandler_ = () => {
      this.cleanupAnimationListener_();
      this.activeIconAnimation_ = 'none';
    };
    animationElement.addEventListener('endEvent', this.animationEndHandler_);
  }

  /**
   * Safely removes the animation 'endEvent' listener and clears references.
   */
  private cleanupAnimationListener_() {
    if (this.animationElement_ && this.animationEndHandler_) {
      this.animationElement_.removeEventListener(
          'endEvent', this.animationEndHandler_);
    }
    this.animationElement_ = null;
    this.animationEndHandler_ = null;
  }

  protected getAriaLabel_(): string {
    return this.state.accessibleName;
  }

  protected onClick_(e: PointerEvent) {
    if (this.highlightTracker.shouldSkipClick(e)) {
      return;
    }
    TrackedElementManager.getInstance().notifyElementActivated(this);
    this.browserProxy_.toolbarUIHandler.onPageActionClick(
        this.state.pageActionId, this.getPageActionTrigger_(e));
  }

  private getPageActionTrigger_(e: Event): PageActionTrigger {
    const sourceType = getClickSourceType(e);
    switch (sourceType) {
      case MenuSourceType.kTouch:
        return PageActionTrigger.kGesture;
      case MenuSourceType.kKeyboard:
        return PageActionTrigger.kKeyboard;
      case MenuSourceType.kMouse:
        return PageActionTrigger.kMouse;
      case MenuSourceType.kNone:
      case MenuSourceType.kTouchEditMenu:
      case MenuSourceType.kLongPress:
      case MenuSourceType.kLongTap:
      case MenuSourceType.kTouchHandle:
      case MenuSourceType.kStylus:
      case MenuSourceType.kAdjustSelection:
      case MenuSourceType.kAdjustSelectionReset:
        throw new Error('Unknown sourceType ' + sourceType);
      default:
        assertNotReachedCase(sourceType);
    }
  }

  protected onPointerdown_(e: PointerEvent) {
    this.highlightTracker.onPointerdown(e);
    // Prevent us from taking focus, since that may cause the omnibox popup
    // to close, and disable the AIM button in turn.
    e.preventDefault();
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(this.state.tooltipText);
  }
  protected onPointerenter_() {
    this.fire('chip-pointerenter');
  }

  protected onPointerleave_() {
    this.fire('chip-pointerleave');
  }

  protected onPointercancel_() {
    this.fire('chip-pointercancel');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'page-action-icon': PageActionIconElement;
  }
}

customElements.define(PageActionIconElement.is, PageActionIconElement);
