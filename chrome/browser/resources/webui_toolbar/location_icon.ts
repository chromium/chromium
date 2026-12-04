// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/shared/icon_from_table.js';
import './icons.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import './toolbar_chip_button.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {DragEventSource} from '//resources/mojo/ui/base/dragdrop/mojom/drag_drop_types.mojom-webui.js';
import {AnimationTracker} from '/shared/animation_tracker.js';
import {IconTable} from '/shared/icon_table.js';
import {TimerHelper} from '/shared/timer_helper.js';
import {isMacContextClick} from '/shared/toolbar_button.js';
import {LhsChipIdentifier, SecurityChipRole, SecurityLevel} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {SecurityChipState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {getCss} from './location_icon.css.js';
import {getHtml} from './location_icon.html.js';
import {PointerProxyImpl} from './pointer_proxy.js';
import {ToolbarActionMixin} from './toolbar_action_mixin.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

export interface LocationIconElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

const initialState: SecurityChipState = {
  icon: {handleId: 0n},
  securityLevel: 0,
  text: '',
  tooltip: '',
  accessibilityState: {
    role: SecurityChipRole.kButton,
    label: '',
    description: '',
  },
  isClickable: false,
  isTextDangerous: false,
  isVisible: true,
  isContextMenuVisible: false,
};

// URLs of the Google Super G logo, as sent by the IconTable for the known
// resource images in known_resource_images.cc (Chrome-branded builds only).
const SUPER_G_ICON_URLS: ReadonlySet<string> = new Set([
  'chrome://theme/IDR_GOOGLE_G_GRADIENT_16_ALT',
  'chrome://theme/IDR_GOOGLE_G_GRADIENT_20',
]);

const LocationIconElementBase = ToolbarActionMixin(CrLitElement, initialState);

export class LocationIconElement extends LocationIconElementBase {
  static get is() {
    return 'location-icon';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      clickable: {
        type: Boolean,
        reflect: true,
      },
      isDangerous: {
        type: Boolean,
        reflect: true,
        attribute: 'is-dangerous',
      },
      hasText: {
        type: Boolean,
        reflect: true,
        attribute: 'has-text',
      },
      isTextDangerous: {
        type: Boolean,
        reflect: true,
        attribute: 'is-text-dangerous',
      },
      isSuperG: {
        type: Boolean,
        reflect: true,
        attribute: 'is-super-g',
      },
      glowUpEnabled: {type: Boolean},
      glowUpActive: {
        type: Boolean,
        reflect: true,
        attribute: 'glow-up-active',
      },
      displayText: {type: String},
      buttonTabIndex: {type: Number},
    };
  }

  accessor clickable: boolean = false;

  // True when the SecurityLevel is kDangerous (e.g. expired cert). The text
  // might still be "Not secure" in this state, which kWarning also has.
  accessor isDangerous: boolean = false;

  // True if the chip should display text alongside the icon. This drives CSS
  // rules that manage the expanded pill shape and padding.
  accessor hasText: boolean = false;

  // True specifically when the text is exactly "Dangerous" (e.g. Malware).
  // This is a higher alert state than just isDangerous.
  accessor isTextDangerous: boolean = false;

  // True when the icon is the Google Super G logo, which has its own
  // background color.
  accessor isSuperG: boolean = false;

  accessor glowUpEnabled: boolean = loadTimeData.getBoolean('enableGlowUp');
  accessor glowUpActive: boolean = false;
  accessor displayText: string = '';

  accessor buttonTabIndex: number = 0;

  private dragStartX_: number = 0;
  private dragStartY_: number = 0;
  private isDragging_: boolean = false;
  private activePointerId_: number|null = null;
  private eventTracker_: EventTracker = new EventTracker();
  private isAnimating_: boolean = false;
  private animationTimer_: TimerHelper = new TimerHelper();
  private isSecureIcon_: boolean = false;

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.animationTimer_.clearTimeout();
    this.isAnimating_ = false;
  }

  override getElementId(_state: SecurityChipState): string {
    return 'kLocationIconElementId';
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('state')) {
      this.clickable = this.state.isClickable;
      this.isDangerous = this.state.securityLevel === SecurityLevel.kDangerous;
      this.hasText = !!this.state.text;
      this.isTextDangerous = this.state.isTextDangerous;

      const iconInfo = IconTable.getInstance().getIconInfo(this.state.icon);
      this.isSecureIcon_ =
          iconInfo?.urlOrName === 'webui-toolbar:page_info_custom';
      this.isSuperG = SUPER_G_ICON_URLS.has(iconInfo?.urlOrName ?? '');

      if (this.state.text) {
        // Intentionally do not clear displayText when state.text becomes empty.
        // Caching the previous text allows the CSS has-text closing animation
        // to linearly squish and interpolate the old DOM width down to 0,
        // rather than abruptly snapping when the inner string is deleted.
        // The text remains hidden since opacity drops to 0 when hasText is
        // false.
        this.displayText = this.state.text;
      }
    }

    this.glowUpActive = this.computeGlowUpActive_(changedProperties);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (!this.glowUpActive && this.isAnimating_) {
      this.animationTimer_.clearTimeout();
      this.isAnimating_ = false;
    }

    if (changedProperties.has('state')) {
      const oldState = changedProperties.get('state');
      const oldShowing = oldState ? oldState.isContextMenuVisible : false;
      const newShowing = this.state ? this.state.isContextMenuVisible : false;
      if (oldShowing !== newShowing) {
        this.onContextMenuVisibleChanged_();
      }
    }
  }

  protected getAccessibilityRole_(): string {
    const role = this.state.accessibilityState.role;
    switch (role) {
      case SecurityChipRole.kButton:
        return 'button';
      case SecurityChipRole.kImage:
        return 'img';
      default:
        assertNotReachedCase(role);
    }
  }

  private computeGlowUpActive_(changedProperties: PropertyValues<this>):
      boolean {
    // Glow-up icons use SVG SMIL animations, so CSS prefers-reduced-motion
    // rules do not suppress them.
    if (!this.glowUpEnabled || !AnimationTracker.showAnimations ||
        !this.isSecureIcon_ ||
        this.state.securityLevel !== SecurityLevel.kSecure) {
      return false;
    }

    const wasContextMenuVisible = changedProperties.has('state') ?
        Boolean(changedProperties.get('state')?.isContextMenuVisible) :
        this.state.isContextMenuVisible;
    const isContextMenuOpening =
        !wasContextMenuVisible && this.state.isContextMenuVisible;
    // `this.glowUpActive` still holds the prior render's value in
    // willUpdate(); only sustain or reverse a glow-up that started on open.
    return isContextMenuOpening || this.isAnimating_ ||
        (wasContextMenuVisible && this.glowUpActive);
  }

  private onContextMenuVisibleChanged_() {
    this.animationTimer_.clearTimeout();
    if (!this.glowUpActive) {
      this.isAnimating_ = false;
      return;
    }

    this.isAnimating_ = true;
    this.requestUpdate();

    const duration = 150;  // 150ms to match the SVG animation duration

    this.animationTimer_.setTimeout(() => {
      this.isAnimating_ = false;
      this.requestUpdate();
    }, duration);
  }

  protected onMousedown_(e: MouseEvent) {
    // Like native Views, pressing an unclickable icon, e.g. while the omnibox
    // is being edited, does not take the focus away from the omnibox, which
    // would close its suggestions popup.
    if (!this.clickable) {
      e.preventDefault();
    }
  }

  protected onPointerdown_(e: PointerEvent) {
    if (this.activePointerId_ !== null) {
      return;
    }

    // Only handle primary (left), auxiliary (middle), and secondary (right)
    // clicks. Like native LocationIconView::OnMousePressed(), report every
    // press even while unclickable (editing, empty omnibox, Super G), so
    // middle-click paste-and-go and drags (which close the omnibox popup) still
    // work. onClick_() blocks the click, like native IsTriggerableEvent().
    if (![0, 1, 2].includes(e.button)) {
      return;
    }

    // e.button === 1 evaluates whether the primary trigger was the auxiliary
    // (middle) button. e.buttons === 4 ensures that ONLY the auxiliary button
    // is physically depressed to prevent false positives from chorded
    // multi-finger clicks.
    const isMiddleClick = e.button === 1 && e.buttons === 4;
    BrowserProxyImpl.getInstance().toolbarUIHandler.onLhsChipMousePressed(
        LhsChipIdentifier.kLocationIcon, isMiddleClick);

    // `isDragging_` intentionally outlives pointerup so onClick_() can suppress
    // the pointer click that may follow a drag; it is only cleared on the next
    // press.
    // Reset it for every accepted press, not just left, so a right-click right
    // after a drag still opens Page Info, as in native views.
    this.isDragging_ = false;

    if (e.button === 0) {
      this.startDragTracking_(e);
    }
  }

  private startDragTracking_(e: PointerEvent) {
    this.dragStartX_ = e.clientX;
    this.dragStartY_ = e.clientY;
    this.activePointerId_ = e.pointerId;

    PointerProxyImpl.getInstance().setPointerCapture(
        this.$.button, e.pointerId);

    this.eventTracker_.add(
        this.$.button, 'pointermove',
        (e: PointerEvent) => this.onContainerPointerMove_(e));
    this.eventTracker_.add(
        this.$.button, 'pointerup',
        (e: PointerEvent) => this.onContainerPointerUp_(e));
    this.eventTracker_.add(
        this.$.button, 'pointercancel', () => this.onContainerPointerCancel_());
    this.eventTracker_.add(
        this.$.button, 'lostpointercapture',
        () => this.onContainerLostPointerCapture_());
  }

  private onContainerPointerMove_(e: PointerEvent) {
    if (this.activePointerId_ === null || this.isDragging_) {
      return;
    }

    const dx = e.clientX - this.dragStartX_;
    const dy = e.clientY - this.dragStartY_;
    const dragThresholdPx = 8;
    if (dx * dx + dy * dy >= dragThresholdPx * dragThresholdPx) {
      this.isDragging_ = true;
      const source = e.pointerType === 'touch' ? DragEventSource.kTouch :
                                                 DragEventSource.kMouse;
      BrowserProxyImpl.getInstance().toolbarUIHandler.onLhsChipDrag(
          LhsChipIdentifier.kLocationIcon, source);
    }
  }

  private onContainerPointerUp_(e: PointerEvent) {
    this.finishDrag_();

    // Native Mac converts Ctrl+LeftClick into a right click, which opens Page
    // Info on release. Blink instead treats it as a context menu gesture and
    // suppresses both 'click' and 'auxclick' (the button is still 0), so handle
    // it here. This mirrors Blink's suppression condition, which also checks
    // the modifier on release, so it never double-fires with onClick_.
    if (isMacContextClick(e)) {
      this.onClick_(e);
    }
  }

  private onContainerPointerCancel_() {
    this.finishDrag_();
  }

  private onContainerLostPointerCapture_() {
    this.finishDrag_();
  }

  private finishDrag_() {
    if (this.activePointerId_ !== null) {
      PointerProxyImpl.getInstance().releasePointerCapture(
          this.$.button, this.activePointerId_);
      this.activePointerId_ = null;
    }
    this.eventTracker_.removeAll();
  }

  protected onClick_(e: PointerEvent) {
    // Note: 'click' and 'auxclick' events are dispatched using PointerEvents.
    // Keyboard clicks (Enter/Space) have an empty pointerType ("") and no
    // preceding press, so they are not suppressed after a drag. Pointer clicks,
    // including those simulated by assistive technology, follow a pointerdown
    // that clears `isDragging_`, so only the click that may follow a drag is
    // suppressed.
    const isPointerClick = e.pointerType !== '';
    if (!this.clickable || (this.isDragging_ && isPointerClick)) {
      return;
    }
    TrackedElementManager.getInstance().notifyElementActivated(this);
    BrowserProxyImpl.getInstance().toolbarUIHandler.onLhsChipClicked(
        LhsChipIdentifier.kLocationIcon, isPointerClick, /*state_token=*/ 0);
  }

  protected onAuxclick_(e: PointerEvent) {
    // Middle-click (button 1) is intentionally ignored here; it is handled on
    // press via onLhsChipMousePressed() for Linux paste-and-go.
    if (e.button === 2) {
      // Right-clicking the security chip legitimately triggers the Page Info
      // bubble.
      this.onClick_(e);
    }
  }

  protected onContextmenu_(e: Event) {
    e.preventDefault();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'location-icon': LocationIconElement;
  }
}

customElements.define(LocationIconElement.is, LocationIconElement);
