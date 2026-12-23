// Test aid: posts genuine Cocoa events, so that the whole input path of SDL is exercised.
#import <Cocoa/Cocoa.h>
void real_mouse(double fx, double fy, int press) { // position as a fraction of the content area, from the top left
    NSWindow *w = [NSApp windows].firstObject; NSRect r = [w.contentView frame]; NSPoint p = NSMakePoint(fx * r.size.width, (1 - fy) * r.size.height); NSEventType t[] = {NSEventTypeMouseMoved, NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp};
    for (int i = 0; i < (press ? 3 : 1); i++) [NSApp postEvent:[NSEvent mouseEventWithType:t[i] location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:w.windowNumber context:nil eventNumber:0 clickCount:i ? 1 : 0 pressure:i == 1] atStart:NO];
}
void real_key(int code, int cmd) {
    NSWindow *w = [NSApp windows].firstObject; NSString *s = code == 53 ? @"\033" : code == 3 ? @"f" : @"\r";
    for (int d = 0; d < 2; d++) [NSApp postEvent:[NSEvent keyEventWithType:d ? NSEventTypeKeyUp : NSEventTypeKeyDown location:NSZeroPoint modifierFlags:cmd ? NSEventModifierFlagCommand : 0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:w.windowNumber context:nil characters:s charactersIgnoringModifiers:s isARepeat:NO keyCode:code] atStart:NO];
}
void real_info(void) { NSWindow *w = [NSApp windows].firstObject; NSRect r = w.frame; fprintf(stderr, "window %ld %gx%g key %d full %d\n", (long)w.windowNumber, r.size.width, r.size.height, w.isKeyWindow, (w.styleMask & NSWindowStyleMaskFullScreen) != 0); }
