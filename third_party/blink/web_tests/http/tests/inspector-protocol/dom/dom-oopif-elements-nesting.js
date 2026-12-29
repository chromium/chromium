// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'resources/oopif-nesting-page.html',
      'Tests nested same-origin and out-of-process iframe DOM trees and DOM.getFrameOwner resolution.');

  const oopifRecords = [];
  async function attachRecursive(record) {
    const attached = [];
    record.dp.Target.onAttachedToTarget(({params}) => {
      if (params.targetInfo.type !== 'iframe') {
        return;
      }
      const childSession = record.session.createChild(params.sessionId);
      const childRecord = {
        sessionId: params.sessionId,
        session: childSession,
        dp: childSession.protocol,
        targetInfo: params.targetInfo,
        parentRecord: record,
      };
      attached.push(childRecord);
      oopifRecords.push(childRecord);
    });
    await record.dp.Target.setAutoAttach(
        {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
    await record.dp.Page.enable();
    await record.dp.DOM.enable();
    for (const childRecord of attached) {
      await attachRecursive(childRecord);
    }
  }

  const mainRecord = {sessionId: 'main', session, dp, parentRecord: null};
  await attachRecursive(mainRecord);
  if (oopifRecords.length !== 3) {
    testRunner.fail(`Expected 3 OOPIF targets, got ${oopifRecords.length}`);
  }

  function getAttribute(node, name) {
    const attrs = node.attributes || [];
    for (let i = 0; i < attrs.length; i += 2) {
      if (attrs[i] === name) {
        return attrs[i + 1];
      }
    }
    return undefined;
  }

  function indexNodes(node, map) {
    map.set(node.nodeId, node);
    for (const child of node.children || []) {
      indexNodes(child, map);
    }
    if (node.contentDocument) {
      indexNodes(node.contentDocument, map);
    }
  }

  function assertOwnerMatches(label, owner, ownerNode, described,
                              expectedFrameId, expectContentDocument) {
    if (!(owner.nodeId > 0)) {
      testRunner.fail(
          `${label}: expected owner.nodeId > 0, got ${owner.nodeId}`);
    }
    if (!(owner.backendNodeId > 0)) {
      testRunner.fail(`${label}: expected owner.backendNodeId > 0, got ${
          owner.backendNodeId}`);
    }
    if (!ownerNode) {
      testRunner.fail(`${label}: owner nodeId ${
          owner.nodeId} missing from indexed DOM tree`);
      return;
    }
    if (ownerNode.localName !== 'iframe') {
      testRunner.fail(
          `${label}: expected ownerNode.localName === 'iframe', got ${
              ownerNode.localName}`);
    }
    if (ownerNode.frameId !== expectedFrameId) {
      testRunner.fail(`${label}: expected ownerNode.frameId === ${
          expectedFrameId}, got ${ownerNode.frameId}`);
    }
    if (described.nodeId !== owner.nodeId) {
      testRunner.fail(`${label}: expected described.nodeId === ${
          owner.nodeId}, got ${described.nodeId}`);
    }
    if (described.backendNodeId !== owner.backendNodeId) {
      testRunner.fail(`${label}: expected described.backendNodeId === ${
          owner.backendNodeId}, got ${described.backendNodeId}`);
    }
    if (described.localName !== 'iframe') {
      testRunner.fail(
          `${label}: expected described.localName === 'iframe', got ${
              described.localName}`);
    }
    if (Boolean(ownerNode.contentDocument) !== expectContentDocument) {
      testRunner.fail(`${
          label}: expected Boolean(ownerNode.contentDocument) === ${
          expectContentDocument}, got ${Boolean(ownerNode.contentDocument)}`);
    }
  }

  function findChildFrameByUrl(frameTree, url) {
    for (const child of frameTree.childFrames || []) {
      if (child.frame.url === url) {
        return child;
      }
    }
    return null;
  }

  const pageIframe2Record = oopifRecords.find(
      record => record.parentRecord === mainRecord &&
          record.targetInfo.url.endsWith('/oopif-nesting-iframe.html?second'));
  if (!pageIframe2Record) {
    testRunner.fail('Missing #page-iframe2 OOPIF record');
  }
  const nestedOopifRecord =
      oopifRecords.find(record => record.parentRecord === pageIframe2Record);
  if (!nestedOopifRecord) {
    testRunner.fail('Missing #page-iframe2 -> #iframe-iframe1 OOPIF record');
  }

  // Pre-document DOM.getFrameOwner returns backendNodeId only (no nodeId until
  // pushed); pushNodesByBackendIdsToFrontend + incremental requestChildNodes
  // cover expansion without pierce: true.
  const prePushOwner = (await dp.DOM.getFrameOwner({
                         frameId: pageIframe2Record.targetInfo.targetId,
                       })).result;
  if (prePushOwner.nodeId !== undefined) {
    testRunner.fail(
        `prePush #page-iframe2: expected nodeId === undefined, got ${
            prePushOwner.nodeId}`);
  }
  if (!(prePushOwner.backendNodeId > 0)) {
    testRunner.fail(`prePush #page-iframe2: expected backendNodeId > 0, got ${
        prePushOwner.backendNodeId}`);
  }
  const childrenByParent = new Map();
  const onSetChildNodes = ({params}) => {
    childrenByParent.set(params.parentId, params.nodes);
  };
  dp.DOM.onSetChildNodes(onSetChildNodes);

  const shallowRoot = (await dp.DOM.getDocument()).result.root;
  const pushedIds = (await dp.DOM.pushNodesByBackendIdsToFrontend({
                      backendNodeIds: [prePushOwner.backendNodeId],
                    })).result.nodeIds;
  const pushedNodeId = pushedIds[0];
  if (!(pushedNodeId > 0)) {
    testRunner.fail(
        `pushNodesByBackendIdsToFrontend: expected nodeId > 0, got ${
            pushedNodeId}`);
  }
  const pushedNode =
      (await dp.DOM.describeNode({nodeId: pushedNodeId})).result.node;
  if (pushedNode.localName !== 'iframe') {
    testRunner.fail(
        `pushed #page-iframe2: expected localName === 'iframe', got ${
            pushedNode.localName}`);
  }
  if (getAttribute(pushedNode, 'id') !== 'page-iframe2') {
    testRunner.fail(
        `pushed #page-iframe2: expected id === 'page-iframe2', got ${
            getAttribute(pushedNode, 'id')}`);
  }
  if (pushedNode.frameId !== pageIframe2Record.targetInfo.targetId) {
    testRunner.fail(`pushed #page-iframe2: expected frameId === ${
        pageIframe2Record.targetInfo.targetId}, got ${pushedNode.frameId}`);
  }

  const incrementalNodes = [];
  async function expandIncrementally(node) {
    incrementalNodes.push(node);
    let children = node.children;
    if (!children && node.childNodeCount > 0) {
      await dp.DOM.requestChildNodes({nodeId: node.nodeId});
      children = childrenByParent.get(node.nodeId) || [];
    }
    for (const child of children || []) {
      await expandIncrementally(child);
    }
    if (node.contentDocument) {
      await expandIncrementally(node.contentDocument);
    }
  }
  await expandIncrementally(shallowRoot);
  dp.DOM.offSetChildNodes(onSetChildNodes);
  const incrementalPageIframe1 =
      incrementalNodes.find(node => node.localName === 'iframe' &&
                                getAttribute(node, 'id') === 'page-iframe1');
  const incrementalInnerIframe1 =
      incrementalNodes.find(node => node.localName === 'iframe' &&
                                getAttribute(node, 'id') === 'iframe-iframe1');
  const incrementalHasText = incrementalNodes.some(
      node => node.nodeType === 3 && node.nodeValue.trim() === 'IFRAME');
  if (!incrementalPageIframe1?.contentDocument) {
    testRunner.fail(
        'Incremental expansion missing #page-iframe1 contentDocument');
  }
  if (!incrementalInnerIframe1?.contentDocument) {
    testRunner.fail(
        'Incremental expansion missing #iframe-iframe1 contentDocument');
  }
  if (!incrementalHasText) {
    testRunner.fail(
        'Incremental expansion missing inner same-origin IFRAME text node');
  }
  testRunner.log(
      'Incremental check: prePush nodeId=undefined, pushed=#page-iframe2, same-origin contentDocument expanded=true');

  // Full pierced DOM trees and frame tree checks across main + all OOPIFs.
  mainRecord.frameTree = (await dp.Page.getFrameTree()).result.frameTree;
  mainRecord.root =
      (await dp.DOM.getDocument({depth: -1, pierce: true})).result.root;
  mainRecord.nodesById = new Map();
  indexNodes(mainRecord.root, mainRecord.nodesById);

  for (const record of oopifRecords) {
    record.frameTree = (await record.dp.Page.getFrameTree()).result.frameTree;
    record.root = (await record.dp.DOM.getDocument({depth: -1, pierce: true}))
                      .result.root;
    record.nodesById = new Map();
    indexNodes(record.root, record.nodesById);
  }

  const oopifOwnersByKey = new Map();
  for (const record of oopifRecords) {
    const parent = record.parentRecord;
    const owner = (await parent.dp.DOM.getFrameOwner({
                    frameId: record.targetInfo.targetId,
                  })).result;
    const ownerNode = parent.nodesById.get(owner.nodeId);
    const described = (await parent.dp.DOM.describeNode({
                        backendNodeId: owner.backendNodeId,
                      })).result.node;
    assertOwnerMatches(`OOPIF ${record.targetInfo.url}`, owner, ownerNode,
                       described, record.targetInfo.targetId, false);
    oopifOwnersByKey.set(`${parent.sessionId}:${owner.nodeId}`, {record});
  }

  // Same-origin iframe frameId and DOM.getFrameOwner checks.
  const mainPageIframe1Frame = findChildFrameByUrl(
      mainRecord.frameTree,
      'http://127.0.0.1:8000/inspector-protocol/dom/resources/oopif-nesting-iframe.html?first');
  const mainInnerIframe1Frame =
      mainPageIframe1Frame &&
      findChildFrameByUrl(
          mainPageIframe1Frame,
          'http://127.0.0.1:8000/inspector-protocol/dom/resources/oopif-nesting-inner-iframe.html?first');
  const oopifInnerIframe2Frame = findChildFrameByUrl(
      pageIframe2Record.frameTree,
      'http://devtools.oopif.test:8000/inspector-protocol/dom/resources/oopif-nesting-inner-iframe.html?second');
  if (!mainPageIframe1Frame || !mainInnerIframe1Frame ||
      !oopifInnerIframe2Frame) {
    testRunner.fail('Missing expected same-origin child frame in frameTree');
  }

  const mainPageIframe1Owner = (await dp.DOM.getFrameOwner({
                                 frameId: mainPageIframe1Frame.frame.id,
                               })).result;
  const mainPageIframe1Node =
      mainRecord.nodesById.get(mainPageIframe1Owner.nodeId);
  const mainPageIframe1Described =
      (await dp.DOM.describeNode({
        backendNodeId: mainPageIframe1Owner.backendNodeId,
      })).result.node;
  assertOwnerMatches('same-origin #page-iframe1', mainPageIframe1Owner,
                     mainPageIframe1Node, mainPageIframe1Described,
                     mainPageIframe1Frame.frame.id, true);

  const mainInnerIframe1Node =
      Array.from(mainRecord.nodesById.values())
          .find(node => node.localName === 'iframe' &&
                    getAttribute(node, 'id') === 'iframe-iframe1');
  if (!mainInnerIframe1Node ||
      mainInnerIframe1Node.frameId !== mainInnerIframe1Frame.frame.id) {
    testRunner.fail(
        `same-origin #page-iframe1 -> #iframe-iframe1: expected frameId === ${
            mainInnerIframe1Frame.frame.id}, got ${
            mainInnerIframe1Node?.frameId}`);
  }

  const oopifInnerIframe2Owner = (await pageIframe2Record.dp.DOM.getFrameOwner({
                                   frameId: oopifInnerIframe2Frame.frame.id,
                                 })).result;
  const oopifInnerIframe2Node =
      pageIframe2Record.nodesById.get(oopifInnerIframe2Owner.nodeId);
  const oopifInnerIframe2Described =
      (await pageIframe2Record.dp.DOM.describeNode({
        backendNodeId: oopifInnerIframe2Owner.backendNodeId,
      })).result.node;
  assertOwnerMatches('same-origin #page-iframe2 -> #iframe-iframe2',
                     oopifInnerIframe2Owner, oopifInnerIframe2Node,
                     oopifInnerIframe2Described,
                     oopifInnerIframe2Frame.frame.id, true);

  // Nested OOPIF under #page-iframe2 must not resolve via main session.
  const mainNestedOwner = await dp.DOM.getFrameOwner({
    frameId: nestedOopifRecord.targetInfo.targetId,
  });
  if (!mainNestedOwner.error) {
    testRunner.fail(
        `Expected main.DOM.getFrameOwner for nested OOPIF to error, got ${
            JSON.stringify(mainNestedOwner.result)}`);
  } else {
    testRunner.log(`main.DOM.getFrameOwner nested OOPIF rejected: ${
        mainNestedOwner.error.message}`);
  }

  const sameOriginOwnerVerifiedKeys = new Set([
    `${mainRecord.sessionId}:${mainPageIframe1Owner.nodeId}`,
    `${pageIframe2Record.sessionId}:${oopifInnerIframe2Owner.nodeId}`,
  ]);

  function formatAttributes(attributes) {
    if (!attributes || attributes.length === 0) {
      return '';
    }
    const pairs = [];
    for (let i = 0; i < attributes.length; i += 2) {
      pairs.push(`${attributes[i]}="${attributes[i + 1]}"`);
    }
    return ' ' + pairs.join(' ');
  }

  function dumpNode(node, sessionId, indent) {
    const pad = '  '.repeat(indent);
    if (node.nodeType === 9) {
      testRunner.log(`${pad}#document (${node.documentURL})`);
    } else if (node.nodeType === 1) {
      testRunner.log(
          `${pad}<${node.localName}${formatAttributes(node.attributes)}>`);
    } else if (node.nodeType === 3) {
      const trimmed = node.nodeValue.trim();
      if (trimmed) {
        testRunner.log(`${pad}${trimmed}`);
      }
      return;
    } else {
      return;
    }

    for (const child of node.children || []) {
      dumpNode(child, sessionId, indent + 1);
    }

    if (node.localName === 'iframe') {
      const key = `${sessionId}:${node.nodeId}`;
      const oopifEntry = oopifOwnersByKey.get(key);
      if (node.contentDocument) {
        const suffix = sameOriginOwnerVerifiedKeys.has(key) ? ', owner ok' : '';
        testRunner.log(
            `${'  '.repeat(indent + 1)}[same-origin contentDocument${suffix}]`);
        dumpNode(node.contentDocument, sessionId, indent + 1);
      } else if (oopifEntry) {
        testRunner.log(`${'  '.repeat(indent + 1)}[oopif owner ok]`);
        dumpNode(oopifEntry.record.root, oopifEntry.record.sessionId,
                 indent + 1);
      } else {
        testRunner.log(`${'  '.repeat(indent + 1)}[missing document]`);
      }
    }
  }

  dumpNode(mainRecord.root, mainRecord.sessionId, 0);
  testRunner.completeTest();
});
