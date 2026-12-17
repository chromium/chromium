// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {OverflowMenuItem} from '/shared/toolbar_ui_api.mojom-webui.js';

/**
 * Interface for elements whose sizing or visibility responds dynamically
 * to toolbar layout width changes. When a ResponsiveControl's minumum
 * or preferred width changes (or the behavior of its expandUpToPreferredWidth()
 * method), it must trigger a layout by dispayching a `request-layout`
 * CustomEvent with `{bubbles: true, composed: true}` to cause the toolbar to
 * layout its controls again.
 */
export interface ResponsiveControl extends EventTarget {
  /**
   * Whether the control is pinned/enabled and should be shown if it fits.
   */
  shouldBeShown(): boolean;

  /**
   * Sets the control to its minimum width. If the element can be hidden, it is.
   */
  setToMinWidth(): void;

  /**
   * Unconditionally sets the control to its preferred width without considering
   * window sizing or other control state.
   */
  setToPreferredWidth(): void;

  /**
   * Expands the control up to its preferred width. If expanding causes the
   * container to overflow, the control is responsible for shrinking back.
   */
  expandUpToPreferredWidth(): void;

  /**
   * Returns items of controls that are hidden and therefore
   * need to be added to the overflow menu. Returns an empty Array if there are
   * no such controls managed by this ResponsiveControl.
   */
  controlsToAddToOverflowMenu(): OverflowMenuItem[];

  /**
   * Returns element identifiers of overflowed controls that should be tracked
   * on the overflow button while they are hidden due to overflow (for example,
   * pinned toolbar actions so bubbles can anchor to the overflow button).
   */
  getOverflowedElementIds?(): string[];

  /**
   * Returns true if an animation that affects the control's width (e.g., a CSS
   * transition of its width or margins) is running. Such animations change the
   * control's width on every animation frame without requesting a layout, so
   * while any control returns true, the toolbar lays itself out on every
   * animation frame, before the frame is rendered. Controls with such
   * animations must implement this method, checking every element whose width
   * is animated. They should also request a layout when an animation may
   * start. Otherwise, the per-frame layouts would only start once the toolbar's
   * ResizeObserver notices the width change, a frame late.
   */
  hasRunningWidthAnimation?(): boolean;
}

// Matches the names of the width-affecting CSS properties that toolbar controls
// transition. Blink reports logical properties by their physical names (e.g.,
// margin-inline-end as margin-right in LTR), so the margin and padding patterns
// match any longhand.
const WIDTH_PROPERTY_REGEX =
    /^(?:(?:min-|max-)?width|(?:margin|padding)(?:-[a-z-]+)?|(?:column-)?gap)$/;

/**
 * Returns true if `element` has a running CSS transition on a property that
 * affects its width. Transitions on other properties (e.g., opacity) are
 * ignored, so they don't cause unnecessary layouts. Only checks transitions
 * targeting `element` itself, not its descendants or pseudo-elements.
 */
export function elementHasRunningWidthTransition(element: Element): boolean {
  return element.getAnimations().some(animation => {
    return animation instanceof CSSTransition &&
        WIDTH_PROPERTY_REGEX.test(animation.transitionProperty) &&
        animation.playState === 'running';
  });
}
