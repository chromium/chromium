// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/new_tab_page.js';

import type {LhsExpandedHeaderElement} from 'chrome://new-tab-page/new_tab_page.js';
import {TooltipPosition} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {LAYOUT_TOLERANCE_PX} from './test_support.js';

const CLOSE_SIDEBAR_LABEL = 'Close sidebar';

suite('NewTabPageLhsExpandedHeaderTest', () => {
  async function createHeader(parent: HTMLElement = document.body):
      Promise<LhsExpandedHeaderElement> {
    const header = document.createElement('ntp-lhs-expanded-header');
    parent.appendChild(header);
    await microtasksFinished();
    return header;
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Like new_tab_page.html, so that cr-tooltip's offsetParent (body) aligns
    // with the initial containing block at x = 0.
    document.body.style.margin = '0';
    loadTimeData.overrideValues({
      aimThreadsCloseSidebarLabel: CLOSE_SIDEBAR_LABEL,
    });
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.margin = '';
    document.documentElement.dir = '';
  });

  test(
      'renders close button, flex height, static host, and slotted content',
      async () => {
        const header = document.createElement('ntp-lhs-expanded-header');
        const slotted = document.createElement('div');
        slotted.textContent = 'Header content';
        header.appendChild(slotted);
        document.body.appendChild(header);
        await microtasksFinished();

        assertEquals(
            CLOSE_SIDEBAR_LABEL,
            header.$.closeButton.getAttribute('aria-label'));
        const headerRect = header.getBoundingClientRect();
        assertNear(82, headerRect.height, LAYOUT_TOLERANCE_PX);
        assertNear(
            headerRect.top + 30,
            header.$.closeButton.getBoundingClientRect().top,
            LAYOUT_TOLERANCE_PX);
        assertEquals('static', getComputedStyle(header).position);

        const slot = header.shadowRoot.querySelector<HTMLSlotElement>('slot');
        assertTrue(!!slot);
        assertTrue(slot.assignedElements().includes(slotted));

        // Taller slotted content (like .ghost-logo: 44px at y=32) expands the
        // flex header automatically (32 + 44 + 12 = 88px) without moving
        // #closeButton from y=30.
        slotted.style.marginBlockStart = '32px';
        slotted.style.blockSize = '44px';
        const grownHeaderRect = header.getBoundingClientRect();
        assertNear(88, grownHeaderRect.height, LAYOUT_TOLERANCE_PX);
        assertNear(
            grownHeaderRect.top + 30,
            header.$.closeButton.getBoundingClientRect().top,
            LAYOUT_TOLERANCE_PX);
      });

  test('fires bubbling composed close-rail event on click', async () => {
    const wrapper = document.createElement('div');
    document.body.appendChild(wrapper);
    const header = await createHeader(wrapper);

    const whenHeaderEvent = eventToPromise('close-rail', header);
    const whenWrapperEvent = eventToPromise('close-rail', wrapper);
    header.$.closeButton.click();

    const [headerEvent, wrapperEvent] =
        await Promise.all([whenHeaderEvent, whenWrapperEvent]);
    assertTrue(headerEvent.bubbles);
    assertTrue(headerEvent.composed);
    assertEquals(headerEvent, wrapperEvent);
    assertTrue(headerEvent instanceof CustomEvent);
    assertTrue(headerEvent.detail instanceof MouseEvent);
  });

  test('focuses close button when focus() is called', async () => {
    const header = await createHeader();

    header.focus();
    assertEquals(header.$.closeButton, header.shadowRoot.activeElement);
  });

  test(
      'positions close tooltip outside overflow-hidden parent in LTR and RTL',
      async () => {
        function createOverflowContainer(): HTMLElement {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const container = document.createElement('div');
          container.style.width = '261px';
          container.style.height = '400px';
          container.style.overflow = 'hidden';
          document.body.appendChild(container);
          return container;
        }

        // LTR: tooltip appears 16px to the right of #closeButton, escaping the
        // 261px x 400px overflow: hidden parent.
        const ltrContainer = createOverflowContainer();
        const ltrHeader = await createHeader(ltrContainer);
        const ltrTooltip = ltrHeader.$.closeTooltip;
        assertEquals('closeButton', ltrTooltip.for);
        assertEquals(TooltipPosition.RIGHT, ltrTooltip.position);
        assertEquals(CLOSE_SIDEBAR_LABEL, ltrTooltip.textContent.trim());

        ltrTooltip.show();
        const ltrButtonRect = ltrHeader.$.closeButton.getBoundingClientRect();
        const ltrTooltipRect = ltrTooltip.$.tooltip.getBoundingClientRect();
        const ltrContainerRect = ltrContainer.getBoundingClientRect();
        assertNear(
            ltrButtonRect.right + 16, ltrTooltipRect.left, LAYOUT_TOLERANCE_PX);
        assertTrue(ltrTooltipRect.left > ltrContainerRect.right);

        // RTL: tooltip appears 16px to the left of #closeButton, escaping the
        // 261px x 400px overflow: hidden parent.
        document.documentElement.dir = 'rtl';
        const rtlContainer = createOverflowContainer();
        const rtlHeader = await createHeader(rtlContainer);
        const rtlTooltip = rtlHeader.$.closeTooltip;
        assertEquals('closeButton', rtlTooltip.for);
        assertEquals(TooltipPosition.LEFT, rtlTooltip.position);
        assertEquals(CLOSE_SIDEBAR_LABEL, rtlTooltip.textContent.trim());

        rtlTooltip.show();
        const rtlButtonRect = rtlHeader.$.closeButton.getBoundingClientRect();
        const rtlTooltipRect = rtlTooltip.$.tooltip.getBoundingClientRect();
        const rtlContainerRect = rtlContainer.getBoundingClientRect();
        assertNear(
            rtlButtonRect.left - 16, rtlTooltipRect.right, LAYOUT_TOLERANCE_PX);
        assertTrue(rtlTooltipRect.right < rtlContainerRect.left);
      });
});
