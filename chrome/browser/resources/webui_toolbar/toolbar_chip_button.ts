// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <if expr="is_win or is_chromeos">
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
// </if>
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './toolbar_chip_button.css.js';
import {getHtml} from './toolbar_chip_button.html.js';

// <if expr="is_win or is_chromeos">
// Pointer events that indicate Blink has up-to-date knowledge of the pointer
// position and button state, and hence that `:hover` and `:active` are accurate
// again. Other than pointerdown, this is only the case if no buttons are
// pressed, see clearStalePointerState_().
const STALE_POINTER_STATE_CLEAR_EVENTS =
    ['pointerenter', 'pointermove', 'pointerleave', 'pointerdown'];
// </if>

export interface ToolbarChipButtonElement {
  $: {
    button: HTMLElement,
    background: HTMLElement,
  };
}

/**
 * toolbar-chip-button is the shared pill-shaped button for WebUI toolbar
 * controls that can have text, icons, or both. Their native counterparts come
 * from different Views classes: ToolbarButtons (e.g. back, app menu, avatar,
 * pinned actions), location bar IconLabelBubbleViews (e.g. location icon,
 * content setting and page action icons) and extension actions
 * (ToolbarActionView, a views::MenuButton).
 *
 * It only implements what these controls share (see toolbar_chip_button.css).
 * Each control's own CSS maps its native class's states and colors (e.g. Mac
 * inactive window, engaged, IPH, anchored bubble, ink drop colors) onto the
 * chip's --toolbar-chip-* variables.
 *
 * Slots:
 * - prefix-icon: Icon before the text.
 * - Default slot: Text content.
 * - suffix-icon: Icon after the text.
 */
export class ToolbarChipButtonElement extends CrLitElement {
  static get is() {
    return 'toolbar-chip-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      ariaLabel: {type: String},
      ariaDescription: {type: String},
      tooltip: {type: String},
      ariaHasPopup: {type: String},
      ariaExpanded: {type: String},
      ariaPressed: {type: String},
      disabled: {
        type: Boolean,
        reflect: true,
      },
      // Draws the focus ring outwards from the button boundary (2px gap, 2px
      // ring) instead of universally inset. Used by inner-Omnibox chips like
      // Page Actions.
      outsetFocusRing: {
        type: Boolean,
        reflect: true,
        attribute: 'outset-focus-ring',
      },
      animatesLabel: {
        type: Boolean,
        reflect: true,
        attribute: 'animates-label',
      },
      buttonTabIndex: {
        type: Number,
      },
      buttonRole: {
        type: String,
      },
      flatEdge: {
        type: String,
        reflect: true,
        attribute: 'flat-edge',
      },
      isMenuOpen: {
        type: Boolean,
        reflect: true,
        attribute: 'is-menu-open',
      },
    };
  }

  /** Accessibility label for the inner button. */
  override accessor ariaLabel: string = '';

  /**
   * Accessibility description for the inner button. When null (default), the
   * `aria-description` attribute is omitted so Blink can fall back to `title`
   * unless `tooltip` matches `ariaLabel`. Pass an explicit empty string (`''`)
   * to suppress `title` fallback.
   */
  override accessor ariaDescription: string|null = null;

  /** Tooltip text to show on hover. */
  accessor tooltip: string = '';

  /** Indicates that the button triggers a popup. */
  override accessor ariaHasPopup: string|null = null;

  /** Indicates whether the popup triggered by the button is expanded. */
  override accessor ariaExpanded: string|null = null;

  /** Indicates the current pressed state of a toggle button. */
  override accessor ariaPressed: string|null = null;

  /** Whether the button is disabled. */
  accessor disabled: boolean = false;

  /**
   * Whether the label should animate (e.g., when the text content changes or
   * when the chip transitions between states).
   */
  accessor animatesLabel: boolean = false;
  // Draws an outward-expanding focus ring instead of an inset focus ring.
  accessor outsetFocusRing: boolean = false;
  accessor buttonTabIndex: number = -1;

  /**
   * ARIA role for the inner button (e.g. 'img'). When unset, the inner button
   * keeps its implicit 'button' role.
   */
  accessor buttonRole: string|null = null;

  /**
   * Flattens one logical side of the pill so the chip visually joins an
   * adjacent companion chip as a split button (e.g. the Glic button and the
   * actor task icon). Uses logical sides, so it mirrors automatically in RTL,
   * matching Views ToolbarButton::SetFlipCanvasOnPaintForRTLUI().
   */
  accessor flatEdge: 'start'|'end'|null = null;

  /**
   * Whether a menu or bubble anchored to the button is open, which locks the
   * button in its highlighted state.
   */
  accessor isMenuOpen: boolean = false;

  // <if expr="is_win or is_chromeos">
  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    // While a menu holds mouse capture, mouse events never reach the renderer,
    // so after the menu closes, Blink's `:hover` and `:active` state for this
    // button may be stale until a mouse move with no buttons pressed reaches
    // the toolbar:
    // - Mouse exits are not delivered, so `:hover` keeps matching even if the
    //   pointer has moved away. On Windows, the menu is in another aura root,
    //   and aura::WindowEventDispatcher::OnOtherRootGotCapture() doesn't send
    //   a mouse exit there. On ChromeOS, the menu is in the same aura root, and
    //   aura::WindowEventDispatcher::UpdateCapture() redirects mouse events to
    //   the menu without sending a mouse exit.
    // - If the menu was opened during a mouse press (e.g. the overflow button,
    //   which opens its menu on press), the release goes to the menu, so
    //   `:active` keeps matching.
    // Suppress the hover and pressed highlights until pointer input reaches the
    // button again, at which point `:hover` and `:active` are accurate.
    if (changedProperties.get('isMenuOpen') === true && !this.isMenuOpen) {
      this.toggleAttribute('suppress-stale-pointer-state', true);
      for (const type of STALE_POINTER_STATE_CLEAR_EVENTS) {
        this.addEventListener(type, this.clearStalePointerState_);
      }
    }
  }

  private clearStalePointerState_ = (e: Event) => {
    // Blink only clears a stale `:active` state on a mouse move with no buttons
    // pressed. A pointerdown starts a new press, so `:active` is accurate then.
    if (e.type !== 'pointerdown' && (e as PointerEvent).buttons !== 0) {
      return;
    }
    this.removeAttribute('suppress-stale-pointer-state');
    for (const type of STALE_POINTER_STATE_CLEAR_EVENTS) {
      this.removeEventListener(type, this.clearStalePointerState_);
    }
  };
  // </if>

  override focus(options?: FocusOptions) {
    // `focus()` is a no-op on the focused element, so blur first if a focus
    // ring is requested for a button that has focus without one (e.g. after a
    // mouse click). Check `activeElement` rather than `:focus`, which doesn't
    // match while the frame itself is unfocused (e.g. a focus request that
    // arrives before the frame regains focus).
    if (options?.focusVisible &&
        this.shadowRoot.activeElement === this.$.button &&
        !this.$.button.matches(':focus-visible')) {
      this.$.button.blur();
    }
    this.$.button.focus(options);
  }

  protected getAriaDescription_(): string|null {
    if (this.ariaDescription !== null) {
      return this.ariaDescription;
    }
    // Match Views ViewAccessibility::OnTooltipTextChanged(): suppress Blink's
    // `title` fallback when the tooltip matches `aria-label` so screen readers
    // do not announce the same string twice.
    if (this.tooltip && this.tooltip === this.ariaLabel) {
      return '';
    }
    return null;
  }

  protected onPrefixIconSlotchange_(e: Event) {
    const slot = e.target as HTMLSlotElement;
    this.toggleAttribute('has-prefix-icon', slot.assignedElements().length > 0);
  }

  protected onSuffixIconSlotchange_(e: Event) {
    const slot = e.target as HTMLSlotElement;
    this.toggleAttribute('has-suffix-icon', slot.assignedElements().length > 0);
  }
}

customElements.define(ToolbarChipButtonElement.is, ToolbarChipButtonElement);

declare global {
  interface HTMLElementTagNameMap {
    'toolbar-chip-button': ToolbarChipButtonElement;
  }
}
