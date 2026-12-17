// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tile_view.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/ios/block_types.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

// Minimal test double for `UIContextMenuInteractionAnimating` that records
// animation blocks so tests can execute them deterministically.
@interface FakeContextMenuInteractionAnimator
    : NSObject <UIContextMenuInteractionAnimating>
@property(nonatomic, readonly) NSMutableArray<ProceduralBlock>* animationBlocks;
@end

@implementation FakeContextMenuInteractionAnimator

@synthesize previewViewController = _previewViewController;

- (instancetype)init {
  self = [super init];
  if (self) {
    _animationBlocks = [NSMutableArray array];
  }
  return self;
}

- (void)addAnimations:(void (^)(void))animations {
  [_animationBlocks addObject:[animations copy]];
}

- (void)addCompletion:(void (^)(void))completion {
}

@end

namespace {

class MostVisitedTileViewTest : public PlatformTest {
 protected:
  MostVisitedTileViewTest() {
    MostVisitedItem* item = [[MostVisitedItem alloc] init];
    item.title = @"tile_title";
    item.URL = GURL("https://example.com");
    tile_ = [[MostVisitedTileView alloc] initWithConfiguration:item];
    tile_.frame = CGRectMake(0, 0, 72, 100);
    // `UITargetedPreview` requires its view to be in a window.
    [scoped_window_.Get() addSubview:tile_];
    [tile_ layoutIfNeeded];
  }

  ~MostVisitedTileViewTest() override { [tile_ removeFromSuperview]; }

  // Returns the context menu interaction installed on `tile_`.
  UIContextMenuInteraction* ContextMenuInteraction() {
    for (id<UIInteraction> interaction in tile_.interactions) {
      if (UIContextMenuInteraction* context_menu_interaction =
              base::apple::ObjCCast<UIContextMenuInteraction>(interaction)) {
        return context_menu_interaction;
      }
    }
    return nil;
  }

  // Verifies that `preview` targets `tile_` with a transparent platter, empty
  // shadow path, and padded visible path containing `tile_.bounds`.
  void ExpectTransparentTargetedPreview(UITargetedPreview* preview) {
    ASSERT_TRUE(preview);
    EXPECT_EQ(tile_, preview.view);

    UIPreviewParameters* parameters = preview.parameters;
    // A nil `backgroundColor` makes UIKit draw its default opaque platter.
    UIColor* platter_color = parameters.backgroundColor;
    ASSERT_TRUE(platter_color);
    UIColor* resolved_platter_color =
        [platter_color resolvedColorWithTraitCollection:tile_.traitCollection];
    EXPECT_EQ(0.0, CGColorGetAlpha(resolved_platter_color.CGColor))
        << "The context menu preview draws an opaque platter ("
        << resolved_platter_color.description.UTF8String
        << ") around the tile, which lingers during dismissal.";

    // A nil `shadowPath` falls back to `visiblePath` and draws the drop shadow.
    UIBezierPath* shadow_path = parameters.shadowPath;
    ASSERT_TRUE(shadow_path);
    EXPECT_TRUE(shadow_path.empty);

    UIBezierPath* visible_path = parameters.visiblePath;
    ASSERT_TRUE(visible_path);
    EXPECT_TRUE(CGRectContainsRect(visible_path.bounds, tile_.bounds));
  }

  ScopedKeyWindow scoped_window_;
  MostVisitedTileView* tile_;
};

// Tests that the context menu highlight preview uses a transparent platter so
// UIKit does not fade an opaque platter across its slower return spring on
// dismissal. See crbug.com/537242719.
TEST_F(MostVisitedTileViewTest, HighlightPreviewUsesTransparentPlatter) {
  UIContextMenuInteraction* interaction = ContextMenuInteraction();
  ASSERT_TRUE(interaction);
  ASSERT_EQ(tile_, interaction.view);

  UIContextMenuConfiguration* configuration =
      [tile_ contextMenuInteraction:interaction
          configurationForMenuAtLocation:CGPointZero];
  ASSERT_TRUE(configuration);

  ASSERT_TRUE([tile_
      respondsToSelector:@selector(contextMenuInteraction:configuration:
                                   highlightPreviewForItemWithIdentifier:)]);
  UITargetedPreview* preview =
      [tile_ contextMenuInteraction:interaction
                                  configuration:configuration
          highlightPreviewForItemWithIdentifier:configuration.identifier];
  ExpectTransparentTargetedPreview(preview);
}

// Tests that the context menu dismissal preview uses a transparent platter and
// empty shadow path. See crbug.com/537242719.
TEST_F(MostVisitedTileViewTest, DismissalPreviewUsesTransparentPlatter) {
  UIContextMenuInteraction* interaction = ContextMenuInteraction();
  ASSERT_TRUE(interaction);
  ASSERT_EQ(tile_, interaction.view);

  UIContextMenuConfiguration* configuration =
      [tile_ contextMenuInteraction:interaction
          configurationForMenuAtLocation:CGPointZero];
  ASSERT_TRUE(configuration);

  ASSERT_TRUE([tile_
      respondsToSelector:@selector(contextMenuInteraction:configuration:
                                   dismissalPreviewForItemWithIdentifier:)]);
  UITargetedPreview* preview =
      [tile_ contextMenuInteraction:interaction
                                  configuration:configuration
          dismissalPreviewForItemWithIdentifier:configuration.identifier];
  ExpectTransparentTargetedPreview(preview);
}

// Tests that preview methods return `nil` when not in a window to avoid a
// `UITargetedPreview` exception (`nil` falls back to UIKit's default preview).
TEST_F(MostVisitedTileViewTest, PreviewsReturnNilWhenDetachedFromWindow) {
  UIContextMenuInteraction* interaction = ContextMenuInteraction();
  ASSERT_TRUE(interaction);

  UIContextMenuConfiguration* configuration =
      [tile_ contextMenuInteraction:interaction
          configurationForMenuAtLocation:CGPointZero];
  ASSERT_TRUE(configuration);

  [tile_ removeFromSuperview];
  ASSERT_FALSE(tile_.window);

  ASSERT_TRUE([tile_
      respondsToSelector:@selector(contextMenuInteraction:configuration:
                                   highlightPreviewForItemWithIdentifier:)]);
  ASSERT_TRUE([tile_
      respondsToSelector:@selector(contextMenuInteraction:configuration:
                                   dismissalPreviewForItemWithIdentifier:)]);
  EXPECT_FALSE([tile_ contextMenuInteraction:interaction
                               configuration:configuration
       highlightPreviewForItemWithIdentifier:configuration.identifier]);
  EXPECT_FALSE([tile_ contextMenuInteraction:interaction
                               configuration:configuration
       dismissalPreviewForItemWithIdentifier:configuration.identifier]);
}

// Tests that the highlight backdrop fades in when the context menu is displayed
// and is removed immediately on dismissal.
TEST_F(MostVisitedTileViewTest, HighlightBackdropLifecycle) {
  UIContextMenuInteraction* interaction = ContextMenuInteraction();
  ASSERT_TRUE(interaction);

  UIContextMenuConfiguration* configuration =
      [tile_ contextMenuInteraction:interaction
          configurationForMenuAtLocation:CGPointZero];
  ASSERT_TRUE(configuration);

  NSUInteger resting_subview_count = tile_.subviews.count;
  FakeContextMenuInteractionAnimator* animator =
      [[FakeContextMenuInteractionAnimator alloc] init];

  [tile_ contextMenuInteraction:interaction
      willDisplayMenuForConfiguration:configuration
                             animator:animator];
  NSArray<UIView*>* subviews = tile_.subviews;
  ASSERT_EQ(resting_subview_count + 1, subviews.count);
  UIView* highlight_view = subviews.firstObject;
  EXPECT_EQ(0.0, highlight_view.alpha);
  EXPECT_TRUE(CGRectContainsRect(highlight_view.frame, tile_.bounds));
  EXPECT_FALSE(CGRectEqualToRect(highlight_view.frame, tile_.bounds));
  ASSERT_TRUE(highlight_view.backgroundColor);
  UIColor* resolved_color = [highlight_view.backgroundColor
      resolvedColorWithTraitCollection:tile_.traitCollection];
  EXPECT_GT(CGColorGetAlpha(resolved_color.CGColor), 0.0);

  ASSERT_EQ(1u, animator.animationBlocks.count);
  animator.animationBlocks.firstObject();
  EXPECT_EQ(1.0, highlight_view.alpha);

  [tile_ contextMenuInteraction:interaction
        willEndForConfiguration:configuration
                       animator:nil];
  EXPECT_EQ(resting_subview_count, tile_.subviews.count);
}

}  // namespace
