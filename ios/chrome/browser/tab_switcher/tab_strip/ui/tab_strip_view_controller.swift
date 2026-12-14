// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import UIKit
import ios_chrome_browser_shared_ui_util_util_swift
import ios_chrome_browser_tab_switcher_tab_strip_ui_swift_constants

/// View Controller displaying the TabStrip.
@MainActor
@objcMembers
class TabStripViewController: UIViewController, TabStripConsumer, TabStripNewTabButtonDelegate,
  @MainActor TabStripGroupCellDelegate, @MainActor TabStripTabCellDelegate
{

  // The enum used by the data source to manage the sections.
  enum Section: Int {
    case tabs
  }

  private let layout: TabStripLayout
  // The CollectionView used to display the items.
  private let collectionView: UICollectionView
  // The DataSource for this collection view.
  private lazy var dataSource = createDataSource(
    tabCellRegistration: tabCellRegistration, groupCellRegistration: groupCellRegistration)
  private lazy var tabCellRegistration = createTabCellRegistration()
  private lazy var groupCellRegistration = createGroupCellRegistration()

  // Associates data to `dataSource` items, to reconfigure cells.
  private let itemData = NSMutableDictionary()

  // The New tab button.
  private let newTabButton: TabStripNewTabButton = TabStripNewTabButton()

  // Static decoration views that border the collection view. They are
  // visible when the selected cell reaches an edge of the collection view and
  // if the collection view can be scrolled.
  private let leadingStaticSeparator = TabStripDecorationView()
  private let trailingStaticSeparator = TabStripDecorationView()

  // Latest dragged item. This property is set when the item
  // is long pressed which does not always result in a drag action.
  private var draggedItemIdentifier: TabStripItemIdentifier?

  // The item currently selected in the tab strip.
  // The collection view appears to sometimes forget what item is selected,
  // so it is better to store this information here rather than directly using
  // `collectionView.selectItem:` and `collectionView.deselectItem:`.
  // `self.ensureSelectedItemIsSelected()` is used to ensure the value of
  // `collectionView.indexPathsForSelectedItems` remains consistent with `selectedItem`.
  private var selectedItem: TabSwitcherItem? {
    didSet { self.ensureSelectedItemIsSelected() }
  }

  /// Minimum horizontal delta (in points) required to treat a scroll offset or
  /// viewport width change as meaningful.
  private static let minScrollOffsetDelta: CGFloat = 0.5

  /// Non-nil when a scroll to `selectedItem` is pending; the value indicates
  /// whether that scroll should animate.
  private var pendingScrollAnimated: Bool?

  /// Last `collectionView.bounds.width` observed when the strip was visible,
  /// non-empty, and settled (no active transition coordinator).
  private var lastLaidOutWidth: CGFloat = 0

  /// `true` while a diffable data source snapshot update is being applied.
  private var isApplyingSnapshot: Bool = false

  /// `true` if a pending scroll was suppressed during a snapshot update and
  /// needs a follow-up layout pass once the outermost update completes.
  private var needsLayoutAfterSnapshot: Bool = false

  /// The active transition coordinator (from `transitionCoordinator` or
  /// `viewWillTransition(to:with:)`) currently being observed for a
  /// post-transition layout pass, preventing duplicate completion handlers and
  /// auto-clearing if a transition ends or is superseded.
  private weak var observedTransitionCoordinator: UIViewControllerTransitionCoordinator?

  /// `true` while a programmatic animated `setContentOffset(_:animated:)` is in
  /// flight.
  private var isProgrammaticallyScrolling: Bool = false

  /// The currently active transition coordinator, preferring UIKit's
  /// `transitionCoordinator` and falling back to one passed to
  /// `viewWillTransition(to:with:)`.
  private var activeTransitionCoordinator: UIViewControllerTransitionCoordinator? {
    transitionCoordinator ?? observedTransitionCoordinator
  }

  /// `true` when the strip view is loaded, visible in a window, and laid out
  /// with non-empty collection view bounds.
  private var isStripVisibleAndSized: Bool {
    isViewLoaded && !view.isHidden && view.window != nil && !collectionView.bounds.isEmpty
  }

  /// `true` if the dragged tab moved to a new index.
  private var dragEndAtNewIndex: Bool = false

  /// `true` if a drop animation is in progress.
  private var dropAnimationInProgress: Bool = false

  /// Counter for the number of items currently being closed.
  private var closingItemCount: Int = 0

  /// `true` if the user is in incognito.
  public var isIncognito: Bool = false

  /// A dictionary that maps each tab item identifier to its index,
  /// either in the set of ungrouped tabs or in its group.
  private var tabIndices: [TabStripItemIdentifier: Int] = [:]
  /// A dictionary that maps each group item identifier to the number of tabs it contains.
  private var numberOfTabsPerGroup: [TabStripItemIdentifier: Int] = [:]
  /// The number of tabs that are not part of any group.
  private var numberOfUngroupedTabs = 0

  /// Handles model updates.
  public weak var mutator: TabStripMutator?
  /// Handles drag and drop interactions.
  public weak var dragDropHandler: TabCollectionDragDropHandler?
  /// Provides context menu for tab strip items.
  public weak var contextMenuProvider: TabStripContextMenuProvider?
  /// Handles snapshots and favicons fetches.
  public weak var snapshotAndfaviconDataSource: TabSwitcherItemSnapShotAndFaviconDataSource?
  /// Data source for fetching `TabStripTabGroupCell` properties.
  public weak var tabGroupCellDataSource: TabStripTabGroupCellDataSource?
  /// Handler for tab group confirmation commands.
  public weak var tabGroupConfirmationHandler: TabGroupConfirmationCommands?

  /// Group cell of the closed tab. Nil if the tab is not from a group.
  public weak var closedTabGroupView: TabStripGroupCell?

  // Leading constraint for the collectionView,
  public var collectionViewLeadingConstraint: NSLayoutConstraint?

  /// Trailing constraints of the collection view and the new tab button, which
  /// keep them out of the trailing safe area.
  private var collectionViewTrailingConstraint: NSLayoutConstraint?
  private var newTabButtonTrailingConstraint: NSLayoutConstraint?

  init() {
    layout = TabStripLayout()
    collectionView = UICollectionView(frame: .zero, collectionViewLayout: layout)
    super.init(nibName: nil, bundle: nil)

    layout.dataSource = dataSource
    layout.leadingStaticSeparator = leadingStaticSeparator
    layout.trailingStaticSeparator = trailingStaticSeparator
    layout.newTabButton = newTabButton

    collectionView.delegate = self
    collectionView.dragDelegate = self
    collectionView.dropDelegate = self
    collectionView.showsHorizontalScrollIndicator = false
    collectionView.allowsMultipleSelection = false
  }

  required init?(coder: NSCoder) {
    fatalError("init(coder:) is not supported")
  }

  override func viewDidLoad() {
    super.viewDidLoad()
    view.backgroundColor = TabStripHelper.backgroundColor

    // Don't clip to bound the collection view to allow the shadow of the long press to be displayed fully.
    // The placeholders will ensure that the cells aren't displayed out of the bounds.
    collectionView.clipsToBounds = false
    collectionView.translatesAutoresizingMaskIntoConstraints = false
    collectionView.backgroundColor = .clear
    // The strip keeps its content clear of the horizontal safe area itself,
    // and a horizontal strip never wants UIKit's automatic insets, e.g. from
    // the top safe area when it sits in the status band on iPhone Duo.
    collectionView.contentInsetAdjustmentBehavior = .never
    view.addSubview(collectionView)

    // TODO(crbug.com/507248945): This is a temporary fix for an iPadOS 26 bug where
    // tapping on the tab strip triggers the status bar "scroll to top" gesture on the underlying web view.
    // Adding a passive gesture to the tab strip claims touches on empty space, preventing the iPadOS 26
    // status bar gesture from intercepting them.
    let recognizer = UITapGestureRecognizer(target: self, action: #selector(tabStripTapped))
    recognizer.cancelsTouchesInView = false
    collectionView.addGestureRecognizer(recognizer)

    let trailingPlaceholder = UIView()
    trailingPlaceholder.translatesAutoresizingMaskIntoConstraints = false
    trailingPlaceholder.backgroundColor = view.backgroundColor
    // Add the placeholder above the collection view but below the other elements.
    view.insertSubview(trailingPlaceholder, aboveSubview: collectionView)

    // Covers the collection view's leading inset, i.e. the leading safe area
    // (e.g. under the status bar in RTL or a 180-degree rotation on iPhone Duo
    // unfolded) and corner adaptation, where cells scrolled past the leading
    // edge would otherwise show. Empty without a leading inset.
    let leadingPlaceholder = UIView()
    leadingPlaceholder.translatesAutoresizingMaskIntoConstraints = false
    leadingPlaceholder.backgroundColor = view.backgroundColor
    view.insertSubview(leadingPlaceholder, aboveSubview: collectionView)

    // Mirror the layer.
    trailingStaticSeparator.transform = CGAffineTransformMakeScale(-1, 1)
    view.addSubview(leadingStaticSeparator)
    view.addSubview(trailingStaticSeparator)

    newTabButton.delegate = self
    newTabButton.isIncognito = isIncognito
    view.addSubview(newTabButton)

    collectionViewLeadingConstraint = collectionView.leadingAnchor.constraint(
      equalTo: view.leadingAnchor)
    collectionViewLeadingConstraint?.isActive = true

    let collectionViewTrailingConstraint = collectionView.trailingAnchor.constraint(
      equalTo: view.trailingAnchor, constant: -TabStripConstants.NewTabButton.width)
    self.collectionViewTrailingConstraint = collectionViewTrailingConstraint
    let newTabButtonTrailingConstraint = newTabButton.trailingAnchor.constraint(
      lessThanOrEqualTo: view.trailingAnchor)
    self.newTabButtonTrailingConstraint = newTabButtonTrailingConstraint

    NSLayoutConstraint.activate(
      [
        /// `trailingPlaceholder` constraints.
        trailingPlaceholder.leadingAnchor.constraint(equalTo: collectionView.trailingAnchor),
        trailingPlaceholder.trailingAnchor.constraint(equalTo: view.trailingAnchor),
        trailingPlaceholder.topAnchor.constraint(equalTo: view.topAnchor),
        trailingPlaceholder.bottomAnchor.constraint(equalTo: view.bottomAnchor),

        /// `leadingPlaceholder` constraints.
        leadingPlaceholder.leadingAnchor.constraint(equalTo: view.leadingAnchor),
        leadingPlaceholder.trailingAnchor.constraint(equalTo: collectionView.leadingAnchor),
        leadingPlaceholder.topAnchor.constraint(equalTo: view.topAnchor),
        leadingPlaceholder.bottomAnchor.constraint(equalTo: view.bottomAnchor),

        /// `collectionView` constraints.
        collectionViewTrailingConstraint,
        collectionView.topAnchor.constraint(
          equalTo: view.topAnchor),
        collectionView.bottomAnchor.constraint(equalTo: view.bottomAnchor),

        /// `newTabButton` constraints.
        newTabButton.leadingAnchor.constraint(
          greaterThanOrEqualTo: collectionView.leadingAnchor),
        newTabButtonTrailingConstraint,
        newTabButton.bottomAnchor.constraint(equalTo: view.bottomAnchor),
        newTabButton.topAnchor.constraint(equalTo: view.topAnchor),
        newTabButton.widthAnchor.constraint(equalToConstant: TabStripConstants.NewTabButton.width),

        /// `leadingStaticSeparator` constraints.
        leadingStaticSeparator.leadingAnchor.constraint(equalTo: collectionView.leadingAnchor),
        leadingStaticSeparator.centerYAnchor.constraint(
          equalTo: collectionView.centerYAnchor),
        /// `trailingStaticSeparator` constraints.
        trailingStaticSeparator.trailingAnchor.constraint(equalTo: collectionView.trailingAnchor),
        trailingStaticSeparator.centerYAnchor.constraint(
          equalTo: collectionView.centerYAnchor),
      ])

    let sizeTraits: [UITrait] = [UITraitVerticalSizeClass.self, UITraitHorizontalSizeClass.self]
    registerForTraitChanges(sizeTraits, action: #selector(handleSizeClassChange))
  }

  override func viewWillTransition(
    to size: CGSize, with coordinator: UIViewControllerTransitionCoordinator
  ) {
    // Dismisses the confirmation dialog for tab group if it's displayed.
    tabGroupConfirmationHandler?.dismissTabGroupConfirmation()
    closedTabGroupView = nil

    super.viewWillTransition(to: size, with: coordinator)

    observeTransitionCoordinator(coordinator)
  }

  override func viewWillAppear(_ animated: Bool) {
    super.viewWillAppear(animated)
    // In case the device orientation or container width was updated while the
    // tab strip was not visible, recalculate the item size before selecting.
    layout.needsSizeUpdate = true
    self.ensureSelectedItemIsSelected()
    if pendingScrollAnimated != nil || hasViewportWidthChanged(collectionView.bounds.width) {
      view.setNeedsLayout()
    }
    NotificationCenter.default.addObserver(
      self, selector: #selector(voiceOverChanged),
      name: UIAccessibility.voiceOverStatusDidChangeNotification, object: nil)
  }

  override func viewDidDisappear(_ animated: Bool) {
    super.viewDidDisappear(animated)
    // Disappearing aborts any in-flight programmatic animated scroll before it
    // reaches its target, so re-arm (or downgrade a pending animated scroll to)
    // a non-animated snap for the next appearance.
    if (isProgrammaticallyScrolling && selectedItem != nil) || pendingScrollAnimated == true {
      pendingScrollAnimated = false
    }
    isProgrammaticallyScrolling = false
    NotificationCenter.default.removeObserver(
      self, name: UIAccessibility.voiceOverStatusDidChangeNotification, object: nil)
  }

  override func viewSafeAreaInsetsDidChange() {
    super.viewSafeAreaInsetsDidChange()
    // E.g. on iPhone Duo unfolded, where the status bar covers part of the tab
    // strip.
    guard updateHorizontalInsets() else { return }
    // The tab cell size depends on the collection view width, which the next
    // layout pass updates.
    layout.needsSizeUpdate = true
    layout.invalidateLayout()
  }

  override func viewWillLayoutSubviews() {
    super.viewWillLayoutSubviews()
    updateHorizontalInsets()
  }

  /// Keeps the collection view and the new tab button out of the horizontal
  /// safe area, and of the horizontal corner adaptation at the leading edge.
  /// Returns whether the collection view's insets changed.
  @discardableResult
  private func updateHorizontalInsets() -> Bool {
    let safeAreaInsets = view.safeAreaInsets
    let rightToLeft = view.effectiveUserInterfaceLayoutDirection == .rightToLeft
    let safeAreaLeading = rightToLeft ? safeAreaInsets.right : safeAreaInsets.left
    let safeAreaTrailing = rightToLeft ? safeAreaInsets.left : safeAreaInsets.right
    var leadingInset = safeAreaLeading
    if #available(iOS 26, *) {
      #if swift(>=6.2)
        // On iOS 26, the safe area layout guide doesn't automatically adjust
        // for the control setting island's dimensions. The region includes the
        // safe area.
        let safeAreaRegion = UIView.LayoutRegion.safeArea(cornerAdaptation: .horizontal)
        leadingInset = view.directionalEdgeInsets(for: safeAreaRegion).leading
      #endif
    }
    let trailingInset = TabStripConstants.NewTabButton.width + safeAreaTrailing
    let changed =
      collectionViewLeadingConstraint?.constant != leadingInset
      || collectionViewTrailingConstraint?.constant != -trailingInset
    collectionViewLeadingConstraint?.constant = leadingInset
    collectionViewTrailingConstraint?.constant = -trailingInset
    newTabButtonTrailingConstraint?.constant = -safeAreaTrailing
    return changed
  }

  override func viewDidLayoutSubviews() {
    super.viewDidLayoutSubviews()
    if isStripVisibleAndSized {
      let currentWidth = collectionView.bounds.width
      let widthChanged = hasViewportWidthChanged(currentWidth)
      if let coordinator = activeTransitionCoordinator {
        if lastLaidOutWidth == 0 || widthChanged {
          observeTransitionCoordinator(coordinator)
        }
      } else {
        // Stamp `lastLaidOutWidth` before scrolling so synchronous re-entry
        // from `collectionViewContentSize` does not re-trigger a width change.
        lastLaidOutWidth = currentWidth
        if widthChanged {
          layout.needsSizeUpdate = true
          layout.invalidateLayout()
          if selectedItem != nil {
            pendingScrollAnimated = false
          }
        }
      }
    }
    scrollToSelectedItemIfNeeded()
  }

  // MARK: - TabStripConsumer

  func populate(
    items itemIdentifiers: [TabStripItemIdentifier]?, selectedItem: TabSwitcherItem?,
    itemData: [TabStripItemIdentifier: TabStripItemData],
    itemParents: [TabStripItemIdentifier: TabGroupItem]
  ) {
    guard let itemIdentifiers = itemIdentifiers else {
      return
    }
    var snapshot = NSDiffableDataSourceSectionSnapshot<TabStripItemIdentifier>()
    for itemIdentifier in itemIdentifiers {
      switch itemIdentifier.item {
      case .group(let tabGroupItem):
        snapshot.append([itemIdentifier])
        if !tabGroupItem.collapsed {
          snapshot.expand([itemIdentifier])
        }
      case .tab(_):
        snapshot.append([itemIdentifier], to: TabStripItemIdentifier(itemParents[itemIdentifier]))
      }
    }
    self.itemData.setDictionary(itemData)

    let wasEmpty = dataSource.snapshot(for: .tabs).items.isEmpty
    let previousItemIdentifier = TabStripItemIdentifier(self.selectedItem)
    let selectedItemIdentifier = TabStripItemIdentifier(selectedItem)
    let previousSelectedIndexPath =
      previousItemIdentifier.flatMap { dataSource.indexPath(for: $0) }

    performSnapshotUpdate {
      // To make the animation smoother, try to select the item if it's already
      // present in the collection view.
      self.selectedItem = selectedItem
      reconfigureItems(itemIdentifiers)
      applySnapshot(
        dataSource: dataSource, snapshot: snapshot,
        animatingDifferences: !UIAccessibility.isReduceMotionEnabled,
        numberOfVisibleItemsChanged: true)
    }

    let currentSelectedIndexPath = selectedItemIdentifier.flatMap { dataSource.indexPath(for: $0) }
    if wasEmpty || previousItemIdentifier != selectedItemIdentifier
      || previousSelectedIndexPath != currentSelectedIndexPath || pendingScrollAnimated != nil
    {
      scrollToSelectedItemIfNeeded(animated: false)
    }
  }

  func selectItem(_ item: TabSwitcherItem?) {
    self.selectedItem = item
    if item != nil {
      scrollToSelectedItemIfNeeded(animated: true)
    } else {
      pendingScrollAnimated = nil
    }
  }

  func reconfigureItems(_ items: [TabStripItemIdentifier]) {
    performSnapshotUpdate {
      var snapshot = dataSource.snapshot()
      let itemsInSnapshot = Set(snapshot.itemIdentifiers)
      let itemsToReconfigure = Set(items).intersection(itemsInSnapshot)
      snapshot.reconfigureItems(Array(itemsToReconfigure))
      dataSource.apply(snapshot)
    }
  }

  func moveItem(
    _ itemToMoveIdentifier: TabStripItemIdentifier,
    beforeItem destinationItemIdentifier: TabStripItemIdentifier?
  ) {
    var snapshot = dataSource.snapshot(for: .tabs)
    let itemIsExpanded = snapshot.isExpanded(itemToMoveIdentifier)
    let childItems = snapshot.snapshot(of: itemToMoveIdentifier).items
    snapshot.delete([itemToMoveIdentifier])
    if let destinationItemIdentifier = destinationItemIdentifier {
      snapshot.insert([itemToMoveIdentifier], before: destinationItemIdentifier)
    } else {
      snapshot.append([itemToMoveIdentifier])
    }
    if itemIsExpanded {
      snapshot.expand([itemToMoveIdentifier])
    }
    if !childItems.isEmpty {
      snapshot.append(childItems, to: itemToMoveIdentifier)
    }
    applySnapshot(
      dataSource: dataSource, snapshot: snapshot, animatingDifferences: true)
    layout.invalidateLayout()
    scrollToSelectedItemIfMoved(itemToMoveIdentifier, childItems: childItems)
  }

  func moveItem(
    _ itemToMoveIdentifier: TabStripItemIdentifier,
    afterItem destinationItemIdentifier: TabStripItemIdentifier?
  ) {
    var snapshot = dataSource.snapshot(for: .tabs)
    let itemIsExpanded = snapshot.isExpanded(itemToMoveIdentifier)
    let childItems = snapshot.snapshot(of: itemToMoveIdentifier).items
    snapshot.delete([itemToMoveIdentifier])
    if let destinationItemIdentifier = destinationItemIdentifier {
      snapshot.insert([itemToMoveIdentifier], after: destinationItemIdentifier)
    } else if let firstItemIdentifier = snapshot.items.first {
      snapshot.insert([itemToMoveIdentifier], before: firstItemIdentifier)
    } else {
      snapshot.append([itemToMoveIdentifier])
    }
    if itemIsExpanded {
      snapshot.expand([itemToMoveIdentifier])
    }
    if !childItems.isEmpty {
      snapshot.append(childItems, to: itemToMoveIdentifier)
    }
    applySnapshot(
      dataSource: dataSource, snapshot: snapshot, animatingDifferences: true)
    layout.invalidateLayout()
    scrollToSelectedItemIfMoved(itemToMoveIdentifier, childItems: childItems)
  }

  func moveItem(
    _ itemToMoveIdentifier: TabStripItemIdentifier, insideGroup parentItem: TabGroupItem
  ) {
    var snapshot = dataSource.snapshot(for: .tabs)
    snapshot.delete([itemToMoveIdentifier])
    snapshot.append([itemToMoveIdentifier], to: TabStripItemIdentifier(parentItem))
    applySnapshot(
      dataSource: dataSource, snapshot: snapshot, animatingDifferences: true)
    layout.invalidateLayout()
    scrollToSelectedItemIfMoved(itemToMoveIdentifier)
  }

  func insertItems(
    _ itemIdentifiers: [TabStripItemIdentifier],
    beforeItem destinationItemIdentifier: TabStripItemIdentifier?
  ) {
    var snapshot = dataSource.snapshot(for: .tabs)
    if let destinationItemIdentifier = destinationItemIdentifier {
      snapshot.insert(itemIdentifiers, before: destinationItemIdentifier)
    } else {
      snapshot.append(itemIdentifiers)
    }
    snapshot.expand(itemIdentifiers.lazy.filter { $0.itemType == .group })
    insertItemsUsingSnapshot(snapshot)
  }

  func insertItems(
    _ itemIdentifiers: [TabStripItemIdentifier],
    afterItem destinationItemIdentifier: TabStripItemIdentifier?
  ) {
    var snapshot = dataSource.snapshot(for: .tabs)
    if let destinationItemIdentifier = destinationItemIdentifier {
      snapshot.insert(itemIdentifiers, after: destinationItemIdentifier)
    } else if let firstItemIdentifier = snapshot.items.first {
      snapshot.insert(itemIdentifiers, before: firstItemIdentifier)
    } else {
      snapshot.append(itemIdentifiers)
    }
    snapshot.expand(itemIdentifiers.lazy.filter { $0.itemType == .group })
    insertItemsUsingSnapshot(snapshot)
  }

  func insertItems(
    _ itemIdentifiers: [TabStripItemIdentifier],
    insideGroup parentItem: TabGroupItem
  ) {
    var snapshot = dataSource.snapshot(for: .tabs)
    snapshot.append(itemIdentifiers, to: TabStripItemIdentifier(parentItem))
    insertItemsUsingSnapshot(snapshot)
  }

  func removeItems(_ items: [TabStripItemIdentifier]?) {
    guard let items = items else { return }

    var snapshot = dataSource.snapshot(for: .tabs)
    snapshot.delete(items)
    itemData.removeObjects(forKeys: items)

    // Clip the collection view to bounds during the animation to avoid the
    // deleted cell to be visible above the toolbar.
    closingItemCount += 1
    collectionView.clipsToBounds = true

    // Use a CATransaction to handle the completion of the animation.
    // The `applySnapshot` completion block is called before the visual
    // animation is fully finished, leading to premature unclipping.
    CATransaction.begin()
    CATransaction.setCompletionBlock { [weak self] in
      guard let self = self else { return }
      self.closingItemCount = max(0, self.closingItemCount - 1)
      if self.closingItemCount == 0 {
        self.collectionView.clipsToBounds = false
      }
    }

    applySnapshot(
      dataSource: dataSource, snapshot: snapshot,
      animatingDifferences: !UIAccessibility.isReduceMotionEnabled,
      numberOfVisibleItemsChanged: true)

    CATransaction.commit()
  }

  func replaceItem(_ oldItem: TabSwitcherItem?, withItem newItem: TabSwitcherItem?) {
    guard let oldItem = TabStripItemIdentifier.tabIdentifier(oldItem),
      let newItem = TabStripItemIdentifier.tabIdentifier(newItem)
    else {
      return
    }

    var snapshot = dataSource.snapshot(for: .tabs)
    snapshot.insert([newItem], before: oldItem)
    snapshot.delete([oldItem])
    itemData.removeObject(forKey: oldItem)
    applySnapshot(dataSource: dataSource, snapshot: snapshot)
  }

  func updateItemData(
    _ updatedItemData: [TabStripItemIdentifier: TabStripItemData], reconfigureItems: Bool = false
  ) {
    itemData.addEntries(from: updatedItemData)
    if reconfigureItems {
      self.reconfigureItems(Array(updatedItemData.keys))
    }
  }

  func collapseGroup(_ group: TabGroupItem) {
    var snapshot = dataSource.snapshot(for: .tabs)
    snapshot.collapse([TabStripItemIdentifier(group)])
    layout.prepareForItemsCollapsing()
    applySnapshot(
      dataSource: dataSource, snapshot: snapshot, animatingDifferences: true,
      numberOfVisibleItemsChanged: true)
    layout.finalizeItemsCollapsing()
  }

  func expandGroup(_ group: TabGroupItem) {
    var snapshot = dataSource.snapshot(for: .tabs)
    snapshot.expand([TabStripItemIdentifier(group)])
    layout.prepareForItemsExpanding()
    applySnapshot(
      dataSource: dataSource, snapshot: snapshot, animatingDifferences: true,
      numberOfVisibleItemsChanged: true)
    layout.finalizeItemsExpanding()
    scrollToSelectedItemIfNeeded()
  }

  // MARK: - Public
  // MARK: - TabStripGroupCellDelegate

  func collapseOrExpandTapped(for cell: TabStripGroupCell?) {
    guard let cell = cell,
      let indexPath = collectionView.indexPath(for: cell)
    else { return }
    collapseOrExpandGroup(at: indexPath)
  }

  // MARK: - TabStripTabCellDelegate

  func closeButtonTapped(for cell: TabStripTabCell?) {
    closedTabGroupView = nil
    guard let cell = cell,
      let indexPath = collectionView.indexPath(for: cell),
      let itemIdentifier = dataSource.itemIdentifier(for: indexPath),
      let item = itemIdentifier.tabSwitcherItem
    else {
      return
    }
    let snapshot = dataSource.snapshot(for: .tabs)
    if let groupIdentifier = snapshot.parent(of: itemIdentifier),
      let groupIndexPath = dataSource.indexPath(for: groupIdentifier)
    {
      closedTabGroupView = collectionView.cellForItem(at: groupIndexPath) as? TabStripGroupCell
    }
    mutator?.close(item)
  }

  // MARK: - UIScrollViewDelegate

  func scrollViewWillBeginDragging(_ scrollView: UIScrollView) {
    pendingScrollAnimated = nil
    isProgrammaticallyScrolling = false
  }

  func scrollViewDidEndScrollingAnimation(_ scrollView: UIScrollView) {
    isProgrammaticallyScrolling = false
  }

  func scrollViewDidEndDragging(
    _ scrollView: UIScrollView,
    willDecelerate decelerate: Bool
  ) {
    UserMetricsUtils.recordAction("MobileTabStripScrollDidEnd")
  }

  // MARK: - Private

  /// Action for the passive gesture recognizer to claim touches on empty space.
  @objc private func tabStripTapped() {
    // This method is intentionally empty. Its purpose is to claim touches
    // for the app's gesture system and prevent the system status bar gesture
    // from intercepting them on empty space.
  }

  /// Collapses or expands the group at `indexPath`.
  func collapseOrExpandGroup(at indexPath: IndexPath) {
    guard let tabGroupItem = dataSource.itemIdentifier(for: indexPath)?.tabGroupItem else {
      return
    }
    if tabGroupItem.collapsed {
      mutator?.expandGroup(tabGroupItem)
    } else {
      mutator?.collapseGroup(tabGroupItem)
    }
  }

  /// Returns whether `width` represents a meaningful viewport width change from
  /// `lastLaidOutWidth`.
  private func hasViewportWidthChanged(_ width: CGFloat) -> Bool {
    return lastLaidOutWidth > 0 && width > 0
      && abs(width - lastLaidOutWidth) >= Self.minScrollOffsetDelta
  }

  /// Requests a layout pass if a scroll is pending and the view is loaded.
  private func setNeedsLayoutForPendingScrollIfNeeded() {
    if pendingScrollAnimated != nil && isViewLoaded {
      view.setNeedsLayout()
    }
  }

  /// Runs `updates` with snapshot re-entry suppression enabled, deferring any
  /// suppressed scroll layout pass until the outermost snapshot update exits.
  private func performSnapshotUpdate(_ updates: () -> Void) {
    let wasApplyingSnapshot = isApplyingSnapshot
    isApplyingSnapshot = true
    if !wasApplyingSnapshot {
      needsLayoutAfterSnapshot = false
    }
    defer {
      if !wasApplyingSnapshot {
        isApplyingSnapshot = false
        if needsLayoutAfterSnapshot {
          needsLayoutAfterSnapshot = false
          setNeedsLayoutForPendingScrollIfNeeded()
        }
      }
    }
    updates()
  }

  /// Observes `coordinator` so a post-transition layout pass recalculates item
  /// sizes and flushes any deferred scroll once the transition completes.
  private func observeTransitionCoordinator(
    _ coordinator: UIViewControllerTransitionCoordinator
  ) {
    guard observedTransitionCoordinator !== coordinator else { return }
    observedTransitionCoordinator = coordinator
    coordinator.animate(alongsideTransition: nil) { [weak self, weak coordinator] _ in
      guard let self else { return }
      if self.observedTransitionCoordinator === coordinator {
        self.observedTransitionCoordinator = nil
      }
      // Recalculate tab cell sizes after the transition completes, when the
      // collection view has its final width.
      self.layout.needsSizeUpdate = true
      self.layout.invalidateLayout()
      if self.isViewLoaded {
        self.view.setNeedsLayout()
      }
    }
  }

  /// Scrolls to `selectedItem` if it matches `movedItem` or any item in
  /// `movedChildItems`.
  private func scrollToSelectedItemIfMoved(
    _ movedItem: TabStripItemIdentifier,
    childItems movedChildItems: [TabStripItemIdentifier] = []
  ) {
    guard let selectedIdentifier = TabStripItemIdentifier(selectedItem) else {
      return
    }
    if selectedIdentifier == movedItem || movedChildItems.contains(selectedIdentifier) {
      scrollToSelectedItemIfNeeded(animated: true)
    }
  }

  /// Applies `snapshot` to `dataSource` and updates the collection view layout.
  private func applySnapshot(
    dataSource: UICollectionViewDiffableDataSource<Section, TabStripItemIdentifier>,
    snapshot: NSDiffableDataSourceSectionSnapshot<TabStripItemIdentifier>,
    animatingDifferences: Bool = false,
    numberOfVisibleItemsChanged: Bool = false
  ) {
    performSnapshotUpdate {
      if numberOfVisibleItemsChanged {
        layout.needsSizeUpdate = true
      }
      dataSource.apply(snapshot, to: .tabs, animatingDifferences: animatingDifferences)
      if numberOfVisibleItemsChanged {
        // `prepare()` can run during `dataSource.apply` before `dataSource` and
        // the collection view reflect the updated snapshot and clear
        // `needsSizeUpdate` via `calculateTabCellSize()`. Re-arm it so the
        // post-apply layout pass recomputes cell widths for the new snapshot.
        layout.needsSizeUpdate = true
      }

      ensureSelectedItemIsSelected()
      updateVisibleCellIdentifiers()
      if UIAccessibility.isVoiceOverRunning {
        updateTabIndices()
        updateVisibleCellTabIndices()
      }
    }
  }

  /// Recomputes cell sizes on any size-class change, and schedules a scroll to
  /// `selectedItem` when entering Regular x Regular (matching
  /// `CanShowTabStrip()`), e.g. when an iPhone Duo is unfolded.
  @objc private func handleSizeClassChange() {
    layout.needsSizeUpdate = true
    layout.invalidateLayout()
    let traits = traitCollection
    if selectedItem != nil && traits.horizontalSizeClass == .regular
      && traits.verticalSizeClass == .regular
    {
      pendingScrollAnimated = false
      view.setNeedsLayout()
    }
  }

  /// Scrolls to reveal `selectedItem`, deferring until layout, visibility, and
  /// group expansion are ready.
  /// - Parameter animated: Pass `true` or `false` to schedule (or update) a
  ///   pending scroll with that animation preference; pass `nil` to only flush
  ///   an already-pending scroll without scheduling a new one.
  private func scrollToSelectedItemIfNeeded(animated: Bool? = nil) {
    if let animated { pendingScrollAnimated = animated }

    // Phase 0: Defer while a snapshot update is mid-apply.
    if isApplyingSnapshot {
      if pendingScrollAnimated != nil {
        needsLayoutAfterSnapshot = true
      }
      return
    }
    guard let requestedAnimated = pendingScrollAnimated else { return }

    // Phase 1: Drop when there is no active item or the user is actively
    // touching or dragging the strip, while letting programmatic scrolls (such
    // as tapping +, keyboard shortcuts, or rotation) override deceleration. On
    // iOS 26+, UIKit can keep `isDragging` true alongside `isDecelerating`
    // after the finger lifts (`isTracking == false`).
    let isDecelerating = collectionView.isDecelerating
    let isUserActivelyDragging =
      collectionView.isTracking || (collectionView.isDragging && !isDecelerating)
    if isUserActivelyDragging {
      isProgrammaticallyScrolling = false
    }
    guard let selectedItem, !isUserActivelyDragging else {
      pendingScrollAnimated = nil
      return
    }

    // Phase 2: Defer and downgrade to a non-animated snap while hidden,
    // detached, or zero-sized.
    guard isStripVisibleAndSized else {
      pendingScrollAnimated = false
      return
    }

    // Phase 3: Defer while preserving animation preference when the active item
    // is inside a collapsed group, a drag/drop session is active, or a view
    // controller transition is in flight.
    guard let indexPath = dataSource.indexPath(for: TabStripItemIdentifier(selectedItem)),
      !collectionView.hasActiveDrag, !collectionView.hasActiveDrop
    else {
      return
    }
    if let coordinator = activeTransitionCoordinator {
      observeTransitionCoordinator(coordinator)
      return
    }

    // Phase 4: Execute. Clear before layout to avoid re-entry via
    // `collectionViewContentSize`.
    pendingScrollAnimated = nil
    if layout.needsSizeUpdate {
      layout.invalidateLayout()
    }
    collectionView.layoutIfNeeded()
    let contentWidth = collectionView.contentSize.width
    guard contentWidth > 0,
      let itemFrame = layout.unclampedFrame(forItemAt: indexPath)
    else {
      pendingScrollAnimated = false
      return
    }

    let viewportWidth = collectionView.bounds.width
    if lastLaidOutWidth == 0 {
      lastLaidOutWidth = viewportWidth
    }
    let maxOffsetX = max(0, contentWidth - viewportWidth)
    let currentOffsetX = collectionView.contentOffset.x
    let clampedOffsetX = min(max(0, currentOffsetX), maxOffsetX)
    let inset = TabStripConstants.TabItem.horizontalSelectedInset
    let sectionInset = layout.sectionInset
    let visibleMinX = clampedOffsetX + sectionInset.left + inset
    let visibleMaxX = clampedOffsetX + viewportWidth - sectionInset.right - inset

    let rawTargetX: CGFloat
    if maxOffsetX == 0 {
      rawTargetX = 0
    } else if itemFrame.minX >= visibleMinX && itemFrame.maxX <= visibleMaxX {
      rawTargetX = clampedOffsetX
    } else if itemFrame.maxX <= visibleMinX || itemFrame.minX >= visibleMaxX {
      rawTargetX = itemFrame.midX - viewportWidth / 2
    } else if itemFrame.minX < visibleMinX {
      rawTargetX = clampedOffsetX + itemFrame.minX - visibleMinX
    } else {
      rawTargetX = clampedOffsetX + itemFrame.maxX - visibleMaxX
    }
    let targetX = min(max(0, rawTargetX), maxOffsetX)
    let targetOffset = CGPoint(x: targetX, y: 0)
    guard abs(targetX - currentOffsetX) >= Self.minScrollOffsetDelta else {
      if isDecelerating || isProgrammaticallyScrolling {
        isProgrammaticallyScrolling = false
        UIView.performWithoutAnimation {
          collectionView.setContentOffset(targetOffset, animated: false)
        }
      }
      return
    }
    let shouldAnimate =
      requestedAnimated && maxOffsetX > 0
      && UIView.areAnimationsEnabled && !UIAccessibility.isReduceMotionEnabled
    if shouldAnimate {
      collectionView.setContentOffset(targetOffset, animated: true)
      isProgrammaticallyScrolling = true
    } else {
      isProgrammaticallyScrolling = false
      UIView.performWithoutAnimation {
        collectionView.setContentOffset(targetOffset, animated: false)
      }
    }
  }

  /// Creates and returns the data source for the collection view.
  private func createDataSource(
    tabCellRegistration: UICollectionView.CellRegistration<TabStripTabCell, TabStripItemIdentifier>,
    groupCellRegistration: UICollectionView.CellRegistration<
      TabStripGroupCell, TabStripItemIdentifier
    >
  ) -> UICollectionViewDiffableDataSource<Section, TabStripItemIdentifier> {
    let dataSource = UICollectionViewDiffableDataSource<Section, TabStripItemIdentifier>(
      collectionView: collectionView
    ) {
      (
        collectionView: UICollectionView, indexPath: IndexPath,
        itemIdentifier: TabStripItemIdentifier
      )
        -> UICollectionViewCell? in
      return Self.getCell(
        collectionView: collectionView, indexPath: indexPath, itemIdentifier: itemIdentifier,
        tabCellRegistration: tabCellRegistration, groupCellRegistration: groupCellRegistration)
    }

    var snapshot = dataSource.snapshot()
    snapshot.appendSections([.tabs])
    dataSource.apply(snapshot)

    return dataSource
  }

  /// Creates the registrations of tab cells used in the collection view.
  private func createTabCellRegistration()
    -> UICollectionView.CellRegistration<TabStripTabCell, TabStripItemIdentifier>
  {
    let tabCellRegistration = UICollectionView.CellRegistration<
      TabStripTabCell, TabStripItemIdentifier
    > {
      (cell, indexPath, itemIdentifier) in
      guard let item = itemIdentifier.tabSwitcherItem else { return }
      let itemData = self.itemData[itemIdentifier] as? TabStripItemData
      cell.title = item.title
      cell.groupStrokeColor = itemData?.groupStrokeColor
      cell.isFirstTabInGroup = itemData?.isFirstTabInGroup == true
      cell.isLastTabInGroup = itemData?.isLastTabInGroup == true
      cell.loading = item.showsActivity
      cell.delegate = self
      cell.accessibilityIdentifier = self.tabStripTabCellAccessibilityIdentifier(
        index: indexPath.item)
      cell.item = item
      cell.hasBlueDot = itemData?.hasNotificationDot == true
      if UIAccessibility.isVoiceOverRunning {
        cell.tabIndex = self.tabIndices[itemIdentifier] ?? 0
        let snapshot = self.dataSource.snapshot(for: .tabs)
        if let parentGroup = snapshot.parent(of: itemIdentifier) {
          cell.numberOfTabs = self.numberOfTabsPerGroup[parentGroup] ?? 0
        } else {
          cell.numberOfTabs = self.numberOfUngroupedTabs
        }
      }

      // Mark `nonisolated(unsafe)` to opt out of Swift’s concurrency checking. The Swift compiler
      // doesn't ensure if it's safe to pass `cell.item` across threads since NSObject doesn't
      // conform to Sendable protocol.
      nonisolated(unsafe)
        let cellItem = cell.item
      let completion = {
        @Sendable (item: TabSwitcherItem?, tabSnapshotAndFavicon: TabSnapshotAndFavicon?) -> Void in
        if let item = item, item == cellItem {
          guard let favicon = tabSnapshotAndFavicon?.favicon else {
            return
          }
          Task { @MainActor in
            cell.setFaviconImage(favicon)
          }
        }
      }
      self.snapshotAndfaviconDataSource?.fetchTabSnapshotAndFavicon(item, completion: completion)
    }

    // UICollectionViewDropPlaceholder uses a TabStripTabCell and needs the class to be
    // registered.
    collectionView.register(
      TabStripTabCell.self,
      forCellWithReuseIdentifier: TabStripConstants.CollectionView.tabStripTabCellReuseIdentifier)

    return tabCellRegistration
  }

  /// Creates the registrations of group cells used in the collection view.
  private func createGroupCellRegistration()
    -> UICollectionView.CellRegistration<
      TabStripGroupCell, TabStripItemIdentifier
    >
  {
    return UICollectionView.CellRegistration<
      TabStripGroupCell, TabStripItemIdentifier
    > {
      (cell, indexPath, itemIdentifier) in
      guard let item = itemIdentifier.tabGroupItem else { return }
      let itemData = self.itemData[itemIdentifier] as? TabStripItemData
      cell.title = item.title
      cell.contentContainerBackgroundColor = item.tabStripColor
      cell.titleTextColor = item.foregroundColor
      cell.collapsed = item.collapsed
      cell.facePileProvider = self.tabGroupCellDataSource?.facePileProvider(forItem: itemIdentifier)
      cell.delegate = self
      cell.groupStrokeColor = itemData?.groupStrokeColor
      cell.hasNotificationDot = itemData?.hasNotificationDot == true && item.collapsed
      cell.accessibilityIdentifier = self.tabStripGroupCellAccessibilityIdentifier(
        index: indexPath.item)
    }
  }

  /// Retuns the cell to be used in the collection view.
  static private func getCell(
    collectionView: UICollectionView, indexPath: IndexPath, itemIdentifier: TabStripItemIdentifier,
    tabCellRegistration: UICollectionView.CellRegistration<TabStripTabCell, TabStripItemIdentifier>,
    groupCellRegistration: UICollectionView.CellRegistration<
      TabStripGroupCell, TabStripItemIdentifier
    >
  ) -> UICollectionViewCell? {
    switch itemIdentifier.item {
    case .tab(_):
      return collectionView.dequeueConfiguredReusableCell(
        using: tabCellRegistration,
        for: indexPath,
        item: itemIdentifier)
    case .group(_):
      return collectionView.dequeueConfiguredReusableCell(
        using: groupCellRegistration,
        for: indexPath,
        item: itemIdentifier)
    }
  }

  // Updates visible cells identifier, following a reorg of cells.
  func updateVisibleCellIdentifiers() {
    for indexPath in collectionView.indexPathsForVisibleItems {
      switch collectionView.cellForItem(at: indexPath) {
      case let tabCell as TabStripTabCell:
        tabCell.accessibilityIdentifier = tabStripTabCellAccessibilityIdentifier(
          index: indexPath.item)
      case let groupCell as TabStripGroupCell:
        groupCell.accessibilityIdentifier = tabStripGroupCellAccessibilityIdentifier(
          index: indexPath.item)
      default:
        continue
      }
    }
  }

  // Updates `tabIndex` and `numberOfTabs` for visible tab cells, according to `tabIndices`,
  // `numberOfTabsPerGroup` and `numberOfUngroupedTabs`, following a reorg of cells.
  func updateVisibleCellTabIndices() {
    let snapshot = dataSource.snapshot(for: .tabs)
    for indexPath in collectionView.indexPathsForVisibleItems {
      if let tabCell = collectionView.cellForItem(at: indexPath) as? TabStripTabCell,
        let itemIdentifier = dataSource.itemIdentifier(for: indexPath),
        let tabIndex = tabIndices[itemIdentifier]
      {
        tabCell.tabIndex = tabIndex
        if let parentGroup = snapshot.parent(of: itemIdentifier) {
          tabCell.numberOfTabs = numberOfTabsPerGroup[parentGroup] ?? 0
        } else {
          tabCell.numberOfTabs = numberOfUngroupedTabs
        }
      }
    }
  }

  // Updates `tabIndices`, `numberOfUngroupedTabs` and `numberOfTabsPerGroup` according to `dataSource`.
  func updateTabIndices() {
    let snapshot = dataSource.snapshot(for: .tabs)
    var currentGroupItemIdentifier: TabStripItemIdentifier? = nil
    // Updates `tabIndices` and counts grouped and ungrouped tabs.
    tabIndices = [:]
    numberOfTabsPerGroup = [:]
    numberOfUngroupedTabs = 0
    for itemIdentifier in snapshot.items {
      if snapshot.level(of: itemIdentifier) == 0 {
        currentGroupItemIdentifier = nil
      }
      switch itemIdentifier.item {
      case .tab(_):
        if let currentGroupItemIdentifier = currentGroupItemIdentifier {
          numberOfTabsPerGroup[currentGroupItemIdentifier, default: 0] += 1
          tabIndices[itemIdentifier] = numberOfTabsPerGroup[currentGroupItemIdentifier]
        } else {
          numberOfUngroupedTabs += 1
          tabIndices[itemIdentifier] = numberOfUngroupedTabs
        }
      case .group(_):
        currentGroupItemIdentifier = itemIdentifier
      }
    }
  }

  // Returns the accessibility identifier to set on a TabStripTabCell when
  // positioned at the given index.
  func tabStripTabCellAccessibilityIdentifier(index: Int) -> String {
    return "\(TabStripConstants.CollectionView.tabStripTabCellPrefixIdentifier)\(index)"
  }

  // Returns the accessibility identifier to set on a TabStripGroupCell when
  // positioned at the given index.
  func tabStripGroupCellAccessibilityIdentifier(index: Int) -> String {
    return "\(TabStripConstants.CollectionView.tabStripGroupCellPrefixIdentifier)\(index)"
  }

  /// Ensures `collectionView.indexPathsForSelectedItems` is consistent with
  /// `self.selectedItem`.
  func ensureSelectedItemIsSelected() {
    let expectedIndexPathForSelectedItem =
      TabStripItemIdentifier(selectedItem).flatMap { dataSource.indexPath(for: $0) }
    let observedIndexPathForSelectedItem = collectionView.indexPathsForSelectedItems?.first

    // If the observed selected indexPath doesn't match the expected selected
    // indexPath, update the observed selected item.
    if expectedIndexPathForSelectedItem != observedIndexPathForSelectedItem {
      collectionView.selectItem(
        at: expectedIndexPathForSelectedItem, animated: false, scrollPosition: [])
    }

    /// Invalidate the layout to correctly recalculate the frame of the `selected` cell.
    layout.selectedItem = selectedItem
    layout.invalidateLayout()
  }

  /// Inserts items by applying `snapshot`.
  /// To use this method, create a snapshot from `dataSource`, insert items in the snapshot and pass
  /// it as `snapshot`.
  private func insertItemsUsingSnapshot(
    _ snapshot: NSDiffableDataSourceSectionSnapshot<TabStripItemIdentifier>
  ) {
    applySnapshot(
      dataSource: dataSource, snapshot: snapshot,
      animatingDifferences: !UIAccessibility.isReduceMotionEnabled,
      numberOfVisibleItemsChanged: true)
  }

  // Called when voice over is activated.
  @objc func voiceOverChanged() {
    guard UIAccessibility.isVoiceOverRunning else { return }
    self.updateTabIndices()
    self.updateVisibleCellTabIndices()
  }

  // MARK: - TabStripNewTabButtonDelegate

  @objc func newTabButtonTapped() {
    UserMetricsUtils.recordAction("MobileTabSwitched")
    UserMetricsUtils.recordAction("MobileTabStripNewTab")
    UserMetricsUtils.recordAction("MobileTabNewTab")

    mutator?.addNewItem()
  }

}

// MARK: - UICollectionViewDelegateFlowLayout

extension TabStripViewController: UICollectionViewDelegateFlowLayout {

  func collectionView(_ collectionView: UICollectionView, shouldSelectItemAt indexPath: IndexPath)
    -> Bool
  {
    switch dataSource.itemIdentifier(for: indexPath)?.item {
    case .tab(_):
      // Only tabs are selectable since being selected is equivalent to having
      // the associated WebState being active.
      return true
    default:
      return false
    }
  }

  func collectionView(
    _ collectionView: UICollectionView, performPrimaryActionForItemAt indexPath: IndexPath
  ) {
    guard let itemIdentifier = dataSource.itemIdentifier(for: indexPath) else { return }
    switch itemIdentifier.item {
    case .tab(let tabSwitcherItem):
      mutator?.activate(tabSwitcherItem)
    case .group(_):
      collapseOrExpandGroup(at: indexPath)
    }
  }

  func collectionView(
    _ collectionView: UICollectionView,
    contextMenuConfiguration configuration: UIContextMenuConfiguration,
    highlightPreviewForItemAt indexPath: IndexPath
  ) -> UITargetedPreview? {
    guard let tabStripCell = collectionView.cellForItem(at: indexPath) as? TabStripCell else {
      return nil
    }
    return UITargetedPreview(view: tabStripCell, parameters: tabStripCell.dragPreviewParameters)
  }

  func collectionView(
    _ collectionView: UICollectionView,
    contextMenuConfiguration configuration: UIContextMenuConfiguration,
    dismissalPreviewForItemAt indexPath: IndexPath
  ) -> UITargetedPreview? {
    guard let tabStripCell = collectionView.cellForItem(at: indexPath) as? TabStripCell else {
      return nil
    }
    return UITargetedPreview(view: tabStripCell, parameters: tabStripCell.dragPreviewParameters)
  }

  func collectionView(
    _ collectionView: UICollectionView,
    contextMenuConfigurationForItemAt indexPath: IndexPath,
    point: CGPoint
  ) -> UIContextMenuConfiguration? {
    return self.collectionView(
      collectionView, contextMenuConfigurationForItemsAt: [indexPath], point: point)
  }

  func collectionView(
    _ collectionView: UICollectionView, contextMenuConfigurationForItemsAt indexPaths: [IndexPath],
    point: CGPoint
  ) -> UIContextMenuConfiguration? {
    guard let indexPath = indexPaths.first,
      let itemIdentifier = dataSource.itemIdentifier(for: indexPath),
      let cell = collectionView.cellForItem(at: indexPath)
    else {
      return nil
    }
    switch itemIdentifier.item {
    case .tab(let tabSwitcherItem):
      return contextMenuProvider?.contextMenuConfiguration(
        for: tabSwitcherItem, originView: cell, menuScenario: kMenuScenarioHistogramTabStripEntry)
    case .group(let tabGroupItem):
      return contextMenuProvider?.contextMenuConfiguration(
        for: tabGroupItem, originView: cell, menuScenario: kMenuScenarioHistogramTabStripEntry)
    }
  }

  func collectionView(
    _ collectionView: UICollectionView,
    layout collectionViewLayout: UICollectionViewLayout,
    sizeForItemAt indexPath: IndexPath
  ) -> CGSize {
    switch dataSource.itemIdentifier(for: indexPath)?.item {
    case .tab(let tabSwitcherItem):
      return layout.calculateCellSizeForTabSwitcherItem(tabSwitcherItem)
    case .group(let tabGroupItem):
      return layout.calculateCellSizeForTabGroupItem(tabGroupItem)
    case nil:
      return CGSizeZero
    }
  }

  func collectionView(
    _ collectionView: UICollectionView,
    willDisplay cell: UICollectionViewCell,
    forItemAt indexPath: IndexPath
  ) {
    layout.updateCellAppearance(cell, at: indexPath)
    guard let tabStripGroupCell = cell as? TabStripGroupCell else {
      return
    }
    // Tab group cells that include a face pile must recalculate their size when they appear.
    // This ensures their width properly accounts for the face pile, preventing them from using
    // the approximate nonSharedWidth.
    if tabStripGroupCell.facePileProvider != nil {
      layout.invalidateLayout()
    }
  }
}

extension TabStripViewController: UICollectionViewDragDelegate, UICollectionViewDropDelegate {
  // MARK: - UICollectionViewDragDelegate

  func collectionView(
    _ collectionView: UICollectionView,
    dragSessionIsRestrictedToDraggingApplication session: UIDragSession
  ) -> Bool {
    // Needed to avoid triggering new Chrome window opening when dragging
    // an item close to an edge of the collection view.
    // Dragged item can still be dropped in another Chrome window.
    return true
  }

  func collectionView(
    _ collectionView: UICollectionView,
    dragSessionWillBegin session: UIDragSession
  ) {
    pendingScrollAnimated = nil
    isProgrammaticallyScrolling = false
    guard let draggedItemIdentifier = draggedItemIdentifier else { return }
    dragEndAtNewIndex = false
    switch draggedItemIdentifier.item {
    case .tab(let tabSwitcherItem):
      dragDropHandler?.dragWillBegin?(for: tabSwitcherItem)
      HistogramUtils.recordHistogram(
        kUmaTabStripViewDragDropTabsEvent, withSample: DragDropTabs.dragBegin.rawValue,
        maxValue: DragDropTabs.maxValue.rawValue)
    case .group(let tabGroupItem):
      dragDropHandler?.dragWillBegin?(for: tabGroupItem)
      HistogramUtils.recordHistogram(
        kUmaTabStripViewDragDropGroupsEvent, withSample: DragDropTabs.dragBegin.rawValue,
        maxValue: DragDropTabs.maxValue.rawValue)
    }
  }

  func collectionView(
    _ collectionView: UICollectionView,
    dragSessionDidEnd session: UIDragSession
  ) {
    var dragEvent =
      dragEndAtNewIndex
      ? DragDropTabs.dragEndAtNewIndex
      : DragDropTabs.dragEndAtSameIndex

    // If a drop animation is in progress and the drag didn't end at a new index,
    // that means the item has been dropped outside of its collection view.
    if dropAnimationInProgress && !dragEndAtNewIndex {
      dragEvent = DragDropTabs.dragEndInOtherCollection
    }

    dragDropHandler?.dragSessionDidEnd?()

    switch draggedItemIdentifier?.item {
    case .tab(_):
      HistogramUtils.recordHistogram(
        kUmaTabStripViewDragDropTabsEvent, withSample: dragEvent.rawValue,
        maxValue: DragDropTabs.maxValue.rawValue)
    case .group(let tabGroupItem):
      HistogramUtils.recordHistogram(
        kUmaTabStripViewDragDropGroupsEvent, withSample: dragEvent.rawValue,
        maxValue: DragDropTabs.maxValue.rawValue)
      if !tabGroupItem.collapsed, let draggedItemIdentifier = draggedItemIdentifier {
        // If the dragged item is a group and the group was expanded before it started being dragged, then expand it back.
        var snapshot = dataSource.snapshot(for: .tabs)
        snapshot.expand([draggedItemIdentifier])
        applySnapshot(
          dataSource: dataSource, snapshot: snapshot, animatingDifferences: true,
          numberOfVisibleItemsChanged: false)
      }
    default:
      break
    }

    // Reset the current dragged item.
    draggedItemIdentifier = nil
    setNeedsLayoutForPendingScrollIfNeeded()
  }

  func collectionView(
    _ collectionView: UICollectionView,
    dragPreviewParametersForItemAt indexPath: IndexPath
  ) -> UIDragPreviewParameters? {
    guard let tabStripCell = collectionView.cellForItem(at: indexPath) as? TabStripCell else {
      return nil
    }
    return tabStripCell.dragPreviewParameters
  }

  func collectionView(
    _ collectionView: UICollectionView,
    itemsForBeginning session: UIDragSession,
    at indexPath: IndexPath
  ) -> [UIDragItem] {
    guard let itemIdentifier = dataSource.itemIdentifier(for: indexPath) else {
      return []
    }
    let dragItem: UIDragItem?
    switch itemIdentifier.item {
    case .tab(let tabSwitcherItem):
      dragItem = dragDropHandler?.dragItem?(for: tabSwitcherItem)
    case .group(let tabGroupItem):
      dragItem = dragDropHandler?.dragItem?(for: tabGroupItem)
    }
    guard let dragItem = dragItem else {
      return []
    }
    draggedItemIdentifier = itemIdentifier
    return [dragItem]
  }

  func collectionView(
    _ collectionView: UICollectionView,
    itemsForAddingTo session: UIDragSession,
    at indexPath: IndexPath,
    point: CGPoint
  ) -> [UIDragItem] {
    // Prevent more items from getting added to the drag session.
    return []
  }

  // MARK: - UICollectionViewDropDelegate

  func collectionView(
    _ collectionView: UICollectionView,
    dropSessionDidEnd session: UIDropSession
  ) {
    setNeedsLayoutForPendingScrollIfNeeded()
  }

  func collectionView(
    _ collectionView: UICollectionView,
    dropPreviewParametersForItemAt indexPath: IndexPath
  ) -> UIDragPreviewParameters? {
    guard let tabStripCell = collectionView.cellForItem(at: indexPath) as? TabStripCell else {
      return nil
    }
    return tabStripCell.dragPreviewParameters
  }

  func collectionView(
    _ collectionView: UICollectionView,
    dropSessionDidUpdate session: UIDropSession,
    withDestinationIndexPath destinationIndexPath: IndexPath?
  ) -> UICollectionViewDropProposal {
    // Calculating location in view
    let location = session.location(in: collectionView)
    var destinationIndexPath: IndexPath?
    collectionView.performUsingPresentationValues {
      destinationIndexPath = collectionView.indexPathForItem(at: location)
    }
    guard let destinationIndexPath = destinationIndexPath else {
      return UICollectionViewDropProposal(operation: .cancel, intent: .unspecified)
    }
    guard
      let dropOperation: UIDropOperation = dragDropHandler?.dropOperation(
        for: session, to: UInt(destinationIndexPath.item))
    else {
      return UICollectionViewDropProposal(operation: .cancel)
    }
    /// Use `insertIntoDestinationIndexPath` if the dragged item is not from the same
    /// collection view. This prevents having unwanted empty space in the collection view.
    return UICollectionViewDropProposal(
      operation: dropOperation,
      intent: draggedItemIdentifier != nil
        ? .insertAtDestinationIndexPath : .insertIntoDestinationIndexPath)
  }

  func collectionView(
    _ collectionView: UICollectionView,
    performDropWith coordinator: UICollectionViewDropCoordinator
  ) {
    for item in coordinator.items {
      // Append to the end of the collection, unless drop index is specified.
      // The sourceIndexPath is nil if the drop item is not from the same
      // collection view. Set the destinationIndex to reflect the addition of an
      // item.
      let tabsCount = collectionView.numberOfItems(inSection: 0)
      var destinationIndex = item.sourceIndexPath != nil ? (tabsCount - 1) : tabsCount
      if let destinationIndexPath = coordinator.destinationIndexPath {
        destinationIndex = destinationIndexPath.item
      }
      let dropIndexPath = dropIndexPath(item: item, destinationIndex: destinationIndex)
      dragEndAtNewIndex = true

      // Drop synchronously if local object is available.
      if item.dragItem.localObject != nil {

        #if swift(>=6.2.3)
          weak let weakSelf = self
        #else
          weak var weakSelf = self
        #endif

        coordinator.drop(item.dragItem, toItemAt: dropIndexPath).addCompletion {
          _ in
          weakSelf?.dropAnimationInProgress = false
        }
        // The sourceIndexPath is non-nil if the drop item is from this same
        // collection view.
        self.dragDropHandler?.drop(
          item.dragItem, to: UInt(destinationIndex),
          fromSameCollection: (item.sourceIndexPath != nil))
      } else {
        // Drop asynchronously if local object is not available.
        let placeholder: UICollectionViewDropPlaceholder = UICollectionViewDropPlaceholder(
          insertionIndexPath: dropIndexPath,
          reuseIdentifier: TabStripConstants.CollectionView.tabStripTabCellReuseIdentifier)
        placeholder.previewParametersProvider = {
          (placeholderCell: UICollectionViewCell) -> UIDragPreviewParameters? in
          guard let tabStripCell = placeholderCell as? TabStripTabCell else {
            return nil
          }
          return tabStripCell.dragPreviewParameters
        }

        let context: UICollectionViewDropPlaceholderContext = coordinator.drop(
          item.dragItem, to: placeholder)
        self.dragDropHandler?.dropItem(
          from: item.dragItem.itemProvider, to: UInt(destinationIndex), placeholderContext: context)
      }
    }
  }

  // MARK: - Private

  /// Determines the IndexPath where a dropped UICollectionViewDropItem should be inserted.
  private func dropIndexPath(item: UICollectionViewDropItem, destinationIndex: Int) -> IndexPath {
    let defaultIndexPath = IndexPath(item: destinationIndex, section: 0)

    // Item originates from a different collection view.
    guard let sourceIndexPath = item.sourceIndexPath else {
      return defaultIndexPath
    }

    // Item is dropped before its original position.
    if sourceIndexPath.item > destinationIndex {
      return defaultIndexPath
    }

    guard let draggedItemIdentifier = draggedItemIdentifier,
      let itemData = self.itemData[draggedItemIdentifier] as? TabStripItemData
    else {
      return defaultIndexPath
    }

    // If the tab item is the only item in its group, adjust drop position.
    if itemData.groupStrokeColor != nil && itemData.isFirstTabInGroup && itemData.isLastTabInGroup {
      return IndexPath(item: destinationIndex - 1, section: 0)
    }

    return defaultIndexPath
  }

}
