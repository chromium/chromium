// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {HAS_BEEN_PASSWORD_SYMBOL} from '//components/autofill/ios/form_util/resources/fill_constants.js';
import {extractAnnotatedPageContent} from '//components/content_extraction/core/resources/annotated_page_content_extraction.js';
import type {AnnotatedPageContentDelegate} from '//components/content_extraction/core/resources/annotated_page_content_extraction.js';
import {ApcCrashPhase, MAX_APC_NODE_DEPTH, MAX_APC_RESPONSE_DEPTH, NONCE_ATTR} from '//components/content_extraction/core/resources/page_content_constants.js';
import {clearApcCrashKeys, getRemoteFrameRemoteToken, setApcCrashConfig, setApcCrashPhase} from '//ios/chrome/browser/intelligence/proto_wrappers/resources/common.js';
import {getNodeId, getOrCreateNodeId} from '//ios/chrome/browser/intelligence/proto_wrappers/resources/dom_node_ids.js';
import {CrWebApi, gCrWeb} from '//ios/web/public/js_messaging/resources/gcrweb.js';

// An HTMLInputElement that can be tracked with a Symbol property to indicate
// it has been a password field.
interface PasswordTrackedElement extends HTMLInputElement {
  [HAS_BEEN_PASSWORD_SYMBOL]?: boolean;
}

function hasBeenPassword(input: HTMLInputElement): boolean {
  return Boolean((input as PasswordTrackedElement)[HAS_BEEN_PASSWORD_SYMBOL]);
}

function getLocalFrameId(contentWindow: Window): string|undefined {
  return (contentWindow as any).__gCrWeb?.getFrameId?.();
}

function isActionableOptimizationEnabled(): boolean {
  // Replaced during FeatureScript placeholder substitution. See
  // ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.mm.
  return (window as any).gCrWebPlaceholderPageContextActionableOptimization ??
      false;
}

const IOS_APC_DELEGATE: AnnotatedPageContentDelegate = {
  getRemoteFrameToken: getRemoteFrameRemoteToken,
  getLocalFrameId,
  getNodeId,
  getOrCreateNodeId,
  hasBeenPassword,
  isActionableOptimizationEnabled,
  setCrashPhase: setApcCrashPhase,
};

// Cache JSON.stringify to protect against website overrides.
const JSONStringify = JSON.stringify;

// Direct prototype references for `Document`, `Element`, `TreeWalker`, and
// subframe elements, used to traverse shadow roots and same-origin subframes
// without cross-realm `instanceof` issues or property clobbering by the page
// (e.g. a form control named `querySelectorAll` or `shadowRoot`).
const shadowRootGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'shadowRoot')?.get;
const documentQuerySelectorAllMethod = Document.prototype.querySelectorAll;
const elementGetAttributeMethod = Element.prototype.getAttribute;
const querySelectorAllMethod = Element.prototype.querySelectorAll;
const documentBodyGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'body')?.get;
const documentTitleGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'title')?.get;
const createTreeWalkerMethod = Document.prototype.createTreeWalker;
const nextNodeMethod = TreeWalker.prototype.nextNode;
const defaultViewGetter =
    Object.getOwnPropertyDescriptor(Document.prototype, 'defaultView')?.get;
const localNameGetter =
    Object.getOwnPropertyDescriptor(Element.prototype, 'localName')?.get;
const iframeContentDocumentGetter =
    Object
        .getOwnPropertyDescriptor(
            HTMLIFrameElement.prototype, 'contentDocument')
        ?.get;
const frameContentDocumentGetter =
    Object
        .getOwnPropertyDescriptor(HTMLFrameElement.prototype, 'contentDocument')
        ?.get;
const objectContentDocumentGetter =
    Object
        .getOwnPropertyDescriptor(
            HTMLObjectElement.prototype, 'contentDocument')
        ?.get;

// Returns the equivalent of `element.shadowRoot` but reads directly from the
// `Element` prototype to prevent clobbering. Only open shadow roots are
// reachable from script; closed shadow roots return null.
function safeShadowRoot(element: Element): ShadowRoot|null {
  return (shadowRootGetter ? shadowRootGetter.call(element) :
                             element.shadowRoot) as ShadowRoot |
      null;
}

// Returns all descendants of `element` matching `selector`, calling the
// `Element` prototype method directly to prevent clobbering.
function safeQuerySelectorAllAsArray(
    element: Element, selector: string): Element[] {
  return Array.from(querySelectorAllMethod.call(element, selector));
}

function safeDocumentBody(doc: Document): HTMLElement|null {
  return documentBodyGetter ? documentBodyGetter.call(doc) : null;
}

function safeDocumentTitle(doc: Document): string {
  return documentTitleGetter ? documentTitleGetter.call(doc) : '';
}

// Model that contains the link data for anchor tags that are extracted.
interface LinkData {
  href: string;
  linkText: string | null;
}

// Model that represents a frame on a different origin from the main frame that
// can't have its content extracted which is identified with a `remoteToken` to
// let the browser graft the content for this frame later on.
interface CrossOriginFrameData {
  remoteToken: string;
}

// Model that contains the frame data of a frame on the same origin as the
// parent frame (this frame). This can be the main frame itself.
interface SameOriginFrameData {
  currentNodeInnerText: string;
  children: RemoteFrameData[];
  sourceUrl: string;
  title: string;
  links?: LinkData[];
}

// Data extracted on remote frames (other than the main frame) on the same
// or different origin.
type RemoteFrameData = SameOriginFrameData | CrossOriginFrameData;

// Maximum number of eligibility meta tags collected per extraction.
const MAX_ELIGIBILITY_META_TAGS = 64;

// A `<meta name="..." content="...">` tag collected for native eligibility
// checks.
interface EligibilityMetaTag {
  name: string;
  content: string;
}

// Payload returned when a frame skips content extraction (e.g. non-top-most
// same-origin frame or body-less document) but still carries eligibility meta
// tags for native evaluation.
interface EligibilityMetaTagsOnlyData {
  eligibilityMetaTagsOnly: true;
  eligibilityMetaTags: EligibilityMetaTag[];
}

// Model for when the page context should be detached.
interface DetachData {
  shouldDetachPageContext: boolean;
}

// Result of the standalone detach and meta-tag check.
interface CheckShouldDetachResult {
  shouldDetachPageContext: boolean;
  eligibilityMetaTags?: EligibilityMetaTag[];
}

// The result of the extraction can be one of the following types. `null` is
// used if extraction failed for some reason.
type ExtractionResult = DetachData|EligibilityMetaTagsOnlyData|string|null;

// Returns the same-origin `contentDocument` for iframe/frame/object elements
// without using `instanceof` (which fails across realms for nested subframes)
// or direct property reads that a page could clobber.
function safeSubframeContentDocument(element: Element): Document|null {
  const localName =
      localNameGetter ? localNameGetter.call(element) : element.localName;
  let getter: (() => Document | null)|undefined;
  if (localName === 'iframe') {
    getter = iframeContentDocumentGetter;
  } else if (localName === 'frame') {
    getter = frameContentDocumentGetter;
  } else if (localName === 'object') {
    getter = objectContentDocumentGetter;
  } else {
    return null;
  }
  if (!getter) {
    return null;
  }
  try {
    return getter.call(element) ?? null;
  } catch {
    return null;
  }
}

// Evaluates the detach check snippet for `doc` (and its `defaultView` window).
function shouldDetachDocument(doc: Document): boolean {
  let win: Window|null = null;
  try {
    win = defaultViewGetter ? defaultViewGetter.call(doc) : null;
  } catch {
  }
  // This statement is replaced by a function block during placeholder
  // replacement. See
  // ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.mm.
  // Passing `{}` when `defaultView` is null avoids falling back to the outer
  // realm's `window` on detached documents while still passing `doc`.
  return Boolean(
      (window as any).gCrWebPlaceholderPageContextShouldDetach(win ?? {}, doc));
}

// Collects unvisited same-origin subframe documents reachable from `doc`'s
// light DOM or open shadow DOM.
function collectSameOriginChildDocs(
    doc: Document, visitedDocs: Set<Document>): Document[] {
  const childDocs: Document[] = [];
  const roots: Array<Document|ShadowRoot> = [doc];
  while (roots.length > 0) {
    const root = roots.pop()!;
    const walker =
        createTreeWalkerMethod.call(doc, root, NodeFilter.SHOW_ELEMENT);
    let node: Element|null;
    while ((node = nextNodeMethod.call(walker) as Element | null)) {
      const shadowRoot = safeShadowRoot(node);
      if (shadowRoot) {
        roots.push(shadowRoot);
      }
      const childDoc = safeSubframeContentDocument(node);
      if (childDoc && !visitedDocs.has(childDoc)) {
        childDocs.push(childDoc);
      }
    }
  }
  return childDocs;
}

// Builds a normalized set of lowercase meta tag names to collect.
function buildNormalizedMetaTagNameSet(metaTagNames?: string[]): Set<string> {
  const nameSet = new Set<string>();
  if (!metaTagNames) {
    return nameSet;
  }
  for (const name of metaTagNames) {
    const normalized = name.toLowerCase();
    if (normalized) {
      nameSet.add(normalized);
    }
  }
  return nameSet;
}

// Collects matching `<meta name="..." content="...">` tags from `doc` into
// `outTags`, deduplicated up to `MAX_ELIGIBILITY_META_TAGS`. Returns true if
// more than `MAX_ELIGIBILITY_META_TAGS` distinct requested tags are present or
// if querying/reading `<meta>` attributes throws so callers fail closed.
function collectEligibilityMetaTagsFromDocument(
    doc: Document, metaTagNameSet: Set<string>, outTags: EligibilityMetaTag[],
    seenKeys: Set<string>): boolean {
  if (metaTagNameSet.size === 0) {
    return false;
  }
  let metas: NodeListOf<Element>;
  try {
    metas = documentQuerySelectorAllMethod.call(doc, 'meta[name]');
  } catch {
    return true;
  }
  for (const meta of metas) {
    let rawName: string|null = null;
    let content: string|null = null;
    try {
      rawName = elementGetAttributeMethod.call(meta, 'name');
      content = elementGetAttributeMethod.call(meta, 'content');
    } catch {
      return true;
    }
    if (!rawName) {
      continue;
    }
    const normalizedName = rawName.toLowerCase();
    if (!metaTagNameSet.has(normalizedName)) {
      continue;
    }
    const normalizedContent = content ?? '';
    const key = `${normalizedName}\0${normalizedContent}`;
    if (seenKeys.has(key)) {
      continue;
    }
    if (outTags.length >= MAX_ELIGIBILITY_META_TAGS) {
      return true;
    }
    seenKeys.add(key);
    outTags.push({name: normalizedName, content: normalizedContent});
  }
  return false;
}

// Returns true if any same-origin subframe document reachable from `rootDoc`
// (excluding `rootDoc` itself) signals that PageContext should detach, if
// distinct requested meta tags exceed `MAX_ELIGIBILITY_META_TAGS`, or if DOM
// meta-tag queries throw, while collecting any requested eligibility meta tags
// along the traversal.
function shouldDetachSameOriginSubframes(
    rootDoc: Document, metaTagNameSet: Set<string>,
    outTags: EligibilityMetaTag[], seenKeys: Set<string>): boolean {
  const visitedDocs = new Set<Document>([rootDoc]);
  const pendingDocs = collectSameOriginChildDocs(rootDoc, visitedDocs);

  while (pendingDocs.length > 0) {
    const doc = pendingDocs.pop()!;
    if (visitedDocs.has(doc)) {
      continue;
    }
    visitedDocs.add(doc);

    if (shouldDetachDocument(doc) ||
        collectEligibilityMetaTagsFromDocument(
            doc, metaTagNameSet, outTags, seenKeys)) {
      return true;
    }

    const childDocs = collectSameOriginChildDocs(doc, visitedDocs);
    for (const childDoc of childDocs) {
      pendingDocs.push(childDoc);
    }
  }
  return false;
}

// Returns true when running in a child frame whose immediate parent shares a
// non-opaque origin, meaning the top-most same-origin ancestor already handles
// extraction and subframe detach traversal for this subtree.
function isNonTopMostSameOriginFrame(): boolean {
  return window.self !== window.top && location.origin !== 'null' &&
      location.ancestorOrigins?.[0] === location.origin;
}

// Collects the innerText of a node, additionally piercing open Shadow DOM
// roots whose text is not reflected in Element.innerText. Nested shadow roots
// are handled through the recursion. Closed shadow roots are inaccessible from
// script and are skipped. Shadow roots are accessed through clobbering-safe
// helpers so a hostile page cannot break extraction.
function getInnerTextIncludingShadowDom(node: Element): string {
  const texts: string[] = [];
  const nodeText = ((node as HTMLElement).innerText ?? '').trim();
  if (nodeText) {
    texts.push(nodeText);
  }
  // The node itself and its light-DOM descendants may be shadow hosts.
  // querySelectorAll does not cross shadow boundaries, so shadow hosts nested
  // inside another shadow tree are reached via the recursion.
  const hosts: Element[] = safeQuerySelectorAllAsArray(node, '*');
  if (safeShadowRoot(node)) {
    hosts.unshift(node);
  }
  for (const host of hosts) {
    const shadowRoot = safeShadowRoot(host);
    if (!shadowRoot) {
      continue;
    }
    // Iterate all child nodes (not just elements) so text authored directly
    // under the shadow root (e.g. `root.textContent = 'hi'`) is not dropped.
    for (const shadowChild of shadowRoot.childNodes) {
      let shadowText = '';
      if (shadowChild.nodeType === Node.ELEMENT_NODE) {
        shadowText = getInnerTextIncludingShadowDom(shadowChild as Element);
      } else if (shadowChild.nodeType === Node.TEXT_NODE) {
        shadowText = (shadowChild.textContent ?? '').trim();
      }
      if (shadowText) {
        texts.push(shadowText);
      }
    }
  }
  // `innerText` above collects all light-DOM text at once. Shadow-DOM chunks
  // are therefore appended after it rather than inserted at their visual
  // positions.
  return texts.join('\n');
}

// Recursively constructs the innerText tree for the passed node and its
// children iframes. Content extraction can only take place on nodes on the same
// origin as the main frame which is represented by SameOriginFrameData. Iframes
// on a different origin that can't have their content extracted from here are
// represented by CrossOriginFrameData that contains a token that allows the
// browser grafting the frame content later. Returns null if extraction can't be
// done.
const constructInnerTextTree =
  (node: HTMLElement | null, frameURL: string, frameTitle: string,
    nonceAttributeValue: string, keepCrossOriginFrameData: boolean): SameOriginFrameData | null => {
    // Early return if the node is null, not an HTMLElement, or already
    // processed.
    if (!node || node.getAttribute(NONCE_ATTR) === nonceAttributeValue) {
      return null;
    }

    // Mark node as processed.
    node.setAttribute(NONCE_ATTR, nonceAttributeValue);

    // Get all nested iframes within the current node.
    const nestedIframes = node.getElementsByTagName('iframe');
    const childNodeInnerTexts = [...nestedIframes].map((iframe) => {
      if (!iframe) {
        return null;
      }

      const contentDoc = safeSubframeContentDocument(iframe);
      if (!contentDoc) {
        return keepCrossOriginFrameData ? {
          remoteToken: getRemoteFrameRemoteToken(iframe),
        } as CrossOriginFrameData :
          null;
      }

      const iframeBody = safeDocumentBody(contentDoc);
      const iframeTitle = safeDocumentTitle(contentDoc);

      // Recursively construct the innerText tree for the iframe's body.
      return iframeBody ?
        constructInnerTextTree(
          iframeBody, iframe.src, iframeTitle, nonceAttributeValue,
          keepCrossOriginFrameData) :
        null;
    });

    const result: SameOriginFrameData = {
      currentNodeInnerText: getInnerTextIncludingShadowDom(node),
      children: childNodeInnerTexts.filter((item) => item !== null) as
          RemoteFrameData[],
      sourceUrl: frameURL,
      title: frameTitle,
    };

    // Add all the frame's anchor tags to a links array with their HREF/URL
    // and textContent.
    const linksArray: LinkData[] = [];
    const anchorElements =
      node.querySelectorAll<HTMLAnchorElement>('a[href]');
    anchorElements.forEach((anchor) => {
      linksArray.push({
        href: (anchor instanceof SVGAElement) ? anchor.href.baseVal :
          anchor.href,
        linkText: anchor.textContent,
      });
    });
    result.links = linksArray;

    return result;
  };

const DETACH_ONLY_APC_CRASH_CONFIG = 'detach_only|none';

// Formats the active extraction mode and applicable boolean flags into a
// compact, PII-safe `apc_cfg` value (pipe-delimited mode and comma-separated
// flags, or `none`). Only flags that affect the chosen extraction mode are
// included.
function formatApcCrashConfig(
    keepCrossOriginFrameData: boolean, useRichExtraction: boolean,
    actionableMode: boolean, extractPaidContent: boolean,
    attemptPaidContentJsonFixing: boolean,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean): string {
  const mode =
      useRichExtraction ? (actionableMode ? 'rich_act' : 'rich') : 'inner_text';
  const flags: string[] = [];
  if (useRichExtraction) {
    if (extractPaidContent) {
      flags.push('paid');
      if (attemptPaidContentJsonFixing) {
        flags.push('jfix');
      }
    }
    if (includeSensitivePaymentsForRedaction) {
      flags.push('pay');
    }
    if (extractAutofillOtpRedactions) {
      flags.push('otp');
    }
    if (extractPasswordScreenshotRedactions) {
      flags.push('pwd');
    }
  } else if (keepCrossOriginFrameData) {
    flags.push('xorig');
  }
  return `${mode}|${flags.length > 0 ? flags.join(',') : 'none'}`;
}

/**
 * Runs the page context extraction body while updating `apc_phase` crash keys.
 * Kept separate from `extractPageContext` so all normal and early-return paths
 * share a single `clearApcCrashKeys()` site.
 */
function extractPageContextImpl(
    nonce: string, keepCrossOriginFrameData: boolean,
    useRichExtraction: boolean, actionableMode: boolean,
    extractPaidContent: boolean, attemptPaidContentJsonFixing: boolean,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    preserveRenderedWhitespace: boolean = true,
    metaTagNames?: string[]): ExtractionResult {
  // Always check this frame's own document first so frames unreachable from a
  // parent DOM walk (e.g. inside a closed shadow root) still trigger detach
  // before non-top-most same-origin frames exit early.
  if (shouldDetachDocument(document)) {
    return {shouldDetachPageContext: true} as DetachData;
  }

  const metaTagNameSet = buildNormalizedMetaTagNameSet(metaTagNames);
  const metaTags: EligibilityMetaTag[] = [];
  const seenKeys = new Set<string>();
  if (collectEligibilityMetaTagsFromDocument(
          document, metaTagNameSet, metaTags, seenKeys)) {
    return {shouldDetachPageContext: true} as DetachData;
  }

  // The script should only run if it has no same-origin parent. (The script
  // should only start execution on top-most nodes of a given origin).
  if (isNonTopMostSameOriginFrame()) {
    // Not the top-most same-origin frame, early exit without re-walking
    // subtrees already reachable from the top-most same-origin ancestor.
    // Still walk nested same-origin subframes (`about:blank`/`srcdoc`) and
    // return `eligibilityMetaTagsOnly` whenever metadata inspection was
    // requested so closed-shadow or path-scoped descendants are covered and
    // native callers can distinguish "0 matching tags" from `std::nullopt`.
    if (metaTagNameSet.size > 0) {
      if (shouldDetachSameOriginSubframes(
              document, metaTagNameSet, metaTags, seenKeys)) {
        return {shouldDetachPageContext: true} as DetachData;
      }
      return {
        eligibilityMetaTagsOnly: true,
        eligibilityMetaTags: metaTags,
      };
    }
    return null;
  }

  if (shouldDetachSameOriginSubframes(
          document, metaTagNameSet, metaTags, seenKeys)) {
    return {shouldDetachPageContext: true} as DetachData;
  }

  if (useRichExtraction) {
    // We reserve 1 depth unit to account for the wrapping `PageContent`
    // object. The `PageContent` object itself adds one level of nesting to
    // the structure parsed by `ValueResultFromWKResult` on the native side.
    const maxDepth = MAX_APC_RESPONSE_DEPTH - MAX_APC_NODE_DEPTH;
    const apc = extractAnnotatedPageContent(
        document, nonce, 0, maxDepth, actionableMode, extractPaidContent,
        attemptPaidContentJsonFixing, includeSensitivePaymentsForRedaction,
        extractAutofillOtpRedactions, extractPasswordScreenshotRedactions,
        IOS_APC_DELEGATE, preserveRenderedWhitespace);
    if (apc && metaTags.length > 0) {
      (apc as any).eligibilityMetaTags = metaTags;
    } else if (!apc && metaTagNameSet.size > 0) {
      return {
        eligibilityMetaTagsOnly: true,
        eligibilityMetaTags: metaTags,
      };
    }
    setApcCrashPhase(ApcCrashPhase.JSON_STRINGIFY);
    return JSONStringify(apc);
  }

  setApcCrashPhase(ApcCrashPhase.INNER_TEXT);

  // Recursively constructs the tree from the root node.
  const innerTextTree = constructInnerTextTree(
      safeDocumentBody(document), window.location.href,
      safeDocumentTitle(document), nonce, keepCrossOriginFrameData);
  if (innerTextTree && metaTags.length > 0) {
    (innerTextTree as any).eligibilityMetaTags = metaTags;
  } else if (!innerTextTree && metaTagNameSet.size > 0) {
    return {
      eligibilityMetaTagsOnly: true,
      eligibilityMetaTags: metaTags,
    };
  }
  setApcCrashPhase(ApcCrashPhase.JSON_STRINGIFY);
  return JSONStringify(innerTextTree);
}

// Sets `apc_cfg` / `apc_phase` crash keys for the duration of `fn`, clearing
// them on return or unreportable throws.
function runWithApcCrashKeys<T>(config: string, fn: () => T): T {
  setApcCrashConfig(config);
  setApcCrashPhase(ApcCrashPhase.DETACH_CHECK);

  try {
    const result = fn();
    clearApcCrashKeys();
    return result;
  } catch (error) {
    // TODO(crbug.com/561519841): Remove once `catchAndReportErrors` in
    // `//ios/web/public/js_messaging/resources/error_reporting.ts` clears
    // crash keys unconditionally on thrown exceptions.
    const isReportableError = error instanceof Error &&
        Boolean(error.message) && Boolean(error.stack);
    if (!isReportableError) {
      clearApcCrashKeys();
    }
    throw error;
  }
}

// Extracts the page context in a tree structure starting from the document body
// as the root, and recursively traverses through same-origin nested iframes to
// retrieve their context as well, constructing the tree structure. iframes are
// marked as processed with a nonce to avoid double extracting the context from
// frames, but only for the current run. Early returns if the PageContext should
// be detached, or the frame is not the top-most same-origin frame.
function extractPageContext(
    nonce: string, keepCrossOriginFrameData: boolean,
    useRichExtraction: boolean, actionableMode: boolean,
    extractPaidContent: boolean, attemptPaidContentJsonFixing: boolean,
    includeSensitivePaymentsForRedaction: boolean,
    extractAutofillOtpRedactions: boolean,
    extractPasswordScreenshotRedactions: boolean,
    preserveRenderedWhitespace: boolean = true,
    metaTagNames?: string[]): ExtractionResult {
  const config = formatApcCrashConfig(
      keepCrossOriginFrameData, useRichExtraction, actionableMode,
      extractPaidContent, attemptPaidContentJsonFixing,
      includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
      extractPasswordScreenshotRedactions);
  return runWithApcCrashKeys(
      config,
      () => extractPageContextImpl(
          nonce, keepCrossOriginFrameData, useRichExtraction, actionableMode,
          extractPaidContent, attemptPaidContentJsonFixing,
          includeSensitivePaymentsForRedaction, extractAutofillOtpRedactions,
          extractPasswordScreenshotRedactions, preserveRenderedWhitespace,
          metaTagNames));
}

// Evaluates the detach check across the current frame and any same-origin
// subframes reachable from its DOM, and collects requested eligibility meta
// tags.
function checkShouldDetach(metaTagNames?: string[]): CheckShouldDetachResult {
  return runWithApcCrashKeys(DETACH_ONLY_APC_CRASH_CONFIG, () => {
    if (shouldDetachDocument(document)) {
      return {shouldDetachPageContext: true};
    }
    const metaTagNameSet = buildNormalizedMetaTagNameSet(metaTagNames);
    const metaTags: EligibilityMetaTag[] = [];
    const seenKeys = new Set<string>();
    if (collectEligibilityMetaTagsFromDocument(
            document, metaTagNameSet, metaTags, seenKeys) ||
        shouldDetachSameOriginSubframes(
            document, metaTagNameSet, metaTags, seenKeys)) {
      return {shouldDetachPageContext: true};
    }
    if (metaTags.length > 0) {
      return {shouldDetachPageContext: false, eligibilityMetaTags: metaTags};
    }
    return {shouldDetachPageContext: false};
  });
}

const pageExtractorApi = new CrWebApi('pageContextExtractor');

pageExtractorApi.addFunction('checkShouldDetach', checkShouldDetach);
pageExtractorApi.addFunction('extractPageContext', extractPageContext);

gCrWeb.registerApi(pageExtractorApi);
