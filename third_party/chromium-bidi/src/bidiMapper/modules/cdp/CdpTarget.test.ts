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
import {BiDiModule} from '../../../protocol/chromium-bidi.js';
import {CdpErrorConstants} from '../../../utils/cdpErrorConstants.js';
import {Deferred} from '../../../utils/Deferred.js';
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

  describe('WebMCP domain', () => {
    let sendCommand: sinon.SinonStub;
    let isSubscribedTo: sinon.SinonStub;

    function createCdpTarget(targetType = 'page'): CdpTarget {
      const cdpClient = {
        sendCommand,
        isCloseError: (error: unknown) =>
          (error as Error | undefined)?.message === 'Target closed',
      } as unknown as CdpClient;
      return new CdpTarget(
        'target id',
        cdpClient,
        cdpClient,
        cdpClient,
        {subscriptionManager: {isSubscribedTo}} as unknown as EventManager,
        {} as RealmStorage,
        {} as PreloadScriptStorage,
        {
          findTopLevelContextId: () => 'target id',
        } as unknown as BrowsingContextStorage,
        {} as ContextConfigStorage,
        {} as NetworkStorage,
        'default',
        'user agent',
        targetType,
        undefined,
      );
    }

    async function assertRejects(
      promise: Promise<unknown>,
      message: string,
    ): Promise<void> {
      try {
        await promise;
      } catch (error) {
        assert.strictEqual((error as Error).message, message);
        return;
      }
      assert.fail('Expected a rejection');
    }

    function webMcpEnableCalls(): number {
      return sendCommand
        .getCalls()
        .filter((call) => call.args[0] === 'WebMCP.enable').length;
    }

    beforeEach(() => {
      sendCommand = sinon.stub().resolves({});
      isSubscribedTo = sinon.stub().returns(false);
    });

    describe('enableWebMcp', () => {
      it('sends `WebMCP.enable` once for concurrent calls', async () => {
        const cdpTarget = createCdpTarget();

        await Promise.all([cdpTarget.enableWebMcp(), cdpTarget.enableWebMcp()]);
        await cdpTarget.enableWebMcp();

        assert.strictEqual(webMcpEnableCalls(), 1);
      });

      it('allows a retry after `WebMCP.enable` fails', async () => {
        const cdpTarget = createCdpTarget();
        sendCommand.onFirstCall().rejects(new Error('failed'));

        await assertRejects(cdpTarget.enableWebMcp(), 'failed');
        await cdpTarget.enableWebMcp();

        assert.strictEqual(webMcpEnableCalls(), 2);
      });

      it('does not send `WebMCP.enable` for a non-frame target', async () => {
        const cdpTarget = createCdpTarget('service_worker');

        await cdpTarget.enableWebMcp();

        sinon.assert.notCalled(sendCommand);
      });

      it('reports the replay while `WebMCP.enable` is pending', async () => {
        const cdpTarget = createCdpTarget();
        const response = new Deferred<object>();
        sendCommand.returns(response);
        assert.isFalse(cdpTarget.isWebMcpReplaying);

        const enabled = cdpTarget.enableWebMcp();
        assert.isTrue(cdpTarget.isWebMcpReplaying);

        response.resolve({});
        await enabled;
        assert.isFalse(cdpTarget.isWebMcpReplaying);
      });

      it('stops reporting the replay when `WebMCP.enable` fails', async () => {
        const cdpTarget = createCdpTarget();
        sendCommand.rejects(new Error('failed'));

        await assertRejects(cdpTarget.enableWebMcp(), 'failed');

        assert.isFalse(cdpTarget.isWebMcpReplaying);
      });
    });

    describe('toggleWebMcpIfNeeded', () => {
      it('does not enable the domain without a subscription', async () => {
        const cdpTarget = createCdpTarget();

        await cdpTarget.toggleWebMcpIfNeeded();

        sinon.assert.notCalled(sendCommand);
      });

      it('enables the domain for a `goog:webmcp` subscription', async () => {
        const cdpTarget = createCdpTarget();
        isSubscribedTo.returns(true);

        await cdpTarget.toggleWebMcpIfNeeded();

        sinon.assert.calledWith(isSubscribedTo, BiDiModule.WebMcp, 'target id');
        assert.strictEqual(webMcpEnableCalls(), 1);
      });

      for (const [name, error] of [
        [
          'the browser has no `WebMCP` domain',
          Object.assign(new Error("'WebMCP.enable' wasn't found"), {
            code: CdpErrorConstants.METHOD_NOT_FOUND,
          }),
        ],
        ['the target closed', new Error('Target closed')],
      ] as const) {
        it(`ignores the error if ${name}`, async () => {
          const cdpTarget = createCdpTarget();
          isSubscribedTo.returns(true);
          sendCommand.rejects(error);

          await cdpTarget.toggleWebMcpIfNeeded();
        });
      }

      it('rethrows unexpected errors', async () => {
        const cdpTarget = createCdpTarget();
        isSubscribedTo.returns(true);
        sendCommand.rejects(new Error('unexpected'));

        await assertRejects(cdpTarget.toggleWebMcpIfNeeded(), 'unexpected');
      });
    });
  });
});
