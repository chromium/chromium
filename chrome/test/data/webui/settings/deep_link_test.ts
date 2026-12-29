// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {CrLitElement, html} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {FocusOutlineManager, getDeepLinkSettingId, loadTimeData, Router, routes, SettingId, showDeepLinkedSetting} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {getTrustedHtml} from 'chrome://webui-test/trusted_html.js';

suite('DeepLink', function() {
  interface TestNestedElement {
    $: {
      pageZoom: HTMLElement,
    };
  }

  class TestNestedElement extends CrLitElement {
    static get is() {
      return 'test-nested';
    }

    override render() {
      return html`
        <button id="pageZoom" data-setting-id="${SettingId.kPageZoom}">
          Page zoom
        </button>
      `;
    }
  }
  customElements.define(TestNestedElement.is, TestNestedElement);

  interface TestFocusTargetElement {
    $: {
      button: HTMLButtonElement,
    };
  }

  class TestFocusTargetElement extends CrLitElement {
    static get is() {
      return 'test-focus-target';
    }

    lastFocusOptions: FocusOptions|undefined;

    override render() {
      return html`<button id="button">Target</button>`;
    }

    override focus(options?: FocusOptions) {
      this.lastFocusOptions = options;
      this.$.button.focus(options);
    }
  }
  customElements.define(TestFocusTargetElement.is, TestFocusTargetElement);

  interface TestViewElement {
    $: {
      customizeToolbar: TestFocusTargetElement,
      nested: TestNestedElement,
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
        <test-focus-target id="customizeToolbar"
            data-setting-id="${SettingId.kCustomizeToolbar}">
        </test-focus-target>
        <button id="fontSize" data-setting-id="${SettingId.kFontSize}" hidden>
          Font size
        </button>
        <h2 data-setting-id="${SettingId.kSidePanelPosition}">
          Side panel
        </h2>
        <select disabled data-setting-id="${SettingId.kShowHomeButton}">
          <option>Option</option>
        </select>
        <test-nested id="hiddenNested" hidden></test-nested>
        <test-nested id="nested"></test-nested>
      `;
    }
  }
  customElements.define(TestViewElement.is, TestViewElement);

  setup(function() {
    loadTimeData.overrideValues({enableSettingsSearch2026: true});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    Router.getInstance().navigateTo(routes.BASIC);
    FocusOutlineManager.forDocument(document).visible = true;
  });

  async function createView(): Promise<TestViewElement> {
    const view = document.createElement('test-view') as TestViewElement;
    document.body.appendChild(view);
    await microtasksFinished();
    return view;
  }

  function navigateWithSettingId(settingId: SettingId) {
    Router.getInstance().navigateTo(
        routes.APPEARANCE, new URLSearchParams({settingId: `${settingId}`}));
  }

  test('FocusesSetting', async function() {
    const view = await createView();
    assertEquals(document.body, getDeepActiveElement());

    const focusOutlineManager = FocusOutlineManager.forDocument(document);
    document.dispatchEvent(new MouseEvent('mousedown'));
    assertFalse(focusOutlineManager.visible);

    navigateWithSettingId(SettingId.kThemes);
    assertTrue(await showDeepLinkedSetting(view));
    assertEquals(view.$.themes, getDeepActiveElement());
    assertTrue(view.$.themes.matches(':focus-visible'));
    assertTrue(focusOutlineManager.visible);
  });

  test('PassesFocusVisibleOption', async function() {
    const view = await createView();
    assertEquals(document.body, getDeepActiveElement());
    assertEquals(undefined, view.$.customizeToolbar.lastFocusOptions);

    navigateWithSettingId(SettingId.kCustomizeToolbar);
    assertTrue(await showDeepLinkedSetting(view));
    assertEquals(view.$.customizeToolbar.$.button, getDeepActiveElement());
    assertDeepEquals(
        {focusVisible: true}, view.$.customizeToolbar.lastFocusOptions);
    assertTrue(view.$.customizeToolbar.$.button.matches(':focus-visible'));
  });

  test('ReturnsFalseForUnfocusableSetting', async function() {
    const view = await createView();
    assertEquals(document.body, getDeepActiveElement());

    const focusOutlineManager = FocusOutlineManager.forDocument(document);
    document.dispatchEvent(new MouseEvent('mousedown'));
    assertFalse(focusOutlineManager.visible);

    navigateWithSettingId(SettingId.kSidePanelPosition);
    assertFalse(await showDeepLinkedSetting(view));
    assertEquals(document.body, getDeepActiveElement());
    assertFalse(focusOutlineManager.visible);

    navigateWithSettingId(SettingId.kShowHomeButton);
    assertFalse(await showDeepLinkedSetting(view));
    assertEquals(document.body, getDeepActiveElement());
    assertFalse(focusOutlineManager.visible);
  });

  test('FocusesSettingInNestedComponent', async function() {
    const view = await createView();
    assertEquals(document.body, getDeepActiveElement());
    // #hiddenNested appears earlier in DOM order with the same setting ID, so
    // this also verifies that hidden nested components are skipped.
    navigateWithSettingId(SettingId.kPageZoom);
    assertTrue(await showDeepLinkedSetting(view));
    assertEquals(view.$.nested.$.pageZoom, getDeepActiveElement());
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

    navigateWithSettingId(SettingId.kThemes);
    assertTrue(await showDeepLinkedSetting(view));

    const containerRect = container.getBoundingClientRect();
    const targetRect = view.$.themes.getBoundingClientRect();
    const offsetFromCenter = (targetRect.top + targetRect.height / 2) -
        (containerRect.top + containerRect.height / 2);
    assertTrue(Math.abs(offsetFromCenter) <= 1);
  });

  test('IgnoresHiddenSetting', async function() {
    const view = await createView();
    navigateWithSettingId(SettingId.kFontSize);
    assertFalse(await showDeepLinkedSetting(view));
    assertEquals(document.body, getDeepActiveElement());
  });

  test('IgnoresNonNumericSettingId', function() {
    // Without validation, this would form a selector matching #themes.
    Router.getInstance().navigateTo(
        routes.APPEARANCE, new URLSearchParams({
          settingId:
              `${SettingId.kThemes}"],[data-setting-id="${SettingId.kThemes}`,
        }));
    assertEquals(null, getDeepLinkSettingId());
  });

  test('IgnoresNavigatingBack', function() {
    Router.getInstance().setCurrentRoute(
        routes.APPEARANCE,
        new URLSearchParams({settingId: `${SettingId.kThemes}`}),
        /*isPopstate=*/ true);
    assertEquals(null, getDeepLinkSettingId());
  });

  test('IgnoresSupersededNavigation', async function() {
    const view = await createView();
    navigateWithSettingId(SettingId.kThemes);
    const whenDone = showDeepLinkedSetting(view);
    Router.getInstance().navigateTo(routes.FONTS);
    assertFalse(await whenDone);
    assertEquals(document.body, getDeepActiveElement());
  });

  test('IgnoresRemovedSettingId', async function() {
    const view = await createView();
    navigateWithSettingId(SettingId.kThemes);
    const whenDone = showDeepLinkedSetting(view);
    Router.getInstance().navigateTo(routes.APPEARANCE);
    assertFalse(await whenDone);
    assertEquals(document.body, getDeepActiveElement());
  });

  test('IgnoredWhenFeatureDisabled', function() {
    loadTimeData.overrideValues({enableSettingsSearch2026: false});
    navigateWithSettingId(SettingId.kThemes);
    assertEquals(null, getDeepLinkSettingId());
  });
});
