// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {getClickSourceType, getContextMenuPosition, HelpBubbleAnchorMixin, isPrimaryClick} from '/shared/toolbar_button.js';
import type {OverflowMenuItem} from '/shared/toolbar_ui_api.mojom-webui.js';
import type {OverflowButtonControlState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {getCss} from './overflow_button.css.js';
import {getHtml} from './overflow_button.html.js';

const OverflowButtonElementBase = HelpBubbleAnchorMixin(CrLitElement);

export class OverflowButtonElement extends OverflowButtonElementBase {
  static get is() {
    return 'overflow-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      state: {type: Object},
      getOverflowedMenuItems: {type: Object},
      hasHighlightedOverflowAnchor_: {type: Boolean},
    };
  }

  accessor state: OverflowButtonControlState = {
    isContextMenuVisible: false,
  };

  accessor getOverflowedMenuItems: () => OverflowMenuItem[] = () => [];

  protected accessor hasHighlightedOverflowAnchor_: boolean = false;

  // Element identifiers of overflowed actions that should be tracked on this
  // overflow button so bubbles can anchor to it.
  private overflowedElementIds_: string[] = [];
  // TrackedElementManager allows only one identifier per HTML element, so each
  // overflowed identifier gets its own overlay element covering this button.
  private overflowAnchors_ = new Map<string, HTMLElement>();
  private highlightedOverflowIds_ = new Set<string>();

  override connectedCallback() {
    super.connectedCallback();
    if (this.hasUpdated) {
      this.syncOverflowAnchors_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.syncOverflowAnchors_();
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.syncOverflowAnchors_();
  }

  /**
   * Updates the set of overflowed element identifiers tracked by this button.
   * Existing identifiers are preserved in place so any bubbles anchored to them
   * are not disrupted.
   */
  setOverflowedElementIds(ids: string[]) {
    this.overflowedElementIds_ = ids;
    this.syncOverflowAnchors_();
  }

  // Reconciles the overlay anchor elements in `#overflowAnchors` with
  // `overflowedElementIds_`, preserving existing anchors in place so bubbles
  // anchored to them are not disrupted. When disconnected or not yet rendered,
  // removes all anchors while retaining `overflowedElementIds_` so they are
  // restored on reconnect.
  private syncOverflowAnchors_() {
    const container =
        this.shadowRoot.querySelector<HTMLElement>('#overflowAnchors');
    const desiredIds = new Set(
        this.isConnected && container ? this.overflowedElementIds_ : []);
    const trackedElementManager = TrackedElementManager.getInstance();

    // Stop tracking and remove anchors for actions that are no longer
    // overflowed (or when disconnected).
    for (const [id, anchor] of this.overflowAnchors_) {
      if (!desiredIds.has(id)) {
        trackedElementManager.stopTracking(anchor);
        anchor.remove();
        this.overflowAnchors_.delete(id);
        this.highlightedOverflowIds_.delete(id);
      }
    }

    // Create and track a new overlay anchor for each newly overflowed action.
    if (container) {
      for (const id of desiredIds) {
        if (!this.overflowAnchors_.has(id)) {
          const anchor = document.createElement('div');
          anchor.className = 'overflow-anchor';
          anchor.setAttribute('aria-hidden', 'true');
          container.appendChild(anchor);
          this.overflowAnchors_.set(id, anchor);
          trackedElementManager.startTracking(anchor, id, {
            onHighlightChanged: (highlighted: boolean) => {
              if (highlighted) {
                this.highlightedOverflowIds_.add(id);
              } else {
                this.highlightedOverflowIds_.delete(id);
              }
              this.updateOverflowAnchorHighlight_();
            },
          });
        }
      }
    }

    this.updateOverflowAnchorHighlight_();
  }

  private updateOverflowAnchorHighlight_() {
    this.hasHighlightedOverflowAnchor_ = this.highlightedOverflowIds_.size > 0;
  }

  protected getLabel_(): string {
    return loadTimeData.getString('overflowButtonTooltip');
  }
  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(
        loadTimeData.getString('overflowButtonTooltip'));
  }

  protected onPointerdown_(e: PointerEvent) {
    // To match Views' MenuButtonController behavior:
    // Mouse events trigger the menu immediately on press.
    // Touch/Gesture events are ignored on press and instead trigger on tap
    // (release).
    if (e.pointerType !== 'mouse' || !isPrimaryClick(e)) {
      return;
    }
    this.handleMenuClick_(e);
  }

  protected onClick_(e: PointerEvent) {
    // Handle keyboard (detail === 0) and touch clicks (tap/release) here.
    // Mouse clicks (detail > 0) are ignored here because they were already
    // handled immediately on pointerdown to match Views' behavior.
    if (e.detail === 0 || e.pointerType !== 'mouse') {
      this.handleMenuClick_(e);
    }
  }

  // Shows a popup menu containing menu items corresponding to any overflowed
  // controls.
  private handleMenuClick_(e: Event) {
    TrackedElementManager.getInstance().notifyElementActivated(this);
    BrowserProxyImpl.getInstance().toolbarUIHandler.showOverflowMenu(
        this.getOverflowedMenuItems(), getContextMenuPosition(this),
        getClickSourceType(e));
  }
}

customElements.define(OverflowButtonElement.is, OverflowButtonElement);

declare global {
  interface HTMLElementTagNameMap {
    'overflow-button': OverflowButtonElement;
  }
}
