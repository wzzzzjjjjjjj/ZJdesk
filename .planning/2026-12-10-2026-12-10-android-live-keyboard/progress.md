# Android 远控键盘直输

- Android Debug APK 和测试 APK 构建成功。
- Android 15 后台模拟器通过 6 项 Instrumentation 回归。
- Gboard 竖屏直接弹出，输入、退格和回车传到 Linux 虚拟桌面。收起并重新打开后可继续输入，Esc 仍可通过功能键发送。
- Android 横屏可打开软键盘。断开连接后恢复连接页。
- Linux 探针收到了全部 9 个预期按键。没有进行 Android 真机或 Windows 端到端输入验证。
- 集中审查恢复单次 128 字符上限，并让输入法提交的换行符转为回车。两项回归和后台端到端复测通过。
