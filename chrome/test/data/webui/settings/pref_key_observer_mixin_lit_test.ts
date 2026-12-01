// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {PrefKeyObserverMixinLit, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertEquals, assertThrows, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

const TestLitKeyObserverBase = PrefKeyObserverMixinLit(CrLitElement);
class TestLitKeyObserverElement extends TestLitKeyObserverBase {
  static get is() {
    return 'test-lit-key-observer';
  }

  prefChangeCount: number = 0;

  // Expose protected performUpdate() so tests can flush updates synchronously
  // inside assertThrows().
  override performUpdate() {
    super.performUpdate();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('pref') && this.pref !== undefined) {
      this.prefChangeCount++;
    }
  }
}

customElements.define(TestLitKeyObserverElement.is, TestLitKeyObserverElement);

suite('PrefKeyObserverMixinLit', function() {
  let service: PrefService;

  const initialPrefs = [
    {
      key: 'test.number',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: 10,
    },
    {
      key: 'test.string',
      type: chrome.settingsPrivate.PrefType.STRING,
      value: 'hello',
    },
  ];

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    PrefsBrowserProxy.setInstance(new TestPrefsBrowserProxy(initialPrefs));
    PrefService.resetInstanceForTesting();
    service = PrefService.getInstance();
    await service.whenInitialized();
  });

  function createElement(): TestLitKeyObserverElement {
    return document.createElement(TestLitKeyObserverElement.is) as
        TestLitKeyObserverElement;
  }

  test('prefKeySetBeforeConnect', async function() {
    const element = createElement();
    element.prefKey = 'test.number';
    document.body.appendChild(element);
    await microtasksFinished();

    assertTrue(!!element.pref);
    assertEquals(10, element.pref.value);
    assertEquals(1, element.prefChangeCount);

    service.setPrefValue('test.number', 20);
    await microtasksFinished();
    assertEquals(20, element.pref.value);
    assertEquals(2, element.prefChangeCount);
  });

  test('prefKeySetAfterConnect', async function() {
    const element = createElement();
    document.body.appendChild(element);
    await microtasksFinished();

    assertEquals(undefined, element.pref);
    assertEquals(0, element.prefChangeCount);

    element.prefKey = 'test.number';
    await microtasksFinished();
    assertTrue(!!element.pref);
    assertEquals(10, element.pref.value);
    assertEquals(1, element.prefChangeCount);

    service.setPrefValue('test.number', 20);
    await microtasksFinished();
    assertEquals(20, element.pref.value);
    assertEquals(2, element.prefChangeCount);
  });

  test('detachAndReattach', async function() {
    const element = createElement();
    element.prefKey = 'test.number';
    document.body.appendChild(element);
    await microtasksFinished();

    assertTrue(!!element.pref);
    assertEquals(10, element.pref.value);
    assertEquals(1, element.prefChangeCount);

    // Detach element and verify pref changes are not observed while detached.
    element.remove();
    service.setPrefValue('test.number', 20);
    await microtasksFinished();
    assertEquals(10, element.pref.value);
    assertEquals(1, element.prefChangeCount);

    // Re-attach element and verify it picks up the updated pref value.
    document.body.appendChild(element);
    await microtasksFinished();
    assertEquals(20, element.pref.value);
    assertEquals(2, element.prefChangeCount);

    // Verify subsequent pref changes are observed once (no duplicate observer).
    service.setPrefValue('test.number', 30);
    await microtasksFinished();
    assertEquals(30, element.pref.value);
    assertEquals(3, element.prefChangeCount);

    // Detach and re-attach a second time.
    element.remove();
    service.setPrefValue('test.number', 40);
    await microtasksFinished();
    assertEquals(30, element.pref.value);
    assertEquals(3, element.prefChangeCount);

    document.body.appendChild(element);
    await microtasksFinished();
    assertEquals(40, element.pref.value);
    assertEquals(4, element.prefChangeCount);
  });

  test('prefKeySetWhileDetachedThenReattached', async function() {
    const element = createElement();
    document.body.appendChild(element);
    await microtasksFinished();

    element.remove();
    element.prefKey = 'test.number';
    await microtasksFinished();
    assertEquals(undefined, element.pref);
    assertEquals(0, element.prefChangeCount);

    service.setPrefValue('test.number', 20);
    await microtasksFinished();
    assertEquals(undefined, element.pref);
    assertEquals(0, element.prefChangeCount);

    document.body.appendChild(element);
    await microtasksFinished();
    assertTrue(!!element.pref);
    assertEquals(20, element.pref.value);
    assertEquals(1, element.prefChangeCount);

    service.setPrefValue('test.number', 30);
    await microtasksFinished();
    assertEquals(30, element.pref.value);
    assertEquals(2, element.prefChangeCount);
  });

  test('prefKeySetThenDetachedAndReattachedBeforeUpdate', async function() {
    const element = createElement();
    document.body.appendChild(element);
    await microtasksFinished();

    element.prefKey = 'test.number';
    element.remove();
    document.body.appendChild(element);
    await microtasksFinished();

    assertTrue(!!element.pref);
    assertEquals(10, element.pref.value);
    assertEquals(1, element.prefChangeCount);

    service.setPrefValue('test.number', 20);
    await microtasksFinished();
    assertEquals(20, element.pref.value);
    assertEquals(2, element.prefChangeCount);
  });

  test('disallowsReassigningPrefKey', async function() {
    const element = createElement();
    element.prefKey = 'test.number';
    document.body.appendChild(element);
    await microtasksFinished();

    element.prefKey = 'test.string';
    assertThrows(() => element.performUpdate(), 'Assertion failed');
  });

  test('disallowsDirectPrefAssignment', async function() {
    const element = createElement();
    element.prefKey = 'test.number';
    document.body.appendChild(element);
    await microtasksFinished();

    element.pref = {
      key: 'test.number',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: 99,
    };
    assertThrows(() => element.performUpdate(), 'Assertion failed');
  });
});
