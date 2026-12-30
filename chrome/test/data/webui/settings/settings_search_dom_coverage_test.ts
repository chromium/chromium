// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {Route, SettingsUiElement} from 'chrome://settings/settings.js';
import {PerformanceBrowserProxyImpl, PrefService, resetRouterForTesting, Router, routes, SettingId} from 'chrome://settings/settings.js';
// clang-format off
// <if expr="not is_chromeos">
import {SecurityPageBrowserProxyImpl} from 'chrome://settings/settings.js';
// </if>
// clang-format on
import {assertDeepEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

type RegisteredByRoute = Record<string, number[]>;

declare global {
  interface Window {
    setRegisteredSettingIds: (byRoute: RegisteredByRoute) => void;
  }
}

let registeredByRoute: RegisteredByRoute|null = null;

function formatSettingIds(ids: number[]): string {
  return ids.map(id => `${SettingId[id] ?? 'unknown'} (${id})`).join(', ');
}

function getRegisteredSettingIds(routePath: string): number[] {
  assertTrue(!!registeredByRoute);
  return registeredByRoute[routePath] ?? [];
}

/**
 * Collects all visible `[data-setting-id]` values in `root`, recursing into
 * visible nested shadow roots (matching `findSetting()` in `deep_link.ts`).
 */
function collectVisibleSettingIds(root: ShadowRoot, ids: Set<number>) {
  for (const target of root.querySelectorAll<HTMLElement>(
           '[data-setting-id]')) {
    if (target.checkVisibility()) {
      const raw = target.dataset['settingId'];
      assertTrue(
          raw !== undefined && /^\d+$/.test(raw),
          `Invalid data-setting-id: "${raw}"`);
      const id = Number(raw);
      assertFalse(
          ids.has(id),
          `Duplicate visible data-setting-id: ${formatSettingIds([id])}`);
      ids.add(id);
    }
  }

  for (const element of root.querySelectorAll('*')) {
    if (element.shadowRoot && element.checkVisibility()) {
      collectVisibleSettingIds(element.shadowRoot, ids);
    }
  }
}

/**
 * Integration test verifying bidirectional alignment between the real C++
 * SettingsSearchRegistry and visible `[data-setting-id]` elements rendered by
 * `<settings-ui>` (using real browser handlers, not fakes).
 */
suite('SettingsSearchDomCoverage', function() {
  let ui: SettingsUiElement;

  setup(async function() {
    assertTrue(!!registeredByRoute);
    assertTrue(Object.keys(registeredByRoute).length > 0);
    document.body.replaceChildren();
    resetRouterForTesting();
    window.history.replaceState(undefined, '', routes.BASIC.path);
    await PrefService.getInstance().whenInitialized();

    ui = document.createElement('settings-ui');
    document.body.appendChild(ui);
    await ui.$.main.whenViewSwitchingDone();
  });

  async function assertRouteDomCoverage(
      route: Route,
      options?: {skipIds?: SettingId[], waitForReady?: () => Promise<void>}) {
    Router.getInstance().navigateTo(route);
    await ui.$.main.whenViewSwitchingDone();
    const privacyIndex =
        ui.$.main.shadowRoot.querySelector('settings-privacy-page-index');
    if (privacyIndex) {
      await privacyIndex.whenViewSwitchingDone();
    }
    // Flush nested page-index queueMicrotask() view switches and newly stamped
    // subpages' initial Lit renders so their initialization IPCs have started.
    await microtasksFinished();

    if (options?.waitForReady) {
      await options.waitForReady();
      await microtasksFinished();
    }

    const registered = getRegisteredSettingIds(route.path);
    assertTrue(
        registered.length > 0,
        `Expected C++ search items registered on ${route.path}`);

    const domIds = new Set<number>();
    collectVisibleSettingIds(ui.$.main.shadowRoot, domIds);

    const skipSet = new Set<number>(options?.skipIds ?? []);
    const expectedIds = registered.filter(id => !skipSet.has(id));
    const missingInDom = expectedIds.filter(id => !domIds.has(id));
    assertDeepEquals(
        [], missingInDom,
        `Registered on ${route.path} but missing/hidden in DOM: ${
            formatSettingIds(missingInDom)}`);

    const registeredSet = new Set(registered);
    const unexpectedInDom = [...domIds].filter(id => !registeredSet.has(id));
    assertDeepEquals(
        [], unexpectedInDom,
        `Tagged in DOM on ${route.path} but not registered in C++: ${
            formatSettingIds(unexpectedInDom)}`);

    const staleSkips =
        [...skipSet].filter(id => !registeredSet.has(id) || domIds.has(id));
    assertDeepEquals(
        [], staleSkips,
        `Stale skip list entries on ${route.path}: ${
            formatSettingIds(staleSkips)}`);
  }

  test('Cookies', async function() {
    await assertRouteDomCoverage(routes.COOKIES, {
      // Data list rendered by shared <site-list> without a single control.
      skipIds: [SettingId.kThirdPartyCookiesAllowedSites],
    });
  });

  test('Security', async function() {
    await assertRouteDomCoverage(routes.SECURITY, {
      // Subpage-level entry.
      skipIds: [SettingId.kSecurity],
      // <if expr="not is_chromeos">
      // <settings-secure-dns> reveals #resolverSelect after both calls resolve.
      // Issuing them on the same FIFO WebUI IPC channel ensures the component's
      // earlier calls have completed before scanning the DOM.
      waitForReady: async () => {
        const proxy = SecurityPageBrowserProxyImpl.getInstance();
        await proxy.getSecureDnsResolverList();
        await proxy.getSecureDnsSetting();
      },
      // </if>
    });
  });

  test('SecurityKeys', async function() {
    // <if expr="is_win">
    if (!routes.SECURITY_KEYS) {
      assertDeepEquals([], getRegisteredSettingIds('/securityKeys'));
      return;
    }
    // </if>
    await assertRouteDomCoverage(routes.SECURITY_KEYS, {
      // Subpage-level entry.
      skipIds: [SettingId.kSecurityKeys],
    });
  });

  test('Performance', async function() {
    await assertRouteDomCoverage(routes.PERFORMANCE, {
      // Page-level entry.
      skipIds: [SettingId.kPerformance],
      // <settings-performance-page-index> reveals <settings-battery-page> once
      // getDeviceHasBattery() resolves.
      waitForReady: async () => {
        await PerformanceBrowserProxyImpl.getInstance().getDeviceHasBattery();
      },
    });
  });

  test('General', async function() {
    await assertRouteDomCoverage(routes.GENERAL, {
      // Page-level entry.
      skipIds: [SettingId.kGeneral],
    });
  });
});

window.setRegisteredSettingIds = (byRoute: RegisteredByRoute) => {
  registeredByRoute = byRoute;
};
