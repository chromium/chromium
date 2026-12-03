// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {RelatedSettingsSectionElement} from 'chrome://settings/settings.js';
import {getSearchManager, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('RelatedSettings', function() {
  let section: RelatedSettingsSectionElement;

  setup(async function() {
    resetRouterForTesting();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    section = document.createElement('related-settings-section');
    section.style.width = '680px';
    document.body.appendChild(section);
    await microtasksFinished();
  });

  test('SectionTitleAndExcludedFromSearch', async function() {
    const title = section.shadowRoot.querySelector('#title');
    assertTrue(!!title);
    assertEquals('Related settings', title.textContent.trim());

    const buttonElement = document.createElement('related-settings-button');
    buttonElement.label = 'Appearance';
    section.appendChild(buttonElement);
    await microtasksFinished();

    const excludedSearch =
        await getSearchManager().search('Appearance', document.body);
    assertEquals(0, excludedSearch.getSearchResult().matchCount);

    const includedSearch =
        await getSearchManager().search('Appearance', buttonElement);
    assertEquals(1, includedSearch.getSearchResult().matchCount);
  });

  test('ButtonRendersPropertiesAndNavigates', async function() {
    const buttonElement = document.createElement('related-settings-button');
    buttonElement.icon = 'settings:palette';
    buttonElement.label = 'Appearance';
    buttonElement.route = routes.APPEARANCE;
    section.appendChild(buttonElement);
    await microtasksFinished();

    const button = buttonElement.$.button;
    button.dispatchEvent(new MouseEvent('mouseenter'));
    assertEquals('', button.title);

    const icon = button.querySelector('cr-icon');
    assertTrue(!!icon);
    assertEquals('settings:palette', icon.icon);
    assertEquals('true', icon.getAttribute('aria-hidden'));

    assertEquals('Appearance', buttonElement.$.label.textContent);

    Router.getInstance().navigateTo(
        routes.PRIVACY, new URLSearchParams('search=captions'));
    assertEquals(
        'captions', Router.getInstance().getQueryParameters().get('search'));

    button.click();
    assertEquals(routes.APPEARANCE, Router.getInstance().getCurrentRoute());
    assertFalse(Router.getInstance().getQueryParameters().has('search'));
  });

  test('TooltipShownOnlyWhenTruncated', async function() {
    section.style.width = '300px';
    const buttonElement = document.createElement('related-settings-button');
    buttonElement.icon = 'settings:palette';
    buttonElement.label =
        'Long label text that exceeds three lines and must be truncated ' +
        'with an ellipsis inside a narrow related settings button';
    buttonElement.route = routes.APPEARANCE;
    section.appendChild(buttonElement);
    await microtasksFinished();

    const button = buttonElement.$.button;
    button.dispatchEvent(new MouseEvent('mouseenter'));
    assertEquals(buttonElement.label, button.title);

    buttonElement.label = 'Appearance';
    await microtasksFinished();
    button.dispatchEvent(new MouseEvent('mouseenter'));
    assertEquals('', button.title);
  });
});
