# 智能鞋柜硬件调试固件

这是基于 PlatformIO 和 Arduino 框架的智能鞋柜固件。AHT30 使用 AlashAHT 库，AGS10 使用 MKE_S17_AGS10 库，SPI OLED 使用 U8g2 库。上电进入手动模式，四路 AO3400A MOSFET 全部关闭。按键或串口可以开启自动模式。

三个 Arduino 库已经写在 `platformio.ini` 的 `lib_deps` 中，PlatformIO 编译时会安装。若改用 Arduino IDE，请分别安装 [AlashAHT](https://github.com/Alash-electronics/AlashAHT)、[MKE_S17_AGS10](https://github.com/makereduvn/MKE-S17-AGS10-I2C-TVOC-IAQ-SENSOR) 和 [U8g2](https://github.com/olikraus/u8g2)；当前工程入口为 `src/main.cpp`，适合直接在已有的 PlatformIO 工程中使用。

## 代码结构

- `include/hardware_config.h` 集中配置 GPIO、功能开关和风扇 PWM 参数。
- `include/app/control_config.h` 集中配置阈值和各路限时。
- `src/main.cpp`：只保留 Arduino 的 `setup()` 和 `loop()` 入口。
- `src/app/controller.cpp` 负责工作模式、手动限时、按键、串口和调度。
- `src/app/automation.cpp` 计算烘干、TVOC 换气、负离子和紫外任务，汇总成设备输出。
- `src/app/network_clock.cpp` 在配置 Wi-Fi 时通过 SNTP 校时。
- `src/devices/` 与 `include/devices/` 包含 AHT30、AGS10、门磁、执行器、蜂鸣器、按键和屏幕模块。`environment.cpp` 负责 I²C 初始化、定时采样和汇总两种传感器读数。

如果用 VS Code 打开整个 `ShoePod` 目录，根目录的 `.vscode/c_cpp_properties.json` 会读取 `Firmware/compile_commands.json`，供 C/C++ 扩展识别库头文件和 ESP32 编译参数。改动 `platformio.ini` 后，在 `Firmware` 目录运行 `pio run -e onehorse32dev -t compiledb` 更新编译数据库；打开 `Firmware` 目录作为单独工作区时，PlatformIO 生成的 `Firmware/.vscode/c_cpp_properties.json` 也可使用。

## 引脚分配

U1、U2 的针位按原理图上的两排 15P 排针编号。接线前将针位和 GPIO 与实物丝印逐项核对。此方案按 GPIO16、GPIO17 可用的 ESP32-WROOM 开发板分配。

| 排针针位 | GPIO | 设备信号 | 原理图网名 |
| --- | ---: | --- | --- |
| U1-3 | 13 | 选择键（SW2，中） | `BUTTON_SELECT` |
| U1-5 | 14 | 模式/翻页键（SW1，左） | `BUTTON_MODE` |
| U1-6 | 27 | Q1 风扇 / 电机，接 R2 输入端 | `FAN_PWM` |
| U1-7 | 26 | Q2 PTC 加热，接 R4 输入端 | `HEATER_EN` |
| U1-8 | 25 | Q3 负离子模块，接 R6 输入端 | `ION_EN` |
| U1-9 | 33 | Q4 紫外灯，接 R8 输入端 | `UV_EN` |
| U1-10 | 32 | U4-2 有源蜂鸣器 | `BUZZER_EN` |
| U2-5 | 4 | 确认/开关键（SW3，右） | `BUTTON_TOGGLE` |
| U2-6 | 16 | U3-5 OLED RES | `OLED_RST` |
| U2-7 | 17 | U3-6 OLED DC | `OLED_DC` |
| U2-8 | 5 | U3-7 OLED CS | `OLED_CS` |
| U2-9 | 18 | U3-3 OLED SCK / D0 | `OLED_SCK` |
| U2-10 | 19 | MC-38 门磁 | `DOOR_SW` |
| U2-11 | 21 | H1-4、H2-4 I²C SDA | `I2C_SDA` |
| U2-14 | 22 | H1-3、H2-3 I²C SCL | `I2C_SCL` |
| U2-15 | 23 | U3-4 OLED MOSI / D1 / SDA | `OLED_MOSI` |

OLED 丝印顺序是 GND、VCC、D0、D1、RES、DC、CS。VCC 接 3.3 V，D0 为 SPI 时钟，D1 为 SPI 数据。GPIO5 是启动配置脚，复位时由芯片弱上拉，OLED 的 CS 为输入，连接后确认 CS 在复位时保持高电平。

门磁和三个按键各接在对应 GPIO 与 GND 之间，固件用 `INPUT_PULLUP` 启用内部上拉。OLED 的 SPI 不使用 MISO，初始化完成后释放 GPIO19 给门磁。门磁开路或未接时程序视为开门，OLED、网页和事件记录使用同一份消抖状态。三个键按 PCB 从左到右（SW1 / SW2 / SW3）映射：GPIO14（左）用于翻页/取消，GPIO13（中）用于选择，GPIO4（右）用于确认/开关。

AHT30 地址为 0x38，AGS10 地址为 0x1A，总线为 10 kHz。SDA、SCL 使用模块自带或载板上的外部上拉。如果模块上已具备合适的上拉，载板可省去重复的上拉电阻。

## 上电前核对

1. 四路 MOSFET 均为高电平开启。每个 GPIO 经 100 Ω 串联电阻接栅极，栅极另用 10 kΩ 下拉到 GND。为四路使用独立网名。GPIO27 默认输出 1 kHz 电源侧 PWM，低、中、高挡分别为 30%、55%、85%。频率和挡位是联调初值，应按风扇规格核对并验证低挡起转。若风扇只支持通断，通过 `FAN_PWM_ENABLED` 选择开关输出；有专用 PWM 线的风扇按其规格接控制输入。
2. USB 电源入口的 GND 接系统地。ESP32 和四路负载共地，大电流回路就近回到电源入口。按 PTC 冷启动、电机启动或堵转和其他同时开启的负载核算 5 V 电源、开关管及连接器。确认开发板 USB 和载板 5 V 的隔离方式，烧录时避免两路电源互相反灌。
3. **确认 AGS10 是裸芯片还是带稳压的模块。**裸 AGS10 数据手册规定 3.0±0.1 V，不能直接接 3.3 V 或 5 V。带稳压模块的供电和 I²C 电平则以模块资料为准。I²C SDA/SCL 的上拉电压必须适合传感器及 ESP32，不能上拉到 5 V。AHT30 可在 3.3 V 下工作。
4. OLED 电源和驱动芯片请以实物丝印为准；本程序按 SSD1306 四线 SPI。若屏幕是 SH1106 或三线 SPI，需要改显示驱动。OLED 的 VCC 不因其他执行器是 5 V 就自动接 5 V。
5. U4 按三引脚有源蜂鸣器模块接线。确认模块能用 3.3 V 供电，且信号端可接 ESP32。若模块低电平响，修改 `BUZZER_ACTIVE_HIGH`。若实物为两引脚蜂鸣器，按额定电压供电并通过独立开关管驱动。
6. 紫外灯供电支路需要独立的开门断电联锁。`UV_ENABLED` 默认是 `false`，`UV_CYCLE_MS` 默认是 0。实际验证联锁能断电，并按已安装灯具的规格和实验设计确定周期后，再配置这两个参数。门磁开合逻辑可用 `DOOR_CLOSED_LEVEL` 配置。读传感器期间可能延迟软件门磁检测。

## 编译、烧录和调试

在本目录执行：

```powershell
pio run -e onehorse32dev
pio run -e onehorse32dev -t upload
pio device monitor -b 115200
```

首次通过 USB 烧录带有 OTA 功能的固件后，后续在板载 Type-C 供电且连入同一局域网时，可直接无线升级（升级期间会自动关闭所有负载，完成后自动重启，LittleFS 历史和 NVS 规则会保留）：

- **PlatformIO 一键 Wi-Fi 烧录（推荐）**：
  ```powershell
  pio run -e onehorse32dev-ota -t upload
  ```
  如果电脑未解析 `shoepod.local`，可直接指定设备 IP：
  ```powershell
  pio run -e onehorse32dev-ota -t upload --upload-port 192.168.x.x
  ```
- **网页端上传 `.bin` 升级（备用）**：浏览器打开 `http://shoepod.local/ota`（或 `http://<设备IP>/ota`），选择编译生成的 `.pio/build/onehorse32dev/firmware.bin` 上传即可。

第一次调试建议断开四个 5 V 负载，逐路检查每个栅极在复位和对应串口命令下的电平。串口命令以换行结尾。

```text
help
status
beep
on fan
off fan
on uv
mode auto
mode manual
```

串口的设备开关命令在手动模式下使用，开启会进入与按键相同的限时控制。AGS10 上电约需 120 秒预热，采样间隔为 2.5 秒。

## OLED 和按键

- 上电先进入数据页，显示模式、时钟、温湿度、异味读数和柜门状态。翻页键切到执行器页。OLED 每页四行，读数保留 `℃`、`%` 和 `ppb`。
- 选择键循环移动光标，确认键开关选中的设备。在自动模式确认一个获准的设备操作会结束原自动输出并切到手动。
- 手动开启有运行时限，风扇默认 10 分钟，到点更新设备状态。列表顶部有「恢复自动」，光标移到紫外灯时下滚一行。
- 启用 PWM 时，选中风扇并按确认进入选挡。选择键循环切换低挡、中挡、高挡和关闭，确认生效，翻页键取消。运行中换挡沿用本次剩余时间。加热任务开启时需要保留送风。
- 紫外灯关门待机显示「关闭」，联锁未满足显示「门未关稳」，功能未启用显示「未启用」。

## 手机网页上位机

1. 按下方「可选联网校时」配置手机的 2.4 GHz 热点，在本目录用 `pio run -e onehorse32dev -t upload` 烧录。`data/` 中的 HTML、CSS 和 JS 随固件一起写入 Flash。如果普通 PowerShell 找不到 `pio`，可运行 `& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e onehorse32dev -t upload`。
2. ESP32 连上网络后，在手机浏览器打开 `http://shoepod.local/`。这个名字通过 mDNS 解析，热点重新分配 IP 后仍可用。若热点上的终端无法解析这个名字，可换用同一个 Wi-Fi 路由器，或用串口诊断信息 `ShoePod dashboard IP` 查看备用 IP 地址。
3. 「概览」显示传感器、柜门、运行模式、当前任务及执行器状态。点设备卡片的启动按钮设置分钟和秒数，风扇可选挡位。启动手动任务会切到手动模式。运行中可调整剩余时间或提前停止，从本次启动算起的总时长仍受固件限制。到时只结束该任务，用「恢复自动」结束手动模式。
4. 「24 小时趋势」按分钟显示温度、湿度和 TVOC，并标出开关门、模式切换、自动任务和设备启停事件。ESP32 校时后开始记录，设备掉电或未校时的时段留空。有效记录保存在 LittleFS 中，重启和普通固件升级会保留记录。
5. 「自动规则」可修改湿度和 TVOC 各自的启动、停止阈值，也可恢复默认值。保存后的参数由 ESP32 使用，并保存在 NVS 中。

如果开热点的手机无法直接打开地址，可用另一台同一热点下、且能访问设备的终端验证，或者让两台设备接入同一个 Wi-Fi 路由器。网页供可信的局域网使用，能访问设备 IP 的终端可以操作鞋柜。

升级时使用常规 `upload`。整片擦除会清除历史和阈值。若串口显示 `History: LittleFS unavailable`，网页仍提供实时状态和控制，原 Flash 分区会保留以供检查。

## 可选联网校时

在 `Firmware/include/wifi_credentials.h` 创建本地文件，填入 2.4 GHz Wi-Fi 的名称和密码。该文件在 Git 忽略列表中。

```cpp
#pragma once

constexpr char SHOEPOD_WIFI_SSID[] = "你的 Wi-Fi 名称";
constexpr char SHOEPOD_WIFI_PASSWORD[] = "你的 Wi-Fi 密码";
```

联网后通过 SNTP 校准 ESP32 的系统时钟，数据页按北京时间显示时分。首次校时前显示「未校时」。校时服务器和时区定义在 `src/app/network_clock.cpp`。串口监视器以 115200 波特率显示联网和校时状态，可以区分找不到 Wi-Fi、连接失败、已请求校时和系统时间可用。设备运行上限使用 `millis()` 计时。自动控制条件和演示时限见 [ARCHITECTURE.md](ARCHITECTURE.md)。

参考资料：[ESP32 GPIO 限制](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32/schematic-checklist.html)、[AHT30 数据手册](https://www.aosong.com/userfiles/files/media/AHT30%E6%B8%A9%E6%B9%BF%E5%BA%A6%E4%BC%A0%E6%84%9F%E5%99%A8%E8%AF%B4%E6%98%8E%E4%B9%A6%20A2-1012.pdf)、[AGS10 数据手册](https://robu-prod-media.s3.ap-south-1.amazonaws.com/uploads/2022/05/AGS10-datasheet.pdf)。
