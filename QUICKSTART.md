# UE 5.9 工作流 · 快速开始

在 InteractionToy.uproject 所在目录打开 PowerShell。先确认当前编辑器的关卡。

```powershell
python Scripts/ue.py mcp
python Scripts/ue.py doctor --plugin SolsticeFX
```

`mcp` 直接访问本机 Unreal MCP，默认端口 8000，可指定 `--port`。它读取当前关卡和 PIE 状态，随后结束本次会话。它不要求开启 -ABLive。若编辑器服务未启动，可在编辑器控制台使用 `ModelContextProtocol.StartServer`。已有编辑器时保留它的工作状态。

## 按问题选择命令

| 想确认的事情 | 示例 |
|---|---|
| 只读访问已启用 -ABLive 的编辑器或游戏 | `python Scripts/ue.py live --pid 12345 --actor Stage`，替换为 doctor 的 live_pids |
| 读取已保存的关卡与 Niagara 资产 | `python Scripts/ue.py inspect motion --system motion --require-class SolsticeFXStage --require-gpu --require-mesh` |
| 查询当前安装版 C++ 接口或源码树 | `python Scripts/ue.py api ReadPositionAttribute --module Niagara`，加 `--source` 查实现 |
| 检查上轮失败 | `python Scripts/ue.py logs Saved/Logs/InteractionToy.log --limit 4` |
| 复查粒子数量 | `python Scripts/ue.py snapshot AIfactory/AgentBridge/Delivery/watch.json --filter NS_Pavilion --require-active --stable` |
| 比较关卡 | `python Scripts/ue.py diff AIfactory/AgentBridge/Delivery/v08.json AIfactory/AgentBridge/Delivery/motion.json` |
| 对照视频 | `python Scripts/ue.py sheet AIfactory/AgentBridge/Delivery/motion.mp4 --duration 4` |
| 看原片指定时段 | `python Scripts/ue.py sheet "完整路径/webDesign.mp4" --start 110 --duration 6` |

三个别名 v07、v08、motion 分别指向 L_FrostPassage、L_SolsticeFX、L_SolsticeMotion。要查别的地图，传不带扩展名的 UE 包路径。当前编辑器打开的关卡与这些历史地图分别确认。

## 新机器或插件代码变动

Python 3.11+，Win64，安装版 UE 5.9。视频编码依赖 FFmpeg 或 imageio-ffmpeg，联系表另需 Pillow。psutil 可加快只读会话发现。默认路径见 Scripts/ue_agent/project.py，可用 UE59_ROOT、UE59_SOURCE 和 UE_AGENT_DDC 覆盖。独立编辑器检查和构建前需要让出编辑器及 Live Coding 进程。工具遇到占用会返回失败，保留其他进程。

```powershell
python Scripts/ue.py build
python Scripts/ue.py editor motion --hold 20 --require-class SolsticeFXStage
```

第一条调用 UBT 编译链接 AIEditorBridge 编辑器模块。第二条启动隔离的完整编辑器，会话就绪后开放 20 秒只读查询并自动退出。需要在自己的编辑器长期使用只读快照时，启动参数加 `-ABLive`。该模式不会自动退出。

## 分开采集粒子、性能与画面

```powershell
python Scripts/ue.py play motion --start 5 --warm 90 --seconds 0 --cap 60 --watch 26 --interval 0.5 --filter NS_Pavilion --require-gpu --require-mesh --require-active --stable
python Scripts/ue.py play motion --start 5 --warm 180 --seconds 8 --cap 0 --trace
python Scripts/ue.py play motion --start 5 --warm 180 --seconds 0 --frames 120 --fps 30
```

`play --start 5` 指 StoryProgress 的第六个镜头。第一条在 GPU 回读数量变化时返回 1，当前交付样本确实触发了该条件。仅对数量应恒定的系统使用 `--stable`。需要检查指定数量时用 `--expect-count 23800`。第二条先测帧，再采集截图和可选回读。第三条输出固定时间步的 4 秒视频。录制速度不能用于判断实际帧率。

## 接手一次运行

每次命令输出一行 JSON，默认最多 2200 字符。通过 report 定位 AIfactory/AgentBridge/Runs 下的 summary.json 和 handoff.md。可直接给下一位 Agent 发运行编号和待验条件。复查用 `snapshot`、`diff`、`logs` 或 `insights`，无需重开场景。原始 Runs 留在本机，跨工作区传递时带上选定快照。

退出码 0 包括成功和告警，1 表示失败，2 表示参数、输出或证据不足。先看 status、checks、engine_log 和 failures，再根据需要读 diagnostics.json。详细边界见 [插件说明](README.md) 与 [本轮验收](../../AIfactory/AgentBridge/Delivery/index.html)。
