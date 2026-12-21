// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';

import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';
import {previousReadHighlightClass} from '../read_aloud/movement.js';
import {getReadAloudModel} from '../read_aloud/read_aloud_model.js';
import {ReadAloudNode} from '../read_aloud/read_aloud_types.js';
import {SpeechController} from '../read_aloud/speech_controller.js';
import {isBlockTrackingEnabled, isDistilledByReadability, LOG_EMPTY_DELAY_MS} from '../shared/common.js';
import {LinkStatus, ReadAnythingLogger} from '../shared/read_anything_logger.js';
import {getReadingModeTextNodes} from '../shared/tree_traversal.js';

import type {ContentBrowserProxy, SkiaImageBitmap} from './content_browser_proxy.js';
import {ContentBrowserProxyImpl} from './content_browser_proxy.js';
import {NodeStore} from './node_store.js';
import {removeExtraneousElementsFrom} from './readability_content_processing.js';
import {ReadabilityImageClassifier} from './readability_image_classifier.js';

// Sanitizer options for distilled HTML rendered in Reading mode.
const READABILITY_SET_HTML_OPTIONS: SetHtmlOptions = {
  sanitizer: {
    removeElements: [
      'dialog',
      'link',
      'meta',
      'style',
      'template',
      // Also remove <style> elements inside <svg>, which use the SVG namespace.
      {name: 'style', namespace: 'http://www.w3.org/2000/svg'},
    ],
    removeAttributes: ['class', 'data-link', 'popover', 'style'],
  },
};

const DATA_PREFIX = 'data-';
const LINK_DATA_ATTR = 'link';
const LINKS_OFF_TAG = 'span';
const LINKS_ON_TAG = 'a';
const LINKS_OFF_SELECTOR = `${LINKS_OFF_TAG}[${DATA_PREFIX}${LINK_DATA_ATTR}]`;
export const HIGHLIGHTED_LINK_CLASS = 'highlighted-link';
export const PDF_BLOCK_IMAGE_CLASS = 'pdf-block-image';
// Rendered area (CSS px^2) at or above which a PDF image renders on its own
// line. Smaller images (e.g., icons) stay inline.
// TODO(crbug.com/594426817): Place PDF images at their real reading position
// instead of trailing the page's last text run.
const PDF_BLOCK_IMAGE_MIN_AREA_PX = 64 * 64;

// Reading mode sometimes needs to use a different html tag to display a
// particular node than the one used in the main panel. This maps the tags
// received from the renderer to the tag to use in Reading mode.
const SCREEN2X_TAG_TO_RM_TAG: Map<string, string> = new Map([
  // getHtmlTag might return '#document' which is not a valid to pass to
  // createElement.
  ['#document', 'div'],
  // Only one body tag is allowed per document.
  ['body', 'div'],
  // details tags hide content beneath them if closed. If opened, there is
  // content underneath we should show, but surrounding it with a generic
  // details tag causes it to be hidden in reading mode. So use a div instead.
  // In the cases that the details are closed, then nothing will be returned
  // beneath the details tag so nothing is rendered on reading mode.
  ['details', 'div'],
  ['img', 'canvas'],
  // Buttons are sometimes distilled but button click logic isn't handled
  // by reading mode, so these shouldn't be distilled as clickable elements.
  ['button', 'div'],
  // Reading mode shouldn't be distilling input elements, but if this ever
  // happens, ensure they're converted to divs so that an interactable
  // element isn't shown on the reading mode panel.
  ['input', 'div'],
  // List markers are rendered via CSS or synthesized for speech, not as
  // '<::marker>' elements.
  ['::marker', 'span'],
]);

// Readability doesn't need to replace as many tags as Screen2x. If there's
// more overlap in the future, the Screen2x map and the Readability map
// may need to be merged more.
const READABILITY_TAG_TO_RM_TAG: Map<string, string> = new Map([
  ['button', 'div'],
  ['details', 'div'],
  ['mark', 'div'],
  ['i', 'b'],
  ['em', 'b'],
]);

const READABILITY_REPLACED_ELEMENTS_SELECTOR =
    [...READABILITY_TAG_TO_RM_TAG.keys(), ':not(:defined)'].join(',');

// Standard namespace URIs used to filter Sanitizer.get().elements to safe HTML
// and MathML tags (excluding SVG).
const HTML_NAMESPACE = 'http://www.w3.org/1999/xhtml';
const MATHML_NAMESPACE = 'http://www.w3.org/1998/Math/MathML';

// Allowed HTML and MathML tags derived from the browser's default Sanitizer
// allowlist. Anything outside this set (such as registered WebUI custom
// elements or active tags like <style>/<script>) falls back to an inert <span>.
function getScreen2xAllowedTags(): Set<string> {
  const sanitizer = new Sanitizer();
  // Exclude document-level tags that shouldn't be created inside #container.
  // ('body' is also mapped to 'div' in SCREEN2X_TAG_TO_RM_TAG.)
  for (const tag of ['body', 'head', 'html', 'title']) {
    sanitizer.removeElement(tag);
  }

  const allowed = new Set<string>();
  for (const el of sanitizer.get().elements ?? []) {
    if (typeof el !== 'string' &&
        (el.namespace === HTML_NAMESPACE ||
         el.namespace === MATHML_NAMESPACE)) {
      allowed.add(el.name);
    }
  }
  return allowed;
}

const SCREEN2X_ALLOWED_TAGS: Set<string> = getScreen2xAllowedTags();

// The tags of the elements that are registered as blocks in the NodeStore when
// block tracking is enabled (see ContentController.buildSubtree_). A block
// is an element whose text is translated as a unit, and which translation
// doesn't replace, so it can be used to map selections of translated text to
// the text in the AX tree. When blocks are nested, text belongs to the
// innermost block. Only used when building content from the AX tree (see
// buildSubtree_), not for Readability distillation.
const SCREEN2X_BLOCK_TAGS: Set<string> = new Set([
  'BLOCKQUOTE',
  'CAPTION',
  'DD',
  'DIV',
  'DT',
  'FIGCAPTION',
  'H1',
  'H2',
  'H3',
  'H4',
  'H5',
  'H6',
  'LI',
  'P',
  'PRE',
  'TD',
  'TH',
]);

export interface ContentListener {
  // Called when the current state changes between the different ContentTypes.
  onContentStateChange(): void;
  // Called when the new content is determined to be a different page from
  // before.
  onNewPageDrawn(): void;
  // Called when any content on the page has changed. e.g. content is added or
  // removed.
  onContentChange(): void;
}

export enum ContentType {
  // Reading mode is loading and may or may not have content when it finishes.
  LOADING,
  // There is no content to display but the user can try to select text to get
  // content.
  NO_CONTENT,
  // There is no content to display and the user cannot select text to get
  // content.
  NO_SELECTABLE_CONTENT,
  // There is content displayed in Reading mode.
  HAS_CONTENT,
  // There is no content to display, Reading mode was opened to translate, and
  // the user can try to select text to translate.
  NO_CONTENT_TRANSLATION,
}

// Whether content is hidden because of a translation of it. Mirrors the
// renderer's ReadAnythingAppModel::TranslationState, which is passed as a
// number.
// LINT.IfChange(ReadAnythingTranslationState)
export enum TranslationState {
  // The content is shown as usual.
  NONE = 0,
  // The content is drawn (so it can be translated) but kept behind the loading
  // screen until it's translated.
  AWAITING = 1,
  // The translation failed, so the translation empty state is shown instead of
  // the untranslated content, which is drawn but hidden so it can still be
  // translated.
  FAILED = 2,
}
// LINT.ThenChange(//chrome/renderer/accessibility/read_anything/read_anything_app_model.h:ReadAnythingTranslationState)

export interface ContentState {
  type: ContentType;
  imagePath: string;
  darkImagePath: string;
  heading: string;
  subheading: string;
}

// Use a Record to enforce that every ContentType has a corresponding
// ContentState.
const CONTENT_STATES: Record<ContentType, ContentState> = {
  [ContentType.LOADING]: {
    type: ContentType.LOADING,
    imagePath: '//resources/images/throbber_small.svg',
    darkImagePath: '//resources/images/throbber_small_dark.svg',
    heading: loadTimeData.getString('readAnythingLoadingMessage'),
    subheading: '',
  },
  [ContentType.NO_CONTENT]: {
    type: ContentType.NO_CONTENT,
    imagePath: './images/empty_state.svg',
    darkImagePath: './images/empty_state.svg',
    heading: loadTimeData.getString('emptyStateHeader'),
    subheading: loadTimeData.getString('emptyStateSubheader'),
  },
  [ContentType.NO_CONTENT_TRANSLATION]: {
    type: ContentType.NO_CONTENT_TRANSLATION,
    imagePath: './images/empty_state.svg',
    darkImagePath: './images/empty_state.svg',
    heading: loadTimeData.getString('emptyStateTranslationHeader'),
    subheading: loadTimeData.getString('emptyStateSubheader'),
  },
  [ContentType.NO_SELECTABLE_CONTENT]: {
    type: ContentType.NO_SELECTABLE_CONTENT,
    imagePath: './images/empty_state.svg',
    darkImagePath: './images/empty_state.svg',
    heading: loadTimeData.getString('notSelectableHeader'),
    subheading: loadTimeData.getString('emptyStateSubheader'),
  },
  [ContentType.HAS_CONTENT]: {
    type: ContentType.HAS_CONTENT,
    imagePath: '',
    darkImagePath: '',
    heading: '',
    subheading: '',
  },
};

// TODO: crbug.com/440400392- Investigate extracting instances of referencing
// read aloud model directly to an observer.

// Handles the business logic for the visual content of the Reading mode panel.
// This class also is responsible for updating read aloud model when the
// visual content changes.
export class ContentController {
  private nodeStore_: NodeStore = NodeStore.getInstance();
  private speechController_: SpeechController = SpeechController.getInstance();
  private logger_: ReadAnythingLogger = ReadAnythingLogger.getInstance();
  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();
  private contentBrowserProxy_: ContentBrowserProxy =
      ContentBrowserProxyImpl.getInstance();

  private readonly listeners_: ContentListener[] = [];
  private currentState_: ContentState = CONTENT_STATES[ContentType.NO_CONTENT];
  private previousRootId_?: number;

  // Whether content is kept behind the loading screen or the translation empty
  // state because of a translation.
  private translationState_: TranslationState = TranslationState.NONE;
  // Whether content was drawn but is hidden until it's translated, either
  // while awaiting translation or after a translation failed.
  private isHidingContentForTranslation_: boolean = false;

  // Holds the text nodes extracted from the current rendered distillation.
  // This array ensures that we can link a DOM node back to its AXTree
  // mapping for text selection via its index in this array.
  private renderedTextNodes_: Node[] = [];

  constructor() {
    this.contentBrowserProxy_.onImageDownloaded.addListener(
        this.onImageDownloaded.bind(this));
    this.contentBrowserProxy_.onNodeWillBeDeleted.addListener(
        this.onNodeWillBeDeleted.bind(this));
    this.contentBrowserProxy_.showEmpty.addListener(this.setEmpty.bind(this));
    this.contentBrowserProxy_.onTranslationStateChanged.addListener(() => {
      this.setTranslationState_(
          this.contentBrowserProxy_.getTranslationState());
    });
    // The browser may have signaled before this listener was registered.
    this.translationState_ = this.contentBrowserProxy_.getTranslationState();
  }

  getState(): ContentState {
    return this.currentState_;
  }

  // Whether content has been drawn but is kept behind the loading screen until
  // its translation is shown or fails. The state is LOADING while this is true.
  isHidingContentForTranslation(): boolean {
    return this.isHidingContentForTranslation_;
  }

  setState(type: ContentType) {
    if (type === ContentType.HAS_CONTENT &&
        this.translationState_ === TranslationState.FAILED) {
      // Keep showing the translation empty state instead of the untranslated
      // content, which is drawn so it can still be translated.
      this.applyState_(
          ContentType.NO_CONTENT_TRANSLATION, /*hideForTranslation=*/ true);
    } else if (
        type === ContentType.HAS_CONTENT &&
        this.translationState_ === TranslationState.AWAITING) {
      // Keep the state matching what's shown: the content is drawn so it can
      // be translated, but stays behind the loading screen until then.
      this.applyState_(ContentType.LOADING, /*hideForTranslation=*/ true);
    } else {
      this.applyState_(type, /*hideForTranslation=*/ false);
    }
  }

  private applyState_(type: ContentType, hideForTranslation: boolean) {
    // Listeners are also notified when only `hideForTranslation` changes, so
    // that content hidden behind the loading screen is still drawn.
    const changed = type !== this.currentState_.type ||
        hideForTranslation !== this.isHidingContentForTranslation_;
    this.isHidingContentForTranslation_ = hideForTranslation;
    if (!changed) {
      return;
    }
    this.currentState_ = CONTENT_STATES[type];
    this.listeners_.forEach(l => l.onContentStateChange());
  }

  private setTranslationState_(state: TranslationState) {
    if (state === this.translationState_) {
      return;
    }
    this.translationState_ = state;
    // Content that's drawn, whether it's shown or already hidden for a
    // translation, stays drawn so that it can be translated.
    const hasDrawnContent =
        this.hasContent() || this.isHidingContentForTranslation_;
    switch (state) {
      case TranslationState.AWAITING:
        if (hasDrawnContent) {
          this.applyState_(ContentType.LOADING, /*hideForTranslation=*/ true);
        }
        break;
      case TranslationState.FAILED:
        // Show the translation empty state instead of the untranslated
        // content, whether it's shown or hidden behind the loading screen.
        this.applyState_(
            ContentType.NO_CONTENT_TRANSLATION,
            /*hideForTranslation=*/ hasDrawnContent);
        break;
      case TranslationState.NONE:
        // The content was translated, the user made a selection, or reading
        // mode stopped waiting, so show the content.
        if (this.isHidingContentForTranslation_) {
          this.applyState_(
              ContentType.HAS_CONTENT, /*hideForTranslation=*/ false);
        }
        break;
      default:
        // The state comes from the renderer, which only sends the values in
        // TranslationState.
        assertNotReachedCase(state, `Invalid translation state: ${state}`);
    }
  }

  hasContent(): boolean {
    return this.currentState_.type === ContentType.HAS_CONTENT;
  }

  isEmpty(): boolean {
    return this.currentState_.type === ContentType.NO_CONTENT ||
        this.currentState_.type === ContentType.NO_SELECTABLE_CONTENT ||
        this.currentState_.type === ContentType.NO_CONTENT_TRANSLATION;
  }

  attemptToRedistill() {
    this.setEmpty();
    this.contentBrowserProxy_.onNoTextContent();
  }

  setEmpty() {
    const noContentType = this.getNoContentType_();
    if (this.isEmpty() && this.currentState_.type === noContentType) {
      return;
    }
    // Log the empty state only after a short delay. Sometimes the empty state
    // is only shown very briefly before the content is distilled, so we don't
    // need to count those instances as a failure to distill.
    setTimeout(() => {
      if (this.isEmpty()) {
        this.logger_.logEmptyState();
      }
    }, LOG_EMPTY_DELAY_MS);
    this.setState(noContentType);
  }

  private getNoContentType_() {
    if (this.contentBrowserProxy_.isGoogleDocs()) {
      return ContentType.NO_SELECTABLE_CONTENT;
    }
    // Without an active tree (restricted/disallowed pages, or other no-tree
    // states like startup, no WebContents, or after tree destruction), there is
    // no page content to select.
    if (!this.contentBrowserProxy_.hasActiveTree()) {
      return ContentType.NO_SELECTABLE_CONTENT;
    }
    // Distillation that finds no content while awaiting a translation means
    // there's nothing to translate. A translated PDF is redistilled as more of
    // it loads, so a later distillation that finds no content is still part of
    // the translation.
    const isTranslatedPdf = this.visualBrowserProxy_.isPdf() &&
        this.contentBrowserProxy_.isContentTranslated();
    return this.translationState_ !== TranslationState.NONE || isTranslatedPdf ?
        ContentType.NO_CONTENT_TRANSLATION :
        ContentType.NO_CONTENT;
  }

  addListener(listener: ContentListener) {
    this.listeners_.push(listener);
  }

  onNodeWillBeDeleted(nodeId: number) {
    const deletedNode = this.nodeStore_.getDomNode(nodeId) as ChildNode;

    // When a node is deleted, the read aloud model can get out of sync with the
    // DOM. To be safe, delete the node from the model.
    if (deletedNode) {
      getReadAloudModel().onNodeWillBeDeleted(deletedNode);
    }

    if (deletedNode) {
      this.nodeStore_.removeDomNode(deletedNode);
      deletedNode.remove();
      this.listeners_.forEach(l => l.onContentChange());
    }
    const root =
        this.nodeStore_.getDomNode(this.contentBrowserProxy_.getRootId());
    if (this.hasContent() && !root?.textContent?.trim()) {
      this.setState(this.getNoContentType_());
      this.contentBrowserProxy_.onNoTextContent();
    }
  }

  updateContent(shadowRoot?: ShadowRoot): Node|null {
    // This shouldn't happen. If it does, there is likely a bug, so log it so
    // we can monitor it.
    if (this.speechController_.isSpeechActive()) {
      console.error(
          'updateContent called while speech is active. ',
          'There may be a bug.');
      this.logger_.logSpeechStopSource(
          this.contentBrowserProxy_.getUnexpectedUpdateContentStopSource());
    }

    this.speechController_.saveReadAloudState();
    this.speechController_.resetForNewContent();
    this.nodeStore_.clear();

    if (isDistilledByReadability()) {
      return this.updateContentForReadability();
    }
    return this.updateContentForScreen2x(shadowRoot);
  }

  updateContentForReadability(): Node|null {
    if (isDistilledByReadability()) {
      // Readability Path: Build DOM from the HTML string.
      const title = this.contentBrowserProxy_.getHtmlTitle();
      const contentHtml = this.contentBrowserProxy_.getHtmlContent();

      if (!contentHtml || !contentHtml.trim()) {
        this.attemptToRedistill();
        return null;
      }

      const contentFragment = document.createDocumentFragment();

      if (title) {
        const titleElement = document.createElement('h1');
        titleElement.textContent = title;
        contentFragment.appendChild(titleElement);
      }

      // Parse into a <template> so custom elements defined in the Reading Mode
      // WebUI are not upgraded before they can be unwrapped below.
      const template = document.createElement('template');
      template.setHTML(contentHtml, READABILITY_SET_HTML_OPTIONS);
      const contentContainer = document.createElement('div');
      contentContainer.appendChild(template.content);

      // Strip single newlines from text nodes to prevent unexpected sentence
      // breaks, as Readability preserves raw HTML newlines which are visually
      // rendered as spaces. Consecutive newlines are preserved as they may
      // denote intentional line breaks.
      const walker =
          document.createTreeWalker(contentContainer, NodeFilter.SHOW_TEXT);
      while (walker.nextNode()) {
        const node = walker.currentNode;
        if (node.nodeValue && !node.parentElement?.closest('pre')) {
          node.nodeValue = node.nodeValue.replace(/(?<!\n)\n(?!\n)/g, ' ');
        }
      }

      // Replace tags that shouldn't be interactive or have special behavior
      // in reading mode, and unwrap any custom elements defined in the Reading
      // Mode WebUI before connecting to the shadow root.
      for (const element of contentContainer.querySelectorAll(
               READABILITY_REPLACED_ELEMENTS_SELECTOR)) {
        const replacement = READABILITY_TAG_TO_RM_TAG.get(element.localName);
        if (replacement) {
          const replacementEl = document.createElement(replacement);
          while (element.firstChild) {
            replacementEl.appendChild(element.firstChild);
          }
          for (const attr of element.attributes) {
            replacementEl.setAttribute(attr.name, attr.value);
          }
          element.replaceWith(replacementEl);
        } else if (customElements.get(element.localName)) {
          element.replaceWith(...element.childNodes);
        }
      }

      // Process images from distillation. If images are disabled or there is
      // no text content, images shouldn't be considered "content" and the
      // empty state page should be shown. If there is a valid selection, then
      // the images may be shown.
      // TODO: crbug.com/483140075- Right now, selection with Readability does
      // not work, so selected images will not be distilled.
      const hasImages = this.updateImagesForReadability_(contentContainer);
      const hasImagesAsContent = this.visualBrowserProxy_.isImagesEnabled() &&
          this.contentBrowserProxy_.hasValidSelection() && hasImages;

      if (!contentContainer.textContent?.trim() && !hasImagesAsContent) {
        this.attemptToRedistill();
        return null;
      }

      this.logger_.logNewPage(/*speechPlayed=*/ false);

      this.setState(ContentType.HAS_CONTENT);

      contentFragment.appendChild(contentContainer);

      // Ensure link visibility is updated with user preferences.
      this.updateLinksForReadability(contentContainer);

      this.applyReadabilityContentPostProcessing_(contentContainer);
      this.updateReadAloudState(contentFragment);
      this.listeners_.forEach(l => l.onContentChange());
      return contentFragment;
    }
    return null;
  }

  private applyReadabilityContentPostProcessing_(
      contentContainer: HTMLElement) {
    if (!isDistilledByReadability()) {
      return;
    }

    // TODO(crbug.com/478229109): Remove duplicated code once we share code with
    // mobile's Reading Mode.
    removeExtraneousElementsFrom(contentContainer);
    ReadabilityImageClassifier.processImagesIn(contentContainer);
  }

  updateContentForScreen2x(shadowRoot?: ShadowRoot): Node|null {
    // Construct a dom subtree starting with the display root. The display
    // root may be invalid if there are no content nodes and no selection.
    // This does not use Lit's templating abstraction, which would create a
    // shadow node element representing each AXNode, because experimentation
    // (with Polymer) found the shadow node creation to be ~8-10x slower than
    // constructing and appending nodes directly to the container element.
    const rootId = this.contentBrowserProxy_.getRootId();
    if (!rootId) {
      return null;
    }

    const node = this.buildSubtree_(rootId, isBlockTrackingEnabled());
    // If there is no text or images in the tree, do not proceed. The empty
    // state container will show instead.
    // We should only consider images as content when determining whether or
    // not to show the empty state page if they are enabled and if
    // the user specifically selected the content.
    const hasImagesAsContent = this.visualBrowserProxy_.isImagesEnabled() &&
        this.contentBrowserProxy_.hasValidSelection() &&
        this.nodeStore_.hasImagesToFetch();
    if (!node.textContent?.trim() && !hasImagesAsContent) {
      // Sometimes the controller thinks there will be content and redraws
      // without showing the empty page, but we end up not actually having any
      // content and also not showing the empty page sometimes. In this case,
      // send that info back to the controller.
      if (this.hasContent()) {
        this.attemptToRedistill();
      } else if (!this.isEmpty()) {
        // This is possible when the AXTree returns bad selection data and
        // reading mode believes it has selected content to distll but
        // nothing valid is selected. This can cause the loading screen
        // to never switch to the empty state.
        this.setEmpty();
      }
      return null;
    }

    if (this.previousRootId_ !== rootId) {
      this.previousRootId_ = rootId;
      this.logger_.logNewPage(/*speechPlayed=*/ false);
    }

    // Always load images even if they are disabled to ensure a fast response
    // when toggling.
    this.loadImages();
    this.setState(ContentType.HAS_CONTENT);
    this.updateImages(shadowRoot);
    this.listeners_.forEach(l => l.onContentChange());

    this.updateReadAloudState(node);
    return node;
  }

  onRenderedTextMappingReady() {
    if (!isDistilledByReadability()) {
      return;
    }

    // Iterate through the rendered text nodes by their index.
    for (let i = 0; i < this.renderedTextNodes_.length; i++) {
      const node = this.renderedTextNodes_[i];
      if (!(node instanceof Text) || !node.parentNode) {
        continue;
      }

      // Retrieve the mapping segments for this specific block index.
      const segments = this.contentBrowserProxy_.getAxMapping(i);
      if (segments && segments.length > 0) {
        this.mapBlockToAxNodes_(node, segments);
      }
    }
  }

  private mapBlockToAxNodes_(node: Text, segments: Array<{
                               axNodeId: number,
                               start: number,
                               end: number,
                               axNodeOffset: number,
                             }>) {
    // Link the block (rendered text node) to it's equivalent segment in the
    // AXnode. For multiple segments, mapping to a single block, we split the
    // block to create a 1:1 mapping between rendered text and an AXNode.
    let currentNode: Text = node;
    let lastOffset = 0;

    for (const segment of segments) {
      if (segment.start > lastOffset) {
        const gapLength = segment.start - lastOffset;
        currentNode = currentNode.splitText(gapLength);
        lastOffset = segment.start;
      }

      const nodeLength = currentNode.textContent?.length || 0;
      const segmentLength = Math.min(segment.end - lastOffset, nodeLength);

      // Only split if there is text remaining in the node to avoid creating
      // empty trailing nodes.
      if (segmentLength < nodeLength) {
        const remainingNode = currentNode.splitText(segmentLength);
        this.nodeStore_.setDomNode(currentNode, segment.axNodeId);
        this.nodeStore_.setAxNodeOffset(currentNode, segment.axNodeOffset);
        currentNode = remainingNode;
      } else {
        this.nodeStore_.setDomNode(currentNode, segment.axNodeId);
        this.nodeStore_.setAxNodeOffset(currentNode, segment.axNodeOffset);
      }

      lastOffset = segment.end;
    }
  }

  updateReadAloudState(rootNode: Node): void {
    // If the previous reading position still exists and we haven't reached the
    // end of speech, keep that spot.
    const setPreviousReadingPosition =
        this.speechController_.setPreviousReadingPositionIfExists();
    requestAnimationFrame(() => {
      // Count this as a new page as long as there's no reading position to keep
      // from before.
      if (!setPreviousReadingPosition) {
        this.listeners_.forEach(l => l.onNewPageDrawn());
      }
      this.nodeStore_.estimateWordsSeenWithDelay();
      // Initialize the speech tree with the new content. Don't initialize
      // until after drawing. Otherwise, the DOM nodes might not yet exist in
      // the tree.
      // TODO(crbug.com/575459750): Don't let Read Aloud setup block
      // distillation or other Reading mode work.
      getReadAloudModel().init(ReadAloudNode.create(rootNode));
    });
  }

  // `shouldTrackBlocks` is whether to register blocks and their text in the
  // NodeStore, so that selections of translated content can be synced with the
  // main panel. When tracking blocks, `blockId` is the AXNodeID of the
  // innermost block containing the node, if any, and `parentId` is the
  // AXNodeID of the node's parent, if any. Text nodes that aren't in a block
  // are grouped by their parent instead.
  private buildSubtree_(
      nodeId: number, shouldTrackBlocks: boolean, blockId?: number,
      parentId?: number): Node {
    let htmlTag = this.contentBrowserProxy_.getHtmlTag(nodeId).toLowerCase();
    const dataAttributes = new Map<string, string>();

    // Text nodes do not have an html tag.
    if (!htmlTag.length) {
      return this.createTextNode_(
          nodeId, shouldTrackBlocks ? blockId ?? parentId : undefined);
    }

    // For Google Docs, we extract text from Annotated Canvas. The Annotated
    // Canvas elements with text are leaf nodes with <rect> html tag. Blocks
    // are only tracked for PDFs, so there's no block to pass here.
    if (this.contentBrowserProxy_.isGoogleDocs() &&
        this.contentBrowserProxy_.isLeafNode(nodeId)) {
      return this.createTextNode_(nodeId);
    }

    if (SCREEN2X_TAG_TO_RM_TAG.has(htmlTag)) {
      htmlTag = SCREEN2X_TAG_TO_RM_TAG.get(htmlTag)!;
    } else if (!SCREEN2X_ALLOWED_TAGS.has(htmlTag)) {
      htmlTag = 'span';
    }

    const url = this.contentBrowserProxy_.getUrl(nodeId);
    if (!this.shouldShowLinks_() && htmlTag === LINKS_ON_TAG) {
      htmlTag = LINKS_OFF_TAG;
      if (url) {
        dataAttributes.set(LINK_DATA_ATTR, url);
      }
    }

    const element = document.createElement(htmlTag);
    if (element instanceof HTMLLIElement && parentId !== undefined &&
        this.contentBrowserProxy_.getHtmlTag(parentId) === 'ol') {
      this.setListMarker_(element, nodeId);
    }
    const htmlId = this.contentBrowserProxy_.getHtmlId(nodeId);
    if (htmlId) {
      element.id = htmlId;
    }
    // Add required data attributes.
    for (const [attr, val] of dataAttributes) {
      element.dataset[attr] = val;
    }
    this.nodeStore_.setDomNode(element, nodeId);
    if (shouldTrackBlocks && SCREEN2X_BLOCK_TAGS.has(element.tagName)) {
      blockId = nodeId;
    }
    const direction = this.contentBrowserProxy_.getTextDirection(nodeId);
    if (direction) {
      element.setAttribute('dir', direction);
    }

    const display = this.visualBrowserProxy_.isImagesEnabled() ? '' : 'none';
    if (element.nodeName === 'CANVAS') {
      this.nodeStore_.addImageToFetch(nodeId);
      const altText = this.contentBrowserProxy_.getAltText(nodeId);
      element.setAttribute('alt', altText);
      element.style.display = display;
      element.classList.add('downloaded-image');
    }
    if (url && element.nodeName === 'A') {
      this.setLinkAttributes_(element, url, nodeId);
    }
    const language = this.contentBrowserProxy_.getLanguage(nodeId);
    if (language) {
      element.setAttribute('lang', language);
    }

    this.appendChildSubtrees_(element, nodeId, shouldTrackBlocks, blockId);

    // Check after the children are built so the figure's contents are in the
    // node store.
    if (element.nodeName === 'FIGURE') {
      const showFigure = this.visualBrowserProxy_.isImagesEnabled() ||
          this.isFigureSelected_(element);
      element.style.display = showFigure ? '' : 'none';
    }
    return element;
  }

  private appendChildSubtrees_(
      node: Node, nodeId: number, shouldTrackBlocks: boolean,
      blockId?: number) {
    for (const childNodeId of this.contentBrowserProxy_.getChildren(nodeId)) {
      const childNode =
          this.buildSubtree_(childNodeId, shouldTrackBlocks, blockId, nodeId);
      node.appendChild(childNode);
    }
  }

  // Copies the source marker (e.g. "5." or "a.") onto the list item so it is
  // shown and spoken as on the page, rather than renumbered from 1 in decimal.
  private setListMarker_(li: HTMLLIElement, nodeId: number) {
    const markerId = this.contentBrowserProxy_.getChildren(nodeId).find(
        childId =>
            this.contentBrowserProxy_.getHtmlTag(childId) === '::marker');
    if (markerId === undefined) {
      return;
    }
    const marker = this.contentBrowserProxy_.getTextContent(markerId).trim();
    if (!marker) {
      return;
    }
    li.dataset['marker'] = marker;
    li.style.listStyleType = JSON.stringify(`${marker} `);
  }

  private safeParseUrl_(url: string, base?: string): URL|null {
    try {
      return base ? new URL(url, base) : new URL(url);
    } catch (e) {
      console.warn('Failed to parse URL:', url, base, e);
      return null;
    }
  }

  scrollToAnchor(url: string, root: ShadowRoot|Document): boolean {
    if (!url) {
      return false;
    }

    const pageUrlString = this.contentBrowserProxy_.getDocumentUrl();
    if (!pageUrlString) {
      return false;
    }

    const pageUrl = this.safeParseUrl_(pageUrlString);
    const linkUrl = pageUrl ? this.safeParseUrl_(url, pageUrl.href) : null;

    if (!pageUrl || !linkUrl) {
      return false;
    }

    // The browser is only sending same document links, but this is an
    // additional safety check.
    const isSameDocument = linkUrl.origin === pageUrl.origin &&
        linkUrl.pathname === pageUrl.pathname &&
        linkUrl.search === pageUrl.search;

    if (!isSameDocument) {
      return false;
    }

    let targetId: string|null = null;
    if (linkUrl.hash) {
      try {
        targetId = decodeURIComponent(linkUrl.hash.substring(1));
      } catch (e) {
        targetId = linkUrl.hash.substring(1);
      }
    }

    // Case 1: We have a specific target ID. Try to scroll to it.
    if (targetId) {
      const target = root.getElementById(targetId);
      if (target) {
        target.scrollIntoView({behavior: 'smooth'});
        return true;
      }
      if (targetId.toLowerCase() !== 'top') {
        return false;  // Target ID was specified but element not found.
      }
      // Fall through to Case 2 for 'top'
    }

    // Case 2: Same-document navigation with no hash (navigated back to top).
    const scroller = root.getElementById('containerScroller');
    if (scroller) {
      scroller.scrollTo({top: 0, behavior: 'smooth'});
      return true;
    }

    return false;
  }

  private setLinkAttributes_(
      element: HTMLElement, url: string, nodeId?: number) {
    element.setAttribute('href', url);
    element.onclick = (event: MouseEvent) => {
      event.preventDefault();
      if (nodeId) {
        this.contentBrowserProxy_.onLinkClicked(nodeId);
      }
    };
  }

  // `blockId` is the AXNodeID of the block that the text node belongs to. It's
  // only set when tracking blocks, and the text is registered in the block if
  // it's set. See buildSubtree_.
  private createTextNode_(nodeId: number, blockId?: number): Node {
    const textContent = this.contentBrowserProxy_.getTextContent(nodeId);
    const textNode = document.createTextNode(textContent);
    this.nodeStore_.setDomNode(textNode, nodeId);
    if (blockId !== undefined) {
      this.nodeStore_.registerTextInBlock(nodeId, blockId, textContent.length);
    }
    const isOverline = this.contentBrowserProxy_.isOverline(nodeId);
    const shouldBold = this.contentBrowserProxy_.shouldBold(nodeId);
    const isPdf = this.visualBrowserProxy_.isPdf();
    const isSuperscript =
        isPdf && this.contentBrowserProxy_.isSuperscript(nodeId);
    const isSubscript = isPdf && !isSuperscript &&
        this.contentBrowserProxy_.isSubscript(nodeId);

    if (!shouldBold && !isOverline && !isSuperscript && !isSubscript) {
      return textNode;
    }

    let node: Node = textNode;
    if (shouldBold || isOverline) {
      const htmlTag = shouldBold ? 'b' : 'span';
      const parentElement = document.createElement(htmlTag);
      if (isOverline) {
        parentElement.style.textDecoration = 'overline';
      }
      parentElement.appendChild(node);
      node = parentElement;
    }
    // Superscripts and subscripts are wrapped rather than given an html tag by
    // getHtmlTag so that the text node itself, and not an element, stays mapped
    // to the AXNode.
    if (isSuperscript || isSubscript) {
      const supOrSub = document.createElement(isSuperscript ? 'sup' : 'sub');
      supOrSub.appendChild(node);
      node = supOrSub;
    }
    return node;
  }

  updateLinks(shadowRoot?: ShadowRoot) {
    if (!shadowRoot || !this.hasContent()) {
      return;
    }

    const showLinks = this.shouldShowLinks_();
    const selector = showLinks ? LINKS_OFF_SELECTOR : LINKS_ON_TAG;
    const elements = shadowRoot.querySelectorAll<HTMLElement>(selector);
    for (const elem of elements) {
      this.transformLinkContainer_(elem, showLinks);
    }
  }

  // TODO: crbug.com/458961470- This should be merged with updateLinks. This
  // is being kept as a separate method temporarily in order to make things
  // slightly safer for cherrypicking.
  updateLinksForReadability(root?: ParentNode) {
    if (!root || !this.hasContent()) {
      return;
    }

    const showLinks = this.shouldShowLinks_();
    const selector = showLinks ? LINKS_OFF_SELECTOR : LINKS_ON_TAG;
    const elements = root.querySelectorAll<HTMLElement>(selector);
    for (const elem of elements) {
      this.transformLinkContainer_(elem, showLinks);
    }

    // Ensure the link attributes are set initially when reading mode is
    // first opened.
    if (isDistilledByReadability()) {
      const links = root.querySelectorAll('a');
      for (const link of links) {
        const nodeId = this.nodeStore_.getAxId(link);
        // Use raw href attribute instead of resolved link.href
        const rawHref = link.getAttribute('href') || '';
        this.setLinkAttributes_(link, rawHref, nodeId);
      }
    }
  }

  private transformLinkContainer_(
      elemToReplace: HTMLElement, showLinks: boolean) {
    const nodeId = this.nodeStore_.getAxId(elemToReplace);
    // If using Readability distillation, we don't expect there to be an
    // AX id for the node, so don't assert that it exists.
    if (!isDistilledByReadability()) {
      assert(nodeId !== undefined, 'link node id is undefined');
    }
    const newTag = showLinks ? LINKS_ON_TAG : LINKS_OFF_TAG;
    const newElem = document.createElement(newTag);
    // Move children to preserve inner highlighting or other formatting.
    while (elemToReplace.firstChild) {
      // appendChild moves the child to the new element, so the next call to
      // elemToReplace.firstChild will get the next child.
      newElem.appendChild(elemToReplace.firstChild);
    }

    // Copy all attributes from the old element to the new one.
    for (const attrName of elemToReplace.getAttributeNames()) {
      // Skip the attributes we are manually changing.
      if (attrName === 'href' ||
          attrName === `${DATA_PREFIX}${LINK_DATA_ATTR}`) {
        continue;
      }
      const attrValue = elemToReplace.getAttribute(attrName)!;
      newElem.setAttribute(attrName, attrValue);
    }

    // Set the url information on the new element.
    if (showLinks) {
      const url = elemToReplace.dataset[LINK_DATA_ATTR];
      if (url) {
        this.setLinkAttributes_(newElem, url, nodeId);
      }
    } else {
      const url = elemToReplace.getAttribute('href');
      if (url) {
        newElem.dataset[LINK_DATA_ATTR] = url;
      }
    }

    // Remove the highlighting formatting when showing links, and add it back
    // when hiding links if they were highlighted.
    const originalClass =
        showLinks ? previousReadHighlightClass : HIGHLIGHTED_LINK_CLASS;
    const newClass =
        showLinks ? HIGHLIGHTED_LINK_CLASS : previousReadHighlightClass;
    const highlightedNodes =
        Array.from(newElem.querySelectorAll<HTMLElement>(`.${originalClass}`));
    if (newElem.classList.contains(originalClass)) {
      highlightedNodes.push(newElem);
    }
    highlightedNodes.forEach(node => {
      node.classList.replace(originalClass, newClass);
    });

    this.nodeStore_.replaceDomNode(elemToReplace, newElem);
  }

  // TODO(crbug.com/40910704): Potentially hide links during distillation.
  private shouldShowLinks_(): boolean {
    // Links should only show when Read Aloud is paused.
    return this.visualBrowserProxy_.isLinksEnabled() &&
        !this.speechController_.isSpeechActive();
  }

  onSelectionChange(shadowRoot?: ShadowRoot) {
    if (!shadowRoot) {
      return;
    }
    const highlightedNodes =
        shadowRoot.querySelectorAll<HTMLElement>(`.${HIGHLIGHTED_LINK_CLASS}`);
    highlightedNodes.forEach(
        node => node.classList.remove(HIGHLIGHTED_LINK_CLASS));
  }

  loadImages() {
    this.nodeStore_.fetchImages();
  }

  async onImageDownloaded(nodeId: number) {
    const data = this.contentBrowserProxy_.getImageBitmap(nodeId);
    const element = this.nodeStore_.getDomNode(nodeId);
    if (data && element && element instanceof HTMLCanvasElement) {
      element.width = data.width;
      element.height = data.height;
      element.style.zoom = data.scale.toString();
      const context = element.getContext('2d');
      // Context should not be null unless another was already requested.
      assert(context);
      const imgData = new ImageData(
          data.data as Uint8ClampedArray<ArrayBuffer>, data.width);
      const bitmap = await createImageBitmap(imgData, {
        colorSpaceConversion: 'none',
        premultiplyAlpha: 'premultiply',
      });
      try {
        // Return early if content was cleared or redistilled while the image
        // was decoding. Otherwise, listeners would be notified to recalculate
        // text positions for unchanged content.
        if (this.nodeStore_.getDomNode(nodeId) !== element) {
          return;
        }
        context.drawImage(bitmap, 0, 0);
        this.applyPdfImageLayout_(element, data);
        this.listeners_.forEach(l => l.onContentChange());
      } finally {
        bitmap.close();
      }
    }
  }

  private applyPdfImageLayout_(
      element: HTMLCanvasElement, data: SkiaImageBitmap) {
    const isBlockPdfImage = this.visualBrowserProxy_.isPdf() &&
        data.width * data.height * data.scale * data.scale >=
            PDF_BLOCK_IMAGE_MIN_AREA_PX;
    element.classList.toggle(PDF_BLOCK_IMAGE_CLASS, isBlockPdfImage);
  }

  onRenderedTextBlocksAvailable(container: HTMLElement) {
    const renderedTextNodes = getReadingModeTextNodes(container);

    // Final check to ensure there are actually visible text nodes.
    // Otherwise, a blank screen may be shown instead of the empty state
    // page. Only attempt to redistill if Readability content is shown. If
    // updateContent already found no text, it has already requested a
    // redistill.
    this.setEmptyIfNoTextNodesAvailable(
        renderedTextNodes,
        /*shouldAttemptToRedistill=*/ isDistilledByReadability() &&
            this.hasContent());

    if (!isDistilledByReadability() || !this.hasContent()) {
      return;
    }

    // Capture the specific node instances currently rendered in the UI.
    // We store them in an array so that the index becomes the identifier that
    // links this node to its AXTree mapping in the renderer.
    this.renderedTextNodes_ = renderedTextNodes;

    // Extract the raw text content from each node to send to the mapping
    // algorithm in the renderer.
    const blocks = this.renderedTextNodes_.map(n => n.textContent || '');

    this.contentBrowserProxy_.onRenderedTextBlocksAvailable(blocks);
  }

  setEmptyIfNoTextNodesAvailable(
      nodes: Node[], shouldAttemptToRedistill: boolean) {
    if (!nodes || nodes.length === 0) {
      if (shouldAttemptToRedistill) {
        this.attemptToRedistill();
      } else {
        this.setEmpty();
      }
    }
  }

  onImagesVisibilityChanged(container: HTMLElement, shadowRoot?: ShadowRoot) {
    this.updateImages(shadowRoot);

    // Toggling the images toggle may mean that reading mode is going from
    // no content to content or from content to no content (e.g. on pages
    // with no text outside of image captions), so recompute if there's
    // distillable content each time Images are toggled. This is called in
    // a wrapper for updateImages instead of in updateImages directly to
    // avoid creating new tree walkers each time updateImages is called.
    // Reading mode should not redistill from an image toggle change, even if
    // a different distillation method may be able to show content and the
    // current distillation method cannot.
    this.setEmptyIfNoTextNodesAvailable(
        getReadingModeTextNodes(container),
        /*shouldAttemptToRedistill=*/ false);
  }

  updateImages(shadowRoot?: ShadowRoot) {
    if (!shadowRoot || !this.hasContent()) {
      return;
    }

    const imagesUpdated = isDistilledByReadability() ?
        this.updateImagesForReadability_(shadowRoot) :
        this.updateImagesForAxTree_(shadowRoot);
    if (!imagesUpdated) {
      return;
    }
    this.listeners_.forEach(l => l.onContentChange());

    // Update read aloud state to ensure it's updated for text related to
    // image captions.
    if (this.speechController_.hasSpeechBeenTriggered()) {
      this.speechController_.saveReadAloudState();
      this.speechController_.resetForNewContent();
      const container = shadowRoot.getElementById('container') || shadowRoot;
      this.updateReadAloudState(container as Node);
    } else {
      getReadAloudModel().resetModel();
    }
  }

  updateAnchorsForReadability(root: ParentNode) {
    if (!this.contentBrowserProxy_.isReadabilityEnabled() ||
        !isDistilledByReadability()) {
      return;
    }

    if (!root || !this.hasContent()) {
      return;
    }

    const anchors = Array.from(root.querySelectorAll<HTMLElement>(
        `${LINKS_ON_TAG}, ${LINKS_OFF_SELECTOR}`));
    const originalAnchors: Record<string, AxTreeAnchorMetadata[]> =
        this.contentBrowserProxy_.getAxTreeAnchors();
    let successCount = 0;
    let noHrefCount = 0;
    let noMatchCount = 0;
    let tooManyMatchesCount = 0;
    for (const anchor of anchors) {
      // Use raw href attribute to match axTreeAnchors keys correctly
      const url =
          anchor.getAttribute('href') || anchor.dataset[LINK_DATA_ATTR] || '';
      if (!url) {
        noHrefCount++;
        this.transformLinkContainer_(anchor, false);
        continue;
      }

      const options = originalAnchors[url];
      if (!options) {
        noMatchCount++;
        anchor.removeAttribute('href');
        this.transformLinkContainer_(anchor, false);
        continue;
      }

      let matchIndex = null;
      if (options.length === 1) {
        // Use the first item in the list if there is a single anchor for this
        // URL.
        matchIndex = 0;
      } else {
        // Otherwise, try to find an anchor that matches.
        matchIndex = this.findStrictMatch_(anchor, options);
      }

      if (matchIndex === null || matchIndex >= options.length) {
        tooManyMatchesCount++;
        // Convert the anchor to text if no match is found.
        anchor.removeAttribute('href');
        this.transformLinkContainer_(anchor, false);
        continue;
      }

      const match = options[matchIndex];
      if (!match) {
        continue;
      }

      const lastIndex = options.length - 1;
      const lastElement = options[lastIndex];
      if (lastElement !== undefined) {
        // If there is a match, remove it from the list of options so it
        // cannot be reused by another anchor.
        options[matchIndex] = lastElement;
        options.pop();
      }

      const nodeID = match.axId;
      this.nodeStore_.setDomNode(anchor, nodeID);
      if (anchor.nodeName === 'A') {
        this.setLinkAttributes_(anchor, url, nodeID);
      }
      successCount++;
    }

    // Only log if there were anchors on the page.
    if (anchors.length > 0) {
      this.logger_.logLinkStatusCount(LinkStatus.SUCCESS, successCount);
      this.logger_.logLinkStatusCount(LinkStatus.NO_HREF, noHrefCount);
      this.logger_.logLinkStatusCount(LinkStatus.NO_MATCH, noMatchCount);
      this.logger_.logLinkStatusCount(
          LinkStatus.TOO_MANY_MATCHES, tooManyMatchesCount);
    }
  }

  private findStrictMatch_(
      domNode: HTMLElement, candidates: AxTreeAnchorMetadata[]): number|null {
    let bestCandidateIndex: number|null = null;
    let highestScore = -1;
    let tieDetected = false;

    for (let i = 0; i < candidates.length; i++) {
      const metaCandidate = candidates[i];
      if (!metaCandidate) {
        continue;
      }

      const score = this.calculateMatchScore_(domNode, metaCandidate);
      if (score > highestScore) {
        highestScore = score;
        bestCandidateIndex = i;
        tieDetected = false;
      } else if (score === highestScore && score > 0) {
        tieDetected = true;
      }
    }

    if (tieDetected) {
      return null;
    }

    return bestCandidateIndex;
  }


  // Calculates a heuristic match score to bind a distilled DOM node to the
  // correct AXNodeID.
  // Note: The score values below are heuristics based on the relative
  // importance of different signals. They can be tuned or changed in the future
  // if needed.
  //
  // High-level scoring hierarchy:
  // 1. HTML ID: Highest confidence (guaranteed match).
  // 2. Visible Text: Strongest indicator of user intent.
  // 3. Surrounding Context: Heavy tie-breaker to disambiguate identical generic
  //    links (e.g., "Read More").
  // 4. Attributes (Title/Target): Micro tie-breakers for edge cases.
  private calculateMatchScore_(
      domNode: HTMLElement, axLink: AxTreeAnchorMetadata): number {
    if (!domNode || !axLink) {
      return 0;
    }

    if (axLink.htmlId && domNode.id && axLink.htmlId === domNode.id) {
      // 10,000: Treated as an exact match.
      return 10000;
    }

    let score = 0;
    const domText = (domNode.textContent || '').trim();
    const metaText = (axLink.name || '').trim();
    if (domText && metaText) {
      if (domText === metaText) {
        // +60: Exact text match. Weighted high enough so a perfect text match
        // without context beats a partial match with perfect context
        // (15 + 50 = 65).
        score += 60;
      } else if (domText.includes(metaText) || metaText.includes(domText)) {
        // +15: Partial text match. Needs strong context to win.
        score += 15;
      }
    }

    // Context readability: Check adjacent text nodes to disambiguate identical
    // links.
    const domPrev = (domNode.previousSibling?.textContent || '').trim();
    const metaPrev = (axLink.textBefore || '').trim();
    if (metaPrev && domPrev) {
      if (domPrev.endsWith(metaPrev) || metaPrev.endsWith(domPrev)) {
        // +25: Previous sibling match. Heavy tie-breaker.
        score += 25;
      }
    }
    const domNext = (domNode.nextSibling?.textContent || '').trim();
    const metaNext = (axLink.textAfter || '').trim();
    if (metaNext && domNext) {
      if (domNext.startsWith(metaNext) || metaNext.startsWith(domNext)) {
        // +25: Next sibling match. Heavy tie-breaker.
        score += 25;
      }
    }

    // Micro tie-breakers: Low weight to never override primary text/context
    // signals.
    if (axLink.title && domNode.title && axLink.title === domNode.title) {
      score += 7;
    }
    const target = domNode.getAttribute('target');
    if (axLink.target && target &&
        axLink.target.toLowerCase() === target.toLowerCase()) {
      score += 3;
    }

    return score;
  }

  // Returns true if the selection starts or ends inside the figure. This
  // matches when the model switches to selection mode for figure selections.
  private isFigureSelected_(figure: HTMLElement): boolean {
    if (!this.contentBrowserProxy_.hasValidSelection()) {
      return false;
    }
    const startNode =
        this.nodeStore_.getDomNode(this.contentBrowserProxy_.getStartNodeId());
    const endNode =
        this.nodeStore_.getDomNode(this.contentBrowserProxy_.getEndNodeId());
    return (!!startNode && figure.contains(startNode)) ||
        (!!endNode && figure.contains(endNode));
  }

  private updateImagesForAxTree_(shadowRoot: ParentNode): boolean {
    const imagesEnabled = this.visualBrowserProxy_.isImagesEnabled();
    if (imagesEnabled) {
      this.nodeStore_.clearHiddenImageNodes();
    }
    // There is some strange issue where the HTML css application does not work
    // on canvases.
    const canvases = shadowRoot.querySelectorAll<HTMLElement>('canvas, figure');
    for (const canvas of canvases) {
      const show = imagesEnabled ||
          (canvas.nodeName === 'FIGURE' && this.isFigureSelected_(canvas));
      canvas.style.display = show ? '' : 'none';
      if (!show) {
        this.markTextNodesHiddenIfImagesHidden_(canvas);
      }
    }
    return canvases.length > 0;
  }

  private updateImagesForReadability_(container: ParentNode): boolean {
    if (!isDistilledByReadability()) {
      return false;
    }

    const imagesEnabled = this.visualBrowserProxy_.isImagesEnabled();
    // We look for 'img' tags (standard HTML) and 'figure' tags like screen2x.
    const images = container.querySelectorAll<HTMLElement>('img, figure');

    for (const element of images) {
      element.style.display = imagesEnabled ? '' : 'none';
    }

    return images.length > 0;
  }

  private async markTextNodesHiddenIfImagesHidden_(node: Node) {
    if (this.visualBrowserProxy_.isImagesEnabled()) {
      return;
    }

    // Do this asynchronously so we don't block the UI on large pages.
    await new Promise(() => {
      setTimeout(() => {
        const id = this.nodeStore_.getAxId(node);
        if (node.nodeType === Node.TEXT_NODE) {
          if (id) {
            this.nodeStore_.hideImageNode(id);
          }
          return;
        }

        // Since read aloud looks at the text nodes, we want to store those ids
        // so we don't read out text that is not visible.
        const startTreeWalker =
            document.createTreeWalker(node, NodeFilter.SHOW_ALL);
        while (startTreeWalker.nextNode()) {
          const id = this.nodeStore_.getAxId(startTreeWalker.currentNode);
          if (id) {
            this.nodeStore_.hideImageNode(id);
          }
        }
      });
    });
  }

  static getInstance(): ContentController {
    return instance || (instance = new ContentController());
  }

  static setInstance(obj: ContentController) {
    instance = obj;
  }
}

let instance: ContentController|null = null;
