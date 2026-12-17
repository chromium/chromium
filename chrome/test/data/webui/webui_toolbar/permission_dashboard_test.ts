// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {PermissionAction, PermissionChipTheme, PermissionPromptStyle} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {PermissionChipElement, PermissionChipState, PermissionDashboardElement, PermissionDashboardState} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

suite('PermissionDashboardTest', function() {
  let dashboard: PermissionDashboardElement;

  function createChipState(isVisible: boolean): PermissionChipState {
    return {
      isFullyCollapsed: false,
      accessibilityName: 'Camera',
      tooltip: 'Camera in use',
      isVisible: isVisible,
      iconName: 'webui-toolbar-shared:videocam',
      theme: PermissionChipTheme.kNormalVisibility,
      promptStyle: PermissionPromptStyle.kChip,
      userDecision: PermissionAction.kGranted,
      shouldShowBlockedIcon: false,
      message: 'Camera',
      stateToken: 1,
    };
  }

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Set required CSS variables that are usually provided by the location bar.
    document.body.style.setProperty('--location-bar-chip-padding', '4px');
    document.body.style.setProperty(
        '--location-bar-child-corner-radius', '16px');
    dashboard = document.createElement('permission-dashboard');
    document.body.appendChild(dashboard);
  });

  test('Render only indicator chip', async function() {
    const state: PermissionDashboardState = {
      indicatorChip: createChipState(true),
      requestChip: createChipState(false),
      isDividerVisible: false,
    };
    dashboard.dashboardState = state;
    await microtasksFinished();

    const indicator =
        dashboard.shadowRoot.querySelector<HTMLElement>('#indicator-chip');
    const request =
        dashboard.shadowRoot.querySelector<HTMLElement>('#request-chip');

    assertTrue(!!indicator);
    assertTrue(!!request);
    assertTrue(indicator.hasAttribute('visible'));
    assertFalse(request.hasAttribute('visible'));
  });

  test('Render only request chip', async function() {
    const state: PermissionDashboardState = {
      indicatorChip: createChipState(false),
      requestChip: createChipState(true),
      isDividerVisible: false,
    };
    dashboard.dashboardState = state;
    await microtasksFinished();

    const indicator =
        dashboard.shadowRoot.querySelector<HTMLElement>('#indicator-chip');
    const request =
        dashboard.shadowRoot.querySelector<HTMLElement>('#request-chip');

    assertTrue(!!indicator);
    assertTrue(!!request);
    assertFalse(indicator.hasAttribute('visible'));
    assertTrue(request.hasAttribute('visible'));

    // Request chip should not have has-divider attribute
    assertFalse(request.hasAttribute('has-divider'));
  });

  test('Render both chips and divider', async function() {
    const state: PermissionDashboardState = {
      indicatorChip: createChipState(true),
      requestChip: createChipState(true),
      isDividerVisible: true,
    };
    dashboard.dashboardState = state;
    await microtasksFinished();

    const indicator = dashboard.shadowRoot.querySelector('#indicator-chip');
    const request = dashboard.shadowRoot.querySelector('#request-chip');

    assertTrue(!!indicator);
    assertTrue(!!request);

    // Request chip should have has-divider attribute
    assertTrue(request.hasAttribute('has-divider'));
    assertFalse(indicator.hasAttribute('has-divider'));

    // Check request chip styles
    const requestStyle = window.getComputedStyle(request);
    assertEquals('-2px', requestStyle.marginLeft);

    // Check internal chip border-radius and mask
    const innerChip = request.shadowRoot!.querySelector('#chip');
    assertTrue(!!innerChip);
    const innerChipStyle = window.getComputedStyle(innerChip);
    assertEquals('0px', innerChipStyle.borderTopLeftRadius);
    assertEquals('0px', innerChipStyle.borderBottomLeftRadius);

    // Check mask-image contains radial-gradient
    assertTrue(innerChipStyle.maskImage.includes('radial-gradient'));
  });

  test('Render both chips and divider in RTL', async function() {
    document.documentElement.dir = 'rtl';
    const state: PermissionDashboardState = {
      indicatorChip: createChipState(true),
      requestChip: createChipState(true),
      isDividerVisible: true,
    };
    dashboard.dashboardState = state;
    await microtasksFinished();

    const request = dashboard.shadowRoot.querySelector('#request-chip');
    assertTrue(!!request);

    // Check request chip styles in RTL
    const requestStyle = window.getComputedStyle(request);
    // In RTL, the inline-start margin applies to margin-right
    assertEquals('-2px', requestStyle.marginRight);

    // Check internal chip border-radius and mask
    const innerChip = request.shadowRoot!.querySelector('#chip');
    assertTrue(!!innerChip);
    const innerChipStyle = window.getComputedStyle(innerChip);
    // In RTL, the straight edge is on the right side
    assertEquals('0px', innerChipStyle.borderTopRightRadius);
    assertEquals('0px', innerChipStyle.borderBottomRightRadius);

    // Mask image should flip to 100% logic
    assertTrue(innerChipStyle.maskImage.includes('radial-gradient'));
    assertTrue(innerChipStyle.maskImage.includes('100%'));

    // Cleanup
    document.documentElement.dir = 'ltr';
  });

  test(
      'Shrinks expanded request chip to ellipsize when constrained',
      async function() {
        dashboard.style.setProperty('--location-bar-height', '28px');
        dashboard.style.setProperty(
            '--location-bar-page-info-icon-vertical-padding', '2px');
        dashboard.style.setProperty(
            '--location-bar-chip-icon-size', '16px');
        dashboard.style.flex = '0 1 auto';
        dashboard.style.minWidth = '0';
        dashboard.style.width = '120px';

        const indicatorState = createChipState(true);
        indicatorState.isFullyCollapsed = true;
        const requestState = createChipState(true);
        requestState.isFullyCollapsed = false;
        requestState.message =
            'Very long permission request label that exceeds container width';

        dashboard.dashboardState = {
          indicatorChip: indicatorState,
          requestChip: requestState,
          isDividerVisible: true,
        };
        await microtasksFinished();

        const indicator =
            dashboard.shadowRoot.querySelector<HTMLElement>('#indicator-chip')!;
        const request =
            dashboard.shadowRoot.querySelector<HTMLElement>('#request-chip')!;
        const innerButton =
            request.shadowRoot!.querySelector<HTMLElement>('#chip')!;
        const messageEl =
            request.shadowRoot!.querySelector<HTMLElement>('#message')!;
        innerButton.style.transition = 'none';
        messageEl.style.transition = 'none';
        messageEl.getBoundingClientRect();

        const dashboardRight = dashboard.getBoundingClientRect().right;
        const innerButtonRight = innerButton.getBoundingClientRect().right;
        assertEquals(24, Math.round(indicator.getBoundingClientRect().width));
        assertTrue(innerButtonRight <= dashboardRight + 1);
        assertTrue(messageEl.getBoundingClientRect().right < innerButtonRight);
        assertTrue(messageEl.clientWidth > 0);
        assertTrue(messageEl.scrollWidth > messageEl.clientWidth);
      });

  // Pane traversal focuses the chips with `focusChips()`, preferring the
  // request chip.
  test('Focus chips', async function() {
    dashboard.dashboardState = {
      indicatorChip: createChipState(true),
      requestChip: createChipState(true),
      isDividerVisible: true,
    };
    await microtasksFinished();

    const request = dashboard.shadowRoot.querySelector<PermissionChipElement>(
        '#request-chip');
    const indicator = dashboard.shadowRoot.querySelector<PermissionChipElement>(
        '#indicator-chip');
    assertTrue(!!request);
    assertTrue(!!indicator);

    dashboard.focusChips();
    assertEquals(request, dashboard.shadowRoot.activeElement);
    assertEquals(request.$.chip, request.shadowRoot.activeElement);
    assertTrue(request.$.chip.matches(':focus-visible'));

    dashboard.dashboardState = {
      indicatorChip: createChipState(true),
      requestChip: createChipState(false),
      isDividerVisible: false,
    };
    await microtasksFinished();
    dashboard.focusChips();
    assertEquals(indicator, dashboard.shadowRoot.activeElement);
    assertEquals(indicator.$.chip, indicator.shadowRoot.activeElement);
    assertTrue(indicator.$.chip.matches(':focus-visible'));
  });
});
