// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_tree/cr_tree.js';
import 'chrome://resources/cr_elements/cr_tree/cr_tree_item.js';

import type {CrTreeItemElement} from 'chrome://resources/cr_elements/cr_tree/cr_tree_item.js';
import {MAY_HAVE_CHILDREN_ATTR, SELECTED_ATTR} from 'chrome://resources/cr_elements/cr_tree/cr_tree_item.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise} from 'chrome://webui-test/test_util.js';

suite('CrTreeItem', function() {
  let item: CrTreeItemElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    item = document.createElement('cr-tree-item');
    document.body.appendChild(item);
  });

  test('InitialStateAndLabelSetters', function() {
    assertTrue(item.id.startsWith('tree-item-autogen-id-'));
    assertEquals('', item.label);
    assertEquals('', item.labelElement.textContent);
    assertEquals('', item.getRequiredElement('#extra-aria-label').textContent);
    assertFalse(item.hasAttribute(SELECTED_ATTR));
    assertEquals('false', item.rowElement.ariaSelected);
    assertEquals(0, item.depth);
    assertNull(item.selectedItem);
    assertNull(item.tree);
    assertNull(item.parentItem);

    // Updating labels after connecting updates DOM text content.
    item.label = 'Updated Label';
    item.setExtraAriaLabel('Updated extra');
    assertEquals('Updated Label', item.label);
    assertEquals('Updated Label', item.labelElement.textContent);
    assertEquals(
        'Updated extra',
        item.getRequiredElement('#extra-aria-label').textContent);

    // connectedCallback() re-applies internal label fields to the shadow DOM;
    // verify values set before connecting are preserved on append.
    const newItem = document.createElement('cr-tree-item');
    newItem.label = 'Initial Label';
    newItem.setExtraAriaLabel('Extra info');
    document.body.appendChild(newItem);
    assertEquals('Initial Label', newItem.label);
    assertEquals('Initial Label', newItem.labelElement.textContent);
    assertEquals(
        'Extra info',
        newItem.getRequiredElement('#extra-aria-label').textContent);
  });

  test('ForceHoverStyle', function() {
    assertFalse(item.hasAttribute('force-hover-style'));

    item.forceHoverStyle(true);
    assertTrue(item.hasAttribute('force-hover-style'));

    item.forceHoverStyle(false);
    assertFalse(item.hasAttribute('force-hover-style'));
  });

  test('DepthChildHierarchyAndIconVisibility', function() {
    const childA = document.createElement('cr-tree-item');
    const childB = document.createElement('cr-tree-item');
    const childC = document.createElement('cr-tree-item');
    const grandChild = document.createElement('cr-tree-item');

    item.depth = 1;
    assertEquals(1, item.depth);
    assertEquals('1', item.rowElement.ariaLevel);
    assertEquals('0px', item.rowElement.style.paddingInlineStart);

    item.add(childA);
    item.addAt(childB, 0);
    item.addAt(childC, 1);
    childA.add(grandChild);

    assertTrue(item.hasChildren);
    assertTrue(item.hasAttribute('has-children'));
    assertTrue(item.hasAttribute(MAY_HAVE_CHILDREN_ATTR));
    assertEquals(3, item.items.length);
    assertEquals(childB, item.items[0]);
    assertEquals(childC, item.items[1]);
    assertEquals(childA, item.items[2]);

    assertEquals(2, childA.depth);
    assertEquals('2', childA.rowElement.ariaLevel);
    assertEquals('20px', childA.rowElement.style.paddingInlineStart);
    assertEquals(item, childA.parentItem);

    assertEquals(3, grandChild.depth);
    assertEquals('3', grandChild.rowElement.ariaLevel);
    assertEquals('40px', grandChild.rowElement.style.paddingInlineStart);

    // Changing parent depth propagates recursively to descendants.
    item.depth = 2;
    assertEquals('20px', item.rowElement.style.paddingInlineStart);
    assertEquals(3, childA.depth);
    assertEquals('40px', childA.rowElement.style.paddingInlineStart);
    assertEquals(4, grandChild.depth);
    assertEquals('60px', grandChild.rowElement.style.paddingInlineStart);

    // icon-visibility propagates to existing and newly added children.
    item.setAttribute('icon-visibility', 'hidden');
    assertEquals('hidden', childA.getAttribute('icon-visibility'));
    assertEquals('hidden', grandChild.getAttribute('icon-visibility'));

    const childD = document.createElement('cr-tree-item');
    item.add(childD);
    assertEquals('hidden', childD.getAttribute('icon-visibility'));
  });

  test('ExpandCollapseAndEvents', async function() {
    // Without may-have-children, expanding does not set aria-expanded or fire
    // cr-tree-item-expand.
    let expandEvents = 0;
    item.addEventListener('cr-tree-item-expand', () => {
      expandEvents++;
    });
    item.expanded = true;
    assertEquals(0, expandEvents);
    assertNull(item.rowElement.ariaExpanded);

    let whenCollapse =
        eventToPromise<CustomEvent<boolean>>('cr-tree-item-collapse', item);
    item.expanded = false;
    let collapseEvent = await whenCollapse;
    assertTrue(collapseEvent.detail);
    assertNull(item.rowElement.ariaExpanded);

    // With children enabled, expand and collapse update aria-expanded and fire
    // events.
    item.setHasChildren(true);
    assertTrue(item.hasAttribute(MAY_HAVE_CHILDREN_ATTR));

    const whenExpand =
        eventToPromise<CustomEvent<boolean>>('cr-tree-item-expand', item);
    item.expanded = true;
    const expandEvent = await whenExpand;
    assertTrue(expandEvent.detail);
    assertTrue(item.expanded);
    assertEquals('true', item.rowElement.ariaExpanded);

    whenCollapse =
        eventToPromise<CustomEvent<boolean>>('cr-tree-item-collapse', item);
    item.expanded = false;
    collapseEvent = await whenCollapse;
    assertTrue(collapseEvent.detail);
    assertFalse(item.expanded);
    assertEquals('false', item.rowElement.ariaExpanded);
  });

  test('SelectedStateRevealAndTreeSync', function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const tree = document.createElement('cr-tree');
    document.body.appendChild(tree);

    const parent = document.createElement('cr-tree-item');
    const child = document.createElement('cr-tree-item');
    const grandChild = document.createElement('cr-tree-item');
    child.add(grandChild);
    parent.add(child);
    tree.add(parent);

    assertFalse(parent.expanded);
    assertFalse(child.expanded);
    assertNull(tree.selectedItem);

    // Selecting grandchild reveals (expands) all ancestors and syncs the tree.
    grandChild.toggleAttribute(SELECTED_ATTR, true);
    assertEquals(tree, grandChild.tree);
    assertEquals(grandChild, tree.selectedItem);
    assertEquals(0, grandChild.rowElement.tabIndex);
    assertEquals('true', grandChild.rowElement.ariaSelected);
    assertTrue(parent.expanded);
    assertTrue(child.expanded);

    // Collapsing an ancestor of the selected item selects that ancestor.
    parent.expanded = false;
    assertTrue(parent.hasAttribute(SELECTED_ATTR));
    assertEquals(parent, tree.selectedItem);
    assertEquals(0, parent.rowElement.tabIndex);
    assertEquals('true', parent.rowElement.ariaSelected);

    // Deselecting clears tree.selectedItem and resets row ARIA/tabIndex.
    parent.toggleAttribute(SELECTED_ATTR, false);
    assertNull(tree.selectedItem);
    assertEquals(-1, parent.rowElement.tabIndex);
    assertEquals('false', parent.rowElement.ariaSelected);
  });

  test('RemoveTreeItemSelectsParentAndUpdatesHasChildren', function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const tree = document.createElement('cr-tree');
    document.body.appendChild(tree);

    const parent = document.createElement('cr-tree-item');
    const child = document.createElement('cr-tree-item');
    parent.add(child);
    tree.add(parent);

    child.toggleAttribute(SELECTED_ATTR, true);
    assertEquals(child, tree.selectedItem);
    assertTrue(parent.hasChildren);

    parent.removeTreeItem(child);
    assertEquals(parent, tree.selectedItem);
    assertTrue(parent.hasAttribute(SELECTED_ATTR));
    assertFalse(parent.hasChildren);
    assertFalse(parent.hasAttribute('has-children'));
  });

  test('MouseInteractions', function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const wrapper = document.createElement('div');
    document.body.appendChild(wrapper);
    item = document.createElement('cr-tree-item');
    wrapper.appendChild(item);

    item.setHasChildren(true);
    let wrapperClickCount = 0;
    wrapper.addEventListener('click', () => {
      wrapperClickCount++;
    });

    // Left mousedown does not select; click selects and stops propagation.
    assertFalse(item.hasAttribute(SELECTED_ATTR));
    item.dispatchEvent(new MouseEvent('mousedown', {button: 0, bubbles: true}));
    assertFalse(item.hasAttribute(SELECTED_ATTR));

    item.click();
    assertTrue(item.hasAttribute(SELECTED_ATTR));
    assertEquals(0, wrapperClickCount);

    // Right mousedown selects the item.
    item.toggleAttribute(SELECTED_ATTR, false);
    item.dispatchEvent(new MouseEvent('mousedown', {button: 2, bubbles: true}));
    assertTrue(item.hasAttribute(SELECTED_ATTR));

    // Double-click toggles expanded.
    assertFalse(item.expanded);
    item.dispatchEvent(new MouseEvent('dblclick', {bubbles: true}));
    assertTrue(item.expanded);
    item.dispatchEvent(new MouseEvent('dblclick', {bubbles: true}));
    assertFalse(item.expanded);

    // Clicking expand icon toggles expanded without selecting the item.
    item.toggleAttribute(SELECTED_ATTR, false);
    const expandIcon = item.getRequiredElement('.expand-icon');
    expandIcon.click();
    assertTrue(item.expanded);
    assertFalse(item.hasAttribute(SELECTED_ATTR));

    // Left mousedown on expand icon does not toggle; right mousedown toggles.
    expandIcon.dispatchEvent(
        new MouseEvent('mousedown', {button: 0, bubbles: true}));
    assertTrue(item.expanded);

    expandIcon.dispatchEvent(
        new MouseEvent('mousedown', {button: 2, bubbles: true}));
    assertFalse(item.expanded);
  });
});
