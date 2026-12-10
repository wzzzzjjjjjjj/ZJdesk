# Progress Log

## Session: 2026-12-10

### Current Status
- **Phase:** Complete
- **Started:** 2026-12-10

### Actions Taken
- Android 首帧后开启输入，停帧后暂停键鼠并限次重新配对。
- 交付并校验 `dist/packages/ZJdesk-Android-0.1.0-debug.apk`，SHA-256 `5cc50092564e8726d7e32706859c32b47b771e4913d8c0c76008cb262c32a184`。

### Test Results
| Test | Expected | Actual | Status |
|------|----------|--------|--------|
| 真实 Tailscale UDP | Linux 到模拟器 1080p | 双端 Tailscale UDP 候选，1920×1080 | 通过 |
| 暂停 7 秒 / 17 秒 | 原会话恢复 / 重新配对后恢复 | 44 次移动，4 组按下和松开，窗口收到 acd | 通过 |
| 自动选路与校验码历史 | 局域网优先、回退、取消及重启恢复 | 四项通过 | 通过 |

### 1080p60 与补审

- 补审复测通过。拖拽期间 7 秒停帧释放左键，原会话恢复，17 秒停帧重新配对一次。四项自动选路与历史记录回归通过。
- 真实 Linux Tailscale UDP 两分钟交互测量平均 59.83 fps，1920×1080，主机保持 60 fps 档。
- Windows 同机模拟器多轮测试平均帧率低于 60 fps，降码率未改善。跨设备 Windows 测试所需 Linux Android SDK 下载超时。
- 已发布 v2 验签 APK，SHA-256 `cd49124729444e4063fa334466a55203d4c8d66bea9765aff69607962ecea8ed`。

### Errors
| Error | Resolution |
|-------|------------|
| PowerShell 传给 `File.Replace` 的空备份路径触发 `The path is empty. (Parameter 'path')` | 改用实际备份路径完成原子替换，复核旧包和新包的 SHA-256。 |

### 结束前复审
- 两个回调顺序测试均在补审前复现，补审后通过。候选 APK 完成 assembleDebug、v2 验签和 API 35 无窗口安装。
- 首轮 Linux 测试确认真实 Tailscale UDP、1920×1080 画面、7 秒停帧同会话恢复以及拖拽左键释放。17 秒 SIGSTOP 同时暂停内嵌信令，Android WebSocket ping 超时。独立信令复测将此变量隔离。

### 交付版复测

- Linux `AS-24000470` 的 Tailscale SSH 可达，`8765` 正在监听。探针选中 `100.87.60.58` ↔ `100.122.3.99` UDP，发送档位全程为 1920×1080、60 fps，预热后平均处理 60.03 fps。
- Android 约 92 秒内的 91 个预热后样本显示平均 58.30、最低 45.76 fps，解码平均 58.30、最低 44.64 fps，无 0 fps 样本，累计报告 3 个 RTP 丢包。Linux 收到 231 次移动、20 组按下和松开、11 次键盘输入。
- 独立信令停帧回归通过，7 秒原会话恢复，17 秒只重新配对一次，探针收到 `acd`，停帧期间的 `b` 被拦截。四项自动选路与校验码历史回归通过。
- 已备份上一版并替换交付 APK，v2 验签通过。SHA-256 为 `69B3EA993A5A3201153A76CA9422F563386B3EAB8A844C9BF5ABBFFBC92A38EF`，与模拟器已安装的 APK 一致。
