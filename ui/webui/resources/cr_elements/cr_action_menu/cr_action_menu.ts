// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../cr_shared_vars.css.js';

import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {FocusOutlineManager} from '//resources/js/focus_outline_manager.js';
import {FocusRow} from '//resources/js/focus_row.js';
import {focusWithoutInk} from '//resources/js/focus_without_ink.js';
import {isMac, isWindows} from '//resources/js/platform.js';
import {getDeepActiveElement} from '//resources/js/util.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './cr_action_menu.css.js';
import {getHtml} from './cr_action_menu.html.js';

/**
 * @param e The focusout event.
 * @param element The element that should contain the focus.
 * @return Whether the focus is moving outside of the element.
 */
function hasFocusoutOutside(e: FocusEvent, element: Element|null): boolean {
  return !element || !element.contains(e.relatedTarget as Node);
}

/**
 * @return Whether the Unbounded Element API is available. The API is only
 *     installed in contexts and on platforms that can host an external OS
 *     surface, so it must be feature detected before use.
 */
function isUnboundedSupported(): boolean {
  return 'showUnboundedElement' in HTMLElement.prototype;
}

export interface ShowAtConfig {
  top?: number;
  left?: number;
  width?: number;
  height?: number;
  anchorAlignmentX?: AnchorAlignment;
  anchorAlignmentY?: AnchorAlignment;
  minX?: number;
  minY?: number;
  maxX?: number;
  maxY?: number;
  noOffset?: boolean;
}

export interface ShowAtPositionConfig {
  top: number;
  left: number;
  width?: number;
  height?: number;
  anchorAlignmentX?: AnchorAlignment;
  anchorAlignmentY?: AnchorAlignment;
  minX?: number;
  minY?: number;
  maxX?: number;
  maxY?: number;
}

export enum AnchorAlignment {
  BEFORE_START = -2,
  AFTER_START = -1,
  CENTER = 0,
  BEFORE_END = 1,
  AFTER_END = 2,
}

const DROPDOWN_ITEM_CLASS: string = 'dropdown-item';

const SELECTABLE_DROPDOWN_ITEM_QUERY: string =
    `.${DROPDOWN_ITEM_CLASS}:not([hidden]):not([disabled])`;

const AFTER_END_OFFSET: number = 10;

const ANCHOR_ALIGNMENT_TO_BLOCK_AREA: Record<AnchorAlignment, string> = {
  [AnchorAlignment.BEFORE_START]: 'self-block-start',
  [AnchorAlignment.AFTER_START]: 'span-self-block-end',
  [AnchorAlignment.CENTER]: 'span-all',
  [AnchorAlignment.BEFORE_END]: 'span-self-block-start',
  [AnchorAlignment.AFTER_END]: 'self-block-end',
};

const ANCHOR_ALIGNMENT_TO_INLINE_AREA: Record<AnchorAlignment, string> = {
  [AnchorAlignment.BEFORE_START]: 'self-inline-start',
  [AnchorAlignment.AFTER_START]: 'span-self-inline-end',
  [AnchorAlignment.CENTER]: 'span-all',
  [AnchorAlignment.BEFORE_END]: 'span-self-inline-start',
  [AnchorAlignment.AFTER_END]: 'self-inline-end',
};

/**
 * Returns the point to start along the X or Y axis given a start and end
 * point to anchor to, the length of the target and the direction to anchor
 * in. If honoring the anchor would force the menu outside of min/max, this
 * will ignore the anchor position and try to keep the menu within min/max.
 */
function getStartPointWithAnchor(
    start: number, end: number, menuLength: number,
    anchorAlignment: AnchorAlignment, min: number, max: number): number {
  let startPoint = 0;
  switch (anchorAlignment) {
    case AnchorAlignment.BEFORE_START:
      startPoint = start - menuLength;
      break;
    case AnchorAlignment.AFTER_START:
      startPoint = start;
      break;
    case AnchorAlignment.CENTER:
      startPoint = (start + end - menuLength) / 2;
      break;
    case AnchorAlignment.BEFORE_END:
      startPoint = end - menuLength;
      break;
    case AnchorAlignment.AFTER_END:
      startPoint = end;
      break;
    default:
      assertNotReachedCase(anchorAlignment);
  }

  if (startPoint + menuLength > max) {
    startPoint = end - menuLength;
  }
  if (startPoint < min) {
    startPoint = start;
  }

  startPoint = Math.max(min, Math.min(startPoint, max - menuLength));

  return startPoint;
}

function getDefaultShowConfig(): ShowAtPositionConfig {
  return {
    top: 0,
    left: 0,
    height: 0,
    width: 0,
    anchorAlignmentX: AnchorAlignment.AFTER_START,
    anchorAlignmentY: AnchorAlignment.AFTER_START,
    minX: 0,
    minY: 0,
    maxX: 0,
    maxY: 0,
  };
}

export interface CrActionMenuElement {
  $: {
    contentNode: HTMLSlotElement,
    dialog: HTMLDialogElement,
    wrapper: HTMLElement,
  };
}

export class CrActionMenuElement extends CrLitElement {
  static get is() {
    return 'cr-action-menu';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // Accessibility text of the menu. Should be something along the lines of
      // "actions", or "more actions".
      accessibilityLabel: {type: String},

      // Setting this flag will make the menu listen for content size changes
      // and reposition to its anchor accordingly.
      autoReposition: {type: Boolean},

      // Setting this flag will cause the menu to automatically close when
      // focus moves outside the menu.
      autoCloseOnFocusout: {type: Boolean},

      // Setting this flag keeps the menu open when the host window resizes,
      // e.g. for hosts that resize their own window to make room for the
      // menu. Such hosts are responsible for repositioning the menu.
      keepOpenOnResize: {type: Boolean},

      open: {
        type: Boolean,
        notify: true,
      },

      // Setting this flag will cause the menu to open as a non-modal dialog.
      // Useful when the menu needs to remain open while interacting with
      // other parts of the page.
      nonModal: {
        type: Boolean,
        reflect: true,
      },

      // Descriptor of the menu. Should be something along the lines of "menu"
      roleDescription: {type: String},

      // Enables Unbounded Element support on the internal <dialog>, allowing
      // the action menu to render into an external OS surface outside the host
      // window/WebContents. Positioning uses CSS anchor positioning against the
      // display's work area, and the menu does not automatically close on host
      // window resize.
      useUnbounded_: {type: Boolean},
    };
  }
  accessor accessibilityLabel: string|undefined;
  accessor autoReposition: boolean = false;
  accessor autoCloseOnFocusout: boolean = false;
  accessor keepOpenOnResize: boolean = false;
  accessor open: boolean = false;
  accessor roleDescription: string|undefined;
  accessor nonModal: boolean = false;
  protected accessor useUnbounded_: boolean = false;

  /**
   * Enables unbounded mode, which renders the menu into an external OS
   * surface, allowing it to extend outside the host window. Unbounded mode is
   * only enabled if the Unbounded Element API is supported in this
   * environment, and cannot be disabled once enabled.
   *
   * Note: This awaits the pending rendering update so that the `unbounded`
   * attribute is applied to the inner <dialog> before it resolves.
   * showUnboundedElement() rejects if that attribute is not already present,
   * so this must be awaited before the menu is first opened.
   *
   * @return Whether unbounded mode is enabled.
   */
  async setUnbounded(): Promise<boolean> {
    if (!isUnboundedSupported()) {
      console.warn(
          'CrActionMenu: Unbounded Element API is not supported in this ' +
          'environment.');
      return false;
    }

    this.useUnbounded_ = true;
    await this.updateComplete;
    return true;
  }

  // Tracks the listeners added on `window` while the menu is open.
  private windowEventTracker_: EventTracker = new EventTracker();
  private resizeObserver_: ResizeObserver|null = null;
  private hasMousemoveListener_: boolean = false;
  private anchorElement_: HTMLElement|null = null;
  private lastConfig_: ShowAtPositionConfig|null = null;

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.removeListeners_();
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.addEventListener('keydown', this.onKeyDown_.bind(this));
    this.addEventListener('mouseover', this.onMouseover_);
    this.addEventListener('click', this.onClick_);
    this.addEventListener('focusout', this.onFocusout_.bind(this));
  }

  /**
   * Exposing internal <dialog> elements for tests.
   */
  getDialog(): HTMLDialogElement {
    return this.$.dialog;
  }

  private getUnboundedDialog_(): UnboundedDialogElement {
    return this.$.dialog as UnboundedDialogElement;
  }

  private showUnboundedDialog_(source: HTMLElement) {
    this.getUnboundedDialog_()
        .showUnboundedElement({source})
        .then(() => {
          this.fire('unbounded-shown');
        })
        .catch(err => this.handleUnboundedError_('showUnboundedElement', err));
  }

  private hideUnboundedDialog_() {
    this.getUnboundedDialog_().hideUnboundedElement().catch(
        err => this.handleUnboundedError_('hideUnboundedElement', err));
  }

  private handleUnboundedError_(operation: string, err: unknown) {
    if (err instanceof DOMException && err.name === 'AbortError') {
      // AbortError is expected if the unbounded element is dismissed by user
      // action (e.g. ESC key) before presentation completes.
      return;
    }
    console.error(`${operation} failed:`, err);
    if (operation === 'showUnboundedElement') {
      this.fire('unbounded-show-error');
    }
  }

  private removeListeners_() {
    this.windowEventTracker_.removeAll();

    if (this.resizeObserver_) {
      this.resizeObserver_.disconnect();
      this.resizeObserver_ = null;
    }
  }

  private onFocusout_(e: FocusEvent) {
    if (this.autoCloseOnFocusout && hasFocusoutOutside(e, this)) {
      this.close();
    }
  }

  protected onNativeDialogClose_(e: Event) {
    // Ignore any 'close' events not fired directly by the <dialog> element.
    if (e.target !== this.$.dialog) {
      return;
    }

    // Catch and re-fire the 'close' event such that it bubbles across Shadow
    // DOM v1.
    this.fire('close');
  }

  private onClick_(e: Event) {
    if (e.composedPath()[0] === this.$.dialog) {
      this.close();
      e.stopPropagation();
    }
  }

  private onKeyDown_(e: KeyboardEvent) {
    e.stopPropagation();

    if (e.key === 'Tab' || e.key === 'Escape') {
      this.close();
      if (e.key === 'Tab') {
        this.fire('tabkeyclose', {shiftKey: e.shiftKey});
      }
      e.preventDefault();
      return;
    }

    if ((e.key !== 'Enter' || (isMac && e.ctrlKey)) && e.key !== 'ArrowUp' &&
        e.key !== 'ArrowDown') {
      return;
    }

    const options = Array.from(
        this.querySelectorAll<HTMLElement>(SELECTABLE_DROPDOWN_ITEM_QUERY));
    if (options.length === 0) {
      return;
    }

    const focused = getDeepActiveElement();
    const index = options.findIndex(
        option => FocusRow.getFocusableElement(option) === focused);

    if (e.key === 'Enter') {
      // If a menu item has focus, don't change focus or close menu on 'Enter'.
      if (index !== -1) {
        return;
      }

      if (isWindows || isMac) {
        this.close();
        e.preventDefault();
        return;
      }
    }

    e.preventDefault();
    this.updateFocus_(options, index, e.key !== 'ArrowUp');

    if (!this.hasMousemoveListener_) {
      this.hasMousemoveListener_ = true;
      this.addEventListener('mousemove', e => {
        this.onMouseover_(e);
        this.hasMousemoveListener_ = false;
      }, {once: true});
    }
  }

  private focusElement_(el: HTMLElement) {
    // preventScroll is only applied when useUnbounded is true to prevent
    // scrolling the host document while preserving full keyboard
    // accessibility and focus outline indicators.
    el.focus({preventScroll: this.useUnbounded_});
  }

  private onMouseover_(e: Event) {
    const item =
        (e.composedPath() as HTMLElement[])
            .find(
                el => el.matches && el.matches(SELECTABLE_DROPDOWN_ITEM_QUERY));
    this.focusElement_(item || this.$.wrapper);
  }

  private updateFocus_(
      options: HTMLElement[], focusedIndex: number, next: boolean) {
    const numOptions = options.length;
    assert(numOptions > 0);
    let index;
    if (focusedIndex === -1) {
      index = next ? 0 : numOptions - 1;
    } else {
      const delta = next ? 1 : -1;
      index = (numOptions + focusedIndex + delta) % numOptions;
    }
    this.focusElement_(options[index]!);
  }

  close(unboundedAlreadyDismissed: boolean = false) {
    if (!this.open) {
      return;
    }
    this.open = false;

    if (this.useUnbounded_ && !unboundedAlreadyDismissed) {
      this.hideUnboundedDialog_();
    }

    // Removing 'resize' and 'popstate' listeners when dialog is closed.
    this.removeListeners_();

    // Closing the native <dialog> is required for both standard and unbounded
    // menus: hideUnboundedElement() only tears down the external platform
    // surface, leaving the HTML <dialog> open in DOM until close() is called.
    this.$.dialog.close();
    if (this.anchorElement_) {
      assert(this.anchorElement_);
      focusWithoutInk(this.anchorElement_);
      this.anchorElement_ = null;
    }
    if (this.lastConfig_) {
      this.lastConfig_ = null;
    }
  }

  /**
   * Shows the menu anchored to the given element. In unbounded mode, only
   * `anchorAlignmentX`, `anchorAlignmentY`, and `noOffset` are supported on
   * `config` (coordinate and clamping overrides are not supported because
   * Blink CSS anchor positioning computes geometry and screen clamping).
   */
  showAt(anchorElement: HTMLElement, config?: ShowAtConfig) {
    this.anchorElement_ = anchorElement;
    // Scroll the anchor element into view so that the bounding rect will be
    // accurate for where the menu should be shown.
    this.anchorElement_.scrollIntoViewIfNeeded();

    if (this.useUnbounded_) {
      assert(
          config?.top === undefined && config?.left === undefined &&
          config?.width === undefined && config?.height === undefined &&
          config?.minX === undefined && config?.minY === undefined &&
          config?.maxX === undefined && config?.maxY === undefined);
      this.openDialog_(undefined, config);
      this.focusElement_(this.$.wrapper);
      return;
    }

    const rect = this.anchorElement_.getBoundingClientRect();

    let height = rect.height;
    if (config && !config.noOffset &&
        config.anchorAlignmentY === AnchorAlignment.AFTER_END) {
      // When an action menu is positioned after the end of an element, the
      // action menu can appear too far away from the anchor element, typically
      // because anchors tend to have padding. So we offset the height a bit
      // so the menu shows up slightly closer to the content of anchor.
      height -= AFTER_END_OFFSET;
    }

    this.showAtPosition(Object.assign(
        {
          top: rect.top,
          left: rect.left,
          height: height,
          width: rect.width,
          // Default to anchoring towards the left.
          anchorAlignmentX: AnchorAlignment.BEFORE_END,
        },
        config));
    this.focusElement_(this.$.wrapper);
  }

  /**
   * Shows the menu anchored to the given box. The anchor alignment is
   * specified as an X and Y alignment which represents a point in the anchor
   * where the menu will align to, which can have the menu either before or
   * after the given point in each axis. Center alignment places the center of
   * the menu in line with the center of the anchor. Coordinates are relative to
   * the top-left of the viewport.
   *
   *            y-start
   *         _____________
   *         |           |
   *         |           |
   *         |   CENTER  |
   * x-start |     x     | x-end
   *         |           |
   *         |anchor box |
   *         |___________|
   *
   *             y-end
   *
   * For example, aligning the menu to the inside of the top-right edge of
   * the anchor, extending towards the bottom-left would use a alignment of
   * (BEFORE_END, AFTER_START), whereas centering the menu below the bottom
   * edge of the anchor would use (CENTER, AFTER_END).
   *
   * Note: Not supported when unbounded mode is enabled (`setUnbounded()`).
   * Unbounded menus rely on Blink CSS anchor positioning (`position-anchor:
   * auto`) anchored to a DOM element via `showAt()` rather than manual viewport
   * coordinates.
   */
  showAtPosition(config: ShowAtPositionConfig) {
    assert(!this.useUnbounded_);
    this.openDialog_(config);
  }

  private openDialog_(
      positionConfig?: ShowAtPositionConfig, unboundedConfig?: ShowAtConfig) {
    assert(this.useUnbounded_ === (positionConfig === undefined));

    // Save the scroll position of the viewport.
    const doc = document.scrollingElement!;
    const scrollLeft = doc.scrollLeft;
    const scrollTop = doc.scrollTop;

    // Reset position so that layout is not affected by the previous position,
    // and so that the dialog is positioned at the top-start corner of the
    // document.
    this.resetStyle_();
    this.nonModal ? this.$.dialog.show() : this.$.dialog.showModal();
    this.open = true;

    if (this.useUnbounded_) {
      assert(this.anchorElement_);
      this.positionUnboundedDialog_(unboundedConfig);
      this.showUnboundedDialog_(this.anchorElement_);
    } else {
      positionConfig!.top += scrollTop;
      positionConfig!.left += scrollLeft;

      this.positionDialog_(Object.assign(
          {
            minX: scrollLeft,
            minY: scrollTop,
            maxX: scrollLeft + doc.clientWidth,
            maxY: scrollTop + doc.clientHeight,
          },
          positionConfig));
    }

    // Restore the scroll position.
    doc.scrollTop = scrollTop;
    doc.scrollLeft = scrollLeft;
    this.addListeners_();

    // Focus the first selectable item.
    const openedByKey = FocusOutlineManager.forDocument(document).visible;
    if (openedByKey) {
      const firstSelectableItem =
          this.querySelector<HTMLElement>(SELECTABLE_DROPDOWN_ITEM_QUERY);
      if (firstSelectableItem) {
        requestAnimationFrame(() => {
          // Wait for the next animation frame for the dialog to become visible.
          this.focusElement_(firstSelectableItem);
        });
      }
    }
  }

  private resetStyle_() {
    this.$.dialog.style.left = '';
    this.$.dialog.style.right = '';
    this.$.dialog.style.top = this.useUnbounded_ ? '' : '0';
    this.$.dialog.style.marginBlockStart = '';
    this.$.dialog.style.positionAnchor = '';
    this.$.dialog.style.positionArea = '';
  }

  private positionUnboundedDialog_(config?: ShowAtConfig) {
    const alignmentX = config?.anchorAlignmentX ?? AnchorAlignment.BEFORE_END;
    const alignmentY = config?.anchorAlignmentY ?? AnchorAlignment.AFTER_START;
    this.$.dialog.style.positionAnchor = 'auto';
    this.$.dialog.style.positionArea =
        `${ANCHOR_ALIGNMENT_TO_BLOCK_AREA[alignmentY]} ` +
        `${ANCHOR_ALIGNMENT_TO_INLINE_AREA[alignmentX]}`;
    if (!config?.noOffset && alignmentY === AnchorAlignment.AFTER_END) {
      this.$.dialog.style.marginBlockStart = `-${AFTER_END_OFFSET}px`;
    }
  }

  /**
   * Position the dialog using the coordinates in config. Coordinates are
   * relative to the top-left of the viewport when scrolled to (0, 0).
   */
  private positionDialog_(config: ShowAtPositionConfig) {
    this.lastConfig_ = config;
    const c = Object.assign(getDefaultShowConfig(), config);

    const top = c.top;
    const left = c.left;
    const bottom = top + c.height!;
    const right = left + c.width!;

    // Flip the X anchor in RTL.
    const rtl = getComputedStyle(this).direction === 'rtl';
    if (rtl) {
      c.anchorAlignmentX! *= -1;
    }

    let originRect: DOMRect|null = null;
    if (this.nonModal) {
      // A non-modal dialog is positioned relative to its containing block
      // rather than the top layer. Probe (0, 0) in that coordinate space so
      // viewport coordinates can be converted to containing-block offsets even
      // across shadow roots or positioned ancestors. This assumes that the
      // containing block isn't scaled (e.g. by `transform` or `zoom`). The
      // dialog's width doesn't depend on where it's placed (see
      // cr_action_menu.css), and only the start edge is set.
      this.$.dialog.style.top = '0px';
      this.$.dialog.style.left = rtl ? '' : '0px';
      this.$.dialog.style.right = rtl ? '0px' : '';
      originRect = this.$.dialog.getBoundingClientRect();
    }

    // The non-modal path uses the exact size from `originRect` rather than
    // `offsetWidth`/`offsetHeight`, which are rounded.
    const menuWidth = originRect ? originRect.width : this.$.dialog.offsetWidth;
    const menuHeight =
        originRect ? originRect.height : this.$.dialog.offsetHeight;
    const menuLeft = getStartPointWithAnchor(
        left, right, menuWidth, c.anchorAlignmentX!, c.minX!, c.maxX!);
    const menuTop = getStartPointWithAnchor(
        top, bottom, menuHeight, c.anchorAlignmentY!, c.minY!, c.maxY!);

    if (originRect) {
      // `menuLeft` and `menuTop` are in document coordinates.
      const doc = document.scrollingElement!;
      const viewportLeft = menuLeft - doc.scrollLeft;
      const viewportTop = menuTop - doc.scrollTop;
      if (rtl) {
        this.$.dialog.style.right =
            (originRect.right - viewportLeft - menuWidth) + 'px';
      } else {
        this.$.dialog.style.left = (viewportLeft - originRect.left) + 'px';
      }
      this.$.dialog.style.top = (viewportTop - originRect.top) + 'px';
      return;
    }

    if (rtl) {
      const menuRight =
          document.scrollingElement!.clientWidth - menuLeft - menuWidth;
      this.$.dialog.style.right = menuRight + 'px';
    } else {
      this.$.dialog.style.left = menuLeft + 'px';
    }

    this.$.dialog.style.top = menuTop + 'px';
  }

  protected onSlotchange_() {
    for (const node of this.$.contentNode.assignedElements({flatten: true})) {
      if (node.classList.contains(DROPDOWN_ITEM_CLASS) &&
          !node.getAttribute('role')) {
        node.setAttribute('role', 'menuitem');
      }
    }
  }

  /**
   * In unbounded mode, the native OS popup window can be dismissed directly by
   * light dismiss (e.g. clicking outside the host document), firing a
   * Blink 'beforetoggle' ToggleEvent when its presentation state transitions to
   * 'closed'. We listen for this event to close the dialog when the unbounded
   * window gets light dismissed.
   */
  protected onDialogBeforetoggle_(e: Event) {
    if (!this.useUnbounded_) {
      return;
    }
    const toggleEvent = e as Event & {newState?: string};
    if (toggleEvent.newState === 'closed' && this.open) {
      this.close(/*unboundedAlreadyDismissed=*/ true);
    }
  }

  // Not `close()` itself: listeners would pass the event as its
  // `unboundedAlreadyDismissed` argument.
  private onWindowPopstate_() {
    this.close();
  }

  private onWindowResize_() {
    if (!this.keepOpenOnResize) {
      this.close();
    }
  }

  private addListeners_() {
    // The menu may be shown again while open, e.g. to place it again. Don't
    // add the listeners or the resize observer twice.
    this.removeListeners_();
    this.windowEventTracker_.add(
        window, 'popstate', this.onWindowPopstate_.bind(this));
    if (this.useUnbounded_) {
      // Unbounded menus stay open across host window/zoom resizes, and Blink
      // CSS anchor positioning automatically repositions and flips the dialog
      // when its size changes without needing `autoReposition`'s JS
      // ResizeObserver.
      return;
    }
    this.windowEventTracker_.add(
        window, 'resize', this.onWindowResize_.bind(this));

    if (this.autoReposition) {
      this.resizeObserver_ = new ResizeObserver(() => {
        if (this.lastConfig_) {
          this.positionDialog_(this.lastConfig_);
          this.fire('cr-action-menu-repositioned');  // For easier testing.
        }
      });

      this.resizeObserver_.observe(this.$.dialog);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-action-menu': CrActionMenuElement;
  }
}

customElements.define(CrActionMenuElement.is, CrActionMenuElement);
