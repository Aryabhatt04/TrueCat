#import <Cocoa/Cocoa.h>
#include <CoreGraphics/CoreGraphics.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/animator.h"
#include "core/cat_sprite.h"
#include "platform/macos/metrics.h"

namespace {

enum class CatSize { Small = 0, Medium = 1, Large = 2 };
enum class CatColor { White = 0, Black = 1, Orange = 2, Cyan = 3 };
enum class MetricMode { Cpu = 0, Gpu = 1, Fan = 2 };

uint32_t ApplyColorTint(uint32_t px, CatColor color) {
    if (color == CatColor::White) return px;
    const uint32_t a = (px >> 24) & 0xFF;
    if (a == 0) return 0;

    uint32_t r = (px >> 16) & 0xFF;
    uint32_t g = (px >> 8) & 0xFF;
    uint32_t b = px & 0xFF;

    switch (color) {
    case CatColor::Black:
        r /= 4;
        g /= 4;
        b /= 4;
        break;
    case CatColor::Orange:
        g = (g * 3) / 4;
        b /= 3;
        break;
    case CatColor::Cyan:
        r /= 3;
        break;
    default:
        break;
    }
    return (a << 24) | (r << 16) | (g << 8) | b;
}

} // namespace

@interface TrueCatView : NSView
@property (nonatomic, assign) CatColor catColor;
@property (nonatomic, assign) int frameIndex;
@property (nonatomic, copy) void (^onShowMenu)(NSEvent* event);
@property (nonatomic, copy) void (^onDragged)(NSPoint newOrigin);
@property (nonatomic, copy) void (^onSingleClick)(void);
@end

@implementation TrueCatView {
    std::vector<uint32_t> pixelBuffer_;
    bool isDragging_;
    NSPoint dragOffset_;
}

- (BOOL)isOpaque {
    return NO;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    (void)event;
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    const auto& src = cpu_cat::kCatFrames[static_cast<size_t>(self.frameIndex)];
    pixelBuffer_.resize(src.size());

    if (self.catColor == CatColor::White) {
        std::memcpy(pixelBuffer_.data(), src.data(), src.size() * sizeof(uint32_t));
    } else {
        for (size_t i = 0; i < src.size(); ++i) {
            pixelBuffer_[i] = ApplyColorTint(src[i], self.catColor);
        }
    }

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef provider = CGDataProviderCreateWithData(
        nullptr, pixelBuffer_.data(), pixelBuffer_.size() * sizeof(uint32_t), nullptr);

    // 0xAARRGGBB in little-endian matches PremultipliedFirst + ByteOrder32Host
    CGImageRef img = CGImageCreate(
        cpu_cat::kSpriteWidth,
        cpu_cat::kSpriteHeight,
        8,
        32,
        cpu_cat::kSpriteWidth * 4,
        cs,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host,
        provider,
        nullptr,
        false,
        kCGRenderingIntentDefault);

    if (img) {
        CGContextRef ctx = NSGraphicsContext.currentContext.CGContext;
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, self.bounds, img);
        CGImageRelease(img);
    }

    CGDataProviderRelease(provider);
    CGColorSpaceRelease(cs);
}

- (void)mouseDown:(NSEvent*)event {
    if (event.clickCount == 2) {
        isDragging_ = true;
        NSPoint screenLoc = [NSEvent mouseLocation];
        NSRect winFrame = self.window.frame;
        dragOffset_ = NSMakePoint(screenLoc.x - winFrame.origin.x,
                                  screenLoc.y - winFrame.origin.y);
    }
}

- (void)mouseDragged:(NSEvent*)event {
    (void)event;
    if (!isDragging_) return;
    NSPoint screenLoc = [NSEvent mouseLocation];
    NSPoint newOrigin = NSMakePoint(screenLoc.x - dragOffset_.x,
                                    screenLoc.y - dragOffset_.y);
    [self.window setFrameOrigin:newOrigin];
}

- (void)mouseUp:(NSEvent*)event {
    if (isDragging_) {
        isDragging_ = false;
        if (self.onDragged) {
            self.onDragged(self.window.frame.origin);
        }
    } else if (event.clickCount == 1 && self.onSingleClick) {
        self.onSingleClick();
    }
}

- (void)rightMouseDown:(NSEvent*)event {
    if (self.onShowMenu) {
        self.onShowMenu(event);
    }
}

@end

@interface TrueCatAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation TrueCatAppDelegate {
    NSWindow* window_;
    NSPanel* optionsPanel_;
    NSTimer* optionsIdleTimer_;
    NSButton* autoPosCheck_;
    TrueCatView* catView_;
    NSStatusItem* statusItem_;

    cpu_cat::CpuMonitor cpuMonitor_;
    cpu_cat::GpuMonitor gpuMonitor_;
    cpu_cat::FanMonitor fanMonitor_;
    cpu_cat::Animator animator_;

    CatSize catSize_;
    CatColor catColor_;
    MetricMode metricMode_;
    BOOL autoPosition_;
    BOOL clickToMinimize_;
    CGFloat savedX_;
    CGFloat savedY_;

    float currentLoad_;
    CFTimeInterval lastTick_;
}

- (NSSize)windowSizeFor:(CatSize)sz {
    // Convert baked 128px width into crisp macOS points
    const CGFloat aspect = static_cast<CGFloat>(cpu_cat::kSpriteHeight) /
                           static_cast<CGFloat>(cpu_cat::kSpriteWidth);
    CGFloat w = 64.0;
    if (sz == CatSize::Small) w = 44.0;
    else if (sz == CatSize::Large) w = 88.0;
    return NSMakeSize(w, std::round(w * aspect));
}

- (void)loadSettings {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    if ([d objectForKey:@"Size"] == nil) {
        catSize_ = CatSize::Medium;
        catColor_ = CatColor::White;
        metricMode_ = MetricMode::Cpu;
        autoPosition_ = YES;
        clickToMinimize_ = NO;
        savedX_ = 0;
        savedY_ = 0;
        [self saveSettings];
        return;
    }

    NSInteger sz = [d integerForKey:@"Size"];
    NSInteger col = [d integerForKey:@"Color"];
    NSInteger met = [d integerForKey:@"Metric"];
    catSize_ = static_cast<CatSize>((sz >= 0 && sz <= 2) ? sz : 1);
    catColor_ = static_cast<CatColor>((col >= 0 && col <= 3) ? col : 0);
    metricMode_ = static_cast<MetricMode>((met >= 0 && met <= 2) ? met : 0);
    autoPosition_ = [d boolForKey:@"AutoPos"];
    clickToMinimize_ = [d boolForKey:@"ClickMin"];
    savedX_ = [d doubleForKey:@"PosX"];
    savedY_ = [d doubleForKey:@"PosY"];
}

- (void)saveSettings {
    NSUserDefaults* d = [NSUserDefaults standardUserDefaults];
    [d setInteger:static_cast<NSInteger>(catSize_) forKey:@"Size"];
    [d setInteger:static_cast<NSInteger>(catColor_) forKey:@"Color"];
    [d setInteger:static_cast<NSInteger>(metricMode_) forKey:@"Metric"];
    [d setBool:autoPosition_ forKey:@"AutoPos"];
    [d setBool:clickToMinimize_ forKey:@"ClickMin"];
    [d setDouble:savedX_ forKey:@"PosX"];
    [d setDouble:savedY_ forKey:@"PosY"];
    [d synchronize];
}

- (void)updatePosition {
    NSSize sz = [self windowSizeFor:catSize_];
    NSPoint origin{};

    if (autoPosition_) {
        NSScreen* screen = [NSScreen mainScreen];
        NSRect vis = screen.visibleFrame;
        // Top-right just below the macOS menu bar
        origin.x = NSMaxX(vis) - sz.width - 12.0;
        origin.y = NSMaxY(vis) - sz.height - 6.0;
    } else {
        origin = NSMakePoint(savedX_, savedY_);
    }

    [window_ setFrame:NSMakeRect(origin.x, origin.y, sz.width, sz.height) display:YES];
    catView_.frame = NSMakeRect(0, 0, sz.width, sz.height);
}

- (void)resetOptionsIdleTimer {
    [optionsIdleTimer_ invalidate];
    __weak TrueCatAppDelegate* weakSelf = self;
    optionsIdleTimer_ = [NSTimer scheduledTimerWithTimeInterval:10.0
                                                        repeats:NO
                                                          block:^(NSTimer* t) {
        (void)t;
        TrueCatAppDelegate* strongSelf = weakSelf;
        if (strongSelf && strongSelf->optionsPanel_) {
            [strongSelf->optionsPanel_ close];
            strongSelf->optionsPanel_ = nil;
        }
    }];
}

- (void)windowDidResignKey:(NSNotification*)notification {
    if (notification.object == optionsPanel_) {
        [optionsIdleTimer_ invalidate];
        optionsIdleTimer_ = nil;
        [optionsPanel_ close];
        optionsPanel_ = nil;
    }
}

- (void)showOptionsPanelFromStatusBar:(BOOL)fromStatusBar {
    if (optionsPanel_) {
        [optionsPanel_ makeKeyAndOrderFront:nil];
        [self resetOptionsIdleTimer];
        return;
    }

    const CGFloat panelW = 240.0;
    const CGFloat panelH = 370.0;
    NSRect catFrame = window_.frame;
    CGFloat x = fromStatusBar ? ([NSEvent mouseLocation].x - panelW + 20.0) : catFrame.origin.x;
    CGFloat y = fromStatusBar ? ([NSEvent mouseLocation].y - panelH - 8.0) : (catFrame.origin.y - panelH - 6.0);

    NSRect vis = [NSScreen mainScreen].visibleFrame;
    if (x + panelW > NSMaxX(vis) - 8.0) x = NSMaxX(vis) - panelW - 8.0;
    if (x < NSMinX(vis) + 8.0) x = NSMinX(vis) + 8.0;
    if (y < NSMinY(vis) + 8.0) y = NSMinY(vis) + 8.0;

    optionsPanel_ = [[NSPanel alloc] initWithContentRect:NSMakeRect(x, y, panelW, panelH)
                                               styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                 backing:NSBackingStoreBuffered
                                                   defer:NO];
    optionsPanel_.title = @"TrueCat Options";
    optionsPanel_.level = NSScreenSaverWindowLevel + 1;
    optionsPanel_.delegate = self;

    NSView* root = optionsPanel_.contentView;
    auto addLabel = ^(NSString* text, CGFloat ly) {
        NSTextField* lbl = [NSTextField labelWithString:text];
        lbl.font = [NSFont boldSystemFontOfSize:12.0];
        lbl.frame = NSMakeRect(14, ly, 210, 18);
        [root addSubview:lbl];
    };

    CGFloat cy = panelH - 30.0;
    addLabel(@"Metric", cy);
    NSArray<NSString*>* metNames = @[@"CPU Usage", @"GPU Usage", @"Fan Speed / Temperature"];
    for (int i = 0; i < 3; ++i) {
        cy -= 22.0;
        NSButton* rb = [NSButton radioButtonWithTitle:metNames[i] target:self action:@selector(panelMetricChanged:)];
        rb.tag = i;
        rb.state = (static_cast<int>(metricMode_) == i) ? NSControlStateValueOn : NSControlStateValueOff;
        rb.frame = NSMakeRect(22, cy, 204, 18);
        [root addSubview:rb];
    }

    cy -= 28.0;
    addLabel(@"Size", cy);
    NSArray<NSString*>* szNames = @[@"Small", @"Medium", @"Large"];
    for (int i = 0; i < 3; ++i) {
        cy -= 22.0;
        NSButton* rb = [NSButton radioButtonWithTitle:szNames[i] target:self action:@selector(panelSizeChanged:)];
        rb.tag = i;
        rb.state = (static_cast<int>(catSize_) == i) ? NSControlStateValueOn : NSControlStateValueOff;
        rb.frame = NSMakeRect(22, cy, 204, 18);
        [root addSubview:rb];
    }

    cy -= 28.0;
    addLabel(@"Colour", cy);
    NSArray<NSString*>* colNames = @[@"White", @"Black", @"Orange", @"Cyan"];
    for (int i = 0; i < 4; ++i) {
        CGFloat rx = (i % 2 == 0) ? 22.0 : 124.0;
        if (i % 2 == 0) cy -= 22.0;
        NSButton* rb = [NSButton radioButtonWithTitle:colNames[i] target:self action:@selector(panelColorChanged:)];
        rb.tag = i;
        rb.state = (static_cast<int>(catColor_) == i) ? NSControlStateValueOn : NSControlStateValueOff;
        rb.frame = NSMakeRect(rx, cy, 96, 18);
        [root addSubview:rb];
    }

    cy -= 30.0;
    autoPosCheck_ = [NSButton checkboxWithTitle:@"Auto Top-Right Position" target:self action:@selector(panelAutoPosChanged:)];
    autoPosCheck_.state = autoPosition_ ? NSControlStateValueOn : NSControlStateValueOff;
    autoPosCheck_.frame = NSMakeRect(14, cy, 212, 20);
    [root addSubview:autoPosCheck_];

    cy -= 24.0;
    NSButton* minChk = [NSButton checkboxWithTitle:@"Click to Minimize Full-Screen" target:self action:@selector(panelClickMinChanged:)];
    minChk.state = clickToMinimize_ ? NSControlStateValueOn : NSControlStateValueOff;
    minChk.frame = NSMakeRect(14, cy, 212, 20);
    [root addSubview:minChk];

    cy -= 34.0;
    NSButton* quitBtn = [NSButton buttonWithTitle:@"Exit TrueCat" target:self action:@selector(quitApp:)];
    quitBtn.frame = NSMakeRect(14, cy, 212, 26);
    [root addSubview:quitBtn];

    [NSApp activateIgnoringOtherApps:YES];
    [optionsPanel_ makeKeyAndOrderFront:nil];
    [self resetOptionsIdleTimer];
}

- (void)panelMetricChanged:(NSButton*)sender {
    metricMode_ = static_cast<MetricMode>(sender.tag);
    [self saveSettings];
    [self resetOptionsIdleTimer];
}

- (void)panelSizeChanged:(NSButton*)sender {
    catSize_ = static_cast<CatSize>(sender.tag);
    [self updatePosition];
    [catView_ setNeedsDisplay:YES];
    [self saveSettings];
    [self resetOptionsIdleTimer];
}

- (void)panelColorChanged:(NSButton*)sender {
    catColor_ = static_cast<CatColor>(sender.tag);
    catView_.catColor = catColor_;
    [catView_ setNeedsDisplay:YES];
    [self saveSettings];
    [self resetOptionsIdleTimer];
}

- (void)panelAutoPosChanged:(NSButton*)sender {
    autoPosition_ = (sender.state == NSControlStateValueOn);
    [self updatePosition];
    [self saveSettings];
    [self resetOptionsIdleTimer];
}

- (void)panelClickMinChanged:(NSButton*)sender {
    clickToMinimize_ = (sender.state == NSControlStateValueOn);
    [self saveSettings];
    [self resetOptionsIdleTimer];
}

- (void)statusBarClicked:(id)sender {
    (void)sender;
    [self showOptionsPanelFromStatusBar:YES];
}

- (void)quitApp:(id)sender {
    (void)sender;
    [NSApp terminate:nil];
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    [self loadSettings];

    NSSize sz = [self windowSizeFor:catSize_];
    window_ = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, sz.width, sz.height)
                                          styleMask:NSWindowStyleMaskBorderless
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    window_.opaque = NO;
    window_.backgroundColor = NSColor.clearColor;
    window_.hasShadow = NO;
    window_.level = NSScreenSaverWindowLevel;
    window_.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                                 NSWindowCollectionBehaviorFullScreenAuxiliary;

    catView_ = [[TrueCatView alloc] initWithFrame:NSMakeRect(0, 0, sz.width, sz.height)];
    catView_.catColor = catColor_;
    catView_.frameIndex = 0;

    __weak TrueCatAppDelegate* weakSelf = self;
    catView_.onShowMenu = ^(NSEvent* event) {
        (void)event;
        TrueCatAppDelegate* strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf showOptionsPanelFromStatusBar:NO];
    };
    catView_.onDragged = ^(NSPoint newOrigin) {
        TrueCatAppDelegate* strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf->autoPosition_ = NO;
        strongSelf->savedX_ = newOrigin.x;
        strongSelf->savedY_ = newOrigin.y;
        if (strongSelf->autoPosCheck_) {
            strongSelf->autoPosCheck_.state = NSControlStateValueOff;
        }
        [strongSelf saveSettings];
    };
    catView_.onSingleClick = ^{
        TrueCatAppDelegate* strongSelf = weakSelf;
        if (!strongSelf || !strongSelf->clickToMinimize_) return;
        NSRunningApplication* front = [[NSWorkspace sharedWorkspace] frontmostApplication];
        if (front && ![front.bundleIdentifier isEqualToString:[NSBundle mainBundle].bundleIdentifier]) {
            [front hide];
        }
    };

    window_.contentView = catView_;
    [self updatePosition];
    [window_ orderFrontRegardless];

    // Menu bar status item
    statusItem_ = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
    statusItem_.button.title = @"🐾";
    statusItem_.button.target = self;
    statusItem_.button.action = @selector(statusBarClicked:);

    lastTick_ = CFAbsoluteTimeGetCurrent();

    [NSTimer scheduledTimerWithTimeInterval:(1.0 / 60.0)
                                     repeats:YES
                                       block:^(NSTimer* timer) {
        (void)timer;
        const CFTimeInterval now = CFAbsoluteTimeGetCurrent();
        const float dt = static_cast<float>(now - lastTick_);
        lastTick_ = now;
        animator_.Update(dt, currentLoad_);
        catView_.frameIndex = animator_.CurrentFrame();
        [catView_ setNeedsDisplay:YES];
    }];

    [NSTimer scheduledTimerWithTimeInterval:0.5
                                     repeats:YES
                                       block:^(NSTimer* timer) {
        (void)timer;
        switch (metricMode_) {
        case MetricMode::Cpu: currentLoad_ = cpuMonitor_.SampleUsage(); break;
        case MetricMode::Gpu: currentLoad_ = gpuMonitor_.SampleUsage(); break;
        case MetricMode::Fan: currentLoad_ = fanMonitor_.SampleUsage(); break;
        }
        if (autoPosition_) {
            [self updatePosition];
        }
    }];
}

@end

int main(int argc, const char* argv[]) {
    (void)argc;
    (void)argv;
    @autoreleasepool {
        NSApplication* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        TrueCatAppDelegate* delegate = [[TrueCatAppDelegate alloc] init];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
