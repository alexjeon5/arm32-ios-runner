// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#include "adapters/atlan/app_update.hpp"

// The app's update check as the launcher has it (adapters/atlan/app_update.hpp). The address comes from the app's
// Info.plist (AtlanUpdateBaseURL, put in when the app is packaged); without it everything here stays off and
// `enabled` is NO. The document is read when the store is first used, when the app becomes active (at most every
// few minutes) and on request; the last one read is kept in Application Support, so a newer release found in an
// earlier run is known at once at the next start. Nothing waits for it. Main thread only.
extern NSNotificationName const AppUpdateDidChange;

typedef NS_ENUM(NSInteger, AppUpdateCheck) {
    AppUpdateCheckNone,       // not checked in this run
    AppUpdateCheckRunning,
    AppUpdateCheckCurrent,    // the running build is the newest
    AppUpdateCheckAvailable,  // `release` is newer
    AppUpdateCheckNoInfo,     // the address has no release document
    AppUpdateCheckFailed,
};

@interface AppUpdateStore : NSObject
@property(class, readonly) AppUpdateStore* shared;
@property(nonatomic, readonly) BOOL enabled;
@property(nonatomic, readonly) AppUpdateCheck check;
// The release that is newer than the running build, or nullptr.
@property(nonatomic, readonly) const atlan::shell::AppRelease* release;
// There is a newer release and the user has not put it off within the last day: the launcher shows the notice.
@property(nonatomic, readonly) BOOL offered;
// The app runs inside LiveContainer, which can install the release itself.
@property(nonatomic, readonly) BOOL insideLiveContainer;
// The running build, e.g. "0.1.0 (abc1234)".
@property(nonatomic, readonly) NSString* installedLabel;
- (void)checkNow;
- (void)postpone;    // the notice was answered with "later"
- (void)offerAgain;  // show the notice although it was put off
// Hands the release to LiveContainer when inside it, else opens the IPA's address in the browser.
- (void)install;
@end
