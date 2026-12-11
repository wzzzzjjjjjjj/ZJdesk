# 实施与验证

- Android 将当前画面的收包、解码、呈现、ICE 候选路径类型和 RTT 回传到当前受控电脑；电脑记录到可导出的有界事件日志。
- Windows Release 的 7 组 CTest 通过，部署后的 ZG 监听 8765 并加载随包 GStreamer。
- Android 15 无窗口模拟器通过 6 项键盘回归。窗口测试在隔离 Windows desktop 中运行，获得 17 条 Android 诊断消息。
- 临时 Android instrumentation 隐藏并恢复视频 TextureView。呈现暂停 3350 毫秒时为 0 fps，解码仍为 36.9 fps；画面间隔 9076 毫秒恢复，随后以 21.5 fps 呈现。证明报告在 build/android-remote-diagnostics/stall-recovery-result.json。
- 本次未向系统注入鼠标，人工探针自身的输入验收返回 4。诊断回传以采集报告中的独立断言验证。真实跨网复现由用户执行。
