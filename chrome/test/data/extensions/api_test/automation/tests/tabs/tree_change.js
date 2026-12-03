// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

const allTests = [
  function testTreeChangedObserverForCreatingNode() {
    const addButton = rootNode.find({attributes: {name: 'Add'}});
    let observerOneCallCount = 0;
    let observerTwoCallCount = 0;

    function observerOne(change) {
      if (change.type === 'subtreeCreated' && change.target.name === 'New') {
        observerOneCallCount++;
        // The first observer should only ever be called once and then it is
        // removed.
        chrome.test.assertEq(1, observerOneCallCount);
        chrome.automation.removeTreeChangeObserver(observerOne);
        // Trigger the button again, but this time only observerTwo should
        // receive the changes as we have removed observerOne.
        addButton.doDefault();
      }
    }
    function observerTwo(change) {
      if (change.type === 'subtreeCreated' && change.target.name === 'New') {
        observerTwoCallCount++;
        // The second observer should get called twice and on the second time we
        // remove it and pass the test.
        chrome.test.assertTrue(observerTwoCallCount <= 2);
        if (observerTwoCallCount === 2) {
          chrome.automation.removeTreeChangeObserver(observerTwo);
          // We call succeed on a short timeout to ensure all observers have
          // been called.
          setTimeout(chrome.test.succeed, 0);
        }
      }
    }
    chrome.automation.addTreeChangeObserver('allTreeChanges', observerOne);
    chrome.automation.addTreeChangeObserver('allTreeChanges', observerTwo);

    // Trigger the button, which will add an element to the page and cause our
    // observers to receive tree change events.
    addButton.doDefault();
  },

  function testTreeChangedObserverReEntrantAddAndRemove() {
    const addButton = rootNode.find({attributes: {name: 'Add'}});
    let firstObserverCallCount = 0;
    let survivingObserverCallCount = 0;
    let addedObserverCallCount = 0;
    const addedObservers = [];

    const isNewSubtreeCreated = (change) =>
        change.type === 'subtreeCreated' && change.target.name === 'New';

    function removedPendingObserver(change) {
      if (isNewSubtreeCreated(change)) {
        chrome.test.fail(
            'Pending observer removed mid-dispatch should not run');
      }
    }

    function firstObserver(change) {
      if (!isNewSubtreeCreated(change)) {
        return;
      }
      firstObserverCallCount++;
      chrome.test.assertEq(1, firstObserverCallCount);
      chrome.automation.removeTreeChangeObserver(firstObserver);
      chrome.automation.removeTreeChangeObserver(removedPendingObserver);

      // Register enough observers synchronously to force backing-vector
      // reallocation in C++. None should observe the in-flight change.
      for (let i = 0; i < 32; i++) {
        const addedObserver = function(addedChange) {
          if (!isNewSubtreeCreated(addedChange)) {
            return;
          }
          addedObserverCallCount++;
          chrome.test.assertTrue(
              addedObserverCallCount <= addedObservers.length);
          if (addedObserverCallCount === addedObservers.length) {
            chrome.test.assertEq(1, firstObserverCallCount);
            chrome.test.assertEq(2, survivingObserverCallCount);
            chrome.automation.removeTreeChangeObserver(survivingObserver);
            for (const observer of addedObservers) {
              chrome.automation.removeTreeChangeObserver(observer);
            }
            setTimeout(chrome.test.succeed, 0);
          }
        };
        addedObservers.push(addedObserver);
        chrome.automation.addTreeChangeObserver(
            'allTreeChanges', addedObserver);
      }
    }

    function survivingObserver(change) {
      if (!isNewSubtreeCreated(change)) {
        return;
      }
      survivingObserverCallCount++;
      chrome.test.assertTrue(survivingObserverCallCount <= 2);
      chrome.test.assertEq(1, firstObserverCallCount);
      chrome.test.assertEq(0, addedObserverCallCount);
      if (survivingObserverCallCount === 1) {
        addButton.doDefault();
      }
    }

    chrome.automation.addTreeChangeObserver('allTreeChanges', firstObserver);
    chrome.automation.addTreeChangeObserver(
        'allTreeChanges', removedPendingObserver);
    chrome.automation.addTreeChangeObserver(
        'allTreeChanges', survivingObserver);

    addButton.doDefault();
  },

  function testTreeChangedObserverForRemovingNode() {
    chrome.automation.addTreeChangeObserver('allTreeChanges', function(change) {
      if (change.type === 'nodeRemoved' && change.target.role === 'listItem') {
        chrome.test.succeed();
      }
    });

    const removeButton = rootNode.find({attributes: {name: 'Remove'}});
    removeButton.doDefault();
  },

  function testTreeChangedObserverForLiveRegionsOnly() {
    // This test would fail if we set the filter to allTreeChanges.
    chrome.automation.addTreeChangeObserver(
        'liveRegionTreeChanges', function(change) {
          if (change.target.name === 'Dead') {
            // The internal bindings will notify us of a subtreeUpdateEnd if
            // there was a live region within the updates sent during
            // unserialization. The target in this case is picked by simply
            // choosing the first target in all tree changes, which could have
            // been anything.
            if (change.type !== 'subtreeUpdateEnd') {
              chrome.test.fail();
            }
          }
          // TODO(tjudkins): This test currently ends up calling
          // chrome.test.succeed 3 separate times for different tree changed
          // events that fit the condition it sets. We should probably also make
          // it conditional on the change.type and limit it to one of
          // nodeChanged, nodeCreated or textChanged.
          if (change.target.name === 'Live') {
            chrome.test.succeed();
          }
        });

    const liveButton = rootNode.find({attributes: {name: 'Live'}});
    liveButton.doDefault();
  },
];

setUpAndRunTabsTests(allTests, 'tree_change.html');
