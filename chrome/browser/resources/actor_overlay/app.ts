// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';

import {assert} from 'chrome://resources/js/assert.js';
import {skColorToRgba} from 'chrome://resources/js/color_utils.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Point} from 'chrome://resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';

import type {Theme} from './actor_overlay.mojom-webui.js';
import {browserProxyFactory} from './actor_overlay.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

// Matches the 3px #border-stroke inset (calc(100% - 6px) in app.css).
const BORDER_STROKE_WIDTH_PX = 3;
const CURSOR_CHIP_EDGE_MARGIN_PX = 6;
// Matches the 240px #cursorChip max-width in app.css. The narrow-overlay
// cap runs in JS (instead of CSS 100vw) so tests can mock window.innerWidth.
const CURSOR_CHIP_MAX_WIDTH_PX = 240;

export interface ActorOverlayAppElement {
  $: {magicCursor: HTMLDivElement, cursorImage: HTMLDivElement};
}

export class ActorOverlayAppElement extends CrLitElement {
  static get is() {
    return 'actor-overlay-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      borderGlowVisible_: {type: Boolean},
      cursorChipText_: {type: String},
      isCursorInitialized_: {type: Boolean},
    };
  }

  protected accessor borderGlowVisible_: boolean = false;
  protected accessor cursorChipText_: string = '';
  private accessor isCursorInitialized_: boolean = false;

  private eventTracker_: EventTracker = new EventTracker();
  private listenerIds_: number[] = [];
  private shouldShowCursor_: boolean =
      loadTimeData.getBoolean('isMagicCursorEnabled');
  // Timer to start the loading state animation after cursor clicks and
  // movements.
  private loadingTimerId_: number|null = null;
  // AbortController for cleaning up an in-progress click animation listener.
  private clickAnimationAbortController_: AbortController|null = null;
  // AbortController for cleaning up an in-progress move transition listener.
  // Non-null while a cursor glide transform transition is in progress.
  private moveAbortController_: AbortController|null = null;
  // Set when the first move ends before Lit finishes rendering #cursorChip.
  private pendingChipFadeIn_: boolean = false;

  // Position State for Magic Cursor (Logical Pixels)
  private currentX_: number = 0;
  private currentY_: number = 0;
  // Speed the cursor maintains during animation, measured in pixels per
  // millisecond.
  private desiredSpeedPxPerMs_: number =
      Number(loadTimeData.getValue('magicCursorSpeed'));
  // The minimum allowed duration (in ms) for any single cursor movement.
  // Increasing this value makes short movements appear slower and smoother;
  // decreasing it makes them pop into position more instantly.
  private minDurationMs_: number =
      loadTimeData.getInteger('magicCursorMinDurationMs');
  // The maximum allowed duration (in ms) for any single cursor movement.
  // Increasing this value allows long movements to take more time; decreasing
  // it makes all long movements finish faster.
  private maxDurationMs_: number =
      loadTimeData.getInteger('magicCursorMaxDurationMs');

  override connectedCallback() {
    super.connectedCallback();
    this.classList.toggle(
        'magic-cursor-chip-enabled',
        loadTimeData.getBoolean('isMagicCursorChipEnabled'));
    const proxy = browserProxyFactory.getInstance();
    this.eventTracker_.add(this, 'pointerenter', () => {
      proxy.handler.onHoverStatusChanged(true);
    });
    this.eventTracker_.add(this, 'pointerleave', () => {
      proxy.handler.onHoverStatusChanged(false);
    });
    this.addEventListener('wheel', this.onWheelEvent_);
    this.eventTracker_.add(window, 'resize', this.onWindowResize_.bind(this));
    this.listenerIds_ = [
      // Background scrim
      proxy.callbackRouter.setScrimBackground.addListener(
          this.onSetScrimBackground_.bind(this)),
      // Border Glow
      proxy.callbackRouter.setBorderGlowVisibility.addListener(
          this.onSetBorderGlowVisibility_.bind(this)),
      // Magic Cursor
      proxy.callbackRouter.moveCursorTo.addListener(
          this.onMoveCursorTo_.bind(this)),
      proxy.callbackRouter.triggerClickAnimation.addListener(
          this.onTriggerClickAnimation_.bind(this)),
      proxy.callbackRouter.setCursorChip.addListener(
          this.onSetCursorChip_.bind(this)),
      // Theme
      proxy.callbackRouter.setTheme.addListener(this.onSetTheme_.bind(this)),
    ];
    proxy.handler.getCurrentBorderGlowVisibility().then(
        ({isVisible}) => this.onSetBorderGlowVisibility_(isVisible));
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.removeEventListener('wheel', this.onWheelEvent_);

    const proxy = browserProxyFactory.getInstance();
    this.listenerIds_.forEach(id => proxy.callbackRouter.removeListener(id));
    this.listenerIds_ = [];
    if (this.loadingTimerId_) {
      clearTimeout(this.loadingTimerId_);
      this.loadingTimerId_ = null;
    }
    this.cancelMoveAnimation_();
    this.cancelClickAnimation_();
  }

  // Prevents user scroll gestures (mouse wheel, touchpad) from moving the
  // overlay.
  private onWheelEvent_(e: WheelEvent) {
    e.preventDefault();
    e.stopPropagation();
  }

  private isBoxTouchingBorder_(
      left: number, top: number, width: number, height: number): boolean {
    return left < BORDER_STROKE_WIDTH_PX || top < BORDER_STROKE_WIDTH_PX ||
        left + width > window.innerWidth - BORDER_STROKE_WIDTH_PX ||
        top + height > window.innerHeight - BORDER_STROKE_WIDTH_PX;
  }

  private onWindowResize_() {
    if (!this.isCursorInitialized_) {
      this.updateDockedChipLayout_();
      return;
    }
    // currentX_/currentY_ hold the glide target, so a mid-glide resize checks
    // where the cursor will land.
    const isClipped = this.isBoxTouchingBorder_(
        Math.round(this.currentX_), Math.round(this.currentY_),
        this.$.cursorImage.offsetWidth, this.$.cursorImage.offsetHeight);
    this.$.magicCursor.classList.toggle('clipped', isClipped);
    if (!isClipped) {
      this.updateCursorChipPosition_(this.currentX_, this.currentY_);
    }
  }

  private onSetScrimBackground_(isVisible: boolean) {
    isVisible ? this.classList.add('background-visible') :
                this.classList.remove('background-visible');
  }

  private onSetBorderGlowVisibility_(isVisible: boolean) {
    this.borderGlowVisible_ = isVisible;
  }

  private async onSetCursorChip_(text: string) {
    if (!text) {
      this.pendingChipFadeIn_ = false;
    }
    this.cursorChipText_ = text;
    await this.updateComplete;
    if (this.pendingChipFadeIn_) {
      this.pendingChipFadeIn_ = false;
      this.shadowRoot.querySelector('#cursorChip')?.classList.add('fade-in');
    }
    this.updateCursorChipPosition_(this.currentX_, this.currentY_);
    this.updateDockedChipLayout_();
  }

  // Shows #dockedChip until the first onMoveCursorTo_() call, while
  // #magicCursor is still invisible.
  protected shouldShowDockedChip_(): boolean {
    return this.shouldShowCursor_ && !this.isCursorInitialized_ &&
        !!this.cursorChipText_;
  }

  private updateChipMultiline_(chip: HTMLElement) {
    const chipText = chip.querySelector<HTMLElement>('.chip-text');
    assert(chipText);
    // Clear .multiline before measuring. Otherwise borderline 1-line text stays
    // wrapped after a 2-line label or widening a narrow overlay.
    chip.classList.remove('multiline');
    const lineHeight = parseFloat(getComputedStyle(chipText).lineHeight);
    assert(lineHeight > 0);
    chip.classList.toggle(
        'multiline', chipText.offsetHeight > lineHeight * 1.5);
  }

  private updateChipClipped_(
      chip: HTMLElement, originLeft: number, originTop: number) {
    chip.classList.toggle(
        'clipped',
        this.isBoxTouchingBorder_(
            originLeft + chip.offsetLeft, originTop + chip.offsetTop,
            chip.offsetWidth, chip.offsetHeight));
  }

  private updateDockedChipLayout_() {
    const dockedChip =
        this.shadowRoot.querySelector<HTMLElement>('#dockedChip');
    if (!dockedChip) {
      return;
    }
    this.updateChipMultiline_(dockedChip);
    this.updateChipClipped_(dockedChip, 0, 0);
  }

  private tryPlaceChipAboveOrBelow_(
      chip: HTMLElement, className: 'above-cursor'|'below-cursor',
      cursorLeft: number, cursorTop: number, rightLimit: number,
      bottomLimit: number): boolean {
    chip.classList.add(className);
    const top = cursorTop + chip.offsetTop;
    if (top < CURSOR_CHIP_EDGE_MARGIN_PX ||
        top + chip.offsetHeight > bottomLimit) {
      chip.classList.remove(className);
      return false;
    }
    const chipLeft =
        Math.max(CURSOR_CHIP_EDGE_MARGIN_PX, rightLimit - chip.offsetWidth);
    chip.style.left = `${chipLeft - cursorLeft}px`;
    this.updateChipClipped_(chip, cursorLeft, cursorTop);
    return true;
  }

  // Keeps #cursorChip inside the overlay margins. Near the right edge, moves
  // it below the cursor, left in the bottom-right corner, or above when
  // neither side fits. Clamps vertically beside the cursor and hides the chip
  // if it still touches the border.
  private updateCursorChipPosition_(cursorX: number, cursorY: number) {
    const chip = this.shadowRoot.querySelector<HTMLElement>('#cursorChip');
    if (!chip) {
      return;
    }
    // setCursorTransform() draws #magicCursor at rounded coordinates.
    const cursorLeft = Math.round(cursorX);
    const cursorTop = Math.round(cursorY);
    chip.classList.remove('above-cursor', 'below-cursor', 'left-of-cursor');
    chip.style.left = '';
    chip.style.top = '';
    const maxChipWidth = Math.min(
        CURSOR_CHIP_MAX_WIDTH_PX,
        Math.max(0, window.innerWidth - 2 * CURSOR_CHIP_EDGE_MARGIN_PX));
    chip.style.maxWidth =
        maxChipWidth < CURSOR_CHIP_MAX_WIDTH_PX ? `${maxChipWidth}px` : '';
    this.updateChipMultiline_(chip);

    const rightLimit = window.innerWidth - CURSOR_CHIP_EDGE_MARGIN_PX;
    const bottomLimit = window.innerHeight - CURSOR_CHIP_EDGE_MARGIN_PX;
    // offsetLeft/offsetTop ignore #magicCursor's transform during a glide.
    const rightOverflow =
        cursorLeft + chip.offsetLeft + chip.offsetWidth - rightLimit;

    if (rightOverflow > 0) {
      if (this.tryPlaceChipAboveOrBelow_(
              chip, 'below-cursor', cursorLeft, cursorTop, rightLimit,
              bottomLimit)) {
        return;
      }
      chip.classList.add('left-of-cursor');
      const leftOverflow =
          CURSOR_CHIP_EDGE_MARGIN_PX - (cursorLeft + chip.offsetLeft);
      if (leftOverflow > 0) {
        chip.classList.remove('left-of-cursor');
        if (this.tryPlaceChipAboveOrBelow_(
                chip, 'above-cursor', cursorLeft, cursorTop, rightLimit,
                bottomLimit)) {
          return;
        }
        chip.classList.toggle('left-of-cursor', leftOverflow < rightOverflow);
      }
    }

    const maxTop =
        Math.max(BORDER_STROKE_WIDTH_PX, bottomLimit - chip.offsetHeight);
    const chipTop = cursorTop + chip.offsetTop;
    const clampedTop =
        Math.min(Math.max(chipTop, CURSOR_CHIP_EDGE_MARGIN_PX), maxTop);
    if (clampedTop !== chipTop) {
      chip.style.top = `${clampedTop - cursorTop}px`;
    }
    this.updateChipClipped_(chip, cursorLeft, cursorTop);
  }

  // Reveals #cursorChip with a one-shot fade-in when the first move ends.
  private showCursorChip_() {
    if (!this.$.magicCursor.classList.contains('entering')) {
      return;
    }
    this.$.magicCursor.classList.remove('entering');
    const chip = this.shadowRoot.querySelector('#cursorChip');
    if (chip) {
      chip.classList.add('fade-in');
    } else if (this.cursorChipText_) {
      this.pendingChipFadeIn_ = true;
    }
  }

  private onSetTheme_(theme: Theme) {
    this.style.setProperty(
        '--actor-border-color', skColorToRgba(theme.borderColor));
    this.style.setProperty(
        '--actor-border-glow-color', skColorToRgba(theme.borderGlowColor));
    this.style.setProperty(
        '--actor-scrim-background-val1', skColorToRgba(theme.scrimColors[0]!));
    this.style.setProperty(
        '--actor-scrim-background-val2', skColorToRgba(theme.scrimColors[1]!));
    this.style.setProperty(
        '--actor-scrim-background-val3', skColorToRgba(theme.scrimColors[2]!));
    this.style.setProperty(
        '--actor-magic-cursor-filter',
        `drop-shadow(0px 3px 5px ${skColorToRgba(theme.magicCursorColor)})`);
    this.style.setProperty(
        '--actor-chip-background-color',
        skColorToRgba(theme.chipBackgroundColor));
    this.style.setProperty(
        '--actor-chip-foreground-color',
        skColorToRgba(theme.chipForegroundColor));
  }

  private cancelMoveAnimation_() {
    if (this.moveAbortController_) {
      this.moveAbortController_.abort();
      this.moveAbortController_ = null;
    }
  }

  private cancelClickAnimation_() {
    if (this.clickAnimationAbortController_) {
      this.clickAnimationAbortController_.abort();
      this.clickAnimationAbortController_ = null;
    }
    const cursor = this.$.magicCursor;
    if (cursor && cursor.classList.contains('clicking')) {
      cursor.classList.remove('clicking');
      // Force reflow so subsequent transform changes or re-adding 'clicking'
      // take effect cleanly from the un-animated state.
      void cursor.offsetWidth;
    }
  }

  private async onTriggerClickAnimation_(): Promise<void> {
    const cursor = this.$.magicCursor;
    if (!cursor || !this.shouldShowCursor_ || !this.isCursorInitialized_) {
      return Promise.resolve();
    }

    if (this.loadingTimerId_) {
      clearTimeout(this.loadingTimerId_);
      this.loadingTimerId_ = null;
    }

    this.cancelClickAnimation_();

    cursor.classList.remove('loading');

    this.clickAnimationAbortController_ = new AbortController();
    this.$.cursorImage.addEventListener('animationend', () => {
      this.clickAnimationAbortController_ = null;
      cursor.classList.remove('clicking');
      this.startLoadingTimer_();
    }, {once: true, signal: this.clickAnimationAbortController_.signal});
    cursor.classList.add('clicking');
    return Promise.resolve();
  }

  private onMoveCursorTo_(point: Point): Promise<void> {
    if (!this.$.magicCursor || !this.shouldShowCursor_) {
      return Promise.resolve();
    }

    if (this.loadingTimerId_) {
      clearTimeout(this.loadingTimerId_);
      this.loadingTimerId_ = null;
    }

    this.$.magicCursor.classList.remove('loading');

    const scale = window.devicePixelRatio;
    const targetX = point.x / scale;
    const targetY = point.y / scale;
    // Update chip placement before the glide starts.
    this.updateCursorChipPosition_(targetX, targetY);

    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;

    // Initialize cursor position and state if first movement.
    if (!this.isCursorInitialized_) {
      this.$.magicCursor.style.opacity = '1';
      // Fade in #magicCursor and hide #cursorChip until this first move ends.
      this.$.magicCursor.classList.add('initialized', 'entering');
      this.isCursorInitialized_ = true;
      // Check if the user prefers reduced motion to determine start position.
      if (prefersReducedMotion) {
        this.currentX_ = targetX;
        this.currentY_ = targetY;
      } else {
        // Initialize cursor at the top-left or top-right corner, whichever is
        // closer to the target.
        this.currentX_ =
            (targetX < window.innerWidth / 2) ? 0 : window.innerWidth;
        this.currentY_ = 0;
      }
      this.setCursorTransform(this.currentX_, this.currentY_);
      // Querying `offsetWidth` forces a page reflow to render the magic cursor
      // before calculating the cursor movement to the target.
      void this.$.magicCursor.offsetWidth;
    }

    // Resolve early if the visual position won't change, as no 'transitionend'
    // event will fire.
    if (Math.round(targetX) === Math.round(this.currentX_) &&
        Math.round(targetY) === Math.round(this.currentY_)) {
      this.currentX_ = targetX;
      this.currentY_ = targetY;
      if (!this.moveAbortController_) {
        this.showCursorChip_();
      }
      return Promise.resolve();
    }

    // Clear resize clipping only when the cursor moves to a new position, so
    // ActorUiTabController::OnViewBoundsChanged() re-sending the same point
    // does not unhide a clipped cursor.
    this.$.magicCursor.classList.remove('clipped');

    this.cancelMoveAnimation_();
    this.cancelClickAnimation_();

    // If reduced motion is enabled, skip the movement animation and update
    // coordinates of cursor instantly to the target position.
    if (prefersReducedMotion) {
      this.$.magicCursor.style.transitionDuration = '0ms';
      this.setCursorTransform(targetX, targetY);
      this.currentX_ = targetX;
      this.currentY_ = targetY;
      this.showCursorChip_();
      return Promise.resolve();
    }

    // Calculate distance and duration for animation
    const dx = targetX - this.currentX_;
    const dy = targetY - this.currentY_;
    const distance = Math.hypot(dx, dy);
    let durationMs = Math.round(distance / this.desiredSpeedPxPerMs_);
    durationMs = Math.max(
        this.minDurationMs_, Math.min(this.maxDurationMs_, durationMs));

    const controller = new AbortController();
    this.moveAbortController_ = controller;
    const transitionFinished = new Promise<void>(resolve => {
      // TODO(crbug.com/454339982): If the transitionend event is never
      // triggered, we should resolve the callback with a false signal.
      // Resolve if this glide is interrupted or the element disconnects so the
      // Mojo callback does not hang.
      controller.signal.addEventListener('abort', () => resolve(), {
        once: true,
      });
      // Ignore bubbled transitionend events from children (such as
      // #cursorImage fading during a window resize).
      const onTransitionEnd = (e: Event) => {
        if (e.target !== this.$.magicCursor) {
          return;
        }
        this.$.magicCursor.removeEventListener(
            'transitionend', onTransitionEnd);
        this.moveAbortController_ = null;
        this.showCursorChip_();
        this.startLoadingTimer_();
        resolve();
      };
      this.$.magicCursor.addEventListener(
          'transitionend', onTransitionEnd, {signal: controller.signal});
    });

    // Update transition duration based on the distance and apply the new cursor
    // position.
    this.$.magicCursor.style.transitionDuration = `${durationMs}ms`;
    this.setCursorTransform(targetX, targetY);

    // Update internal position state
    this.currentX_ = targetX;
    this.currentY_ = targetY;
    return transitionFinished;
  }

  private startLoadingTimer_() {
    if (this.loadingTimerId_) {
      clearTimeout(this.loadingTimerId_);
    }

    // Skip the loading animation when reduced motion is enabled.
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    if (prefersReducedMotion) {
      return;
    }

    this.loadingTimerId_ = setTimeout(() => {
      if (this.$.magicCursor) {
        this.$.magicCursor.classList.add('loading');
      }
      this.loadingTimerId_ = null;
    }, 200);
  }

  setCursorTransform(drawX: number, drawY: number) {
    this.$.magicCursor.style.transform =
        `translate(${Math.round(drawX)}px, ${Math.round(drawY)}px)`;
  }

  getClickAnimationAbortSignal(): AbortSignal|null {
    return this.clickAnimationAbortController_?.signal ?? null;
  }

  getMoveAbortSignal(): AbortSignal|null {
    return this.moveAbortController_?.signal ?? null;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-overlay-app': ActorOverlayAppElement;
  }
}

customElements.define(ActorOverlayAppElement.is, ActorOverlayAppElement);
