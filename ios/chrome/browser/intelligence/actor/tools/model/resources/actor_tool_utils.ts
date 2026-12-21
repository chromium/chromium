// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Utility functions for actuation.
 */

import {safeAssignedSlot, safeChildNodes, safeElementFromPoint, safeFlatParentElement, safeGetRootNode, safeHasAttribute, safeNodeType, safeOpenShadowRoot} from '//ios/chrome/browser/intelligence/actor/tools/model/resources/safe_dom_utils.js';

// Caps how many nested open shadow roots `deepElementFromPoint` will descend
// through, preventing a deeply nested page from triggering excessive
// synchronous hit-tests on the main thread (`ShadowRoot.contains` already
// guarantees there are no cycles). Starts conservatively at 5 and can be
// raised if real pages hit deeper nesting.
const MAX_SHADOW_DOM_DEPTH = 5;

/**
 * Coordinate matching optimization_guide::proto::Coordinate.
 */
export interface Coordinate {
  x: number;
  y: number;
  pixelType: number;
}

/**
 * Action target specified via coordinates.
 */
export interface CoordinateTarget {
  coordinate: Coordinate;
}

/**
 * Action target specified via a DOM content node ID.
 */
export interface NodeIdTarget {
  contentNodeId: number;
}

/**
 * ActionTarget representing either a CoordinateTarget or a NodeIdTarget.
 *
 * Based on ActionTarget from actions_data.proto:
 * https://source.chromium.org/chromium/chromium/src/+/main:components/optimization_guide/proto/features/actions_data.proto;l=25;drc=d40c7dbce9b721e32f2befa0d8cd8a0811384995
 */
export type ActionTarget = CoordinateTarget|NodeIdTarget;

/**
 * Returns whether `val` is a valid, finite number.
 */
function isValidNumber(val: number|undefined|null): val is number {
  return typeof val === 'number' && Number.isFinite(val);
}

/**
 * Type guard to check if an ActionTarget is a NodeIdTarget.
 */
export function isNodeIdTarget(target: unknown): target is NodeIdTarget {
  return typeof target === 'object' && target !== null &&
      isValidNumber((target as NodeIdTarget).contentNodeId);
}

/**
 * Type guard to check if an ActionTarget is a CoordinateTarget.
 */
export function isCoordinateTarget(target: unknown):
    target is CoordinateTarget {
  if (typeof target !== 'object' || target === null) {
    return false;
  }
  const coord = (target as CoordinateTarget).coordinate;
  return typeof coord === 'object' && coord !== null &&
      isValidNumber(coord.x) && isValidNumber(coord.y) &&
      isValidNumber(coord.pixelType);
}

/**
 * Resolves a hit on a bare slotted `Text` child of `host` (for example,
 * `<my-button>Submit</my-button>` projected into
 * `<button><slot></slot></button>`) to the enclosing non-`<slot>` element in
 * the shadow tree. `elementFromPoint` returns `host` in that case instead of
 * the wrapping element, so this walks direct slotted `Text` children only when
 * `shadowRoot.elementFromPoint` returns `host` itself.
 */
function findSlottedTextContainer(
    host: Element, clientX: number, clientY: number): Element|null {
  const children = safeChildNodes(host);
  let range: Range|null = null;
  for (let i = 0; i < children.length; i++) {
    const child = children[i];
    if (!child || safeNodeType(child) !== Node.TEXT_NODE) {
      continue;
    }
    const slot = safeAssignedSlot(child);
    if (!slot) {
      continue;
    }
    const container = safeFlatParentElement(slot);
    if (!container || container === host) {
      continue;
    }
    const root = safeGetRootNode(container);
    if (!(root instanceof ShadowRoot)) {
      continue;
    }
    if (!range) {
      range = document.createRange();
    }
    range.selectNodeContents(child);
    const rects = range.getClientRects();
    for (let j = 0; j < rects.length; j++) {
      const rect = rects[j];
      if (!rect || rect.width <= 0 || rect.height <= 0 || clientX < rect.left ||
          clientX > rect.right || clientY < rect.top || clientY > rect.bottom) {
        continue;
      }
      if (root.elementsFromPoint(clientX, clientY).includes(container)) {
        return container;
      }
    }
  }
  return null;
}

/**
 * Returns the deepest element at viewport CSS coordinates `(clientX, clientY)`,
 * piercing open shadow roots only.
 */
export function deepElementFromPoint(clientX: number, clientY: number): Element|
    null {
  let element = safeElementFromPoint(document, clientX, clientY);
  for (let depth = 0; element && depth < MAX_SHADOW_DOM_DEPTH; depth++) {
    const shadowRoot = safeOpenShadowRoot(element);
    if (!shadowRoot) {
      return element;
    }
    const next = shadowRoot.elementFromPoint(clientX, clientY);
    // `ShadowRoot.contains` never crosses shadow boundaries, so `true` proves
    // strict descent into `shadowRoot`'s own tree scope.
    if (next instanceof Element && shadowRoot.contains(next)) {
      element = next;
      continue;
    }
    // `elementFromPoint` returns the host itself either when hitting the host
    // directly (for example, its padding or an empty shadow root) or when
    // hitting a bare slotted `Text` child (whose DOM parent is the host). Check
    // for the slotted-text case; otherwise return the host.
    if (next === element) {
      const slottedContainer =
          findSlottedTextContainer(element, clientX, clientY);
      if (slottedContainer) {
        return slottedContainer;
      }
    }
    return element;
  }
  return element;
}

/**
 * Returns the element at the given coordinates, accounting for pixel type.
 *
 * @param coordinate The coordinate specifying position and pixel type.
 * @return An object containing the target element and the transformed client
 *     coordinates.
 */
export function getElementFromPoint(coordinate: Coordinate):
    {element: Element|null, clientX: number, clientY: number} {
  // See components/optimization_guide/proto/features/common_quality_data.proto
  // for the definition of PixelType.
  const PixelType = {
    UNSPECIFIED: 0,
    DIPS: 1,
    PHYSICAL: 2,
  };

  // UNSPECIFIED and DIPS are assumed to be viewport coordinates (no change).
  let clientX = coordinate.x;
  let clientY = coordinate.y;

  if (coordinate.pixelType === PixelType.PHYSICAL) {
    // PHYSICAL (Hardware Pixels).
    const dpr = window.devicePixelRatio;
    // Adjust for device pixel ratio.
    clientX /= dpr;
    clientY /= dpr;
  }

  return {
    element: deepElementFromPoint(clientX, clientY),
    clientX: clientX,
    clientY: clientY,
  };
}

/**
 * Checks whether an element is disabled.
 * @param element The DOM element to check.
 * @return True if the element is disabled.
 */
export function isDisabled(element: Element): boolean {
  if (element instanceof HTMLButtonElement ||
      element instanceof HTMLInputElement ||
      element instanceof HTMLSelectElement ||
      element instanceof HTMLTextAreaElement ||
      element instanceof HTMLOptGroupElement ||
      element instanceof HTMLOptionElement ||
      element instanceof HTMLFieldSetElement) {
    return Boolean(element.disabled);
  }
  // Protect against DOM clobbering (e.g. form[name="hasAttribute"]).
  return safeHasAttribute(element, 'disabled');
}
