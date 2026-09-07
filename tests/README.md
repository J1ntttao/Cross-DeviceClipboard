# 自动化验证

`tests.pro` 使用 QtTest 验证剪贴板同步和历史记录。需要与主程序一致的 Qt Widgets、Qt Network 和 Qt Test 模块。

在配置了 Qt 与 MinGW 的终端中，进入 `tests` 目录后执行：

```powershell
New-Item -ItemType Directory -Force build
Set-Location build
qmake ..\tests.pro CONFIG+=release CONFIG-=debug CONFIG-=debug_and_release
mingw32-make -j4
.\clipboard_tests.exe
```

测试程序在启动 QApplication 前强制使用 `offscreen` 平台，使用进程内部剪贴板，不读写桌面的真实剪贴板。每个用例使用唯一的 Qt 测试数据目录，QSettings 使用临时 INI 文件，不操作开机自启注册表项。

覆盖内容：

- 接收文本、HTML 和透明 PNG 图片，并且不会再次广播远端内容。
- 接收远端内容后立即复制本地内容，仍然正常广播。
- 重复事件 ID 不会重复应用，恢复历史会创建新 ID 且只广播一次。
- 连续接收 1005 条记录，保持最新 1000 条，重建管理器后仍能恢复历史内容。
- 拒绝未知类型、无效 ID、无效图片和类型错误的消息。
- 删除与清空记录，在重新启动管理器后仍然生效。

`network.pro` 是局域网集成测试。另建 `build-network` 目录，以相同方式将项目文件改为 `..\network.pro`，执行生成的 `network_tests.exe`。它需要有效的私有 IPv4 局域网接口，会启动三个隔离配置的测试节点，验证自动发现、多设备剪贴板广播、分块文件传输 SHA-256 校验、暂停同步、禁用设备和超大消息断开。测试节点会禁用意外发现的实际设备，测试文件仅写入临时目录。

`ui_smoke.pro` 可在 `build-ui` 目录构建，执行 `release/ui_smoke.exe screenshots`，会离屏渲染三个页面和最小尺寸窗口到指定目录。截图中的设备、历史和进度均为测试数据；Windows 离屏字体通过本机微软雅黑加载。主程序使用系统字体，无需附带字体文件。

2026-09-07 实测：Qt 5.12.5 / MinGW 7.3 64 位，剪贴板测试 11 passed、网络测试 3 passed，均为 0 failed、0 skipped（计数含 init/cleanup）。三节点运行于同一电脑，通过真实网卡广播发现及 TCP 收发。界面离屏渲染退出码为 0。尚未进行真实多台电脑测试，也未修改实际开机自启项。
