## 现场问题
跨局域网操作时画面模糊，显示 1920×1080、0.0 fps，并提示画面已暂停。0 fps 反映 Android 画面呈现，根因待用户复现。

## 源码证据
- RemoteSession 使用 WebSocket 信令发送帧率反馈，现有统计反馈参与发送端自适应。
- 画面呈现与解码计数分别来自 TextureView 和 WebRTC；约 3 秒暂停、12 秒重连。
- RoomServer 中转远控消息，SessionCoordinator 用有界 EventLog 写入诊断和现有 JSONL 导出。
- 独立限量诊断消息复用同一 WebSocket，保留卡顿前后收包与呈现信息。后台测试使用无窗口模拟器及 Windows 隔离桌面。
