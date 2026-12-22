// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './lhs_expanded_header.js';

import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LhsExpandedHeaderElement} from './lhs_expanded_header.js';
import {getCss} from './lhs_ghost_loader.css.js';
import {getHtml} from './lhs_ghost_loader.html.js';

/**
 * @fileoverview Skeleton of the expanded LHS that <cr-left-hand-side> shows
 * while the expanded LHS iframe loads. The markup, styles and thread line
 * timings are copied from Search. Keep in sync. Mapping doc:
 * go/ntp-lhs-ghost-loader.
 */

// Search: google3/java/com/google/search/next/aim/ui/threads/v1p5/
// loading_ghost_bars.sfc.tsx
const BAR_HEIGHT_PX = '18px';
const BAR_BORDER_RADIUS_PX = '9px';
const GHOST_BAR_WIDTHS = [85, 75, 90, 80, 95, 78, 88, 82, 92, 85];
const LOADING_BAR_INDICES = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9];

// NTP: row indices for each section stacked top-to-bottom so the shimmer moves
// continuously down the loader: logo -> menu items -> thread bars -> settings.
interface GhostSectionIndices {
  logoIndex: number;
  menuBaseIndex: number;
  threadsBaseIndex: number;
  settingsIndex: number;
}

function getSectionIndices(menuItemCount: number): GhostSectionIndices {
  const logoIndex = 0;
  const menuBaseIndex = logoIndex + 1;
  const threadsBaseIndex = menuBaseIndex + menuItemCount;
  const settingsIndex = threadsBaseIndex + LOADING_BAR_INDICES.length;
  return {logoIndex, menuBaseIndex, threadsBaseIndex, settingsIndex};
}

// Search: google3/java/com/google/search/next/aim/ui/loadingbar/
// loading_bar.sfc.tsx
const LINE_STAGGER_MS = 200;
const LAYER_1_BASE_DELAY_MS = -1600;
const LAYER_2_BASE_DELAY_MS = -5600;
const LAYER_3_BASE_DELAY_MS = -3600;

// NTP: stands in for Search's LoadingBarTdp.
export interface GhostLoadingBar {
  width: string;
  height: string;
  borderRadius: string;
  layerDelaysMs: number[];
}

// NTP: shimmer layer delays for the header, menu item, and footer placeholders.
export interface GhostShimmerDelays {
  logo: number[];
  menuItems: number[][];
  settings: number[];
}

// Search: LoadingBar().
function getLayerDelaysMs(index: number): number[] {
  const baseGap = LINE_STAGGER_MS * index;
  return [
    baseGap + LAYER_1_BASE_DELAY_MS,
    baseGap + LAYER_2_BASE_DELAY_MS,
    baseGap + LAYER_3_BASE_DELAY_MS,
  ];
}

// Search: LoadingGhostBars().
function createGhostLoadingBar(
    barIndex: number, rowIndex: number): GhostLoadingBar {
  return {
    width: `${GHOST_BAR_WIDTHS[barIndex % GHOST_BAR_WIDTHS.length]}%`,
    height: BAR_HEIGHT_PX,
    borderRadius: BAR_BORDER_RADIUS_PX,
    layerDelaysMs: getLayerDelaysMs(rowIndex),
  };
}

function createGhostLoadingBars(threadsBaseIndex: number): GhostLoadingBar[] {
  return LOADING_BAR_INDICES.map(
      index => createGhostLoadingBar(index, threadsBaseIndex + index));
}

function createGhostShimmerDelays(
    indices: GhostSectionIndices, menuItemCount: number): GhostShimmerDelays {
  return {
    logo: getLayerDelaysMs(indices.logoIndex),
    menuItems: Array.from(
        {length: menuItemCount},
        (_, index) => getLayerDelaysMs(indices.menuBaseIndex + index)),
    settings: getLayerDelaysMs(indices.settingsIndex),
  };
}

export interface LhsGhostLoaderElement {
  $: {
    header: LhsExpandedHeaderElement,
  };
}

export class LhsGhostLoaderElement extends CrLitElement {
  static get is() {
    return 'ntp-lhs-ghost-loader';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hideLogo: {type: Boolean},
      menuItemCount: {type: Number},
      ghostLoadingBars_: {type: Array},
      shimmerDelaysMs_: {type: Object},
    };
  }

  accessor hideLogo: boolean = false;
  // Number of menu item placeholders in .ghost-actions, from
  // LhsRailConfig.ghost_loader_menu_item_count (sanitized by
  // ntp_load_time_data.cc).
  accessor menuItemCount: number = 0;
  // Derived from menuItemCount in willUpdate().
  protected accessor ghostLoadingBars_: GhostLoadingBar[] = [];
  protected accessor shimmerDelaysMs_: GhostShimmerDelays = {
    logo: [],
    menuItems: [],
    settings: [],
  };

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('menuItemCount')) {
      const indices = getSectionIndices(this.menuItemCount);
      this.ghostLoadingBars_ = createGhostLoadingBars(indices.threadsBaseIndex);
      this.shimmerDelaysMs_ =
          createGhostShimmerDelays(indices, this.menuItemCount);
    }
  }

  focusCloseButton(options?: FocusOptions) {
    this.$.header.focus(options);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-lhs-ghost-loader': LhsGhostLoaderElement;
  }
}

customElements.define(LhsGhostLoaderElement.is, LhsGhostLoaderElement);
