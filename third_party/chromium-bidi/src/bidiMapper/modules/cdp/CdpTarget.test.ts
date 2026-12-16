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
import type {Protocol} from 'devtools-protocol';
import sinon from 'sinon';

import {CloseError, type CdpClient} from '../../../cdp/CdpClient.js';
import {BiDiModule} from '../../../protocol/chromium-bidi.js';
import {
  Session,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import {CdpErrorConstants} from '../../../utils/cdpErrorConstants.js';
import {Deferred} from '../../../utils/Deferred.js';
import {ContextConfigStorage} from '../browser/ContextConfigStorage.js';
import type {UserContextStorage} from '../browser/UserContextStorage.js';
import {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';
import type {NetworkStorage} from '../network/NetworkStorage.js';
import type {PreloadScriptStorage} from '../script/PreloadScriptStorage.js';
import type {RealmStorage} from '../script/RealmStorage.js';
import type {EventManager} from '../session/EventManager.js';

import {CdpTarget} from './CdpTarget.js';

const TARGET_ID = 'TARGET_1';
const USER_CONTEXT = 'default';
const REQUEST_ID = 'request-1';
const FILE_PATH = '/tmp/test.txt';

async function rejectedWith(promise: Promise<unknown>): Promise<unknown> {
  try {
    await promise;
  } catch (err) {
    return err;
  }
  assert.fail('Expected promise to reject');
}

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

  describe('file dialog interception', () => {
    let sendCommand: sinon.SinonStub;
    let isCloseError: sinon.SinonStub;
    let browsingContextStorage: BrowsingContextStorage;
    let configStorage: ContextConfigStorage;
    let cdpTarget: CdpTarget;

    function createTarget(
      targetType: Protocol.Target.TargetInfo['type'] = 'page',
    ): CdpTarget {
      const cdpClient = {
        sendCommand,
        isCloseError,
      } as unknown as CdpClient;
      return new CdpTarget(
        TARGET_ID,
        cdpClient,
        {} as unknown as CdpClient,
        {} as unknown as CdpClient,
        {} as unknown as EventManager,
        {} as unknown as RealmStorage,
        {} as unknown as PreloadScriptStorage,
        browsingContextStorage,
        configStorage,
        {} as unknown as NetworkStorage,
        USER_CONTEXT,
        'test-ua',
        targetType,
        undefined,
      );
    }

    beforeEach(() => {
      sendCommand = sinon.stub().resolves({});
      isCloseError = sinon.stub().callsFake((err) => err instanceof CloseError);
      browsingContextStorage = new BrowsingContextStorage();
      configStorage = new ContextConfigStorage(browsingContextStorage, {
        verifyUserContextIdList: sinon.stub().resolves(new Set([USER_CONTEXT])),
      } as unknown as UserContextStorage);
      cdpTarget = createTarget('page');
    });

    it('transitions across accept, dismiss, disabled reset, and legacy fallback with caching', async () => {
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: [FILE_PATH]},
      });
      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledOnceWithExactly(
        sendCommand,
        'Page.setInterceptFileChooserDialog',
        {enabled: true, mode: 'handle'},
      );

      // Unchanged mode is cached and does not issue a redundant CDP command.
      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledOnce(sendCommand);

      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'dismiss'},
      });
      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledWithExactly(
        sendCommand.secondCall,
        'Page.setInterceptFileChooserDialog',
        {enabled: true, mode: 'cancel'},
      );

      await configStorage.updateConfig({fileDialogBehavior: null});
      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledWithExactly(
        sendCommand.thirdCall,
        'Page.setInterceptFileChooserDialog',
        {enabled: false},
      );

      await configStorage.updateConfig({
        userPromptHandler: {file: Session.UserPromptHandlerType.Dismiss},
      });
      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledWithExactly(
        sendCommand.getCall(3),
        'Page.setInterceptFileChooserDialog',
        {enabled: true, cancel: true},
      );
    });

    it('serializes concurrent interception updates with #fileDialogInterceptionMutex', async () => {
      let enteredAccept!: () => void;
      const acceptEntered = new Promise<void>((resolve) => {
        enteredAccept = resolve;
      });
      let resolveAccept!: (value: unknown) => void;
      sendCommand.onFirstCall().callsFake(async () => {
        enteredAccept();
        return await new Promise((resolve) => {
          resolveAccept = resolve;
        });
      });

      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: [FILE_PATH]},
      });
      const acceptUpdate = cdpTarget.updateFileDialogInterception();
      await acceptEntered;

      await configStorage.updateConfig({fileDialogBehavior: null});
      const resetUpdate = cdpTarget.updateFileDialogInterception();

      // The queued reset must wait until the in-flight accept CDP call finishes.
      sinon.assert.calledOnce(sendCommand);

      resolveAccept({});
      await Promise.all([acceptUpdate, resetUpdate]);

      sinon.assert.calledTwice(sendCommand);
      sinon.assert.calledWithExactly(
        sendCommand.firstCall,
        'Page.setInterceptFileChooserDialog',
        {enabled: true, mode: 'handle'},
      );
      sinon.assert.calledWithExactly(
        sendCommand.secondCall,
        'Page.setInterceptFileChooserDialog',
        {enabled: false},
      );
    });

    it('skips non-frame targets', async () => {
      const workerTarget = createTarget('worker');
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'dismiss'},
      });

      await workerTarget.updateFileDialogInterception();
      sinon.assert.notCalled(sendCommand);
    });

    for (const [label, cdpError] of [
      [
        'Not allowed',
        {code: CdpErrorConstants.GENERIC_ERROR, message: 'Not allowed'},
      ],
      [
        'METHOD_NOT_FOUND',
        {code: CdpErrorConstants.METHOD_NOT_FOUND, message: 'Not found'},
      ],
    ] as const) {
      it(`maps ${label} to UnsupportedOperationException without caching mode`, async () => {
        sendCommand.onFirstCall().rejects(cdpError);
        await configStorage.updateConfig({
          fileDialogBehavior: {type: 'dismiss'},
        });

        const err = await rejectedWith(
          cdpTarget.updateFileDialogInterception(),
        );
        assert.instanceOf(err, UnsupportedOperationException);

        // A subsequent retry must still send the CDP command since the mode was
        // not cached on failure.
        await cdpTarget.updateFileDialogInterception();
        sinon.assert.calledTwice(sendCommand);
      });
    }

    it('rethrows unexpected CDP errors without caching mode', async () => {
      const unexpectedError = {
        code: CdpErrorConstants.GENERIC_ERROR,
        message: 'Boom',
      };
      sendCommand.onFirstCall().rejects(unexpectedError);
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'dismiss'},
      });

      const err = await rejectedWith(cdpTarget.updateFileDialogInterception());
      assert.strictEqual(err, unexpectedError);

      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledTwice(sendCommand);
    });

    it('ignores expected close errors without caching mode', async () => {
      sendCommand.onFirstCall().rejects(new CloseError('target closed'));
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'dismiss'},
      });

      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledOnce(sendCommand);

      await cdpTarget.updateFileDialogInterception();
      sinon.assert.calledTwice(sendCommand);
    });

    it('answers Page.handleFileChooser with accept when behavior is accept', async () => {
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: [FILE_PATH]},
      });

      await cdpTarget.handleFileChooser(REQUEST_ID);
      sinon.assert.calledOnceWithExactly(
        sendCommand,
        'Page.handleFileChooser',
        {
          requestId: REQUEST_ID,
          action: 'accept',
          paths: [FILE_PATH],
        },
      );
    });

    it('falls back to cancel when accept fails with INVALID_PARAMS', async () => {
      sendCommand.onFirstCall().rejects({
        code: CdpErrorConstants.INVALID_PARAMS,
        message: 'Invalid path',
      });
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: ['relative.txt']},
      });

      await cdpTarget.handleFileChooser(REQUEST_ID);
      sinon.assert.calledTwice(sendCommand);
      sinon.assert.calledWithExactly(
        sendCommand.firstCall,
        'Page.handleFileChooser',
        {
          requestId: REQUEST_ID,
          action: 'accept',
          paths: ['relative.txt'],
        },
      );
      sinon.assert.calledWithExactly(
        sendCommand.secondCall,
        'Page.handleFileChooser',
        {
          requestId: REQUEST_ID,
          action: 'cancel',
        },
      );
    });

    it('does not fall back to cancel on non-INVALID_PARAMS errors', async () => {
      sendCommand.onFirstCall().rejects(new CloseError('closed'));
      await configStorage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: [FILE_PATH]},
      });

      await cdpTarget.handleFileChooser(REQUEST_ID);
      sinon.assert.calledOnce(sendCommand);
    });

    for (const [label, fileDialogBehavior] of [
      ['unset', null],
      ['dismiss', {type: 'dismiss'} as const],
    ] as const) {
      it(`does not call Page.handleFileChooser when behavior is ${label}`, async () => {
        await configStorage.updateConfig({fileDialogBehavior});

        await cdpTarget.handleFileChooser(REQUEST_ID);
        sinon.assert.notCalled(sendCommand);
      });
    }
  });
});
