// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://metrics-internals/app.js';

import {MetricsInternalsBrowserProxyImpl} from 'chrome://metrics-internals/browser_proxy.js';
import type {FieldTrialState, HashNameMap, KeyValue, MetricsInternalsBrowserProxy, RuntimeMutableFeature, SeedType, Trial} from 'chrome://metrics-internals/browser_proxy.js';
import type {FieldTrialsAppElement} from 'chrome://metrics-internals/field_trials.js';
import type {CwtKeyInfo} from 'chrome://metrics-internals/private_metrics.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

function wait(): Promise<void> {
  return new Promise(resolve => {
    window.setTimeout(() => {
      resolve();
    }, 1);
  });
}

class FakeBrowser extends TestBrowserProxy implements
    MetricsInternalsBrowserProxy {
  trialState: FieldTrialState = {
    trials: [],
    restartRequired: false,
  };
  lookupTrialOrGroupNameResult: HashNameMap = {};

  constructor() {
    super([
      'getUmaLogData',
      'fetchVariationsSummary',
      'fetchStoredSeedInfo',
      'fetchUmaSummary',
      'isUsingMetricsServiceObserver',
      'setTrialEnrollState',
      'fetchTrialState',
      'lookupTrialOrGroupName',
      'fetchEncryptionPublicKey',
      'fetchRuntimeMutableFeatures',
      'isSeedFetchingPaused',
      'setSeedFetchingPaused',
      'uploadSeed',
      'restart',
      'fetchUkmSummary',
      'getUkmLogData',
      'isUsingUkmServiceObserver',
    ]);
  }

  // Note: Each browser proxy method uses `wait()` so that the returned
  // promise isn't immediately resolved. This mirrors the actual browser
  // proxy more accurately.

  async getUmaLogData(includeLogProtoData: boolean): Promise<string> {
    this.methodCalled('getUmaLogData', includeLogProtoData);
    await wait();
    return '';
  }

  async fetchVariationsSummary(): Promise<KeyValue[]> {
    this.methodCalled('fetchVariationsSummary');
    await wait();
    return [];
  }

  async fetchStoredSeedInfo(seedType: SeedType): Promise<KeyValue[]> {
    this.methodCalled(`fetchStored${seedType}SeedInfo`);
    await wait();
    return [];
  }

  async fetchUmaSummary(): Promise<KeyValue[]> {
    this.methodCalled('fetchUmaSummary');
    await wait();
    return [];
  }

  async isUsingMetricsServiceObserver(): Promise<boolean> {
    this.methodCalled('isUsingMetricsServiceObserver');
    await wait();
    return false;
  }

  async setTrialEnrollState(
      trialHash: string, groupHash: string,
      forceEnable: boolean): Promise<boolean> {
    this.methodCalled('setTrialEnrollState', trialHash, groupHash, forceEnable);
    await wait();
    return false;
  }

  async fetchTrialState(): Promise<FieldTrialState> {
    this.methodCalled('fetchTrialState');
    await wait();
    return this.trialState;
  }

  async lookupTrialOrGroupName(name: string): Promise<HashNameMap> {
    this.methodCalled('lookupTrialOrGroupName', name);
    await wait();
    return this.lookupTrialOrGroupNameResult;
  }

  async fetchEncryptionPublicKey(): Promise<CwtKeyInfo> {
    this.methodCalled('fetchEncryptionPublicKey');
    await wait();
    return {};
  }

  async fetchRuntimeMutableFeatures(): Promise<RuntimeMutableFeature[]> {
    this.methodCalled('fetchRuntimeMutableFeatures');
    await wait();
    return [];
  }

  // Returns the default unpaused state. This stub does not support pausing
  // and resuming seed fetching.
  async isSeedFetchingPaused(): Promise<boolean> {
    this.methodCalled('isSeedFetchingPaused');
    await wait();
    return false;
  }

  async setSeedFetchingPaused(paused: boolean): Promise<void> {
    this.methodCalled('setSeedFetchingPaused', paused);
    await wait();
  }

  async uploadSeed(seed: Uint8Array): Promise<void> {
    this.methodCalled('uploadSeed', seed);
    await wait();
  }

  async restart(): Promise<void> {
    this.methodCalled('restart');
    await wait();
  }

  async fetchUkmSummary(): Promise<KeyValue[]> {
    this.methodCalled('fetchUkmSummary');
    await wait();
    return [];
  }

  async getUkmLogData(): Promise<string> {
    this.methodCalled('getUkmLogData');
    await wait();
    return '';
  }

  async isUsingUkmServiceObserver(): Promise<boolean> {
    this.methodCalled('isUsingUkmServiceObserver');
    await wait();
    return false;
  }
}

function makeTrial(name: string): Trial {
  return {
    name,
    hash: btoa(name),
    groups: [
      {
        name: 'On',
        hash: '1',
        enabled: false,
        forceEnabled: false,
      },
      {
        name: 'Off',
        hash: '2',
        enabled: false,
        forceEnabled: false,
      },
    ],
  };
}

interface DisplayedTrial {
  title: string;
  groups: DisplayedGroup[];
}

interface DisplayedGroup {
  title: string;
  enrolled: boolean;
  overridden: boolean;
}


suite('FieldTrialsTest', function() {
  let app: FieldTrialsAppElement;
  let fakeBrowser: FakeBrowser;

  /** Returns the list of field trials currently displayed. */
  const getDisplayedTrials = async(): Promise<DisplayedTrial[]> => {
    await waitForUpdate();
    const displayedTrials: DisplayedTrial[] = [];
    for (const trialDiv of app.shadowRoot!.querySelectorAll<HTMLElement>(
             '#field-trial-list .trial-row')) {
      if (!trialDiv.checkVisibility()) {
        continue;
      }
      const groups: DisplayedGroup[] =
          Array.from(trialDiv.querySelectorAll<HTMLElement>('.experiment-row'))
              .map(experimentRow => {
                return {
                  title:
                      experimentRow.querySelector(
                                       '.experiment-name')!.textContent.trim(),
                  enrolled: experimentRow.dataset['enrolled'] === '1',
                  overridden: experimentRow
                                  .querySelector<HTMLInputElement>(
                                      '.override input')!.checked,
                };
              });
      if (groups.length) {
        displayedTrials.push({
          title: trialDiv.querySelector('.trial-header')!.textContent.trim(),
          groups,
        });
      }
    }
    return displayedTrials;
  };

  const filterInputElement = (): HTMLInputElement => {
    const filterInput = app.shadowRoot!.getElementById('filter');
    assertNotEquals(filterInput, null);
    return filterInput as HTMLInputElement;
  };

  async function waitForUpdate() {
    while (app.dirty) {
      await new Promise<void>(resolve => {
        app.onUpdateForTesting = () => {
          resolve();
        };
      });
    }
  }

  async function makeApp() {
    app = document.createElement('field-trials-app');
    document.body.replaceChildren(app);
    await waitForUpdate();
  }

  setup(() => {
    loadTimeData.overrideValues({canModifyMetricsInternals: true});
    MetricsInternalsBrowserProxyImpl.setInstance(
        fakeBrowser = new FakeBrowser());
    localStorage.clear();
  });

  teardown(() => {
    MetricsInternalsBrowserProxyImpl.setInstance(
        new MetricsInternalsBrowserProxyImpl());
  });

  test('page loads with real proxy', async function() {
    MetricsInternalsBrowserProxyImpl.setInstance(
        new MetricsInternalsBrowserProxyImpl());
    await makeApp();
    assertTrue(app != null);
    assertTrue(app.shadowRoot != null);
    const blurbContainer = app.shadowRoot.querySelector('.blurb-container');
    assertTrue(blurbContainer != null);
    const blurbText = (blurbContainer as HTMLElement).innerText;
    assertTrue(
        blurbText.includes('WARNING: EXPERIMENTAL FEATURES AHEAD!'),
        'Found text: ' + blurbText);
  });

  test('page loads', async function() {
    await makeApp();
    assertTrue(app != null);
    assertTrue(app.shadowRoot != null);
    const blurbContainer = app.shadowRoot.querySelector('.blurb-container');
    assertTrue(blurbContainer != null);
    const blurbText = (blurbContainer as HTMLElement).innerText;
    assertTrue(
        blurbText.includes('WARNING: EXPERIMENTAL FEATURES AHEAD!'),
        'Found text: ' + blurbText);
  });

  test('populateState shows trials', async () => {
    const red = makeTrial('Red');
    red.groups[0]!.enabled = true;
    const blue = makeTrial('Blue');
    fakeBrowser.trialState = {
      trials: [blue, red],
      restartRequired: false,
    };
    await makeApp();
    const displayedTrials = await getDisplayedTrials();
    assertDeepEquals(
        [
          {
            title: 'Blue (#Qmx1ZQ==)',
            groups: [
              {
                title: 'On (#1)',
                enrolled: false,
                overridden: false,
              },
              {
                title: 'Off (#2)',
                enrolled: false,
                overridden: false,
              },
            ],
          },
          {
            title: 'Red (#UmVk)',
            groups: [
              {
                title: 'On (#1)',
                enrolled: true,
                overridden: false,
              },
              {
                title: 'Off (#2)',
                enrolled: false,
                overridden: false,
              },
            ],
          },
        ],
        displayedTrials, 'got ' + JSON.stringify(displayedTrials));
  });

  test('force enroll tells browser', async function() {
    fakeBrowser.trialState = {
      trials: [makeTrial('Red')],
      restartRequired: false,
    };
    await makeApp();
    // Click the first enroll checkbox.
    app.shadowRoot!.querySelector<HTMLInputElement>('.override input')!.click();
    assertDeepEquals(
        ['UmVk', '1', true],
        await fakeBrowser.whenCalled('setTrialEnrollState'));
  });

  test('force enroll allows one per trial', async function() {
    fakeBrowser.trialState = {
      trials: [makeTrial('Red')],
      restartRequired: false,
    };
    await makeApp();

    // Click the first and then the second enroll checkboxes.
    const checkboxes = Array.from(
        app.shadowRoot!.querySelectorAll<HTMLInputElement>('.override input'));
    assertEquals(checkboxes.length, 2);
    checkboxes[0]!.click();
    assertDeepEquals(
        ['UmVk', '1', true],
        await fakeBrowser.whenCalled('setTrialEnrollState'),
        'after clicking first box');

    fakeBrowser.reset();
    checkboxes[1]!.click();
    assertDeepEquals(
        ['UmVk', '2', true],
        await fakeBrowser.whenCalled('setTrialEnrollState'),
        'after clicking second box');

    assertFalse(checkboxes[0]!.checked);
    assertTrue(checkboxes[1]!.checked);
  });

  test('filter by trial name matches', async function() {
    const trial = makeTrial('Red');
    trial.hash = 'somehash';
    fakeBrowser.trialState = {
      trials: [trial],
      restartRequired: false,
    };
    await makeApp();

    filterInputElement().value = 'Red';
    filterInputElement().dispatchEvent(new Event('input'));

    assertEquals((await getDisplayedTrials()).length, 1);
  });

  test('filter by trial hash matches', async function() {
    const trial = makeTrial('Red');
    trial.hash = 'somehash';
    fakeBrowser.trialState = {
      trials: [trial],
      restartRequired: false,
    };
    await makeApp();

    filterInputElement().value = 'somehash';
    filterInputElement().dispatchEvent(new Event('input'));

    assertEquals((await getDisplayedTrials()).length, 1);
  });

  test('filter no match', async function() {
    const trial = makeTrial('Red');
    trial.hash = 'somehash';
    fakeBrowser.trialState = {
      trials: [trial],
      restartRequired: false,
    };
    await makeApp();

    filterInputElement().value = 'Blue';
    filterInputElement().dispatchEvent(new Event('input'));

    assertEquals((await getDisplayedTrials()).length, 0);
  });

  test('populate without names displays hash only', async function() {
    const trial = makeTrial('Red');
    trial.name = undefined;
    trial.hash = 'somehash';
    fakeBrowser.trialState = {
      trials: [trial],
      restartRequired: false,
    };
    await makeApp();

    const displayedTrials = await getDisplayedTrials();
    assertEquals('#somehash', displayedTrials[0]!.title);
  });

  test('filter by name can unmask hash', async function() {
    const trial = makeTrial('Red');
    trial.name = undefined;
    trial.hash = 'somehash';
    fakeBrowser.trialState = {
      trials: [trial],
      restartRequired: false,
    };
    await makeApp();

    fakeBrowser.reset();
    fakeBrowser.lookupTrialOrGroupNameResult = {'somehash': 'Red'};

    filterInputElement().value = 'Red';
    filterInputElement().dispatchEvent(new Event('input'));

    assertEquals('Red', await fakeBrowser.whenCalled('lookupTrialOrGroupName'));

    const displayedTrials = await getDisplayedTrials();
    assertEquals(
        'Red (#somehash)', displayedTrials[0]!.title,
        JSON.stringify(displayedTrials));
  });

  test('read-only mode disables overrides', async function() {
    loadTimeData.overrideValues({canModifyMetricsInternals: false});
    fakeBrowser.trialState = {
      trials: [makeTrial('Red')],
      restartRequired: true,
    };
    await makeApp();

    assertEquals('true', app.dataset['readOnly']);
    const checkboxes = Array.from(
        app.shadowRoot!.querySelectorAll<HTMLInputElement>('.override input'));
    assertEquals(2, checkboxes.length);
    for (const checkbox of checkboxes) {
      assertTrue(checkbox.disabled);
      checkbox.click();
    }
    assertEquals(0, fakeBrowser.getCallCount('setTrialEnrollState'));
    assertEquals(undefined, app.dataset['needsRestart']);
  });
});
