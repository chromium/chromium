// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PrintPreviewLinkContainerElement} from 'chrome/browser/resources/print_preview/print_preview.js';
import {Destination, DestinationOrigin} from 'chrome/browser/resources/print_preview/print_preview.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {getCddTemplate} from 'chrome/test/data/webui/print_preview/print_preview_test_utils.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
// <if expr="is_macosx">
import {assert} from 'ui/webui/resources/js/assert.js';
// </if>
import {isWindows} from 'ui/webui/resources/js/platform.js';

function assertLinkState(link: HTMLElement, disabled: boolean) {
  assertFalse(link.hidden);
  assertEquals(!disabled, link.hasAttribute('actionable'));
  assertEquals(disabled, link.querySelector('cr-icon-button')!.disabled);
}

suite('LinkContainerTest', function() {
  let linkContainer: PrintPreviewLinkContainerElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    linkContainer = document.createElement('print-preview-link-container');
    document.body.appendChild(linkContainer);

    /** Set inputs to some defaults. */
    const fooDestination =
        new Destination('FooPrinter', DestinationOrigin.LOCAL, 'Foo Printer');
    fooDestination.capabilities =
        getCddTemplate(fooDestination.id).capabilities;
    linkContainer.destination = fooDestination;
    linkContainer.appKioskMode = false;
    linkContainer.disabled = false;
    return microtasksFinished();
  });

  /** Tests that the system dialog link is hidden in App Kiosk mode. */
  test('HideInAppKioskMode', async function() {
    const systemDialogLink = linkContainer.$.systemDialogLink;
    assertFalse(systemDialogLink.hidden);
    linkContainer.appKioskMode = true;
    await microtasksFinished();
    assertTrue(systemDialogLink.hidden);
  });

  /**
   * Test that clicking the system dialog link click results in an event
   * firing, and the throbber appears on non-Windows.
   */
  test('SystemDialogLinkClick', async function() {
    const promise = eventToPromise('print-with-system-dialog', linkContainer);
    const throbber = linkContainer.$.systemDialogThrobber;
    assertTrue(throbber.hidden);

    const link = linkContainer.$.systemDialogLink;
    link.click();
    await promise;
    assertEquals(isWindows, throbber.hidden);
  });

  /**
   * Test that the system dialog link properties are as expected.
   */
  test('SystemDialogLinkProperties', function() {
    const link = linkContainer.$.systemDialogLink;
    assertLinkState(link, false);

    // <if expr="is_macosx">
    assertEquals('Print using system dialog… (⌥⌘P)', link.textContent.trim());
    // </if>
    // <if expr="not is_macosx">
    assertEquals(
        'Print using system dialog… (Ctrl+Shift+P)', link.textContent.trim());
    // </if>
  });

  /**
   * Test that if settings are invalid, the open in preview link is disabled
   * (if it exists), and that the system dialog link is disabled on Windows
   * and enabled on other platforms.
   */
  test('InvalidState', async function() {
    const systemDialogLink = linkContainer.$.systemDialogLink;

    assertLinkState(systemDialogLink, false);
    // <if expr="is_macosx">
    const openInPreviewLink = linkContainer.$.openPdfInPreviewLink;
    assertLinkState(openInPreviewLink, false);
    // </if>

    // Set disabled to true, indicating that there is a validation error or
    // printer error.
    linkContainer.disabled = true;
    await microtasksFinished();
    assertLinkState(systemDialogLink, isWindows);
    // <if expr="is_macosx">
    assert(openInPreviewLink);
    assertLinkState(openInPreviewLink, true);
    // </if>
  });

  // <if expr="is_macosx">
  /**
   * Test that clicking the open in preview link correctly results in a
   * property change and that the throbber appears. Mac only.
   */
  test('OpenInPreviewLinkClick', async function() {
    const throbber = linkContainer.$.openPdfInPreviewThrobber;
    assertTrue(throbber.hidden);
    const promise = eventToPromise('open-pdf-in-preview', linkContainer);

    linkContainer.$.openPdfInPreviewLink.click();
    await promise;
    assertFalse(throbber.hidden);
  });
  // </if>
});
