// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "macos/MacNotice.h"

#import <Foundation/Foundation.h>
#import <UserNotifications/UserNotifications.h>

namespace mac {

void postNotice(const QString& title, const QString& body) {
    // UNUserNotificationCenter throws outside an application bundle.
    NSBundle* bundle = NSBundle.mainBundle;
    if (!bundle.bundleIdentifier || ![bundle.bundlePath hasSuffix:@".app"]) return;
    UNUserNotificationCenter* center = UNUserNotificationCenter.currentNotificationCenter;
    NSString* t = title.toNSString();
    NSString* b = body.toNSString();
    [center requestAuthorizationWithOptions:(UNAuthorizationOptionAlert | UNAuthorizationOptionSound)
                          completionHandler:^(BOOL granted, NSError*) {
                              if (!granted) return;
                              UNMutableNotificationContent* content = [[UNMutableNotificationContent alloc] init];
                              content.title = t;
                              content.body = b;
                              content.sound = UNNotificationSound.defaultSound;
                              UNNotificationRequest* request = [UNNotificationRequest requestWithIdentifier:NSUUID.UUID.UUIDString
                                                                                                    content:content
                                                                                                    trigger:nil];
                              [center addNotificationRequest:request withCompletionHandler:nil];
                          }];
}

}  // namespace mac
