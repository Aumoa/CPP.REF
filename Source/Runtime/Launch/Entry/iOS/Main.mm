#include "Launch.h"
#include "PlatformApplication.h"
#include "RhiDevice.h"
#include "RhiSwapchain.h"
#import <UIKit/UIKit.h>
#include <exception>
#include <stdexcept>

@interface LibeViewController : UIViewController
{
    libe::ApplicationDesc m_application;
    libe::PlatformApplication m_platform;
    libe::RhiDevice m_device;
    libe::RhiSwapchain m_swapchain;
    BOOL m_active;
}
- (void)activate;
- (void)pause;
- (void)releaseGraphics;
- (void)disconnect;
@end

@implementation LibeViewController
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
            if (!m_application.Render)
            {
                throw std::logic_error("The iOS application must supply a render callback.");
            }
            m_platform.AttachWindow(reinterpret_cast<uintptr_t>(self.view));
        }
        const auto surface = m_platform.GetWindowSurface();
        if (!surface.Width || !surface.Height)
        {
            return;
        }

        if (!m_device.IsInitialized())
        {
            m_device.Initialize(surface);
            m_swapchain.Initialize(m_device);
            NSLog(@"libe Metal adapter: %s", m_device.GetInfo().AdapterName.c_str());
        }
        m_application.Render(m_swapchain, surface);
        NSLog(@"libe Redraw %ux%u", surface.Width, surface.Height);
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
}

- (void)releaseGraphics
{
    [self pause];
    m_swapchain.Shutdown();
    m_device.Shutdown();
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
