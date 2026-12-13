#include "Launch.h"
#include "PlatformApplication.h"
#include "MobileGraphics.h"
#import <QuartzCore/CADisplayLink.h>
#import <UIKit/UIKit.h>
#include <exception>

@interface LibeViewController : UIViewController
{
    libe::ApplicationDesc m_application;
    libe::PlatformApplication m_platform;
    libe::MobileGraphics m_graphics;
    CADisplayLink* m_displayLink;
    BOOL m_active;
}
- (void)activate;
- (void)pause;
- (void)releaseGraphics;
- (void)disconnect;
@end

@implementation LibeViewController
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

    try
    {
        if (!m_platform.HasWindow())
        {
            m_application = libe::GetApplicationDesc();
            m_platform.AttachWindow(reinterpret_cast<uintptr_t>(self.view));
        }
        const auto surface = m_platform.GetWindowSurface();
        if (!surface.Width || !surface.Height)
        {
            [self stopDisplayLink];
            return;
        }

        if (m_graphics.Draw(m_application, surface))
        {
            NSLog(@"libe Redraw %ux%u, Metal adapter: %s", surface.Width, surface.Height,
                m_graphics.GetInfo().AdapterName.c_str());
        }

        if (!m_displayLink)
        {
            m_displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(displayFrame:)];
            [m_displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        }
        return;
    }
    catch (const std::exception& error)
    {
        NSLog(@"libe Render failed: %s", error.what());
    }
    catch (...)
    {
        NSLog(@"libe Unknown render failure");
    }
    [self disconnect];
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
}

- (void)releaseGraphics
{
    [self pause];
    m_graphics.Shutdown();
}

- (void)disconnect
{
    [self releaseGraphics];
    m_platform.CloseWindow();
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
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([LibeAppDelegate class]));
    }
}
