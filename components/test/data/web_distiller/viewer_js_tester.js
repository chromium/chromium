// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Test that the JS file is loaded and the test is running.
suite('ViewerJs', function() {
  test('SanitizeLinks', async function() {
    // Use a dynamic import since this file is not executed as a module from
    // distilled_page_js_browsertest.cc
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    container.innerHTML = '<a href="http://example.com">good link</a>' +
        '<a href="javascript:alert(1)">bad link</a>' +
        '<a href="ftp://example.com">another bad link</a>';
    document.body.appendChild(container);

    sanitizeLinks(container);

    assert.equal(
        container.innerHTML,
        '<a href="http://example.com" target="_blank">good link</a>' +
            'bad linkanother bad link');
  });

  test('PostProcessElementCatchesExceptions', async function() {
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    document.body.appendChild(container);

    // Save original functions.
    const originalRemove = window.removeExtraneousElementsFrom;
    const originalConsoleError = console.error;

    let errorLogged = false;

    // Mock functions.
    window.removeExtraneousElementsFrom = () => {
      throw new Error('Test Error');
    };

    console.error = (msg) => {
      if (msg === 'Post-processing step failed.') {
        errorLogged = true;
      }
    };

    try {
      postProcessElement(container);
    } finally {
      // Restore original functions.
      window.removeExtraneousElementsFrom = originalRemove;
      console.error = originalConsoleError;
    }

    assert.isTrue(errorLogged, 'Error should be logged to console');
  });

  test('PostProcessElementContinuesOnFailure', async function() {
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    document.body.appendChild(container);

    // Save original functions.
    const originalRemove = window.removeExtraneousElementsFrom;
    const originalWrap = window.wrapTables;
    const originalConsoleError = console.error;

    let wrapCalled = false;

    // Mock functions.
    window.removeExtraneousElementsFrom = () => {
      throw new Error('Test Error');
    };
    window.wrapTables = () => {
      wrapCalled = true;
    };
    // Suppress console.error during this test to avoid polluting output.
    console.error = () => {};

    try {
      postProcessElement(container);
    } finally {
      // Restore original functions.
      window.removeExtraneousElementsFrom = originalRemove;
      window.wrapTables = originalWrap;
      console.error = originalConsoleError;
    }

    assert.isTrue(wrapCalled, 'Subsequent steps should still run');
  });

  test('AddToPageSanitizesIframesBeforeInsertion', async function() {
    const {assert} = await import('./index.js');

    const content = $('content');
    let appendedNode = null;
    let iframesAtAppend = -1;
    // Intercept appendChild without attaching to the live document so the
    // surviving YouTube iframe does not trigger external network navigation.
    content.appendChild = function(node) {
      appendedNode = node;
      iframesAtAppend = node.querySelectorAll('iframe').length;
      return node;
    };

    try {
      content.innerHTML = '';
      addToPage(
          '<p>Article text</p>' +
          '<iframe src="https://evil.example/phish" ' +
          'data-src="https://www.youtube.com/embed/abc"></iframe>' +
          '<iframe src="https://www.youtube.com/embed/abc" ' +
          'srcdoc="<p>phish</p>"></iframe>' +
          '<iframe src="https://www.youtube.com/embed/dQw4w9WgXcQ"></iframe>');

      assert.isNotNull(appendedNode);
      assert.equal(
          1, iframesAtAppend,
          'Disallowed iframes should be stripped before DOM insertion');
      const iframes = appendedNode.querySelectorAll('iframe');
      assert.equal(1, iframes.length);
      assert.equal(
          'https://www.youtube.com/embed/dQw4w9WgXcQ',
          iframes[0].getAttribute('src'));
      assert.equal('youtubeIframe', iframes[0].className);
      assert.equal(
          1, appendedNode.getElementsByClassName('youtubeContainer').length);
      assert.include(appendedNode.textContent, 'Article text');
    } finally {
      delete content.appendChild;
      content.innerHTML = '';
    }
  });

  test('AddToPagePreservesYouTubeEmbedInHiddenContainer', async function() {
    const {assert} = await import('./index.js');

    const content = $('content');
    const originalAppendChild = content.appendChild;
    let verifiedSrc = null;
    content.appendChild = function(node) {
      const iframe = node.querySelector('iframe');
      if (iframe) {
        verifiedSrc = iframe.getAttribute('src');
        // Strip src before attaching to the live DOM so layout and
        // removeExtraneousElementsFrom() run without external network requests.
        iframe.removeAttribute('src');
      }
      return originalAppendChild.call(this, node);
    };

    try {
      content.innerHTML = '';
      addToPage(
          '<blockquote hidden>' +
          '<iframe src="https://www.youtube.com/embed/dQw4w9WgXcQ"></iframe>' +
          '</blockquote>');

      assert.equal('https://www.youtube.com/embed/dQw4w9WgXcQ', verifiedSrc);
      const blockquote = content.querySelector('blockquote');
      assert.isNotNull(blockquote);
      const containers = blockquote.getElementsByClassName('youtubeContainer');
      assert.equal(1, containers.length);
      const rect = containers[0].getBoundingClientRect();
      assert.equal(0, rect.width);
      assert.equal(0, rect.height);
      assert.equal(
          1, blockquote.getElementsByClassName('youtubeIframe').length);
    } finally {
      delete content.appendChild;
      content.innerHTML = '';
    }
  });

  test('AddToPageSanitizesMetadataBeforeInsertion', async function() {
    const {assert} = await import('./index.js');

    const content = $('content');
    let appendedNode = null;
    let metadataCountAtAppend = -1;
    // Intercept appendChild without attaching to the live document so a
    // surviving <meta http-equiv="refresh"> cannot trigger navigation before
    // assertions run.
    content.appendChild = function(node) {
      appendedNode = node;
      metadataCountAtAppend = node.querySelectorAll('meta, base').length;
      return node;
    };

    try {
      content.innerHTML = '';
      addToPage(
          '<p>Article text</p>' +
          '<meta http-equiv="refresh" ' +
          'content="0;url=chrome-distiller://forged">' +
          '<base href="https://evil.example/">');

      assert.isNotNull(appendedNode);
      assert.equal(
          0, metadataCountAtAppend,
          'Meta and base elements should be stripped before DOM insertion');
      assert.equal(0, appendedNode.querySelectorAll('meta, base').length);
      assert.include(appendedNode.textContent, 'Article text');
    } finally {
      delete content.appendChild;
      content.innerHTML = '';
    }
  });

  test('AddToPageSanitizesAreaLinks', async function() {
    const {assert} = await import('./index.js');

    const content = $('content');
    try {
      content.innerHTML = '';
      addToPage(
          '<map name="m">' +
          '<area id="valid" href="https://example.com" target="_self">' +
          '<area id="frag" href="#section" target="_blank">' +
          '<area id="forged" href="chrome-distiller://forged">' +
          '<area id="js" href="javascript:void(0)">' +
          '<area id="bare" shape="rect" coords="0,0,10,10">' +
          '</map>');

      const areas = content.querySelectorAll('area');
      assert.equal(2, areas.length);
      assert.equal('valid', areas[0].id);
      assert.equal('https://example.com', areas[0].getAttribute('href'));
      assert.equal('_blank', areas[0].getAttribute('target'));
      assert.equal('frag', areas[1].id);
      assert.equal('#section', areas[1].getAttribute('href'));
      assert.isNull(areas[1].getAttribute('target'));
    } finally {
      content.innerHTML = '';
    }
  });
});
