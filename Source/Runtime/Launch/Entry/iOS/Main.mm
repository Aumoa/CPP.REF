#include "Launch.h"
#include "Internal/LogHistory.h"
#include "Log.h"
#include "PlatformApplication.h"
#include "MobileGraphics.h"
#import <QuartzCore/CADisplayLink.h>
#import <UIKit/UIKit.h>
#include <exception>
#include <filesystem>

@interface LibeViewController : UIViewController
{
    libe::ApplicationDesc m_application;
    libe::MobileGraphics m_graphics;
    libe::MobileFrameState m_frames;
    CADisplayLink* m_displayLink;
    BOOL m_active;
}
- (void)activate;
- (void)pause;
- (void)releaseGraphics;
- (void)disconnect;
@end

template<typename Callback>
static void Dispatch(LibeViewController* controller, Callback callback) noexcept
{
    try
    {
        callback();
        return;
    }
    catch (const std::exception& error)
    {
        libe::detail::LogException(u"Frame callback failed", error.what(), u"Launch");
        NSLog(@"libe Frame callback failed: %s", error.what());
    }
    catch (...)
    {
        libe::Log::Error(u"Unknown frame callback failure", u"Launch");
        NSLog(@"libe Unknown frame callback failure");
    }
    [controller disconnect];
}

@implementation LibeViewController
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.multipleTouchEnabled = YES;
}

- (void)handleTouches:(NSSet<UITouch*>*)touches phase:(libe::TouchPhase)phase
{
    Dispatch(self, [&]
    {
        UIView* view = self.view;
        const auto scale = view.traitCollection.displayScale;
        for (UITouch* touch in touches)
        {
            const auto point = [touch locationInView:view];
            m_frames.Touch(reinterpret_cast<uintptr_t>(touch), phase,
                static_cast<float>(point.x * scale), static_cast<float>(point.y * scale));
        }
    });
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self handleTouches:touches phase:libe::TouchPhase::Began];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self handleTouches:touches phase:libe::TouchPhase::Moved];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self handleTouches:touches phase:libe::TouchPhase::Ended];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self handleTouches:touches phase:libe::TouchPhase::Canceled];
}

- (void)stopDisplayLink
{
    [m_displayLink invalidate];
    m_displayLink = nil;
}

- (void)drawFrame
{
    if (!m_active)
    {
        return;
    }

    Dispatch(self, [&]
    {
        auto& platform = m_graphics.GetPlatform();
        if (!platform.HasWindow())
        {
            m_application = libe::GetApplicationDesc();
#if LIBE_WITH_ENGINE
            m_graphics.ContentRoot = std::filesystem::path(NSBundle.mainBundle.bundlePath.fileSystemRepresentation) / "Content";
#endif
            platform.AttachWindow(reinterpret_cast<uintptr_t>(self.view));
        }
        const auto surface = platform.GetWindowSurface();
        if (!surface.Width || !surface.Height)
        {
            [self stopDisplayLink];
            m_frames.Suspend();
            return;
        }

        if (m_graphics.Draw(m_application, surface, m_frames))
        {
            NSLog(@"libe Redraw %ux%u, Metal adapter: %s", surface.Width, surface.Height,
                m_graphics.GetInfo().AdapterName.c_str());
        }

        if (!m_displayLink)
        {
            m_displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(displayFrame:)];
            [m_displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        }
    });
}

- (void)displayFrame:(CADisplayLink*)link
{
    [self drawFrame];
}

- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    [self drawFrame];
}

- (void)activate
{
    m_active = YES;
    [self drawFrame];
}

- (void)pause
{
    m_active = NO;
    [self stopDisplayLink];
    Dispatch(self, [&]
    {
        m_frames.Suspend();
    });
}

- (void)releaseGraphics
{
    m_frames.Reset();
    [self pause];
    m_graphics.Shutdown();
}

- (void)disconnect
{
    [self releaseGraphics];
    m_graphics.GetPlatform().CloseWindow();
}

- (void)dealloc
{
    [self disconnect];
    [super dealloc];
}
@end

@interface LibeSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, retain) UIWindow* window;
@end

@implementation LibeSceneDelegate
@synthesize window = m_window;

- (LibeViewController*)controller
{
    return (LibeViewController*)self.window.rootViewController;
}

- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options
{
    self.window = [[[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene] autorelease];
    self.window.rootViewController = [[[LibeViewController alloc] init] autorelease];
    [self.window makeKeyAndVisible];
}

- (void)sceneDidBecomeActive:(UIScene*)scene
{
    libe::Log::Info(u"Active", u"Launch");
    NSLog(@"libe Active");
    [self.controller activate];
}

- (void)sceneWillResignActive:(UIScene*)scene
{
    [self.controller pause];
}

- (void)sceneDidEnterBackground:(UIScene*)scene
{
    [self.controller releaseGraphics];
    libe::Log::Info(u"Background", u"Launch");
    NSLog(@"libe Background");
}

- (void)sceneDidDisconnect:(UIScene*)scene
{
    [self.controller disconnect];
    self.window = nil;
}

- (void)dealloc
{
    [self.controller disconnect];
    [m_window release];
    [super dealloc];
}
@end

@interface LibeAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation LibeAppDelegate
- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options
{
    auto* configuration = [UISceneConfiguration configurationWithName:nil sessionRole:session.role];
    configuration.delegateClass = [LibeSceneDelegate class];
    return configuration;
}
@end

int main(int argc, char* argv[])
{
    @autoreleasepool
    {
        NSURL* library = [NSFileManager.defaultManager URLsForDirectory:NSLibraryDirectory inDomains:NSUserDomainMask].firstObject;
        if (library)
        {
            libe::detail::StartLogFile(std::filesystem::path(library.fileSystemRepresentation) /
                NSBundle.mainBundle.executablePath.lastPathComponent.fileSystemRepresentation);
        }
        libe::Log::Info(u"Application starting", u"Launch");
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([LibeAppDelegate class]));
    }
}
