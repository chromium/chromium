// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {APC_NODE_DEPTH_COST, ApcCrashPhase, NONCE_ATTR} from '//components/content_extraction/core/resources/page_content_constants.js';
import {AxRole, FormControlType, PageContentAnchorRel, PageContentAnnotatedRole, PageContentAriaAutocomplete, PageContentAttributeType, PageContentClickabilityReason, PageContentCssPosition, PageContentInteractionDisabledReason, PageContentMediaType, PageContentRedactionDecision, PageContentTableRowType, PageContentTextSize} from '//components/content_extraction/core/resources/page_content_types.js';
import type {PageContent, PageContentAttributes, PageContentFormControlData, PageContentFormData, PageContentFrameData, PageContentFrameInteractionInfo, PageContentGeometry, PageContentMediaData, PageContentNode, PageContentNodeInteractionInfo, PageContentPageInteractionInfo, PageContentRangeData, PageContentScrollerInfo, PageContentTableData, Point, Rect} from '//components/content_extraction/core/resources/page_content_types.js';

// TODO(crbug.com/504261632): Report metrics from here down to the native
// browser side so they can be uma-reported.

/**
 * Optional host-provided hooks for platform-specific runtime integrations
 * (e.g., iOS remote frame registration, persistent DOM node IDs, and Autofill
 * password tracking). Hooks must be own properties (e.g., on a plain object
 * literal); prototype methods are ignored and fall back to pure-DOM defaults.
 * `getNodeId` and `getOrCreateNodeId` share an ID table and must either both
 * be provided or both be omitted. Production embedders must supply
 * `hasBeenPassword` to match Blink's `HasBeenPasswordField()` redaction
 * behavior, since the pure-DOM default returns `false`.
 */
export interface AnnotatedPageContentDelegate {
  getRemoteFrameToken?: (frame: HTMLIFrameElement) => string;
  getLocalFrameId?: (contentWindow: Window) => string | undefined;
  getNodeId?: (node: Node) => number | null;
  getOrCreateNodeId?: (node: Node) => number | null;
  hasBeenPassword?: (input: HTMLInputElement) => boolean;
  isActionableOptimizationEnabled?: () => boolean;
  setCrashPhase?: (phase: ApcCrashPhase) => void;
}

interface DocumentNodeIdState {
  ids: WeakMap<Node, number>;
  nextId: number;
}

const hasOwnProperty = Object.prototype.hasOwnProperty;
const defaultDocumentNodeIds = new WeakMap<Document, DocumentNodeIdState>();
const defaultRemoteFrameTokens = new WeakMap<HTMLIFrameElement, string>();
let nextDefaultRemoteFrameToken = 1;

function getOrCreateDefaultDocumentNodeIdState(node: Node): DocumentNodeIdState|
    null {
  const ownerDoc = safeOwnerDocument(node);
  if (!ownerDoc) {
    return null;
  }
  let state = defaultDocumentNodeIds.get(ownerDoc);
  if (!state) {
    state = {ids: new WeakMap<Node, number>(), nextId: 1};
    defaultDocumentNodeIds.set(ownerDoc, state);
  }
  return state;
}

function defaultGetRemoteFrameToken(frame: HTMLIFrameElement): string {
  let token = defaultRemoteFrameTokens.get(frame);
  if (!token) {
    token = `frame-${nextDefaultRemoteFrameToken++}`;
    defaultRemoteFrameTokens.set(frame, token);
  }
  return token;
}

function defaultGetLocalFrameId(_contentWindow: Window): string|undefined {
  return undefined;
}

function defaultGetNodeId(node: Node): number|null {
  const ownerDoc = safeOwnerDocument(node);
  if (!ownerDoc) {
    return null;
  }
  return defaultDocumentNodeIds.get(ownerDoc)?.ids.get(node) ?? null;
}

function defaultGetOrCreateNodeId(node: Node): number|null {
  const state = getOrCreateDefaultDocumentNodeIdState(node);
  if (!state) {
    return null;
  }
  let id = state.ids.get(node);
  if (id === undefined) {
    id = state.nextId++;
    state.ids.set(node, id);
  }
  return id;
}

function defaultHasBeenPassword(_input: HTMLInputElement): boolean {
  return false;
}

function defaultIsActionableOptimizationEnabled(): boolean {
  return false;
}

function defaultSetCrashPhase(_phase: ApcCrashPhase): void {}

const DEFAULT_DELEGATE: Required<AnnotatedPageContentDelegate> = {
  getRemoteFrameToken: defaultGetRemoteFrameToken,
  getLocalFrameId: defaultGetLocalFrameId,
  getNodeId: defaultGetNodeId,
  getOrCreateNodeId: defaultGetOrCreateNodeId,
  hasBeenPassword: defaultHasBeenPassword,
  isActionableOptimizationEnabled: defaultIsActionableOptimizationEnabled,
  setCrashPhase: defaultSetCrashPhase,
};

let activeDelegate: Required<AnnotatedPageContentDelegate> = DEFAULT_DELEGATE;
let activePreserveRenderedWhitespace = true;

function getOwnDelegateHook<K extends keyof AnnotatedPageContentDelegate>(
    delegate: AnnotatedPageContentDelegate,
    key: K): AnnotatedPageContentDelegate[K]|undefined {
  if (!hasOwnProperty.call(delegate, key)) {
    return undefined;
  }
  const value = delegate[key];
  if (value !== undefined && typeof value !== 'function') {
    throw new TypeError(
        `AnnotatedPageContentDelegate.${String(key)} must be a function.`);
  }
  return value;
}

function resolveDelegate(delegate?: AnnotatedPageContentDelegate):
    Required<AnnotatedPageContentDelegate> {
  if (!delegate) {
    return DEFAULT_DELEGATE;
  }
  const remoteFrameTokenHook =
      getOwnDelegateHook(delegate, 'getRemoteFrameToken');
  const localFrameIdHook = getOwnDelegateHook(delegate, 'getLocalFrameId');
  const nodeIdHook = getOwnDelegateHook(delegate, 'getNodeId');
  const createNodeIdHook = getOwnDelegateHook(delegate, 'getOrCreateNodeId');
  const hasBeenPasswordHook = getOwnDelegateHook(delegate, 'hasBeenPassword');
  const actionableOptimizationHook =
      getOwnDelegateHook(delegate, 'isActionableOptimizationEnabled');
  const setCrashPhaseHook = getOwnDelegateHook(delegate, 'setCrashPhase');

  if (!!nodeIdHook !== !!createNodeIdHook) {
    throw new Error(
        'AnnotatedPageContentDelegate must provide both getNodeId and ' +
        'getOrCreateNodeId or neither.');
  }

  return {
    getRemoteFrameToken: remoteFrameTokenHook ?
        (frame: HTMLIFrameElement) =>
            remoteFrameTokenHook.call(delegate, frame) :
        defaultGetRemoteFrameToken,
    getLocalFrameId: localFrameIdHook ?
        (contentWindow: Window) =>
            localFrameIdHook.call(delegate, contentWindow) :
        defaultGetLocalFrameId,
    getNodeId: nodeIdHook ? (node: Node) => nodeIdHook.call(delegate, node) :
                            defaultGetNodeId,
    getOrCreateNodeId: createNodeIdHook ?
        (node: Node) => createNodeIdHook.call(delegate, node) :
        defaultGetOrCreateNodeId,
    hasBeenPassword: hasBeenPasswordHook ?
        (input: HTMLInputElement) => hasBeenPasswordHook.call(delegate, input) :
        defaultHasBeenPassword,
    isActionableOptimizationEnabled: actionableOptimizationHook ?
        () => actionableOptimizationHook.call(delegate) :
        defaultIsActionableOptimizationEnabled,
    setCrashPhase: setCrashPhaseHook ?
        (phase: ApcCrashPhase) => setCrashPhaseHook.call(delegate, phase) :
        defaultSetCrashPhase,
  };
}

function getRemoteFrameToken(frame: HTMLIFrameElement): string {
  return activeDelegate.getRemoteFrameToken(frame);
}

function getLocalFrameId(contentWindow: Window): string|undefined {
  return activeDelegate.getLocalFrameId(contentWindow);
}

function getNodeId(node: Node): number|null {
  return activeDelegate.getNodeId(node);
}

function getOrCreateNodeId(node: Node): number|null {
  return activeDelegate.getOrCreateNodeId(node);
}

function hasBeenPassword(input: HTMLInputElement): boolean {
  return activeDelegate.hasBeenPassword(input);
}

function isPageContextActionableOptimizationEnabled(): boolean {
  return activeDelegate.isActionableOptimizationEnabled();
}

function setCrashPhase(phase: ApcCrashPhase): void {
  activeDelegate.setCrashPhase(phase);
}

// If a corresponding Blink APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(ExtractAnnotatedPageContent)

// Set of DOM Node IDs that are considered interactive (focused, selection
// start/end). These nodes should be included in the APC tree even if they are
// generic containers.
type InteractiveNodeIds = Set<number>;

// Interface for elements that have a 'disabled' property.
interface HtmlElementWithDisabled extends HTMLElement {
  disabled: boolean;
}

// Safe getters for prototype properties to prevent DOM stomping/clobbering.
// DOM stomping is specifically a problem for node types that are
// `LegacyOverrideBuiltIns`, which implicates `HTMLFormElement` and (in
// WebKit's isolated world on iOS <= 26) `Document`.
// Errors would occur when a form element has, e.g., `<input name="nodeType">`,
// or when a page has `<img name="head">` or `<iframe name="title">`.
// We hold onto the actual node prototype functions to prevent this edge case,
// i.e., we call these getters in `safeX` methods instead of `element.nodeType`.
const nodeTypeGetter =
    Object.getOwnPropertyDescriptor(Node.prototype, 'nodeType')?.get;
const ownerDocumentGetter =
    Object.getOwnPropertyDescriptor(Node.prototype, 'ownerDocument')?.get;
const parentElementGetter =
    Object.getOwnPropertyDescriptor(Node.prototype, 'parentElement')?.get;
const tagNameGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'tagName')?.get;
const isContentEditableGetter =
    Object.getOwnPropertyDescriptor(HTMLElement.prototype, 'isContentEditable')
        ?.get;
const tabIndexGetter =
    Object.getOwnPropertyDescriptor(HTMLElement.prototype, 'tabIndex')?.get;
const shadowRootGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'shadowRoot')?.get;
const ariaLabelledByElementsGetter =
    Object
        .getOwnPropertyDescriptor(Element.prototype, 'ariaLabelledByElements')
        ?.get;
const tableCaptionGetter =
    Object.getOwnPropertyDescriptor(HTMLTableElement.prototype, 'caption')?.get;

const textContentGetter =
    Object.getOwnPropertyDescriptor(Node.prototype, 'textContent')?.get;
const getRootNodeMethod = Node.prototype.getRootNode;

const getBoundingClientRectMethod = Element.prototype.getBoundingClientRect;
const getClientRectsMethod = Element.prototype.getClientRects;
const createRangeMethod = Document.prototype.createRange;
// Cache `Document.prototype` getters and methods to avoid WebKit's legacy
// named-property overrides (iOS <= 26 isolated world) where elements such as
// `<img name="body">` or `<iframe name="title">` shadow built-in `Document`
// properties. Invoke via `.call(doc)` unconditionally without probing the
// instance first.
const documentHeadGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'head')?.get;
const documentBodyGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'body')?.get;
const documentTitleGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'title')?.get;
const documentUrlGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'URL')?.get;
const documentDefaultViewGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'defaultView')?.get;
const documentElementGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'documentElement')?.get;
const documentCompatModeGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'compatMode')?.get;
const documentActiveElementGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'activeElement')?.get;
const documentFullscreenElementGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'fullscreenElement')
        ?.get;
const documentWebkitFullscreenElementGetter =
    Object
        .getOwnPropertyDescriptor(Document.prototype, 'webkitFullscreenElement')
        ?.get;
const documentQuerySelectorMethod = Document.prototype.querySelector;
const documentQuerySelectorAllMethod = Document.prototype.querySelectorAll;
const documentCreateTreeWalkerMethod = Document.prototype.createTreeWalker;
const documentGetSelectionMethod = Document.prototype.getSelection;
const documentElementsFromPointMethod = Document.prototype.elementsFromPoint;
const documentGetElementByIdMethod = Document.prototype.getElementById;

const clientHeightGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'clientHeight')?.get;
const clientWidthGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'clientWidth')?.get;
const scrollHeightGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'scrollHeight')?.get;
const scrollWidthGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'scrollWidth')?.get;
const scrollTopGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'scrollTop')?.get;
const scrollLeftGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'scrollLeft')?.get;

// Safe methods on Node/Element prototype.
const containsMethod = Node.prototype.contains;
const getAttributeMethod = Element.prototype.getAttribute;
const hasAttributeMethod = Element.prototype.hasAttribute;
const setAttributeMethod = Element.prototype.setAttribute;
const matchesMethod = Element.prototype.matches;
const closestMethod = Element.prototype.closest;

// These safe getters prevent DOM stomping/clobbering by calling the getter
// on the prototype instead of directly on the element.
// Returns the equivalent of `node.nodeType` but directly calls the `Node`
// prototype to prevent clobbering.
function safeNodeType(node: Node): number {
  if (typeof node.nodeType === 'number') {
    return node.nodeType;
  }
  return nodeTypeGetter ? nodeTypeGetter.call(node) : node.nodeType;
}

// Returns the owner document of the node, or the node itself if it is already
// a Document. Mirrors `safeOwnerDocument` in
// components/autofill/ios/form_util/resources/unique_node_id.ts: calls the
// prototype getter to protect against DOM clobbering and checks
// `nodeType === Node.DOCUMENT_NODE` to work across same-origin frame realms
// where `instanceof Document` is false.
function safeOwnerDocument(node: Node): Document|null {
  if (safeNodeType(node) === Node.DOCUMENT_NODE) {
    return node as Document;
  }
  return ownerDocumentGetter ? ownerDocumentGetter.call(node) :
                               node.ownerDocument;
}

// Returns the equivalent of `node.parentElement` but directly calls the `Node`
// prototype to prevent clobbering. Text directly under a ShadowRoot uses the
// shadow host as its styling parent because ShadowRoot.parentElement is null.
function safeParentElement(node: Node): Element|null {
  const parentElement =
      parentElementGetter ? parentElementGetter.call(node) : node.parentElement;
  if (parentElement) {
    return parentElement;
  }
  const root = getRootNodeMethod.call(node);
  return root instanceof ShadowRoot ? root.host : null;
}

// Returns the equivalent of `table.caption` but directly calls the
// `HTMLTableElement` prototype getter to prevent clobbering.
function safeTableCaption(table: HTMLTableElement): HTMLTableCaptionElement|
    null {
  return tableCaptionGetter ? tableCaptionGetter.call(table) : table.caption;
}

// Returns the equivalent of `element.tagName` but directly calls the `Element`
// prototype to prevent clobbering.
function safeTagName(element: Element): string {
  if (typeof element.tagName === 'string') {
    return element.tagName;
  }
  return tagNameGetter ? tagNameGetter.call(element) : element.tagName;
}

// Returns the equivalent of `node.contains(child)` but directly calls the
// `Node` prototype to prevent clobbering.
function safeContains(parent: Node, child: Node|null): boolean {
  if (typeof parent.contains === 'function') {
    return parent.contains(child);
  }
  return containsMethod.call(parent, child);
}

// Returns the equivalent of `element.getAttribute(name)` but directly calls the
// `Element` prototype to prevent clobbering.
function safeGetAttribute(element: Element, name: string): string|null {
  if (typeof element.getAttribute === 'function') {
    return element.getAttribute(name);
  }
  return getAttributeMethod.call(element, name);
}

// Returns the equivalent of `element.shadowRoot` but directly calls the
// `Element` prototype to prevent clobbering.
function safeShadowRoot(element: Element): ShadowRoot|null {
  return shadowRootGetter ? shadowRootGetter.call(element) : element.shadowRoot;
}

// Returns the equivalent of `element.ariaLabelledByElements` by calling the
// `Element` prototype getter directly to prevent DOM clobbering. Returns null
// if the property is unsupported, unset, or not an array.
function safeAriaLabelledByElements(element: Element): readonly Element[]|null {
  if (!ariaLabelledByElementsGetter) {
    return null;
  }
  const result = ariaLabelledByElementsGetter.call(element);
  return Array.isArray(result) ? result : null;
}

// Returns the equivalent of `element.hasAttribute(name)` but directly calls the
// `Element` prototype to prevent clobbering.
function safeHasAttribute(element: Element, name: string): boolean {
  if (typeof element.hasAttribute === 'function') {
    return element.hasAttribute(name);
  }
  return hasAttributeMethod.call(element, name);
}

// Returns the equivalent of `element.setAttribute(name, value)` but directly
// calls the `Element` prototype to prevent clobbering.
function safeSetAttribute(element: Element, name: string, value: string): void {
  if (typeof element.setAttribute === 'function') {
    element.setAttribute(name, value);
    return;
  }
  setAttributeMethod.call(element, name, value);
}

// Returns the equivalent of `element.matches(selector)` but directly calls the
// `Element` prototype to prevent clobbering.
function safeMatches(element: Element, selector: string): boolean {
  if (typeof element.matches === 'function') {
    return element.matches(selector);
  }
  return matchesMethod.call(element, selector);
}

// Returns the equivalent of `element.closest(selector)` but directly calls the
// `Element` prototype to prevent clobbering.
function safeClosest(element: Element, selector: string): Element|null {
  if (typeof element.closest === 'function') {
    return element.closest(selector);
  }
  return closestMethod.call(element, selector);
}

// Returns whether an element is marked inert or within an inert subtree.
function isElementInert(element: Element): boolean {
  return safeClosest(element, '[inert]') !== null;
}

// Returns the equivalent of `element.isContentEditable` but directly calls the
// `HTMLElement` prototype to prevent DOM clobbering. Non-HTMLElement nodes
// (e.g. SVGElement) do not inherit from HTMLElement and calling the prototype
// getter on them throws a TypeError. Returns false for non-HTMLElements to
// mirror Blink's `IsEditable()` in:
// third_party/blink/renderer/modules/content_extraction/ai_page_content_agent
function safeIsContentEditable(element: Element): boolean {
  if (typeof (element as HTMLElement).isContentEditable === 'boolean') {
    return (element as HTMLElement).isContentEditable;
  }
  return isContentEditableGetter && element instanceof HTMLElement ?
      isContentEditableGetter.call(element) :
      false;
}

// Returns the equivalent of `element.tabIndex` but directly calls the
// `HTMLElement` prototype to prevent DOM clobbering. If the tabIndex property
// is not numeric and the element is not an HTMLElement, returns -1 (the default
// for non-focusable nodes), mirroring Blink's `AdjustedTabIndex()` in:
// third_party/blink/renderer/modules/content_extraction/ai_page_content_agent
function safeTabIndex(element: Element): number {
  if (typeof (element as HTMLElement).tabIndex === 'number') {
    return (element as HTMLElement).tabIndex;
  }
  return tabIndexGetter && element instanceof HTMLElement ?
      tabIndexGetter.call(element) :
      -1;
}

// Returns the equivalent of `node.textContent` but directly calls the `Node`
// prototype to prevent clobbering.
function safeTextContent(node: Node): string {
  if (typeof node.textContent === 'string') {
    return node.textContent;
  }
  return textContentGetter ? textContentGetter.call(node) ?? '' :
                             node.textContent ?? '';
}

// Returns the equivalent of `node.getRootNode()` but directly calls the `Node`
// prototype to prevent clobbering.
function safeGetRootNode(node: Node): Node {
  if (typeof node.getRootNode === 'function') {
    return node.getRootNode();
  }
  return getRootNodeMethod.call(node);
}

// Returns the equivalent of `element.getBoundingClientRect()` but directly
// calls the `Element` prototype to prevent clobbering.
function safeGetBoundingClientRect(element: Element): DOMRect {
  if (typeof element.getBoundingClientRect === 'function') {
    return element.getBoundingClientRect();
  }
  return getBoundingClientRectMethod.call(element);
}

// Returns the equivalent of `element.getClientRects()` but directly calls the
// `Element` prototype to prevent clobbering.
function safeGetClientRects(element: Element): DOMRectList {
  if (typeof element.getClientRects === 'function') {
    return element.getClientRects();
  }
  return getClientRectsMethod.call(element);
}

// Returns the equivalent of `document.createRange()` but directly calls the
// `Document` prototype to prevent clobbering.
function safeCreateRange(document: Document): Range {
  return createRangeMethod.call(document);
}

function safeDocumentHead(doc: Document): HTMLHeadElement|null {
  return documentHeadGetter ? documentHeadGetter.call(doc) : null;
}

function safeDocumentBody(doc: Document): HTMLElement|null {
  return documentBodyGetter ? documentBodyGetter.call(doc) : null;
}

function safeDocumentTitle(doc: Document): string {
  return documentTitleGetter ? documentTitleGetter.call(doc) : '';
}

function safeDocumentUrl(doc: Document): string {
  return documentUrlGetter ? documentUrlGetter.call(doc) : '';
}

function safeDocumentDefaultView(doc: Document): Window|null {
  return documentDefaultViewGetter ? documentDefaultViewGetter.call(doc) : null;
}

function safeDocumentElement(doc: Document): HTMLElement|null {
  return documentElementGetter ? documentElementGetter.call(doc) : null;
}

function safeDocumentCompatMode(doc: Document): string {
  return documentCompatModeGetter ? documentCompatModeGetter.call(doc) : '';
}

function safeDocumentActiveElement(doc: Document): Element|null {
  return documentActiveElementGetter ? documentActiveElementGetter.call(doc) :
                                       null;
}

function safeDocumentFullscreenElement(doc: Document): Element|null {
  return documentFullscreenElementGetter ?
      documentFullscreenElementGetter.call(doc) :
      null;
}

function safeDocumentWebkitFullscreenElement(doc: Document): Element|null {
  return documentWebkitFullscreenElementGetter ?
      documentWebkitFullscreenElementGetter.call(doc) :
      null;
}

function safeGetElementById(rootNode: Document|ShadowRoot, id: string): Element|
    null {
  // Check `nodeType` instead of `instanceof Document` for cross-realm iframes.
  if (safeNodeType(rootNode) === Node.DOCUMENT_NODE) {
    return documentGetElementByIdMethod.call(rootNode as Document, id);
  }
  return rootNode.getElementById?.(id) ?? null;
}

// Returns the equivalent of `element.clientHeight` but directly calls the
// `Element` prototype to prevent clobbering.
function safeClientHeight(element: Element): number {
  if (typeof element.clientHeight === 'number') {
    return element.clientHeight;
  }
  return clientHeightGetter ? clientHeightGetter.call(element) :
                              element.clientHeight;
}

// Returns the equivalent of `element.clientWidth` but directly calls the
// `Element` prototype to prevent clobbering.
function safeClientWidth(element: Element): number {
  if (typeof element.clientWidth === 'number') {
    return element.clientWidth;
  }
  return clientWidthGetter ? clientWidthGetter.call(element) :
                             element.clientWidth;
}

// Returns the equivalent of `element.scrollHeight` but directly calls the
// `Element` prototype to prevent clobbering.
function safeScrollHeight(element: Element): number {
  if (typeof element.scrollHeight === 'number') {
    return element.scrollHeight;
  }
  return scrollHeightGetter ? scrollHeightGetter.call(element) :
                              element.scrollHeight;
}

// Returns the equivalent of `element.scrollWidth` but directly calls the
// `Element` prototype to prevent clobbering.
function safeScrollWidth(element: Element): number {
  if (typeof element.scrollWidth === 'number') {
    return element.scrollWidth;
  }
  return scrollWidthGetter ? scrollWidthGetter.call(element) :
                             element.scrollWidth;
}

// Returns the equivalent of `element.scrollTop` but directly calls the
// `Element` prototype to prevent clobbering.
function safeScrollTop(element: Element): number {
  if (typeof element.scrollTop === 'number') {
    return element.scrollTop;
  }
  return scrollTopGetter ? scrollTopGetter.call(element) : element.scrollTop;
}

// Returns the equivalent of `element.scrollLeft` but directly calls the
// `Element` prototype to prevent clobbering.
function safeScrollLeft(element: Element): number {
  if (typeof element.scrollLeft === 'number') {
    return element.scrollLeft;
  }
  return scrollLeftGetter ? scrollLeftGetter.call(element) : element.scrollLeft;
}

interface SelectionOffsetTracker {
  range: Range;
  startOffset?: number;
  startNode?: PageContentNode;
  endOffset?: number;
  endNode?: PageContentNode;
}

// Cache that stores computed style for the latest walked element to avoid
// repeated computations during the extraction.
interface StyleCache {
  // Element node scope.

  // The latest element node that had computed style retrieved.
  lastStyledNode: Element|null;

  // The computed style for lastStyledNode.
  lastComputedStyle: CSSStyleDeclaration|undefined;

  // Document scope.

  // The font size of the document.
  docFontSize?: number;

  // The window object.
  window?: Window;

  // Reusable Range for measuring text node bounding boxes in actionable mode.
  textRange?: Range;

  // Cached scrollable document bounds in viewport coordinates for the document.
  docReachableBounds?: Rect;

  // Tracks collapsed-text offsets for the document's active selection, if any.
  selectionOffsets?: SelectionOffsetTracker;
}

// Tags that we fundamentally do not support or that contain non-content data.
const TAG_STYLE = 'STYLE';
const TAG_SCRIPT = 'SCRIPT';
const TAG_NOSCRIPT = 'NOSCRIPT';
const TAG_TEMPLATE = 'TEMPLATE';
const TAG_AUDIO = 'AUDIO';
const TAG_APPLET = 'APPLET';
const TAG_EMBED = 'EMBED';
const TAG_OBJECT = 'OBJECT';
const TAG_DATALIST = 'DATALIST';
const TAG_HEAD = 'HEAD';

// The ratio of element height to font size above which an inline element is
// likely to be multi-line. The HEURISTIC_HEIGHT_RATIO accounts for
// typical line-height and minor padding/borders.
const HEURISTIC_HEIGHT_RATIO = 1.5;

// Media tags.
const TAG_SVG = 'SVG';
const TAG_MATH = 'MATH';
const TAG_DESC = 'DESC';
const TAG_TITLE = 'TITLE';
const TAG_CANVAS = 'CANVAS';
const TAG_VIDEO = 'VIDEO';
const TAG_METADATA = 'METADATA';
const TAG_DEFS = 'DEFS';
const TAG_SYMBOL = 'SYMBOL';
const TAG_MASK = 'MASK';
const TAG_CLIPPATH = 'CLIPPATH';
const TAG_PATTERN = 'PATTERN';

// Common tags.
const TAG_HTML = 'HTML';
const TAG_BODY = 'BODY';
const TAG_IFRAME = 'IFRAME';
const TAG_FRAME = 'FRAME';
const TAG_IMG = 'IMG';
const TAG_A = 'A';
const TAG_TABLE = 'TABLE';
const TAG_THEAD = 'THEAD';
const TAG_TFOOT = 'TFOOT';
const TAG_CAPTION = 'CAPTION';
const TAG_TR = 'TR';
const TAG_TD = 'TD';
const TAG_TH = 'TH';
const TAG_FORM = 'FORM';
const TAG_INPUT = 'INPUT';
const TAG_TEXTAREA = 'TEXTAREA';
const TAG_SELECT = 'SELECT';
const TAG_BUTTON = 'BUTTON';
const TAG_FIELDSET = 'FIELDSET';
const TAG_P = 'P';
const TAG_BR = 'BR';
const TAG_OL = 'OL';
const TAG_UL = 'UL';
const TAG_DL = 'DL';
const TAG_LI = 'LI';
const TAG_DT = 'DT';
const TAG_DD = 'DD';
const TAG_FIGURE = 'FIGURE';
const TAG_FIGCAPTION = 'FIGCAPTION';
const TAG_LABEL = 'LABEL';
const TAG_LEGEND = 'LEGEND';
const TAG_AREA = 'AREA';

// Tags with annotated role.
const TAG_HEADER = 'HEADER';
const TAG_NAV = 'NAV';
const TAG_SEARCH = 'SEARCH';
const TAG_MAIN = 'MAIN';
const TAG_ARTICLE = 'ARTICLE';
const TAG_SECTION = 'SECTION';
const TAG_ASIDE = 'ASIDE';
const TAG_FOOTER = 'FOOTER';

// Heading tags.
const TAG_H1 = 'H1';
const TAG_H2 = 'H2';
const TAG_H3 = 'H3';
const TAG_H4 = 'H4';
const TAG_H5 = 'H5';
const TAG_H6 = 'H6';

// Dialog tags and attributes.
const TAG_DIALOG = 'DIALOG';
const ATTRIBUTE_OPEN_DIALOG = 'open';

// Tags whose subtrees should be skipped.
const TAGS_TO_SKIP_SUBTREE = [TAG_SELECT, TAG_CANVAS];

// Tags that should be rejected during the DOM tree walk.
const TAGS_TO_REJECT = [
  TAG_STYLE,
  TAG_SCRIPT,
  TAG_NOSCRIPT,
  TAG_TEMPLATE,
  TAG_AUDIO,
  TAG_APPLET,
  TAG_EMBED,
  TAG_OBJECT,
  TAG_DATALIST,
  TAG_HEAD,
  TAG_DESC,
  TAG_TITLE,
  TAG_METADATA,
  TAG_DEFS,
  TAG_SYMBOL,
  TAG_MASK,
  TAG_CLIPPATH,
  TAG_PATTERN,
];

// Tags that should be strictly rejected if they are invisible,
// because they are considered "leaf" nodes.
const TAGS_TO_STRICTLY_REJECT_IF_HIDDEN = new Set([
  TAG_IMG,
  TAG_IFRAME,
  TAG_CANVAS,
  TAG_SVG,
  TAG_VIDEO,
  TAG_INPUT,
  TAG_TEXTAREA,
  TAG_SELECT,
  TAG_BUTTON,
]);

// Tags that act as atomic inline boxes even when their computed `display` is
// `inline`.
const INLINE_REPLACED_TAGS = new Set([
  TAG_IMG,
  TAG_IFRAME,
  TAG_CANVAS,
  TAG_SVG,
  TAG_VIDEO,
  TAG_INPUT,
  TAG_TEXTAREA,
  TAG_SELECT,
  TAG_BUTTON,
]);

// Regex to get the characters to capitalize.
const TEXT_TRANSFORM_CAPITALIZE_REGEX = /\b\w/g;

// Characters used for text masking, depending on the style.
const TEXT_MASKING_CHAR_DISC = '\u2022';    // disc/default (•)
const TEXT_MASKING_CHAR_CIRCLE = '\u25E6';  // ◦
const TEXT_MASKING_CHAR_SQUARE = '\u25A0';  // ■

// The constant length of the masked text.
const MASKED_TEXT_LENGTH = 7;

// Metadata schema constants.
const SCHEMA_ORG_IDENTIFIER = 'schema.org';
const SCHEMA_IS_ACCESSIBLE_FOR_FREE_KEY = 'isAccessibleForFree';
const SCHEMA_PART_TYPE_KEY = '@type';
const SCHEMA_PART_CSS_SELECTOR_KEY = 'cssSelector';
const SCHEMA_PART_WEB_PAGE_ELEMENT_TYPE = 'WebPageElement';
const SCHEMA_CONTEXT_KEY = '@context';
const SCHEMA_HAS_PART_KEY = 'hasPart';

// Regex used to sanitize JSON payloads before parsing.
const TRAILING_COMMA_REGEX = /,\s*([\]}])/g;
const NEWLINE_REGEX = /\n/g;

// Form control types.
const PASSWORD_TYPE = 'password';
const BUTTON_TYPE = 'button';
const CHECKBOX_TYPE = 'checkbox';
const COLOR_TYPE = 'color';
const DATE_TYPE = 'date';
const DATETIME_LOCAL_TYPE = 'datetime-local';
const EMAIL_TYPE = 'email';
const FILE_TYPE = 'file';
const HIDDEN_TYPE = 'hidden';
const IMAGE_TYPE = 'image';
const MONTH_TYPE = 'month';
const NUMBER_TYPE = 'number';
const RADIO_TYPE = 'radio';
const RANGE_TYPE = 'range';
const RESET_TYPE = 'reset';
const SEARCH_TYPE = 'search';
const SUBMIT_TYPE = 'submit';
const TELEPHONE_TYPE = 'tel';
const TIME_TYPE = 'time';
const URL_TYPE = 'url';
const WEEK_TYPE = 'week';
const TEXT_TYPE = 'text';

// Default button labels matching Blink when the `value` attribute is omitted.
const DEFAULT_SUBMIT_LABEL = 'Submit';
const DEFAULT_RESET_LABEL = 'Reset';

// Attribute keys.
const ATTR_KEY_ARIA_DISABLED = 'aria-disabled';
const ATTR_KEY_ARIA_HASPOPUP = 'aria-haspopup';
const ATTR_KEY_ARIA_EXPANDED = 'aria-expanded';
const ATTR_KEY_ROLE = 'role';
const ATTR_KEY_TABINDEX = 'tabindex';
const ATTR_KEY_AUTOCOMPLETE = 'autocomplete';
const ATTR_KEY_ONCLICK = 'onclick';
const ATTR_KEY_ONMOUSEDOWN = 'onmousedown';
const ATTR_KEY_ONMOUSEUP = 'onmouseup';
const ATTR_KEY_ONMOUSEOVER = 'onmouseover';
const ATTR_KEY_ONMOUSEENTER = 'onmouseenter';
const ATTR_KEY_ONKEYDOWN = 'onkeydown';
const ATTR_KEY_ONKEYUP = 'onkeyup';
const ATTR_KEY_ONKEYPRESS = 'onkeypress';
const ATTR_KEY_HREF = 'href';
const ATTR_KEY_ACTION = 'action';
const ATTR_KEY_NAME = 'name';
const ATTR_KEY_VALUE = 'value';

// Attribute and style values.
const ATTR_VALUE_TRUE = 'true';
const ATTR_VALUE_FALSE = 'false';
const ATTR_VALUE_CURSOR_AUTO = 'auto';
const ATTR_VALUE_CURSOR_NOT_ALLOWED = 'not-allowed';
const ATTR_VALUE_CURSOR_POINTER = 'pointer';
const ATTR_VALUE_POINTER_EVENTS_NONE = 'none';
const ATTR_VALUE_ROLE_CHECKBOX = 'checkbox';
const ATTR_VALUE_ROLE_MENUITEMCHECKBOX = 'menuitemcheckbox';
const ATTR_VALUE_ROLE_MENUITEMRADIO = 'menuitemradio';
const ATTR_VALUE_ROLE_RADIO = 'radio';
const ATTR_VALUE_ROLE_SWITCH = 'switch';
const ATTR_VALUE_ROLE_SEARCHBOX = 'searchbox';
const ATTR_VALUE_ROLE_TEXTBOX = 'textbox';
const ATTR_VALUE_ROLE_BANNER = 'banner';
const ATTR_VALUE_ROLE_NAVIGATION = 'navigation';
const ATTR_VALUE_ROLE_SEARCH = 'search';
const ATTR_VALUE_ROLE_MAIN = 'main';
const ATTR_VALUE_ROLE_ARTICLE = 'article';
const ATTR_VALUE_ROLE_REGION = 'region';
const ATTR_VALUE_ROLE_COMPLEMENTARY = 'complementary';
const ATTR_VALUE_ROLE_CONTENT_INFO = 'contentinfo';

// Style values.
const ATTR_POSITION_ABSOLUTE = 'absolute';
const ATTR_POSITION_FIXED = 'fixed';
const ATTR_POSITION_RELATIVE = 'relative';
const ATTR_POSITION_STATIC = 'static';
const ATTR_POSITION_STICKY = 'sticky';
const ATTR_DISPLAY_NONE = 'none';
const ATTR_DISPLAY_INLINE = 'inline';
const ATTR_DISPLAY_INLINE_MATH = 'inline math';
const ATTR_DISPLAY_RUBY = 'ruby';
const ATTR_DISPLAY_CONTENTS = 'contents';
const ATTR_DISPLAY_TABLE = 'table';
const ATTR_DISPLAY_INLINE_TABLE = 'inline-table';
const ATTR_DISPLAY_TABLE_ROW = 'table-row';
const ATTR_DISPLAY_TABLE_CELL = 'table-cell';
const ATTR_DISPLAY_TABLE_HEADER_GROUP = 'table-header-group';
const ATTR_DISPLAY_TABLE_FOOTER_GROUP = 'table-footer-group';
const ATTR_DISPLAY_TABLE_ROW_GROUP = 'table-row-group';
const ATTR_DISPLAY_TABLE_CAPTION = 'table-caption';
const ATTR_VISIBILITY_VISIBLE = 'visible';
const ATTR_TRANSFORM_UPPERCASE = 'uppercase';
const ATTR_TRANSFORM_LOWERCASE = 'lowercase';
const ATTR_TRANSFORM_CAPITALIZE = 'capitalize';
const ATTR_MASKING_NONE = 'none';
const ATTR_MASKING_CIRCLE = 'circle';
const ATTR_MASKING_SQUARE = 'square';
const ATTR_WHITESPACE_NORMAL = 'normal';
const ATTR_WHITESPACE_NOWRAP = 'nowrap';
const ATTR_WHITESPACE_PRE = 'pre';
const ATTR_WHITESPACE_PRE_WRAP = 'pre-wrap';
const ATTR_WHITESPACE_PRE_LINE = 'pre-line';
const ATTR_WHITESPACE_BREAK_SPACES = 'break-spaces';

// Set of AxRoles that imply interactivity (matching concrete ARIA roles in
// Blink's `ui::IsClickable()`).
const INTERACTIVE_AX_ROLES = new Set([
  AxRole.AX_ROLE_BUTTON,
  AxRole.AX_ROLE_LINK,
  AxRole.AX_ROLE_CHECK_BOX,
  AxRole.AX_ROLE_DOC_BACK_LINK,
  AxRole.AX_ROLE_DOC_BIBLIO_REF,
  AxRole.AX_ROLE_DOC_GLOSS_REF,
  AxRole.AX_ROLE_DOC_NOTE_REF,
  AxRole.AX_ROLE_LIST_BOX,
  AxRole.AX_ROLE_LIST_BOX_OPTION,
  AxRole.AX_ROLE_MENU_ITEM,
  AxRole.AX_ROLE_MENU_ITEM_CHECK_BOX,
  AxRole.AX_ROLE_MENU_ITEM_RADIO,
  AxRole.AX_ROLE_RADIO_BUTTON,
  AxRole.AX_ROLE_SEARCH_BOX,
  AxRole.AX_ROLE_SPIN_BUTTON,
  AxRole.AX_ROLE_SWITCH,
  AxRole.AX_ROLE_TAB,
  AxRole.AX_ROLE_TEXT_FIELD,
]);

const BASIC_CONTENT_ATTRIBUTES: PageContentAttributes = {
  attributeType: PageContentAttributeType.UNKNOWN,
  annotatedRoles: [],
  isAdRelated: false,
};

// Style values.
const STYLE_VALUE_AUTO = 'auto';
const STYLE_VALUE_SCROLL = 'scroll';
const STYLE_VALUE_CLIP = 'clip';
const STYLE_VALUE_HIDDEN = 'hidden';
const STYLE_VALUE_NONE = 'none';
const STYLE_VALUE_VISIBLE = 'visible';
const STYLE_VALUE_SIZE = 'size';
const STYLE_VALUE_INLINE_SIZE = 'inline-size';


// Math constants.
const SECOND_TO_MS_RATIO = 1000;

// ARIA Constants.
const ARIA_LABELLEDBY = 'aria-labelledby';
const ARIA_LABELEDBY = 'aria-labeledby';
const ARIA_LABEL = 'aria-label';
// Regex used to split aria strings.
const SPACE_SEPARATOR = /\s+/;

// Table extraction constants.
/**
 * Maximum ancestor traversal depth when determining table row types to avoid
 * unbounded loops in pathological DOM trees.
 */
const MAX_TABLE_ANCESTOR_LOOKUP_DEPTH = 100;

/**
 * Maximum number of direct child elements to inspect when searching for a
 * table-caption element, preventing costly computed style loops on large
 * tables.
 */
const MAX_CAPTION_CHILD_SEARCH_COUNT = 50;

/**
 * `CSS.supports()` query for CSS anchor positioning.
 */
const ANCHOR_POSITIONING_SUPPORT_QUERY = 'anchor-name: --a';

/**
 * Whether `filter` creates a containing block for fixed- and absolute-position
 * descendants in WebKit.
 *
 * In iOS 18 and earlier, `filter` does not create a containing block, causing
 * those descendants to be laid out relative to an outer containing block, such
 * as the viewport. Detecting this layout fix
 * (https://commits.webkit.org/295958) directly would require a layout probe, so
 * support for CSS anchor positioning (`anchor-name`) is used as an iOS version
 * proxy: both features debuted together in iOS 26.
 */
const FILTER_FORMS_CONTAINING_BLOCK =
    CSS.supports(ANCHOR_POSITIONING_SUPPORT_QUERY);

/**
 * Maps a tag name to its corresponding PageContentAnnotatedRole.
 *
 * @param tagName The tag name to map.
 * @return The corresponding PageContentAnnotatedRole, or null if no mapping
 *     exists.
 */
function getAnnotatedRoleForTag(tagName: string): PageContentAnnotatedRole|
    null {
  // Matches AnnotatedRole enum in
  // components/optimization_guide/proto/features/common_quality_data.proto.
  switch (tagName) {
    case TAG_HEADER:
      return PageContentAnnotatedRole.HEADER;
    case TAG_NAV:
      return PageContentAnnotatedRole.NAV;
    case TAG_SEARCH:
      return PageContentAnnotatedRole.SEARCH;
    case TAG_MAIN:
      return PageContentAnnotatedRole.MAIN;
    case TAG_ARTICLE:
      return PageContentAnnotatedRole.ARTICLE;
    case TAG_SECTION:
      return PageContentAnnotatedRole.SECTION;
    case TAG_ASIDE:
      return PageContentAnnotatedRole.ASIDE;
    case TAG_FOOTER:
      return PageContentAnnotatedRole.FOOTER;
    default:
      return null;
  }
}

/**
 * Maps an ARIA role attribute value to its corresponding
 * PageContentAnnotatedRole.
 *
 * @param ariaRoleAttr The ARIA role attribute value to map.
 * @return The corresponding PageContentAnnotatedRole, or undefined if no
 *     mapping exists.
 */
function getAnnotatedRoleForAriaRole(ariaRoleAttr: string):
    PageContentAnnotatedRole|undefined {
  // Split the role string by one or more whitespace characters.
  const roles = ariaRoleAttr.trim().split(SPACE_SEPARATOR);

  // Since multiple space-separated fallback roles are allowed, return the
  // first valid match.
  for (const role of roles) {
    switch (role.toLowerCase()) {
      case ATTR_VALUE_ROLE_BANNER:
        return PageContentAnnotatedRole.HEADER;
      case ATTR_VALUE_ROLE_NAVIGATION:
        return PageContentAnnotatedRole.NAV;
      case ATTR_VALUE_ROLE_SEARCH:
        return PageContentAnnotatedRole.SEARCH;
      case ATTR_VALUE_ROLE_MAIN:
        return PageContentAnnotatedRole.MAIN;
      case ATTR_VALUE_ROLE_ARTICLE:
        return PageContentAnnotatedRole.ARTICLE;
      case ATTR_VALUE_ROLE_REGION:
        return PageContentAnnotatedRole.SECTION;
      case ATTR_VALUE_ROLE_COMPLEMENTARY:
        return PageContentAnnotatedRole.ASIDE;
      case ATTR_VALUE_ROLE_CONTENT_INFO:
        return PageContentAnnotatedRole.FOOTER;
      default:
        continue;
    }
  }
  return undefined;
}

// Concrete ARIA role mappings matching Blink's `AriaRoleToInternalRole()`
// generated from `third_party/blink/renderer/core/html/aria_properties.json5`.
const ARIA_ROLE_TO_AX_ROLE: ReadonlyMap<string, AxRole> = new Map([
  ['alert', AxRole.AX_ROLE_ALERT],
  ['alertdialog', AxRole.AX_ROLE_ALERT_DIALOG],
  ['application', AxRole.AX_ROLE_APPLICATION],
  ['article', AxRole.AX_ROLE_ARTICLE],
  ['banner', AxRole.AX_ROLE_BANNER],
  ['blockquote', AxRole.AX_ROLE_BLOCKQUOTE],
  ['button', AxRole.AX_ROLE_BUTTON],
  ['caption', AxRole.AX_ROLE_CAPTION],
  ['cell', AxRole.AX_ROLE_CELL],
  ['checkbox', AxRole.AX_ROLE_CHECK_BOX],
  ['code', AxRole.AX_ROLE_CODE],
  ['columnheader', AxRole.AX_ROLE_COLUMN_HEADER],
  ['combobox', AxRole.AX_ROLE_COMBO_BOX_GROUPING],
  ['comment', AxRole.AX_ROLE_COMMENT],
  ['complementary', AxRole.AX_ROLE_COMPLEMENTARY],
  ['contentinfo', AxRole.AX_ROLE_CONTENT_INFO],
  ['definition', AxRole.AX_ROLE_DEFINITION],
  ['deletion', AxRole.AX_ROLE_CONTENT_DELETION],
  ['dialog', AxRole.AX_ROLE_DIALOG],
  ['directory', AxRole.AX_ROLE_LIST],
  ['doc-abstract', AxRole.AX_ROLE_DOC_ABSTRACT],
  ['doc-acknowledgments', AxRole.AX_ROLE_DOC_ACKNOWLEDGMENTS],
  ['doc-afterword', AxRole.AX_ROLE_DOC_AFTERWORD],
  ['doc-appendix', AxRole.AX_ROLE_DOC_APPENDIX],
  ['doc-backlink', AxRole.AX_ROLE_DOC_BACK_LINK],
  ['doc-biblioentry', AxRole.AX_ROLE_DOC_BIBLIO_ENTRY],
  ['doc-bibliography', AxRole.AX_ROLE_DOC_BIBLIOGRAPHY],
  ['doc-biblioref', AxRole.AX_ROLE_DOC_BIBLIO_REF],
  ['doc-chapter', AxRole.AX_ROLE_DOC_CHAPTER],
  ['doc-colophon', AxRole.AX_ROLE_DOC_COLOPHON],
  ['doc-conclusion', AxRole.AX_ROLE_DOC_CONCLUSION],
  ['doc-cover', AxRole.AX_ROLE_DOC_COVER],
  ['doc-credit', AxRole.AX_ROLE_DOC_CREDIT],
  ['doc-credits', AxRole.AX_ROLE_DOC_CREDITS],
  ['doc-dedication', AxRole.AX_ROLE_DOC_DEDICATION],
  ['doc-endnote', AxRole.AX_ROLE_DOC_ENDNOTE],
  ['doc-endnotes', AxRole.AX_ROLE_DOC_ENDNOTES],
  ['doc-epigraph', AxRole.AX_ROLE_DOC_EPIGRAPH],
  ['doc-epilogue', AxRole.AX_ROLE_DOC_EPILOGUE],
  ['doc-errata', AxRole.AX_ROLE_DOC_ERRATA],
  ['doc-example', AxRole.AX_ROLE_DOC_EXAMPLE],
  ['doc-footnote', AxRole.AX_ROLE_DOC_FOOTNOTE],
  ['doc-foreword', AxRole.AX_ROLE_DOC_FOREWORD],
  ['doc-glossary', AxRole.AX_ROLE_DOC_GLOSSARY],
  ['doc-glossref', AxRole.AX_ROLE_DOC_GLOSS_REF],
  ['doc-index', AxRole.AX_ROLE_DOC_INDEX],
  ['doc-introduction', AxRole.AX_ROLE_DOC_INTRODUCTION],
  ['doc-noteref', AxRole.AX_ROLE_DOC_NOTE_REF],
  ['doc-notice', AxRole.AX_ROLE_DOC_NOTICE],
  ['doc-pagebreak', AxRole.AX_ROLE_DOC_PAGE_BREAK],
  ['doc-pagefooter', AxRole.AX_ROLE_DOC_PAGE_FOOTER],
  ['doc-pageheader', AxRole.AX_ROLE_DOC_PAGE_HEADER],
  ['doc-pagelist', AxRole.AX_ROLE_DOC_PAGE_LIST],
  ['doc-part', AxRole.AX_ROLE_DOC_PART],
  ['doc-preface', AxRole.AX_ROLE_DOC_PREFACE],
  ['doc-prologue', AxRole.AX_ROLE_DOC_PROLOGUE],
  ['doc-pullquote', AxRole.AX_ROLE_DOC_PULLQUOTE],
  ['doc-qna', AxRole.AX_ROLE_DOC_QNA],
  ['doc-subtitle', AxRole.AX_ROLE_DOC_SUBTITLE],
  ['doc-tip', AxRole.AX_ROLE_DOC_TIP],
  ['doc-toc', AxRole.AX_ROLE_DOC_TOC],
  ['document', AxRole.AX_ROLE_DOCUMENT],
  ['emphasis', AxRole.AX_ROLE_EMPHASIS],
  ['feed', AxRole.AX_ROLE_FEED],
  ['figure', AxRole.AX_ROLE_FIGURE],
  ['form', AxRole.AX_ROLE_FORM],
  ['generic', AxRole.AX_ROLE_GENERIC_CONTAINER],
  ['graphics-document', AxRole.AX_ROLE_GRAPHICS_DOCUMENT],
  ['graphics-object', AxRole.AX_ROLE_GRAPHICS_OBJECT],
  ['graphics-symbol', AxRole.AX_ROLE_GRAPHICS_SYMBOL],
  ['grid', AxRole.AX_ROLE_GRID],
  ['gridcell', AxRole.AX_ROLE_GRID_CELL],
  ['group', AxRole.AX_ROLE_GROUP],
  ['heading', AxRole.AX_ROLE_HEADING],
  ['image', AxRole.AX_ROLE_IMAGE],
  ['img', AxRole.AX_ROLE_IMAGE],
  ['insertion', AxRole.AX_ROLE_CONTENT_INSERTION],
  ['link', AxRole.AX_ROLE_LINK],
  ['list', AxRole.AX_ROLE_LIST],
  ['listbox', AxRole.AX_ROLE_LIST_BOX],
  ['listitem', AxRole.AX_ROLE_LIST_ITEM],
  ['log', AxRole.AX_ROLE_LOG],
  ['main', AxRole.AX_ROLE_MAIN],
  ['mark', AxRole.AX_ROLE_MARK],
  ['marquee', AxRole.AX_ROLE_MARQUEE],
  ['math', AxRole.AX_ROLE_MATH],
  ['menu', AxRole.AX_ROLE_MENU],
  ['menubar', AxRole.AX_ROLE_MENU_BAR],
  ['menuitem', AxRole.AX_ROLE_MENU_ITEM],
  ['menuitemcheckbox', AxRole.AX_ROLE_MENU_ITEM_CHECK_BOX],
  ['menuitemradio', AxRole.AX_ROLE_MENU_ITEM_RADIO],
  ['meter', AxRole.AX_ROLE_METER],
  ['navigation', AxRole.AX_ROLE_NAVIGATION],
  ['none', AxRole.AX_ROLE_NONE],
  ['note', AxRole.AX_ROLE_NOTE],
  ['option', AxRole.AX_ROLE_LIST_BOX_OPTION],
  ['paragraph', AxRole.AX_ROLE_PARAGRAPH],
  ['presentation', AxRole.AX_ROLE_NONE],
  ['progressbar', AxRole.AX_ROLE_PROGRESS_INDICATOR],
  ['radio', AxRole.AX_ROLE_RADIO_BUTTON],
  ['radiogroup', AxRole.AX_ROLE_RADIO_GROUP],
  ['region', AxRole.AX_ROLE_REGION],
  ['row', AxRole.AX_ROLE_ROW],
  ['rowgroup', AxRole.AX_ROLE_ROW_GROUP],
  ['rowheader', AxRole.AX_ROLE_ROW_HEADER],
  ['scrollbar', AxRole.AX_ROLE_SCROLL_BAR],
  ['search', AxRole.AX_ROLE_SEARCH],
  ['searchbox', AxRole.AX_ROLE_SEARCH_BOX],
  ['sectionfooter', AxRole.AX_ROLE_SECTION_FOOTER],
  ['sectionheader', AxRole.AX_ROLE_SECTION_HEADER],
  ['separator', AxRole.AX_ROLE_SPLITTER],
  ['slider', AxRole.AX_ROLE_SLIDER],
  ['spinbutton', AxRole.AX_ROLE_SPIN_BUTTON],
  ['status', AxRole.AX_ROLE_STATUS],
  ['strong', AxRole.AX_ROLE_STRONG],
  ['subscript', AxRole.AX_ROLE_SUBSCRIPT],
  ['suggestion', AxRole.AX_ROLE_SUGGESTION],
  ['superscript', AxRole.AX_ROLE_SUPERSCRIPT],
  ['switch', AxRole.AX_ROLE_SWITCH],
  ['tab', AxRole.AX_ROLE_TAB],
  ['table', AxRole.AX_ROLE_TABLE],
  ['tablist', AxRole.AX_ROLE_TAB_LIST],
  ['tabpanel', AxRole.AX_ROLE_TAB_PANEL],
  ['term', AxRole.AX_ROLE_TERM],
  ['textbox', AxRole.AX_ROLE_TEXT_FIELD],
  ['time', AxRole.AX_ROLE_TIME],
  ['timer', AxRole.AX_ROLE_TIMER],
  ['toolbar', AxRole.AX_ROLE_TOOLBAR],
  ['tooltip', AxRole.AX_ROLE_TOOLTIP],
  ['tree', AxRole.AX_ROLE_TREE],
  ['treegrid', AxRole.AX_ROLE_TREE_GRID],
  ['treeitem', AxRole.AX_ROLE_TREE_ITEM],
]);

/**
 * Maps an ARIA role attribute value to its corresponding AxRole enum.
 *
 * @param roleString The raw ARIA role string to map.
 * @return The corresponding AxRole, or AX_ROLE_UNKNOWN if no mapping exists.
 */
function getAXRoleForAriaRole(roleString: string): AxRole {
  const roles = roleString.trim().split(SPACE_SEPARATOR);

  for (const role of roles) {
    const axRole = ARIA_ROLE_TO_AX_ROLE.get(role.toLowerCase());
    if (axRole !== undefined) {
      return axRole;
    }
  }
  return AxRole.AX_ROLE_UNKNOWN;
}

/**
 * Returns the explicit ARIA role for `element`, or `AX_ROLE_UNKNOWN` if none.
 */
function getExplicitAriaRole(element: Element): AxRole {
  const roleStr = safeGetAttribute(element, ATTR_KEY_ROLE);
  return roleStr ? getAXRoleForAriaRole(roleStr) : AxRole.AX_ROLE_UNKNOWN;
}


// Constants for text size categorization, mirroring Blink's
// third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.cc.
const HEADING_1_FONT_SIZE_MULTIPLIER = 2.0;
const HEADING_3_FONT_SIZE_MULTIPLIER = 1.17;
const HEADING_5_FONT_SIZE_MULTIPLIER = 0.83;
const HEADING_6_FONT_SIZE_MULTIPLIER = 0.67;

/**
 * Determines the text size category based on the font size. Returns
 * PageContentTextSize.M if the relative font size can't be computed.
 * Ratios are based on browser defaults for headings, which are as follows:
 *
 * Heading 1: 2em
 * Heading 2: 1.5em
 * Heading 3: 1.17em
 * Heading 4: 1em
 * Heading 5: 0.83em
 * Heading 6: 0.67em
 *
 * @param fontSize The font size string (e.g., "16px").
 * @param styleCache The style cache to use for computed styles.
 * @return The corresponding PageContentTextSize category.
 */
function getTextSizeCategory(
    fontSize: string, styleCache?: StyleCache): PageContentTextSize {
  const size = parseFloat(fontSize);
  if (isNaN(size)) {
    return PageContentTextSize.M;
  }

  const docFontSize = styleCache?.docFontSize;
  if (!docFontSize) {
    return PageContentTextSize.M;
  }

  const multiplier = size / docFontSize;

  if (multiplier >= HEADING_1_FONT_SIZE_MULTIPLIER) {
    return PageContentTextSize.XL;
  } else if (multiplier >= HEADING_3_FONT_SIZE_MULTIPLIER) {
    return PageContentTextSize.L;
  } else if (multiplier >= HEADING_5_FONT_SIZE_MULTIPLIER) {
    return PageContentTextSize.M;
  } else if (multiplier >= HEADING_6_FONT_SIZE_MULTIPLIER) {
    return PageContentTextSize.S;
  } else {
    return PageContentTextSize.XS;
  }
}

/**
 * Maps an element to its corresponding FormControlType.
 *
 * @param element The element to map.
 * @return The corresponding FormControlType.
 */
function getFormControlType(element: HTMLElement): FormControlType|undefined {
  const tagName = getStandardTagName(element);

  if (tagName === TAG_BUTTON) {
    const type = (element as HTMLButtonElement).type;
    switch (type) {
      case 'submit':
        return FormControlType.BUTTON_SUBMIT;
      case 'reset':
        return FormControlType.BUTTON_RESET;
      case 'button':
      default:
        return FormControlType.BUTTON_BUTTON;
    }
  }

  if (tagName === TAG_INPUT) {
    const type = (element as HTMLInputElement).type;
    switch (type) {
      case BUTTON_TYPE:
        return FormControlType.INPUT_BUTTON;
      case CHECKBOX_TYPE:
        return FormControlType.INPUT_CHECKBOX;
      case COLOR_TYPE:
        return FormControlType.INPUT_COLOR;
      case DATE_TYPE:
        return FormControlType.INPUT_DATE;
      case DATETIME_LOCAL_TYPE:
        return FormControlType.INPUT_DATETIME_LOCAL;
      case EMAIL_TYPE:
        return FormControlType.INPUT_EMAIL;
      case FILE_TYPE:
        return FormControlType.INPUT_FILE;
      case HIDDEN_TYPE:
        return FormControlType.INPUT_HIDDEN;
      case IMAGE_TYPE:
        return FormControlType.INPUT_IMAGE;
      case MONTH_TYPE:
        return FormControlType.INPUT_MONTH;
      case NUMBER_TYPE:
        return FormControlType.INPUT_NUMBER;
      case PASSWORD_TYPE:
        return FormControlType.INPUT_PASSWORD;
      case RADIO_TYPE:
        return FormControlType.INPUT_RADIO;
      case RANGE_TYPE:
        return FormControlType.INPUT_RANGE;
      case RESET_TYPE:
        return FormControlType.INPUT_RESET;
      case SEARCH_TYPE:
        return FormControlType.INPUT_SEARCH;
      case SUBMIT_TYPE:
        return FormControlType.INPUT_SUBMIT;
      case TELEPHONE_TYPE:
        return FormControlType.INPUT_TELEPHONE;
      case TIME_TYPE:
        return FormControlType.INPUT_TIME;
      case URL_TYPE:
        return FormControlType.INPUT_URL;
      case WEEK_TYPE:
        return FormControlType.INPUT_WEEK;
      case TEXT_TYPE:
      default:
        // Standard default type when no type is specified.
        return FormControlType.INPUT_TEXT;
    }
  }

  if (tagName === TAG_SELECT) {
    if ((element as HTMLSelectElement).multiple) {
      return FormControlType.SELECT_MULTIPLE;
    }
    return FormControlType.SELECT_ONE;
  }

  if (tagName === TAG_TEXTAREA) {
    return FormControlType.TEXT_AREA;
  }

  if (tagName === TAG_FIELDSET) {
    return FormControlType.FIELDSET;
  }

  // Fallback, though we shouldn't reach here for form controls.
  return undefined;
}

/**
 * Maps an ARIA role to its corresponding FormControlType.
 *
 * @param activeRole The normalized, active ARIA role.
 * @return The corresponding FormControlType, or undefined if no mapping exists.
 */
function getFormControlTypeForAriaRole(activeRole: string): FormControlType|
    undefined {
  switch (activeRole) {
    case ATTR_VALUE_ROLE_CHECKBOX:
    case ATTR_VALUE_ROLE_MENUITEMCHECKBOX:
    case ATTR_VALUE_ROLE_SWITCH:
      return FormControlType.INPUT_CHECKBOX;
    case ATTR_VALUE_ROLE_RADIO:
    case ATTR_VALUE_ROLE_MENUITEMRADIO:
      return FormControlType.INPUT_RADIO;
    case ATTR_VALUE_ROLE_SEARCHBOX:
      return FormControlType.INPUT_SEARCH;
    case ATTR_VALUE_ROLE_TEXTBOX:
      return FormControlType.INPUT_TEXT;
    default:
      return undefined;
  }
}

/**
 * Normalizes an ARIA attribute or role value by converting to lowercase and
 * trimming.
 */
function normalizeAriaValue(value: string|null|undefined): string {
  if (!value) {
    return '';
  }
  return value.toLowerCase().trim();
}

/**
 * Helper to determine if an ARIA attribute value is considered "true",
 * matching Blink's `AXObject::IsAriaAttributeTrue`.
 *
 * We use negative checks (not empty, 'false', or 'undefined') instead of
 * checking for 'true' because some attributes support other truthy values
 * (for example, `aria-checked="mixed"` is considered checked/truthy).
 */
function isAriaAttributeTrue(value: string|null|undefined): boolean {
  const normalized = normalizeAriaValue(value);
  return normalized !== '' && normalized !== 'false' &&
      normalized !== 'undefined';
}

/**
 * Returns whether the given ARIA role supports the `aria-required` attribute,
 * matching Blink's `ui::SupportsRequired` behavior for supported roles.
 */
function ariaRoleSupportsRequired(role: string): boolean {
  const normalizedRole = normalizeAriaValue(role);
  // Out of the ARIA roles we support, all except 'menuitemcheckbox' and
  // 'menuitemradio' support aria-required.
  return normalizedRole === ATTR_VALUE_ROLE_CHECKBOX ||
      normalizedRole === ATTR_VALUE_ROLE_SWITCH ||
      normalizedRole === ATTR_VALUE_ROLE_RADIO ||
      normalizedRole === ATTR_VALUE_ROLE_SEARCHBOX ||
      normalizedRole === ATTR_VALUE_ROLE_TEXTBOX;
}

/**
 * Returns the first recognized ARIA role from a space-separated role attribute
 * value, which determines the element's FormControlType.
 */
function getActiveAriaRole(roleAttr: string): string|undefined {
  const roles = roleAttr.trim().split(SPACE_SEPARATOR);
  for (const role of roles) {
    const normalizedRole = normalizeAriaValue(role);
    switch (normalizedRole) {
      case ATTR_VALUE_ROLE_CHECKBOX:
      case ATTR_VALUE_ROLE_MENUITEMCHECKBOX:
      case ATTR_VALUE_ROLE_SWITCH:
      case ATTR_VALUE_ROLE_RADIO:
      case ATTR_VALUE_ROLE_MENUITEMRADIO:
      case ATTR_VALUE_ROLE_SEARCHBOX:
      case ATTR_VALUE_ROLE_TEXTBOX:
        return normalizedRole;
      default:
        break;
    }
  }
  return undefined;
}

// FormControlTypes that support text entry and `aria-autocomplete`, matching
// Blink's `TextControlElement::IsTextControl()`.
const TEXT_CONTROL_TYPES = new Set<FormControlType>([
  FormControlType.INPUT_TEXT,
  FormControlType.INPUT_SEARCH,
  FormControlType.INPUT_EMAIL,
  FormControlType.INPUT_TELEPHONE,
  FormControlType.INPUT_URL,
  FormControlType.INPUT_PASSWORD,
  FormControlType.INPUT_NUMBER,
  FormControlType.TEXT_AREA,
]);

/**
 * Parses an explicit `aria-autocomplete` token on `element`.
 */
function getAriaAutocomplete(element: Element): PageContentAriaAutocomplete|
    undefined {
  switch (normalizeAriaValue(safeGetAttribute(element, 'aria-autocomplete'))) {
    case 'none':
      return PageContentAriaAutocomplete.NONE;
    case 'inline':
      return PageContentAriaAutocomplete.INLINE;
    case 'list':
      return PageContentAriaAutocomplete.LIST;
    case 'both':
      return PageContentAriaAutocomplete.BOTH;
    default:
      return undefined;
  }
}

/**
 * Extracts form control data for ARIA-based custom form controls.

 *
 * @param element The DOM element to process.
 * @return The populated PageContentFormControlData, or undefined if the element
 *     is not an ARIA form control.
 */
function getAriaFormControlData(element: HTMLElement):
    PageContentFormControlData|undefined {
  const roleAttr = safeGetAttribute(element, ATTR_KEY_ROLE);
  if (!roleAttr) {
    return undefined;
  }

  const activeRole = getActiveAriaRole(roleAttr);
  if (!activeRole) {
    return undefined;
  }

  const formControlType = getFormControlTypeForAriaRole(activeRole);
  if (formControlType === undefined) {
    return undefined;
  }

  const formControlData: PageContentFormControlData = {
    formControlType: formControlType,
    selectOptions: [],
    isChecked: false,
    isRequired: false,
    redactionDecision: PageContentRedactionDecision.NO_REDACTION_NECESSARY,
  };

  if (ariaRoleSupportsRequired(activeRole) &&
      isAriaAttributeTrue(safeGetAttribute(element, 'aria-required'))) {
    formControlData.isRequired = true;
  }

  formControlData.isReadonly =
      isAriaAttributeTrue(safeGetAttribute(element, 'aria-readonly'));

  if (formControlType === FormControlType.INPUT_TEXT ||
      formControlType === FormControlType.INPUT_SEARCH) {
    const placeholder = safeGetAttribute(element, 'placeholder') ||
        safeGetAttribute(element, 'aria-placeholder');
    if (placeholder) {
      formControlData.placeholder = placeholder;
    }
    const ariaAutocomplete = getAriaAutocomplete(element);
    if (ariaAutocomplete !== undefined) {
      formControlData.ariaAutocomplete = ariaAutocomplete;
    }
  }

  if (formControlType === FormControlType.INPUT_CHECKBOX ||
      formControlType === FormControlType.INPUT_RADIO) {
    formControlData.isChecked =
        isAriaAttributeTrue(safeGetAttribute(element, 'aria-checked'));
  }

  return formControlData;
}

// Matches strict HTML floating-point number syntax (HTML spec §2.3.4.3 /
// WebKit `parseToDoubleForNumberType`): no leading/trailing whitespace, no
// leading `+`, and no trailing decimal point (e.g. "42", "-1.5", ".5", "1e-3").
const STRICT_HTML_FLOAT_REGEX = /^-?(?:\d+(?:\.\d+)?|\.\d+)(?:[eE][+-]?\d+)?$/;

// Matches finite base-10 decimal literals after trimming leading/trailing
// whitespace for ARIA numeric attributes: e.g. "42", "-1.5", "+0.5", ".5",
// "1e-3". Rejects empty strings, "Infinity", "NaN", and non-decimal literals
// (e.g. "0x10", "0b10") that `Number()` would otherwise coerce or accept.
const FINITE_DECIMAL_REGEX = /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/;

// Parses an HTML numeric attribute (`min`, `max`, `step`) using strict HTML
// floating-point syntax without trimming whitespace.
function parseStrictHtmlFloat(value: string|null): number|undefined {
  if (value === null || !STRICT_HTML_FLOAT_REGEX.test(value)) {
    return undefined;
  }
  const parsed = Number(value);
  return Number.isFinite(parsed) ? parsed : undefined;
}

// Parses an ARIA numeric attribute string into a finite base-10 number.
// Returns `undefined` for null, empty, non-decimal, or non-finite values.
function parseFiniteNumber(value: string|null): number|undefined {
  if (value === null) {
    return undefined;
  }
  const trimmed = value.trim();
  if (!FINITE_DECIMAL_REGEX.test(trimmed)) {
    return undefined;
  }
  const parsed = Number(trimmed);
  return Number.isFinite(parsed) ? parsed : undefined;
}

function isNativeRangeFormControlType(formControlType?: FormControlType):
    boolean {
  return formControlType === FormControlType.INPUT_RANGE ||
      formControlType === FormControlType.INPUT_NUMBER;
}

function isRedactedDecision(redactionDecision?: PageContentRedactionDecision):
    boolean {
  switch (redactionDecision) {
    case undefined:
    case PageContentRedactionDecision.NO_REDACTION_NECESSARY:
    case PageContentRedactionDecision.UNREDACTED_EMPTY_PASSWORD:
    case PageContentRedactionDecision.UNREDACTED_EMPTY_CUSTOM_PASSWORD:
      return false;
    case PageContentRedactionDecision.REDACTED_HAS_BEEN_PASSWORD:
    case PageContentRedactionDecision.REDACTED_CUSTOM_PASSWORD_CSS:
    case PageContentRedactionDecision.REDACTED_CUSTOM_PASSWORD_JS:
      return true;
    default:
      return false;
  }
}

function getNativeInputRangeData(
    inputElement: HTMLInputElement,
    redactionDecision?: PageContentRedactionDecision): PageContentRangeData|
    undefined {
  const inputType = inputElement.type;
  if (inputType !== 'range' && inputType !== 'number') {
    return undefined;
  }

  const rangeData: PageContentRangeData = {};
  let minValue = parseStrictHtmlFloat(safeGetAttribute(inputElement, 'min'));
  let maxValue = parseStrictHtmlFloat(safeGetAttribute(inputElement, 'max'));
  if (inputType === 'range') {
    if (minValue === undefined) {
      minValue = 0;
    }
    if (maxValue === undefined) {
      maxValue = 100;
    }
  }
  if (minValue !== undefined && maxValue !== undefined && maxValue < minValue) {
    maxValue = minValue;
  }
  if (minValue !== undefined) {
    rangeData.minValue = minValue;
  }
  if (maxValue !== undefined) {
    rangeData.maxValue = maxValue;
  }

  const stepAttr = safeGetAttribute(inputElement, 'step');
  if (!stepAttr || stepAttr.toLowerCase() !== 'any') {
    const parsedStep = parseStrictHtmlFloat(stepAttr);
    rangeData.step =
        parsedStep !== undefined && parsedStep > 0 ? parsedStep : 1;
  }

  if (!isRedactedDecision(redactionDecision) &&
      Number.isFinite(inputElement.valueAsNumber)) {
    rangeData.currentValue = inputElement.valueAsNumber;
  }

  if (rangeData.minValue === undefined && rangeData.maxValue === undefined &&
      rangeData.currentValue === undefined && rangeData.step === undefined) {
    return undefined;
  }
  return rangeData;
}

function isAriaRangeAxRole(axRole?: AxRole): boolean {
  return axRole === AxRole.AX_ROLE_METER ||
      axRole === AxRole.AX_ROLE_PROGRESS_INDICATOR ||
      axRole === AxRole.AX_ROLE_SCROLL_BAR ||
      axRole === AxRole.AX_ROLE_SLIDER || axRole === AxRole.AX_ROLE_SPIN_BUTTON;
}

function getAriaRangeData(
    element: Element, axRole?: AxRole,
    styleCache?: StyleCache): PageContentRangeData|undefined {
  if (!isAriaRangeAxRole(axRole) || isTextSecurityMasked(element, styleCache)) {
    return undefined;
  }

  const rangeData: PageContentRangeData = {};
  const minValue =
      parseFiniteNumber(safeGetAttribute(element, 'aria-valuemin'));
  let maxValue = parseFiniteNumber(safeGetAttribute(element, 'aria-valuemax'));
  if (minValue !== undefined && maxValue !== undefined && maxValue < minValue) {
    maxValue = minValue;
  }
  if (minValue !== undefined) {
    rangeData.minValue = minValue;
  }
  if (maxValue !== undefined) {
    rangeData.maxValue = maxValue;
  }
  const currentValue =
      parseFiniteNumber(safeGetAttribute(element, 'aria-valuenow'));
  if (currentValue !== undefined) {
    rangeData.currentValue = currentValue;
  }

  if (rangeData.minValue === undefined && rangeData.maxValue === undefined &&
      rangeData.currentValue === undefined) {
    return undefined;
  }
  return rangeData;
}

/**
 * Checks whether the form control element may contain sensitive payment
 * information.
 *
 * Matches Blink's `MayContainSensitiveData` in
 * third_party/blink/renderer/modules/content_extraction/
 * ai_page_content_agent.cc.
 *
 * @param element The DOM element to check.
 * @return True if the form control may contain sensitive payments.
 */
function mayContainSensitivePayment(element: HTMLElement): boolean {
  const formControlType = getFormControlType(element);
  if (formControlType === undefined) {
    return false;
  }

  switch (formControlType) {
    case FormControlType.INPUT_EMAIL:
    case FormControlType.INPUT_MONTH:
    case FormControlType.INPUT_NUMBER:
    case FormControlType.INPUT_PASSWORD:
    case FormControlType.INPUT_SEARCH:
    case FormControlType.INPUT_TELEPHONE:
    case FormControlType.INPUT_TEXT:
    case FormControlType.INPUT_URL:
    case FormControlType.SELECT_ONE:
    case FormControlType.TEXT_AREA:
      return true;
    default:
      return false;
  }
}

/**
 * Checks whether the form control element may contain OTP information.
 *
 * Note: Includes `INPUT_PASSWORD` to mirror Blink's OTP extraction candidates
 * for 2FA forms that mask OTP digits. Password fields are prioritized and
 * processed first as `REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD` in
 * `getFormControlData`.
 *
 * @param element The DOM element to check.
 * @return True if the form control may contain OTP.
 */
function mayContainOtp(element: HTMLElement): boolean {
  const formControlType = getFormControlType(element);
  if (formControlType === undefined) {
    return false;
  }

  switch (formControlType) {
    case FormControlType.INPUT_NUMBER:
    case FormControlType.INPUT_PASSWORD:
    case FormControlType.INPUT_TELEPHONE:
    case FormControlType.INPUT_TEXT:
      return true;
    default:
      return false;
  }
}

/**
 * Checks whether geometry should be extracted for screenshot redaction
 * purposes (e.g. sensitive payment fields, OTP fields, password fields, or
 * iframes). Iframes are included if any redaction flag is enabled because their
 * geometries are required for coordinate translation during frame grafting.
 *
 * @param element The DOM element to check.
 * @param includeSensitivePaymentsForRedaction Whether sensitive payments
 *     redaction is enabled.
 * @param extractAutofillOtpRedactions Whether OTP redaction is enabled.
 * @param extractPasswordScreenshotRedactions Whether password screenshot
 *     redaction is enabled.
 * @param styleCache Optional cache for computed styles.
 * @return True if geometry should be extracted for redaction.
 */
function shouldExtractGeometryForRedaction(
    element: HTMLElement, includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    styleCache?: StyleCache): boolean {
  const tagName = getStandardTagName(element);
  if (tagName === TAG_IFRAME) {
    return includeSensitivePaymentsForRedaction ||
        extractAutofillOtpRedactions || extractPasswordScreenshotRedactions;
  }

  if (includeSensitivePaymentsForRedaction &&
      mayContainSensitivePayment(element)) {
    return true;
  }

  if (extractAutofillOtpRedactions && mayContainOtp(element)) {
    return true;
  }

  if (extractPasswordScreenshotRedactions &&
      isPasswordField(element, tagName, styleCache)) {
    return true;
  }

  return false;
}

/**
 * Extracts the relationships (rel attribute) from an anchor element.
 *
 * @param anchorElement The anchor element to extract relationships from.
 * @return An array of PageContentAnchorRel, defaulting to [RELATION_UNKNOWN] if
 *     none found.
 */
function getAnchorRel(anchorElement: HTMLAnchorElement|SVGAElement):
    PageContentAnchorRel[] {
  const rels = anchorElement.relList;
  if (!rels) {
    return [PageContentAnchorRel.RELATION_UNKNOWN];
  }

  const result: PageContentAnchorRel[] = [];
  if (rels.contains('noopener')) {
    result.push(PageContentAnchorRel.RELATION_NO_OPENER);
  }
  if (rels.contains('noreferrer')) {
    result.push(PageContentAnchorRel.RELATION_NO_REFERRER);
  }
  if (rels.contains('opener')) {
    result.push(PageContentAnchorRel.RELATION_OPENER);
  }
  if (rels.contains('privacy-policy')) {
    result.push(PageContentAnchorRel.RELATION_PRIVACY_POLICY);
  }
  if (rels.contains('terms-of-service')) {
    result.push(PageContentAnchorRel.RELATION_TERMS_OF_SERVICE);
  }

  if (result.length === 0) {
    result.push(PageContentAnchorRel.RELATION_UNKNOWN);
  }
  return result;
}

/**
 * Determines if an element is rendered in the top layer.
 *
 * @param element The element to check.
 * @return True if the element is rendered in the top layer, false otherwise.
 */
function isRenderedInTopLayer(element: HTMLElement): boolean {
  // 1. Open popovers. Use CSS.supports for browsers not supporting
  // :popover-open.
  if (CSS.supports('selector(:popover-open)') &&
      safeMatches(element, ':popover-open')) {
    return true;
  }

  // 2. Dialogs opened as modals.
  if (CSS.supports('selector(:modal)')) {
    if (safeMatches(element, ':modal')) {
      return true;
    }
  } else {
    // Fallback: check if it's an open dialog. Note: Without `:modal` support,
    // we cannot distinguish between `dialog.show()` (normal document flow) and
    // `dialog.showModal()` (top layer). This is a best-effort approximation.
    if (getStandardTagName(element) === TAG_DIALOG &&
        safeHasAttribute(element, ATTRIBUTE_OPEN_DIALOG)) {
      return true;
    }
  }

  // 3. Fullscreen element.
  const doc = safeOwnerDocument(element);
  return !!(
      doc &&
      (safeDocumentFullscreenElement(doc) === element ||
       safeDocumentWebkitFullscreenElement(doc) === element));
}

/**
 * Extracts form specific content attributes from a given DOM element.
 *
 * @param form The form element to process.
 * @return The populated PageContentFormData.
 */
function getFormData(form: HTMLFormElement): PageContentFormData {
  const formData: PageContentFormData = {};

  // Forms can contain nested elements with name="name" or name="action", which
  // pollute and override direct property access or standard methods on the
  // HTMLFormElement object (DOM stomping/clobbering). Bypassing direct calls
  // by going through prototypes ensures we retrieve original values safely.
  const formName = Element.prototype.getAttribute.call(form, ATTR_KEY_NAME);
  if (formName) {
    formData.formName = formName;
  }

  const actionGetter =
      Object
          .getOwnPropertyDescriptor(HTMLFormElement.prototype, ATTR_KEY_ACTION)
          ?.get;
  if (actionGetter) {
    try {
      formData.actionUrl = actionGetter.call(form);
    } catch (e) {
      // In case of invalid URLs, APC extraction on Blink ends up with an empty
      // string in the APC. See the wrapper here:
      // https://source.chromium.org/chromium/chromium/src/+/main:third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.cc;l=1132;drc=cd8f8edbd3e6254df081d9f9c3dd9a37d05bcfc6
      // and the mojo parsing here:
      // https://source.chromium.org/chromium/chromium/src/+/main:third_party/blink/renderer/platform/mojo/kurl_mojom_traits.h;l=19-22;drc=f74b62f9c21559b6cf0e079b0830a903026f6210
      formData.actionUrl = '';
    }
  }

  return formData;
}

/**
 * Checks if a given CSS overflow style value implies clipping or scrolling.
 *
 * @param overflow The overflow style value (e.g., 'hidden', 'scroll', 'auto').
 * @return True if the style implies clipping, false otherwise.
 */
function isClippedStyle(overflow: string): boolean {
  return overflow === STYLE_VALUE_HIDDEN || overflow === STYLE_VALUE_SCROLL ||
      overflow === STYLE_VALUE_AUTO || overflow === STYLE_VALUE_CLIP;
}

/**
 * Safely gets the computed style for an element.
 * Properly handles elements in cross-origin frames or same-origin iframes
 * by looking up the element's owner document's window object.
 *
 * This method uses a cache to store the computed style for the latest walked
 * node. This is done to avoid the performance hit of calling computedStyle
 * multiple times for the same element during a walk. If an element is not the
 * same as the latest walked node, the style is recomputed and cached.
 *
 * @param element The DOM element to get the style for.
 * @param styleCache The style cache to use for computing styles.
 * @return The CSSStyleDeclaration for the element, or undefined if no valid
 *     window exists.
 */
function getComputedStyleForElement(
    element: Element, styleCache?: StyleCache): CSSStyleDeclaration|undefined {
  // Use the cached style if available.
  if (styleCache && element === styleCache.lastStyledNode) {
    return styleCache.lastComputedStyle;
  }

  // Find the element window to compute the style for the element.
  let elementWindow: Window|null|undefined = styleCache?.window;
  if (!elementWindow) {
    const ownerDoc = safeOwnerDocument(element);
    elementWindow = ownerDoc ? safeDocumentDefaultView(ownerDoc) : null;

    // Fallback to the global window only if the element belongs to the same
    // document that the script is currently executing in. This prevents
    // erroneously computing styles using the parent frame's window for elements
    // inside a same-origin iframe that might have lost their defaultView.
    if (!elementWindow && ownerDoc === document) {
      elementWindow = window;
    }
  }

  let style: CSSStyleDeclaration|undefined = undefined;
  if (elementWindow) {
    style = elementWindow.getComputedStyle(element);
  }

  if (styleCache) {
    styleCache.lastStyledNode = element;
    styleCache.lastComputedStyle = style;
  }
  return style;
}

/**
 * Returns the viewport rectangle for the given document.
 * This represents the visible portion of the page content.
 *
 * @param doc The document to get the viewport rectangle for.
 * @return The viewport rectangle.
 */
function getViewportRect(doc: Document): Rect {
  // On WebKit iOS, `getBoundingClientRect()` and the tab screenshot reflect the
  // visual viewport, while `clientWidth` and `clientHeight` reflect the
  // unzoomed layout viewport. Use `window.visualViewport` for the main frame so
  // the viewport rectangle matches the visible area and screenshot when zoomed.
  const visualViewport = (doc === document && window === window.top) ?
      window.visualViewport :
      null;
  const visualViewportWidth = visualViewport?.width;
  const visualViewportHeight = visualViewport?.height;
  if (typeof visualViewportWidth === 'number' &&
      Number.isFinite(visualViewportWidth) && visualViewportWidth > 0 &&
      typeof visualViewportHeight === 'number' &&
      Number.isFinite(visualViewportHeight) && visualViewportHeight > 0) {
    return createRect(0, 0, visualViewportWidth, visualViewportHeight);
  }
  // Using clientWidth/Height instead of window.innerWidth/Height to exclude
  // scrollbars, which is more consistent with how Blink calculates the
  // viewport area. In quirks mode ('BackCompat'), the layout viewport is the
  // client size of `body` rather than `documentElement`, which is the whole
  // `<html>` box.
  const docElement = safeDocumentElement(doc);
  const viewportElement = safeDocumentCompatMode(doc) === 'BackCompat' ?
      (safeDocumentBody(doc) ?? docElement) :
      docElement;
  if (!viewportElement) {
    return createRect(0, 0, 0, 0);
  }
  return createRect(
      0, 0, safeClientWidth(viewportElement),
      safeClientHeight(viewportElement));
}

/**
 * Returns the geometry of a node that stands for the viewport, like Blink's
 * `LayoutView` root node.
 *
 * @param viewportBox The enclosing rect of the viewport.
 * @return The geometry covering the viewport.
 */
function createViewportGeometry(viewportBox: Rect): PageContentGeometry {
  // Blink's viewport style is always `position: absolute`, whatever the
  // position of `body`.
  const geometry: PageContentGeometry = {
    outerBoundingBox: {...viewportBox},
    cssPosition: PageContentCssPosition.ABSOLUTE,
  };
  // Like `addNodeGeometry()`, empty visible boxes are omitted.
  if (viewportBox.width > 0 && viewportBox.height > 0) {
    geometry.visibleBoundingBox = {...viewportBox};
  }
  return geometry;
}

/**
 * Determines if an element should be treated as a generic container.
 * This is a fallback classification for elements that don't match specific
 * types but have structural significance (e.g., scrolling, positioning, or
 * interesting ARIA semantics in actionable mode).
 *
 * @param element The element to check.
 * @param interactiveNodeIds The set of interactive node IDs.
 * @param interactionInfo The pre-calculated interaction info for the element.
 * @param annotatedRoles The annotated roles for the element.
 * @param ariaRole The pre-calculated explicit ARIA role (populated only in
 *     actionable mode).
 * @param ariaLabel The pre-calculated explicit ARIA label (populated only in
 *     actionable mode).
 * @param styleCache The style cache to use for computing styles.
 * @return True if the element is a generic container, false otherwise.
 */
function isGenericContainer(
    element: HTMLElement, interactiveNodeIds: InteractiveNodeIds,
    interactionInfo: PageContentNodeInteractionInfo|undefined,
    annotatedRoles: PageContentAnnotatedRole[], ariaRole: AxRole|undefined,
    ariaLabel: string|undefined, styleCache?: StyleCache): boolean {
  // Check if the element is an interactive node.
  const nodeId = getNodeId(element);
  const tagName = getStandardTagName(element);
  if (nodeId !== null && interactiveNodeIds.has(nodeId)) {
    return true;
  }

  // Elements with annotated roles are considered generic containers.
  if (annotatedRoles.length > 0) {
    return true;
  }

  // A <figure> element is a semantic container for self-contained content, like
  // images or diagrams, making it a generic container.
  if (tagName === TAG_FIGURE) {
    return true;
  }

  // Elements with fixed or sticky positioning are removed from the normal flow
  // and often act as containers for UI elements like headers or sidebars.
  const ownerDoc = safeOwnerDocument(element);
  const windowObj = ownerDoc ? safeDocumentDefaultView(ownerDoc) : null;
  if (!windowObj) {
    return false;
  }

  // Treat as container if we extracted interaction info (e.g. it's scrollable,
  // clickable, focusable, or has explicit disabled semantics like
  // aria-disabled, cursor: not-allowed, or disabled). Elements with only
  // pointer-events: none without other semantics should not be preserved as
  // generic containers.
  if (interactionInfo) {
    const hasOtherDisabledReasons =
        interactionInfo.interactionDisabledReasons.some(reason => {
          return reason !==
              PageContentInteractionDisabledReason.POINTER_EVENTS_NONE;
        });
    if (interactionInfo.scrollerInfo ||
        interactionInfo.clickabilityReasons.length > 0 ||
        interactionInfo.isFocusable || hasOtherDisabledReasons) {
      return true;
    }
  }

  // In actionable mode (when `ariaRole` / `ariaLabel` are provided), preserve
  // elements with a non-empty explicit ARIA label or an explicit ARIA role,
  // excluding presentational (`role="none"` / `role="presentation"`) and
  // generic (`role="generic"`) wrappers. Matches Blink's
  // `ShouldSkipSingleNode()`.
  if (ariaLabel) {
    return true;
  }
  if (ariaRole !== undefined && ariaRole !== AxRole.AX_ROLE_UNKNOWN &&
      ariaRole !== AxRole.AX_ROLE_NONE &&
      ariaRole !== AxRole.AX_ROLE_GENERIC_CONTAINER) {
    return true;
  }

  const style = getComputedStyleForElement(element, styleCache);
  if (isTableSectionOrCaptionDisplay(style?.display)) {
    return false;
  }

  const position = style?.position;
  if (position === ATTR_POSITION_FIXED || position === ATTR_POSITION_STICKY) {
    return true;
  }

  if (isRenderedInTopLayer(element)) {
    return true;
  }

  // Scrollable elements act as containers because they create a new
  // visual context for their content, handling overflow.
  // Note: 'hidden' is included because elements with overflow: hidden
  // also establish a new block formatting context and manage overflow,
  // preventing content from leaking out of their visually defined boundaries.
  const overflowX = style?.overflowX || '';
  const overflowY = style?.overflowY || '';
  if (isClippedStyle(overflowX) || isClippedStyle(overflowY)) {
    return true;
  }

  return false;
}

/**
 * Extracts scroller information from an element if it is scrollable.
 *
 * @param element The element to check.
 * @param style The computed style of the element.
 * @return The PageContentScrollerInfo or undefined if not scrollable.
 */
function getScrollerInfo(
    element: HTMLElement,
    style: CSSStyleDeclaration|undefined): PageContentScrollerInfo|undefined {
  if (!style) {
    return undefined;
  }
  const overflowX = style.overflowX;
  const overflowY = style.overflowY;

  const isScrollableX =
      overflowX === STYLE_VALUE_SCROLL || overflowX === STYLE_VALUE_AUTO;
  const isScrollableY =
      overflowY === STYLE_VALUE_SCROLL || overflowY === STYLE_VALUE_AUTO;

  // We consider it a scroller if configured to scroll AND there is overflow
  // (scrollHeight > clientHeight), OR if 'scroll' is forced.
  // Blink's logic `ScrollsOverflow` checks overflow style.
  if (!isScrollableX && !isScrollableY) {
    return undefined;
  }

  const scrollLeft = safeScrollLeft(element);
  const scrollTop = safeScrollTop(element);
  const clientWidth = safeClientWidth(element);
  const clientHeight = safeClientHeight(element);
  const scrollWidth = safeScrollWidth(element);
  const scrollHeight = safeScrollHeight(element);

  // Make sure to call element.clientWidth before element.scrollWidth.
  // This will guide the layout engine to perform the shallow layout first
  // and then the deep layout calculation.
  const visibleArea =
      createRect(scrollLeft, scrollTop, clientWidth, clientHeight);

  // Populate bounds.
  // Scrolling bounds = whole content size.
  const scrollingBounds = {
    width: scrollWidth,
    height: scrollHeight,
  };

  return {
    scrollingBounds,
    visibleArea,
    userScrollableHorizontal: isScrollableX && (scrollWidth > clientWidth),
    userScrollableVertical: isScrollableY && (scrollHeight > clientHeight),
  };
}

/**
 * Checks if the element uses a pointer cursor, either via explicit CSS styling
 * or default desktop User-Agent styling (e.g. <a> and <area> links with href).
 *
 * @param element The DOM element to check.
 * @param tagName The standard tag name of the element.
 * @param style The computed style of the element.
 * @param styleCache The style cache to use for computing parent styles.
 * @return True if the element uses a pointer cursor and did not inherit it.
 */
function hasPointerCursor(
    element: Element, tagName: string, style?: CSSStyleDeclaration,
    styleCache?: StyleCache): boolean {
  // Links with `href` use pointer cursors by default unless explicitly
  // disabled.
  const isLink = (tagName === TAG_A || tagName === TAG_AREA) &&
      safeHasAttribute(element, ATTR_KEY_HREF);
  if (isLink) {
    return !style?.cursor || style.cursor === ATTR_VALUE_CURSOR_AUTO ||
        style.cursor === ATTR_VALUE_CURSOR_POINTER;
  }

  // Non-link elements only qualify if their computed cursor is `pointer`.
  if (style?.cursor !== ATTR_VALUE_CURSOR_POINTER) {
    return false;
  }

  // Explicit inline style on this element takes precedence over inheritance.
  const hasInlinePointer = 'style' in element &&
      (element as HTMLElement).style?.cursor === ATTR_VALUE_CURSOR_POINTER;
  if (hasInlinePointer) {
    return true;
  }

  // Suppress elements that merely inherit `cursor: pointer` from their parent.
  const parent = safeParentElement(element);
  const parentHasPointer = parent &&
      getComputedStyleForElement(parent, styleCache)?.cursor ===
          ATTR_VALUE_CURSOR_POINTER;
  return !parentHasPointer;
}

/**
 * Computes the interaction info for the element.
 *
 * @param element The element to process.
 * @param actionableMode Whether to extract actionable interaction info.
 * @param hasCanvas Whether there is a canvas element on the page.
 * @param styleCache The style cache to use for computing styles.
 * @return The populated PageContentNodeInteractionInfo or undefined if none.
 */
function getNodeInteractionInfo(
    element: HTMLElement, actionableMode: boolean, hasCanvas: boolean,
    styleCache?: StyleCache): PageContentNodeInteractionInfo|undefined {
  const interactionInfo: PageContentNodeInteractionInfo = {
    clickabilityReasons: [],
    isDisabled: false,
    interactionDisabledReasons: [],
    isFocusable: false,
  };

  // If we are not in actionable mode and there is no canvas, we can skip
  // everything. This assumes that scroller info is only used to compute the
  // canvas heavy heuristic.
  if (!actionableMode && !hasCanvas) {
    return undefined;
  }

  const style = getComputedStyleForElement(element, styleCache);

  // Scroller Info.
  const scrollerInfo = getScrollerInfo(element, style);
  if (scrollerInfo) {
    interactionInfo.scrollerInfo = scrollerInfo;
  }

  // Just return the scroller info when not in actionable mode.
  if (!actionableMode) {
    return scrollerInfo ? interactionInfo : undefined;
  }

  // TODO(crbug.com/486460634): Double check that everything is there to support
  // actionable mode.

  const interactionDisabledReasons = interactionInfo.interactionDisabledReasons;

  // Disabled Check.
  let isDisabled = false;
  // Check 'disabled' property for form elements.
  // Note: we cast to any because the 'disabled' property is not on HTMLElement
  // but specific subclasses like HTMLInputElement, HTMLButtonElement, etc.
  if ('disabled' in element &&
      (element as HtmlElementWithDisabled).disabled === true) {
    interactionDisabledReasons.push(
        PageContentInteractionDisabledReason.DISABLED);
    isDisabled = true;
  }
  // Check aria-disabled.
  if (safeGetAttribute(element, ATTR_KEY_ARIA_DISABLED) === ATTR_VALUE_TRUE) {
    interactionDisabledReasons.push(
        PageContentInteractionDisabledReason.ARIA_DISABLED);
    isDisabled = true;
  }
  // Check cursor: not-allowed.
  if (style?.cursor === ATTR_VALUE_CURSOR_NOT_ALLOWED) {
    interactionDisabledReasons.push(
        PageContentInteractionDisabledReason.CURSOR_NOT_ALLOWED);
  }
  // Check pointer-events: none and inert subtrees.
  const isPointerEventsNone =
      style?.pointerEvents === ATTR_VALUE_POINTER_EVENTS_NONE ||
      isElementInert(element);
  if (isPointerEventsNone) {
    interactionDisabledReasons.push(
        PageContentInteractionDisabledReason.POINTER_EVENTS_NONE);
  }
  interactionInfo.isDisabled = isDisabled;

  // Early return if pointer-events: none blocks input interaction, matching
  // Blink. Skipping positive clickability computation avoids computing signals
  // that can never be dispatched, and prevents unspecialized containers from
  // surviving.
  if (isPointerEventsNone) {
    return interactionDisabledReasons.length > 0 ? interactionInfo : undefined;
  }

  const clickabilityReasons = interactionInfo.clickabilityReasons;

  const tagName = getStandardTagName(element);
  // Form Controls.
  if ([TAG_BUTTON, TAG_INPUT, TAG_SELECT, TAG_TEXTAREA].includes(tagName)) {
    clickabilityReasons.push(PageContentClickabilityReason.CLICKABLE_CONTROL);
  }

  // Event handlers.
  // Unfortunately we can't easily detect event listeners added via
  // addEventListener. However we can detect inline handler attributes.
  if (safeHasAttribute(element, ATTR_KEY_ONCLICK)) {
    clickabilityReasons.push(PageContentClickabilityReason.CLICK_EVENTS);
  }
  if (safeHasAttribute(element, ATTR_KEY_ONMOUSEDOWN) ||
      safeHasAttribute(element, ATTR_KEY_ONMOUSEUP)) {
    clickabilityReasons.push(PageContentClickabilityReason.MOUSE_CLICK);
  }
  if (safeHasAttribute(element, ATTR_KEY_ONMOUSEENTER)) {
    clickabilityReasons.push(PageContentClickabilityReason.MOUSE_ENTER);
  }
  if (safeHasAttribute(element, ATTR_KEY_ONMOUSEOVER)) {
    clickabilityReasons.push(PageContentClickabilityReason.MOUSE_OVER);
  }
  if (safeHasAttribute(element, ATTR_KEY_ONKEYDOWN) ||
      safeHasAttribute(element, ATTR_KEY_ONKEYUP) ||
      safeHasAttribute(element, ATTR_KEY_ONKEYPRESS)) {
    clickabilityReasons.push(PageContentClickabilityReason.KEY_EVENTS);
  }

  // Pointer Cursor.
  if (hasPointerCursor(element, tagName, style, styleCache)) {
    clickabilityReasons.push(PageContentClickabilityReason.CURSOR_POINTER);
  }

  // Editable.
  if (safeIsContentEditable(element) || tagName === TAG_TEXTAREA ||
      (tagName === TAG_INPUT &&
       ![CHECKBOX_TYPE, RADIO_TYPE, RANGE_TYPE, COLOR_TYPE, FILE_TYPE,
         IMAGE_TYPE, SUBMIT_TYPE, RESET_TYPE, BUTTON_TYPE]
            .includes((element as HTMLInputElement).type))) {
    clickabilityReasons.push(PageContentClickabilityReason.EDITABLE);
  }

  // Aria Role that imply interactivity.
  const role = safeGetAttribute(element, ATTR_KEY_ROLE);
  if (role) {
    const axRole = getAXRoleForAriaRole(role);
    if (INTERACTIVE_AX_ROLES.has(axRole)) {
      clickabilityReasons.push(PageContentClickabilityReason.ARIA_ROLE);
    }
  }

  // Aria Properties.
  if (safeHasAttribute(element, ATTR_KEY_ARIA_HASPOPUP)) {
    clickabilityReasons.push(PageContentClickabilityReason.ARIA_HAS_POPUP);
  }

  const ariaExpanded = safeGetAttribute(element, ATTR_KEY_ARIA_EXPANDED);
  if (ariaExpanded === ATTR_VALUE_TRUE) {
    clickabilityReasons.push(PageContentClickabilityReason.ARIA_EXPANDED_TRUE);
  } else if (ariaExpanded === ATTR_VALUE_FALSE) {
    clickabilityReasons.push(PageContentClickabilityReason.ARIA_EXPANDED_FALSE);
  }

  // Tab Index.
  if (safeHasAttribute(element, ATTR_KEY_TABINDEX)) {
    clickabilityReasons.push(PageContentClickabilityReason.TAB_INDEX);
  }

  // Autocomplete.
  if (safeHasAttribute(element, ATTR_KEY_AUTOCOMPLETE)) {
    clickabilityReasons.push(PageContentClickabilityReason.AUTOCOMPLETE);
  }

  // Focusable.
  // A rough check: tabIndex >= 0 (e.g. implicitly focusable or explicit >= 0)
  // OR the element has a tabindex attribute (making it focusable efficiently if
  // -1). This avoids marking every single element as focusable since existing
  // HTMLElement.tabIndex defaults to -1 for non-focusable elements.
  // We also check for contenteditable which makes elements focusable even
  // without tabIndex.
  // For anchors and area elements, they must have an href to be implicitly
  // focusable.
  const isAnchorOrArea = tagName === TAG_A || tagName === TAG_AREA;
  const isImplicitlyFocusable = isAnchorOrArea ?
      safeHasAttribute(element, ATTR_KEY_HREF) :
      safeTabIndex(element) >= 0;

  if (!isDisabled && isVisibilityVisible(style) &&
      (isImplicitlyFocusable || safeHasAttribute(element, ATTR_KEY_TABINDEX) ||
       safeIsContentEditable(element))) {
    interactionInfo.isFocusable = true;
  }

  // Only assign if we found something relevant.
  if (interactionInfo.scrollerInfo || clickabilityReasons.length > 0 ||
      interactionInfo.interactionDisabledReasons.length > 0 ||
      interactionInfo.isFocusable) {
    return interactionInfo;
  }
  return undefined;
}

/**
 * Extracts media data from the document.
 *
 * @param document The document to extract data from.
 * @return The populated PageContentMediaData or undefined if no relevant media
 *     found.
 */
function extractMediaData(document: Document): PageContentMediaData|undefined {
  const mediaElements = Array.from(documentQuerySelectorAllMethod.call(
                            document, 'video, audio')) as HTMLMediaElement[];

  if (mediaElements.length === 0) {
    return undefined;
  }

  // Heuristic: Prefer the first playing media, otherwise the first one with a
  // valid duration.
  // TODO(crbug.com/489666605): Improve selection heuristic to match Blink's
  // WebMediaSessionManager logic if possible.
  let selectedMedia = mediaElements.find(m => !m.paused && !m.ended);
  if (!selectedMedia) {
    selectedMedia =
        mediaElements.find(m => !isNaN(m.duration) && m.duration > 0);
  }

  if (!selectedMedia) {
    return undefined;
  }

  const durationMilliseconds =
      Math.floor(selectedMedia.duration * SECOND_TO_MS_RATIO);
  const currentPositionMilliseconds =
      Math.floor(selectedMedia.currentTime * SECOND_TO_MS_RATIO);

  // Duration and current position are required for proto and must be a valid
  // finite number.
  if (!Number.isFinite(durationMilliseconds) ||
      !Number.isFinite(currentPositionMilliseconds)) {
    return undefined;
  }

  const tagName = getStandardTagName(selectedMedia);
  let mediaDataType = PageContentMediaType.MEDIA_DATA_TYPE_UNKNOWN;
  if (tagName === TAG_VIDEO) {
    mediaDataType = PageContentMediaType.MEDIA_DATA_TYPE_VIDEO;
  } else if (tagName === TAG_AUDIO) {
    mediaDataType = PageContentMediaType.MEDIA_DATA_TYPE_AUDIO;
  }

  return {
    mediaDataType,
    durationMilliseconds,
    currentPositionMilliseconds,
    isPlaying: !selectedMedia.paused && !selectedMedia.ended,
  };
}

/**
 * Gets the DOM node ID of the currently focused element in the document.
 *
 * @param document The document to extract data from.
 * @return The DOM node ID of the focused element, or undefined if none.
 */
function getFocusedNodeId(document: Document): number|undefined {
  const activeElement = safeDocumentActiveElement(document);
  if (activeElement) {
    const id = getOrCreateNodeId(activeElement);
    if (id !== null) {
      return id;
    }
  }
  return undefined;
}

// Returns the final selection offset after the DOM walk completes.
function finalizeSelectionOffset(
    collapsedOffset: number|undefined, node: PageContentNode|undefined,
    rawOffset: number): number {
  // Endpoint was an element (not a text node), collapsed to empty, or skipped.
  if (collapsedOffset === undefined) {
    return rawOffset;
  }
  // `trimTrailingSpace` may have trimmed a trailing space after recording.
  const len = node?.contentAttributes.textInfo?.textContent.length;
  return len === undefined ? collapsedOffset : Math.min(collapsedOffset, len);
}

/**
 * Extracts the frame interaction info (selection).
 *
 * @param document The document to extract data from.
 * @param selectionOffsets Collapsed offsets recorded during the DOM walk, if
 *     an active selection endpoint fell inside an emitted text node.
 * @return The populated PageContentFrameInteractionInfo.
 */
function extractFrameInteractionInfo(
    document: Document, selectionOffsets?: SelectionOffsetTracker):
    PageContentFrameInteractionInfo {
  const frameInteractionInfo: PageContentFrameInteractionInfo = {};

  const focusedId = getFocusedNodeId(document);
  if (focusedId !== undefined) {
    frameInteractionInfo.focusedDomNodeId = focusedId;
  }

  const selection = documentGetSelectionMethod.call(document);
  if (selection && selection.rangeCount > 0 && !selection.isCollapsed) {
    const range = selection.getRangeAt(0);

    const startNodeId = getOrCreateNodeId(range.startContainer);
    const endNodeId = getOrCreateNodeId(range.endContainer);

    if (endNodeId !== null && startNodeId !== null) {
      frameInteractionInfo.selection = {
        startDomNodeId: startNodeId,
        startOffset: finalizeSelectionOffset(
            selectionOffsets?.startOffset, selectionOffsets?.startNode,
            range.startOffset),
        endDomNodeId: endNodeId,
        endOffset: finalizeSelectionOffset(
            selectionOffsets?.endOffset, selectionOffsets?.endNode,
            range.endOffset),
        selectedText: selection.toString(),
      };
    }
  }
  return frameInteractionInfo;
}

// Context for paid content extraction.
interface PaidContentExtractionContext {
  /** Whether the paid content extraction is enabled. */
  extractPaidContent: boolean;
  /** Whether to attempt to fix malformed paid content JSON. */
  attemptPaidContentJsonFixing: boolean;
  /** Whether the page contains paid content. */
  containsPaidContent: boolean;
  /** The set of DOM nodes verified as paid content. */
  paidNodes: Set<Node>;
}

/**
 * Parses the `hasPart` field of a schema.org object and populates the
 * `paidNodes` set with elements matching the `cssSelector` of `WebPageElement`s
 * that are not accessible for free.
 *
 * @param document The document to query.
 * @param hasPart The `hasPart` value from the JSON-LD object.
 * @param paidNodes The set to populate with paid content nodes.
 */
function extractPaidNodesFromHasPart(
    document: Document, hasPart: unknown, paidNodes: Set<Node>) {
  if (!hasPart) {
    return;
  }
  const hasPartsArray = Array.isArray(hasPart) ? hasPart : [hasPart];
  for (const part of hasPartsArray) {
    if (typeof part !== 'object' || part === null) {
      continue;
    }

    const partRecord = part as Record<string, unknown>;
    if (partRecord[SCHEMA_PART_TYPE_KEY] !==
        SCHEMA_PART_WEB_PAGE_ELEMENT_TYPE) {
      continue;
    }

    const partIsFree = partRecord[SCHEMA_IS_ACCESSIBLE_FOR_FREE_KEY];
    // Blink's ObjectValuePresentAndFalse explicitly checks boolean false,
    // or strings "false" and "False". We mirror that exact behavior here
    // rather than fully normalizing to lowercase.
    if (partIsFree !== false && partIsFree !== 'false' &&
        partIsFree !== 'False') {
      continue;
    }

    const selector = partRecord[SCHEMA_PART_CSS_SELECTOR_KEY];
    if (typeof selector !== 'string') {
      continue;
    }

    try {
      // document.querySelectorAll throws a DOMException if the selector is
      // invalid. We catch it to avoid crashing the extraction process.
      const elements = documentQuerySelectorAllMethod.call(document, selector);
      for (const el of Array.from(elements)) {
        paidNodes.add(el);
      }
    } catch (e) {
      // Ignore invalid css selectors.
    }
  }
}

/**
 * Helper function to parse JSON, with fallbacks for common syntax errors.
 * Mirrors Blink's ParsePaidContentJSON logic.
 *
 * @param jsonString The raw JSON string.
 * @param attemptPaidContentJsonFixing Whether to attempt fixing malformed JSON.
 * @return The parsed JSON object or null if parsing completely fails.
 */
function parsePaidContentJson(
    jsonString: string, attemptPaidContentJsonFixing: boolean): any|null {
  try {
    // Fast path: Try parsing the standard JSON first.
    // This handles well-formed JSON without regex performance hits or string
    // corruption.
    return JSON.parse(jsonString);
  } catch (e) {
    // Ignore error, proceed to slow path if enabled.
  }

  if (!attemptPaidContentJsonFixing) {
    return null;
  }

  // Slow path: Fallback for malformed JSON seen in the wild.
  // The JSON provided by some websites has unescaped newlines or trailing
  // commas. This regex is a best-effort recovery.
  let sanitizedText = jsonString.replace(NEWLINE_REGEX, ' ');
  sanitizedText = sanitizedText.replace(TRAILING_COMMA_REGEX, '$1');
  try {
    return JSON.parse(sanitizedText);
  } catch (fallbackError) {
    // Both fast path and slow path failed.
    return null;
  }
}

/**
 * Checks if the document contains paid content by inspecting ld+json metadata
 * or microdata fallbacks and builds a set of exact matched DOM nodes.
 *
 * @param document The document to check.
 * @return An object containing the global boolean flag and a Set of specific
 *         DOM nodes annotated as paid content.
 */
function extractContainsPaidContent(
    document: Document, extractPaidContent: boolean,
    attemptPaidContentJsonFixing: boolean): PaidContentExtractionContext {
  const extractionContext: PaidContentExtractionContext = {
    extractPaidContent,
    attemptPaidContentJsonFixing,
    containsPaidContent: false,
    paidNodes: new Set<Node>(),
  };

  if (!extractPaidContent) {
    // Return an unfilled context if paid content extraction is not enabled,
    // meaning paid content will not be taken into account.
    return extractionContext;
  }

  const head = safeDocumentHead(document);
  if (!head) {
    return extractionContext;
  }

  const scripts = head.querySelectorAll('script[type="application/ld+json"]');
  for (const script of Array.from(scripts)) {
    if (!script.textContent) {
      continue;
    }

    const obj =
        parsePaidContentJson(script.textContent, attemptPaidContentJsonFixing);

    if (typeof obj !== 'object' || obj === null || Array.isArray(obj)) {
      // Skip any JSON value that isn't a dictionary object.
      continue;
    }

    // Check for "schema.org" in "@context".
    const jsonContext = obj[SCHEMA_CONTEXT_KEY];
    if (typeof jsonContext !== 'string' ||
        !jsonContext.includes(SCHEMA_ORG_IDENTIFIER)) {
      continue;
    }

    // Check for isAccessibleForFree=false or "false" or "False".
    const isAccessibleForFree = obj[SCHEMA_IS_ACCESSIBLE_FOR_FREE_KEY];
    // Blink's ObjectValuePresentAndFalse explicitly checks boolean false,
    // or strings "false" and "False". We mirror that exact behavior here
    // rather than fully normalizing to lowercase.
    if (isAccessibleForFree !== false && isAccessibleForFree !== 'false' &&
        isAccessibleForFree !== 'False') {
      continue;
    }

    extractionContext.containsPaidContent = true;

    // Check for hasPart with cssSelector.
    extractPaidNodesFromHasPart(
        document, obj[SCHEMA_HAS_PART_KEY], extractionContext.paidNodes);

    if (extractionContext.paidNodes.size > 0) {
      // Nodes mapped explicitly via cssSelector, no need to fallback.
      return extractionContext;
    }

    // We successfully parsed the JSON but found no specific CSS
    // selectors. By Blink's rules, we exit tracking as true but
    // fallthrough the inner loop to potentially trigger microdata
    // fallback for node linking.
    break;
  }

  // Fallback: If no valid cssSelector mappings were found, query the document
  // for <meta itemprop="isAccessibleForFree" content="false"> metadata.
  if (extractionContext.paidNodes.size === 0) {
    const paidMetaTags = documentQuerySelectorAllMethod.call(
        document,
        `meta[itemprop="${
            SCHEMA_IS_ACCESSIBLE_FOR_FREE_KEY}"][content="false" i]`);
    if (paidMetaTags.length > 0) {
      extractionContext.containsPaidContent = true;
      for (const meta of Array.from(paidMetaTags)) {
        const parent = safeParentElement(meta);
        if (parent) {
          extractionContext.paidNodes.add(parent);
        }
      }
    }
  }

  return extractionContext;
}

// TODO(crbug.com/468854910): Add missing fields for PageContentFrameData:
// popup (if possible).
/**
 * Extracts data about the frame/document.
 *
 * @param document The document to extract data from.
 * @param paidContentResult The pre-extracted paid content data.
 * @return The populated PageContentFrameData.
 */
function extractFrameData(
    document: Document, paidContentContext: PaidContentExtractionContext,
    selectionOffsets?: SelectionOffsetTracker): PageContentFrameData {
  const frameData: PageContentFrameData = {
    frameInteractionInfo: {},
    metaData: [],
    title: safeDocumentTitle(document) || '',
    sourceUrl: safeDocumentUrl(document),
  };

  frameData.containsPaidContent = paidContentContext.containsPaidContent;

  frameData.frameInteractionInfo =
      extractFrameInteractionInfo(document, selectionOffsets);
  frameData.mediaData = extractMediaData(document);
  frameData.isFocusedDocument = isDeepestFocusedDocument(document);

  return frameData;
}

/**
 * Parses a CSS color string and returns it as a packed ARGB uint32.
 * Supported formats: rgb(r, g, b), rgba(r, g, b, a).
 * Returns undefined if the color string is invalid.
 *
 * @param colorString The CSS color string to parse.
 * @return The packed color value ((a << 24) | (r << 16) | (g << 8) | b).
 */
function parseCssColor(colorString: string): number|undefined {
  if (!colorString) {
    return undefined;
  }

  // Handle rgb(r, g, b).
  const rgbMatch = colorString.match(/^rgb\(\s*(\d+),\s*(\d+),\s*(\d+)\s*\)$/);
  if (rgbMatch) {
    const r = parseInt(rgbMatch[1]!, 10);
    const g = parseInt(rgbMatch[2]!, 10);
    const b = parseInt(rgbMatch[3]!, 10);
    // Fully opaque alpha = 255
    return ((0xFF << 24) | ((r & 0xFF) << 16) | ((g & 0xFF) << 8) |
            (b & 0xFF)) >>>
        0;
  }

  // Handle rgba(r, g, b, a).
  const rgbaMatch =
      colorString.match(/^rgba\(\s*(\d+),\s*(\d+),\s*(\d+),\s*([\d.]+)\s*\)$/);
  if (rgbaMatch) {
    const r = parseInt(rgbaMatch[1]!, 10);
    const g = parseInt(rgbaMatch[2]!, 10);
    const b = parseInt(rgbaMatch[3]!, 10);
    const a = Math.round(parseFloat(rgbaMatch[4]!) * 255);
    return (((a & 0xFF) << 24) | ((r & 0xFF) << 16) | ((g & 0xFF) << 8) |
            (b & 0xFF)) >>>
        0;
  }

  return undefined;
}

/**
 * Applies text transform and masking to the text content.
 * Matches Blink's LayoutText::TransformedText() behavior.
 *
 * @param text The original text content.
 * @param style The computed style of the parent element.
 * @return The transformed and masked text.
 */
function applyTextTransformAndMasking(
    text: string, style: CSSStyleDeclaration): string {
  let maskedText = text;

  // 1. Text Transform
  const transform = style.textTransform;
  if (transform) {
    if (transform === ATTR_TRANSFORM_UPPERCASE) {
      maskedText = maskedText.toUpperCase();
    } else if (transform === ATTR_TRANSFORM_LOWERCASE) {
      maskedText = maskedText.toLowerCase();
    } else if (transform === ATTR_TRANSFORM_CAPITALIZE) {
      maskedText = maskedText.replace(
          TEXT_TRANSFORM_CAPITALIZE_REGEX, (char) => char.toUpperCase());
    }
  }

  // 2. Text Masking (-webkit-text-security).
  // This property is not in the standard CSSStyleDeclaration type.
  const masking = (style as any).webkitTextSecurity;
  if (masking && masking !== ATTR_MASKING_NONE) {
    let maskChar = TEXT_MASKING_CHAR_DISC;
    if (masking === ATTR_MASKING_CIRCLE) {
      maskChar = TEXT_MASKING_CHAR_CIRCLE;
    } else if (masking === ATTR_MASKING_SQUARE) {
      maskChar = TEXT_MASKING_CHAR_SQUARE;
    }
    return maskChar.repeat(MASKED_TEXT_LENGTH);
  }

  return maskedText;
}

/**
 * Generates text attributes for `textContent` styled by `stylingElement`.
 *
 * @param textContent The raw text string to process.
 * @param stylingElement The element providing computed text styles.
 * @param styleCache The style cache to use for computing styles.
 * @return The populated PageContentAttributes or null if content is empty or
 *     collapsible whitespace.
 */
function getTextAttributes(
    textContent: string, stylingElement: Element,
    styleCache?: StyleCache): PageContentAttributes|null {
  if (!textContent) {
    return null;
  }

  const style = getComputedStyleForElement(stylingElement, styleCache);
  if (!style) {
    return null;
  }
  if (activePreserveRenderedWhitespace) {
    const whiteSpace = style.whiteSpace;
    const preserves = preservesWhitespace(whiteSpace);
    let collapsed = collapseInlineText(
        textContent, whiteSpace, /*stripLeadingSpace=*/ true, preserves);
    if (!preserves && collapsed.endsWith(' ')) {
      collapsed = collapsed.slice(0, -1);
    }
    if (!collapsed) {
      return null;
    }
    const maskedText = applyTextTransformAndMasking(collapsed, style);
    return createTextAttributesFromStyle(
        maskedText, style, styleCache, preserves);
  }
  const maskedText = applyTextTransformAndMasking(textContent, style);

  if (maskedText.trim().length === 0) {
    // TODO(crbug.com/480945289): Use the white-space-collapse style when
    // deemed safe to use.
    // Handle "whitespace-only" (as per CSS spec : \n, \t, \s) text content.
    const whiteSpace = style.whiteSpace;
    if ([ATTR_WHITESPACE_NORMAL, ATTR_WHITESPACE_NOWRAP].includes(whiteSpace)) {
      // Whitespace-only text content that is all collapsed is not interesting.
      return null;
    }
  }

  return createTextAttributesFromStyle(
      maskedText, style, styleCache, /*preserves=*/ false);
}

// Builds `PageContentAttributes` from already-processed text and fetched style
// (shared by `getTextAttributes` and `createTextContentNode`).
function createTextAttributesFromStyle(
    textContent: string, style: CSSStyleDeclaration, styleCache?: StyleCache,
    preserves = activePreserveRenderedWhitespace &&
        preservesWhitespace(style.whiteSpace)): PageContentAttributes {
  const weight = style.fontWeight;
  const hasEmphasis = weight === 'bold' || weight === '700' ||
      parseInt(weight) >= 700 || style.fontStyle === 'italic';
  const textSize = getTextSizeCategory(style.fontSize, styleCache);
  const color = parseCssColor(style.color)?.toString();

  return {
    attributeType: PageContentAttributeType.TEXT,
    annotatedRoles: [],
    isAdRelated: false,
    textInfo: {
      textContent,
      textStyle: {
        textSize: textSize,
        hasEmphasis,
        color,
        ...(preserves ? {preservesWhitespace: true} : {}),
      },
    },
  };
}

// A collapsed space-only text node held back until following inline content
// commits it, avoiding wasted node IDs/geometry and masking into bullets under
// `-webkit-text-security`.
interface PendingSpaceNode {
  domNode: Node;
  parentApcNode: PageContentNode;
  style: CSSStyleDeclaration;
  actionableMode: boolean;
  normalClip: Rect;
  // Index in `parentApcNode.childrenNodes` where the space belongs if
  // out-of-flow siblings are appended before it is committed.
  insertIndex: number;
}

// Tracks collapsible whitespace across an inline formatting context during the
// DOM walk without querying WebKit layout geometry.
interface InlineWhitespaceState {
  // Ancestor node that opened this inline formatting context (not necessarily
  // the direct parent), such as a block element, table cell, `<button>`, or
  // out-of-flow element (absolute, fixed, or float).
  container: Node;
  // True at the start of a block/line or immediately after a collapsible space.
  stripLeadingSpace: boolean;
  // Emitted text node ending in a collapsible space; trimmed if followed by a
  // block boundary, `<br>`, or preserved line break.
  trailingSpace: PageContentNode|null;
  // Deferred collapsed space-only text node waiting for following inline
  // content to commit it.
  pendingSpace: PendingSpaceNode|null;
}

function createWhitespaceState(container: Node): InlineWhitespaceState {
  return {
    container,
    stripLeadingSpace: true,
    trailingSpace: null,
    pendingSpace: null,
  };
}

function preservesWhitespace(whiteSpace: string): boolean {
  return whiteSpace === ATTR_WHITESPACE_PRE ||
      whiteSpace === ATTR_WHITESPACE_PRE_WRAP ||
      whiteSpace === ATTR_WHITESPACE_BREAK_SPACES;
}

// Builds a `PageContentNode` for a DOM text node, assigning a DOM node ID and
// geometry only when the node is actually emitted.
function buildTextNode(
    domNode: Node, contentAttributes: PageContentAttributes,
    actionableMode: boolean, normalClip: Rect,
    styleCache?: StyleCache): PageContentNode {
  const domNodeId = getOrCreateNodeId(domNode);
  if (domNodeId !== null) {
    contentAttributes.domNodeId = domNodeId;
  }
  if (actionableMode && styleCache?.textRange) {
    styleCache.textRange.selectNodeContents(domNode);
    addStaticNodeGeometry(
        styleCache.textRange.getBoundingClientRect(), contentAttributes,
        normalClip);
  }
  return {childrenNodes: [], contentAttributes};
}

function commitPendingSpace(
    state: InlineWhitespaceState, styleCache?: StyleCache): void {
  const pending = state.pendingSpace;
  if (!pending) {
    return;
  }
  state.pendingSpace = null;
  // Skip `applyTextTransformAndMasking` so an inter-element space under
  // `-webkit-text-security` stays `' '` instead of turning into bullets.
  const contentAttributes = createTextAttributesFromStyle(
      ' ', pending.style, styleCache, /*preserves=*/ false);
  const node = buildTextNode(
      pending.domNode, contentAttributes, pending.actionableMode,
      pending.normalClip, styleCache);
  recordSelectionOffsets(
      styleCache?.selectionOffsets, pending.domNode, pending.style,
      /*stripLeadingSpace=*/ false, node);
  const children = pending.parentApcNode.childrenNodes;
  if (pending.insertIndex < children.length) {
    children.splice(pending.insertIndex, 0, node);
  } else {
    children.push(node);
  }
}

function trimTrailingSpace(state: InlineWhitespaceState): void {
  state.pendingSpace = null;
  const textInfo = state.trailingSpace?.contentAttributes.textInfo;
  state.trailingSpace = null;
  if (textInfo?.textContent.endsWith(' ')) {
    textInfo.textContent = textInfo.textContent.slice(0, -1);
  }
}

// Reparents any deferred `pendingSpace` targeting a pruned invisible node so
// following inline content does not commit it into a detached node.
function reparentPendingSpaces(
    whitespaceStack: InlineWhitespaceState[], removedNode: PageContentNode,
    newParent: PageContentNode, insertIndex: number): void {
  for (const wsState of whitespaceStack) {
    const pending = wsState.pendingSpace;
    if (pending && pending.parentApcNode === removedNode) {
      pending.parentApcNode = newParent;
      pending.insertIndex = insertIndex;
    }
  }
}

/**
 * Collapses `text` according to CSS `white-space` and `stripLeadingSpace`.
 */
function collapseInlineText(
    text: string, whiteSpace: string, stripLeadingSpace: boolean,
    preserves = preservesWhitespace(whiteSpace)): string {
  // Strip standalone `\r` and `\f` to match Blink's `IsEmittedInlineItem`.
  const stripped = text.replace(/[\r\f]/g, '');
  if (preserves) {
    return stripped;
  }
  const collapsed = whiteSpace === ATTR_WHITESPACE_PRE_LINE ?
      stripped.replace(/[ \t]+/g, ' ').replace(/ ?\n ?/g, '\n') :
      stripped.replace(/[\t\n ]+/g, ' ');
  return stripLeadingSpace && collapsed.startsWith(' ') ? collapsed.slice(1) :
                                                          collapsed;
}

/**
 * Maps a DOM UTF-16 offset in `raw` to its offset in the collapsed text
 * emitted by `collapseInlineText` (runs only for active selection endpoints).
 */
function mapDomOffsetToCollapsed(
    raw: string, rawOffset: number, whiteSpace: string,
    stripLeadingSpace: boolean): number {
  const clamped = Math.max(0, Math.min(rawOffset, raw.length));
  const collapsed =
      collapseInlineText(raw.slice(0, clamped), whiteSpace, stripLeadingSpace);
  let offset = collapsed.length;
  // In `pre-line`, `collapseInlineText` removes spaces right before a newline;
  // drop the trailing space counted on the isolated prefix (e.g. "a \nb").
  if (whiteSpace === ATTR_WHITESPACE_PRE_LINE && collapsed.endsWith(' ') &&
      /^[ \t\r\f]*\n/.test(raw.slice(clamped))) {
    --offset;
  }
  return offset;
}

function recordSelectionOffsets(
    tracker: SelectionOffsetTracker|undefined, domNode: Node,
    style: CSSStyleDeclaration, stripLeadingSpace: boolean,
    node: PageContentNode, raw?: string): void {
  if (!tracker) {
    return;
  }
  const isStart = domNode === tracker.range.startContainer;
  const isEnd = domNode === tracker.range.endContainer;
  if (!isStart && !isEnd) {
    return;
  }
  const text = raw ?? (domNode.textContent ?? '');
  const whiteSpace = style.whiteSpace;
  if (isStart) {
    tracker.startOffset = mapDomOffsetToCollapsed(
        text, tracker.range.startOffset, whiteSpace, stripLeadingSpace);
    tracker.startNode = node;
  }
  if (isEnd) {
    tracker.endOffset = mapDomOffsetToCollapsed(
        text, tracker.range.endOffset, whiteSpace, stripLeadingSpace);
    tracker.endNode = node;
  }
}

/**
 * Creates a new `InlineWhitespaceState` and pushes it onto `stack`.
 */
function pushWhitespaceState(
    stack: InlineWhitespaceState[], container: Node): InlineWhitespaceState {
  const child = createWhitespaceState(container);
  stack.push(child);
  return child;
}

/**
 * Advances `stack` for `node`, popping exited inline formatting contexts and
 * pushing a new state for elements that start one. Returns the active state.
 */
function updateWhitespaceStack(
    stack: InlineWhitespaceState[], node: Node,
    styleCache?: StyleCache): InlineWhitespaceState {
  while (stack.length > 1 &&
         !safeContains(stack[stack.length - 1]!.container, node)) {
    trimTrailingSpace(stack.pop()!);
  }
  const state = stack[stack.length - 1]!;
  if (safeNodeType(node) !== Node.ELEMENT_NODE) {
    return state;
  }
  const element = node as Element;
  const tagName = getStandardTagName(element);
  if (tagName === TAG_BR) {
    trimTrailingSpace(state);
    state.stripLeadingSpace = true;
    return state;
  }
  const style = getComputedStyleForElement(element, styleCache);
  const display = style?.display ?? '';
  if (display === ATTR_DISPLAY_CONTENTS) {
    return state;
  }
  const isInlineReplaced =
      display === ATTR_DISPLAY_INLINE && INLINE_REPLACED_TAGS.has(tagName);
  const isInlineMath = tagName === TAG_MATH &&
      (display === ATTR_DISPLAY_INLINE || display === ATTR_DISPLAY_INLINE_MATH);
  const isAtomicInline = display.startsWith('inline-') ||
      display === ATTR_DISPLAY_RUBY || isInlineReplaced || isInlineMath;
  if (isAtomicInline) {
    // Atomic inline: occupies a non-space slot in the outer inline
    // formatting context and starts a fresh one for its descendants (e.g.
    // `<button>`, `<textarea>`, `<math>`, `<ruby>`).
    commitPendingSpace(state, styleCache);
    state.stripLeadingSpace = false;
    state.trailingSpace = null;
    return pushWhitespaceState(stack, element);
  }
  if (display === ATTR_DISPLAY_INLINE) {
    return state;
  }
  // Floated and absolute/fixed elements always have a block-level `display`.
  const cssFloat = style?.cssFloat;
  const position = style?.position;
  const isOutOfFlow = position === ATTR_POSITION_ABSOLUTE ||
      position === ATTR_POSITION_FIXED ||
      (!!cssFloat && cssFloat !== STYLE_VALUE_NONE);
  if (isOutOfFlow) {
    // Out-of-flow elements do not participate in the surrounding context.
    return pushWhitespaceState(stack, element);
  }
  trimTrailingSpace(state);
  state.stripLeadingSpace = true;
  return pushWhitespaceState(stack, element);
}

/**
 * Creates a TEXT `PageContentNode` (`"\n"`) for a visible `<br>` element.
 */
function createBrNode(
    br: Element, parentApcNode: PageContentNode, actionableMode: boolean,
    parentContext: ClippingContext, styleCache?: StyleCache): void {
  const style = getComputedStyleForElement(br, styleCache);
  if (!style || !isVisibilityVisible(style)) {
    return;
  }
  const contentAttributes =
      createTextAttributesFromStyle('\n', style, styleCache);
  const domNodeId = getOrCreateNodeId(br);
  if (domNodeId !== null) {
    contentAttributes.domNodeId = domNodeId;
  }
  if (actionableMode) {
    addStaticNodeGeometry(
        safeGetBoundingClientRect(br), contentAttributes,
        parentContext.normalClip);
  }
  // Trailing space was trimmed and `stripLeadingSpace` was set for `<br>` in
  // `updateWhitespaceStack`.
  parentApcNode.childrenNodes.push({childrenNodes: [], contentAttributes});
}

/**
 * Creates a TEXT `PageContentNode` for a `TEXT_NODE` and updates
 * `whitespaceState` accordingly.
 */
function createTextContentNode(
    domNode: Node, parentApcNode: PageContentNode, actionableMode: boolean,
    parentContext: ClippingContext,
    whitespaceState: InlineWhitespaceState|undefined,
    styleCache?: StyleCache): void {
  const raw = domNode.textContent;
  const stylingElement = safeParentElement(domNode);
  if (!raw || !stylingElement) {
    return;
  }
  if (!whitespaceState) {
    const contentAttributes =
        getTextAttributes(raw, stylingElement, styleCache);
    if (!contentAttributes) {
      return;
    }
    parentApcNode.childrenNodes.push(buildTextNode(
        domNode, contentAttributes, actionableMode, parentContext.normalClip,
        styleCache));
    return;
  }
  // TODO(crbug.com/507100154): Avoid cache thrashing when accessing the parent
  // element style. The parent element must match the latest walked node for
  // the style cache to work, which can differ when text nodes have siblings.
  const style = getComputedStyleForElement(stylingElement, styleCache);
  if (!style) {
    return;
  }
  const whiteSpace = style.whiteSpace;
  const preserves = preservesWhitespace(whiteSpace);
  // Collapse before masking/transforming so collapsed indentation under
  // `-webkit-text-security` is dropped instead of masked into bullets.
  const collapsed = collapseInlineText(
      raw, whiteSpace, whitespaceState.stripLeadingSpace, preserves);
  if (!collapsed) {
    return;
  }
  if (!preserves && collapsed === ' ') {
    whitespaceState.stripLeadingSpace = true;
    whitespaceState.pendingSpace = {
      domNode,
      parentApcNode,
      style,
      actionableMode,
      normalClip: parentContext.normalClip,
      insertIndex: parentApcNode.childrenNodes.length,
    };
    return;
  }
  // Check `collapsed` (not `text`) because `-webkit-text-security` replaces the
  // entire string with bullet characters.
  if (collapsed.startsWith('\n')) {
    trimTrailingSpace(whitespaceState);
  } else {
    commitPendingSpace(whitespaceState, styleCache);
  }
  const text = applyTextTransformAndMasking(collapsed, style);
  const contentAttributes =
      createTextAttributesFromStyle(text, style, styleCache, preserves);
  const node = buildTextNode(
      domNode, contentAttributes, actionableMode, parentContext.normalClip,
      styleCache);
  parentApcNode.childrenNodes.push(node);

  // Record selection offsets before updating `whitespaceState`, since they
  // depend on `stripLeadingSpace` before this node.
  recordSelectionOffsets(
      styleCache?.selectionOffsets, domNode, style,
      whitespaceState.stripLeadingSpace, node, raw);

  // New content arrived, so any prior trailing space stays. Only remember this
  // node if a later boundary could trim its trailing space.
  whitespaceState.trailingSpace = null;
  if (!preserves && collapsed.endsWith(' ')) {
    whitespaceState.stripLeadingSpace = true;
    whitespaceState.trailingSpace = node;
  } else {
    whitespaceState.stripLeadingSpace = collapsed.endsWith('\n');
  }
}

// TODO(crbug.com/476341187): Carry status information when the max depth is
// reached.
/**
 * Processes an iframe element, including recursive extraction for same-origin
 * frames.
 *
 * @param iframeElement The iframe element to process.
 * @param nonce A unique identifier for the extraction run.
 * @param depth The current recursion depth.
 * @param maxDepth The maximum recursion depth.
 * @param actionableMode Whether to extract actionable interaction info.
 * @return The populated PageContentNode for the iframe.
 */
function getContentForIframeNode(
    iframeElement: HTMLIFrameElement, nonce: string, depth: number,
    maxDepth: number, actionableMode: boolean,
    paidContentContext: PaidContentExtractionContext,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    isInsideUnreachableOverflowContainer: boolean = false): PageContentNode|
    null {
  const attributes: PageContentAttributes = {
    attributeType: PageContentAttributeType.IFRAME,
    annotatedRoles: [],
    isAdRelated: false,
  };

  let childTree: PageContentNode|null = null;
  let localFrameData: PageContentFrameData|undefined;
  let localFrameId: string|undefined;

  // Always register the frame to get a remote token, even for same-origin
  // frames. This allows identification of the frame document in the browser.
  const remoteToken = getRemoteFrameToken(iframeElement);

  try {
    const contentDoc = iframeElement.contentDocument;
    if (contentDoc && safeDocumentBody(contentDoc)) {
      const contentWindow = iframeElement.contentWindow;
      if (contentWindow) {
        localFrameId = getLocalFrameId(contentWindow);
      }
      // Recurse to start a new tree walk on the iframe content when available
      // (i.e. when on the same origin) because the TreeWalker doesn't walk
      // through iframe content.
      const pageContent = extractAnnotatedPageContentInternal(
          contentDoc, nonce, depth + APC_NODE_DEPTH_COST, maxDepth,
          actionableMode, paidContentContext.extractPaidContent,
          paidContentContext.attemptPaidContentJsonFixing,
          includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
          extractPasswordScreenshotRedactions,
          isInsideUnreachableOverflowContainer);
      if (pageContent) {
        childTree = pageContent.rootNode;
        localFrameData = pageContent.frameData;
      }
    }
  } catch (error) {
    // Ignore errors when accessing the iframe content.
  }

  if (!localFrameData) {
    localFrameData = {
      title: iframeElement.title || '',
      sourceUrl: iframeElement.src,
      frameInteractionInfo: {},
      metaData: [],
      containsPaidContent: false,
    };
  }

  // Set the document ID for the frame data.
  localFrameData.documentId = remoteToken;


  // TODO(crbug.com/468857979): Add `redactedFrameMetadata` to the `content`
  // data once there is an option to only extract iframe data on the same
  // site (domain and one level of subdomain). Only populate the remote token if
  // grafting is needed to get the iframe content.
  attributes.iframeData = {
    remoteFrameToken: {value: childTree ? '' : remoteToken},
    localFrameToken: localFrameId ? {value: localFrameId} : undefined,
    content: {
      localFrameData: localFrameData,
    },
    // TODO(crbug.com/476402215): Evaluate setting remote token for iframes with
    // contentDocument but no body in the case the body is set later on.
  };

  const contentNode: PageContentNode = {
    childrenNodes: [],
    contentAttributes: attributes,
  };

  if (childTree) {
    // Add the iframe page child tree in the content tree if the iframe content
    // is accessible (i.e. on same origin frames).
    contentNode.childrenNodes.push(childTree);
  }
  return contentNode;
}

/**
 * Populates the `label` attribute by extracting the accessible name
 * from `ariaLabelledByElements`, `aria-labelledby` / `aria-labeledby`, or
 * `aria-label`, following the W3C spec where labelledby takes precedence.
 * Note that `ElementInternals` is inaccessible from injected JS and skipped.
 *
 * TODO(crbug.com/494224739): Remove the following note when desktop's
 * implementation is updated to follow the W3C spec.
 *
 * Note: This differs from desktop's implementation which concatenates
 * these two fields if both are present.
 *
 * @param element - The DOM element to extract labels from.
 * @param styleCache - Optional style cache for computing styles.
 * @returns The resulting string or undefined if none found.
 */
function getAriaLabel(element: HTMLElement, styleCache?: StyleCache): string|
    undefined {
  const accumulatedTexts: string[] = [];

  // Prefer IDL-reflected `ariaLabelledByElements` when set or reflected;
  // otherwise resolve IDs from `aria-labelledby` (or the legacy
  // `aria-labeledby` spelling when `aria-labelledby` is absent).
  let labelElements: readonly Element[]|null =
      safeAriaLabelledByElements(element);
  if (labelElements === null) {
    const labelledByAttr = safeHasAttribute(element, ARIA_LABELLEDBY) ?
        safeGetAttribute(element, ARIA_LABELLEDBY) :
        safeGetAttribute(element, ARIA_LABELEDBY);
    const labelledBy = labelledByAttr?.trim();
    if (labelledBy) {
      const ids = labelledBy.split(SPACE_SEPARATOR);
      // This will only work if the labelElement and the element share the same
      // root. It won't work if the two elements are in different shadow DOMs.
      // This follows the web standard.
      const rootNode = safeGetRootNode(element) as Document | ShadowRoot;
      const resolvedElements: Element[] = [];
      for (const id of ids) {
        if (!id) {
          continue;
        }
        const labelElement = safeGetElementById(rootNode, id);
        if (labelElement) {
          resolvedElements.push(labelElement);
        }
      }
      labelElements = resolvedElements;
    }
  }

  if (labelElements) {
    for (const labelElement of labelElements) {
      // We use textContent instead of innerText
      // because elements referenced by aria-labelledby may not be visible.
      let textContent = safeTextContent(labelElement);
      if (textContent.trim().length > 0) {
        const style = getComputedStyleForElement(labelElement, styleCache);
        // TODO(crbug.com/513835087): Consider covering nested blocks with
        // similar text protections. Though note that this would appear to go
        // beyond the Blink APC implementation.
        if (style) {
          textContent = applyTextTransformAndMasking(textContent, style);
        }
        accumulatedTexts.push(textContent);
      }
    }
  }

  // Process aria-label if labelledby produced no non-whitespace text.
  if (accumulatedTexts.length === 0) {
    let ariaLabel = safeGetAttribute(element, ARIA_LABEL);
    if (ariaLabel && ariaLabel.trim().length > 0) {
      const style = getComputedStyleForElement(element, styleCache);
      if (style) {
        ariaLabel = applyTextTransformAndMasking(ariaLabel, style);
      }
      accumulatedTexts.push(ariaLabel);
    }
  }

  if (accumulatedTexts.length > 0) {
    return accumulatedTexts.join(' ');
  }
  return undefined;
}

/**
 * Checks if a code point is a security mask character (e.g. bullet, asterisk).
 *
 * @param codePoint The Unicode code point to check.
 * @return True if the code point is a security mask character.
 */
function isSecurityMaskCharacter(codePoint: number): boolean {
  switch (codePoint) {
    // Standard Asterisks & Stars.
    case 0x002A:  // '*'
    case 0x2731:  // Heavy Asterisk (✱)
    case 0x2732:  // Open Centre Asterisk (✲)
    case 0x2733:  // Eight Spoked Asterisk (✳)
    case 0xFF0A:  // Fullwidth Asterisk (＊)

    // Standard Bullets & Circles.
    case 0x2022:  // Bullet (•)
    case 0x25CF:  // Black Circle (●)
    case 0x25CB:  // White Circle (○)
    case 0x25EF:  // Large Circle (◯)
    case 0x26AB:  // Medium Black Circle (⚫)
    case 0x2B24:  // Black Large Circle (⬤)
    case 0x25E6:  // White Bullet (◦)
    case 0x25C9:  // Fisheye (◉)

    // Dots & Mathematical Operators.
    case 0x00B7:  // Middle Dot (·)
    case 0x2219:  // Bullet Operator (∙)
    case 0x22C5:  // Dot Operator (⋅)
    case 0x2802:  // Braille Dot-2 (⠂)
    case 0x2812:  // Braille Dots-2-5 (⠒)
    case 0x2836:  // Braille Dots-2-3-5-6 (⠶)

    // Squares, Blocks & Diamonds.
    case 0x25A0:  // Black Square (■)
    case 0x25A1:  // White Square (□)
    case 0x25AA:  // Black Small Square (▪)
    case 0x25AB:  // White Small Square (▫)
    case 0x25AE:  // Black Vertical Rectangle (▮)
    case 0x2588:  // Full Block (█)
    case 0x2589:  // Left Seven Eighths Block (▉)
    case 0x25C6:  // Black Diamond (◆)
    case 0x25C7:  // White Diamond (◇)
      return true;

    default:
      return false;
  }
}

/**
 * Checks if a code point is a whitespace character (Space, Tab, LF, CR).
 *
 * @param codePoint The Unicode code point to check.
 * @return True if the code point is a whitespace character.
 */
function isJSWhitespace(codePoint: number): boolean {
  switch (codePoint) {
    case 0x0020:  // Space
    case 0x0009:  // Horizontal tab
    case 0x000A:  // Line feed
    case 0x000D:  // Carriage return
      return true;
    default:
      return false;
  }
}

/**
 * Checks if the field's value looks like a custom password field masked by JS.
 * This heuristic detects values that are mostly composed of mask characters,
 * potentially with the last character visible (as is common on mobile).
 *
 * @param fieldValue The value to check.
 * @return True if the value is likely a custom password.
 */
function isLikelyJSCustomPasswordField(fieldValue: string): boolean {
  // Use a while loop to correctly iterate over Unicode code points without
  // allocating a new array, handling surrogate pairs as single characters.
  let i = 0;
  let codePointCount = 0;
  while (i < fieldValue.length) {
    const codePoint = fieldValue.codePointAt(i)!;
    codePointCount++;

    if (isJSWhitespace(codePoint)) {
      // Passwords generally do not contain whitespace (it doesn't mean they
      // can't but this is a generalization to make a best guess on the
      // purpose of the `fieldValue`).
      return false;
    }

    const isMask = isSecurityMaskCharacter(codePoint);
    const charLen = codePoint > 0xFFFF ? 2 : 1;
    const isLast = (i + charLen >= fieldValue.length);

    if (isMask) {
      i += charLen;
      continue;
    }

    // Visible characters are only allowed at the very end (to support the
    // common mobile pattern where the last typed character is briefly visible).
    if (!isLast) {
      return false;
    }

    i += charLen;
  }

  // All characters look like password characters and we have at least 2.
  return codePointCount >= 2;
}

// Returns true if the element's text is visually masked via
// `-webkit-text-security` (e.g. `disc`, `circle`, or `square`).
function isTextSecurityMasked(
    element: Element, styleCache?: StyleCache): boolean {
  const style = getComputedStyleForElement(element, styleCache);
  const textSecurity = style?.getPropertyValue('-webkit-text-security');
  return Boolean(textSecurity && textSecurity !== 'none');
}

/**
 * Checks if the element is a custom password field (e.g. using CSS
 * text-security or JS masking).
 *
 * @param element The DOM element to process.
 * @param styleCache The style cache to use for computing styles.
 * @return True if the element is a custom password field.
 */
function isCustomPasswordField(
    element: Element, styleCache?: StyleCache): boolean {
  const tagName = getStandardTagName(element);
  if (tagName !== TAG_INPUT && tagName !== TAG_TEXTAREA) {
    return false;
  }

  const value = (element as HTMLInputElement | HTMLTextAreaElement).value;
  if (value && isLikelyJSCustomPasswordField(value)) {
    return true;
  }

  return isTextSecurityMasked(element, styleCache);
}

/**
 * Checks if the element is a standard password input (or was previously one).
 *
 * @param domNode The DOM element to process.
 * @param tagName The tag name of the element.
 * @return True if the element is a standard password field.
 */
function isStandardPasswordField(
    domNode: HTMLElement, tagName: string): boolean {
  return tagName === TAG_INPUT &&
      (hasBeenPassword(domNode as HTMLInputElement) ||
       (domNode as HTMLInputElement).type === PASSWORD_TYPE);
}

/**
 * Checks if the element is a password field (standard or custom).
 *
 * @param domNode The DOM element to process.
 * @param tagName The tag name of the element.
 * @param styleCache The style cache to use for computing styles.
 * @return True if the element is a password field.
 */
function isPasswordField(
    domNode: HTMLElement, tagName: string, styleCache?: StyleCache): boolean {
  return isStandardPasswordField(domNode, tagName) ||
      isCustomPasswordField(domNode, styleCache);
}

/**
 * Gets the custom password redaction decision for a custom password element.
 *
 * @param element The DOM element to process.
 * @param needRedaction Whether the field contains non-empty text requiring
 *     redaction.
 * @return The custom password PageContentRedactionDecision.
 */
function getCustomPasswordRedactionDecision(
    element: Element, needRedaction: boolean): PageContentRedactionDecision {
  const value = (element as HTMLInputElement | HTMLTextAreaElement).value;
  if (value && isLikelyJSCustomPasswordField(value)) {
    return needRedaction ?
        PageContentRedactionDecision.REDACTED_CUSTOM_PASSWORD_JS :
        PageContentRedactionDecision.UNREDACTED_EMPTY_CUSTOM_PASSWORD;
  }
  return needRedaction ?
      PageContentRedactionDecision.REDACTED_CUSTOM_PASSWORD_CSS :
      PageContentRedactionDecision.UNREDACTED_EMPTY_CUSTOM_PASSWORD;
}

/**
 * Extracts form control specific content attributes from a given DOM element.
 * Handles inputs, textareas, selects, and buttons.
 *
 * @param domNode The element to process.
 * @param tagName The tag name of the element.
 * @param styleCache The style cache to use for computing styles.
 * @return The populated PageContentFormControlData.
 */
function getFormControlData(
    domNode: HTMLElement, tagName: string,
    styleCache?: StyleCache): PageContentFormControlData {
  // There must be a type returned, throw an exception if not.
  const formControlType = getFormControlType(domNode)!;
  const formControlData: PageContentFormControlData = {
    formControlType: formControlType,
    selectOptions: [],
    isChecked: false,
    isRequired: false,
    redactionDecision: PageContentRedactionDecision.NO_REDACTION_NECESSARY,
  };

  const name = (domNode as HTMLInputElement).name;
  if (name !== undefined && name !== '') {
    formControlData.fieldName = name;
  }

  const value = (domNode as HTMLInputElement).value;
  if (value !== undefined) {
    let needRedaction = false;
    if (isStandardPasswordField(domNode, tagName)) {
      needRedaction = !!value;
      formControlData.redactionDecision = needRedaction ?
          PageContentRedactionDecision.REDACTED_HAS_BEEN_PASSWORD :
          PageContentRedactionDecision.UNREDACTED_EMPTY_PASSWORD;
    } else if (isCustomPasswordField(domNode, styleCache)) {
      needRedaction = !!value;
      formControlData.redactionDecision =
          getCustomPasswordRedactionDecision(domNode, needRedaction);
    }
    if (!needRedaction) {
      const valueText =
          (formControlData.redactionDecision ===
               PageContentRedactionDecision.NO_REDACTION_NECESSARY &&
           isNativeRangeFormControlType(formControlType)) ?
          safeGetAttribute(domNode as Element, 'aria-valuetext') :
          null;
      formControlData.fieldValue = valueText || value;
    }
  }

  formControlData.isRequired = (domNode as HTMLInputElement).required ?? false;

  // Handle aria-required override.
  if (!formControlData.isRequired &&
      isAriaAttributeTrue(
          safeGetAttribute(domNode as Element, 'aria-required'))) {
    formControlData.isRequired = true;
  }

  const isReadonly = (domNode as HTMLInputElement).readOnly ?? false;
  formControlData.isReadonly = isReadonly;

  // Handle aria-readonly override.
  if (!isReadonly &&
      isAriaAttributeTrue(
          safeGetAttribute(domNode as Element, 'aria-readonly'))) {
    formControlData.isReadonly = true;
  }

  // Checkbox/Radio and datalist.
  if (tagName === TAG_INPUT) {
    const inputElement = domNode as HTMLInputElement;
    if (inputElement.type === 'checkbox' || inputElement.type === 'radio') {
      formControlData.isChecked = inputElement.checked;
    }
    const listElement = inputElement.list;
    if (listElement && getStandardTagName(listElement) === TAG_DATALIST) {
      formControlData.hasDatalist = true;
    }
  }

  // Explicit aria-autocomplete on text-entry controls (including <textarea>).
  if (TEXT_CONTROL_TYPES.has(formControlType)) {
    const ariaAutocomplete = getAriaAutocomplete(domNode as Element);
    if (ariaAutocomplete !== undefined) {
      formControlData.ariaAutocomplete = ariaAutocomplete;
    }
  }

  // Placeholder.
  const placeholder = (domNode as HTMLInputElement).placeholder ||
      safeGetAttribute(domNode as Element, 'placeholder') ||
      safeGetAttribute(domNode as Element, 'aria-placeholder');
  if (placeholder) {
    formControlData.placeholder = placeholder;
  }

  // Select Options.
  if (tagName === TAG_SELECT) {
    const selectElement = domNode as HTMLSelectElement;
    for (const option of Array.from(selectElement.options)) {
      let text = option.text;
      if (!text) {
        text = option.label;
      }
      formControlData.selectOptions.push({
        value: option.value,
        text: text,
        isSelected: option.selected,
        disabled: option.disabled,
      });
    }
  }

  return formControlData as PageContentFormControlData;
}

/**
 * Returns true if the display style corresponds to a table section or caption
 * grouping (header-group, row-group, footer-group, or caption).
 */
function isTableSectionOrCaptionDisplay(display: string|undefined): boolean {
  return display === ATTR_DISPLAY_TABLE_HEADER_GROUP ||
      display === ATTR_DISPLAY_TABLE_ROW_GROUP ||
      display === ATTR_DISPLAY_TABLE_FOOTER_GROUP ||
      display === ATTR_DISPLAY_TABLE_CAPTION;
}

/**
 * Determines the TableRowType (Header, Footer, or Body) for a table row element
 * based on its enclosing section element or CSS display type.
 *
 * @param domNode The table row element.
 * @param styleCache The style cache to use for computing styles.
 * @return The table row type.
 */
function getTableRowType(
    domNode: Element, styleCache?: StyleCache): PageContentTableRowType {
  let curr: Element|null = safeParentElement(domNode);
  let depth = 0;
  while (curr && depth < MAX_TABLE_ANCESTOR_LOOKUP_DEPTH) {
    const currTagName = getStandardTagName(curr);
    if (currTagName === TAG_THEAD) {
      return PageContentTableRowType.HEADER;
    }
    if (currTagName === TAG_TFOOT) {
      return PageContentTableRowType.FOOTER;
    }
    if (currTagName === TAG_TABLE) {
      break;
    }
    const currStyle = getComputedStyleForElement(curr, styleCache);
    if (currStyle?.display === ATTR_DISPLAY_TABLE_HEADER_GROUP) {
      return PageContentTableRowType.HEADER;
    }
    if (currStyle?.display === ATTR_DISPLAY_TABLE_FOOTER_GROUP) {
      return PageContentTableRowType.FOOTER;
    }
    if (currStyle?.display === ATTR_DISPLAY_TABLE ||
        currStyle?.display === ATTR_DISPLAY_INLINE_TABLE) {
      break;
    }
    curr = safeParentElement(curr);
    depth++;
  }
  return PageContentTableRowType.BODY;
}

/**
 * Extracts table name (caption) for a table node.
 *
 * @param domNode The table element to process.
 * @param styleCache The style cache to use for computing styles.
 * @return The populated PageContentTableData.
 */
function getTableNameForTableNode(
    domNode: Element, styleCache?: StyleCache): PageContentTableData {
  const tableData: PageContentTableData = {};
  // NOTE: Table names will appear twice in the APC tree (once as a part of a
  // table node and once as a part of a text node). This matches Blink's
  // behavior.
  let captionElement: HTMLElement|null = null;

  if (domNode instanceof HTMLTableElement) {
    captionElement = safeTableCaption(domNode);
  } else if (domNode.children) {
    const searchLimit =
        Math.min(domNode.children.length, MAX_CAPTION_CHILD_SEARCH_COUNT);
    for (let i = 0; i < searchLimit; i++) {
      const child = domNode.children[i] as HTMLElement;
      if (getStandardTagName(child) === TAG_CAPTION ||
          getComputedStyleForElement(child, styleCache)?.display ===
              ATTR_DISPLAY_TABLE_CAPTION) {
        captionElement = child;
        break;
      }
    }
  }

  if (captionElement) {
    let tableName = captionElement.innerText?.trim();
    if (tableName) {
      const style = getComputedStyleForElement(captionElement, styleCache);
      if (style) {
        // TODO(crbug.com/513835087): Consider covering nested blocks with
        // similar text protections. Though note that this would appear to go
        // beyond the Blink APC implementation.
        tableName = applyTextTransformAndMasking(tableName, style);
      }
      tableData.tableName = tableName;
    }
  }
  return tableData;
}

/**
 * Returns basic content for an element node that is not a generic
 * container based on its tag name.
 *
 * @param domNode The element to process.
 * @param nonce Unique identifier for the extraction run.
 * @param depth Current recursion depth.
 * @param maxDepth Maximum depth for the extraction.
 * @param actionableMode Whether to extract actionable information.
 * @param paidContentContext Context regarding paid content.
 * @param styleCache The style cache to use for computing styles.
 * @return The populated PageContentNode or null if no basic match found.
 */
function getBasicContentForNonGenericElement(
    domNode: HTMLElement, nonce: string, depth: number, maxDepth: number,
    actionableMode: boolean, paidContentContext: PaidContentExtractionContext,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    parentContext?: ClippingContext, styleCache?: StyleCache): PageContentNode|
    null {
  const tagName = getStandardTagName(domNode);

  switch (tagName) {
    // 1. Complex Elements.
    case TAG_IFRAME: {
      const isInsideUnreachableOverflowContainer = Boolean(
          parentContext?.isInsideUnreachableOverflowContainer &&
          !isElementFixedToView(
              domNode, getComputedStyleForElement(domNode, styleCache),
              parentContext));
      return getContentForIframeNode(
          domNode as HTMLIFrameElement, nonce, depth, maxDepth, actionableMode,
          paidContentContext, includeSensitivePaymentsForRedaction,
          extractAutofillOtpRedactions, extractPasswordScreenshotRedactions,
          isInsideUnreachableOverflowContainer);
    }
    case TAG_IMG:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.IMAGE,
          imageInfo: {
            imageCaption: (domNode as HTMLImageElement).alt ?? '',
            // TODO(crbug.com/474936659): Include image source origin.
          },
        },
      };
    case TAG_A:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.ANCHOR,
          anchorData: {
            url: (domNode instanceof SVGAElement) ?
                (domNode as SVGAElement).href.baseVal :
                (domNode as HTMLAnchorElement).href,
            rel: getAnchorRel(domNode as HTMLAnchorElement | SVGAElement),
          },
        },
      };
    case TAG_CANVAS: {
      const rect = safeGetBoundingClientRect(domNode as Element);
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.CANVAS,
          canvasData: {
            layoutSize: {
              width: rect.width,
              height: rect.height,
            },
          },
        },
      };
    }
    case TAG_VIDEO: {
      const videoElement = domNode as HTMLVideoElement;
      // Use currentSrc if present (can be populated natively or by <source>
      // children). Fallback to src (even if empty string) to match Blink parity
      // where URL is extracted.
      const url = videoElement.currentSrc || videoElement.src || '';
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.VIDEO,
          videoData: {
            url: url,
            // TODO(crbug.com/382558422): Include video source origin.
          },
        },
      };
    }
    case TAG_SVG: {
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.SVG_ROOT,
        },
      };
    }

    // 2. Structural & Layout Elements.
    case TAG_TABLE: {
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.TABLE,
          tableData: getTableNameForTableNode(domNode, styleCache),
        },
      };
    }
    case TAG_TR: {
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.TABLE_ROW,
          tableRowData: {
            rowType: getTableRowType(domNode, styleCache),
          },
        },
      };
    }
    case TAG_TD:
    case TAG_TH:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.TABLE_CELL,
        },
      };
    case TAG_FORM:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.FORM,
          formData: getFormData(domNode as HTMLFormElement),
        },
      };
    case TAG_INPUT:
    case TAG_TEXTAREA:
    case TAG_SELECT:
    case TAG_BUTTON:
    case TAG_FIELDSET: {
      const formControlData = getFormControlData(domNode, tagName, styleCache);
      const childrenNodes: PageContentNode[] = [];
      // Synthesize a child text node for button/submit/reset inputs to match
      // Blink. WebKit draws their label as an anonymous render text with no
      // DOM node, so the tree walk never sees it. `getFormControlData()` omits
      // `fieldValue` only for password-redacted fields, so the `fieldValue`
      // check also skips the label of redacted inputs.
      if (tagName === TAG_INPUT && depth + APC_NODE_DEPTH_COST <= maxDepth &&
          formControlData.fieldValue !== undefined &&
          (formControlData.formControlType === FormControlType.INPUT_SUBMIT ||
           formControlData.formControlType === FormControlType.INPUT_BUTTON ||
           formControlData.formControlType === FormControlType.INPUT_RESET)) {
        let defaultLabel = '';
        if (formControlData.formControlType === FormControlType.INPUT_SUBMIT) {
          // TODO(crbug.com/540909383): WebKit chooses and localizes the default
          // label, and page JS cannot read it (`value` is empty and the label
          // has no DOM node). Determine whether to match the localized string
          // instead of this English fallback.
          defaultLabel = DEFAULT_SUBMIT_LABEL;
        } else if (
            formControlData.formControlType === FormControlType.INPUT_RESET) {
          defaultLabel = DEFAULT_RESET_LABEL;
        }

        const labelText = safeHasAttribute(domNode, ATTR_KEY_VALUE) ?
            formControlData.fieldValue :
            defaultLabel;
        const textAttributes =
            getTextAttributes(labelText, domNode, styleCache);
        if (textAttributes) {
          childrenNodes.push({
            childrenNodes: [],
            contentAttributes: textAttributes,
          });
        }
      }
      const rangeData = tagName === TAG_INPUT ?
          getNativeInputRangeData(
              domNode as HTMLInputElement, formControlData.redactionDecision) :
          undefined;
      return {
        childrenNodes: childrenNodes,
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.FORM_CONTROL,
          formControlData: formControlData,
          ...(rangeData ? {rangeData: rangeData} : {}),
        },
      };
    }
    case TAG_H1:
    case TAG_H2:
    case TAG_H3:
    case TAG_H4:
    case TAG_H5:
    case TAG_H6:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.HEADING,
        },
      };
    case TAG_P:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.PARAGRAPH,
        },
      };
    case TAG_OL:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.ORDERED_LIST,
        },
      };
    case TAG_UL:
    case TAG_DL:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.UNORDERED_LIST,
        },
      };
    case TAG_LI:
    case TAG_DT:
    case TAG_DD:
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.LIST_ITEM,
        },
      };
    case TAG_DIALOG: {
      const isModal = typeof CSS !== 'undefined' &&
          typeof CSS.supports === 'function' &&
          CSS.supports('selector(:modal)') && safeMatches(domNode, ':modal');
      return {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: isModal ? PageContentAttributeType.DIALOG_MODAL :
                                   PageContentAttributeType.DIALOG_MODELESS,
        },
      };
    }
    default:
      return null;
  }
}

/**
 * Checks if a non-native-table element is styled or annotated as a table
 * structure via CSS table display values or ARIA table/grid roles, and returns
 * the corresponding PageContentNode.
 */
function getContentForCustomTableElement(
    domNode: HTMLElement, styleCache?: StyleCache): PageContentNode|null {
  // 1. ARIA Table & Grid Roles.
  const role = safeGetAttribute(domNode, ATTR_KEY_ROLE)?.toLowerCase();
  if (role === 'table' || role === 'grid') {
    return {
      childrenNodes: [],
      contentAttributes: {
        ...BASIC_CONTENT_ATTRIBUTES,
        attributeType: PageContentAttributeType.TABLE,
        tableData: getTableNameForTableNode(domNode, styleCache),
      },
    };
  }
  if (role === 'row') {
    return {
      childrenNodes: [],
      contentAttributes: {
        ...BASIC_CONTENT_ATTRIBUTES,
        attributeType: PageContentAttributeType.TABLE_ROW,
        tableRowData: {
          rowType: getTableRowType(domNode, styleCache),
        },
      },
    };
  }
  if (role === 'cell' || role === 'gridcell' || role === 'columnheader' ||
      role === 'rowheader') {
    return {
      childrenNodes: [],
      contentAttributes: {
        ...BASIC_CONTENT_ATTRIBUTES,
        attributeType: PageContentAttributeType.TABLE_CELL,
      },
    };
  }

  // 2. CSS Table Display Values.
  const style = getComputedStyleForElement(domNode, styleCache);
  const display = style?.display;

  if (display === ATTR_DISPLAY_TABLE || display === ATTR_DISPLAY_INLINE_TABLE) {
    return {
      childrenNodes: [],
      contentAttributes: {
        ...BASIC_CONTENT_ATTRIBUTES,
        attributeType: PageContentAttributeType.TABLE,
        tableData: getTableNameForTableNode(domNode, styleCache),
      },
    };
  }
  if (display === ATTR_DISPLAY_TABLE_ROW) {
    return {
      childrenNodes: [],
      contentAttributes: {
        ...BASIC_CONTENT_ATTRIBUTES,
        attributeType: PageContentAttributeType.TABLE_ROW,
        tableRowData: {
          rowType: getTableRowType(domNode, styleCache),
        },
      },
    };
  }
  if (display === ATTR_DISPLAY_TABLE_CELL) {
    return {
      childrenNodes: [],
      contentAttributes: {
        ...BASIC_CONTENT_ATTRIBUTES,
        attributeType: PageContentAttributeType.TABLE_CELL,
      },
    };
  }

  // If this element is a table section (table-header-group / table-row-group /
  // table-footer-group) or caption, it is not a standalone content node; its
  // rows participate in the enclosing table.
  if (isTableSectionOrCaptionDisplay(display)) {
    return null;
  }

  return null;
}

// TODO(crbug.com/468852704): Extract the missing data to reach parity with
// third_party/blink/renderer/modules/content_extraction/
// ai_page_content_agent.cc.

/**
 * Populates common attributes for a PageContentNode, such as interaction info,
 * annotated roles, ARIA roles, and labels.
 *
 * @param element The HTML element to extract attributes from.
 * @param attributes The PageContentAttributes object to populate.
 * @param interactionInfo Pre-calculated interaction info, if available.
 * @param paidContentContext Context regarding paid content extraction.
 * @param actionableMode Whether to extract actionable information.
 * @param annotatedRoles Pre-calculated annotated roles, if available.
 * @param styleCache The style cache to use for computing styles.
 * @param precomputedAriaRole Pre-calculated explicit ARIA role, if available.
 * @param precomputedAriaLabel Pre-calculated explicit ARIA label, if available
 *     (`''` indicates already computed with no label; `undefined` indicates
 *     not yet computed).
 */
function populateCommonAttributes(
    element: HTMLElement, attributes: PageContentAttributes,
    interactionInfo: PageContentNodeInteractionInfo|undefined,
    paidContentContext: PaidContentExtractionContext, actionableMode: boolean,
    annotatedRoles?: PageContentAnnotatedRole[], styleCache?: StyleCache,
    precomputedAriaRole?: AxRole, precomputedAriaLabel?: string) {
  if (interactionInfo) {
    attributes.nodeInteractionInfo = interactionInfo;
  }

  const rolesToAdd = annotatedRoles ?? [];
  if (!annotatedRoles) {
    addAnnotatedRoles(element, rolesToAdd, paidContentContext, styleCache);
  }

  if (rolesToAdd.length > 0) {
    attributes.annotatedRoles ??= [];
    attributes.annotatedRoles.push(...rolesToAdd);
  }
  if (actionableMode) {
    const ariaRole = precomputedAriaRole ?? getExplicitAriaRole(element);
    // Match Blink: omit missing, empty, or invalid roles, but preserve explicit
    // presentational roles as AX_ROLE_NONE.
    if (ariaRole !== AxRole.AX_ROLE_UNKNOWN) {
      attributes.ariaRole = ariaRole;
    }
  }

  const ariaLabel = precomputedAriaLabel ?? getAriaLabel(element, styleCache);
  if (ariaLabel) {
    attributes.label = ariaLabel;
  }
}

/**
 * Generates content for an element node.
 *
 * @param domNode The element to process.
 * @param nonce Unique identifier for the extraction run.
 * @param depth Current recursion depth.
 * @param maxDepth Maximal depth for nesting json objects beyond which content
 *     is truncated.
 * @param interactionInfo The pre-calculated interaction info which will be
 *     merged into the content attributes of the generated node.
 * @param actionableMode Whether to extract actionable information.
 * @param interactiveNodeIds The set of interactive node IDs.
 * @param paidContentContext Context regarding paid content.
 * @param styleCache The style cache to use for computing styles.
 * @return The populated PageContentNode or null if element should be skipped.
 */
function getContentForElementNode(
    domNode: HTMLElement, nonce: string, depth: number, maxDepth: number,
    interactionInfo: PageContentNodeInteractionInfo|undefined,
    actionableMode: boolean, interactiveNodeIds: InteractiveNodeIds,
    paidContentContext: PaidContentExtractionContext,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    parentContext?: ClippingContext, styleCache?: StyleCache): PageContentNode|
    null {
  let labelForDOMNodeID: number|undefined = undefined;
  if (actionableMode && getStandardTagName(domNode) === TAG_LABEL) {
    labelForDOMNodeID = getAssociatedControlDOMNodeID(
        domNode as HTMLLabelElement, interactiveNodeIds);
  }

  let contentNode: PageContentNode|null = null;

  // 1. Try to get basic content for non-generic elements.
  contentNode = getBasicContentForNonGenericElement(
      domNode, nonce, depth, maxDepth, actionableMode, paidContentContext,
      includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
      extractPasswordScreenshotRedactions, parentContext, styleCache);

  // 2. Try to get content for custom table elements (CSS display or ARIA
  // roles).
  if (!contentNode) {
    contentNode = getContentForCustomTableElement(domNode, styleCache);
  }

  const annotatedRoles: PageContentAnnotatedRole[] = [];
  addAnnotatedRoles(domNode, annotatedRoles, paidContentContext, styleCache);

  // 3. Try to get content for ARIA custom form controls.
  if (!contentNode) {
    const ariaFormControlData = getAriaFormControlData(domNode);
    if (ariaFormControlData) {
      contentNode = {
        childrenNodes: [],
        contentAttributes: {
          ...BASIC_CONTENT_ATTRIBUTES,
          attributeType: PageContentAttributeType.FORM_CONTROL,
          formControlData: ariaFormControlData,
        },
      };
    }
  }

  // 3.5. Labels, legends, captions, and figcaptions (after custom table and
  // ARIA form control checks so explicit roles/displays take precedence).
  if (!contentNode) {
    const tagName = getStandardTagName(domNode);
    if (tagName === TAG_LABEL || tagName === TAG_LEGEND ||
        tagName === TAG_CAPTION || tagName === TAG_FIGCAPTION) {
      contentNode = {
        childrenNodes: [],
        contentAttributes: {
          attributeType: PageContentAttributeType.LABEL,
          isAdRelated: false,
        },
      };
    }
  }

  // 4. Fallback: Generic Container.
  let precomputedAriaRole: AxRole|undefined = undefined;
  let precomputedAriaLabel: string|undefined = undefined;
  if (!contentNode) {
    if (actionableMode) {
      precomputedAriaRole = getExplicitAriaRole(domNode);
      precomputedAriaLabel = getAriaLabel(domNode, styleCache) ?? '';
    }
    if (isGenericContainer(
            domNode, interactiveNodeIds, interactionInfo, annotatedRoles,
            precomputedAriaRole, precomputedAriaLabel, styleCache)) {
      contentNode = {
        childrenNodes: [],
        contentAttributes: {
          attributeType: PageContentAttributeType.CONTAINER,
          isAdRelated: false,
        },
      };
    }
  }

  // TODO(crbug.com/468852704): Populate the rest of the attributes on top of
  // `basicAttributes`.

  if (contentNode) {
    populateCommonAttributes(
        domNode, contentNode.contentAttributes, interactionInfo,
        paidContentContext, actionableMode, annotatedRoles, styleCache,
        precomputedAriaRole, precomputedAriaLabel);
    const attrs = contentNode.contentAttributes;
    const redactionDecision = attrs.formControlData?.redactionDecision;
    const allowAriaRangeData = redactionDecision === undefined ||
        redactionDecision ===
            PageContentRedactionDecision.NO_REDACTION_NECESSARY;
    if (!attrs.rangeData && allowAriaRangeData &&
        !isNativeRangeFormControlType(attrs.formControlData?.formControlType)) {
      let ariaRole = attrs.ariaRole;
      if (ariaRole === undefined) {
        const roleAttr = safeGetAttribute(domNode, ATTR_KEY_ROLE);
        if (roleAttr !== null) {
          ariaRole = getAXRoleForAriaRole(roleAttr);
        }
      }
      const ariaRangeData = getAriaRangeData(domNode, ariaRole, styleCache);
      if (ariaRangeData) {
        attrs.rangeData = ariaRangeData;
      }
    }
    if (labelForDOMNodeID !== undefined) {
      contentNode.contentAttributes.labelForDomNodeId = labelForDOMNodeID;
    }
  }

  return contentNode;
}

/**
 * Appends the annotated roles for the element, including tag-based roles,
 * ARIA roles, content-visibility states, and paid content roles to
 * the provided array.
 *
 * @param domNode The element to check.
 * @param annotatedRoles The array to populate with roles.
 * @param paidContentContext Context regarding paid content.
 * @param styleCache The style cache to use for computing styles.
 */
function addAnnotatedRoles(
    domNode: HTMLElement, annotatedRoles: PageContentAnnotatedRole[],
    paidContentContext: PaidContentExtractionContext,
    styleCache?: StyleCache): void {
  const style = getComputedStyleForElement(domNode, styleCache);
  if (style?.contentVisibility === STYLE_VALUE_HIDDEN) {
    annotatedRoles.push(PageContentAnnotatedRole.CONTENT_HIDDEN);
  }

  const roleFromTag = getAnnotatedRoleForTag(getStandardTagName(domNode));
  if (roleFromTag !== null) {
    annotatedRoles.push(roleFromTag);
  }

  const ariaRoleAttr = safeGetAttribute(domNode, ATTR_KEY_ROLE);
  if (ariaRoleAttr) {
    const roleFromAria = getAnnotatedRoleForAriaRole(ariaRoleAttr);
    if (roleFromAria !== undefined && !annotatedRoles.includes(roleFromAria)) {
      annotatedRoles.push(roleFromAria);
    }
  }

  if (paidContentContext.paidNodes.has(domNode)) {
    annotatedRoles.push(PageContentAnnotatedRole.PAID_CONTENT);
  }
}

/**
 * Computes the intersection of two rectangles.
 * Returns a 0-size rectangle at (0,0) if they do not intersect,
 * matching the behavior of Blink's gfx::Rect::Intersect.
 */
function intersection(r1: Rect, r2: Rect): Rect {
  if (r1.width <= 0 || r1.height <= 0 || r2.width <= 0 || r2.height <= 0) {
    return createRect(0, 0, 0, 0);
  }

  const x = Math.max(r1.x, r2.x);
  const y = Math.max(r1.y, r2.y);
  const right = Math.min(r1.x + r1.width, r2.x + r2.width);
  const bottom = Math.min(r1.y + r1.height, r2.y + r2.height);

  // TODO(crbug.com/499496584): Double check that a 0-size rectangle and no
  // rectangle are semantically the same for fully clipped rectangles.
  if (x >= right || y >= bottom) {
    return createRect(0, 0, 0, 0);
  }

  return createRect(x, y, right - x, bottom - y);
}

/**
 * Creates a Rect from x, y, width, height.
 */
function createRect(x: number, y: number, width: number, height: number): Rect {
  return {
    x,
    y,
    width,
    height,
  };
}

/**
 * Calculates the center point of a given rectangle.
 */
function getCenterPoint(rect: Rect): Point {
  return {
    x: rect.x + (rect.width / 2),
    y: rect.y + (rect.height / 2),
  };
}

/**
 * Converts a floating-point Rect into an integer-based enclosing Rect.
 * This snaps the rectangle outward to the nearest integer boundaries to ensure
 * no content is lost, mirroring Blink's gfx::ToEnclosingRect().
 */
function toEnclosingRect(rect: Rect): Rect {
  if (rect.width === 0 && rect.height === 0) {
    return createRect(0, 0, 0, 0);
  }
  const x = Math.floor(rect.x);
  const y = Math.floor(rect.y);
  const right = Math.ceil(rect.x + rect.width);
  const bottom = Math.ceil(rect.y + rect.height);
  return createRect(x, y, right - x, bottom - y);
}

/**
 * Populates fragmentVisibleBoundingBoxes in geometry if the element is found
 * to be fragmented.
 *
 * @param element The HTML element to check and extract client rects from.
 * @param style The element's computed style.
 * @param elementRect The element's bounding box.
 * @param clipToUse The clip rect to use, if any.
 * @param geometry The geometry object to populate.
 */
function populateFragmentsIfNeeded(
    element: HTMLElement, style: CSSStyleDeclaration|undefined,
    elementRect: Rect, clipToUse: Rect|null, geometry: PageContentGeometry) {
  if (isPageContextActionableOptimizationEnabled()) {
    // Handle fragmentation (e.g., text wrapping across multiple lines).
    // We only need to check for inline as inline-block, inline-flex,
    // inline-grid are not fragmented: they return 1 client rect.
    if (style?.display !== ATTR_DISPLAY_INLINE) {
      return;
    }

    // To limit the number of calls to getClientRects, we apply a heuristic
    // that checks if the element is likely single-line based on its bounding
    // box height and font size: two lines of text require at least 2x the font
    // size in height.
    //
    // False negatives occurs when a multi-line inline element has a very small
    // CSS line-height (e.g., < 1.0) that causes lines to overlap. This makes
    // the total height fail the threshold, but it is extremely rare as it
    // renders the content unreadable.
    //
    // False positives occur when a single-line element has large vertical
    // padding, large borders, or a very high CSS line-height, causing its
    // bounding box height to exceed the threshold. This is safe because we
    // subsequently evaluate `getClientRects()` and will correctly find that
    // there is only 1 client rect, causing the function to return early with no
    // side effects.
    const fontSize = parseFloat(style.fontSize);

    // Evaluate whether it is likely multiple lines. The HEURISTIC_HEIGHT_RATIO
    // accounts for typical line-height and minor padding/borders. Note that
    // margin are not included. If fontSize is NaN, it falls back to
    // getClientRects.
    if (elementRect.height < fontSize * HEURISTIC_HEIGHT_RATIO) {
      return;
    }
  }

  const clientRects = safeGetClientRects(element);
  // Fragmentation only happens if there is more than 1 rectangles.
  if (clientRects.length <= 1) {
    return;
  }

  const fragmentVisibleBoundingBoxes: Rect[] = [];
  for (let i = 0; i < clientRects.length; i++) {
    const rect = clientRects[i]!;
    const fragmentRect = createRect(rect.x, rect.y, rect.width, rect.height);
    const visibleFragmentRect =
        clipToUse ? intersection(fragmentRect, clipToUse) : fragmentRect;
    if (visibleFragmentRect.width > 0 && visibleFragmentRect.height > 0) {
      fragmentVisibleBoundingBoxes.push(toEnclosingRect(visibleFragmentRect));
    }
  }
  if (fragmentVisibleBoundingBoxes.length > 0) {
    geometry.fragmentVisibleBoundingBoxes = fragmentVisibleBoundingBoxes;
  }
}

/**
 * Checks whether an element establishes a containing block for fixed-position
 * descendants (and by extension, absolute-position descendants).
 *
 * Per CSS Transforms, CSS Filter Effects, and CSS Containment specifications,
 * elements with properties such as transform, translate, rotate, scale,
 * perspective, filter, backdrop-filter, or contain: paint/layout/strict/content
 * create a containing block for fixed descendants. `filter` only does so on
 * WebKit versions that implement it (see `FILTER_FORMS_CONTAINING_BLOCK`).
 *
 * @param style The computed style of the element.
 * @return True if the element forms a containing block for fixed elements.
 */
function formsContainingBlockForFixed(style?: CSSStyleDeclaration): boolean {
  if (!style) {
    return false;
  }

  // Each computed style property is read exactly once into a local, and the
  // properties that WebKit doesn't treat as layout-dependent are checked first
  // so that the layout-dependent ones (see below) are only read when none of
  // the others apply.
  const translate = style.translate;
  if (translate && translate !== STYLE_VALUE_NONE) {
    return true;
  }
  const rotate = style.rotate;
  if (rotate && rotate !== STYLE_VALUE_NONE) {
    return true;
  }
  const scale = style.scale;
  if (scale && scale !== STYLE_VALUE_NONE) {
    return true;
  }
  const perspective = style.perspective;
  if (perspective && perspective !== STYLE_VALUE_NONE) {
    return true;
  }
  const contain = style.contain;
  if (contain && /\b(paint|layout|strict|content)\b/.test(contain)) {
    return true;
  }
  const willChange = style.willChange;
  if (willChange && willChange !== STYLE_VALUE_AUTO) {
    const properties =
        willChange.split(',').map(p => p.trim().replace(/^-webkit-/, ''));
    if (properties.includes('transform') ||
        properties.includes('perspective') || properties.includes('filter') ||
        properties.includes('backdrop-filter') ||
        properties.includes('translate') || properties.includes('rotate') ||
        properties.includes('scale') || properties.includes('contain')) {
      return true;
    }
  }

  // In WebKit (`Source/WebCore/style/StyleExtractor.cpp`), reading computed
  // `transform`, `filter`, `backdrop-filter`, or `-webkit-backdrop-filter` is
  // treated as layout-dependent by `isLayoutDependent()`.
  //
  // When read on an element inside a `content-visibility` skipped subtree,
  // `Extractor::computeStyle()` forces a layout update with
  // `LayoutOptions::TreatContentVisibilityHiddenAsVisible`, which invokes
  // `runForcedLayoutOnSkippedContentIfNeeded()` and walks all descendants of
  // the skipped subtree on every read.
  //
  // Reading these is deferred until after all non-layout-dependent properties
  // have been checked, and each is read at most once.
  const transform = style.transform;
  if (transform && transform !== STYLE_VALUE_NONE) {
    return true;
  }
  if (FILTER_FORMS_CONTAINING_BLOCK) {
    const filter = style.filter;
    if (filter && filter !== STYLE_VALUE_NONE) {
      return true;
    }
  }
  const backdropFilter = style.backdropFilter ||
      (style as {webkitBackdropFilter?: string}).webkitBackdropFilter;
  if (backdropFilter && backdropFilter !== STYLE_VALUE_NONE) {
    return true;
  }
  return false;
}

/**
 * Returns the clipping rectangle in effect at an unemitted DOM ancestor
 * strictly between `element` and `context.domNode` if that ancestor
 * establishes a fixed-position containing block; otherwise returns `null`.
 *
 * Every element that clips overflow (`isClippedStyle`) is emitted as a
 * container onto `ancestorStack`, so no unemitted ancestor between `element`
 * and `context.domNode` introduces an overflow clip of its own.
 *
 * @param element The element to start walking up from.
 * @param context The inherited clipping context of the nearest emitted
 *     ancestor.
 * @return The clipping rectangle of the unemitted fixed containing block, or
 *     `null`.
 */
function getUnemittedFixedContainingBlockClip(
    element: HTMLElement, context: ClippingContext): Rect|null {
  if (!context.domNode) {
    return null;
  }
  let ancestor = safeParentElement(element);
  while (ancestor && ancestor !== context.domNode) {
    const ancestorStyle = getComputedStyleForElement(ancestor);
    if (formsContainingBlockForFixed(ancestorStyle)) {
      return ancestorStyle?.position === ATTR_POSITION_ABSOLUTE ?
          (context.absoluteClip ?? context.normalClip) :
          context.normalClip;
    }
    ancestor = safeParentElement(ancestor);
  }
  return null;
}

/**
 * Checks whether `element` has `position: fixed` and is anchored directly to
 * the viewport rather than to an ancestor that establishes a fixed-position
 * containing block (e.g., via `transform` or `filter`).
 *
 * Mirrors Blink's `LayoutBox::IsFixedToView()`.
 *
 * @param element The element to check.
 * @param style The computed style of `element`.
 * @param context The inherited clipping context.
 * @return True if `element` is fixed to the viewport.
 */
function isElementFixedToView(
    element: HTMLElement, style: CSSStyleDeclaration|undefined,
    context: ClippingContext): boolean {
  return style?.position === ATTR_POSITION_FIXED &&
      context.fixedClip === null &&
      getUnemittedFixedContainingBlockClip(element, context) === null;
}

/**
 * Computes the full scrollable bounds of `doc` mapped into viewport space.
 *
 * Mirrors Blink's `ComputeDocumentBoundsInViewport()`.
 *
 * @param doc The document to measure.
 * @param viewportRect The viewport rectangle of `doc`.
 * @return The scrollable document bounds in viewport coordinates.
 */
function getDocumentReachableBoundsInViewport(
    doc: Document, viewportRect: Rect): Rect {
  const docElement = safeDocumentElement(doc);
  const body = safeDocumentBody(doc);
  const win = safeDocumentDefaultView(doc);
  const scrollLeft = win?.scrollX ||
      (docElement ? safeScrollLeft(docElement) : 0) ||
      (body ? safeScrollLeft(body) : 0);
  const scrollTop = win?.scrollY ||
      (docElement ? safeScrollTop(docElement) : 0) ||
      (body ? safeScrollTop(body) : 0);
  const docWidth = Math.max(
      docElement ? safeScrollWidth(docElement) : 0,
      body ? safeScrollWidth(body) : 0, viewportRect.width);
  const docHeight = Math.max(
      docElement ? safeScrollHeight(docElement) : 0,
      body ? safeScrollHeight(body) : 0, viewportRect.height);
  return toEnclosingRect(
      createRect(-scrollLeft, -scrollTop, docWidth, docHeight));
}

/**
 * Computes the reachable rectangle (in viewport coordinates) for descendants
 * of an overflow-clipping `container`. For axes that are user-scrollable
 * (`overflow: scroll` or `overflow: auto` with `scrollSize > clientSize`), the
 * bounds expand from `-scrollOffset` across the full `scrollSize`; for
 * non-scrollable axes (e.g., `overflow: hidden` or `overflow: clip`), the
 * bounds remain clamped to the container's visible client box.
 *
 * Mirrors Blink's `IsReachableInOverflowContainer()`.
 *
 * @param container The overflow container element.
 * @param containerRect The container's bounding client rect in viewport space.
 * @param overflowX The computed `overflowX` value.
 * @param overflowY The computed `overflowY` value.
 * @return The reachable rectangle in viewport coordinates.
 */
function getOverflowContainerReachableRect(
    container: HTMLElement, containerRect: Rect, overflowX: string,
    overflowY: string): Rect {
  const isScrollableX =
      overflowX === STYLE_VALUE_SCROLL || overflowX === STYLE_VALUE_AUTO;
  const isScrollableY =
      overflowY === STYLE_VALUE_SCROLL || overflowY === STYLE_VALUE_AUTO;
  if (!isScrollableX && !isScrollableY) {
    return toEnclosingRect(containerRect);
  }
  const clientWidth = safeClientWidth(container);
  const clientHeight = safeClientHeight(container);
  const scrollWidth = safeScrollWidth(container);
  const scrollHeight = safeScrollHeight(container);
  const canScrollX = isScrollableX && scrollWidth > clientWidth;
  const canScrollY = isScrollableY && scrollHeight > clientHeight;
  const reachableX = canScrollX ? containerRect.x - safeScrollLeft(container) :
                                  containerRect.x;
  const reachableWidth = canScrollX ?
      Math.max(scrollWidth, containerRect.width) :
      containerRect.width;
  const reachableY =
      canScrollY ? containerRect.y - safeScrollTop(container) : containerRect.y;
  const reachableHeight = canScrollY ?
      Math.max(scrollHeight, containerRect.height) :
      containerRect.height;
  return toEnclosingRect(
      createRect(reachableX, reachableY, reachableWidth, reachableHeight));
}

/**
 * Determines whether an element is anchored off-screen and cannot be scrolled
 * into view by the user.
 *
 * Mirrors Blink's `IsAnchoredOffscreen()` in `ai_page_content_agent.cc`.
 *
 * @param geometry The computed geometry of the element.
 * @param elementDoc The owner document of the element.
 * @param isInFixedPosSubtree Whether the element is in a viewport-fixed
 *     subtree.
 * @param nearestOverflowContainerReachableRect The reachable bounds of the
 *     nearest ancestor overflow container, if any.
 * @param isInsideUnreachableOverflowContainer Whether an ancestor overflow
 *     container is itself unreachable.
 * @return True if the element is permanently unreachable via scrolling.
 */
function isAnchoredOffscreen(
    geometry: PageContentGeometry, elementDoc: Document|null,
    isInFixedPosSubtree: boolean,
    nearestOverflowContainerReachableRect: Rect|null,
    isInsideUnreachableOverflowContainer: boolean,
    styleCache?: StyleCache): boolean {
  // 1. Visible in viewport -> Not offscreen.
  if (geometry.visibleBoundingBox) {
    return false;
  }

  // 2. Inside an unreachable overflow container -> Anchored offscreen.
  if (isInsideUnreachableOverflowContainer) {
    return true;
  }

  // 3. Zero-sized elements -> Let them through (often degenerate wrappers).
  const outerBox = geometry.outerBoundingBox;
  if (outerBox.width <= 0 || outerBox.height <= 0) {
    return false;
  }

  // 4. Inside a reachable overflow container -> Check if reachable within it.
  if (nearestOverflowContainerReachableRect) {
    const overlap =
        intersection(outerBox, nearestOverflowContainerReachableRect);
    return overlap.width <= 0 || overlap.height <= 0;
  }

  // 5. Fallback: Check against viewport (if fixed) or document bounds (if
  // scrollable).
  if (!elementDoc) {
    return false;
  }
  const viewportRect = getViewportRect(elementDoc);
  let reachableBounds: Rect;
  if (isInFixedPosSubtree) {
    reachableBounds = viewportRect;
  } else if (styleCache) {
    styleCache.docReachableBounds ??=
        getDocumentReachableBoundsInViewport(elementDoc, viewportRect);
    reachableBounds = styleCache.docReachableBounds;
  } else {
    reachableBounds =
        getDocumentReachableBoundsInViewport(elementDoc, viewportRect);
  }
  const overlap = intersection(outerBox, reachableBounds);
  return overlap.width <= 0 || overlap.height <= 0;
}

/**
 * Calculates and adds geometry information to a node's content attributes.
 * This includes the element's bounding box and visible bounding box, adjusted
 * for any clipping from parent elements.
 *
 * @param element The HTML element to calculate geometry for.
 * @param attributes The attributes object where geometry will be stored.
 * @param context The clipping context inherited from parent elements.
 * @param actionableMode Whether to extract actionable information.
 * @param overflowPropagatedToViewport Whether `element`'s `overflow` applies to
 *     the viewport instead of its own box, in which case it does not clip its
 *     descendants.
 * @param styleCache The style cache to use for computing styles.
 * @return The new ClippingContext for this element's children, based on
 *     positioning styles.
 */
function addNodeGeometry(
    element: HTMLElement, attributes: PageContentAttributes,
    context: ClippingContext, actionableMode: boolean,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    overflowPropagatedToViewport: boolean,
    styleCache?: StyleCache): ClippingContext {
  // Process element nodes when in actionable mode, or if it may contain
  // sensitive fields (payments, OTP, or passwords) that should be redacted.
  if (!actionableMode &&
      !shouldExtractGeometryForRedaction(
          element, includeSensitivePaymentsForRedaction,
          extractAutofillOtpRedactions, extractPasswordScreenshotRedactions,
          styleCache)) {
    return context;
  }

  const style = getComputedStyleForElement(element, styleCache);
  const position = style?.position;

  let unemittedFixedClip: Rect|null|undefined;
  const getUnemittedFixedClip = () => {
    if (unemittedFixedClip === undefined) {
      unemittedFixedClip =
          getUnemittedFixedContainingBlockClip(element, context);
    }
    return unemittedFixedClip;
  };

  // Select the appropriate clip rect based on position.
  const elementDoc = safeOwnerDocument(element);
  let clipToUse: Rect|null = null;
  let isFixedToView = false;

  if (position === ATTR_POSITION_FIXED) {
    // Fixed positioned elements are relative to the viewport, bypassing parent
    // clips, unless an ancestor established a containing block for fixed
    // elements.
    clipToUse = getUnemittedFixedClip() ?? context.fixedClip;
    isFixedToView = clipToUse === null;
  } else if (position === ATTR_POSITION_ABSOLUTE) {
    clipToUse = context.absoluteClip;
  } else {
    clipToUse = context.normalClip;
  }

  // We clip with the viewport by default when there's no clipToUse.
  if (!clipToUse && elementDoc) {
    clipToUse = getViewportRect(elementDoc);
  }

  // getBoundingClientRect() provides the element's position relative to the
  // viewport. It accounts for all CSS transforms and scroll offsets.
  const domRect = safeGetBoundingClientRect(element);
  const elementRect =
      createRect(domRect.x, domRect.y, domRect.width, domRect.height);
  const visibleRect =
      clipToUse ? intersection(elementRect, clipToUse) : elementRect;

  const geometry = {} as PageContentGeometry;
  geometry.outerBoundingBox = toEnclosingRect(elementRect);

  let cssPosition = PageContentCssPosition.STATIC;
  if (position === ATTR_POSITION_RELATIVE) {
    cssPosition = PageContentCssPosition.RELATIVE;
  } else if (position === ATTR_POSITION_ABSOLUTE) {
    cssPosition = PageContentCssPosition.ABSOLUTE;
  } else if (position === ATTR_POSITION_FIXED) {
    cssPosition = PageContentCssPosition.FIXED;
  } else if (position === ATTR_POSITION_STICKY) {
    cssPosition = PageContentCssPosition.STICKY;
  }
  geometry.cssPosition = cssPosition;

  // Calculate visibleBoundingBox by intersecting the element's client rect with
  // the selected clip rect.
  if (clipToUse) {
    // Note that we have truthy `clipToUse`, so `visibleRect` is equivalent to
    // `intersection(elementRect, clipToUse)`.
    if (visibleRect.width > 0 && visibleRect.height > 0) {
      geometry.visibleBoundingBox = toEnclosingRect(visibleRect);
    }

    populateFragmentsIfNeeded(element, style, elementRect, clipToUse, geometry);
  }

  attributes.geometry = geometry;

  // Determine the new clip context to pass down to children. An element that
  // clips its overflow becomes the clip for its normal flow descendants and for
  // descendants for which it forms a containing block.
  const overflowX = style?.overflowX || '';
  const overflowY = style?.overflowY || '';
  const clipsOverflow = !overflowPropagatedToViewport &&
      (isClippedStyle(overflowX) || isClippedStyle(overflowY));

  // Mirror Blink's WalkChildren recursion state: an element fixed to the
  // viewport escapes ancestor overflow containers, while a fixed element
  // anchored to a transformed ancestor only respects overflow containers at or
  // outside that fixed containing block.
  const isInFixedPosSubtree =
      Boolean(context.isInFixedPosSubtree || isFixedToView);
  let nearestOverflowContainerReachableRect: Rect|null;
  let isInsideUnreachableOverflowContainer: boolean;
  if (position === ATTR_POSITION_FIXED) {
    if (isFixedToView) {
      nearestOverflowContainerReachableRect = null;
      isInsideUnreachableOverflowContainer = false;
    } else if (getUnemittedFixedClip() !== null) {
      nearestOverflowContainerReachableRect =
          context.nearestOverflowContainerReachableRect ?? null;
      isInsideUnreachableOverflowContainer =
          Boolean(context.isInsideUnreachableOverflowContainer);
    } else {
      nearestOverflowContainerReachableRect =
          context.fixedOverflowContainerReachableRect ?? null;
      isInsideUnreachableOverflowContainer =
          Boolean(context.fixedIsInsideUnreachableOverflowContainer);
    }
  } else {
    nearestOverflowContainerReachableRect =
        context.nearestOverflowContainerReachableRect ?? null;
    isInsideUnreachableOverflowContainer =
        Boolean(context.isInsideUnreachableOverflowContainer);
  }

  const anchoredOffscreen = actionableMode &&
      (Boolean(attributes.nodeInteractionInfo) || clipsOverflow) &&
      isAnchoredOffscreen(geometry, elementDoc, isInFixedPosSubtree,
                          nearestOverflowContainerReachableRect,
                          isInsideUnreachableOverflowContainer, styleCache);

  // Match Blink's IsAnchoredOffscreen logic: if an interactive node is
  // anchored offscreen (unreachable via scrolling), drop positive interaction
  // signals and retain explicit disabled reasons (adding VISUALLY_UNREACHABLE)
  // so downstream consumers know why it was disabled.
  if (anchoredOffscreen && attributes.nodeInteractionInfo) {
    const existingDisabledReasons =
        attributes.nodeInteractionInfo.interactionDisabledReasons || [];
    const isDisabled = attributes.nodeInteractionInfo.isDisabled;
    attributes.nodeInteractionInfo = {
      clickabilityReasons: [],
      isDisabled: isDisabled,
      interactionDisabledReasons: existingDisabledReasons,
      isFocusable: false,
    };
    if (!attributes.nodeInteractionInfo.interactionDisabledReasons.includes(
            PageContentInteractionDisabledReason.VISUALLY_UNREACHABLE)) {
      attributes.nodeInteractionInfo.interactionDisabledReasons.push(
          PageContentInteractionDisabledReason.VISUALLY_UNREACHABLE);
    }
  }

  let newNearestOverflowContainerReachableRect =
      nearestOverflowContainerReachableRect;
  let newIsInsideUnreachableOverflowContainer =
      isInsideUnreachableOverflowContainer;
  if (clipsOverflow &&
      element !== (elementDoc ? safeDocumentBody(elementDoc) : null)) {
    newIsInsideUnreachableOverflowContainer =
        isInsideUnreachableOverflowContainer || anchoredOffscreen;
    newNearestOverflowContainerReachableRect =
        newIsInsideUnreachableOverflowContainer ?
        null :
        getOverflowContainerReachableRect(
            element, elementRect, overflowX, overflowY);
  }

  const containingBlockClip = clipsOverflow ? visibleRect : clipToUse;
  let normalClip = context.normalClip;
  if (clipsOverflow) {
    normalClip = visibleRect;
  } else if (
      (position === ATTR_POSITION_ABSOLUTE ||
       position === ATTR_POSITION_FIXED) &&
      clipToUse) {
    normalClip = clipToUse;
  }

  // Lazily evaluate `formsContainingBlockForFixed()` at most once.
  let isFixedContainingBlock: boolean|undefined;
  const formsFixedContainingBlock = () => {
    return isFixedContainingBlock ??= formsContainingBlockForFixed(style);
  };
  let absoluteClip: Rect|null|undefined;
  let fixedClip: Rect|null|undefined;
  const isPositioned = !!position && position !== ATTR_POSITION_STATIC;

  return {
    domNode: element,
    normalClip,
    get absoluteClip() {
      if (absoluteClip === undefined) {
        absoluteClip = isPositioned || formsFixedContainingBlock() ?
            containingBlockClip :
            context.absoluteClip;
      }
      return absoluteClip;
    },
    get fixedClip() {
      if (fixedClip === undefined) {
        fixedClip = formsFixedContainingBlock() ?
            containingBlockClip :
            (getUnemittedFixedClip() ?? context.fixedClip);
      }
      return fixedClip;
    },
    get fixedOverflowContainerReachableRect() {
      if (formsFixedContainingBlock()) {
        return newNearestOverflowContainerReachableRect;
      }
      if (getUnemittedFixedClip() !== null) {
        return nearestOverflowContainerReachableRect;
      }
      return context.fixedOverflowContainerReachableRect ?? null;
    },
    get fixedIsInsideUnreachableOverflowContainer() {
      if (formsFixedContainingBlock()) {
        return newIsInsideUnreachableOverflowContainer;
      }
      if (getUnemittedFixedClip() !== null) {
        return isInsideUnreachableOverflowContainer;
      }
      return Boolean(context.fixedIsInsideUnreachableOverflowContainer);
    },
    isInFixedPosSubtree,
    nearestOverflowContainerReachableRect:
        newNearestOverflowContainerReachableRect,
    isInsideUnreachableOverflowContainer:
        newIsInsideUnreachableOverflowContainer,
  };
}

/**
 * Calculates and adds geometry information to a text node's content attributes.
 *
 * @param domRect The bounding rect of the text node or `<br>` element.
 * @param attributes The attributes object where geometry will be stored.
 * @param clipRect The normal-flow clip rect inherited from parent elements.
 */
function addStaticNodeGeometry(
    domRect: DOMRect, attributes: PageContentAttributes, clipRect: Rect): void {
  const geometry: PageContentGeometry = {
    outerBoundingBox: toEnclosingRect(domRect),
    cssPosition: PageContentCssPosition.STATIC,
  };

  if (domRect.width > 0 && domRect.height > 0 && clipRect.width > 0 &&
      clipRect.height > 0) {
    const left = Math.max(domRect.x, clipRect.x);
    const top = Math.max(domRect.y, clipRect.y);
    const right = Math.min(domRect.right, clipRect.x + clipRect.width);
    const bottom = Math.min(domRect.bottom, clipRect.y + clipRect.height);
    if (left < right && top < bottom) {
      const x = Math.floor(left);
      const y = Math.floor(top);
      geometry.visibleBoundingBox =
          createRect(x, y, Math.ceil(right) - x, Math.ceil(bottom) - y);
    }
  }

  attributes.geometry = geometry;
}

// TODO(crbug.com/476341187): Carry status information when the max depth is
// reached.
/**
 * Generates a PageContentNode for a given DOM node if it contains valid
 * content. DOM node IDs are only generated and assigned if content can be
 * generated for the `domNode`.
 *
 * @param domNode The DOM node to process (Element or Text).
 * @param nonce Unique identifier for the extraction run.
 * @param depth Current recursion depth.
 * @param maxDepth The maximum recursion depth.
 * @param interactiveNodeIds A map of interactive node IDs to their
 *     interaction info.
 * @param actionableMode Whether to extract actionable interaction info.
 * @param paidContentContext Context regarding paid content.
 * @param hasCanvas Whether there is a canvas element on the page.
 * @param parentContext The clipping context inherited from parent elements.
 * @param includeSensitivePaymentsForRedaction Whether sensitive payments
 *     redaction is enabled.
 * @param extractAutofillOtpRedactions Whether OTP redaction is enabled.
 * @param extractPasswordScreenshotRedactions Whether password screenshot
 *     redaction is enabled.
 * @param styleCache The style cache to use for computing styles.
 * @return A new PageContentNode if valid content was found, null otherwise.
 */
function maybeGenerateContentNode(
    domNode: Node, nonce: string, depth: number, maxDepth: number,
    interactiveNodeIds: InteractiveNodeIds, actionableMode: boolean,
    paidContentContext: PaidContentExtractionContext, hasCanvas: boolean,
    parentContext: ClippingContext,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean, styleCache?: StyleCache): {
  node: PageContentNode|null,
  nextClippingContext: ClippingContext,
} {
  if (safeNodeType(domNode) === Node.ELEMENT_NODE) {
    const element = domNode as HTMLElement;
    const interactionInfo =
        getNodeInteractionInfo(element, actionableMode, hasCanvas, styleCache);

    const contentNode = getContentForElementNode(
        element, nonce, depth, maxDepth, interactionInfo, actionableMode,
        interactiveNodeIds, paidContentContext,
        includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
        extractPasswordScreenshotRedactions, parentContext, styleCache);
    if (contentNode) {
      const domNodeId = getOrCreateNodeId(domNode);
      if (domNodeId !== null) {
        contentNode.contentAttributes.domNodeId = domNodeId;
      }


      const nextClippingContext = addNodeGeometry(
          element, contentNode.contentAttributes, parentContext, actionableMode,
          includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
          extractPasswordScreenshotRedactions,
          /*overflowPropagatedToViewport=*/ false, styleCache);
      // Synthesized button <input> label TEXT nodes have no DOM node for
      // TreeWalker to visit, so copy the host <input>'s geometry here.
      if (actionableMode && contentNode.childrenNodes.length > 0 &&
          contentNode.contentAttributes.attributeType ===
              PageContentAttributeType.FORM_CONTROL &&
          contentNode.contentAttributes.geometry) {
        const parentGeometry = contentNode.contentAttributes.geometry;
        for (const child of contentNode.childrenNodes) {
          if (child.contentAttributes.attributeType ===
                  PageContentAttributeType.TEXT &&
              !child.contentAttributes.geometry) {
            // WebKit draws the button label as an anonymous render text that
            // page JS cannot measure; approximate the synthesized label's
            // bounds with the host <input>'s boxes.
            child.contentAttributes.geometry = {
              outerBoundingBox: {...parentGeometry.outerBoundingBox},
              ...(parentGeometry.visibleBoundingBox ? {
                visibleBoundingBox: {...parentGeometry.visibleBoundingBox},
              } :
                                                      {}),
              cssPosition: PageContentCssPosition.STATIC,
            };
          }
        }
      }
      return {node: contentNode, nextClippingContext};
    }
  }

  return {node: null, nextClippingContext: parentContext};
}

/**
 * Checks if `style` makes the element's own content visible. Matches Blink's
 * `IsVisible()`, which only treats `visibility: visible` as visible, so both
 * `hidden` and `collapse` (which renders like `hidden` outside of tables) are
 * invisible.
 * @param style The computed style of the element, if any.
 * @return True if the element's own content is visible.
 */
function isVisibilityVisible(style?: CSSStyleDeclaration): boolean {
  return style?.visibility === ATTR_VISIBILITY_VISIBLE;
}

/**
 * Checks if a node should be accepted for extraction.
 * @param node The node to check.
 * @param styleCache The style cache to use for computing styles.
 * @return Indicates whether the node should be accepted for extraction.
 */
function shouldAcceptNode(node: Node, styleCache?: StyleCache): number {
  const parent = safeParentElement(node);
  if (parent && TAGS_TO_SKIP_SUBTREE.includes(getStandardTagName(parent))) {
    return NodeFilter.FILTER_REJECT;
  }

  if (safeNodeType(node) === Node.ELEMENT_NODE) {
    const element = node as Element;
    const tagName = getStandardTagName(element);
    if (TAGS_TO_REJECT.includes(tagName)) {
      return NodeFilter.FILTER_REJECT;
    }
    const style = getComputedStyleForElement(element, styleCache);
    if (!style) {
      return NodeFilter.FILTER_REJECT;
    }
    if (style.display === ATTR_DISPLAY_NONE) {
      // Ignore the nodes and all their descendants that do not have
      // any display style which means that they would not have a
      // corresponding LayoutObject in blink.
      return NodeFilter.FILTER_REJECT;
    }
    if (!isVisibilityVisible(style)) {
      // Strictly skip invisible leaf nodes.
      if (TAGS_TO_STRICTLY_REJECT_IF_HIDDEN.has(tagName)) {
        return NodeFilter.FILTER_REJECT;
      }
      // For containers, we OPTIMISTICALLY ACCEPT (FILTER_ACCEPT).
      // They will be pruned later if they contain no visible content.
      return NodeFilter.FILTER_ACCEPT;
    }
  } else if (safeNodeType(node) === Node.TEXT_NODE) {
    // Determine the text node visibility based on their parent since
    // this is the best proxy we have for that due to the lack of
    // `getComputedStyle()` for text element nodes as opposed to the
    // LayoutObject in blink.
    if (!parent) {
      return NodeFilter.FILTER_REJECT;
    }
    const style = getComputedStyleForElement(parent, styleCache);
    if (!style || style.display === ATTR_DISPLAY_NONE ||
        !isVisibilityVisible(style)) {
      return NodeFilter.FILTER_REJECT;
    }
  }
  return NodeFilter.FILTER_ACCEPT;
}

/**
 * Tracks inherited clipping rectangles separately for normal flow elements,
 * absolute positioned elements, and fixed positioned elements.
 *
 * `absoluteClip` and `fixedClip` are implemented as lazy getters that defer
 * reading layout-dependent styles until a positioned descendant is encountered.
 * Contexts must be consumed synchronously during the walk; copying them
 * triggers eager evaluation.
 */
interface ClippingContext {
  /** The emitted DOM element that produced this clipping context. */
  domNode?: HTMLElement;
  /** Clipping rectangle applied to static and relative positioned elements. */
  normalClip: Rect;
  /** Clipping rectangle applied to absolute positioned elements. */
  absoluteClip: Rect|null;
  /**
   * Clipping rectangle applied to fixed positioned elements when an ancestor
   * forms a containing block for fixed elements.
   */
  fixedClip: Rect|null;
  /**
   * The reachable rectangle (in viewport coordinates) of the nearest ancestor
   * overflow container at or outside the fixed-position containing block.
   */
  fixedOverflowContainerReachableRect?: Rect|null;
  /**
   * Whether the fixed-position containing block is inside an unreachable
   * ancestor overflow container.
   */
  fixedIsInsideUnreachableOverflowContainer?: boolean;
  /**
   * Whether the element is inside a subtree with `position: fixed` relative to
   * the viewport.
   */
  isInFixedPosSubtree?: boolean;
  /**
   * The reachable rectangle (in viewport coordinates) of the nearest ancestor
   * overflow container, or null/undefined if not inside an overflow container.
   */
  nearestOverflowContainerReachableRect?: Rect|null;
  /**
   * Whether the element is inside an ancestor overflow container that is itself
   * anchored offscreen and unreachable.
   */
  isInsideUnreachableOverflowContainer?: boolean;
}

// Item in the ancestor stack.
interface AncestorStackItem {
  // Node object in the DOM tree.
  domNode: Node;
  // Node object in the APC tree.
  apcNode: PageContentNode;
  // Depth of the node in the APC tree.
  depth: number;
  // Whether the node has style.
  isVisible: boolean;
  // Clipping context of the node.
  clippingContext: ClippingContext;
}

/**
 * Generates and adds apc content for the `node` as a child of the closest
 * valid ancestor in the `parentStackItem` if applicable. Pushes the new node as
 * the new parent in the `ancestorStack`.
 *
 * @param node The node to process.
 * @param nonce Unique identifier for the extraction run.
 * @param maxDepth The maximum recursion depth.
 * @param ancestorStack The stack of ancestors that provides the parent node and
 *     where the new node is pushed as the next closest parent.
 * @param interactiveNodeIds Specific node IDs verified as interactive.
 * @param actionableMode Whether to extract actionable interaction info.
 * @param paidContentContext Context regarding paid content.
 * @param hasCanvas Whether there is a canvas element on the page.
 * @param styleCache The style cache to use for computing styles.
 */
function generateAndPushContentNode(
    node: Node, nonce: string, maxDepth: number,
    ancestorStack: AncestorStackItem[], interactiveNodeIds: InteractiveNodeIds,
    actionableMode: boolean, paidContentContext: PaidContentExtractionContext,
    hasCanvas: boolean, includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    whitespaceState: InlineWhitespaceState|undefined, styleCache?: StyleCache) {
  const parentStackItem = ancestorStack[ancestorStack.length - 1]!;

  // 2. Generate Content Node. Skip nodes that are too deep while keep
  // walking the tree since future nodes might be shallow enough.
  const currentDepth = parentStackItem.depth + APC_NODE_DEPTH_COST;
  if (currentDepth > maxDepth) {
    // Ignore the node if it exceeds the max depth.
    return;
  }

  const parentContext = parentStackItem.clippingContext;
  const nodeType = safeNodeType(node);
  if (nodeType === Node.TEXT_NODE) {
    createTextContentNode(
        node, parentStackItem.apcNode, actionableMode, parentContext,
        whitespaceState, styleCache);
    return;
  }
  if (activePreserveRenderedWhitespace && nodeType === Node.ELEMENT_NODE &&
      getStandardTagName(node as Element) === TAG_BR) {
    createBrNode(
        node as Element, parentStackItem.apcNode, actionableMode, parentContext,
        styleCache);
    return;
  }

  const result = maybeGenerateContentNode(
      node, nonce, currentDepth, maxDepth, interactiveNodeIds, actionableMode,
      paidContentContext, hasCanvas, parentContext,
      includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
      extractPasswordScreenshotRedactions, styleCache);
  if (!result.node) {
    // Ignore the node if it can't be parsed. That node cannot be a parent
    // either where another node in the ancestor stack will be picked as the
    // parent for the descendents of this node (if there are).
    return;
  }

  const newApcNode = result.node;
  const nextClippingContext = result.nextClippingContext;

  parentStackItem.apcNode.childrenNodes.push(newApcNode);

  if (safeNodeType(node) !== Node.ELEMENT_NODE) {
    return;
  }

  // Re-check visibility for stack logic.
  const element = node as Element;
  const style = getComputedStyleForElement(element, styleCache);
  const isVisible = isVisibilityVisible(style);

  ancestorStack.push({
    domNode: node,
    apcNode: newApcNode,
    depth: currentDepth,
    isVisible: isVisible,
    clippingContext: nextClippingContext,
  });
}

/**
 * Checks if the current document is the deepest focused document.
 *
 * @param document The document to check.
 * @return True if the document has focus and its active element is not an
 *     iframe or frame.
 */
function isDeepestFocusedDocument(document: Document): boolean {
  // Look up `hasFocus` on `Document.prototype` at call time rather than
  // caching it at load time: `Document.prototype` is still immune to page-world
  // JS and `[LegacyOverrideBuiltIns]` instance clobbering, while keeping
  // isolated-world unit-test stubs (`Document.prototype.hasFocus = () => true`)
  // working on unfocused simulator web views.
  if (!Document.prototype.hasFocus.call(document)) {
    return false;
  }
  const activeElement = safeDocumentActiveElement(document);
  if (!activeElement) {
    return true;
  }
  const tagName = getStandardTagName(activeElement);
  return tagName !== TAG_IFRAME && tagName !== TAG_FRAME;
}

// TODO(crbug.com/485799759): Assess if we need the mouse position.
/**
 * Extracts the page interaction info (focus, pointer position).
 *
 * @param document The document to extract data from.
 * @return The populated PageContentPageInteractionInfo.
 */
function extractPageInteractionInfo(document: Document):
    PageContentPageInteractionInfo {
  const pageInteractionInfo: PageContentPageInteractionInfo = {};

  const focusedId = getFocusedNodeId(document);
  if (focusedId !== undefined) {
    // TODO(crbug.com/507089815): Avoid dangling focusedDomNodeId for rejected
    // elements.
    pageInteractionInfo.focusedDomNodeId = focusedId;
  }

  return pageInteractionInfo;
}

/**
 * Gets the interactive nodes in the `document` (focused element, selection
 * start/end).
 *
 * @param document The document to extract data from.
 * @return The set of interactive node ids.
 */
function getInteractiveNodeIds(document: Document): InteractiveNodeIds {
  const interactiveNodeIds: InteractiveNodeIds = new Set();

  const focusedId = getFocusedNodeId(document);
  if (focusedId !== undefined) {
    interactiveNodeIds.add(focusedId);
  }

  const selection = documentGetSelectionMethod.call(document);
  if (selection && selection.rangeCount > 0 && !selection.isCollapsed) {
    const range = selection.getRangeAt(0);
    const startId = getOrCreateNodeId(range.startContainer);
    const endId = getOrCreateNodeId(range.endContainer);
    if (startId !== null) {
      interactiveNodeIds.add(startId);
    }
    if (endId !== null) {
      interactiveNodeIds.add(endId);
    }
  }
  return interactiveNodeIds;
}

/**
 * Returns the standardized, uppercase tag name for an element.
 *
 * @param element The DOM element to evaluate.
 * @return The uppercase tag name.
 */
function getStandardTagName(element: Element): string {
  return safeTagName(element).toUpperCase();
}

/**
 * Returns the DOM node ID of the control element associated with a
 * given <label>.
 * Note: The returned node ID is the ID of the node that the
 * label is 'for', not the ID of the label element itself.
 *
 * @param labelElement The <label> element to inspect.
 * @param interactiveNodeIds The set of interactive node IDs to update.
 * @return The DOM node ID of the associated control, or undefined if
 *         none exists.
 */
function getAssociatedControlDOMNodeID(
    labelElement: HTMLLabelElement,
    interactiveNodeIds: InteractiveNodeIds,
    ): number|undefined {
  const associatedControl = labelElement.control;
  if (associatedControl) {
    const controlId = getOrCreateNodeId(associatedControl);
    if (controlId !== null) {
      interactiveNodeIds.add(controlId);
      return controlId;
    }
  }
  return undefined;
}

const SWEEP_POINT_START = 'start';
const SWEEP_POINT_END = 'end';

/**
 * Helper to determine if a node is actionable.
 * Actionable nodes must possess a DOM node ID, valid geometry with a visible
 * bounding box, and an interaction info object.
 */
function isActionableNode(node: PageContentNode): boolean {
  const attrs = node.contentAttributes;
  const geometry = attrs.geometry;
  return attrs.domNodeId !== undefined && geometry !== undefined &&
      geometry.visibleBoundingBox !== undefined &&
      attrs.nodeInteractionInfo !== undefined;
}

// TODO(crbug.com/504262467): Record performance metrics for the steps here.
/**
 * Calculates a Z-Order for actionable nodes based on their visual stacking.
 *
 * It uses a Sweep-and-Prune algorithm on the Y-axis to find overlapping
 * bounding boxes, and fires hit tests at their intersections.
 *
 * The resulting stacking order rules are fed into a topological sort to
 * generate a globally incrementing Z-order sequence.
 *
 * @param rootNode The root PageContentNode of the extracted tree.
 * @param rootDoc The Document object to run hit tests against.
 */
function computeZOrder(rootNode: PageContentNode, rootDoc: Document) {
  // Collect Target Nodes.
  // We only care about nodes that have a DOM node ID, a visible bounding box,
  // and interaction info.
  interface ActionableNode {
    apcNode: PageContentNode;
    visibleBox: Rect;
    // The initial sequence number based on depth-first DOM traversal.
    baselineZ: number;
    // The final computed Z-order after resolving all visual stacking
    // constraints.
    finalZ: number;
    domNodeId: number;
  }
  const actionableNodes: ActionableNode[] = [];

  let nodeCounter = 1;

  // First, we perform a pre-order traversal to collect all actionable nodes
  // and assign them a "baseline" Z-order based on their natural DOM position.
  //
  // [Performance Optimization Note]
  // Blink uses an internal rendering engine API (`GetLayoutView()->HitTest`)
  // to retrieve all viewport nodes sorted perfectly in paint order.
  // We lack this native API on iOS. Simulating it by calling JavaScript's
  // `document.elementsFromPoint()` on every single node would be too slow.
  //
  // To keep extraction fast, we restrict our Z-order calculations exclusively
  // to actionable nodes. We use their structural DOM order as a baseline, and
  // only fire targeted hit-tests where their bounding boxes physically overlap
  // to resolve their final visual stacking.
  //
  // TODO(crbug.com/509564175): Benchmark if collecting actionable nodes in a
  // single pass during the initial DOM walk offers any real-world performance
  // gains over this two-pass approach, considering the complex bookkeeping
  // required to un-collect nodes that get retroactively pruned.
  function traverse(node: PageContentNode) {
    if (isActionableNode(node)) {
      const attrs = node.contentAttributes;
      const vBox = attrs.geometry!.visibleBoundingBox!;
      actionableNodes.push({
        apcNode: node,
        visibleBox: createRect(vBox.x, vBox.y, vBox.width, vBox.height),
        baselineZ: nodeCounter,
        finalZ: nodeCounter,
        domNodeId: attrs.domNodeId!,
      });
      nodeCounter++;
    }
    if (node.contentAttributes.attributeType ===
        PageContentAttributeType.IFRAME) {
      return;
    }
    for (const child of node.childrenNodes) {
      traverse(child);
    }
  }
  traverse(rootNode);

  if (actionableNodes.length === 0) {
    return;
  }

  // TODO(crbug.com/509145295): Experiment with a hybrid hit-testing approach.
  // Instead of only hit-testing overlapping actionable nodes, we could hit-test
  // all actionable nodes and promote non-actionable overlays that occlude them
  // to receive a Z-Order.
  // Stage 1: Sweep-and-Prune (Intersection Detection)
  // Sweeping on the Y-axis is optimal for mobile pages, which are typically
  // vertically long with elements naturally separated by their Y coordinates.
  //
  // Example scenario: (A, B overlap) and (C, D overlap) but groups are
  // separate.
  //
  //      A/B overlap       C/D overlap
  // y1:  +-----+
  //      |  A  |
  // y2:  |   +-+---+
  //      |   | B   |
  // y3:  +---+ |   |
  //          |     |
  // y4:      +-----+
  //
  // y5:                    +-----+
  //                        |  C  |
  // y6:                    |   +-+---+
  //                        |   | D   |
  // y7:                    +---+ |   |
  //                            |     |
  // y8:                        +-----+
  //
  // activeSet:
  // y1: {A}
  // y2: {A, B} -> Overlap check A vs B
  // y3: {B}
  // y4: {}     -> Group 1 done
  // y5: {C}
  // y6: {C, D} -> Overlap check C vs D
  // y7: {D}
  // y8: {}     -> Group 2 done
  //
  // Output:
  // intersectionPoints: Map {
  //   "x,y (center of A/B overlap)" => Point,
  //   "x,y (center of C/D overlap)" => Point
  // }

  interface SweepPoint {
    // The coordinate value on the sweep axis (Y-axis).
    top: number;
    // Indicates whether this coordinate marks the beginning or end of the
    // node's bounding box.
    pointType: typeof SWEEP_POINT_START|typeof SWEEP_POINT_END;
    // The actionable node associated with this sweep point.
    node: ActionableNode;
  }

  const sweepPoints: SweepPoint[] = [];
  for (const node of actionableNodes) {
    // `ROOT` spans the full viewport and represents the background canvas
    // (always Z-order 1 in Blink), so overlap checks against it are redundant.
    if (node.apcNode.contentAttributes.attributeType ===
        PageContentAttributeType.ROOT) {
      continue;
    }
    const box = node.visibleBox;
    sweepPoints.push({top: box.y, pointType: SWEEP_POINT_START, node});
    sweepPoints.push(
        {top: box.y + box.height, pointType: SWEEP_POINT_END, node});
  }

  // Sort sweep points from lowest to highest Y.
  sweepPoints.sort((a, b) => {
    if (a.top !== b.top) {
      return a.top - b.top;
    }
    // Process 'start' before 'end' if they have the same Y.
    return a.pointType === SWEEP_POINT_START ? -1 : 1;
  });

  // We use a plain Set (unordered) for the active set instead of a sorted
  // array or interval tree. In a sweep-and-prune pass, every element is
  // inserted once and deleted once (2 writes) but only checked for overlap
  // once upon insertion (1 read). Because writes dominate reads and the
  // active set size is typically very small on mobile layouts, O(1)
  // insertions/ deletions with an O(K) linear scan for overlaps is
  // significantly faster than maintaining a sorted structure.
  const activeSet = new Set<ActionableNode>();
  const hitTestPoints: Point[] = [];

  for (const pt of sweepPoints) {
    if (pt.pointType === SWEEP_POINT_START) {
      const newNodeBox = pt.node.visibleBox;
      // Check for X-axis overlap with all active members
      for (const activeNode of activeSet) {
        const activeNodeBox = activeNode.visibleBox;
        // X-overlap check
        if (newNodeBox.x < activeNodeBox.x + activeNodeBox.width &&
            newNodeBox.x + newNodeBox.width > activeNodeBox.x) {
          // True 2D overlap occurs. Calculate intersection rectangle.
          const intersectionRect = intersection(newNodeBox, activeNodeBox);

          if (intersectionRect.width > 0 && intersectionRect.height > 0) {
            hitTestPoints.push(getCenterPoint(intersectionRect));
          }
        }
      }
      activeSet.add(pt.node);
    } else {
      activeSet.delete(pt.node);
    }
  }

  // Stage 2: Targeted Hit Tests (Constraint Generation)
  //
  // A "hit test" is the act of utilizing `document.elementsFromPoint(x, y)` to
  // pierce through the visual layers of the document at a specific pixel
  // coordinate. This is a standard approach for dealing with rectangle
  // intersections. The API returns an array of elements strictly ordered from
  // front-to-back (topmost visible element at index 0).
  //
  // By executing this at known overlap intersections, we can empirically
  // determine the final CSS stacking context without manually calculating
  // complex properties like `z-index`, `position`, or `transform`. From these
  // results, we build a directed graph representing the visual stacking
  // constraints between elements where the "from" node is stacked over the "to"
  // node.
  //
  // Example scenario: A overlaps B, and B overlaps C.
  //
  //   [=== A ===]
  //         | pt1 (A is top-most)
  //       [=== B ===]
  //             | pt2 (B is top-most)
  //           [=== C ===]
  //
  // elementsFromPoint(pt1) -> [A, B] generates rule: A > B
  // elementsFromPoint(pt2) -> [B, C] generates rule: B > C
  //
  // Graph / Adjacency List:
  // node(A) => Set { node(B) }
  // node(B) => Set { node(C) }

  // Map domNodeId directly to the ActionableNode object.
  const domNodeIdToNode = new Map<number, ActionableNode>();
  // An Adjacency List representing the directed graph of visual stacking rules
  // (constraints). The key is the node (the 'from' node), and the Set contains
  // all nodes that are visually behind it (the 'to' nodes).
  const graph = new Map<ActionableNode, Set<ActionableNode>>();

  for (const node of actionableNodes) {
    // Negative `z-index` elements paint behind `<body>`; without hit-testing
    // `ROOT` against all nodes, ranking `ROOT` above a negative `z-index`
    // element would raise `ROOT`'s score above unrelated non-overlapping nodes.
    if (node.apcNode.contentAttributes.attributeType !==
        PageContentAttributeType.ROOT) {
      domNodeIdToNode.set(node.domNodeId, node);
    }
    graph.set(node, new Set<ActionableNode>());
  }

  // Hit test coordinate cache to prevent redundant native explorations.
  const hitTestCache = new Map<string, Element[]>();

  for (const point of hitTestPoints) {
    // Make a cache key for caching the results from hit testing this (x,y)
    // coordinate.
    const cacheKey = `${point.x},${point.y}`;
    let stackedElements = hitTestCache.get(cacheKey);
    if (!stackedElements) {
      stackedElements =
          documentElementsFromPointMethod.call(rootDoc, point.x, point.y);
      hitTestCache.set(cacheKey, stackedElements);
    }

    // Filter to only those elements that correspond to an actionable node
    const foundNodes: ActionableNode[] = [];
    for (const el of stackedElements) {
      const id = getNodeId(el);
      if (id !== null && domNodeIdToNode.has(id)) {
        foundNodes.push(domNodeIdToNode.get(id)!);
      }
    }

    // Generate directed rules: element at i is in front of element at i+1
    for (let i = 0; i < foundNodes.length - 1; i++) {
      graph.get(foundNodes[i]!)!.add(foundNodes[i + 1]!);
    }
  }

  // Stage 3: Topological Sort / Constraint Relaxation.
  //
  // We have a set of directed rules representing visual stacking constraints
  // (e.g., Node A must be rendered in front of Node B, so Z(A) > Z(B)).
  // We initialized every node with a baseline Z-order (1, 2, 3...) based on its
  // position in the DOM tree.
  //
  // To resolve these constraints and generate the final document-scoped
  // Z-order, we perform a Depth-First Search (DFS) topological sort of the
  // graph.
  //
  // For each node, we recursively traverse all nodes that are visually behind
  // it (its 'to' counterparts). The final Z-order of a node is calculated as
  // exactly one higher than the maximum Z-order of all nodes behind it.
  //
  // This guarantees a strict topological ordering: Z(A) > Z(B) for all rules
  // A > B in O(V + E) time. If a circular constraint (a cycle) is detected due
  // to contradictory CSS (e.g., A > B > A), the cycle is broken by gracefully
  // returning the original baseline value for the back-edge, ensuring the
  // engine never enters an infinite loop.

  // Tracks nodes currently in the active recursive path for cycle detection.
  const visiting = new Set<ActionableNode>();
  // Tracks fully processed nodes for memoization to guarantee O(V + E)
  // performance to not DFS the same node more than once.
  const processed = new Set<ActionableNode>();

  function dfs(node: ActionableNode): number {
    if (processed.has(node)) {
      // Node has already been fully processed in another DFS branch.
      // Return its memoized Z-order to ensure O(V + E) performance.
      return node.finalZ;
    }
    if (visiting.has(node)) {
      // Cycle detected, break the back-edge by returning the baseline value
      // to maintain the DOM traversal order locally and avoid infinite loops.
      return node.baselineZ;
    }

    visiting.add(node);

    let maxZ = node.baselineZ;
    for (const childNode of graph.get(node)!) {
      const childZ = dfs(childNode);
      if (childZ >= maxZ) {
        maxZ = childZ + 1;
      }
    }

    visiting.delete(node);
    processed.add(node);
    node.finalZ = maxZ;
    return maxZ;
  }

  for (const node of actionableNodes) {
    if (!processed.has(node)) {
      dfs(node);
    }
  }

  // Sort nodes by their final computed Z-values (and baselineZ to break ties
  // stably)
  actionableNodes.sort((a, b) => {
    if (a.finalZ !== b.finalZ) {
      return a.finalZ - b.finalZ;
    }
    return a.baselineZ - b.baselineZ;
  });

  // Assign strictly incrementing integers
  let currentZ = 1;
  for (const node of actionableNodes) {
    node.apcNode.contentAttributes.nodeInteractionInfo!.documentScopedZOrder =
        currentZ++;
  }
}


/**
 * Returns true when `style` applies CSS containment that prevents `<body>`
 * overflow propagation to the viewport in WebKit: `contain`, or a size
 * `container-type`. `content-visibility` only blocks propagation on `<html>`,
 * so the caller checks it there.
 */
function hasContainmentForOverflowPropagation(
    style: CSSStyleDeclaration|null|undefined): boolean {
  if (!style) {
    return false;
  }
  const contain = style.contain;
  if (contain && contain !== STYLE_VALUE_NONE) {
    return true;
  }
  // `container-type` can combine several keywords.
  const containerTypes = style.containerType?.split(' ') ?? [];
  return containerTypes.includes(STYLE_VALUE_SIZE) ||
      containerTypes.includes(STYLE_VALUE_INLINE_SIZE);
}

// TODO(crbug.com/485796293): Wrap this in a class.
/**
 * Extracts the annotated page content of the document starting from the body
 * as the root node. Uses a TreeWalker to read the nodes via an iterative
 * depth-first, pre-order traversal. Starts other TreeWalker instances
 * recursively on the visited iframe nodes whose content is accessible (i.e. on
 * the same origin) but not covered by the main TreeWalker, while keeping the
 * structure of the page.
 *
 * @param document The document to extract content from.
 * @param nonce A unique identifier for the current extraction run, used to mark
 *     processed iframes.
 * @param depth The current depth of the recursion. Will stop extraction if the
 *     depth limit is reached.
 * @param maxDepth Maximum depth for the extraction.
 * @param actionableMode Whether to extract actionable information.
 * @param extractPaidContent Whether to extract paid content information.
 * @param attemptPaidContentJsonFixing Whether to attempt fixing JSON data for
 *     paid content.
 * @param delegate Optional host-provided hooks for platform-specific runtime
 *     integrations.
 * @return The extracted annotated page content, or null if the depth limit is
 *     reached or body is missing.
 */
export function extractAnnotatedPageContent(
    document: Document, nonce: string, depth: number = 0, maxDepth: number,
    actionableMode: boolean, extractPaidContent: boolean,
    attemptPaidContentJsonFixing: boolean,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    delegate?: AnnotatedPageContentDelegate,
    preserveRenderedWhitespace: boolean = true): PageContent|null {
  const resolvedDelegate = resolveDelegate(delegate);
  const previousDelegate = activeDelegate;
  const previousPreserveRenderedWhitespace = activePreserveRenderedWhitespace;
  activeDelegate = resolvedDelegate;
  activePreserveRenderedWhitespace = preserveRenderedWhitespace;
  try {
    return extractAnnotatedPageContentInternal(
        document, nonce, depth, maxDepth, actionableMode, extractPaidContent,
        attemptPaidContentJsonFixing, includeSensitivePaymentsForRedaction,
        extractAutofillOtpRedactions, extractPasswordScreenshotRedactions,
        /*isInsideUnreachableOverflowContainer=*/ false);
  } finally {
    activeDelegate = previousDelegate;
    activePreserveRenderedWhitespace = previousPreserveRenderedWhitespace;
  }
}

function extractAnnotatedPageContentInternal(
    document: Document, nonce: string, depth: number, maxDepth: number,
    actionableMode: boolean, extractPaidContent: boolean,
    attemptPaidContentJsonFixing: boolean,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    isInsideUnreachableOverflowContainer: boolean): PageContent|null {
  if (depth > maxDepth) {
    return null;
  }

  const isTopLevel = depth === 0;
  const setPhase = (phase: ApcCrashPhase): void => {
    if (isTopLevel) {
      setCrashPhase(phase);
    }
  };
  setPhase(ApcCrashPhase.APC_INIT);

  const documentWindow = safeDocumentDefaultView(document);
  const docElement = safeDocumentElement(document);
  if (!documentWindow || !docElement) {
    // A document without a window or root has no content to extract.
    return null;
  }

  const styleCache: StyleCache = {
    lastStyledNode: null,
    lastComputedStyle: undefined,
    window: documentWindow,
    textRange: actionableMode ? safeCreateRange(document) : undefined,
  };

  // Pre-calculate root font size.
  let fontSize: number|undefined = undefined;
  const htmlStyle = documentWindow.getComputedStyle(docElement);
  if (htmlStyle) {
    const parsedSize = parseFloat(htmlStyle.fontSize);
    if (!isNaN(parsedSize) && parsedSize > 0) {
      fontSize = parsedSize;
    }
  }
  styleCache.docFontSize = fontSize;

  const root = safeDocumentBody(document);
  if (!root) {
    return null;
  }

  // Do not extract the same content twice for the same nonce.
  if (safeGetAttribute(root, NONCE_ATTR) === nonce) {
    return null;
  }
  safeSetAttribute(root, NONCE_ATTR, nonce);

  // We only need to extract the scroller info for nodes when there is a canvas
  // on the page. It is required to compute the canvas heavy heuristic.
  const hasCanvas =
      documentQuerySelectorMethod.call(document, 'canvas') !== null;

  // Perform pre-walk extraction of paid content globals and specific nodes.
  if (extractPaidContent) {
    setPhase(ApcCrashPhase.PAID_CONTENT);
  }
  const paidContentContext = extractContainsPaidContent(
      document, extractPaidContent, attemptPaidContentJsonFixing);

  setPhase(ApcCrashPhase.ROOT_SETUP);
  const domNodeId = getOrCreateNodeId(root);
  if (domNodeId === null) {
    // If the root node can't be assigned an ID, it can't be processed.
    return null;
  }

  const rootNode: PageContentNode = {
    contentAttributes: {
      domNodeId: domNodeId,
      attributeType: PageContentAttributeType.ROOT,
      annotatedRoles: [],
      isAdRelated: false,
    },
    childrenNodes: [],
  };

  const rootInteractionInfo =
      getNodeInteractionInfo(root, actionableMode, hasCanvas, styleCache);
  populateCommonAttributes(
      root, rootNode.contentAttributes, rootInteractionInfo, paidContentContext,
      actionableMode, undefined, styleCache);

  const viewportRect = getViewportRect(document);
  const viewportGeometry = toEnclosingRect(viewportRect);
  const initialClip = isInsideUnreachableOverflowContainer ?
      createRect(0, 0, 0, 0) :
      viewportRect;
  let initialFixedClip: Rect|null|undefined;

  // `body`'s `overflow` applies to the viewport rather than to `body`'s own box
  // when `<html>` keeps visible overflow and neither sets containment (CSS
  // Overflow 3 § 3.3, Blink's `Document::ViewportDefiningElement()`). Computed
  // styles still report it on `body`, whose box is often only as tall as the
  // viewport (`height: 100%`) while its content scrolls past it. The checks
  // follow WebKit where it differs from Blink, as confirmed with
  // `ProbeBodyScrollOffset`: only `<html>`'s `overflow-x` matters, and
  // `content-visibility: auto` blocks propagation on `<html>` but not on
  // `<body>` (`hidden` is treated the same way). `<body>`'s computed style is
  // read last so the cheaper checks can short-circuit it.
  const bodyOverflowPropagatedToViewport = actionableMode &&
      getStandardTagName(docElement) === TAG_HTML &&
      getStandardTagName(root) === TAG_BODY &&
      htmlStyle?.overflowX === STYLE_VALUE_VISIBLE &&
      htmlStyle?.contentVisibility !== STYLE_VALUE_AUTO &&
      htmlStyle?.contentVisibility !== STYLE_VALUE_HIDDEN &&
      !hasContainmentForOverflowPropagation(htmlStyle) &&
      !hasContainmentForOverflowPropagation(getComputedStyleForElement(
          root, styleCache));

  // Stack to track the current ancestry chain. At this point it is known that
  // that there is at least a root node that is walkable.
  // We use this to find the correct parent for the current node without
  // needing a full map of all visited nodes.
  const ancestorStack: AncestorStackItem[] = [{
    domNode: root,
    apcNode: rootNode,
    depth,
    isVisible: true,
    clippingContext: addNodeGeometry(
        root, rootNode.contentAttributes, {
          normalClip: initialClip,
          absoluteClip: initialClip,
          get fixedClip() {
            if (initialFixedClip === undefined) {
              initialFixedClip = (isInsideUnreachableOverflowContainer ||
                                  formsContainingBlockForFixed(htmlStyle)) ?
                  initialClip :
                  null;
            }
            return initialFixedClip;
          },
          fixedIsInsideUnreachableOverflowContainer:
              isInsideUnreachableOverflowContainer,
          isInsideUnreachableOverflowContainer,
        },
        actionableMode, includeSensitivePaymentsForRedaction,
        extractAutofillOtpRedactions, extractPasswordScreenshotRedactions,
        bodyOverflowPropagatedToViewport, styleCache),
  }];

  // Matching Blink's `LayoutView`, the root node of each frame should stand for
  // that frame's viewport because consumers use the main frame root's visible
  // box as the reference frame of the tab screenshot (e.g. server-side
  // Set-of-Marks). When `body`'s overflow does not propagate to the viewport,
  // `body` geometry still clips its descendants through the clipping context
  // above.
  if (actionableMode) {
    rootNode.contentAttributes.geometry =
        createViewportGeometry(viewportGeometry);
  }

  // Collect interactive nodes (focused element, selection start/end).
  const interactiveNodeIds = getInteractiveNodeIds(document);
  // Track the active selection during the walk so we can convert raw DOM
  // offsets to collapsed text offsets in one pass.
  const activeSelection = activePreserveRenderedWhitespace ?
      documentGetSelectionMethod.call(document) :
      null;
  if (activeSelection && activeSelection.rangeCount > 0 &&
      !activeSelection.isCollapsed) {
    styleCache.selectionOffsets = {range: activeSelection.getRangeAt(0)};
  }

  setPhase(ApcCrashPhase.TREE_WALK);
  walkTreeAndPopulate(
      root, ancestorStack, document, nonce, maxDepth, interactiveNodeIds,
      actionableMode, paidContentContext, hasCanvas,
      includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
      extractPasswordScreenshotRedactions, styleCache);

  setPhase(ApcCrashPhase.PAGE_INTERACTION);
  const pageInteractionInfo = extractPageInteractionInfo(document);

  if (actionableMode) {
    setPhase(ApcCrashPhase.Z_ORDER);
    computeZOrder(rootNode, document);
  }

  setPhase(ApcCrashPhase.FRAME_DATA);
  const frameData = extractFrameData(
      document, paidContentContext, styleCache.selectionOffsets);

  return {
    rootNode,
    pageInteractionInfo,
    frameData,
    viewportGeometry,
    visibleBoundingBoxesForPasswordRedaction: [],
  };
}

// Walks the DOM subtree rooted at `root` (a document body or a ShadowRoot),
// populating the APC node tree under `ancestorStack[0]`. `ancestorStack` must
// start with that single base item. A separate function so it can recurse into
// open shadow roots, which a TreeWalker does not cross.
function walkTreeAndPopulate(
    root: Node, ancestorStack: AncestorStackItem[], document: Document,
    nonce: string, maxDepth: number, interactiveNodeIds: InteractiveNodeIds,
    actionableMode: boolean, paidContentContext: PaidContentExtractionContext,
    hasCanvas: boolean, includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean, styleCache?: StyleCache,
    inheritedWhitespaceState?: InlineWhitespaceState): void {
  // Create a tree walker to traverse the DOM tree.
  // Uses `undefined` as the filter lambda to avoid performance penalty since
  // the walker would have to cross WebCore C++/JS bridge for every node.
  // Instead, `shouldAcceptNode` will be called at the beginning of the loop
  // and will skip traversal of subtrees that should not be processed like
  // the tree walker does natively.
  const walker = documentCreateTreeWalkerMethod.call(
      document, root, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT,
      undefined);

  // Helper to find the next sibling after the current node's subtree.
  const jumpSubtree = (w: TreeWalker): Node|null => {
    let sibling = w.nextSibling();
    if (sibling) {
      return sibling;
    }
    let parent = w.parentNode();
    while (parent) {
      // Stop traversing up when we reach the extraction root to prevent the
      // TreeWalker from escaping the intended DOM scope.
      if (parent === root) {
        break;
      }
      sibling = w.nextSibling();
      if (sibling) {
        return sibling;
      }
      parent = w.parentNode();
    }
    return null;
  };

  const whitespaceStack: InlineWhitespaceState[] =
      activePreserveRenderedWhitespace ?
      [inheritedWhitespaceState ?? createWhitespaceState(root)] :
      [];

  let currentNode = walker.nextNode();
  while (currentNode) {
    const filterResult = shouldAcceptNode(currentNode, styleCache);
    if (filterResult === NodeFilter.FILTER_REJECT) {
      currentNode = jumpSubtree(walker);
      continue;
    }
    if (filterResult === NodeFilter.FILTER_SKIP) {
      currentNode = walker.nextNode();
      continue;
    }

    // 1. Maintain Stack Invariant & Post-Pruning.
    // Flush exited inline formatting contexts before post-pruning
    // `ancestorStack` so any invisible wrapper holding only a trimmed trailing
    // space is pruned too.
    const currentWsState = activePreserveRenderedWhitespace ?
        updateWhitespaceStack(whitespaceStack, currentNode, styleCache) :
        undefined;

    // Prune (pop) the stack until the top of the stack is an ancestor of the
    // current node so the stack only contains the ancestors of the current
    // node's subtree. The stack size cannot go below 1 (root node) to make
    // sure that all the walked nodes have a parent. The root node is used as
    // the default parent for all the walked nodes (even if they are in
    // different disconnected trees, but this should not happen).
    while (ancestorStack.length > 1) {
      const top = ancestorStack[ancestorStack.length - 1]!;
      if (safeContains(top.domNode, currentNode)) {
        break;
      }

      // We are finished with 'top' (left its subtree).
      // At this point there is no chance for that node to be a parent of a
      // future visited node because its subtree has been fully traversed.
      ancestorStack.pop();

      // Post-Pruning:
      // If the node we just finished was invisible AND has no children (meaning
      // it has no visible content), we remove it. This mimics Blink's logic:
      // "Include hidden node ONLY if it has visible content".
      if (!top.isVisible && top.apcNode.childrenNodes.length === 0) {
        const parent = ancestorStack[ancestorStack.length - 1]!;
        const childrenOfParent = parent.apcNode.childrenNodes;
        // Remove strictly if it's the last child. It should be as the stack
        // follows a LIFO order and is walked pre-order, so the last
        // children corresponds to the node (`top`) that was just popped.
        if (childrenOfParent[childrenOfParent.length - 1] === top.apcNode) {
          childrenOfParent.pop();
          reparentPendingSpaces(
              whitespaceStack, top.apcNode, parent.apcNode,
              childrenOfParent.length);
        }
      }
    }

    if (ancestorStack.length === 0) {
      // End the walk if the stack was emptied which should never happen since
      // the minimum stack size is 1 (root node), but we add this guard for
      // documentation purposes.
      break;
    }

    // 2. Generate Content Node. Skip nodes that are too deep while keep
    // walking the tree since future nodes might be shallow enough.
    generateAndPushContentNode(
        currentNode, nonce, maxDepth, ancestorStack, interactiveNodeIds,
        actionableMode, paidContentContext, hasCanvas,
        includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
        extractPasswordScreenshotRedactions, currentWsState, styleCache);

    // Descend into an open shadow root, which the TreeWalker does not cross.
    // Anchor it at the current stack top (the host's node if emitted, else the
    // nearest emitted ancestor) so shadow content is not dropped. Inline shadow
    // hosts share `currentWsState` so surrounding spaces collapse accurately.
    if (safeNodeType(currentNode) === Node.ELEMENT_NODE) {
      const shadowRoot = safeShadowRoot(currentNode as Element);
      if (shadowRoot) {
        // TODO(crbug.com/537140560): Walk the composed tree so shadow and
        // light-DOM children retain visual order and assigned nodes are
        // visited at their slots.
        walkTreeAndPopulate(
            shadowRoot, [ancestorStack[ancestorStack.length - 1]!], document,
            nonce, maxDepth, interactiveNodeIds, actionableMode,
            paidContentContext, hasCanvas, includeSensitivePaymentsForRedaction,
            extractAutofillOtpRedactions, extractPasswordScreenshotRedactions,
            styleCache,
            currentWsState && currentWsState.container !== currentNode ?
                currentWsState :
                undefined);
      }
    }

    currentNode = walker.nextNode();
  }

  // Don't pop or trim an inherited state (from an inline shadow host);
  // light-DOM siblings may still follow the host.
  const minStackLen = inheritedWhitespaceState ? 1 : 0;
  while (whitespaceStack.length > minStackLen) {
    trimTrailingSpace(whitespaceStack.pop()!);
  }

  // Final Cleanup: Pop remaining items from stack (except root) to apply
  // pruning logic.
  while (ancestorStack.length > 1) {
    const top = ancestorStack.pop()!;
    if (!top.isVisible && top.apcNode.childrenNodes.length === 0) {
      const parent = ancestorStack[ancestorStack.length - 1]!;
      const childrenOfParent = parent.apcNode.childrenNodes;
      childrenOfParent.pop();
      reparentPendingSpaces(
          whitespaceStack, top.apcNode, parent.apcNode,
          childrenOfParent.length);
    }
  }
}
// LINT.ThenChange(//third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.cc)
