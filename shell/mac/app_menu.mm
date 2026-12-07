#import "app_menu.h"

static void InstallAppMenu(NSMenuItem* app_item, NSString* app_name) {
  NSMenu* app_menu = [[NSMenu alloc] init];
  NSMenuItem* about_item = [[NSMenuItem alloc] initWithTitle:[@"关于 " stringByAppendingString:app_name]
                                                      action:@selector(showAboutPanel:)
                                               keyEquivalent:@""];
  [app_menu addItem:about_item];
  [app_menu addItem:[NSMenuItem separatorItem]];
  [app_menu addItemWithTitle:[@"隐藏 " stringByAppendingString:app_name]
                      action:@selector(hide:)
               keyEquivalent:@"h"];
  [app_menu addItem:[NSMenuItem separatorItem]];
  [app_menu addItemWithTitle:[@"退出 " stringByAppendingString:app_name]
                      action:@selector(terminate:)
               keyEquivalent:@"q"];
  [app_item setSubmenu:app_menu];
}

static void InstallFileMenu(NSMenu* menubar, XiaotuPrintHandler* print_handler) {
  NSMenuItem* file_item = [[NSMenuItem alloc] init];
  [menubar addItem:file_item];
  NSMenu* file_menu = [[NSMenu alloc] initWithTitle:@"文件"];
  NSMenuItem* print_item = [[NSMenuItem alloc] initWithTitle:@"打印…"
                                                     action:@selector(printDocument:)
                                              keyEquivalent:@"p"];
  [print_item setTarget:print_handler];
  [file_menu addItem:print_item];
  [file_item setSubmenu:file_menu];
}

static void InstallEditMenu(NSMenu* menubar) {
  NSMenuItem* edit_item = [[NSMenuItem alloc] init];
  [menubar addItem:edit_item];
  NSMenu* edit_menu = [[NSMenu alloc] initWithTitle:@"编辑"];
  // target 留空，交给响应者链，焦点在 WKWebView 输入框时也能生效。
  [edit_menu addItemWithTitle:@"撤销" action:@selector(undo:) keyEquivalent:@"z"];
  [edit_menu addItemWithTitle:@"重做" action:@selector(redo:) keyEquivalent:@"Z"];
  [edit_menu addItem:[NSMenuItem separatorItem]];
  [edit_menu addItemWithTitle:@"剪切" action:@selector(cut:) keyEquivalent:@"x"];
  [edit_menu addItemWithTitle:@"复制" action:@selector(copy:) keyEquivalent:@"c"];
  [edit_menu addItemWithTitle:@"粘贴" action:@selector(paste:) keyEquivalent:@"v"];
  [edit_menu addItemWithTitle:@"全选" action:@selector(selectAll:) keyEquivalent:@"a"];
  [edit_item setSubmenu:edit_menu];
}

static void InstallWindowMenu(NSMenu* menubar) {
  NSMenuItem* window_item = [[NSMenuItem alloc] init];
  [menubar addItem:window_item];
  NSMenu* window_menu = [[NSMenu alloc] initWithTitle:@"窗口"];
  [window_menu addItemWithTitle:@"最小化"
                         action:@selector(performMiniaturize:)
                  keyEquivalent:@"m"];
  [window_menu addItemWithTitle:@"关闭"
                         action:@selector(performClose:)
                  keyEquivalent:@"w"];
  [window_item setSubmenu:window_menu];
  [NSApp setWindowsMenu:window_menu];
}

void XiaotuInstallMainMenu(NSString* app_name, XiaotuPrintHandler* print_handler) {
  NSMenu* menubar = [[NSMenu alloc] init];
  NSMenuItem* app_item = [[NSMenuItem alloc] init];
  [menubar addItem:app_item];
  [NSApp setMainMenu:menubar];
  InstallAppMenu(app_item, app_name);
  InstallFileMenu(menubar, print_handler);
  InstallEditMenu(menubar);
  InstallWindowMenu(menubar);
}
