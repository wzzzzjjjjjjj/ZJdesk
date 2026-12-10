# Android 远控画面停在 0 fps

## Goal
定位 Android 后台模拟器的远控停帧并验证画面和键鼠恢复。

## Next Step
新版 APK 已交付。Linux 到宿主 GPU 模拟器的 Tailscale 直连复测平均显示 58.30 fps，最低 45.76 fps，持续 60 fps 仍未达标。Windows 跨设备与实体手机尚无验收结果。

## Current Phase
Phase 5

## Phases
### Phase 1: Reproduce
- [x] 核对以前的信令与媒体路线。
- [x] 在独立后台主机会话中注入停帧，记录原版表现。
- **Status:** complete

### Phase 2: Implement
- [x] 以实际渲染进度判断远控是否可操作。
- [x] 增加限次恢复并保留桌面审批。
- **Status:** complete

### Phase 3: Verify and deliver
- [x] 验证真实 Tailscale 媒体、停帧恢复与键鼠。
- [x] 构建并校验 APK。
- **Status:** complete

### Phase 4: Review and measure
- [x] 审查停帧恢复并复测明确问题。
- [x] 在 Linux 到模拟器的真实 Tailscale 媒体路径测量持续 1080p 帧率，并对照渲染配置。
- **Status:** complete

### Phase 5: Improve and validate
- [x] 对照验证模拟器软件渲染与宿主 GPU。
- [x] 核对 Linux 1080p 帧率、Tailscale 候选及键鼠并交付。
- [ ] 验收跨设备 Windows、实体手机及独立网络出口。
- **Status:** in_progress
