// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_VIEW_DATA_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_VIEW_DATA_H_

#import <UIKit/UIKit.h>

@class ActorFormSuggestion;
@class IntelligenceHeaderItem;

// Supported layout styles for the actuation worklog item.
enum class ActuationWorklogItemStyle {
  // Simple style with a dot indicator on the left and a title.
  kSimple,
  // Labeled style with an icon in a circle, and a title/subtitle next to it.
  kLabeled,
  // Card style with an icon in a circle, and the title/subtitle inside a card
  // container. Optionally contains an `ActuationWorklogAccessoryItem`.
  kCard,
  // Freeform text-only style (e.g. a question or clarification) spanning the
  // full width, without any timeline decoration (no dot, icon or connector).
  kFreeform,
  // Labeled timeline row (icon and title) followed by the subtitle as
  // `kFreeform` text, e.g. a clarification question. Links connectors above
  // but not below, as they would cross the text.
  kLabeledFreeform,
};

// View data object describing a nested accessory card inside an actuation
// worklog card item.
@interface ActuationWorklogAccessoryItem : NSObject

// Icon image.
@property(nonatomic, strong, readonly) UIImage* icon;

// Primary title text.
@property(nonatomic, copy, readonly) NSString* title;

// Optional subtitle text.
@property(nonatomic, copy, readonly) NSString* subtitle;

// Optional detail text (e.g. expiration date).
@property(nonatomic, copy, readonly) NSString* detailText;

// Whether to show a trailing chevron.
@property(nonatomic, assign, readonly) BOOL hasChevron;

// Designated initializer.
- (instancetype)initWithIcon:(UIImage*)icon
                       title:(NSString*)title
                    subtitle:(NSString*)subtitle
                  detailText:(NSString*)detailText
                  hasChevron:(BOOL)hasChevron NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

// View data object describing a node in the actuation worklog.
@interface ActuationWorklogItem : NSObject

// Title text.
@property(nonatomic, copy, readonly) NSString* title;

// Optional subtitle text.
@property(nonatomic, copy, readonly) NSString* subtitle;

// Optional icon image.
@property(nonatomic, strong, readonly) UIImage* icon;

// The layout style of this node.
@property(nonatomic, assign, readonly) ActuationWorklogItemStyle style;

// Optional accessory item (only used when style ==
// ActuationWorklogItemStyle::kCard).
@property(nonatomic, strong, readonly)
    ActuationWorklogAccessoryItem* accessoryItem;

// Designated initializer.
- (instancetype)initWithTitle:(NSString*)title
                     subtitle:(NSString*)subtitle
                         icon:(UIImage*)icon
                        style:(ActuationWorklogItemStyle)style
                accessoryItem:(ActuationWorklogAccessoryItem*)accessoryItem
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithTitle:(NSString*)title
                     subtitle:(NSString*)subtitle
                         icon:(UIImage*)icon
                        style:(ActuationWorklogItemStyle)style;

- (instancetype)init NS_UNAVAILABLE;

#pragma mark - Factory Constructors

// Creates a simple timeline step with a dot indicator.
+ (instancetype)simpleItemWithTitle:(NSString*)title;

// Creates a labeled timeline step.
+ (instancetype)labeledItemWithTitle:(NSString*)title
                            subtitle:(NSString*)subtitle
                                icon:(UIImage*)icon;

// Creates a card layout step without an accessory item.
+ (instancetype)cardItemWithTitle:(NSString*)title
                         subtitle:(NSString*)subtitle
                             icon:(UIImage*)icon;

// Creates a card layout step with a nested accessory item.
+ (instancetype)cardItemWithTitle:(NSString*)title
                         subtitle:(NSString*)subtitle
                             icon:(UIImage*)icon
                    accessoryItem:(ActuationWorklogAccessoryItem*)accessoryItem;

// Creates a freeform text-only item without timeline decoration. `text` is
// exposed through `title`.
+ (instancetype)freeformItemWithText:(NSString*)text;

// Creates a labeled timeline row with `title` and `icon`, followed by freeform
// `text`. `text` is exposed through `subtitle` and must be non-empty.
+ (instancetype)labeledFreeformItemWithTitle:(NSString*)title
                                        text:(NSString*)text
                                        icon:(UIImage*)icon;

@end

// View data object describing an actor tool chip in the actuation worklog.
@interface ActuationWorklogChip : NSObject

// The text displayed on the chip.
@property(nonatomic, copy, readonly) NSString* text;

// The icon displayed on the chip.
@property(nonatomic, strong, readonly) UIImage* icon;

// Designated initializer.
- (instancetype)initWithText:(NSString*)text
                        icon:(UIImage*)icon NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

// Presentation modes of the actuation worklog.
typedef NS_ENUM(NSInteger, ActuationWorklogDisplayMode) {
  // Only the header is visible.
  ActuationWorklogDisplayModeMinimized,
  // The header and the current step are visible.
  ActuationWorklogDisplayModeCompact,
  // Only the header is visible, as the full worklog is shown inline in Gemini
  // responses.
  ActuationWorklogDisplayModeExpanded,
};

// Visual layouts for an interactive intervention in the actuation worklog.
enum class ActuationInterventionType {
  // Card with `title`, optional `subtitle`, and a single action button.
  kCard,
  // Row of one or two action buttons, without `title` or `subtitle`.
  kRow,
  // Column of one to three action buttons, without `title` or `subtitle`.
  kColumn,
  // Text input for the user's answer, without `title`, `subtitle` or `actions`.
  kInput,
};

// Identifiers of the actions of an `ActuationInterventionData`.
enum class InterventionActionIdentifier : NSInteger {
  // Continue the current task.
  kContinue,
  // Decline the proposed action.
  kDecline,
  // "Allow this suggestion" action.
  kAllow,
  // "Manually enter" or "Manual sign in" action.
  kManuallyEnter,
  // "Answer" action, revealing the text input of a clarification.
  kAnswer,
  // "Take over task" action, unlocking controlled tabs for user takeover.
  kTakeOver,
  // "End task" action, stopping the current task permanently.
  kEndTask,
};

// View data object describing an action of an `ActuationInterventionData`.
@interface ActuationInterventionAction : NSObject

// Identifier passed back when the action is triggered.
@property(nonatomic, assign, readonly) InterventionActionIdentifier identifier;

// Title of the button triggering the action.
@property(nonatomic, copy, readonly) NSString* title;

// Shorter `title` for buttons with less room, e.g. in the minimized header.
// Defaults to `title`.
@property(nonatomic, copy, readonly) NSString* shortTitle;

// Optional icon leading `title`, only displayed on primary buttons.
@property(nonatomic, strong, readonly) UIImage* icon;

// Designated initializer.
- (instancetype)initWithIdentifier:(InterventionActionIdentifier)identifier
                             title:(NSString*)title
                        shortTitle:(NSString*)shortTitle
                              icon:(UIImage*)icon NS_DESIGNATED_INITIALIZER;

// Convenience initializer for an action without `shortTitle`.
- (instancetype)initWithIdentifier:(InterventionActionIdentifier)identifier
                             title:(NSString*)title
                              icon:(UIImage*)icon;

// Convenience initializer for an action without icon.
- (instancetype)initWithIdentifier:(InterventionActionIdentifier)identifier
                             title:(NSString*)title;

- (instancetype)init NS_UNAVAILABLE;

@end

// View data object describing an intervention in the actuation worklog.
@interface ActuationInterventionData : NSObject

// The visual layout type of the intervention.
@property(nonatomic, assign, readonly) ActuationInterventionType type;

// Optional title text (mandatory if `type == kCard`).
@property(nonatomic, copy, readonly) NSString* title;

// Optional subtitle text (used if `type == kCard`).
@property(nonatomic, copy, readonly) NSString* subtitle;

// Actions of the intervention, in display order. Empty only if
// `type == kInput`.
@property(nonatomic, copy, readonly)
    NSArray<ActuationInterventionAction*>* actions;

// Optional placeholder text (used if `type == kInput`). Normalizes empty
// strings to `nil`, in which case the input uses a default placeholder.
@property(nonatomic, copy, readonly) NSString* placeholder;

- (instancetype)init NS_UNAVAILABLE;

#pragma mark - Factory Constructors

// Creates a card layout intervention with a single `action`.
+ (instancetype)cardItemWithTitle:(NSString*)title
                         subtitle:(NSString*)subtitle
                           action:(ActuationInterventionAction*)action;

// Creates an intervention with a row of one or two `actions`, in display order.
+ (instancetype)rowItemWithActions:
    (NSArray<ActuationInterventionAction*>*)actions;

// Creates an intervention with a column of one to three `actions`, in display
// order.
+ (instancetype)columnItemWithActions:
    (NSArray<ActuationInterventionAction*>*)actions;

// Creates an intervention with a text input for the user's answer, using the
// default placeholder.
+ (instancetype)inputItem;

// Creates an intervention with a text input for the user's answer and an
// optional `placeholder`.
+ (instancetype)inputItemWithPlaceholder:(NSString*)placeholder;

@end

// View data object describing the content and primary button displayed in the
// actuation header.
@interface ActuationHeaderContent : NSObject

// Main title text.
@property(nonatomic, copy, readonly) NSString* title;

// Optional subtitle text displayed below `title`.
@property(nonatomic, copy, readonly) NSString* subtitle;

// Primary button of the header, if any.
@property(nonatomic, strong, readonly) IntelligenceHeaderItem* primaryItem;

// Buttons displayed before `primaryItem`, in display order, if any.
@property(nonatomic, copy, readonly)
    NSArray<IntelligenceHeaderItem*>* secondaryItems;

// Action of the pending intervention triggered by the intervention action item
// of `secondaryItems`, if any.
@property(nonatomic, strong, readonly)
    ActuationInterventionAction* interventionAction;

// Designated initializer.
- (instancetype)initWithTitle:(NSString*)title
                     subtitle:(NSString*)subtitle
                  primaryItem:(IntelligenceHeaderItem*)primaryItem
               secondaryItems:(NSArray<IntelligenceHeaderItem*>*)secondaryItems
           interventionAction:(ActuationInterventionAction*)interventionAction
    NS_DESIGNATED_INITIALIZER;

// Convenience initializer without `interventionAction`.
- (instancetype)initWithTitle:(NSString*)title
                     subtitle:(NSString*)subtitle
                  primaryItem:(IntelligenceHeaderItem*)primaryItem
               secondaryItems:(NSArray<IntelligenceHeaderItem*>*)secondaryItems;

// Convenience initializer without `secondaryItems`.
- (instancetype)initWithTitle:(NSString*)title
                     subtitle:(NSString*)subtitle
                  primaryItem:(IntelligenceHeaderItem*)primaryItem;

- (instancetype)init NS_UNAVAILABLE;

@end

// View data object describing the header content to display in each
// `ActuationWorklogDisplayMode`.
@interface ActuationHeaderContentVariants : NSObject

// Designated initializer.
- (instancetype)initWithMinimizedContent:(ActuationHeaderContent*)minimized
                          compactContent:(ActuationHeaderContent*)compact
                         expandedContent:(ActuationHeaderContent*)expanded
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Returns the content to display in `mode`.
- (ActuationHeaderContent*)contentForDisplayMode:
    (ActuationWorklogDisplayMode)mode;

@end

// View data object describing an entry of the actuation worklog. The same
// instance is kept across states, so views can find what changed by pointer.
@interface ActuationWorklogEntry : NSObject

// Item displayed for the entry.
@property(nonatomic, strong, readonly) ActuationWorklogItem* item;

// Chip of the tool executed for the entry, if any.
@property(nonatomic, strong, readonly) ActuationWorklogChip* chip;

// Designated initializer.
- (instancetype)initWithItem:(ActuationWorklogItem*)item
                        chip:(ActuationWorklogChip*)chip
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

// Immutable snapshot of the actuation worklog of a task, built once and
// rendered by every UI observing the task.
@interface ActuationWorklogState : NSObject

// Whether actuation is actively executing. While it is, the last entry is the
// step in progress.
@property(nonatomic, assign, readonly, getter=isActuationActive)
    BOOL actuationActive;

// Whether the task has reached a terminal state (finished, failed, or
// cancelled) and will not produce further updates.
@property(nonatomic, assign, readonly, getter=isTerminal) BOOL terminal;

// Header content to display in each display mode.
@property(nonatomic, strong, readonly)
    ActuationHeaderContentVariants* headerContent;

// Entries of the worklog, in display order.
@property(nonatomic, copy, readonly) NSArray<ActuationWorklogEntry*>* entries;

// Pending intervention, if any.
@property(nonatomic, strong, readonly) ActuationInterventionData* intervention;

// Suggestions selectable for `suggestionsEntry`, if any.
// TODO(crbug.com/584701116): Replace `ActorFormSuggestion` with a UI-layer
// view data type so this header doesn't depend on `actor/tools/model/`. Also
// consolidate with `selectedSuggestionIndex`.
@property(nonatomic, copy, readonly) NSArray<ActorFormSuggestion*>* suggestions;

// Index of the currently selected suggestion in `suggestions`, or `NSNotFound`
// if `suggestions` is `nil`.
@property(nonatomic, assign, readonly) NSInteger selectedSuggestionIndex;

// Entry for which `suggestions` are selectable. `nil` if `suggestions` is.
@property(nonatomic, strong, readonly) ActuationWorklogEntry* suggestionsEntry;

// Designated initializer. `headerContent` and `entries` must be set.
// A terminal state must not have `actuationActive` set. `suggestions` and
// `suggestionsEntry` must both be `nil` or both be set, `suggestions` must not
// be empty, and `selectedSuggestionIndex` must be a valid index in
// `suggestions` when set or `NSNotFound` when `nil`.
- (instancetype)
    initWithActuationActive:(BOOL)actuationActive
                   terminal:(BOOL)terminal
              headerContent:(ActuationHeaderContentVariants*)headerContent
                    entries:(NSArray<ActuationWorklogEntry*>*)entries
               intervention:(ActuationInterventionData*)intervention
                suggestions:(NSArray<ActorFormSuggestion*>*)suggestions
    selectedSuggestionIndex:(NSInteger)selectedSuggestionIndex
           suggestionsEntry:(ActuationWorklogEntry*)suggestionsEntry
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_VIEW_DATA_H_
