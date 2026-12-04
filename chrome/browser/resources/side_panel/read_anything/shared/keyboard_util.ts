// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {isRTL} from '//resources/js/util.js';

const HORIZONTAL_ARROWS = ['ArrowRight', 'ArrowLeft'];
const VERTICAL_ARROWS = ['ArrowUp', 'ArrowDown'];
const ALL_ARROWS = HORIZONTAL_ARROWS.concat(VERTICAL_ARROWS);
const ACTIVATION_KEYS = ['Enter', ' '];

// Returns the next item to focus in the list of focusableElements, depending
// on which key is used and whether the UI is LTR or RTL.
export function getNewIndex(
    key: string, target: HTMLElement,
    focusableElements: HTMLElement[]): number {
  let currentIndex = focusableElements.indexOf(target);
  if (!isArrow(key)) {
    return currentIndex;
  }
  const direction = isForwardArrow(key) ? 1 : -1;
  // If target wasn't found in focusable elements, and we're going
  // backwards, adjust currentIndex so we move to the last focusable element
  if (currentIndex === -1 && direction === -1) {
    currentIndex = focusableElements.length;
  }
  // Move to the next focusable item in the menu, wrapping around
  // if we've reached the end or beginning.
  return (currentIndex + direction + focusableElements.length) %
      focusableElements.length;
}

export function isArrow(key: string): boolean {
  return ALL_ARROWS.includes(key);
}

export function isForwardArrow(key: string): boolean {
  return key === 'ArrowDown' || key === (isRTL() ? 'ArrowLeft' : 'ArrowRight');
}

export function isBackwardArrow(key: string): boolean {
  return key === 'ArrowUp' || key === (isRTL() ? 'ArrowRight' : 'ArrowLeft');
}

export function isHorizontalArrow(key: string): boolean {
  return HORIZONTAL_ARROWS.includes(key);
}

export function isVerticalArrow(key: string): boolean {
  return VERTICAL_ARROWS.includes(key);
}

export function hasNoModifiers(e: KeyboardEvent): boolean {
  return !e.metaKey && !e.ctrlKey && !e.altKey && !e.shiftKey;
}

// Ignores held-down keys, so holding Alt+L doesn't keep turning line focus on
// and off.
//
// AltGr (the right Alt key on many non-US keyboards) types extra characters,
// e.g. ł on Polish layouts. Windows reports it as Ctrl+Alt, so Ctrl must be up.
export function isLineFocusShortcut(e: KeyboardEvent): boolean {
  return !e.repeat && e.altKey && !e.ctrlKey && !e.metaKey && !e.shiftKey &&
      (e.key?.toLowerCase() === 'l' || e.code === 'KeyL');
}

// Ignores held-down keys, so holding K doesn't keep toggling read aloud
// play/pause.
export function isPlayPauseShortcut(e: KeyboardEvent): boolean {
  return !e.repeat && e.key?.toLowerCase() === 'k' && hasNoModifiers(e);
}

export function isActivationKey(key: string): boolean {
  return ACTIVATION_KEYS.includes(key);
}
