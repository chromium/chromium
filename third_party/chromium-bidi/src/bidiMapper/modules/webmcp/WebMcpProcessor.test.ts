// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {describe, it, beforeEach} from 'node:test';

import {assert} from 'chai';
import type {Protocol} from 'devtools-protocol';
import sinon from 'sinon';

import {
  ChromiumBidi,
  type GoogWebmcp,
  InvalidArgumentException,
  NoSuchFrameException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import {CdpErrorConstants} from '../../../utils/cdpErrorConstants.js';
import type {Result} from '../../../utils/result.js';
import type {CdpTarget} from '../cdp/CdpTarget.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import {
  BrowsingContextStorage,
  BrowsingContextStorageEvents,
} from '../context/BrowsingContextStorage.js';
import {EventManager} from '../session/EventManager.js';

import {WebMcpProcessor} from './WebMcpProcessor.js';

// keep-sorted start
const CHILD_CONTEXT = 'child-context';
const GRANDCHILD_CONTEXT = 'grandchild-context';
const INVOCATION_ID = 'invocation-id';
const OOPIF_CONTEXT = 'oopif-context';
const OTHER_CONTEXT = 'other-context';
const TOOL_ID_1 = 'tool-id-1';
const TOOL_ID_2 = 'tool-id-2';
const TOOL_ID_3 = 'tool-id-3';
const TOP_CONTEXT = 'top-context';
// keep-sorted end

type Handler = (params: unknown) => void;

/** A CDP client that records listeners, so that tests can emit CDP events. */
class FakeCdpClient {
  readonly sendCommand = sinon.stub().resolves({});
  isCloseError(error: unknown): boolean {
    return (error as Error | undefined)?.message === 'Target closed';
  }
  readonly #handlers = new Map<string, Handler[]>();

  on(event: string, handler: Handler): void {
    const handlers = this.#handlers.get(event) ?? [];
    handlers.push(handler);
    this.#handlers.set(event, handlers);
  }

  emit(event: string, params: unknown): void {
    for (const handler of this.#handlers.get(event) ?? []) {
      handler(params);
    }
  }
}

interface FakeCdpTarget {
  id: string;
  cdpClient: FakeCdpClient;
  isWebMcpReplaying: boolean;
  enableWebMcp: sinon.SinonStub;
}

function createCdpTarget(id: string): FakeCdpTarget {
  return {
    id,
    cdpClient: new FakeCdpClient(),
    isWebMcpReplaying: false,
    enableWebMcp: sinon.stub().resolves(),
  };
}

function cdpTool(
  toolId: string,
  frameId: string,
  overrides: Partial<Protocol.WebMCP.Tool> = {},
): Protocol.WebMCP.Tool {
  return {
    toolId,
    name: `name-${toolId}`,
    description: `description-${toolId}`,
    frameId,
    ...overrides,
  };
}

function toolInfo(toolId: string, context: string): GoogWebmcp.ToolInfo {
  return {
    tool: toolId,
    context,
    name: `name-${toolId}`,
    description: `description-${toolId}`,
  };
}

function cdpError(code: number, message: string) {
  return Object.assign(new Error(message), {code});
}

async function assertRejectsWith(
  promise: Promise<unknown>,
  errorType: new (message: string) => Error,
  message: string,
): Promise<void> {
  try {
    await promise;
  } catch (error) {
    assert.instanceOf(error, errorType);
    assert.strictEqual((error as Error).message, message);
    return;
  }
  assert.fail(`Expected ${errorType.name} to be thrown`);
}

describe('WebMcpProcessor', () => {
  let topTarget: FakeCdpTarget;
  let oopifTarget: FakeCdpTarget;
  let otherTarget: FakeCdpTarget;
  let contexts: Map<string, BrowsingContextImpl>;
  let browsingContextStorage: sinon.SinonStubbedInstance<BrowsingContextStorage>;
  let eventManager: sinon.SinonStubbedInstance<EventManager>;
  let serializeCdpObject: sinon.SinonStub;
  let processor: WebMcpProcessor;

  function createContext(
    id: string,
    cdpTarget: FakeCdpTarget,
    directChildren: BrowsingContextImpl[] = [],
  ): BrowsingContextImpl {
    const context = {
      id,
      cdpTarget: cdpTarget as unknown as CdpTarget,
      directChildren,
      getOrCreateUserSandbox: sinon.stub().resolves({serializeCdpObject}),
    } as unknown as BrowsingContextImpl;
    contexts.set(id, context);
    return context;
  }

  /** Deletes `id` from the storage, as when the context is destroyed. */
  function deleteContext(id: string): void {
    contexts.delete(id);
    for (const call of browsingContextStorage.on.getCalls()) {
      if (call.args[0] === BrowsingContextStorageEvents.Deleted) {
        (call.args[1] as (params: {browsingContextId: string}) => void)({
          browsingContextId: id,
        });
      }
    }
  }

  function emittedEvents(): unknown[] {
    return eventManager.registerEvent.getCalls().map((call) => call.args);
  }

  beforeEach(() => {
    topTarget = createCdpTarget(TOP_CONTEXT);
    oopifTarget = createCdpTarget(OOPIF_CONTEXT);
    otherTarget = createCdpTarget(OTHER_CONTEXT);
    serializeCdpObject = sinon.stub().resolves({type: 'error'});

    // A tab with a same-process iframe, which has an iframe of its own, and an
    // OOPIF; and another tab.
    contexts = new Map();
    const grandchild = createContext(GRANDCHILD_CONTEXT, topTarget);
    const child = createContext(CHILD_CONTEXT, topTarget, [grandchild]);
    const oopif = createContext(OOPIF_CONTEXT, oopifTarget);
    createContext(TOP_CONTEXT, topTarget, [child, oopif]);
    createContext(OTHER_CONTEXT, otherTarget);

    browsingContextStorage = sinon.createStubInstance(BrowsingContextStorage);
    browsingContextStorage.findContext.callsFake((id) => contexts.get(id));
    browsingContextStorage.getContext.callsFake((id) => {
      const context = contexts.get(id);
      if (context === undefined) {
        throw new NoSuchFrameException(`Context ${id} not found`);
      }
      return context;
    });
    browsingContextStorage.getAllContexts.callsFake(() => [
      ...contexts.values(),
    ]);
    eventManager = sinon.createStubInstance(EventManager);

    processor = new WebMcpProcessor(browsingContextStorage, eventManager);
    for (const target of [topTarget, oopifTarget, otherTarget]) {
      processor.onCdpTargetCreated(target as unknown as CdpTarget);
    }
  });

  describe('tools', () => {
    it('emits added tools per browsing context', () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [
          cdpTool(TOOL_ID_1, TOP_CONTEXT),
          cdpTool(TOOL_ID_2, CHILD_CONTEXT),
        ],
      });

      assert.deepEqual(emittedEvents(), [
        [
          {
            type: 'event',
            method: ChromiumBidi.GoogWebmcp.EventNames.ToolsAdded,
            params: {
              context: TOP_CONTEXT,
              tools: [toolInfo(TOOL_ID_1, TOP_CONTEXT)],
            },
          },
          TOP_CONTEXT,
        ],
        [
          {
            type: 'event',
            method: ChromiumBidi.GoogWebmcp.EventNames.ToolsAdded,
            params: {
              context: CHILD_CONTEXT,
              tools: [toolInfo(TOOL_ID_2, CHILD_CONTEXT)],
            },
          },
          CHILD_CONTEXT,
        ],
      ]);
    });

    it('does not emit tools that are already known as added', () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool(TOOL_ID_1, TOP_CONTEXT)],
      });
      eventManager.registerEvent.resetHistory();

      // E.g. Blink replays the tools when it enables the domain again.
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [
          cdpTool(TOOL_ID_1, TOP_CONTEXT),
          cdpTool(TOOL_ID_2, TOP_CONTEXT),
        ],
      });

      assert.deepEqual(emittedEvents(), [
        [
          {
            type: 'event',
            method: ChromiumBidi.GoogWebmcp.EventNames.ToolsAdded,
            params: {
              context: TOP_CONTEXT,
              tools: [toolInfo(TOOL_ID_2, TOP_CONTEXT)],
            },
          },
          TOP_CONTEXT,
        ],
      ]);

      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool(TOOL_ID_2, TOP_CONTEXT)],
      });
      assert.lengthOf(emittedEvents(), 1);
    });

    it('converts the CDP tool to BiDi', async () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [
          cdpTool(TOOL_ID_1, CHILD_CONTEXT, {
            inputSchema: {type: 'object'},
            outputSchema: {type: 'string'},
            annotations: {readOnly: true, consequential: false},
            // Declarative tools are not supported yet, so the form is ignored.
            backendNodeId: 42,
            stackTrace: {
              callFrames: [
                {
                  functionName: 'register',
                  scriptId: '1',
                  url: 'https://example.com/script.js',
                  lineNumber: 1,
                  columnNumber: 2,
                },
              ],
            },
          }),
        ],
      });

      const {tools} = await processor.getTools({context: CHILD_CONTEXT});

      assert.deepEqual(tools, [
        {
          ...toolInfo(TOOL_ID_1, CHILD_CONTEXT),
          inputSchema: {type: 'object'},
          outputSchema: {type: 'string'},
          annotations: {readOnly: true, consequential: false},
          stackTrace: {
            callFrames: [
              {
                functionName: 'register',
                url: 'https://example.com/script.js',
                lineNumber: 1,
                columnNumber: 2,
              },
            ],
          },
        },
      ]);
    });

    it('caches the tools that `WebMCP.enable` replays without events', async () => {
      topTarget.enableWebMcp.callsFake(() => {
        topTarget.isWebMcpReplaying = true;
        topTarget.cdpClient.emit('WebMCP.toolsAdded', {
          tools: [cdpTool(TOOL_ID_1, TOP_CONTEXT)],
        });
        topTarget.isWebMcpReplaying = false;
        return Promise.resolve();
      });

      const {tools} = await processor.getTools({context: TOP_CONTEXT});

      assert.deepEqual(tools, [toolInfo(TOOL_ID_1, TOP_CONTEXT)]);
      sinon.assert.notCalled(eventManager.registerEvent);
    });

    it('returns the tools of the context and its descendants', async () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool(TOOL_ID_1, CHILD_CONTEXT)],
      });
      oopifTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool(TOOL_ID_2, OOPIF_CONTEXT)],
      });
      otherTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool('other-tool', OTHER_CONTEXT)],
      });

      assert.deepEqual(
        (await processor.getTools({context: TOP_CONTEXT})).tools,
        [
          toolInfo(TOOL_ID_1, CHILD_CONTEXT),
          toolInfo(TOOL_ID_2, OOPIF_CONTEXT),
        ],
      );
      assert.deepEqual(
        (await processor.getTools({context: CHILD_CONTEXT})).tools,
        [toolInfo(TOOL_ID_1, CHILD_CONTEXT)],
      );
      assert.deepEqual(
        (await processor.getTools({context: OTHER_CONTEXT})).tools,
        [toolInfo('other-tool', OTHER_CONTEXT)],
      );
    });

    it('returns the tools in tree order, then in registration order', async () => {
      oopifTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool('oopif-tool', OOPIF_CONTEXT)],
      });
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [
          cdpTool('grandchild-tool', GRANDCHILD_CONTEXT),
          cdpTool(TOOL_ID_2, TOP_CONTEXT),
          cdpTool('child-tool', CHILD_CONTEXT),
        ],
      });
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool(TOOL_ID_1, TOP_CONTEXT)],
      });

      assert.deepEqual(
        (await processor.getTools({context: TOP_CONTEXT})).tools,
        [
          toolInfo(TOOL_ID_2, TOP_CONTEXT),
          toolInfo(TOOL_ID_1, TOP_CONTEXT),
          toolInfo('child-tool', CHILD_CONTEXT),
          toolInfo('grandchild-tool', GRANDCHILD_CONTEXT),
          toolInfo('oopif-tool', OOPIF_CONTEXT),
        ],
      );
    });

    it('enables WebMCP on the targets of the requested contexts', async () => {
      await processor.getTools({context: TOP_CONTEXT});

      sinon.assert.calledOnce(topTarget.enableWebMcp);
      sinon.assert.calledOnce(oopifTarget.enableWebMcp);
      sinon.assert.notCalled(otherTarget.enableWebMcp);
    });

    it('fails with `unsupported operation` without the CDP domain', async () => {
      topTarget.enableWebMcp.rejects(
        cdpError(
          CdpErrorConstants.METHOD_NOT_FOUND,
          "'WebMCP.enable' wasn't found",
        ),
      );

      await assertRejectsWith(
        processor.getTools({context: TOP_CONTEXT}),
        UnsupportedOperationException,
        'WebMCP is not supported by this browser',
      );
    });

    it('fails with `no such frame` if the target closes', async () => {
      oopifTarget.enableWebMcp.rejects(new Error('Target closed'));

      await assertRejectsWith(
        processor.getTools({context: TOP_CONTEXT}),
        NoSuchFrameException,
        `Context ${OOPIF_CONTEXT} not found`,
      );
    });

    it('fails with `no such frame` for an unknown context', async () => {
      await assertRejectsWith(
        processor.getTools({context: 'unknown'}),
        NoSuchFrameException,
        'Context unknown not found',
      );
    });

    it('emits removed tools and forgets them', async () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [cdpTool(TOOL_ID_1, TOP_CONTEXT)],
      });
      eventManager.registerEvent.resetHistory();

      topTarget.cdpClient.emit('WebMCP.toolsRemoved', {
        tools: [
          {toolId: TOOL_ID_1, name: `name-${TOOL_ID_1}`, frameId: TOP_CONTEXT},
        ],
      });

      assert.deepEqual(emittedEvents(), [
        [
          {
            type: 'event',
            method: ChromiumBidi.GoogWebmcp.EventNames.ToolsRemoved,
            params: {
              context: TOP_CONTEXT,
              tools: [{tool: TOOL_ID_1, name: `name-${TOOL_ID_1}`}],
            },
          },
          TOP_CONTEXT,
        ],
      ]);
      assert.isEmpty((await processor.getTools({context: TOP_CONTEXT})).tools);
    });

    it('forgets the tools of a document when the frame navigates', async () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [
          cdpTool(TOOL_ID_1, TOP_CONTEXT),
          cdpTool(TOOL_ID_2, CHILD_CONTEXT),
        ],
      });
      eventManager.registerEvent.resetHistory();

      topTarget.cdpClient.emit('Page.frameNavigated', {
        frame: {id: TOP_CONTEXT},
        type: 'Navigation',
      });
      assert.deepEqual(
        (await processor.getTools({context: TOP_CONTEXT})).tools,
        [toolInfo(TOOL_ID_2, CHILD_CONTEXT)],
      );
      // CDP does not report the tools as removed, and neither does BiDi.
      sinon.assert.notCalled(eventManager.registerEvent);
    });

    it('forgets the tools of a deleted context', async () => {
      topTarget.cdpClient.emit('WebMCP.toolsAdded', {
        tools: [
          cdpTool(TOOL_ID_1, TOP_CONTEXT),
          cdpTool(TOOL_ID_2, CHILD_CONTEXT),
        ],
      });
      eventManager.registerEvent.resetHistory();

      // The fake parent still lists the child, so only the forgotten tools
      // keep it out of the result.
      deleteContext(CHILD_CONTEXT);

      assert.deepEqual(
        (await processor.getTools({context: TOP_CONTEXT})).tools,
        [toolInfo(TOOL_ID_1, TOP_CONTEXT)],
      );
      sinon.assert.notCalled(eventManager.registerEvent);
    });
  });

  describe('invokeTool', () => {
    it('invokes the tool in the target of the context', async () => {
      oopifTarget.cdpClient.sendCommand
        .withArgs('WebMCP.invokeTool')
        .resolves({invocationId: INVOCATION_ID});

      const result = await processor.invokeTool({
        context: OOPIF_CONTEXT,
        tool: TOOL_ID_1,
        input: {query: 'value'},
      });

      assert.deepEqual(result, {invocation: INVOCATION_ID});
      sinon.assert.calledOnce(oopifTarget.enableWebMcp);
      sinon.assert.calledOnceWithExactly(
        oopifTarget.cdpClient.sendCommand,
        'WebMCP.invokeTool',
        {frameId: OOPIF_CONTEXT, toolId: TOOL_ID_1, input: {query: 'value'}},
      );
    });

    it('does not remember an invocation that already responded', async () => {
      // Blink may report the invocation and its result before the response.
      topTarget.cdpClient.sendCommand
        .withArgs('WebMCP.invokeTool')
        .callsFake(() => {
          topTarget.cdpClient.emit('WebMCP.toolInvoked', {
            frameId: CHILD_CONTEXT,
            invocationId: INVOCATION_ID,
            input: '{}',
            toolName: `name-${TOOL_ID_1}`,
            toolId: TOOL_ID_1,
          });
          topTarget.cdpClient.emit('WebMCP.toolResponded', {
            invocationId: INVOCATION_ID,
            status: 'Completed',
          });
          return Promise.resolve({invocationId: INVOCATION_ID});
        });
      await processor.invokeTool({
        context: CHILD_CONTEXT,
        tool: TOOL_ID_1,
        input: {},
      });
      eventManager.registerEvent.resetHistory();

      // Another response for the invocation would belong to the target, if
      // the invocation were still remembered for the child.
      topTarget.cdpClient.emit('WebMCP.toolResponded', {
        invocationId: INVOCATION_ID,
        status: 'Completed',
      });
      const [[, context]] = emittedEvents() as [[ChromiumBidi.Event, string]];
      assert.strictEqual(context, TOP_CONTEXT);
    });

    for (const message of ['Tool not found', 'Invalid toolId']) {
      it(`fails with \`invalid argument\` for CDP error '${message}'`, async () => {
        topTarget.cdpClient.sendCommand.rejects(
          cdpError(CdpErrorConstants.INVALID_PARAMS, message),
        );

        await assertRejectsWith(
          processor.invokeTool({
            context: TOP_CONTEXT,
            tool: TOOL_ID_1,
            input: {},
          }),
          InvalidArgumentException,
          `Tool '${TOOL_ID_1}' not found in context ${TOP_CONTEXT}`,
        );
      });
    }

    it('fails with `no such frame` if CDP cannot find the frame', async () => {
      topTarget.cdpClient.sendCommand.rejects(
        cdpError(
          CdpErrorConstants.INVALID_PARAMS,
          'No frame for given id found',
        ),
      );

      await assertRejectsWith(
        processor.invokeTool({
          context: TOP_CONTEXT,
          tool: TOOL_ID_1,
          input: {},
        }),
        NoSuchFrameException,
        `Context ${TOP_CONTEXT} not found`,
      );
    });
  });

  describe('cancelInvocation', () => {
    it('cancels the invocation in the target of the context', async () => {
      const result = await processor.cancelInvocation({
        context: CHILD_CONTEXT,
        invocation: INVOCATION_ID,
      });

      assert.deepEqual(result, {});
      sinon.assert.calledOnceWithExactly(
        topTarget.cdpClient.sendCommand,
        'WebMCP.cancelInvocation',
        {invocationId: INVOCATION_ID},
      );
    });

    it('fails with `invalid argument` for an invocation of another context', async () => {
      topTarget.cdpClient.emit('WebMCP.toolInvoked', {
        frameId: CHILD_CONTEXT,
        invocationId: INVOCATION_ID,
        input: '{}',
        toolName: `name-${TOOL_ID_1}`,
        toolId: TOOL_ID_1,
      });

      await assertRejectsWith(
        processor.cancelInvocation({
          context: TOP_CONTEXT,
          invocation: INVOCATION_ID,
        }),
        InvalidArgumentException,
        `Invocation '${INVOCATION_ID}' not found in context ${TOP_CONTEXT}`,
      );
      sinon.assert.notCalled(topTarget.cdpClient.sendCommand);
    });

    it('fails with `invalid argument` for an unknown invocation', async () => {
      topTarget.cdpClient.sendCommand.rejects(
        cdpError(
          CdpErrorConstants.INVALID_PARAMS,
          'No pending execution for invocation id',
        ),
      );

      await assertRejectsWith(
        processor.cancelInvocation({
          context: TOP_CONTEXT,
          invocation: INVOCATION_ID,
        }),
        InvalidArgumentException,
        `Invocation '${INVOCATION_ID}' not found in context ${TOP_CONTEXT}`,
      );
    });
  });

  describe('invocation events', () => {
    it('emits `toolInvoked` with the parsed input', () => {
      topTarget.cdpClient.emit('WebMCP.toolInvoked', {
        frameId: CHILD_CONTEXT,
        invocationId: INVOCATION_ID,
        input: '{"query":"value"}',
        toolName: `name-${TOOL_ID_1}`,
        toolId: TOOL_ID_1,
      });

      assert.deepEqual(emittedEvents(), [
        [
          {
            type: 'event',
            method: ChromiumBidi.GoogWebmcp.EventNames.ToolInvoked,
            params: {
              context: CHILD_CONTEXT,
              invocation: INVOCATION_ID,
              tool: TOOL_ID_1,
              name: `name-${TOOL_ID_1}`,
              input: {query: 'value'},
            },
          },
          CHILD_CONTEXT,
        ],
      ]);
    });

    it('emits `toolInvoked` with the raw input if it is not JSON', () => {
      topTarget.cdpClient.emit('WebMCP.toolInvoked', {
        frameId: TOP_CONTEXT,
        invocationId: INVOCATION_ID,
        input: 'not json',
        toolName: `name-${TOOL_ID_1}`,
        toolId: TOOL_ID_1,
      });

      const [[event]] = emittedEvents() as [[ChromiumBidi.Event]];
      assert.deepEqual(event.params, {
        context: TOP_CONTEXT,
        invocation: INVOCATION_ID,
        tool: TOOL_ID_1,
        name: `name-${TOOL_ID_1}`,
        input: 'not json',
      });
    });

    for (const [description, unknownTool] of [
      ['by name', {toolName: 'unknown'}],
      ['by ID', {toolId: TOOL_ID_3}],
    ] as const) {
      it(`does not emit \`toolInvoked\` for an unknown tool invoked ${description}`, () => {
        topTarget.cdpClient.emit('WebMCP.toolInvoked', {
          frameId: CHILD_CONTEXT,
          invocationId: INVOCATION_ID,
          input: '{}',
          ...unknownTool,
        });
        sinon.assert.notCalled(eventManager.registerEvent);

        // The failure is still reported, for the context of the invocation.
        topTarget.cdpClient.emit('WebMCP.toolResponded', {
          invocationId: INVOCATION_ID,
          status: 'Error',
          errorText: 'Tool not found',
        });
        const [[event, context]] = emittedEvents() as [
          [ChromiumBidi.Event, string],
        ];
        assert.strictEqual(context, CHILD_CONTEXT);
        assert.strictEqual(
          event.method,
          ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
        );
      });
    }

    it('emits `toolResponded` for the context of the invocation', () => {
      topTarget.cdpClient.emit('WebMCP.toolInvoked', {
        frameId: CHILD_CONTEXT,
        invocationId: INVOCATION_ID,
        input: '{}',
        toolName: `name-${TOOL_ID_1}`,
        toolId: TOOL_ID_1,
      });
      eventManager.registerEvent.resetHistory();

      topTarget.cdpClient.emit('WebMCP.toolResponded', {
        invocationId: INVOCATION_ID,
        status: 'Completed',
        output: {result: 42},
      });

      assert.deepEqual(emittedEvents(), [
        [
          {
            type: 'event',
            method: ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
            params: {
              context: CHILD_CONTEXT,
              invocation: INVOCATION_ID,
              status: 'completed',
              output: {result: 42},
            },
          },
          CHILD_CONTEXT,
        ],
      ]);
    });

    for (const output of [null, {}, 'undefined']) {
      it(`passes on the output ${JSON.stringify(output)} as it is`, () => {
        topTarget.cdpClient.emit('WebMCP.toolResponded', {
          invocationId: INVOCATION_ID,
          status: 'Completed',
          output,
        });

        const [[event]] = emittedEvents() as [[ChromiumBidi.Event]];
        assert.deepEqual(event.params, {
          context: TOP_CONTEXT,
          invocation: INVOCATION_ID,
          status: 'completed',
          output,
        });
      });
    }

    it('forgets the invocations of a deleted context', () => {
      topTarget.cdpClient.emit('WebMCP.toolInvoked', {
        frameId: CHILD_CONTEXT,
        invocationId: INVOCATION_ID,
        input: '{}',
        toolName: `name-${TOOL_ID_1}`,
        toolId: TOOL_ID_1,
      });
      deleteContext(CHILD_CONTEXT);
      eventManager.registerEvent.resetHistory();

      topTarget.cdpClient.emit('WebMCP.toolResponded', {
        invocationId: INVOCATION_ID,
        status: 'Canceled',
      });

      // The invocation is no longer known, so it belongs to the target.
      const [[, context]] = emittedEvents() as [[ChromiumBidi.Event, string]];
      assert.strictEqual(context, TOP_CONTEXT);
    });

    it('attributes `toolResponded` of unknown invocations to the target', () => {
      oopifTarget.cdpClient.emit('WebMCP.toolResponded', {
        invocationId: INVOCATION_ID,
        status: 'Canceled',
      });

      const [[event, context]] = emittedEvents() as [
        [ChromiumBidi.Event, string],
      ];
      assert.strictEqual(context, OOPIF_CONTEXT);
      assert.deepEqual(event.params, {
        context: OOPIF_CONTEXT,
        invocation: INVOCATION_ID,
        status: 'canceled',
      });
    });

    it('serializes the exception of a failed invocation', async () => {
      const exception: Protocol.Runtime.RemoteObject = {
        type: 'object',
        subtype: 'error',
        description: 'Error: boom',
        objectId: 'object-id',
      };
      serializeCdpObject.resolves({type: 'error', handle: 'handle'});

      topTarget.cdpClient.emit('WebMCP.toolResponded', {
        invocationId: INVOCATION_ID,
        status: 'Error',
        errorText: 'OperationError',
        exception,
      });

      sinon.assert.notCalled(eventManager.registerEvent);
      sinon.assert.calledOnce(eventManager.registerPromiseEvent);
      const [eventFactory, context, eventName] =
        eventManager.registerPromiseEvent.firstCall.args;
      assert.strictEqual(context, TOP_CONTEXT);
      assert.strictEqual(
        eventName,
        ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
      );
      // Serialization waits until a session gets the event.
      sinon.assert.notCalled(serializeCdpObject);
      const result = await (
        eventFactory as () => Promise<Result<ChromiumBidi.Event>>
      )();
      assert.deepEqual(result, {
        kind: 'success',
        value: {
          type: 'event',
          method: ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
          params: {
            context: TOP_CONTEXT,
            invocation: INVOCATION_ID,
            status: 'error',
            errorText: 'OperationError',
            exception: {type: 'error', handle: 'handle'},
          },
        },
      });
      sinon.assert.calledOnceWithExactly(serializeCdpObject, exception, 'none');
    });

    it('falls back to the exception description if serialization fails', async () => {
      serializeCdpObject.rejects(new Error('Cannot find context'));

      topTarget.cdpClient.emit('WebMCP.toolResponded', {
        invocationId: INVOCATION_ID,
        status: 'Error',
        exception: {type: 'object', description: 'Error: boom'},
      });

      const [eventFactory] = eventManager.registerPromiseEvent.firstCall.args;
      const result = await (
        eventFactory as () => Promise<Result<ChromiumBidi.Event>>
      )();
      assert.deepEqual(result, {
        kind: 'success',
        value: {
          type: 'event',
          method: ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
          params: {
            context: TOP_CONTEXT,
            invocation: INVOCATION_ID,
            status: 'error',
            errorText: 'Error: boom',
          },
        },
      });
    });
  });
});
