// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from 'chrome://resources/js/assert.js';

/**
 * Elements on the New Tab Footer. This enum must match the numbering for
 * FooterElement in enums.xml. These values are persisted to logs. Entries
 * should not be renumbered, removed or reused.
 */
// LINT.IfChange(FooterElement)
export enum FooterElement {
  OTHER = 0,
  CUSTOMIZE_BUTTON = 1,
  EXTENSION_NAME = 2,
  MANAGEMENT_NOTICE = 3,
  BACKGROUND_ATTRIBUTION = 4,
  CONTEXT_MENU = 5,
  MAX_VALUE = CONTEXT_MENU,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:FooterElement)

/** Structural subset of NewTabFooterHandlerInterface shared by footers. */
export interface FooterActionHandler {
  openManagementPage(): void;
  openUrlInCurrentTab(url: string): void;
  showContextMenu(point: {x: number, y: number}): void;
}

export function recordFooterClick(element: FooterElement) {
  // In rare cases, chrome.metricsPrivate is not available.
  // TODO(crbug.com/40162029): Remove this check once the bug is fixed.
  if (!chrome.metricsPrivate) {
    return;
  }
  chrome.metricsPrivate.recordEnumerationValue(
      'NewTabPage.Footer.Click', element, FooterElement.MAX_VALUE + 1);
}

export function handleManagementNoticeClick(
    handler: FooterActionHandler, e: Event) {
  e.preventDefault();
  recordFooterClick(FooterElement.MANAGEMENT_NOTICE);
  handler.openManagementPage();
}

export function handleBackgroundAttributionClick(
    handler: FooterActionHandler, url: string|null|undefined, e: Event) {
  e.preventDefault();
  recordFooterClick(FooterElement.BACKGROUND_ATTRIBUTION);
  assert(url);
  handler.openUrlInCurrentTab(url);
}

export function handleContextMenu(handler: FooterActionHandler, e: MouseEvent) {
  e.preventDefault();
  handler.showContextMenu({x: Math.round(e.clientX), y: Math.round(e.clientY)});
  recordFooterClick(FooterElement.CONTEXT_MENU);
}
