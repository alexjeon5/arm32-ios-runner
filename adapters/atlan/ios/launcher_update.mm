// SPDX-License-Identifier: GPL-2.0-or-later
#import "launcher_update.h"
#import <UIKit/UIKit.h>
#include <cstdlib>
#include <optional>
#include <string>

NSNotificationName const AppUpdateDidChange = @"AppUpdateDidChange";

namespace {
constexpr NSTimeInterval fetch_timeout = 15, refresh_interval = 300, postpone_interval = 24 * 60 * 60;
NSString* const keyPostponedCommit = @"update.postponedCommit";
NSString* const keyPostponedAt = @"update.postponedAt";

NSString* infoString(NSString* key) {
    id value = [NSBundle.mainBundle objectForInfoDictionaryKey:key];
    return [value isKindOfClass:NSString.class] ? value : @"";
}

NSURL* cacheURL() {
    NSURL* folder = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    [NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];
    return [folder URLByAppendingPathComponent:@"app_update.json"];
}

std::optional<atlan::shell::AppRelease> parse(NSData* data) {
    if (!data) return std::nullopt;
    std::string why;
    auto release = atlan::shell::parse_app_release(std::string_view(static_cast<const char*>(data.bytes), data.length), why);
    if (!release) NSLog(@"update: document rejected: %s", why.c_str());
    return release;
}
}

@implementation AppUpdateStore {
    std::string _base;  // empty: the check is off
    atlan::shell::InstalledBuild _installed;
    std::optional<atlan::shell::AppRelease> _release;  // only a newer one is kept
    BOOL _fetching;
    NSDate* _lastAttempt;
}

+ (AppUpdateStore*)shared {
    static AppUpdateStore* store;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ store = [AppUpdateStore new]; });
    return store;
}

- (instancetype)init {
    if ((self = [super init])) {
        _base = atlan::shell::update_base(infoString(@"AtlanUpdateBaseURL").UTF8String ?: "");
        _installed = {infoString(@"AtlanBuildCommit").UTF8String ?: "", infoString(@"AtlanBuildDate").UTF8String ?: ""};
        if (!_base.empty()) {
            [self take:parse([NSData dataWithContentsOfURL:cacheURL()])];
            if (_release) _check = AppUpdateCheckAvailable;
            [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(becameActive)
                                                       name:UIApplicationDidBecomeActiveNotification object:nil];
            // Not from here: a check announces itself, and whoever listens asks for `shared`, which is still being made.
            dispatch_async(dispatch_get_main_queue(), ^{ [self fetch]; });
        }
    }
    return self;
}

- (BOOL)enabled { return !_base.empty(); }

- (const atlan::shell::AppRelease*)release { return _release ? &*_release : nullptr; }

- (BOOL)insideLiveContainer { return std::getenv("LC_HOME_PATH") != nullptr; }

- (NSString*)installedLabel {
    NSString* version = infoString(@"CFBundleShortVersionString");
    NSString* commit = infoString(@"AtlanBuildCommit");
    if (commit.length == 0) return version;
    return [NSString stringWithFormat:@"%@ (%@)", version, [commit substringToIndex:MIN(commit.length, (NSUInteger)7)]];
}

// Keeps the release when it is newer than the running build.
- (void)take:(std::optional<atlan::shell::AppRelease>)release {
    if (release && atlan::shell::is_newer_release(*release, _installed)) _release = std::move(release);
    else _release.reset();
}

- (BOOL)offered {
    if (!_release) return NO;
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    NSString* commit = [defaults stringForKey:keyPostponedCommit];
    if (!commit || commit.UTF8String != _release->commit) return YES;
    const NSTimeInterval since = NSDate.date.timeIntervalSince1970 - [defaults doubleForKey:keyPostponedAt];
    return since < 0 || since >= postpone_interval;
}

- (void)postpone {
    if (!_release) return;
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    [defaults setObject:[NSString stringWithUTF8String:_release->commit.c_str()] forKey:keyPostponedCommit];
    [defaults setDouble:NSDate.date.timeIntervalSince1970 forKey:keyPostponedAt];
    [self changed];
}

- (void)offerAgain {
    [NSUserDefaults.standardUserDefaults removeObjectForKey:keyPostponedCommit];
    [self changed];
}

- (void)changed {
    [NSNotificationCenter.defaultCenter postNotificationName:AppUpdateDidChange object:self];
}

- (void)becameActive {
    if (!_lastAttempt || -_lastAttempt.timeIntervalSinceNow >= refresh_interval) [self fetch];
}

- (void)checkNow { [self fetch]; }

// The address is private: it is never logged.
- (void)fetch {
    if (_fetching || _base.empty()) return;
    NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:atlan::shell::release_document_url(_base).c_str()]];
    if (!url) return;
    _fetching = YES;
    _lastAttempt = [NSDate date];
    _check = AppUpdateCheckRunning;
    [self changed];
    NSURLSessionConfiguration* configuration = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    configuration.timeoutIntervalForRequest = fetch_timeout;
    configuration.timeoutIntervalForResource = fetch_timeout;
    configuration.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
    NSURLSession* session = [NSURLSession sessionWithConfiguration:configuration];
    __weak AppUpdateStore* weakSelf = self;
    [[session dataTaskWithURL:url completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
        const NSInteger status = !error && [response isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse*)response).statusCode : 0;
        auto release = status == 200 ? parse(data) : std::nullopt;
        if (release) [data writeToURL:cacheURL() atomically:YES];
        else if (status == 404) [NSFileManager.defaultManager removeItemAtURL:cacheURL() error:nil];
        if (status != 200) NSLog(@"update: not read (%@)", error ? @(error.code) : @(status));
        dispatch_async(dispatch_get_main_queue(), ^{
            AppUpdateStore* strongSelf = weakSelf;
            if (!strongSelf) return;
            strongSelf->_fetching = NO;
            // A release that could not be read (no network, a server error) leaves the one already known in place.
            if (release || status == 404) [strongSelf take:release];
            strongSelf->_check = strongSelf->_release ? AppUpdateCheckAvailable
                               : status == 404        ? AppUpdateCheckNoInfo
                               : release              ? AppUpdateCheckCurrent
                                                      : AppUpdateCheckFailed;
            [strongSelf changed];
        });
    }] resume];
    [session finishTasksAndInvalidate];
}

- (void)install {
    if (!_release) return;
    const std::string target = self.insideLiveContainer
        ? atlan::shell::livecontainer_install_url(atlan::shell::release_manifest_url(_base, *_release))
        : atlan::shell::release_ipa_url(_base, *_release);
    NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:target.c_str()]];
    if (!url) return;
    [UIApplication.sharedApplication openURL:url options:@{} completionHandler:^(BOOL opened) {
        if (!opened) NSLog(@"update: the install link did not open");
    }];
}
@end
