# 观测
20 Mbps，配置双向各 20 ms 延迟，120 ms 下行队列。原版在模拟器 TextureView 平均 41.09 fps，最低 5 秒窗口 22.86，出现一次暂停。单独提高 VP9 最大量化值并调整静态阈值仍有 641134 字节大帧和 6 个零帧样本，已撤回这组参数。
Android 按需刷新首轮实测 EGL 平均 58.85，纹理呈现平均 50.15，仍有低于 50 fps 的窗口。
Ubuntu Xvfb 经 Tailscale DERP 往返 0.5–1.2 s，基线复现了低档、暂停和信令超时。

## 最终验证
Windows 发送合成细字桌面和移动条，每 10 秒全屏切换。模拟下行 20 Mbps、额外 RTT 40 ms、队列 120 ms。以 Android 15 SurfaceFlinger 视频图层独立的实际呈现时间戳计数。应用内 framesPresented 表示前台 EGL 交换进度，统计口径见 docs/architecture.md。
正常包五轮平均上屏分别为 58.16、47.55、58.10、59.40、58.86 fps，分辨率均为 1920×1080。五轮均未出现 0 fps 或暂停。第三轮连接后界面检查返回 137，媒体和独立上屏记录持续。最后两轮采样期间未发起额外状态查询，滑动 5 秒最低 57.4 和 54.6 fps，逐秒最低 53 和 50。窗口波动无法单独归因给主机负载。缩短编码缓冲实验降至 48.54 fps，已撤回。
Ubuntu Xvfb 经真实 Tailscale DERP 到无窗口模拟器平均 9.21 fps，最大报告 RTT 3478 ms，应用末次收包 902、丢包 278，两次暂停并重连超时。尚无直连或 Android 真机验证。
各轮数据见 build/wan-mobile-1080p/validation-summary.json、*.sf、*.jsonl 与 *.log。
