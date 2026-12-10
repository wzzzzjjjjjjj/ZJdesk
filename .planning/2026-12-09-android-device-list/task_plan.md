# Android 电脑预设

## 目标
连接页默认局域网，支持 Tailscale，预设 Windows 和 Linux。保留手动地址和桌面审批，更新 APK。

## Phases

### Phase 1: 核对地址和连接流程

**Status:** complete
- [x] 核对两台主机的当前地址和连接流程。

### Phase 2: 更新连接页和说明

**Status:** complete
- [x] 修改 Android 表单及使用说明。

### Phase 3: 后台回归和发布

**Status:** complete
- [x] 后台验证预设地址、手动输入、审批和全屏。
- [x] 验证签名、更新发布包并核对哈希。

## 当前阶段
Windows 两条预设均已完成审批和全屏显示，原生输入尚未验证。Linux 两条预设信令已验证，独立 Xvfb 会话收到触摸事件及完整软键盘文本。APK 已更新并核对签名与哈希。

## Errors Encountered

| 错误 | 处理 |
| --- | --- |
| 旧 Linux 测试会话在发送键盘文本前到期 | 新建隔离显示和独立主机会话，延长测试时限 |
| 首次 APK 路径与构建产物名称不同 | 使用构建输出 `android/build/outputs/apk/debug/zjdesk-android-debug.apk` |
