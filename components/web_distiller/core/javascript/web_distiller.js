// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Distills the page content for Reader Mode and returns the extracted article.
(function(allowedVideoRegex, ignoreCssHiddenElements) {
try {
  function initialize() {
    // This include will be processed at build time by grit.
    // clang-format off
      // <include src="../../../../third_party/readability/src/Readability.js">
    // clang-format on
    window.Readability = Readability;
  }
  initialize();

  const options = {};
  if (allowedVideoRegex) {
    options.allowedVideoRegex = new RegExp('//' + allowedVideoRegex, 'i');
  }

  const REMOVABLE_URL_WHITESPACE_REGEX = /[\r\n\t]/;
  const DATA_URL_REGEX = /^[\t\n\f\r ]*data:/i;
  const IMAGE_URL_REGEX = /\.(jpg|jpeg|png|webp)/i;
  const LAZY_SRCSET_REGEX = /\.(jpg|jpeg|png|webp)\s+\d/i;
  // Matches each srcset candidate (URL plus optional descriptor up to the next
  // comma) without splitting commas inside URLs like
  // `data:image/gif;base64,...`.
  const SRCSET_CANDIDATE_REGEX = /([^\s,]\S*)(?:(?<!,)\s+[^,]*)?/g;

  // Standard HTML attributes whose values Readability resolves as URLs. Only
  // these (plus the lazy-image attributes below) are checked so non-URL text
  // attributes like `alt` and `title` are left untouched.
  const URL_ATTRIBUTES = ['href', 'src', 'poster', 'srcset'];

  // Readability promotes non-`alt` attributes on these tags whose values look
  // like image URLs into `src`/`srcset`.
  const LAZY_IMAGE_TAGS = new Set(['img', 'picture', 'figure']);

  /**
   * Returns whether |el| is hidden via CSS `display: none` (e.g. from an
   * external stylesheet or `<style>` block). Intentionally checks computed
   * `display === 'none'` rather than `checkVisibility()` because Blink's
   * `checkVisibility()` returns false for `display: contents` wrappers whose
   * children are visibly rendered. Skips `<script>` and `<noscript>` because
   * Readability reads JSON-LD metadata and lazy-loaded `<noscript>` images
   * from them.
   */
  function isCssDisplayNone(el) {
    if (el instanceof HTMLScriptElement ||
        (el instanceof HTMLElement && el.tagName === 'NOSCRIPT')) {
      return false;
    }
    return window.getComputedStyle(el).display === 'none';
  }

  /**
   * Walks descendants of |liveRoot| and |clonedRoot| iteratively in lockstep
   * and sets the `hidden` attribute on cloned elements whose live counterpart
   * has computed `display: none`, short-circuiting hidden subtrees so
   * `Readability._isProbablyVisible()` drops them after stylesheets are
   * stripped. Skips |liveRoot| itself (e.g. `document.body`) so pages that
   * temporarily hide `body` during load are not emptied.
   */
  function markCssHiddenElements(liveRoot, clonedRoot) {
    const stack = [];
    const pushChildren = (liveEl, clonedEl) => {
      const liveChildren = liveEl.children;
      const clonedChildren = clonedEl.children;
      const len = Math.min(liveChildren.length, clonedChildren.length);
      for (let i = len - 1; i >= 0; i--) {
        stack.push([liveChildren[i], clonedChildren[i]]);
      }
    };
    pushChildren(liveRoot, clonedRoot);
    while (stack.length > 0) {
      const [liveEl, clonedEl] = stack.pop();
      if (isCssDisplayNone(liveEl)) {
        clonedEl.setAttribute('hidden', '');
        continue;
      }
      pushChildren(liveEl, clonedEl);
    }
  }

  /**
   * Returns whether |url| contains characters that indicate potentially
   * dangling markup: both '<' and a raw carriage return, newline, or tab.
   * Those characters typically appear when an unclosed HTML attribute swallows
   * subsequent markup, so Blink blocks requests for such URLs. `data:` URLs
   * (ignoring leading HTML whitespace) are excluded because multiline inline
   * data such as SVGs is normal and does not trigger network requests.
   */
  function hasPotentiallyDanglingMarkup(url) {
    return Boolean(url) && url.includes('<') &&
        REMOVABLE_URL_WHITESPACE_REGEX.test(url) && !DATA_URL_REGEX.test(url);
  }

  // Resolving against two distinct schemes rejects relative URLs, including
  // same-scheme forms like "http:foo" that still resolve against a matching
  // <base href>.
  function isAbsoluteUrl(url) {
    try {
      const resolved = new URL(url, 'http://a.invalid/x/').href;
      return resolved === new URL(url, 'https://b.invalid/y/').href;
    } catch {
      return false;
    }
  }

  function shouldStripSrcset(value, shouldStripUrl) {
    for (const [candidate, rawUrl] of value.matchAll(SRCSET_CANDIDATE_REGEX)) {
      let end = rawUrl.length;
      while (end > 0 && rawUrl[end - 1] === ',') {
        end--;
      }
      const url = rawUrl.slice(0, end);
      if (hasPotentiallyDanglingMarkup(candidate) || shouldStripUrl(url)) {
        return true;
      }
    }
    return false;
  }

  /**
   * Aligns URL filtering with Blink before Readability runs, stripping
   * attributes whose raw URLs contain potentially dangling markup so they stay
   * blocked after Readability resolves URLs with `new URL(..., baseURI).href`
   * (which removes raw whitespace and percent-encodes '<').
   *
   * If the document's active `<base href>` itself contains potentially dangling
   * markup, all `<base>` elements are removed from the clone (so a secondary
   * `<base>` cannot take over) and relative URL attributes are stripped too,
   * since they resolve against that base.
   */
  function stripPotentiallyDanglingMarkupUrls(doc) {
    const bases = Array.from(doc.getElementsByTagName('base'))
                      .filter(b => b instanceof HTMLBaseElement);
    const activeBase = bases.find(b => b.hasAttribute('href'));
    const taintedBase = activeBase &&
        hasPotentiallyDanglingMarkup(activeBase.getAttribute('href'));
    if (taintedBase) {
      // Remove all <base> elements from the clone so a second <base> cannot
      // take over as the active base URL once the first one is removed.
      bases.forEach(b => b.remove());
    }

    const shouldStripUrl = value => {
      return hasPotentiallyDanglingMarkup(value) ||
          (taintedBase && !isAbsoluteUrl(value));
    };
    const shouldStripValue = (value, isSrcset) => {
      return isSrcset ? shouldStripSrcset(value, shouldStripUrl) :
                        shouldStripUrl(value);
    };

    const selector = [
      ...URL_ATTRIBUTES.map(attr => `[${attr}]`),
      ...LAZY_IMAGE_TAGS,
    ].join(',');
    for (const el of doc.querySelectorAll(selector)) {
      for (const name of URL_ATTRIBUTES) {
        const value = el.getAttribute(name);
        if (value && shouldStripValue(value, name === 'srcset')) {
          el.removeAttribute(name);
        }
      }
      if (!LAZY_IMAGE_TAGS.has(el.localName)) {
        continue;
      }
      for (const attr of Array.from(el.attributes)) {
        if (attr.name === 'alt' || attr.name === 'src' ||
            attr.name === 'srcset') {
          continue;
        }
        // `data-*` and `data-original-set` are handled for ImageClassifier /
        // ReadabilityImageClassifier (keep in sync with SRCSET_CANDIDATES),
        // while image-extension values are promoted by Readability itself.
        if ((attr.name.startsWith('data-') ||
             IMAGE_URL_REGEX.test(attr.value)) &&
            shouldStripValue(
                attr.value,
                attr.name.endsWith('srcset') ||
                    attr.name === 'data-original-set' ||
                    LAZY_SRCSET_REGEX.test(attr.value))) {
          el.removeAttribute(attr.name);
        }
      }
    }
  }

  /**
   * Deep-clones |node| into |doc|, inlining open shadow roots so that
   * Readability -- which only walks the light DOM -- can see content that the
   * page renders inside web components. <slot> elements are replaced by their
   * assigned nodes so the clone mirrors the flattened tree the user sees.
   *
   * Closed and user-agent shadow roots (<input>, <video>, ...) are not
   * reachable from script, so their contents are necessarily left out. Those
   * hosts report a null shadowRoot and keep their light children, which is
   * what the page renders for them anyway.
   *
   * Recursion depth is bounded by the depth of the flattened tree. A
   * pathologically deep script-built DOM could overflow the stack; the caller
   * catches that and distillation reports no content.
   */
  function cloneFlattenedTree(node, doc) {
    function cloneRecur(node, inBody) {
      // These are interface checks rather than localName checks because an SVG
      // or MathML element may also be named "slot" or "template" without
      // implementing the corresponding HTML interface.
      if (node instanceof HTMLTemplateElement) {
        // <template> content lives in a separate fragment that cloneNode()
        // handles natively; importNode(deep) preserves the existing behavior.
        return doc.importNode(node, /*deep=*/ true);
      }

      if (ignoreCssHiddenElements && inBody && node instanceof Element &&
          isCssDisplayNone(node)) {
        const clone = doc.importNode(node, /*deep=*/ false);
        clone.setAttribute('hidden', '');
        return clone;
      }

      const childInBody = inBody || node === document.body;

      if (node instanceof HTMLSlotElement) {
        // assignedNodes() resolves fallback content and nested re-projection.
        const assignedNodes = node.assignedNodes({flatten: true});
        if (assignedNodes.length) {
          const fragment = doc.createDocumentFragment();
          for (const assigned of assignedNodes) {
            fragment.appendChild(cloneRecur(assigned, childInBody));
          }
          return fragment;
        }
        // Empty `assignedNodes` means <slot> is not in a shadow tree: The page
        // renders its children directly, so fall through and clone normally.
      }

      // Shallow import as the children are added below via the flattened tree.
      // A deep import would also copy the light DOM children, causing
      // duplication when the loop below adds children.
      const clone = doc.importNode(node, /*deep=*/ false);
      // A shadow host's light children are only rendered through its slots, so
      // descend into the shadow root rather than into the light children.
      const children =
          node.shadowRoot ? node.shadowRoot.childNodes : node.childNodes;
      for (const child of children) {
        clone.appendChild(cloneRecur(child, childInBody));
      }
      return clone;
    }
    return cloneRecur(node, /*inBody=*/ false);
  }

  /**
   * Returns whether any element in the document hosts an open shadow root,
   * i.e. whether cloneFlattenedTree() would differ from a plain deep clone.
   * Shadow roots can be attached to custom elements and to several built-in
   * elements (<div>, <span>, <article>, ...), and no selector matches shadow
   * hosts, so elements are checked one by one until the first host is found.
   */
  function hasOpenShadowRoots() {
    const walker = document.createTreeWalker(document, NodeFilter.SHOW_ELEMENT);
    while (walker.nextNode()) {
      if (walker.currentNode.shadowRoot) {
        return true;
      }
    }
    return false;
  }

  /**
   * Clones the live document for Readability, inlining open shadow roots when
   * present and marking stylesheet-hidden (`display: none`) elements `hidden`
   * before Readability strips stylesheets.
   */
  function prepareClonedDocument() {
    // Fast path: if the document contains no open shadow roots, native
    // document.cloneNode(true) runs entirely in C++ within Blink. This avoids
    // per-node JavaScript recursion and V8 binding overhead for the vast
    // majority of pages that do not use web components.
    if (!hasOpenShadowRoots()) {
      const clonedDoc = document.cloneNode(/*deep=*/ true);
      if (ignoreCssHiddenElements && document.body && clonedDoc.body) {
        markCssHiddenElements(document.body, clonedDoc.body);
      }
      return clonedDoc;
    }

    // A shallow clone keeps the document's URL, content type and compatibility
    // mode. Only the document element can host shadow roots, so it alone is
    // flattened; the other top-level nodes (doctype, comments) are cloned
    // natively because WebKit's `importNode()` rejects `DocumentType` nodes.
    const clonedDoc = document.cloneNode(/*deep=*/ false);
    for (const child of document.childNodes) {
      clonedDoc.appendChild(
          child === document.documentElement ?
              cloneFlattenedTree(child, clonedDoc) :
              child.cloneNode(/*deep=*/ true));
    }
    return clonedDoc;
  }

  const clonedDoc = prepareClonedDocument();
  stripPotentiallyDanglingMarkupUrls(clonedDoc);
  return new Readability(clonedDoc, options).parse();
} catch (e) {
  window.console.error('Error during distillation: ' + e);
  if (e.stack !== undefined) {
    window.console.error(e.stack);
  }
}
return undefined;
})($$ALLOWED_VIDEO_REGEX, $$IGNORE_CSS_HIDDEN_ELEMENTS);
