// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/internals/app.js';

import {browserProxyFactory} from 'chrome://contextual-tasks/contextual_tasks_internals.mojom-webui.js';
import type {ContextualTasksInternalsPageHandlerInterface, EligibilityState, GetRelevantContextRequest, QueryParam} from 'chrome://contextual-tasks/contextual_tasks_internals.mojom-webui.js';
import type {ContextualTasksInternalsAppElement} from 'chrome://contextual-tasks/internals/app.js';
import {parseQueryParams} from 'chrome://contextual-tasks/internals/app.js';
import type {CrChipElement} from 'chrome://resources/cr_elements/cr_chip/cr_chip.js';
import type {CrInputElement} from 'chrome://resources/cr_elements/cr_input/cr_input.js';
// clang-format off
// <if expr="not is_android">
import type {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
// </if>
// clang-format on
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

class TestContextualTasksInternalsPageHandler extends TestBrowserProxy
    implements ContextualTasksInternalsPageHandlerInterface {
  private host_: string = '';
  private ignoreHostWrites_: boolean = false;
  private params_: QueryParam[] = [];
  // <if expr="not is_android">
  private isRearchitectureEnabled_: boolean = true;
  // </if>
  private debugUiBordersEnabled_: boolean = false;
  private ignoreDebugUiBordersWrites_: boolean = false;

  constructor() {
    super([
      'getRelevantContext',
      'setForcedEmbeddedPageHost',
      'getForcedEmbeddedPageHost',
      'setForcedEmbeddedPageParams',
      'resetForcedEmbeddedPageParams',
      'getForcedEmbeddedPageParams',
      'setDebugUiBordersEnabled',
      'getDebugUiBordersEnabled',
      'getEligibilityState',
      'getSessionAndUserDataState',
    ]);
  }

  getRelevantContext(request: GetRelevantContextRequest) {
    this.methodCalled('getRelevantContext', request);
    return Promise.resolve({response: {relevantTabs: []}});
  }

  setInitialHost(host: string) {
    this.host_ = host;
  }

  setIgnoreHostWrites(ignore: boolean) {
    this.ignoreHostWrites_ = ignore;
  }

  setForcedEmbeddedPageHost(host: string) {
    this.methodCalled('setForcedEmbeddedPageHost', host);
    if (!this.ignoreHostWrites_) {
      this.host_ = host;
    }
  }

  getForcedEmbeddedPageHost() {
    this.methodCalled('getForcedEmbeddedPageHost');
    return Promise.resolve({host: this.host_});
  }

  setForcedEmbeddedPageParams(params: QueryParam[]) {
    this.methodCalled('setForcedEmbeddedPageParams', params);
    this.params_ = params.map(p => ({key: p.key, value: p.value}));
  }

  resetForcedEmbeddedPageParams() {
    this.methodCalled('resetForcedEmbeddedPageParams');
    this.params_ = [];
  }

  getForcedEmbeddedPageParams() {
    this.methodCalled('getForcedEmbeddedPageParams');
    return Promise.resolve(
        {params: this.params_.map(p => ({key: p.key, value: p.value}))});
  }

  // <if expr="not is_android">
  setRearchitectureEnabled(enabled: boolean) {
    this.isRearchitectureEnabled_ = enabled;
  }

  setInitialDebugUiBordersEnabled(enabled: boolean) {
    this.debugUiBordersEnabled_ = enabled;
  }

  setIgnoreDebugUiBordersWrites(ignore: boolean) {
    this.ignoreDebugUiBordersWrites_ = ignore;
  }
  // </if>

  setDebugUiBordersEnabled(enabled: boolean) {
    this.methodCalled('setDebugUiBordersEnabled', enabled);
    if (!this.ignoreDebugUiBordersWrites_) {
      this.debugUiBordersEnabled_ = enabled;
    }
  }

  getDebugUiBordersEnabled() {
    this.methodCalled('getDebugUiBordersEnabled');
    return Promise.resolve({enabled: this.debugUiBordersEnabled_});
  }

  getEligibilityState() {
    this.methodCalled('getEligibilityState');
    let isRearchitectureEnabled = true;
    // <if expr="not is_android">
    isRearchitectureEnabled = this.isRearchitectureEnabled_;
    // </if>
    const state: EligibilityState = {
      isEligible: true,
      isContextualTasksEnabled: true,
      isSignedIn: true,
      primaryAccountInCookieJar: true,
      isDefaultSearchEngineGoogle: true,
      isAimEligible: true,
      isCobrowseEligible: true,
      isContextSharingEnabled: true,
      isAimAllowedByPolicy: true,
      isRearchitectureEnabled,
      isContextualTasksRearchitectureEnabled: isRearchitectureEnabled,
      isSidePanelRearchitectureEnabled: isRearchitectureEnabled,
      isApiContextualTasksPrivateEnabled: true,
      isFuseboxEligible: true,
      isAimTabsPickerEligible: true,
      isRearchitectedSidePanelEligible: true,
    };
    return Promise.resolve({state});
  }

  getSessionAndUserDataState() {
    this.methodCalled('getSessionAndUserDataState');
    return Promise.resolve({webContentsStates: []});
  }
}

function dispatchPaste(target: HTMLElement, text: string): ClipboardEvent {
  const data = new DataTransfer();
  data.setData('text/plain', text);
  const event = new ClipboardEvent('paste', {
    clipboardData: data,
    bubbles: true,
    cancelable: true,
    composed: true,
  });
  target.dispatchEvent(event);
  return event;
}

async function setInputValue(input: CrInputElement, value: string) {
  input.value = value;
  await microtasksFinished();
}

suite('ContextualTasksInternalsAppTest', () => {
  let app: ContextualTasksInternalsAppElement;
  let handler: TestContextualTasksInternalsPageHandler;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = new TestContextualTasksInternalsPageHandler();
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);

    app = document.createElement('contextual-tasks-internals-app');
    document.body.appendChild(app);
    await handler.whenCalled('getForcedEmbeddedPageHost');
    await handler.whenCalled('getForcedEmbeddedPageParams');
    await handler.whenCalled('getEligibilityState');
    // <if expr="not is_android">
    await handler.whenCalled('getDebugUiBordersEnabled');
    // </if>
    await microtasksFinished();
  });

  test('parseQueryParams handles single pairs, query strings, and URLs', () => {
    assertDeepEquals([['deb', '0']], parseQueryParams('deb=0'));
    assertDeepEquals([['deb', '0']], parseQueryParams('&deb=0'));
    assertDeepEquals([['ved', 'abc==']], parseQueryParams('ved=abc=='));
    assertDeepEquals([['flag', '']], parseQueryParams('flag='));
    assertDeepEquals(
        [['gl', 'us'], ['deb', '0']], parseQueryParams('?gl=us&deb=0#section'));
    assertDeepEquals(
        [['udm', '50'], ['deb', '0']],
        parseQueryParams('https://www.google.com/search?udm=50&deb=0#top'));
    assertDeepEquals(
        [['udm', '50'], ['deb', '0']],
        parseQueryParams('/search?udm=50&deb=0#top'));
    assertDeepEquals(
        [['continue', 'https://www.google.com/search?q=1']],
        parseQueryParams('continue=https://www.google.com/search?q=1'));
    assertDeepEquals([['color', '#ff0000']], parseQueryParams('color=#ff0000'));
    assertDeepEquals([], parseQueryParams('   '));
  });

  test(
      'adds, edits, removes forced params and updates effective URL',
      async () => {
        assertEquals(
            'https://www.google.com/search?...',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Add a key/value pair via inputs and button click.
        await setInputValue(app.$.paramKeyInput, 'gl');
        await setInputValue(app.$.paramValueInput, 'us');
        app.$.addForcedParamButton.click();
        const saved1 = await handler.whenCalled('setForcedEmbeddedPageParams');
        await microtasksFinished();
        assertDeepEquals([{key: 'gl', value: 'us'}], saved1);
        assertEquals(
            'https://www.google.com/search?...&gl=us',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Type `key=value` directly into the key box and click Add.
        handler.resetResolver('setForcedEmbeddedPageParams');
        await setInputValue(app.$.paramKeyInput, 'deb=0');
        await setInputValue(app.$.paramValueInput, '');
        app.$.addForcedParamButton.click();
        const saved2 = await handler.whenCalled('setForcedEmbeddedPageParams');
        await microtasksFinished();
        assertDeepEquals(
            [{key: 'gl', value: 'us'}, {key: 'deb', value: '0'}], saved2);
        assertEquals(
            'https://www.google.com/search?...&deb=0&gl=us',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Click chip to populate inputs for editing.
        const editButtons = app.shadowRoot.querySelectorAll<HTMLButtonElement>(
            '.param-chip-edit');
        assertEquals(2, editButtons.length);
        editButtons[0]!.click();
        await microtasksFinished();
        assertEquals('deb', app.$.paramKeyInput.value);
        assertEquals('0', app.$.paramValueInput.value);

        // Remove a single chip.
        handler.resetResolver('setForcedEmbeddedPageParams');
        const removeButtons =
            app.shadowRoot.querySelectorAll<HTMLButtonElement>(
                '.param-chip-remove');
        removeButtons[0]!.click();
        const saved3 = await handler.whenCalled('setForcedEmbeddedPageParams');
        await microtasksFinished();
        assertDeepEquals([{key: 'gl', value: 'us'}], saved3);
        assertEquals(
            'https://www.google.com/search?...&gl=us',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Removing the last chip sends an empty array to suppress defaults.
        handler.resetResolver('setForcedEmbeddedPageParams');
        app.shadowRoot.querySelector<HTMLButtonElement>(
                          '.param-chip-remove')!.click();
        const saved4 = await handler.whenCalled('setForcedEmbeddedPageParams');
        await microtasksFinished();
        assertDeepEquals([], saved4);
        assertEquals(0, handler.getCallCount('resetForcedEmbeddedPageParams'));
      });

  test('rejects invalid forced param keys and control characters', async () => {
    await setInputValue(app.$.paramKeyInput, 'a\'b');
    await setInputValue(app.$.paramValueInput, '1');
    app.$.addForcedParamButton.click();
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('setForcedEmbeddedPageParams'));
    assertTrue(
        !!app.shadowRoot.querySelector('.override-error')?.textContent?.trim());

    await setInputValue(app.$.paramKeyInput, 'k');
    await setInputValue(app.$.paramValueInput, 'v\t1');
    app.$.addForcedParamButton.click();
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('setForcedEmbeddedPageParams'));
  });

  test('handles __proto__ parameter key without dropping it', async () => {
    await setInputValue(app.$.paramKeyInput, '__proto__');
    await setInputValue(app.$.paramValueInput, '1');
    app.$.addForcedParamButton.click();
    const saved = await handler.whenCalled('setForcedEmbeddedPageParams');
    await microtasksFinished();
    assertDeepEquals([{key: '__proto__', value: '1'}], saved);
    assertEquals(
        'https://www.google.com/search?...&__proto__=1',
        app.$.effectiveUrlDisplay.textContent?.trim());

    handler.resetResolver('setForcedEmbeddedPageParams');
    app.shadowRoot.querySelector<HTMLButtonElement>(
                      '.param-chip-remove')!.click();
    const afterRemove = await handler.whenCalled('setForcedEmbeddedPageParams');
    await microtasksFinished();
    assertDeepEquals([], afterRemove);
  });

  test('auto-parses pasted single key=value into both inputs', async () => {
    const pasteEvent = dispatchPaste(app.$.paramKeyInput, 'udm=50');
    await microtasksFinished();
    assertTrue(pasteEvent.defaultPrevented);
    assertEquals('udm', app.$.paramKeyInput.value);
    assertEquals('50', app.$.paramValueInput.value);
    assertEquals(0, handler.getCallCount('setForcedEmbeddedPageParams'));
  });

  test(
      'auto-parses pasted multi-param query string and saves immediately',
      async () => {
        const pasteEvent = dispatchPaste(
            app.$.paramKeyInput,
            'https://www.google.com/search?udm=50&deb=0&gl=fr');
        const saved = await handler.whenCalled('setForcedEmbeddedPageParams');
        await microtasksFinished();
        assertTrue(pasteEvent.defaultPrevented);
        assertDeepEquals(
            [
              {key: 'udm', value: '50'},
              {key: 'deb', value: '0'},
              {key: 'gl', value: 'fr'},
            ],
            saved);
        assertEquals('', app.$.paramKeyInput.value);
        assertEquals('', app.$.paramValueInput.value);
      });

  test('does not intercept value paste when key is already set', async () => {
    await setInputValue(app.$.paramKeyInput, 'ved');
    const pasteEvent = dispatchPaste(app.$.paramValueInput, 'abc==');
    await microtasksFinished();
    assertFalse(pasteEvent.defaultPrevented);
    assertEquals('ved', app.$.paramKeyInput.value);
  });

  test(
      'unified card updates host, preview, and resets all overrides',
      async () => {
        await setInputValue(app.$.forcedHostInput, 'gws-prod.corp.google.com');
        app.$.setForcedHostButton.click();
        const hostArg = await handler.whenCalled('setForcedEmbeddedPageHost');
        await microtasksFinished();
        assertEquals('https://gws-prod.corp.google.com/', hostArg);
        assertFalse(app.$.clearForcedHostButton.hidden);

        await setInputValue(app.$.paramKeyInput, 'deb=0');
        app.$.addForcedParamButton.click();
        await handler.whenCalled('setForcedEmbeddedPageParams');
        await microtasksFinished();
        assertEquals(
            'https://gws-prod.corp.google.com/search?...&deb=0',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Reset All resets both host and params back to defaults.
        handler.resetResolver('setForcedEmbeddedPageHost');
        handler.resetResolver('resetForcedEmbeddedPageParams');
        app.$.resetAllOverridesButton.click();
        const resetHost = await handler.whenCalled('setForcedEmbeddedPageHost');
        await handler.whenCalled('resetForcedEmbeddedPageParams');
        await microtasksFinished();
        assertEquals('', resetHost);
        assertTrue(app.$.clearForcedHostButton.hidden);
        assertEquals(
            'https://www.google.com/search?...',
            app.$.effectiveUrlDisplay.textContent?.trim());
      });

  test(
      'quick toggles switch between gws-prod, search-latest, and default',
      async () => {
        const gwsProdChip =
            app.shadowRoot.querySelector<CrChipElement>('#gwsProdToggle');
        const searchLatestChip =
            app.shadowRoot.querySelector<CrChipElement>('#searchLatestToggle');
        assertTrue(!!gwsProdChip);
        assertTrue(!!searchLatestChip);
        assertFalse(gwsProdChip.selected);
        assertFalse(searchLatestChip.selected);
        assertEquals(
            'false', gwsProdChip.$.button.getAttribute('aria-pressed'));
        assertEquals(
            'false', searchLatestChip.$.button.getAttribute('aria-pressed'));
        assertEquals(null, gwsProdChip.querySelector('cr-icon'));
        assertEquals(null, searchLatestChip.querySelector('cr-icon'));

        // Seed an invalid manual host input/error to ensure quick toggles
        // clear stale input state.
        await setInputValue(app.$.forcedHostInput, 'example.com');
        app.$.setForcedHostButton.click();
        await microtasksFinished();
        assertTrue(!!app.shadowRoot.querySelector('.override-error')
                         ?.textContent?.trim());

        // Toggle gws-prod on.
        handler.resetResolver('setForcedEmbeddedPageHost');
        handler.resetResolver('getForcedEmbeddedPageHost');
        gwsProdChip.click();
        assertEquals(
            'https://gws-prod.corp.google.com/',
            await handler.whenCalled('setForcedEmbeddedPageHost'));
        await handler.whenCalled('getForcedEmbeddedPageHost');
        await microtasksFinished();
        assertTrue(gwsProdChip.selected);
        assertFalse(searchLatestChip.selected);
        assertEquals('true', gwsProdChip.$.button.getAttribute('aria-pressed'));
        assertTrue(!!gwsProdChip.querySelector('cr-icon[icon="cr:check"]'));
        assertEquals(null, searchLatestChip.querySelector('cr-icon'));
        assertEquals('', app.$.forcedHostInput.value);
        assertEquals(null, app.shadowRoot.querySelector('.override-error'));
        assertFalse(app.$.clearForcedHostButton.hidden);
        assertEquals(
            'https://gws-prod.corp.google.com/search?...',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Switch directly to search-latest.
        handler.resetResolver('setForcedEmbeddedPageHost');
        handler.resetResolver('getForcedEmbeddedPageHost');
        searchLatestChip.click();
        assertEquals(
            'https://search-latest.corp.google.com/',
            await handler.whenCalled('setForcedEmbeddedPageHost'));
        await handler.whenCalled('getForcedEmbeddedPageHost');
        await microtasksFinished();
        assertFalse(gwsProdChip.selected);
        assertTrue(searchLatestChip.selected);
        assertEquals(null, gwsProdChip.querySelector('cr-icon'));
        assertTrue(
            !!searchLatestChip.querySelector('cr-icon[icon="cr:check"]'));
        assertEquals(
            'https://search-latest.corp.google.com/search?...',
            app.$.effectiveUrlDisplay.textContent?.trim());

        // Clicking the active quick toggle clears the host override.
        handler.resetResolver('setForcedEmbeddedPageHost');
        handler.resetResolver('getForcedEmbeddedPageHost');
        searchLatestChip.click();
        assertEquals('', await handler.whenCalled('setForcedEmbeddedPageHost'));
        await handler.whenCalled('getForcedEmbeddedPageHost');
        await microtasksFinished();
        assertFalse(gwsProdChip.selected);
        assertFalse(searchLatestChip.selected);
        assertTrue(app.$.clearForcedHostButton.hidden);
        assertEquals(
            'https://www.google.com/search?...',
            app.$.effectiveUrlDisplay.textContent?.trim());
      });

  test('quick toggles stay in sync with manual host overrides', async () => {
    const gwsProdChip =
        app.shadowRoot.querySelector<CrChipElement>('#gwsProdToggle')!;
    const searchLatestChip =
        app.shadowRoot.querySelector<CrChipElement>('#searchLatestToggle')!;

    // Setting a matching host manually selects the corresponding quick toggle.
    await setInputValue(app.$.forcedHostInput, 'gws-prod.corp.google.com');
    app.$.setForcedHostButton.click();
    await handler.whenCalled('setForcedEmbeddedPageHost');
    await microtasksFinished();
    assertTrue(gwsProdChip.selected);
    assertFalse(searchLatestChip.selected);

    // A matching hostname with a custom port does not select the preset.
    handler.resetResolver('setForcedEmbeddedPageHost');
    await setInputValue(app.$.forcedHostInput, 'gws-prod.corp.google.com:8080');
    app.$.setForcedHostButton.click();
    await handler.whenCalled('setForcedEmbeddedPageHost');
    await microtasksFinished();
    assertFalse(gwsProdChip.selected);
    assertFalse(searchLatestChip.selected);
  });

  test(
      'loads initial quick toggle state and reconciles ignored writes',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        handler = new TestContextualTasksInternalsPageHandler();
        handler.setInitialHost('https://search-latest.corp.google.com/');
        const {instance} = browserProxyFactory.createForTest(handler);
        browserProxyFactory.setInstance(instance);

        app = document.createElement('contextual-tasks-internals-app');
        document.body.appendChild(app);
        await handler.whenCalled('getForcedEmbeddedPageHost');
        await microtasksFinished();

        const gwsProdChip =
            app.shadowRoot.querySelector<CrChipElement>('#gwsProdToggle')!;
        const searchLatestChip =
            app.shadowRoot.querySelector<CrChipElement>('#searchLatestToggle')!;
        assertFalse(gwsProdChip.selected);
        assertTrue(searchLatestChip.selected);

        // When the browser ignores writes (e.g. off-the-record profiles),
        // toggling reconciles back to the browser's current host.
        handler.setIgnoreHostWrites(true);
        handler.resetResolver('setForcedEmbeddedPageHost');
        handler.resetResolver('getForcedEmbeddedPageHost');
        gwsProdChip.click();
        assertEquals(
            'https://gws-prod.corp.google.com/',
            await handler.whenCalled('setForcedEmbeddedPageHost'));
        await handler.whenCalled('getForcedEmbeddedPageHost');
        await microtasksFinished();
        assertFalse(gwsProdChip.selected);
        assertTrue(searchLatestChip.selected);
      });

  test('ignores stale host responses on rapid quick toggles', async () => {
    const gwsProdChip =
        app.shadowRoot.querySelector<CrChipElement>('#gwsProdToggle')!;
    const searchLatestChip =
        app.shadowRoot.querySelector<CrChipElement>('#searchLatestToggle')!;
    const firstRead = new PromiseResolver<{host: string}>();
    const secondRead = new PromiseResolver<{host: string}>();
    const resolvers = [firstRead, secondRead];
    let callIndex = 0;
    const originalGet = handler.getForcedEmbeddedPageHost.bind(handler);
    handler.getForcedEmbeddedPageHost = () => {
      const resolver = resolvers[callIndex++];
      return resolver ? resolver.promise : originalGet();
    };

    try {
      gwsProdChip.click();
      searchLatestChip.click();

      // Resolve the newer response before the older one; the stale response
      // must not revert the selection back to gws-prod.
      secondRead.resolve({host: 'https://search-latest.corp.google.com/'});
      await microtasksFinished();
      assertFalse(gwsProdChip.selected);
      assertTrue(searchLatestChip.selected);

      firstRead.resolve({host: 'https://gws-prod.corp.google.com/'});
      await microtasksFinished();
      assertFalse(gwsProdChip.selected);
      assertTrue(searchLatestChip.selected);
    } finally {
      handler.getForcedEmbeddedPageHost = originalGet;
    }
  });

  // <if expr="not is_android">
  test('toggles Chrome-rendered UI debug borders control', async () => {
    const toggle =
        app.shadowRoot.querySelector<CrToggleElement>('#debugUiBordersToggle');
    assertTrue(!!toggle);
    assertFalse(toggle.checked);
    assertTrue(!!app.shadowRoot.querySelector('#debugUiBordersLabel'));
    assertTrue(!!app.shadowRoot.querySelector('#debugUiBordersDescription'));
    assertEquals('debugUiBordersLabel', toggle.getAttribute('aria-labelledby'));
    assertEquals(
        'debugUiBordersDescription', toggle.getAttribute('aria-describedby'));

    handler.resetResolver('setDebugUiBordersEnabled');
    handler.resetResolver('getDebugUiBordersEnabled');
    toggle.click();
    assertEquals(true, await handler.whenCalled('setDebugUiBordersEnabled'));
    await handler.whenCalled('getDebugUiBordersEnabled');
    await microtasksFinished();
    assertTrue(toggle.checked);

    handler.resetResolver('setDebugUiBordersEnabled');
    handler.resetResolver('getDebugUiBordersEnabled');
    toggle.click();
    assertEquals(false, await handler.whenCalled('setDebugUiBordersEnabled'));
    await handler.whenCalled('getDebugUiBordersEnabled');
    await microtasksFinished();
    assertFalse(toggle.checked);

    // When the browser ignores writes (e.g. off-the-record or Guest profiles),
    // the toggle reconciles back to unchecked.
    handler.setIgnoreDebugUiBordersWrites(true);
    handler.resetResolver('setDebugUiBordersEnabled');
    handler.resetResolver('getDebugUiBordersEnabled');
    toggle.click();
    assertEquals(true, await handler.whenCalled('setDebugUiBordersEnabled'));
    await handler.whenCalled('getDebugUiBordersEnabled');
    await microtasksFinished();
    assertFalse(toggle.checked);
  });

  test(
      'hides visual debugging card when rearchitecture is disabled',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        handler = new TestContextualTasksInternalsPageHandler();
        handler.setRearchitectureEnabled(false);
        const {instance} = browserProxyFactory.createForTest(handler);
        browserProxyFactory.setInstance(instance);

        app = document.createElement('contextual-tasks-internals-app');
        document.body.appendChild(app);
        await handler.whenCalled('getEligibilityState');
        await microtasksFinished();

        assertEquals(
            null, app.shadowRoot.querySelector('#debugUiBordersToggle'));
      });

  test('loads initial Chrome-rendered UI debug borders state', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = new TestContextualTasksInternalsPageHandler();
    handler.setInitialDebugUiBordersEnabled(true);
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);

    app = document.createElement('contextual-tasks-internals-app');
    document.body.appendChild(app);
    await handler.whenCalled('getEligibilityState');
    await handler.whenCalled('getDebugUiBordersEnabled');
    await microtasksFinished();

    const toggle =
        app.shadowRoot.querySelector<CrToggleElement>('#debugUiBordersToggle');
    assertTrue(!!toggle);
    assertTrue(toggle.checked);
  });

  test(
      'ignores stale debug UI borders responses on rapid toggles', async () => {
        const toggle = app.shadowRoot.querySelector<CrToggleElement>(
            '#debugUiBordersToggle');
        assertTrue(!!toggle);
        const firstRead = new PromiseResolver<{enabled: boolean}>();
        const secondRead = new PromiseResolver<{enabled: boolean}>();
        const resolvers = [firstRead, secondRead];
        let callIndex = 0;
        const originalGet = handler.getDebugUiBordersEnabled.bind(handler);
        handler.getDebugUiBordersEnabled = () => {
          const resolver = resolvers[callIndex++];
          return resolver ? resolver.promise : originalGet();
        };

        try {
          toggle.click();
          toggle.click();

          // Resolve the newer response (false) before the older one (true); the
          // stale response must not snap the toggle back to checked.
          secondRead.resolve({enabled: false});
          await microtasksFinished();
          assertFalse(toggle.checked);

          firstRead.resolve({enabled: true});
          await microtasksFinished();
          assertFalse(toggle.checked);
        } finally {
          handler.getDebugUiBordersEnabled = originalGet;
        }
      });
  // </if>
});
