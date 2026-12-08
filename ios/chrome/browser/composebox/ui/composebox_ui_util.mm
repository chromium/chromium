// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/ui/composebox_ui_util.h"

#import "build/build_config.h"
#import "ios/chrome/browser/shared/ui/buildflags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"

#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
#import "ios/chrome/browser/shared/ui/image/image_names.h"
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)

UIImage* ImageForIconResourceId(omnibox::IconResourceIds icon_id,
                                CGFloat point_size) {
  switch (icon_id) {
    case omnibox::IconResourceIds::GLOBE:
      return SymbolWithPointSize(SymbolGlobe, point_size);
    case omnibox::IconResourceIds::SEARCH:
      return SymbolWithPointSize(SymbolSearch, point_size);
    case omnibox::IconResourceIds::COLORED_SEARCH_LOUPE_WITH_SPARKLE:
    case omnibox::IconResourceIds::SEARCH_LOUPE_WITH_SPARKLE:
      return SymbolWithPointSize(SymbolMagnifyingglassSpark, point_size);
    case omnibox::IconResourceIds::AUTORENEW:
      return SymbolWithPointSize(SymbolArrowTrianglehead2ClockwiseRotate90,
                                 point_size);
    case omnibox::IconResourceIds::BOLT:
      return SymbolWithPointSize(SymbolBolt, point_size);
    case omnibox::IconResourceIds::ACUTE:
      return SymbolWithPointSize(SymbolAcute, point_size);
    case omnibox::IconResourceIds::ATTACH_FILE:
      return SymbolWithPointSize(SymbolPaperclip, point_size);
    case omnibox::IconResourceIds::ADD_PHOTO_ALTERNATE:
      return SymbolWithPointSize(SymbolPhotoBadgePlus, point_size);
    case omnibox::IconResourceIds::TRAVEL_EXPLORE:
      return SymbolWithPointSize(SymbolDeepSearch, point_size);
    case omnibox::IconResourceIds::TASK_SPARK:
      return SymbolWithPointSize(SymbolTextSpark, point_size);
    case omnibox::IconResourceIds::DRAFT_SPARK:
      return SymbolWithPointSize(SymbolDocumentBadgeSpark, point_size);
    case omnibox::IconResourceIds::TIMER:
      return SymbolWithPointSize(SymbolClock, point_size);
    case omnibox::IconResourceIds::LENS_CAMERA:
      return SymbolWithPointSize(SymbolCameraLens, point_size);
    case omnibox::IconResourceIds::BANANA:
    case omnibox::IconResourceIds::IMAGE_CREATE:
      return SymbolWithPointSize(SymbolImageCreate, point_size);
    case omnibox::IconResourceIds::CHECK_SMALL:
      return SymbolWithPointSize(SymbolCheckmark, point_size);
    case omnibox::IconResourceIds::PHOTO_PRINTS:
      return SymbolWithPointSize(SymbolPhoto, point_size);
    case omnibox::IconResourceIds::PTM_TOOL: {
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
      NSString* image_name =
          point_size <= 16.0 ? kPTMTool16ptImage : kPTMTool20ptImage;
      UIImage* image = [UIImage imageNamed:image_name];
      return [image imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
#else
      return SymbolWithPointSize(SymbolSparkle, point_size);
#endif
    }
    case omnibox::IconResourceIds::DRIVE:
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
      return SymbolWithPointSize(SymbolGoogleDrive, point_size);
#else
      return SymbolWithPointSize(SymbolFolder, point_size);
#endif
    case omnibox::IconResourceIds::PLACE_WHITE:
    default:
      return nil;
  }
}
