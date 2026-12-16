// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AiPageActions} from 'chrome://settings/lazy_load.js';
import type {CrLinkRowElement, SettingsGlicPageElement} from 'chrome://settings/settings.js';
import {AiPageInteractions, AiSettingsSection, loadTimeData, MetricsBrowserProxyImpl, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible} from 'chrome://webui-test/test_util.js';

import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';

suite('GlicPage', function() {
  let page: SettingsGlicPageElement;
  let metricsBrowserProxy: TestMetricsBrowserProxy;

  function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metricsBrowserProxy.reset();
    Router.getInstance().navigateTo(routes.AI);
    page = document.createElement('settings-glic-page');
    document.body.appendChild(page);
  }

  setup(function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
      glicDisallowedByAdmin: false,
      settingsRefresh2026: '',
      showInlineCueMenuControl: false,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);

    createPage();
  });

  teardown(function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showInlineCueMenuControl: false,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
    metricsBrowserProxy.reset();
  });

  suite('Default', () => {
    test('ClickGlicRowInGlicSection', () => {
      assertTrue(isVisible(page.$.glicLinkRow));

      page.$.glicLinkRow.click();
      assertEquals(
          routes.GEMINI.path, Router.getInstance().getCurrentRoute().path);
    });

    test('GlicRowIcon', () => {
      const row = page.$.glicLinkRow;
      // <if expr="_google_chrome">
      assertEquals(
          loadTimeData.getBoolean('glicAssetsV2Enabled') ?
              'settings-internal:sparkv2' :
              'settings-internal:spark',
          row.startIcon);
      // </if>
      // <if expr="not _google_chrome">
      assertEquals('settings20:lightbulb-2', row.startIcon);
      // </if>
    });

    test('InlineCueMenuRowHiddenWhenRefreshDisabled', () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: '',
        showInlineCueMenuControl: true,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', false);
      resetRouterForTesting();
      createPage();

      assertFalse(!!page.shadowRoot.querySelector('#inlineCueMenuRow'));
      assertFalse(page.getFocusConfig().has(routes.INLINE_CUE_MENU.path));
    });

    test('InlineCueMenuRowRefresh2026', async () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: 'settings-refresh-2026',
        showInlineCueMenuControl: true,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', true);
      resetRouterForTesting();
      createPage();

      const row =
          page.shadowRoot.querySelector<CrLinkRowElement>('#inlineCueMenuRow');
      assertTrue(!!row);
      assertTrue(isVisible(row));
      assertEquals('settings20:text-analysis', row.startIcon);

      const startIcon = row.shadowRoot.querySelector('cr-icon');
      assertTrue(!!startIcon);
      assertTrue(!!startIcon.shadowRoot.querySelector('svg'));

      assertEquals(row, page.getAssociatedControlFor('inlineCueMenu'));
      assertEquals(
          '#inlineCueMenuRow',
          page.getFocusConfig().get(routes.INLINE_CUE_MENU.path));

      row.click();
      assertEquals(
          AiPageInteractions.INLINE_CUE_MENU_CLICK,
          await metricsBrowserProxy.whenCalled('recordAiPageInteractions'));
      assertEquals(
          1, metricsBrowserProxy.getCallCount('recordAiPageInteractions'));
      assertEquals(
          AiPageActions.INLINE_CUE_MENU_CLICK,
          await metricsBrowserProxy.whenCalled('recordAction'));
      assertEquals(1, metricsBrowserProxy.getCallCount('recordAction'));
      assertEquals(
          routes.INLINE_CUE_MENU.path,
          Router.getInstance().getCurrentRoute().path);
    });

    test('InlineCueMenuRowHiddenWhenControlDisabledRefresh2026', () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: 'settings-refresh-2026',
        showInlineCueMenuControl: false,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', true);
      resetRouterForTesting();
      createPage();

      assertFalse(!!routes.INLINE_CUE_MENU);
      assertFalse(!!page.shadowRoot.querySelector('#inlineCueMenuRow'));
      assertEquals(1, page.getFocusConfig().size);
      assertEquals(
          '#glicLinkRow', page.getFocusConfig().get(routes.GEMINI.path));
    });
  });

  suite('HeaderLearnMoreEnabled', () => {
    test('settingsPageLearnMoreShown', async () => {
      assertEquals('https://google.com/?hl=en-US', page.$.learnMoreLabel.href);

      page.$.learnMoreLabel.click();
      assertEquals(
          AiPageActions.GLIC_COLLAPSED_LEARN_MORE_CLICKED,
          await metricsBrowserProxy.whenCalled('recordAction'));
    });
  });
});
