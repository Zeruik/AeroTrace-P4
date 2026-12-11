# AeroTrace P4 · 风洞试验台

微雪 ESP32-P4-WIFI6-Touch-LCD-7B 七寸触屏上的粒子风洞。作者 Hu Xin（zeruik@qq.com）。当前版本 1.1.0。

**English:** AeroTrace P4 is an interactive wind-tunnel demonstration for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B. Adjust a simulated vehicle’s yaw, fan speed and smoke source, then inspect the flow from several viewpoints. It illustrates airflow concepts; it does not measure a physical wind tunnel or replace CFD validation. [Firmware and release notes](https://github.com/Zeruik/AeroTrace-P4/releases/latest)

## 在屏上使用

- **控制台** 支持车身偏航、回零、双风扇和左侧发烟。双风扇共用 10%–100% 风速滑杆。转速、粒子移动和烟流输运随风速变化，开关保留独立控制。车身、风扇、烟流均为交互模拟。
- **观测** 可拖动旋转或切换预设视角。连续 30 秒未操作会回到首页。
- **网络** 使用板载 ESP32-C6 的 2.4 GHz Wi-Fi。点搜索、选择热点、输入密码；开放网络可直接连接。“更多网络”循环翻页。成功获取 IP 后启动 SNTP，北京时间在收到校时响应后显示“NTP 校时”。支持普通开放网络、家用 WPA/WPA2 个人网络，企业身份认证和网页认证需要另行适配。
- **设置** 包含真实屏幕亮度、扬声器音量、提示音、存储管理、绿/红/橙主题、明暗切换及帮助与信息。风速、外观与自动连接偏好保存在板内。成功连接的热点信息保存在设备本地 NVS，“忘记已存网络”可清除。无需 SD 卡。

## 构建与安装

使用 ESP-IDF 6.1.1，在已激活环境的工程目录运行以下命令。Espressif-IDE 也可以导入本目录构建。

```sh
idf.py set-target esp32p4
idf.py build
```

项目针对 P4 芯片修订版 3.1 和 32 MiB Flash，C6 需要兼容的 ESP-Hosted 从机固件。C6 使用四线 SDIO，CLK 18、CMD 19、D0–D3 为 14–17，复位为 54。安装 P4 应用不会同时刷新 C6。

对已运行本项目 1.0 的同一块板，保留原分区表并只更新应用。将 PORT 替换为连接 P4 的 USB 串口，确保分区表中 factory 应用的偏移为 0x200000、大小为 8 MiB。

```sh
python -m esptool --chip esp32p4 --port PORT write-flash 0x200000 build/wind_tunnel_7b.bin
```

本版在未连接开发板的情况下构建。老师拿到板后，可依次检查搜索、输入错误密码后重试、获取 IP、显示 NTP 校时、断电自动重连，以及低速和高速的动画差异。

## 使用许可

原创代码、界面及文档由 Hu Xin 以 [CC BY-NC 4.0](LICENSE) 公开。允许非商业使用、复制和修改。分享原版或修改版时保留作者 Hu Xin、许可链接，并标明修改。商业使用请联系 zeruik@qq.com 单独取得授权。项目是非商业源码公开项目。

- 车模 Car Concept 由 Darmstadt Graphics Group GmbH 提供，Eric Chadwick 制作，保留 [CC BY 4.0 署名与改编说明](main/assets/CarConcept-LICENSE.md)。
- 字体 Noto Sans SC、Barlow Condensed 和 IBM Plex Mono 及相应字形数据遵循各自的 SIL Open Font License。许可见 [Noto](main/fonts/OFL.txt)、[Barlow](main/fonts/Barlow-OFL.txt) 和 [IBM Plex](main/fonts/Plex-OFL.txt)。
- ESP-IDF、LVGL、ESP-Hosted 和微雪 BSP 等依赖按锁文件获取，依各自许可证使用。

硬件参考：[微雪 7B 官方资料及 Wi-Fi 示例](https://www.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-7B)。
