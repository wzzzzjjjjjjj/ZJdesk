# Progress Log

## Session: 2026-12-09

- Windows Release 构建和 7 项选定 CTest 通过。Linux Release 构建和 6 项基础 CTest 通过，额外的完整桌面套件在 Xvfb 上超时。
- Windows 与 Linux 独立后台运行两项新增审批回归，覆盖默认行为、持久化、自动批准及桌面设置独立性。
- Android 模拟器通过历史回填、下拉排序去重、电脑隔离、路线共用历史，以及经 Tailscale 到 Linux 的错误码拒绝、自动批准、1080p 画面和断开码保留。
- 三个交付包已生成。Android v2 签名验证成功，Windows ZIP 内容及可执行文件哈希匹配，Linux AppImage 传输前后哈希匹配。
- Linux 额外桌面回归定位出 Xvfb 下光标嵌入状态和桌面像素细节断言失败。Android 到 Linux 实际收到键盘输入和鼠标移动，探针未记录点击按下和释放。无实体手机测试。
