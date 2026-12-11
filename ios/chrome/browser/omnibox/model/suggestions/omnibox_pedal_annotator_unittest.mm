// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/model/suggestions/omnibox_pedal_annotator.h"

#import "components/omnibox/browser/actions/omnibox_action.h"
#import "components/omnibox/browser/actions/omnibox_pedal.h"
#import "components/omnibox/browser/actions/omnibox_pedal_concepts.h"
#import "components/omnibox/browser/autocomplete_match.h"
#import "ios/chrome/browser/autocomplete/model/omnibox_pedal_implementation.h"
#import "ios/chrome/browser/omnibox/model/suggestions/omnibox_pedal_swift.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

class OmniboxPedalAnnotatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    annotator_ = [[OmniboxPedalAnnotator alloc] init];
    scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    annotator_.sceneHandler = scene_handler_;
  }

  // Returns the pedal data created by the annotator for a match holding the
  // "Play Chrome Dino game" pedal.
  OmniboxPedalData* DinoPedalData() {
    AutocompleteMatch match;
    match.actions.push_back(
        GetPedalImplementations(/*incognito=*/false, /*testing=*/true)
            .at(OmniboxPedalId::PLAY_CHROME_DINO_GAME));
    return [annotator_ pedalForMatch:match];
  }

  // Expects the scene handler to be asked to open the Dino game in a new tab,
  // in incognito or not depending on `in_incognito`.
  void ExpectDinoGameOpened(BOOL in_incognito) {
    OCMExpect([scene_handler_
        openURLInNewTab:[OCMArg
                            checkWithBlock:^BOOL(OpenNewTabCommand* command) {
                              return command.URL == GURL(kChromeDinoGameURL) &&
                                     command.inIncognito == in_incognito;
                            }]]);
  }

  OmniboxPedalAnnotator* annotator_;
  id scene_handler_;
};

TEST_F(OmniboxPedalAnnotatorTest, CreatesPedal) {
  AutocompleteMatch match;

  scoped_refptr<OmniboxPedal> pedal =
      base::WrapRefCounted(new TestOmniboxPedalClearBrowsingData());
  match.actions.push_back(std::move(pedal));

  EXPECT_TRUE([annotator_ pedalForMatch:match] != nil);
}

// Tests that the Dino game pedal opens the game in a regular tab when the
// omnibox is not in incognito.
TEST_F(OmniboxPedalAnnotatorTest, DinoPedalOpensRegularTab) {
  annotator_.incognito = NO;
  OmniboxPedalData* pedal_data = DinoPedalData();
  ASSERT_TRUE(pedal_data);

  ExpectDinoGameOpened(NO);
  pedal_data.action();
  EXPECT_OCMOCK_VERIFY(scene_handler_);
}

// Tests that the Dino game pedal opens the game in an incognito tab when the
// omnibox is in incognito.
TEST_F(OmniboxPedalAnnotatorTest, DinoPedalOpensIncognitoTabInIncognito) {
  annotator_.incognito = YES;
  OmniboxPedalData* pedal_data = DinoPedalData();
  ASSERT_TRUE(pedal_data);

  ExpectDinoGameOpened(YES);
  pedal_data.action();
  EXPECT_OCMOCK_VERIFY(scene_handler_);
}

}  // namespace
