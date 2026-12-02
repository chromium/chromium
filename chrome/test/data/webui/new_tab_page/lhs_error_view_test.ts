// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/new_tab_page.js';

import type {LhsErrorViewElement, LhsExpandedHeaderElement} from 'chrome://new-tab-page/new_tab_page.js';
import {TooltipPosition} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {LAYOUT_TOLERANCE_PX} from './test_support.js';

suite('NewTabPageLhsErrorViewTest', () => {
  let errorView: LhsErrorViewElement;

  async function createErrorView(): Promise<LhsErrorViewElement> {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    errorView = document.createElement('ntp-lhs-error-view');
    errorView.style.width = '261px';
    errorView.style.height = '400px';
    document.body.appendChild(errorView);
    await microtasksFinished();
    return errorView;
  }

  setup(async () => {
    document.body.style.margin = '0';
    await createErrorView();
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.margin = '';
    document.documentElement.dir = '';
  });

  test('renders error notice, icon, and localized strings', () => {
    const notice = errorView.shadowRoot.querySelector<HTMLElement>('.notice');
    assertTrue(!!notice);
    assertEquals('alert', notice.getAttribute('role'));

    const icon = errorView.shadowRoot.querySelector<CrIconElement>('cr-icon');
    assertTrue(!!icon);
    assertEquals('cr:error', icon.icon);

    const title = errorView.shadowRoot.querySelector<HTMLElement>('#title');
    assertTrue(!!title);
    assertEquals(
        loadTimeData.getString('aimThreadsOfflineTitle'),
        title.textContent.trim());

    const description =
        errorView.shadowRoot.querySelector<HTMLElement>('#description');
    assertTrue(!!description);
    assertEquals(
        loadTimeData.getString('aimThreadsOfflineDescription'),
        description.textContent.trim());

    const retryButton =
        errorView.shadowRoot.querySelector<HTMLElement>('#retryButton');
    assertTrue(!!retryButton);
    assertEquals(
        loadTimeData.getString('aimThreadsRetryLabel'),
        retryButton.textContent.trim());

    const header = errorView.shadowRoot.querySelector<LhsExpandedHeaderElement>(
        'ntp-lhs-expanded-header')!;
    assertTrue(!!header);
    const closeButton = header.$.closeButton;
    assertEquals(
        loadTimeData.getString('aimThreadsCloseSidebarLabel'),
        closeButton.getAttribute('aria-label'));
  });

  test('fires close-rail and retry-load events on button clicks', async () => {
    const header = errorView.shadowRoot.querySelector<LhsExpandedHeaderElement>(
        'ntp-lhs-expanded-header')!;
    assertTrue(!!header);
    const closePromise = eventToPromise('close-rail', errorView);
    header.$.closeButton.click();
    await closePromise;

    const retryButton =
        errorView.shadowRoot.querySelector<HTMLElement>('#retryButton');
    assertTrue(!!retryButton);
    const retryPromise = eventToPromise('retry-load', errorView);
    retryButton.click();
    await retryPromise;
  });

  test('positions close tooltip in LTR and RTL', async () => {
    async function assertTooltipPosition(
        dir: 'ltr'|'rtl', expectedPosition: TooltipPosition) {
      document.documentElement.dir = dir;
      await createErrorView();

      const header =
          errorView.shadowRoot.querySelector<LhsExpandedHeaderElement>(
              'ntp-lhs-expanded-header')!;
      assertTrue(!!header);
      const closeButton = header.$.closeButton;
      const closeTooltip = header.$.closeTooltip;
      assertEquals('closeButton', closeTooltip.for);
      assertEquals(expectedPosition, closeTooltip.position);
      assertEquals(
          loadTimeData.getString('aimThreadsCloseSidebarLabel'),
          closeTooltip.textContent.trim());

      closeTooltip.show();
      const closeButtonRect = closeButton.getBoundingClientRect();
      const tooltipRect = closeTooltip.$.tooltip.getBoundingClientRect();
      const viewRect = errorView.getBoundingClientRect();
      if (dir === 'ltr') {
        assertNear(
            closeButtonRect.right + 16, tooltipRect.left, LAYOUT_TOLERANCE_PX);
        assertTrue(tooltipRect.left > viewRect.right);
      } else {
        assertNear(
            closeButtonRect.left - 16, tooltipRect.right, LAYOUT_TOLERANCE_PX);
        assertTrue(tooltipRect.right < viewRect.left);
      }
    }

    await assertTooltipPosition('ltr', TooltipPosition.RIGHT);
    await assertTooltipPosition('rtl', TooltipPosition.LEFT);
  });
});
