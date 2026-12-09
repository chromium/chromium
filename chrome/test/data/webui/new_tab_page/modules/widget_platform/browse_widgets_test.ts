// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {BrowseWidgetsElement} from 'chrome://new-tab-page/lazy_load.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageModulesBrowseWidgetsTest', () => {
  let browseWidgets: BrowseWidgetsElement;
  let events: string[];

  async function createBrowseWidgets(): Promise<void> {
    browseWidgets = document.createElement('ntp-browse-widgets');
    events = [];
    browseWidgets.addEventListener(
        'browse-widgets-click', () => events.push('browse-widgets-click'));
    browseWidgets.addEventListener(
        'dismiss-click', () => events.push('dismiss-click'));
    document.body.appendChild(browseWidgets);
    await microtasksFinished();
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('renders copy, decorative svg, and close button', async () => {
    await createBrowseWidgets();

    const heading =
        browseWidgets.shadowRoot.querySelector<HTMLElement>('#heading');
    assertTrue(!!heading);
    assertEquals(
        loadTimeData.getString('browseWidgetsTitle'),
        heading.textContent.trim());
    assertEquals(
        loadTimeData.getString('browseWidgetsDescription'),
        browseWidgets.$.description.textContent.trim());
    assertEquals(
        loadTimeData.getString('browseWidgetsButtonLabel'),
        browseWidgets.$.browseButton.textContent.trim());
    assertEquals(
        loadTimeData.getString('browseWidgetsButtonLabel'),
        browseWidgets.$.container.getAttribute('aria-label'));
    assertEquals('true', browseWidgets.$.art.getAttribute('aria-hidden'));
    assertEquals(
        'modules/widget_platform/icons/browse_art.svg#EXPORT_art',
        browseWidgets.$.art.querySelector('use')?.getAttribute('href'));
    assertEquals(
        'true', browseWidgets.$.browseIcon.getAttribute('aria-hidden'));
    assertEquals(
        'modules/widget_platform/icons/browse.svg#EXPORT_browse',
        browseWidgets.$.browseIcon.querySelector('use')?.getAttribute('href'));
    assertEquals(
        loadTimeData.getString('browseWidgetsDismissAriaLabel'),
        browseWidgets.$.closeButton.getAttribute('aria-label'));
    assertEquals(
        loadTimeData.getString('browseWidgetsDismissAriaLabel'),
        browseWidgets.$.closeButton.title);
  });

  test('hides heading when showHeading is false', async () => {
    await createBrowseWidgets();
    assertTrue(!!browseWidgets.shadowRoot.querySelector('#heading'));

    browseWidgets.showHeading = false;
    await microtasksFinished();

    assertFalse(!!browseWidgets.shadowRoot.querySelector('#heading'));
  });

  test(
      'clicking container or inner content fires browse-widgets-click',
      async () => {
        await createBrowseWidgets();

        browseWidgets.$.container.click();
        browseWidgets.$.copy.click();
        browseWidgets.$.browseButton.click();
        browseWidgets.$.art.dispatchEvent(
            new MouseEvent('click', {bubbles: true, composed: true}));

        assertDeepEquals(
            [
              'browse-widgets-click',
              'browse-widgets-click',
              'browse-widgets-click',
              'browse-widgets-click',
            ],
            events);
      });

  test('Enter and Space on container fire browse-widgets-click', async () => {
    await createBrowseWidgets();

    const enterEvent = new KeyboardEvent(
        'keydown', {key: 'Enter', cancelable: true, bubbles: true});
    browseWidgets.$.container.dispatchEvent(enterEvent);
    assertTrue(enterEvent.defaultPrevented);

    const spaceEvent = new KeyboardEvent(
        'keydown', {key: ' ', cancelable: true, bubbles: true});
    browseWidgets.$.container.dispatchEvent(spaceEvent);
    assertTrue(spaceEvent.defaultPrevented);

    const escapeEvent = new KeyboardEvent(
        'keydown', {key: 'Escape', cancelable: true, bubbles: true});
    browseWidgets.$.container.dispatchEvent(escapeEvent);
    assertFalse(escapeEvent.defaultPrevented);

    const letterEvent = new KeyboardEvent(
        'keydown', {key: 'a', cancelable: true, bubbles: true});
    browseWidgets.$.container.dispatchEvent(letterEvent);
    assertFalse(letterEvent.defaultPrevented);

    assertDeepEquals(['browse-widgets-click', 'browse-widgets-click'], events);
  });

  test('clicking close button fires dismiss-click only', async () => {
    await createBrowseWidgets();

    browseWidgets.$.closeButton.click();

    assertDeepEquals(['dismiss-click'], events);
  });

  test('reflects showBackgroundImage attribute', async () => {
    await createBrowseWidgets();
    assertFalse(browseWidgets.hasAttribute('show-background-image'));

    browseWidgets.showBackgroundImage = true;
    await microtasksFinished();
    assertTrue(browseWidgets.hasAttribute('show-background-image'));

    browseWidgets.showBackgroundImage = false;
    await microtasksFinished();
    assertFalse(browseWidgets.hasAttribute('show-background-image'));
  });
});
