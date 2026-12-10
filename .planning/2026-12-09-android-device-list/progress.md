# Progress Log

## Session: 2026-12-09

### Actions Taken
- 核对 Windows 和 Linux 的实际网卡地址；更新 Android 连接页和 README。
- 使用 JDK 17、Gradle 8.9 和 Android SDK 34 离线构建并安装新版 APK。
- Windows 原生隔离桌面、Linux Xvfb 和无窗口 API 35 模拟器验证连接。
- 交付包通过 APK v2 校验，SHA-256 与构建产物一致。

### Test Results
| Test | Expected | Actual | Status |
|------|----------|--------|--------|
| 预设连接页 | 默认局域网和 Windows，只输入校验码 | 预设、切换清空、短码校验和手动端口冲突都通过 | 通过 |
| Windows 两条预设 | 等待审批，批准后进入全屏 | 两条信令均完成审批和全屏显示；隔离窗口未收到键鼠事件 | 画面通过 |
| Linux 两条预设 | 8765 能收到配对请求 | 两个地址均返回无效校验码提示 | 信令通过 |
| Linux 手动连接 | 独立端口审批，全屏和软键盘 | 后台 Xvfb 审批、全屏、键盘和返回连接页通过；收到 12 次移动、一组按下和松开及完整 `Preset60` | 通过 |

### Errors
| Error | Resolution |
|-------|------------|
| 手动连接断开后，横屏长表单的连接按钮在可见区域之外 | 转回竖屏，验证已断开、选项解锁及连接按钮启用 |
