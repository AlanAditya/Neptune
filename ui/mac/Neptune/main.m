//
//  main.m
//  Neptune
//
//  Created by Aditya Dudeja on 26/08/26.
//

#import <Cocoa/Cocoa.h>
#import "AppDelegate.h"

// Held statically: NSApplication.delegate is not a strong reference, and
// nothing else keeps this instance alive after main() sets it up.
static AppDelegate *sharedAppDelegate;

int main(int argc, const char * argv[]) {
    @autoreleasepool {
        sharedAppDelegate = [[AppDelegate alloc] init];
        [NSApplication sharedApplication].delegate = sharedAppDelegate;
    }
    return NSApplicationMain(argc, argv);
}
