// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Protocol} from 'devtools-protocol';

import {
  type BrowsingContext,
  ChromiumBidi,
  type EmptyResult,
  type GoogWebmcp,
  InvalidArgumentException,
  NoSuchFrameException,
  type Script,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import {CdpErrorConstants} from '../../../utils/cdpErrorConstants.js';
import {LogType, type LoggerFn} from '../../../utils/log.js';
import type {Result} from '../../../utils/result.js';
import type {CdpTarget} from '../cdp/CdpTarget.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import {
  type BrowsingContextStorage,
  BrowsingContextStorageEvents,
} from '../context/BrowsingContextStorage.js';
import type {EventManager} from '../session/EventManager.js';

/** CDP error messages of the `WebMCP` domain. */
const enum WebMcpCdpError {
  // keep-sorted start
  FrameNotInTarget = 'FrameId does not belong to current target',
  InvalidInvocationId = 'Invalid invocation id',
  InvalidToolId = 'Invalid toolId',
  NoFrame = 'No frame for given id found',
  NoPendingExecution = 'No pending execution for invocation id',
  ToolNotFound = 'Tool not found',
  // keep-sorted end
}

const INVOCATION_STATUS: Readonly<
  Record<Protocol.WebMCP.InvocationStatus, GoogWebmcp.InvocationStatus>
> = {
  Canceled: 'canceled',
  Completed: 'completed',
  Error: 'error',
};

/**
 * Implements the `goog:webmcp` module on top of the CDP `WebMCP` domain.
 *
 * The processor keeps the tools that the frame targets report, so that
 * `goog:webmcp.getTools` can return the current tools without the
 * `WebMCP.enable` replay that CDP uses. The CDP `WebMCP` domain is enabled on a
 * frame target the first time a client subscribes to `goog:webmcp`, or runs a
 * `goog:webmcp` command for it.
 *
 * Known limitation: `WebMCP.enable` replays only the tools of the root frame of
 * a target. Tools that a same-process iframe registered before then are
 * missing.
 */
export class WebMcpProcessor {
  readonly #browsingContextStorage: BrowsingContextStorage;
  readonly #eventManager: EventManager;
  readonly #logger: LoggerFn | undefined;

  /** The registered tools, in registration order. */
  readonly #tools = new Map<GoogWebmcp.ToolId, GoogWebmcp.ToolInfo>();
  /** The browsing context of each pending invocation. */
  readonly #invocations = new Map<
    GoogWebmcp.InvocationId,
    BrowsingContext.BrowsingContext
  >();

  constructor(
    browsingContextStorage: BrowsingContextStorage,
    eventManager: EventManager,
    logger?: LoggerFn,
  ) {
    this.#browsingContextStorage = browsingContextStorage;
    this.#eventManager = eventManager;
    this.#logger = logger;
    // The storage deletes a context after it is destroyed, e.g. when its tab
    // closes or its iframe is removed.
    browsingContextStorage.on(
      BrowsingContextStorageEvents.Deleted,
      ({browsingContextId}) => {
        this.#forgetContext(browsingContextId);
      },
    );
  }

  onCdpTargetCreated(cdpTarget: CdpTarget): void {
    const cdpClient = cdpTarget.cdpClient;
    cdpClient.on('WebMCP.toolsAdded', (params) => {
      this.#onToolsAdded(cdpTarget, params);
    });
    cdpClient.on('WebMCP.toolsRemoved', (params) => {
      this.#onToolsRemoved(params);
    });
    cdpClient.on('WebMCP.toolInvoked', (params) => {
      this.#onToolInvoked(params);
    });
    cdpClient.on('WebMCP.toolResponded', (params) => {
      this.#onToolResponded(cdpTarget, params);
    });
    // The tools of a document go away with it. CDP does not report them as
    // removed, and neither does this module.
    cdpClient.on('Page.frameNavigated', (params) => {
      this.#forgetToolsOfContext(params.frame.id);
    });
  }

  async getTools(
    params: GoogWebmcp.GetToolsParameters,
  ): Promise<GoogWebmcp.GetToolsResult> {
    // `getContext` throws `no such frame` for a browsing context that the
    // mapper does not know, including one that was closed or detached. The
    // same holds for the other commands.
    const contexts = this.#getTreeInOrder(
      this.#browsingContextStorage.getContext(params.context),
    );

    const cdpTargets = new Set(contexts.map((context) => context.cdpTarget));
    await Promise.all(
      [...cdpTargets].map((cdpTarget) => this.#enableWebMcp(cdpTarget)),
    );

    // `#tools` is in registration order, so is each list.
    const toolsByContext = new Map<
      BrowsingContext.BrowsingContext,
      GoogWebmcp.ToolInfo[]
    >();
    for (const tool of this.#tools.values()) {
      getOrInsert(toolsByContext, tool.context).push(tool);
    }
    return {
      tools: contexts.flatMap(
        (context) => toolsByContext.get(context.id) ?? [],
      ),
    };
  }

  async invokeTool(
    params: GoogWebmcp.InvokeToolParameters,
  ): Promise<GoogWebmcp.InvokeToolResult> {
    const context = this.#browsingContextStorage.getContext(params.context);
    // Throws `unsupported operation` if the browser has no CDP `WebMCP` domain,
    // `no such frame` if the target went away, and lets a later command retry.
    await this.#enableWebMcp(context.cdpTarget);

    let invocationId: string;
    try {
      ({invocationId} = await context.cdpTarget.cdpClient.sendCommand(
        'WebMCP.invokeTool',
        {
          frameId: context.id,
          toolId: params.tool,
          input: params.input,
        },
      ));
    } catch (error) {
      throw this.#toBidiError(error, context.cdpTarget, params.context, {
        tool: params.tool,
      });
    }
    // `#onToolInvoked` records the invocation's browsing context: the domain
    // is enabled, and Blink may report the invocation, and even its result,
    // before this response.
    return {invocation: invocationId};
  }

  async cancelInvocation(
    params: GoogWebmcp.CancelInvocationParameters,
  ): Promise<EmptyResult> {
    const context = this.#browsingContextStorage.getContext(params.context);
    // `WebMCP.cancelInvocation` looks the invocation up in every frame of the
    // target, so don't let a context cancel another frame's invocation.
    const invocationContext = this.#invocations.get(params.invocation);
    if (invocationContext !== undefined && invocationContext !== context.id) {
      throw new InvalidArgumentException(
        `Invocation '${params.invocation}' not found in context ${params.context}`,
      );
    }
    // `WebMCP.cancelInvocation` does not need the domain to be enabled. An
    // invocation that this session started was started after `WebMCP.enable`
    // anyway.
    try {
      await context.cdpTarget.cdpClient.sendCommand('WebMCP.cancelInvocation', {
        invocationId: params.invocation,
      });
    } catch (error) {
      throw this.#toBidiError(error, context.cdpTarget, params.context, {
        invocation: params.invocation,
      });
    }
    return {};
  }

  /**
   * Enables the CDP `WebMCP` domain on `cdpTarget`.
   *
   * `WebMCP.enable` only fails with "method not found" if the browser has no
   * CDP `WebMCP` domain, e.g. an older browser. It succeeds when the WebMCP
   * feature is disabled: the frames then have no tools. It does not depend on
   * the `tools` permissions policy either.
   */
  async #enableWebMcp(cdpTarget: CdpTarget): Promise<void> {
    try {
      await cdpTarget.enableWebMcp();
    } catch (error) {
      throw this.#toBidiError(error, cdpTarget, cdpTarget.id, {});
    }
  }

  #toBidiError(
    error: unknown,
    cdpTarget: CdpTarget,
    context: BrowsingContext.BrowsingContext,
    subject: {tool?: string; invocation?: string},
  ): unknown {
    const cdpError = error as {code?: number; message?: string} | undefined;
    if (cdpError?.code === CdpErrorConstants.METHOD_NOT_FOUND) {
      return new UnsupportedOperationException(
        'WebMCP is not supported by this browser',
      );
    }
    if (cdpTarget.cdpClient.isCloseError(error)) {
      // The target went away while the command ran.
      return new NoSuchFrameException(`Context ${context} not found`);
    }
    if (cdpError?.code !== CdpErrorConstants.INVALID_PARAMS) {
      return error;
    }
    switch (cdpError.message) {
      case WebMcpCdpError.FrameNotInTarget:
      case WebMcpCdpError.NoFrame:
        return new NoSuchFrameException(`Context ${context} not found`);
      case WebMcpCdpError.InvalidToolId:
      case WebMcpCdpError.ToolNotFound:
        return new InvalidArgumentException(
          `Tool '${subject.tool}' not found in context ${context}`,
        );
      case WebMcpCdpError.InvalidInvocationId:
      case WebMcpCdpError.NoPendingExecution:
        return new InvalidArgumentException(
          `Invocation '${subject.invocation}' not found in context ${context}`,
        );
      default:
        return new InvalidArgumentException(
          cdpError.message ?? 'Invalid argument',
        );
    }
  }

  #onToolsAdded(
    cdpTarget: CdpTarget,
    params: Protocol.WebMCP.ToolsAddedEvent,
  ): void {
    const toolsByContext = new Map<
      BrowsingContext.BrowsingContext,
      GoogWebmcp.ToolInfo[]
    >();
    for (const cdpTool of params.tools) {
      const tool = this.#toToolInfo(cdpTool);
      // Blink replays the tools that are already known when it enables the
      // domain again, e.g. in `InspectorWebMCPAgent::Restore()`. They were not
      // just added.
      const isKnown = this.#tools.has(tool.tool);
      this.#tools.set(tool.tool, tool);
      if (!isKnown) {
        getOrInsert(toolsByContext, tool.context).push(tool);
      }
    }

    // The tools that `WebMCP.enable` replays were registered before. Clients
    // get them with `goog:webmcp.getTools`.
    if (cdpTarget.isWebMcpReplaying) {
      return;
    }
    for (const [context, tools] of toolsByContext) {
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: ChromiumBidi.GoogWebmcp.EventNames.ToolsAdded,
          params: {
            context,
            tools: tools as [GoogWebmcp.ToolInfo, ...GoogWebmcp.ToolInfo[]],
          },
        },
        context,
      );
    }
  }

  #onToolsRemoved(params: Protocol.WebMCP.ToolsRemovedEvent): void {
    const toolsByContext = new Map<
      BrowsingContext.BrowsingContext,
      GoogWebmcp.RemovedToolInfo[]
    >();
    for (const cdpTool of params.tools) {
      this.#tools.delete(cdpTool.toolId);
      getOrInsert(toolsByContext, cdpTool.frameId).push({
        tool: cdpTool.toolId,
        name: cdpTool.name,
      });
    }
    for (const [context, tools] of toolsByContext) {
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: ChromiumBidi.GoogWebmcp.EventNames.ToolsRemoved,
          params: {
            context,
            tools: tools as [
              GoogWebmcp.RemovedToolInfo,
              ...GoogWebmcp.RemovedToolInfo[],
            ],
          },
        },
        context,
      );
    }
  }

  #onToolInvoked(params: Protocol.WebMCP.ToolInvokedEvent): void {
    // Remembered even if no event is emitted below, so that `toolResponded`
    // gets the right browsing context.
    this.#invocations.set(params.invocationId, params.frameId);
    // CDP leaves out the tool's ID or name only when the caller named a tool
    // that is not registered. Such an invocation fails right away, and only
    // its `toolResponded` event is emitted.
    if (params.toolId === undefined || params.toolName === undefined) {
      return;
    }
    const toolInvoked: GoogWebmcp.ToolInvokedParameters = {
      context: params.frameId,
      invocation: params.invocationId,
      tool: params.toolId,
      name: params.toolName,
      input: parseJsonOrRaw(params.input),
    };
    this.#eventManager.registerEvent(
      {
        type: 'event',
        method: ChromiumBidi.GoogWebmcp.EventNames.ToolInvoked,
        params: toolInvoked,
      },
      params.frameId,
    );
  }

  #onToolResponded(
    cdpTarget: CdpTarget,
    params: Protocol.WebMCP.ToolRespondedEvent,
  ): void {
    // CDP does not report the frame. Executions that this processor did not see
    // start, e.g. because the domain was enabled after, belong to the target,
    // whose ID is the ID of its top-level browsing context.
    const context: BrowsingContext.BrowsingContext =
      this.#invocations.get(params.invocationId) ?? cdpTarget.id;
    this.#invocations.delete(params.invocationId);

    const toolResponded: GoogWebmcp.ToolRespondedParameters = {
      context,
      invocation: params.invocationId,
      status: INVOCATION_STATUS[params.status],
    };
    // `output` is a JSON value (see `goog_webmcp.ToolResponded`). `null` and
    // `{}` are passed on as they are.
    if (params.output !== undefined) {
      toolResponded.output = params.output;
    }
    if (params.errorText !== undefined) {
      toolResponded.errorText = params.errorText;
    }

    const exception = params.exception;
    if (exception === undefined) {
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
          params: toolResponded,
        },
        context,
      );
      return;
    }

    // Serializing the exception takes CDP round trips. A promise event keeps
    // the order of the events.
    // A factory, so that the exception is only serialized if a session gets
    // the event: the domain stays enabled without subscribers.
    this.#eventManager.registerPromiseEvent(
      () =>
        this.#serializeException(context, exception).then(
          (remoteValue): Result<ChromiumBidi.Event> => {
            if (remoteValue === undefined) {
              toolResponded.errorText ??= exception.description;
            } else {
              toolResponded.exception = remoteValue;
            }
            return {
              kind: 'success',
              value: {
                type: 'event',
                method: ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
                params: toolResponded,
              },
            };
          },
          (error): Result<ChromiumBidi.Event> => ({kind: 'error', error}),
        ),
      context,
      ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
    );
  }

  /** Returns `undefined` if the exception cannot be serialized. */
  async #serializeException(
    contextId: BrowsingContext.BrowsingContext,
    exception: Protocol.Runtime.RemoteObject,
  ) {
    try {
      const context = this.#browsingContextStorage.getContext(contextId);
      const realm = await context.getOrCreateUserSandbox(undefined);
      return await realm.serializeCdpObject(exception, 'none');
    } catch (error) {
      this.#logger?.(LogType.debugError)?.(error);
      return undefined;
    }
  }

  #toToolInfo(cdpTool: Protocol.WebMCP.Tool): GoogWebmcp.ToolInfo {
    const tool: GoogWebmcp.ToolInfo = {
      tool: cdpTool.toolId,
      context: cdpTool.frameId,
      name: cdpTool.name,
      description: cdpTool.description,
    };
    if (cdpTool.inputSchema !== undefined) {
      tool.inputSchema = cdpTool.inputSchema;
    }
    if (cdpTool.outputSchema !== undefined) {
      tool.outputSchema = cdpTool.outputSchema;
    }
    if (cdpTool.annotations !== undefined) {
      tool.annotations = toAnnotations(cdpTool.annotations);
    }
    const stackTrace = getBidiStackTrace(cdpTool.stackTrace);
    if (stackTrace !== undefined) {
      tool.stackTrace = stackTrace;
    }
    return tool;
  }

  /**
   * Returns `context` and its descendants in tree order: each browsing context
   * comes before its children, which come in the order they were attached.
   */
  #getTreeInOrder(context: BrowsingContextImpl): BrowsingContextImpl[] {
    return [
      context,
      ...context.directChildren.flatMap((child) => this.#getTreeInOrder(child)),
    ];
  }

  #forgetToolsOfContext(contextId: BrowsingContext.BrowsingContext): void {
    for (const tool of this.#tools.values()) {
      if (tool.context === contextId) {
        this.#tools.delete(tool.tool);
      }
    }
  }

  /** Forgets the tools and the pending invocations of a deleted context. */
  #forgetContext(contextId: BrowsingContext.BrowsingContext): void {
    this.#forgetToolsOfContext(contextId);
    for (const [invocation, context] of this.#invocations) {
      if (context === contextId) {
        this.#invocations.delete(invocation);
      }
    }
  }
}

/**
 * Converts a CDP stack trace to a BiDi stack trace. The same as the private
 * helper of `LogManager`; the two can share one in `logHelper.ts`.
 */
function getBidiStackTrace(
  cdpStackTrace: Protocol.Runtime.StackTrace | undefined,
): Script.StackTrace | undefined {
  const callFrames = cdpStackTrace?.callFrames.map((callFrame) => ({
    columnNumber: callFrame.columnNumber,
    functionName: callFrame.functionName,
    lineNumber: callFrame.lineNumber,
    url: callFrame.url,
  }));
  return callFrames ? {callFrames} : undefined;
}

function toAnnotations(
  cdpAnnotations: Protocol.WebMCP.Annotation,
): GoogWebmcp.Annotations {
  const annotations: GoogWebmcp.Annotations = {};
  for (const key of [
    'readOnly',
    'untrustedContent',
    'consequential',
    'debugging',
    'autosubmit',
  ] as const) {
    const value = cdpAnnotations[key];
    if (value !== undefined) {
      annotations[key] = value;
    }
  }
  return annotations;
}

/** Returns the parsed JSON value, or `json` itself if it is not valid JSON. */
function parseJsonOrRaw(json: string): unknown {
  try {
    return JSON.parse(json);
  } catch {
    return json;
  }
}

function getOrInsert<K, V>(map: Map<K, V[]>, key: K): V[] {
  let values = map.get(key);
  if (values === undefined) {
    values = [];
    map.set(key, values);
  }
  return values;
}
