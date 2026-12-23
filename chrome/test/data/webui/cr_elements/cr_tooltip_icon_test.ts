// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/policy/cr_tooltip_icon.js';

import type {CrTooltipIconElement} from 'chrome://resources/cr_elements/policy/cr_tooltip_icon.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('CrTooltipIcon', function() {
  let tooltipIcon: CrTooltipIconElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    tooltipIcon = document.createElement('cr-tooltip-icon');
    document.body.appendChild(tooltipIcon);
  });

  test('DefaultStateAndFocusableElement', function() {
    assertEquals('', tooltipIcon.iconAriaLabel);
    assertEquals('', tooltipIcon.iconClass);
    assertEquals('', tooltipIcon.tooltipText);
    assertEquals('top', tooltipIcon.tooltipPosition);
    assertEquals(tooltipIcon.$.indicator, tooltipIcon.getFocusableElement());

    const indicator = tooltipIcon.shadowRoot.querySelector('cr-icon');
    assertTrue(!!indicator);
    assertEquals(tooltipIcon.$.indicator, indicator);
    assertEquals(0, indicator.tabIndex);
    assertEquals('img', indicator.role);
    assertEquals('tooltip', indicator.getAttribute('aria-describedby'));
    assertEquals('', indicator.ariaLabel);
    assertEquals('', indicator.icon);

    const tooltip = tooltipIcon.shadowRoot.querySelector('cr-tooltip');
    assertTrue(!!tooltip);
    assertEquals('indicator', tooltip.for);
    assertEquals('top', tooltip.position);
    assertTrue(tooltip.fitToVisibleBounds);
    assertEquals('', tooltip.textContent.trim());
  });

  test('PropertiesUpdateIconAndTooltip', async function() {
    tooltipIcon.iconAriaLabel = 'Managed by policy';
    tooltipIcon.iconClass = 'cr20:domain';
    tooltipIcon.tooltipText = 'This setting is managed by your administrator';
    tooltipIcon.tooltipPosition = 'bottom';
    await microtasksFinished();

    const indicator = tooltipIcon.shadowRoot.querySelector('cr-icon');
    assertTrue(!!indicator);
    assertEquals('Managed by policy', indicator.ariaLabel);
    assertEquals('cr20:domain', indicator.icon);

    const tooltip = tooltipIcon.shadowRoot.querySelector('cr-tooltip');
    assertTrue(!!tooltip);
    assertEquals('bottom', tooltip.position);
    assertEquals(
        'This setting is managed by your administrator',
        tooltip.textContent.trim());
  });
});
