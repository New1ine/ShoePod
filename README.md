# ShoePod

基于 ESP32 的智能鞋柜系统，集成了温湿度与 TVOC 气体监测、PTC 烘干、PWM 风扇换气、负离子净化、紫外消杀、门磁安全联锁、本地 OLED 屏显与按键控制，以及内置 Web 管理面板和 OTA 无线升级功能。

## 项目预览

### 整机外观

<p align="center">
  <img src="docs/images/overview.jpg" alt="ShoePod 整机外观" width="760">
</p>

### 硬件细节与内部结构

| 顶板 PCB 与 OLED 状态显示 | 柜体内部结构与执行器布局 |
| :---: | :---: |
| <img src="docs/images/pcb-top.jpg" alt="顶板 PCB 与 OLED 状态显示" width="420"> | <img src="docs/images/interior.jpg" alt="柜体内部结构" width="420"> |

### Web 管理面板

支持实时状态概览、温湿度 / TVOC 24 小时趋势曲线、事件记录、CSV 导出及自动化规则配置：

<p align="center">
  <img src="docs/images/web-panel.png" alt="ShoePod Web 管理面板" width="760">
</p>

## 仓库内容

- **`Firmware/`**：基于 PlatformIO + ESP32 Arduino 的完整固件源码、嵌入式 Web 页面与调试说明，详见：
  - [Firmware/README.md](Firmware/README.md)（引脚分配、构建与使用说明）
  - [Firmware/ARCHITECTURE.md](Firmware/ARCHITECTURE.md)（软件架构说明）
- **PCB 与 3D 建模文件**：体积较大的硬件工程与结构模型已归档在 [Releases](https://github.com/New1ine/ShoePod/releases) 中：
  - `ShoePod_PCB.zip`：立创 EDA 专业版工程文件（`ShoePod_PCB.eprj2`）
  - `ShoePod_Modeling.zip`：SolidWorks 装配体/零件文件及 3D 打印 STL 文件
