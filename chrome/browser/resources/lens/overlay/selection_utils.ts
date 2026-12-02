// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Utility file for storing shared types and helper functions for
 * the different selection components.
 */

// The number of pixels the pointer needs to move before being considered a drag
export const DRAG_THRESHOLD = 5;

export enum DragFeature {
  NONE = 0,
  TEXT = 1,
  MANUAL_REGION = 2,
  POST_SELECTION = 3,
}

export enum GestureState {
  // No gesture is currently happening.
  NOT_STARTED = 0,
  // A gesture is starting, indicated by a pointerdown event.
  STARTING = 1,
  // A drag is currently happening, indicated by pointer moving far enough away
  // from the initial gesture position.
  DRAGGING = 2,
  // A drag is finished, indicated by a pointerup event.
  FINISHED = 3,
}

export enum CursorType {
  DEFAULT = 0,
  POINTER = 1,
  CROSSHAIR = 2,
  TEXT = 3,
}

// Specifies which feature is requesting to control the Shimmer. Features are
// ordered by priority, meaning requesters with higher enum values can take
// control from lower value requesters, but not vice versa. For example, if
// CURSOR is the requester, and a new focus region gets called for SEGMENTATION,
// the focus region request will be executed. But if CURSOR sends a focus region
// request while SEGMENTATION has control, the request will be ignored.
export enum ShimmerControlRequester {
  NONE = 0,
  CURSOR = 1,
  POST_SELECTION = 2,
  SEGMENTATION = 3,
  SEARCHBOX = 4,
  MANUAL_REGION = 5,
  TRANSLATE = 6,
}

// Region sent to OverlayShimmerCanvasElement to focus the shimmer on.
// The numbers should be normalized to the image dimensions, between 0 and 1.
export interface OverlayShimmerFocusedRegion {
  top: number;
  left: number;
  width: number;
  height: number;
  requester: ShimmerControlRequester;
}

// Request to unfocus a region and relinquish control from the given requester.
export interface OverlayShimmerUnfocusRegion {
  requester: ShimmerControlRequester;
}

export interface GestureEvent {
  // The state of this event.
  state: GestureState;
  // The x coordinate (pixel value) this gesture started at.
  startX: number;
  // The y coordinate (pixel value) this gesture started at.
  startY: number;
  // The x coordinate (pixel value) this gesture is currently at.
  clientX: number;
  // The y coordinate (pixel value) this gesture is currently at.
  clientY: number;
  // The pointer type (e.g. 'mouse', 'touch', 'pen') that started this gesture.
  pointerType?: string;
  // High-frequency or inter-frame pointer coordinates collected since the
  // previous drag frame, in client coordinates.
  coalescedPoints?: Point[];
}

/** A simple interface representing a point. */
export interface Point {
  x: number;
  y: number;
}

// Returns an empty GestureEvent
export function emptyGestureEvent(): GestureEvent {
  return {
    state: GestureState.NOT_STARTED,
    startX: 0,
    startY: 0,
    clientX: 0,
    clientY: 0,
    pointerType: '',
  };
}

/**
 * Helper function to dispatch event to focus the shimmer on a region. This
 * should be used instead of directly dispatching the event, so if
 * implementation changes, it can be easily changed across the codebase.
 */
export function focusShimmerOnRegion(
    dispatchEl: HTMLElement, top: number, left: number, width: number,
    height: number, requester: ShimmerControlRequester) {
  dispatchEl.dispatchEvent(
      new CustomEvent<OverlayShimmerFocusedRegion>('focus-region', {
        bubbles: true,
        composed: true,
        detail: {
          top,
          left,
          width,
          height,
          requester,
        },
      }));
}

/**
 * Helper function to dispatch event to unfocus the shimmer. This should be used
 * instead of directly dispatching the event, so if implementation changes, it
 * can be easily changed across the codebase.
 */
export function unfocusShimmer(
    dispatchEl: HTMLElement, requester: ShimmerControlRequester) {
  dispatchEl.dispatchEvent(
      new CustomEvent<OverlayShimmerUnfocusRegion>('unfocus-region', {
        bubbles: true,
        composed: true,
        detail: {requester},
      }));
}

// Converts the clientX and clientY to be relative to the given parent bounds
// instead of the viewport. If the event is out of the parent bounds, returns
// the closest point to those bounds.
export function getRelativeCoordinate(
    coord: Point, parentBounds: DOMRect): Point {
  return {
    x: Math.max(0, Math.min(coord.x, parentBounds.right) - parentBounds.left),
    y: Math.max(0, Math.min(coord.y, parentBounds.bottom) - parentBounds.top),
  };
}

// Normalizes a list of points to the parent bounds.
export function normalizePoints(
    points: Point[], parentBounds: DOMRect): Point[] {
  return points.map(p => {
    const relative = getRelativeCoordinate(p, parentBounds);
    return {
      x: relative.x / parentBounds.width,
      y: relative.y / parentBounds.height,
    };
  });
}

// Calculates a bounding box from a list of normalized points.
export function calculateBoundingBox(points: Point[]):
    {top: number, left: number, width: number, height: number} {
  let minX = 1;
  let minY = 1;
  let maxX = 0;
  let maxY = 0;
  points.forEach(p => {
    minX = Math.min(minX, p.x);
    minY = Math.min(minY, p.y);
    maxX = Math.max(maxX, p.x);
    maxY = Math.max(maxY, p.y);
  });
  return {
    top: minY,
    left: minX,
    width: maxX - minX,
    height: maxY - minY,
  };
}

// Calculates a center rotated box from a list of normalized points.
export function calculateCenterRotatedBox(points: Point[]) {
  const bounds = calculateBoundingBox(points);
  return {
    box: {
      x: bounds.left + (bounds.width / 2),
      y: bounds.top + (bounds.height / 2),
      width: bounds.width,
      height: bounds.height,
    },
    rotation: 0,
  };
}
