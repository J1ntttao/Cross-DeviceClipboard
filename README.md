# 局域剪贴板 · Cross-Device Clipboard

基于 Qt Widgets 的局域网共享剪贴板，无需服务器或账号。主要验证环境：Windows、Qt 5.12.5、MinGW 7.3 64 位。

## 使用

1. 将 `dist/Cross-DeviceClipboard` **整个目录**复制到每台 Windows 电脑，运行其中的 `Cross-DeviceClipboard.exe`。不要只复制 EXE。
2. 让电脑连接同一网段的局域网，首次启动时允许应用通过 Windows 防火墙的**专用网络**。启动后通常数秒内自动发现并连接其他设备。
3. 在任意电脑复制文字、富文本或图片，其他已勾选且连接的电脑会更新系统剪贴板，可直接 `Ctrl+V` 粘贴。取消左侧设备勾选可停止与该设备的同步和文件收发。
4. 在“文件传输”页选择一个或多个文件，或把文件拖入窗口，会发送给全部勾选且在线的设备。接收文件保存在“设置”所示目录，默认 `下载/CrossDeviceClipboard`；可更改或直接打开目录。
5. 在“设置”勾选开机自启，即可在登录系统后后台启动。默认关闭窗口会留在系统托盘，托盘菜单可打开、暂停同步或退出。重复启动会唤起已有窗口。

顶部同步开关只暂停剪贴板收发，本机历史继续记录，文件传输仍可使用。恢复历史时点击“复制并同步”或双击记录；处于暂停状态时只更新本机。启动和设备重新上线时不会主动重放以前的剪贴板，下一次复制会正常同步。

## 已实现

- UDP 自动发现同网段设备，TCP 多设备连接、心跳、离线清理、断线自动重连。
- 系统剪贴板文字、HTML、PNG 图片同步；消息去重和回环抑制。
- 最多 **1000 条**本机持久化历史，自动删除最早条目；按内容预览前 240 字或来源设备搜索，支持恢复、删除、清空。
- 单文件最大 **10 GiB**，支持异步分块收发、发送队列、进度和原子保存。默认在接收文件的扩展名前添加 SHA-256 前 8 位，如 `报告_a1b2c3d4.pdf`。在“设置 → 接收文件名”中关闭后，新接收的文件保留原名。两种模式都校验完整的 SHA-256，重名时自动加序号，如 `报告 (1).pdf`。
- 当前用户开机自启，系统托盘、设备重命名和偏好保存。无需管理员权限修改自启配置。

## 边界

- 适用于**可信局域网**，当前没有加密或身份认证，新发现的设备默认加入同步。请在不希望共享剪贴板时暂停同步或退出应用。
- 支持 RFC1918 私有 IPv4 和 IPv4 链路本地地址，按网卡子网掩码匹配；不跨网段，不支持 IPv6。访客 Wi-Fi/AP 隔离、VPN 路由或防火墙可能阻止发现。
- UDP 发现端口为 `45454`，TCP 优先使用 `45455`；端口占用时选择可用端口并通过发现报文公告。建议按程序放行专用网络，而非只放行固定 TCP 端口。
- 单条剪贴板 JSON 帧最大 16 MiB；图片边长不超过 8192，像素总量不超过 16 × 1024 × 1024。文件复制产生的 URL 剪贴板不自动发送文件，请使用文件传输入口；文件夹请先压缩。
- 历史在本机以明文保存，Windows 通常位于 `%LOCALAPPDATA%/CrossDeviceClipboard/CrossDeviceClipboard/history`。历史负载独立存储，UI 仅加载元数据；数量上限不等于磁盘容量上限。
- 自启绑定当前 EXE 路径；移动程序后重新开启自启。macOS/Linux 自启实现已提供，但尚未在这些系统验证；Qt5 在 macOS 的后台剪贴板检测有平台限制。

## 构建

Qt Creator 打开 `Cross-DeviceClipboard.pro`，选择桌面 Qt kit 后构建。需要 `Core`、`Gui`、`Widgets`、`Network` 模块。

在已配置 Qt/MinGW PATH 的 PowerShell 中：

```powershell
New-Item -ItemType Directory build -Force
Set-Location build
qmake ../Cross-DeviceClipboard.pro 'CONFIG+=release' 'CONFIG-=debug'
mingw32-make -j4
windeployqt --release --no-translations release/Cross-DeviceClipboard.exe
```

也提供 CMake（3.16+）：设置 `CMAKE_PREFIX_PATH` 为 Qt 安装目录后运行 `cmake -S . -B build-cmake`、`cmake --build build-cmake --config Release`。CMake 会为 Qt6 选择 C++17；本次实际构建验证使用 qmake/Qt5。

测试运行方式见 [tests/README.md](tests/README.md)。测试使用离屏剪贴板和隔离数据目录，不修改用户真实剪贴板或登录自启项。

本次验证：Release 完整构建通过；剪贴板 11 项和网络 3 项 QtTest 结果全部通过（含初始化/清理）；同机三节点使用真实网卡广播与 TCP，双端文件 SHA-256 一致；中文三个页面和最小窗口已离屏渲染检查。发布 EXE 在移除 Qt/MinGW PATH 后执行 `--version` 成功，依赖已随目录打包。真实多电脑及系统登录自启仍需在对应设备环境验证。

协议设计见 [设计文档](docs/superpowers/specs/2026-09-07-lan-clipboard-design.md)。平台 API 依据 Qt 官方文档：[QClipboard](https://doc.qt.io/archives/qt-5.15/qclipboard.html)、[QUdpSocket](https://doc.qt.io/archives/qt-5.15/qudpsocket.html)、[QSaveFile](https://doc.qt.io/archives/qt-5.15/qsavefile.html)。
