// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement, html} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {loadTimeData, Router, routes, SettingId, showDeepLinkedSetting} from 'chrome://settings/settings.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {getTrustedHtml} from 'chrome://webui-test/trusted_html.js';

suite('DeepLink', function() {
  interface TestViewElement {
    $: {
      themes: HTMLElement,
    };
  }

  class TestViewElement extends CrLitElement {
    static get is() {
      return 'test-view';
    }

    override render() {
      return html`
        <button id="themes" data-setting-id="${SettingId.kThemes}">
          Themes
        </button>
        <button id="fontSize" data-setting-id="${SettingId.kFontSize}" hidden>
          Font size
        </button>
      `;
    }
  }
  customElements.define(TestViewElement.is, TestViewElement);

  setup(function() {
    loadTimeData.overrideValues({enableSettingsSearch2026: true});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    Router.getInstance().navigateTo(routes.BASIC);
  });

  async function createView(): Promise<TestViewElement> {
    const view = document.createElement('test-view') as TestViewElement;
    document.body.appendChild(view);
    await microtasksFinished();
    return view;
  }

  function navigateWithSettingId(settingId: string) {
    Router.getInstance().navigateTo(
        routes.APPEARANCE, new URLSearchParams({settingId}));
  }

  test('FocusesSetting', async function() {
    const view = await createView();
    assertEquals(null, view.shadowRoot.activeElement);

    navigateWithSettingId(`${SettingId.kThemes}`);
    await showDeepLinkedSetting(view);
    assertEquals(view.$.themes, view.shadowRoot.activeElement);
  });

  test('ScrollsSettingToCenter', async function() {
    // Start with the setting in view but below the center of a scrollable
    // container. Focusing an element that is already in view doesn't scroll,
    // so only scrollIntoView() can center it.
    document.body.innerHTML = getTrustedHtml(`
      <div id="container" style="height: 200px; overflow: auto;">
        <div style="height: 150px;"></div>
        <test-view></test-view>
        <div style="height: 1000px;"></div>
      </div>`);
    const container = document.body.querySelector<HTMLElement>('#container');
    assertTrue(!!container);
    const view = container.querySelector<TestViewElement>('test-view');
    assertTrue(!!view);
    await microtasksFinished();
    assertEquals(200, container.clientHeight);
    assertEquals(0, container.scrollTop);

    navigateWithSettingId(`${SettingId.kThemes}`);
    await showDeepLinkedSetting(view);

    const containerRect = container.getBoundingClientRect();
    const targetRect = view.$.themes.getBoundingClientRect();
    const offsetFromCenter = (targetRect.top + targetRect.height / 2) -
        (containerRect.top + containerRect.height / 2);
    assertTrue(Math.abs(offsetFromCenter) <= 1);
  });

  test('IgnoresHiddenSetting', async function() {
    const view = await createView();
    navigateWithSettingId(`${SettingId.kFontSize}`);
    await showDeepLinkedSetting(view);
    assertEquals(null, view.shadowRoot.activeElement);
  });

  test('IgnoresNonNumericSettingId', async function() {
    const view = await createView();
    // Without validation, this would form a selector matching #themes.
    navigateWithSettingId(
        `${SettingId.kThemes}"],[data-setting-id="${SettingId.kThemes}`);
    await showDeepLinkedSetting(view);
    assertEquals(null, view.shadowRoot.activeElement);
  });

  test('IgnoresNavigatingBack', async function() {
    const view = await createView();
    Router.getInstance().setCurrentRoute(
        routes.APPEARANCE,
        new URLSearchParams({settingId: `${SettingId.kThemes}`}),
        /*isPopstate=*/ true);
    await showDeepLinkedSetting(view);
    assertEquals(null, view.shadowRoot.activeElement);
  });

  test('IgnoresSupersededNavigation', async function() {
    const view = await createView();
    navigateWithSettingId(`${SettingId.kThemes}`);
    const whenDone = showDeepLinkedSetting(view);
    Router.getInstance().navigateTo(routes.FONTS);
    await whenDone;
    assertEquals(null, view.shadowRoot.activeElement);
  });

  test('IgnoresRemovedSettingId', async function() {
    const view = await createView();
    navigateWithSettingId(`${SettingId.kThemes}`);
    const whenDone = showDeepLinkedSetting(view);
    Router.getInstance().navigateTo(routes.APPEARANCE);
    await whenDone;
    assertEquals(null, view.shadowRoot.activeElement);
  });

  test('IgnoredWhenFeatureDisabled', async function() {
    loadTimeData.overrideValues({enableSettingsSearch2026: false});
    const view = await createView();
    navigateWithSettingId(`${SettingId.kThemes}`);
    await showDeepLinkedSetting(view);
    assertEquals(null, view.shadowRoot.activeElement);
  });
});
