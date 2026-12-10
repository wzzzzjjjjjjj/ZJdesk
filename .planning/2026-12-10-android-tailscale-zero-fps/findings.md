# Findings & Decisions

## Requirements
-

## Research Findings
-

## Technical Decisions
| Decision | Rationale |
|----------|-----------|

## Issues Encountered
| Issue | Resolution |
|-------|------------|

## Resources
-
上次 WebSocket 走到 100.87.60.58，但 ICE 使用 10.11.47.137 → 10.11.48.27。原版隔离探针 SIGSTOP 8 秒时收包停在 9425，渲染与解码均显示 0.00 fps，应用仍称正在控制；恢复进程后视频恢复。尚未归因用户实际故障。

## Tailscale 1080p60
- API 35 无窗口模拟器，使用旧 APK 与 Linux :94 动画探针对照。真实 UDP 候选为 100.87.60.58 ↔ 100.122.3.99。
- SwiftShader 软件渲染平均 50.87 fps（75 个预热后样本），观察到自适应降至 50 fps。使用宿主 RTX 3060 GPU 平均 59.50 fps（61 个预热后样本），探针保持 60 fps 档。两轮使用相同的 goldfish VP9 解码器，属于先后对照。
- 补审修正 Surface 更新缺少新帧证据、停帧释放失败无收尾。应用二进制已通过构建和 APK v2 验签，正在后台复测持续交互。

## 本轮结束前复审
- EglRenderer 137.7151.05 先交换缓冲区，再回调帧计数。TextureView 可在这两步之间报告纹理变化，需在帧计数提交后补查。
- 输入失败后仅异步结束会话，同一 UI 回调的粘贴或组合键仍会尝试发送后续事件。需在队列结束前阻止后续输入，并保留旧通道身份校验。
- Linux 的 Tailscale SSH 短暂超时，LAN SSH 可管理同一隔离探针，Tailscale ping 返回直连 7 ms。
