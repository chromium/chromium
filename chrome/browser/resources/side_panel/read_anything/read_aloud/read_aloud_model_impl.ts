// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';

import {TextSegmenter} from '../shared/text_segmenter.js';
import type {Sentence} from '../shared/text_segmenter.js';
import {getReadingModeTextNodes} from '../shared/tree_traversal.js';

import type {AudioBrowserProxy} from './audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from './audio_browser_proxy.js';
import type {ReadAloudModel} from './read_aloud_model.js';
import type {OffsetByNode, Segment, SegmentedSentence} from './read_aloud_types.js';
import {ReadAloudNode} from './read_aloud_types.js';
import {textEndsWithOpeningPunctuation} from './speech_presentation_rules.js';

// The number of sentences, starting with the current sentence, that phrase
// boundaries are requested for at once. Prefetching is meant to be repeated as
// playback moves to each new sentence, so this only needs to stay far enough
// ahead of playback that boundaries are usually ready before a sentence is
// spoken. Larger values do more parsing up front that may be discarded if the
// content changes. This value may be adjusted in the future based on
// realistic phrase highlighting usage.
const PHRASE_PREFETCH_WINDOW_SIZE = 5;

// Adjusts sentences where the rules for Intl.Segmenter don't quite match
// what is needed for read aloud.
// e.g. Intl.Segmenter will segment "Hello(Goodbye)" into "Hello("
// and "goodbye)" but for read aloud (especially sentence highlighting), it
// makes more sense for the trailing parenthesis to be grouped later such
// that the sentences are "Hello" and "(goodbye)".
function groupOpeningPunctuationWithNextSentence(initialSentences: Sentence[]):
    Sentence[] {
  const finalSentences: Sentence[] = [];

  for (let i = 0; i < initialSentences.length; i++) {
    const sentence = initialSentences[i];
    if (!sentence) {
      continue;
    }

    // If there's a sentence that ends with opening punctuation and there's
    // another sentence after it, group the opening punctuation with the
    // next sentence instead.
    const match = textEndsWithOpeningPunctuation(sentence.text);
    if (match) {
      const openingPunctuation = match[0];
      const openingPunctuationLength = openingPunctuation.length;
      sentence.text = sentence.text.slice(0, -openingPunctuationLength);
      if (i + 1 < initialSentences.length && initialSentences[i + 1]) {
        initialSentences[i + 1]!.text =
            `${openingPunctuation}${initialSentences[i + 1]!.text}`;
        initialSentences[i + 1]!.index -= openingPunctuationLength;
      }
    }
    finalSentences.push({text: sentence.text, index: sentence.index});
  }

  // TODO: crbug.com/440400392- Filter out "sentences" that are just
  // punctuation.
  return finalSentences;
}

// Read aloud model implementation that segments the DOM content of the
// Reading mode panel into sentences, words, and phrases for Read Aloud.
export class ReadAloudModelImpl implements ReadAloudModel {
  private textSegmenter_: TextSegmenter = TextSegmenter.getInstance();
  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();
  // The list of sentences on the current page.
  private sentences_: SegmentedSentence[] = [];
  private currentIndex_: number = -1;
  private initialized_: boolean = false;
  // Sentences that phrase boundaries have been requested for but not received
  // yet, keyed by request ID.
  private pendingPhraseRequests_: Map<number, SegmentedSentence[]> = new Map();
  private nextPhraseRequestId_: number = 0;

  constructor() {
    if (this.audioBrowserProxy_.isPhraseHighlightingEnabled()) {
      this.audioBrowserProxy_.onPhraseBoundariesReady.addListener(
          this.onPhraseBoundariesReady_.bind(this));
    }
  }

  getHighlightForCurrentSegmentIndex(index: number, phrases: boolean):
      Segment[] {
    if (this.currentIndex_ < 0 || !this.sentences_[this.currentIndex_] ||
        index < 0) {
      return [];
    }
    const currentSentence = this.sentences_[this.currentIndex_]!;

    if (phrases) {
      return this.getPhraseHighlightSegments_(currentSentence, index);
    }

    // Word highlighting.
    return this.getWordHighlightSegment(currentSentence, index);
  }

  getCurrentTextSegments(): Segment[] {
    if (this.currentIndex_ === -1 || !this.sentences_[this.currentIndex_]) {
      return [];
    }
    return this.sentences_[this.currentIndex_]!.segments;
  }

  getCurrentTextContent(): string {
    if (this.currentIndex_ === -1 || !this.sentences_[this.currentIndex_]) {
      return '';
    }
    return this.sentences_[this.currentIndex_]!.sentenceInfo.text;
  }

  getAccessibleText(text: string, maxSpeechLength: number): string {
    // If there's a viable sentence boundary within maxSpeechLength, use that.
    const shorterString = text.slice(0, maxSpeechLength);
    const sentenceEndsShort = this.textSegmenter_.getSentenceEnd(shorterString);
    const sentenceEndsLong = this.textSegmenter_.getSentenceEnd(text);

    // Compare the index result for the sentence of maximum text length and of
    // the longer text string. If the two values are the same, the index is
    // correct. If they are different, the maximum text length may have
    // incorrectly spliced a word (e.g. returned "this is a sen" instead of
    // "this is a" or "this is a sentence"), so if this is the case, we'll want
    // to use the last word boundary instead.
    if (sentenceEndsShort === sentenceEndsLong) {
      return text.slice(0, sentenceEndsShort);
    }

    // Fall back to word boundaries if there's no viable sentence boundary
    // within maxSpeechLength. This may result in choppy speech but this is
    // preferable to cutting off speech in the middle of a word.
    return text.slice(0, this.textSegmenter_.getLastWordStart(shorterString));
  }

  resetSpeechToBeginning(): void {
    if (this.sentences_.length > 0) {
      this.currentIndex_ = 0;
    } else {
      this.currentIndex_ = -1;
    }
  }

  moveSpeechForward(): void {
    if (this.currentIndex_ < this.sentences_.length - 1) {
      this.currentIndex_++;
    } else {
      // Reached the end. Mark as finished.
      this.currentIndex_ = -1;
    }
  }

  moveSpeechBackwards(): void {
    if (this.currentIndex_ > 0) {
      this.currentIndex_--;
    }
  }

  isInitialized(): boolean {
    return this.initialized_;
  }

  init(context: ReadAloudNode): void {
    if (this.initialized_) {
      return;
    }

    this.resetState_();
    const textNodes = this.getAllTextNodesFrom_(context.domNode());
    if (!textNodes.length) {
      // If there are no text nodes, set the initialization state to prevent
      // indeterminate states. This can happen when there are invisible elements
      // that are being ignored by read aloud.
      // Do not set this if the context node is a DocumentFragment, which
      // happens when Readability is enabled and the fragment has just been
      // appended to the DOM (and therefore emptied).
      if (context.domNode().nodeType !== Node.DOCUMENT_FRAGMENT_NODE) {
        this.initialized_ = true;
      }
      return;
    }

    // Gather the text from all of the text nodes and their offset within
    // the entire block of text.
    const {fullText, nodeOffsets} = this.buildTextAndOffsets_(textNodes);

    // Use TextSegmenter to get the list of sentences making up the text.
    const sentences = groupOpeningPunctuationWithNextSentence(
        this.textSegmenter_.getSentences(fullText));

    // Now map the list of sentences to an array of an array of text segments.
    // Each list of segments represents a sentence that should be spoken.
    this.sentences_ =
        this.processSentencesAndMapSegments_(sentences, nodeOffsets, fullText);

    this.initialized_ = true;
    if (this.sentences_.length > 0) {
      this.currentIndex_ = 0;
    }
  }

  onNodeWillBeDeleted(deletedNode: Node) {
    if (!this.isInitialized()) {
      return;
    }

    const oldCurrentIndex = this.currentIndex_;

    // Filter out any segments containing the now deleted node.
    this.sentences_.forEach(sentence => {
      sentence.segments = sentence.segments.filter(
          segment => !segment.node.domNode().isSameNode(deletedNode));
    });

    // Before filtering the main sentences list, count how many sentences
    // that came before the current sentence are now empty.
    let numRemovedBeforeCurrent = 0;
    if (oldCurrentIndex > 0) {
      for (let i = 0; i < oldCurrentIndex; i++) {
        if (this.sentences_[i]!.segments.length === 0) {
          numRemovedBeforeCurrent++;
        }
      }
    }

    // Now, filter out all empty sentences from the main list.
    this.sentences_ =
        this.sentences_.filter(sentence => sentence.segments.length > 0);

    if (oldCurrentIndex !== -1) {
      // The new index is the old index, shifted by the number of sentences
      // that were removed before it.
      this.currentIndex_ = oldCurrentIndex - numRemovedBeforeCurrent;

      // Ensure currentIndex is not out of bounds.
      if (this.currentIndex_ >= this.sentences_.length) {
        this.currentIndex_ =
            this.sentences_.length > 0 ? this.sentences_.length - 1 : -1;
      }
    }
  }

  prefetchPhraseBoundaries(): void {
    if (!this.audioBrowserProxy_.isPhraseHighlightingEnabled() ||
        !this.initialized_ || this.currentIndex_ < 0) {
      return;
    }

    const sentencesToRequest: SegmentedSentence[] = [];
    const end = Math.min(
        this.currentIndex_ + PHRASE_PREFETCH_WINDOW_SIZE,
        this.sentences_.length);
    for (let i = this.currentIndex_; i < end; i++) {
      const sentence = this.sentences_[i]!;
      if (sentence.phraseBoundaries === undefined) {
        // Mark the sentence as requested so it isn't requested again while the
        // request is in flight.
        sentence.phraseBoundaries = [];
        sentencesToRequest.push(sentence);
      }
    }

    if (sentencesToRequest.length === 0) {
      return;
    }
    const requestId = this.nextPhraseRequestId_++;
    this.pendingPhraseRequests_.set(requestId, sentencesToRequest);
    this.audioBrowserProxy_.requestPhraseBoundaries(
        requestId,
        sentencesToRequest.map(sentence => sentence.sentenceInfo.text));
  }

  private onPhraseBoundariesReady_(requestId: number, boundaries: number[][]) {
    const sentences = this.pendingPhraseRequests_.get(requestId);
    // The request may have been cleared by a reset since it was made.
    if (!sentences) {
      return;
    }
    this.pendingPhraseRequests_.delete(requestId);
    sentences.forEach((sentence, i) => {
      sentence.phraseBoundaries = boundaries[i] ?? [];
    });
  }

  private resetState_() {
    this.sentences_ = [];
    this.currentIndex_ = -1;
    this.initialized_ = false;
    this.pendingPhraseRequests_.clear();
  }

  // Takes a list of nodes to process and returns an object containing the
  // concatenated text content and a list of nodes with their starting offset
  // in their node in the concatenated text.
  private buildTextAndOffsets_(textNodes: ReadAloudNode[]): {
    fullText: string,
    nodeOffsets: OffsetByNode[],
  } {
    let fullText = '';
    const nodeOffsets: OffsetByNode[] = [];
    for (let i = 0; i < textNodes.length; i++) {
      const textNode = textNodes[i];
      if (!textNode) {
        continue;
      }
      nodeOffsets.push({
        node: textNode,
        startOffset: fullText.length,
      });
      fullText += textNode.getText();

      // If there's a node after this one, check to see if there should be
      // a line break between this node and the next. If there is, add a
      // newline character to ensure both nodes aren't read as part of the same
      // sentence.
      if (i < textNodes.length - 1) {
        const nextNode = textNodes[i + 1];
        if (nextNode && this.isLineBreakingItem(textNode, nextNode)) {
          fullText += '\n';
        } else if (
            nextNode && nextNode.isSuperscript() && !textNode.isSuperscript() &&
            !fullText.endsWith(' ')) {
          // Add whitespace between a non-superscript and a superscript. This
          // is to prevent the text being segmented together as a single word.
          // e.g. without this, "pop<sup>i</sup>" would be read out loud as
          // "popi" instead of two separate words: "pop" and "i".
          fullText += ' ';
        }
      }
    }
    return {fullText, nodeOffsets};
  }

  private isLineBreakingItem(node1: ReadAloudNode, node2: ReadAloudNode):
      boolean {
    const blockAncestor1 = node1.getBlockAncestor();
    const blockAncestor2 = node2.getBlockAncestor();

    if (blockAncestor1 && blockAncestor2 && blockAncestor1 !== blockAncestor2) {
      return true;
    }

    return false;
  }

  // Process sentences with semantic node information to better segment the
  // text. Then map sentence boundaries from the concatenated text back to their
  // original DOM nodes.
  // Returns a list of sentences, where each sentence is a list of segments.
  private processSentencesAndMapSegments_(
      sentences: Sentence[], nodeOffsets: OffsetByNode[],
      fullText: string): SegmentedSentence[] {
    const sentenceSegments: SegmentedSentence[] = [];
    let nodeIndex = 0;

    // Buffer for the previous sentence being built, potentially including
    // superscripts from the next sentence.
    let previousSentence: Sentence|null = null;

    for (const sentence of sentences) {
      let currentSentence: Sentence|null = sentence;

      // Merge any superscripts that should be merged with the previous
      // sentence.
      if (previousSentence) {
        currentSentence = this.maybeMergeSuperscripts_(
            currentSentence, nodeOffsets, fullText, previousSentence,
            nodeIndex);
      }

      // Add the completed sentence to the segments array
      if (previousSentence) {
        // Create segments for the completed sentence in the buffer
        const {segments, nextNodeIndex} = this.createSegmentsForSentence_(
            previousSentence, nodeOffsets, nodeIndex);

        if (segments.length > 0) {
          sentenceSegments.push({
            sentenceInfo: previousSentence,
            segments: segments,
          });
        }
        nodeIndex = nextNodeIndex;
      }

      // Set the buffer to the current (potentially remaining) sentence
      previousSentence = currentSentence;
    }

    if (previousSentence) {
      const {segments} = this.createSegmentsForSentence_(
          previousSentence, nodeOffsets, nodeIndex);

      if (segments.length > 0) {
        sentenceSegments.push({
          sentenceInfo: previousSentence,
          segments: segments,
        });
      }
    }

    return sentenceSegments;
  }

  // Intl.Segmenter tends to group superscripts, particularly citations, with
  // the succeeding sentence instead of the sentence. e.g.
  // This is a fact.^[1] And this is another fact.
  // is segmented as "This is a fact." and "[1] And this is another fact."
  // Instead, during postprocessing with the semantic node information, regroup
  // the superscripts with the preceding sentence.
  // currentSentence represents the current sentence that contains superscripts
  // and previousSentence represents the sentence that any superscripts in
  // currentSentence should be merged back into.
  // Returns null if the entire currentSentence was a superscript and merged
  // into previousSentence. If not, returns the remaining part of
  // currentSentence that wasn't merged.
  private moveSuperscriptsToPrecedingSentence_(
      nodes: OffsetByNode[], fullText: string, currentSentence: Sentence|null,
      previousSentence: Sentence): Sentence|null {
    assert(nodes.length > 0, 'attempting to merge superscript with no nodes');

    // Find the first superscript node that has non-empty text.
    let superscriptText = '';
    for (const node of nodes) {
      if (!node.node.isSuperscript()) {
        break;
      }
      superscriptText = node.node.getText().trim();
      if (superscriptText) {
        break;
      }
    }

    if (!superscriptText) {
      return currentSentence;
    }

    let superscriptStartIndex: number =
        currentSentence!.text.indexOf(superscriptText);
    if (superscriptStartIndex === -1 ||
        currentSentence!.text.substring(0, superscriptStartIndex).trim() !==
            '') {
      const superscriptIndexInBothSentences: number =
          (previousSentence.text + currentSentence!.text)
              .indexOf(superscriptText);
      if (superscriptIndexInBothSentences <= 0) {
        // This isn't a sentence that starts with a superscript, or there's
        // text before the superscript that shouldn't be merged with the current
        // block of superscript text.
        return currentSentence;
      }
      superscriptStartIndex =
          superscriptIndexInBothSentences - previousSentence.text.length;
    }

    // The sentence starts with a superscript. Merge it with the previous
    // sentence.
    const superscriptEndIndex = superscriptStartIndex + superscriptText.length;
    if (superscriptEndIndex <= 0) {
      return currentSentence;
    }

    // Update sentence buffer to contain the superscript.
    const endOfSuperscriptInSentenceIndex =
        currentSentence!.index + superscriptEndIndex;
    previousSentence.text = fullText.substring(
        previousSentence.index, endOfSuperscriptInSentenceIndex);

    const remainder = currentSentence!.text.substring(superscriptEndIndex);

    if (remainder.trim().length > 0) {
      return {
        text: remainder,
        index: currentSentence!.index + superscriptEndIndex,
      };
    }

    return null;
  }

  // Returns the list of ReadAloudNodes associated with the provided sentence.
  // Nodes before `startNodeIndex` must end before the sentence starts.
  private findNodesForSentence_(
      sentence: Sentence, nodeOffsets: OffsetByNode[],
      startNodeIndex: number): OffsetByNode[] {
    const sentenceStart = sentence.index;
    const sentenceEnd = sentence.index + sentence.text.length;
    const nodes: OffsetByNode[] = [];
    for (let i = startNodeIndex; i < nodeOffsets.length; i++) {
      const offsetByNode = nodeOffsets[i]!;
      const nodeLength = offsetByNode.node.getText().length;
      const nodeEndOffset = offsetByNode.startOffset + nodeLength;
      if (offsetByNode.startOffset >= sentenceEnd) {
        break;
      }
      if (nodeEndOffset <= sentenceStart) {
        continue;
      }
      nodes.push(offsetByNode);
    }
    return nodes;
  }

  resetModel() {
    this.resetState_();
  }


  // Helper method to handle superscript merging
  private maybeMergeSuperscripts_(
      currentSentence: Sentence, nodeOffsets: OffsetByNode[], fullText: string,
      previousSentence: Sentence, startNodeIndex: number): Sentence|null {
    let finalSentence: Sentence|null = currentSentence;

    while (finalSentence) {
      const nodes = this.findNodesForSentence_(
          finalSentence, nodeOffsets, startNodeIndex);
      // If there are no nodes in the current sentence or the first node
      // is not a superscript, no need to continue with postprocessing.
      if (nodes.length === 0 || !nodes[0]!.node.isSuperscript()) {
        break;
      }

      const nextSentence = this.moveSuperscriptsToPrecedingSentence_(
          nodes, fullText, finalSentence, previousSentence);

      // If the sentence returned is the same as the current working sentence,
      // the superscripts were unable to be grouped.
      if (nextSentence === finalSentence) {
        break;
      }

      // A merge occurred. The next sentence is either the remainder or null.
      finalSentence = nextSentence;
    }

    // Returns the unmerged part of the sentence or null
    return finalSentence;
  }

  // Creates a list of segments for a given sentence.
  private createSegmentsForSentence_(
      sentence: Sentence,
      nodeOffsets: OffsetByNode[],
      startNodeIndex: number,
      ): {segments: Segment[], nextNodeIndex: number} {
    const sentenceStart = sentence.index;
    const sentenceEnd = sentence.index + sentence.text.length;
    const segments: Segment[] = [];
    let nextNodeIndex = startNodeIndex;

    for (let i = startNodeIndex; i < nodeOffsets.length; i++) {
      const offsetByNode = nodeOffsets[i]!;
      const nodeLength = offsetByNode.node.getText().length;
      const nodeEndOffset = offsetByNode.startOffset + nodeLength;

      // If this node is completely after the current sentence, we can stop
      // searching for this sentence.
      if (offsetByNode.startOffset >= sentenceEnd) {
        break;
      }

      // If this node is completely before the current sentence, we can
      // skip it and start the next sentence's search from the next node.
      if (nodeEndOffset <= sentenceStart) {
        nextNodeIndex = i + 1;
        continue;
      }

      // There is an overlap.
      const overlapStart = Math.max(sentenceStart, offsetByNode.startOffset);
      const overlapEnd = Math.min(sentenceEnd, nodeEndOffset);
      const segment: Segment = {
        node: offsetByNode.node,
        start: overlapStart - offsetByNode.startOffset,
        length: overlapEnd - overlapStart,
      };
      if (segment.length > 0) {
        segments.push(segment);
      }
    }

    return {segments, nextNodeIndex};
  }

  private getAllTextNodesFrom_(node: Node): ReadAloudNode[] {
    return getReadingModeTextNodes(node).map(n => ReadAloudNode.create(n));
  }

  private getWordHighlightSegment(
      currentSentence: SegmentedSentence, index: number): Segment[] {
    const sentenceText = currentSentence.sentenceInfo.text;
    const remainingText = sentenceText.substring(index);
    const wordEndInRemaining =
        this.textSegmenter_.getNextWordEnd(remainingText);
    return this.getHighlightSegmentsForRange_(
        currentSentence, index, index + wordEndInRemaining);
  }

  // Returns the segments for the phrase containing `index`. Falls back to word
  // highlighting if the phrase boundaries for the sentence aren't available.
  private getPhraseHighlightSegments_(
      currentSentence: SegmentedSentence, index: number): Segment[] {
    const boundaries = currentSentence.phraseBoundaries;
    if (!boundaries || boundaries.length === 0) {
      return this.getWordHighlightSegment(currentSentence, index);
    }

    // Find the last phrase that starts at or before `index`.
    let phraseIndex = 0;
    while (phraseIndex + 1 < boundaries.length &&
           boundaries[phraseIndex + 1]! <= index) {
      phraseIndex++;
    }
    const phraseStart = boundaries[phraseIndex]!;
    const phraseEnd =
        boundaries[phraseIndex + 1] ?? currentSentence.sentenceInfo.text.length;
    return this.getHighlightSegmentsForRange_(
        currentSentence, phraseStart, phraseEnd);
  }

  // Returns the segments covering the text from `highlightStart` to
  // `highlightEnd` (exclusive) within the sentence text.
  private getHighlightSegmentsForRange_(
      currentSentence: SegmentedSentence, highlightStart: number,
      highlightEnd: number): Segment[] {
    const sentenceText = currentSentence.sentenceInfo.text;
    const sentenceSegments = currentSentence.segments;
    const highlightSegments: Segment[] = [];
    let textSoFarIndex = 0;

    for (const segment of sentenceSegments) {
      // Adjust the highlighting index by finding where the current segment
      // text starts in the sentence text. This allows extra characters such as
      // spaces that were added to make speech sound more natural to be indexed
      // correctly.
      const segmentText = segment.node.getText().substring(
          segment.start, segment.start + segment.length);
      const segmentStart = sentenceText.indexOf(segmentText, textSoFarIndex);

      if (segmentStart === -1) {
        continue;
      }

      if (segmentStart >= highlightEnd) {
        break;
      }

      const highlightSegment = this.createHighlightSegment(
          segment,
          segmentStart,
          highlightStart,
          highlightEnd,
      );

      if (highlightSegment) {
        highlightSegments.push(highlightSegment);
      }

      textSoFarIndex = segmentStart + segment.length;
    }

    return highlightSegments;
  }

  // Returns the part of the given sentenceSegment that should be highlighted.
  private createHighlightSegment(
      sentenceSegment: Segment,
      segmentStart: number,
      highlightStart: number,
      highlightEnd: number,
      ): Segment|null {
    const segmentEnd = segmentStart + sentenceSegment.length;

    // If the segment is entirely before or after the highlight
    // range, the highlight does not overlap with any valid part of the segment,
    // so there can be no valid highlight.
    if (segmentEnd <= highlightStart || segmentStart >= highlightEnd) {
      return null;
    }

    // Find the boundaries of region of the highlight that overlaps with the
    // segment.
    const overlapStart = Math.max(highlightStart, segmentStart);
    const overlapEnd = Math.min(highlightEnd, segmentEnd);
    const overlapLength = overlapEnd - overlapStart;

    if (overlapLength > 0) {
      return {
        node: sentenceSegment.node,
        // Adjust the start position relative to the beginning of the original
        // segment's node.
        start: sentenceSegment.start + (overlapStart - segmentStart),
        length: overlapLength,
      };
    }

    return null;
  }
}
