/*
 *  Copyright 2025 Google LLC.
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
 */

import {beforeEach, describe, it} from 'node:test';
import {assert} from 'chai';
import sinon from 'sinon';

import {
  InvalidArgumentException,
  NoSuchUserContextException,
  type Session,
  UnknownErrorException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import type {CdpClient} from '../../BidiMapper.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';

import {BrowserProcessor, getProxyStr} from './BrowserProcessor.js';
import {ContextConfigStorage} from './ContextConfigStorage.js';
import type {UserContextStorage} from './UserContextStorage.js';

describe('BrowserProcessor:getProxyStr', () => {
  it('should return undefined for "direct" proxyType', () => {
    const proxyConfig: Session.ProxyConfiguration = {proxyType: 'direct'};
    assert.isUndefined(getProxyStr(proxyConfig));
  });

  it('should return undefined for "system" proxyType', () => {
    const proxyConfig: Session.ProxyConfiguration = {proxyType: 'system'};
    assert.isUndefined(getProxyStr(proxyConfig));
  });

  it('should throw UnsupportedOperationException for "pac" proxyType', () => {
    const proxyConfig: Session.ProxyConfiguration = {
      proxyType: 'pac',
      proxyAutoconfigUrl: 'some_url',
    };
    assert.throws(
      () => getProxyStr(proxyConfig),
      UnsupportedOperationException,
    );
  });

  it('should throw UnsupportedOperationException for "autodetect" proxyType', () => {
    const proxyConfig: Session.ProxyConfiguration = {proxyType: 'autodetect'};
    assert.throws(
      () => getProxyStr(proxyConfig),
      UnsupportedOperationException,
    );
  });

  describe('manual proxyType', () => {
    it('should return undefined if no specific proxies are provided', () => {
      const proxyConfig: Session.ProxyConfiguration = {proxyType: 'manual'};
      assert.isUndefined(getProxyStr(proxyConfig));
    });

    it('should correctly format httpProxy', () => {
      const proxyConfig: Session.ProxyConfiguration = {
        proxyType: 'manual',
        httpProxy: 'localhost:8080',
      };
      assert.equal(getProxyStr(proxyConfig), 'http=localhost:8080');
    });

    it('should correctly format sslProxy', () => {
      const proxyConfig: Session.ProxyConfiguration = {
        proxyType: 'manual',
        sslProxy: 'secure.proxy:443',
      };
      assert.equal(getProxyStr(proxyConfig), 'https=secure.proxy:443');
    });

    describe('socksProxy', () => {
      it('should correctly format socksProxy with valid socksVersion', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
          socksVersion: 5,
        };
        assert.equal(
          getProxyStr(proxyConfig),
          'socks=socks5://socks.server:1080',
        );
      });

      it('should correctly format socksProxy with socksVersion 0', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
          socksVersion: 0,
        };
        assert.equal(
          getProxyStr(proxyConfig),
          'socks=socks0://socks.server:1080',
        );
      });

      it('should throw InvalidArgumentException if socksProxy is undefined while socksVersion is not', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksVersion: 5,
        };
        assert.throws(() => getProxyStr(proxyConfig), InvalidArgumentException);
      });

      it('should throw InvalidArgumentException if socksVersion is undefined', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
        };
        assert.throws(() => getProxyStr(proxyConfig), InvalidArgumentException);
      });

      it('should throw InvalidArgumentException if socksVersion is not a number', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
          socksVersion: '5' as any, // Force incorrect type
        };
        assert.throws(() => getProxyStr(proxyConfig), InvalidArgumentException);
      });

      it('should throw InvalidArgumentException if socksVersion is not an integer', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
          socksVersion: 5.5,
        };
        assert.throws(() => getProxyStr(proxyConfig), InvalidArgumentException);
      });

      it('should throw InvalidArgumentException if socksVersion is less than 0', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
          socksVersion: -1,
        };
        assert.throws(() => getProxyStr(proxyConfig), InvalidArgumentException);
      });

      it('should throw InvalidArgumentException if socksVersion is greater than 255', () => {
        const proxyConfig: Session.ProxyConfiguration = {
          proxyType: 'manual',
          socksProxy: 'socks.server:1080',
          socksVersion: 256,
        };
        assert.throws(() => getProxyStr(proxyConfig), InvalidArgumentException);
      });
    });

    it('should correctly format multiple proxies', () => {
      const proxyConfig: Session.ProxyConfiguration = {
        proxyType: 'manual',
        httpProxy: 'http.proxy:80',
        sslProxy: 'https.proxy:443',
        socksProxy: 'socks.proxy:1080',
        socksVersion: 4,
      };
      const expected =
        'http=http.proxy:80;https=https.proxy:443;socks=socks4://socks.proxy:1080';
      assert.equal(getProxyStr(proxyConfig), expected);
    });

    it('should correctly format multiple proxies in different order', () => {
      const proxyConfig: Session.ProxyConfiguration = {
        proxyType: 'manual',
        socksProxy: 'socks.proxy:1080',
        socksVersion: 5,
        httpProxy: 'http.proxy:80',
      };
      // Order of servers in the output string is defined by the function's implementation
      const expected = 'http=http.proxy:80;socks=socks5://socks.proxy:1080';
      assert.equal(getProxyStr(proxyConfig), expected);
    });
  });

  it('should throw UnknownErrorException for an unknown proxyType', () => {
    const proxyConfig: Session.ProxyConfiguration = {
      proxyType: 'unknown_type' as any,
    };
    assert.throws(() => getProxyStr(proxyConfig), UnknownErrorException);
  });
});

const TOP_LEVEL_CONTEXT_ID_1 = 'context-1';
const TOP_LEVEL_CONTEXT_ID_2 = 'context-2';
const USER_CONTEXT_ID = 'user-context-1';
const FILE_PATH_1 = '/tmp/file1.txt';
const FILE_PATH_2 = '/tmp/file2.txt';
const UNKNOWN_USER_CONTEXT_ID = 'unknown-user-context';

async function rejectedWith(promise: Promise<unknown>): Promise<unknown> {
  try {
    await promise;
  } catch (error) {
    return error;
  }
  assert.fail('Expected the command to reject');
}

describe('BrowserProcessor:setFileDialogBehavior', () => {
  let browsingContextStorage: sinon.SinonStubbedInstance<BrowsingContextStorage>;
  let configStorage: ContextConfigStorage;
  let verifyUserContextIdList: sinon.SinonStub;
  let updateDefaultContext: sinon.SinonStub;
  let updateUserContext: sinon.SinonStub;
  let processor: BrowserProcessor;

  beforeEach(() => {
    browsingContextStorage = sinon.createStubInstance(BrowsingContextStorage);
    updateDefaultContext = sinon.stub().resolves();
    updateUserContext = sinon.stub().resolves();
    browsingContextStorage.getTopLevelContexts.returns([
      {
        id: TOP_LEVEL_CONTEXT_ID_1,
        userContext: 'default',
        updateFileDialogInterception: updateDefaultContext,
      } as unknown as BrowsingContextImpl,
      {
        id: TOP_LEVEL_CONTEXT_ID_2,
        userContext: USER_CONTEXT_ID,
        updateFileDialogInterception: updateUserContext,
      } as unknown as BrowsingContextImpl,
    ]);
    verifyUserContextIdList = sinon.stub().callsFake((ids: string[]) => {
      for (const id of ids) {
        if (id !== 'default' && id !== USER_CONTEXT_ID) {
          return Promise.reject(
            new NoSuchUserContextException(`No such user context ${id}`),
          );
        }
      }
      return Promise.resolve(new Set(ids));
    });
    const userContextStorage = {
      verifyUserContextIdList,
    } as unknown as UserContextStorage;
    configStorage = new ContextConfigStorage(
      browsingContextStorage,
      userContextStorage,
    );
    processor = new BrowserProcessor(
      {} as unknown as CdpClient,
      browsingContextStorage,
      configStorage,
      userContextStorage,
    );
  });

  it('configures accept, dismiss, and null reset globally across all top-level contexts', async () => {
    const result = await processor.setFileDialogBehavior({
      fileDialogBehavior: {
        type: 'accept',
        paths: [FILE_PATH_1, FILE_PATH_2],
      },
    });

    assert.deepEqual(result, {});
    assert.deepEqual(configStorage.getGlobalConfig().fileDialogBehavior, {
      type: 'accept',
      paths: [FILE_PATH_1, FILE_PATH_2],
    });
    sinon.assert.calledOnce(updateDefaultContext);
    sinon.assert.calledOnce(updateUserContext);

    await processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'dismiss'},
    });
    assert.deepEqual(configStorage.getGlobalConfig().fileDialogBehavior, {
      type: 'dismiss',
    });
    sinon.assert.calledTwice(updateDefaultContext);
    sinon.assert.calledTwice(updateUserContext);

    await processor.setFileDialogBehavior({
      fileDialogBehavior: null,
    });
    assert.isUndefined(configStorage.getGlobalConfig().fileDialogBehavior);
    sinon.assert.calledThrice(updateDefaultContext);
    sinon.assert.calledThrice(updateUserContext);
  });

  it('configures and resets behavior per user context', async () => {
    await processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'accept', paths: [FILE_PATH_1]},
    });
    updateDefaultContext.resetHistory();
    updateUserContext.resetHistory();

    await processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'accept', paths: [FILE_PATH_2]},
      userContexts: [USER_CONTEXT_ID],
    });

    assert.deepEqual(
      configStorage.getActiveConfig(TOP_LEVEL_CONTEXT_ID_1, 'default')
        .fileDialogBehavior,
      {type: 'accept', paths: [FILE_PATH_1]},
    );
    assert.deepEqual(
      configStorage.getActiveConfig(TOP_LEVEL_CONTEXT_ID_2, USER_CONTEXT_ID)
        .fileDialogBehavior,
      {type: 'accept', paths: [FILE_PATH_2]},
    );
    sinon.assert.notCalled(updateDefaultContext);
    sinon.assert.calledOnce(updateUserContext);

    await processor.setFileDialogBehavior({
      fileDialogBehavior: null,
      userContexts: [USER_CONTEXT_ID],
    });

    // Resetting the user context falls back to the global config.
    assert.deepEqual(
      configStorage.getActiveConfig(TOP_LEVEL_CONTEXT_ID_2, USER_CONTEXT_ID)
        .fileDialogBehavior,
      {type: 'accept', paths: [FILE_PATH_1]},
    );
    sinon.assert.notCalled(updateDefaultContext);
    sinon.assert.calledTwice(updateUserContext);
  });

  it('rejects unknown user contexts without updating config', async () => {
    const error = await rejectedWith(
      processor.setFileDialogBehavior({
        fileDialogBehavior: {type: 'dismiss'},
        userContexts: [UNKNOWN_USER_CONTEXT_ID],
      }),
    );

    assert.instanceOf(error, NoSuchUserContextException);
    assert.isUndefined(configStorage.getGlobalConfig().fileDialogBehavior);
    sinon.assert.notCalled(updateDefaultContext);
    sinon.assert.notCalled(updateUserContext);
  });

  it('rolls back global config when updating interception fails', async () => {
    await processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'accept', paths: [FILE_PATH_1]},
    });
    updateDefaultContext.resetHistory();
    updateUserContext.resetHistory();

    const unsupportedError = new UnsupportedOperationException(
      'Setting file dialog behavior is not supported',
    );
    updateUserContext.onFirstCall().rejects(unsupportedError);

    const error = await rejectedWith(
      processor.setFileDialogBehavior({
        fileDialogBehavior: {type: 'dismiss'},
      }),
    );

    assert.strictEqual(error, unsupportedError);
    assert.deepEqual(configStorage.getGlobalConfig().fileDialogBehavior, {
      type: 'accept',
      paths: [FILE_PATH_1],
    });
    sinon.assert.calledTwice(updateDefaultContext);
    sinon.assert.calledTwice(updateUserContext);
  });

  it('rolls back user context override without shadowing global config on failure', async () => {
    await processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'accept', paths: [FILE_PATH_1]},
    });
    updateUserContext.resetHistory();

    const cdpError = new Error('CDP failed');
    updateUserContext.onFirstCall().rejects(cdpError);

    const error = await rejectedWith(
      processor.setFileDialogBehavior({
        fileDialogBehavior: {type: 'dismiss'},
        userContexts: [USER_CONTEXT_ID],
      }),
    );

    assert.strictEqual(error, cdpError);
    assert.deepEqual(
      configStorage.getActiveConfig(TOP_LEVEL_CONTEXT_ID_2, USER_CONTEXT_ID)
        .fileDialogBehavior,
      {type: 'accept', paths: [FILE_PATH_1]},
    );
    // Clearing global config also clears the user context's active behavior,
    // proving the rolled-back override did not shadow global config.
    await configStorage.updateConfig({fileDialogBehavior: null});
    assert.isUndefined(
      configStorage.getActiveConfig(TOP_LEVEL_CONTEXT_ID_2, USER_CONTEXT_ID)
        .fileDialogBehavior,
    );
    sinon.assert.calledTwice(updateUserContext);
  });

  it('serializes pipelined calls so a failing rollback does not overwrite a newer call', async () => {
    let enteredFirst!: () => void;
    const firstEntered = new Promise<void>((resolve) => {
      enteredFirst = resolve;
    });
    let rejectFirst!: (err: Error) => void;
    updateUserContext.onFirstCall().callsFake(async () => {
      enteredFirst();
      await new Promise<void>((_resolve, reject) => {
        rejectFirst = reject;
      });
    });

    const firstCall = processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'dismiss'},
    });
    const secondCall = processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'accept', paths: [FILE_PATH_2]},
    });

    await firstEntered;
    const firstError = new Error('CDP failed');
    rejectFirst(firstError);

    assert.strictEqual(await rejectedWith(firstCall), firstError);
    assert.deepEqual(await secondCall, {});
    assert.deepEqual(configStorage.getGlobalConfig().fileDialogBehavior, {
      type: 'accept',
      paths: [FILE_PATH_2],
    });
  });

  it('re-syncs top-level contexts opened mid-command when rolling back', async () => {
    const updateMidCommandTab = sinon.stub().resolves();
    const midCommandTab = {
      id: 'context-3',
      userContext: 'default',
      updateFileDialogInterception: updateMidCommandTab,
    } as unknown as BrowsingContextImpl;

    let enteredUpdate!: () => void;
    const updateEntered = new Promise<void>((resolve) => {
      enteredUpdate = resolve;
    });
    let rejectUpdate!: (err: Error) => void;
    updateUserContext.onFirstCall().callsFake(async () => {
      enteredUpdate();
      await new Promise<void>((_resolve, reject) => {
        rejectUpdate = reject;
      });
    });

    const pendingCall = processor.setFileDialogBehavior({
      fileDialogBehavior: {type: 'accept', paths: [FILE_PATH_1]},
    });

    await updateEntered;
    browsingContextStorage.getTopLevelContexts.returns([
      ...browsingContextStorage.getTopLevelContexts(),
      midCommandTab,
    ]);
    const cdpError = new Error('CDP failed');
    rejectUpdate(cdpError);

    assert.strictEqual(await rejectedWith(pendingCall), cdpError);
    assert.isUndefined(configStorage.getGlobalConfig().fileDialogBehavior);
    sinon.assert.calledOnce(updateMidCommandTab);
  });
});
