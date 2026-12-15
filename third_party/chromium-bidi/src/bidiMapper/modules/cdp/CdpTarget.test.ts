/*
 *  Copyright 2026 Google LLC.
 *  Copyright (c) Microsoft Corporation.
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 */

import {beforeEach, describe, it} from 'node:test';
import {assert} from 'chai';
import sinon from 'sinon';

import type {CdpClient} from '../../../cdp/CdpClient.js';
import type {ContextConfigStorage} from '../browser/ContextConfigStorage.js';
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';
import type {NetworkStorage} from '../network/NetworkStorage.js';
import type {PreloadScriptStorage} from '../script/PreloadScriptStorage.js';
import type {RealmStorage} from '../script/RealmStorage.js';
import type {EventManager} from '../session/EventManager.js';

import {CdpTarget} from './CdpTarget.js';

describe('CdpTarget', () => {
  describe('setDeviceMetricsOverride', () => {
    let sendCommand: sinon.SinonStub;
    let cdpTarget: CdpTarget;

    beforeEach(() => {
      sendCommand = sinon.stub().resolves({});
      const cdpClient = {sendCommand} as unknown as CdpClient;
      cdpTarget = new CdpTarget(
        'target id',
        cdpClient,
        cdpClient,
        cdpClient,
        {} as EventManager,
        {} as RealmStorage,
        {} as PreloadScriptStorage,
        {} as BrowsingContextStorage,
        {} as ContextConfigStorage,
        {} as NetworkStorage,
        'default',
        'user agent',
        'page',
        undefined,
      );
    });

    function sentScrollbarType(): string | undefined {
      sinon.assert.calledOnceWithMatch(
        sendCommand,
        'Emulation.setDeviceMetricsOverride',
      );
      return sendCommand.firstCall.args[1].scrollbarType;
    }

    for (const scrollbarType of ['classic', 'overlay'] as const) {
      it(`sends scrollbarType ${scrollbarType}`, async () => {
        await cdpTarget.setDeviceMetricsOverride(
          null,
          null,
          null,
          null,
          scrollbarType,
        );

        assert.strictEqual(sentScrollbarType(), scrollbarType);
      });
    }

    it('sends the default scrollbarType when it is not overridden', async () => {
      await cdpTarget.setDeviceMetricsOverride(
        {width: 100, height: 100},
        null,
        null,
        null,
        null,
      );

      assert.strictEqual(sentScrollbarType(), 'default');
    });
  });
});
