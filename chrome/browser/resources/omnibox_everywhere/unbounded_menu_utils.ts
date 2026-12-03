// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';

// Minimum pointer movement (CSS px) after an unbounded menu closes before
// clearing `suppress-dropdown-hover`. Absorbs AppKit's synthetic
// mouseEntered/mouseMoved delivered when the popup window tears down.
export const POST_MENU_POINTER_MOVE_THRESHOLD_PX = 3;

/**
 * Suppresses dropdown hover on `host` after an unbounded menu closes until the
 * user moves the pointer by at least `POST_MENU_POINTER_MOVE_THRESHOLD_PX` or
 * presses a key.
 */
export class PostMenuHoverSuppressor {
  private host_: HTMLElement;
  private anchorPoint_: {x: number, y: number}|null = null;

  constructor(host: HTMLElement) {
    this.host_ = host;
  }

  private onPointerMove_ = (e: PointerEvent) => {
    if (this.anchorPoint_ === null) {
      this.anchorPoint_ = {x: e.clientX, y: e.clientY};
      return;
    }
    if (Math.hypot(
            e.clientX - this.anchorPoint_.x, e.clientY - this.anchorPoint_.y) <
        POST_MENU_POINTER_MOVE_THRESHOLD_PX) {
      return;
    }
    this.clear();
  };

  activate() {
    this.anchorPoint_ = null;
    this.host_.toggleAttribute('suppress-dropdown-hover', true);
    document.addEventListener('pointermove', this.onPointerMove_, true);
    document.addEventListener('pointerdown', this.clear, true);
    document.addEventListener('wheel', this.clear, true);
    document.addEventListener('keydown', this.clear, true);
  }

  clear = () => {
    this.anchorPoint_ = null;
    document.removeEventListener('pointermove', this.onPointerMove_, true);
    document.removeEventListener('pointerdown', this.clear, true);
    document.removeEventListener('wheel', this.clear, true);
    document.removeEventListener('keydown', this.clear, true);
    this.host_.removeAttribute('suppress-dropdown-hover');
  };
}

/**
 * Installs capture listeners on `shadowRoot` so clicking the '+' entrypoint
 * button while its unbounded menu is open toggles the menu closed instead of
 * letting the browser light-dismiss on pointerdown and immediately reopen on
 * click.
 */
export function installContextMenuToggleCloseListeners(
    shadowRoot: ShadowRoot|null, isEnabled: () => boolean,
    getEntrypoint: () => ContextualEntrypointAndMenuElement | null,
    isMenuOpen: () => boolean, closeMenu: () => void) {
  if (!shadowRoot) {
    return;
  }
  let wasOpenOnPointerDown = false;
  let pointerupAbortController: AbortController|null = null;
  let pointerupTimeoutId: number|null = null;
  const clearPointerupListener = () => {
    pointerupAbortController?.abort();
    pointerupAbortController = null;
    if (pointerupTimeoutId !== null) {
      clearTimeout(pointerupTimeoutId);
      pointerupTimeoutId = null;
    }
  };
  shadowRoot.addEventListener('pointerdown', (e: Event) => {
    const pointerEvent = e as PointerEvent;
    if (!isEnabled() || pointerEvent.button !== 0) {
      return;
    }
    const button =
        getEntrypoint()?.shadowRoot?.querySelector('#entrypointButton');
    if (!button || !pointerEvent.composedPath().includes(button)) {
      return;
    }
    clearPointerupListener();
    wasOpenOnPointerDown = isMenuOpen();
    if (wasOpenOnPointerDown) {
      pointerupAbortController = new AbortController();
      window.addEventListener('pointerup', () => {
        pointerupTimeoutId = setTimeout(() => {
          pointerupTimeoutId = null;
          wasOpenOnPointerDown = false;
        }, 0);
      }, {once: true, signal: pointerupAbortController.signal});
    }
  }, {capture: true});
  shadowRoot.addEventListener('pointercancel', () => {
    clearPointerupListener();
    wasOpenOnPointerDown = false;
  }, {capture: true});
  shadowRoot.addEventListener('click', (e: Event) => {
    if (!isEnabled()) {
      return;
    }
    const button =
        getEntrypoint()?.shadowRoot?.querySelector('#entrypointButton');
    if (!button || !e.composedPath().includes(button)) {
      return;
    }
    clearPointerupListener();
    const wasOpen = wasOpenOnPointerDown || isMenuOpen();
    wasOpenOnPointerDown = false;
    if (wasOpen) {
      e.stopPropagation();
      e.preventDefault();
      closeMenu();
    }
  }, {capture: true});
}
