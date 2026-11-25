import UIKit

@UIApplicationMain
class AppDelegate: UIResponder, UIApplicationDelegate {
    var window: UIWindow?

    func application(_ application: UIApplication,
                     didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?) -> Bool {
        mb_crumb("didFinishLaunching")
        let w = UIWindow(frame: UIScreen.main.bounds)
        mb_crumb("window")
        w.backgroundColor = .black
        let hv = HostsVC()
        mb_crumb("HostsVC init")
        let control = UINavigationController(rootViewController: hv)
        mb_crumb("nav")
        #if MIRROR_CLIENT_ONLY
        w.rootViewController = control
        #else
        control.tabBarItem = AppDelegate.tab("Control", "tab-control", 0)
        mb_crumb("tabitem")
        let hvc = HostVC()
        mb_crumb("HostVC init")
        let host = UINavigationController(rootViewController: hvc)
        host.tabBarItem = AppDelegate.tab("This device", "tab-device", 1)
        let tabs = UITabBarController()
        mb_crumb("tabs")
        tabs.viewControllers = [control, host]
        w.rootViewController = tabs
        #endif
        mb_crumb("window built")
        w.makeKeyAndVisible()
        mb_crumb("visible")
        window = w
        return true
    }

    /// Tab item from a mask; iOS 7+ also gets the filled variant when selected (iOS 6 draws its own glow).
    static func tab(_ title: String, _ icon: String, _ tag: Int) -> UITabBarItem {
        let item = UITabBarItem(title: title, image: Icon.bar(icon), tag: tag)
        if Icon.modernBars { item.selectedImage = Icon.bar(icon + "-on") }
        return item
    }
}
