# E89 Amber Display

BMW E89 / Z4 CIC 车用 Amber 点阵风格实时仪表插件，运行于 [CIC Plugin Framework（CFW）](https://github.com/josemalm32/cic-plugin-framework)。

> 本项目为个人车机 DIY 实验软件，与 BMW、BMW Group、CFW 上游项目及 SportData 项目无官方关联。安装和使用风险由使用者自行承担。

## 预览

下图为主机渲染预览。怠速图使用实车拍摄时记录的数值；6500 rpm 图仅用于检查转速弧和换挡点动效，不是实车日志。

![E89 Amber Display 怠速预览](docs/preview-idle.png)

![E89 Amber Display 6500 rpm 模拟预览](docs/preview-6500.png)

## 0.3.0 功能

- 弧形转速条按实时 RPM 点亮，红区为界面视觉段。
- 右侧换挡圆点按转速依次点亮，后段为红色。
- 中央显示机油温度和冷却液温度。
- 左下显示油量与 CIC HMI 时间。
- 右下显示电瓶电压和 RPM。
- 左上角点阵 `Z4`。
- 底部 `MADE BY BLACKY` 独立居中。
- BACK 键退出；页面不可见时中止在途诊断请求并关闭 MOIP/QNX 通道。

转速界面按参考图的 0–9 刻度映射到约 0–9000 rpm，红段视觉起点约 8100 rpm，圆点阈值约为 5832–9000 rpm。这些数值是**界面几何映射**，不是 MSV80 原厂红线、换挡转速或变速箱控制逻辑。

## 已验证环境

- 车型：2010 BMW Z4 sDrive23i / E89
- 发动机与 ECU：N52B25 / Siemens MSV80
- 主机：CIC HIGH，`B1009-500-1023AJ Build100`，1280×480
- CFW：0.12.0
- 0.2.0 与 0.3.0 均已在该车上完成实际加载和显示验证。

其他 CIC 版本、车型、发动机或 ECU 未在本项目中完成实车验证。插件可能可以安装，但诊断 DID、字节偏移、HMI model 或菜单行为可能不同。

## 安装

### 前置条件

1. CIC HIGH 主机，并已通过常规 BMW 编码工具启用 `REMOTE_HMI=aktiv`。
2. 已安装可运行 isolated app 的 CFW 版本；`plugin.ini` 声明 `min_framework=7`。
3. FAT32 U 盘。

### 已安装 CFW

1. 从 [Releases](../../releases) 下载 Amber 安装包。
2. 将压缩包内的：

   ```text
   plugins/e89-amber-display/
   ```

   复制到 U 盘根目录。

3. 插入车机，进入 **Settings > CFW > Install and manage apps**。
4. 选择安装 `E89 Amber Display`，或在旧版本上选择 `Options > Update to ...`。
5. 在 **Vehicle information / 车辆信息** 菜单打开。

如果只替换了相同版本号的二进制，CFW 可能因版本号相同而不更新。重新发布时应同步提高 `plugin.ini` 与 `build.sh` 中的版本号。

### 全新 CFW 环境

Release 中另提供“完整上车包”，包含官方 `CFW-0.12.0-usb.zip` 内容、Amber 插件、安装步骤、校验值和许可文件。解压对应目录到空 FAT32 U 盘根目录后，在 CIC 已启动时插入并按安装器提示操作。

CFW 官方安装与应用管理说明：

- <https://github.com/josemalm32/cic-plugin-framework/blob/v0.12.0/docs/user/install.md>
- <https://github.com/josemalm32/cic-plugin-framework/blob/v0.12.0/docs/user/using-cfw.md>

## 诊断数据来源

Amber 使用只读请求和本机 QNX/MOIP 通道：

- DME 地址 `0x12`，请求 `22 40 00`
  - RPM：响应字节 10–11，大端 `u16`
  - 冷却液温度：字节 19，`raw * 3 / 4 - 48`
  - 机油温度：字节 30，`raw * 3 / 4 - 48`
- KOMBI 地址 `0x60`
  - 电压：`21 21`，字节 2–3 为 mV
  - 油量：`21 0A`，字节 8–9 为原始字，`0.1 L = raw * 10 / 128`
- CIC HMI model `241`：日期与时间。

传输层只开放 `1A`、`21`、`22`、`2C`、`3E` 等只读/会话维持服务，并拒绝清码、写数据、安全访问、复位和刷写类服务。尽管如此，任何诊断通信仍存在兼容性、会话占用和车机状态风险。

## 与外部诊断仪的通道占用

打开 Amber 前建议关闭 SportData 后台采集、页面、顶栏和分屏保活，并等待约 10 秒。退出 Amber 后同样等待通道释放，再连接外部 OBD 诊断仪。

物理插入 OBD 接头本身不会主动轮询；可能产生竞争的是诊断盒、手机 App、SportData 或 CFW 诊断服务的持续请求。

## 从源码构建

构建依赖：

- Linux x86_64
- Python 3.10+
- `sh4-linux-gnu-gcc` 交叉工具链
- CFW 0.12.0 源码、头文件及 LVGL 依赖

```bash
export CFW_FRAMEWORK_DIR=/path/to/cic-plugin-framework-0.12.0
./build.sh
```

产物：

```text
build/sh4/app.so
dist/plugins/e89-amber-display/
dist/e89-amber-display-<version>-cfw.zip
```

## 目录说明

```text
app.c                 Amber 应用、UI 绘制、状态机和诊断轮询
amber_bg.h            清理后的点阵背景资源
amber_arc.h           从参考图提取的转速弧几何
amber_font.h          点阵字体
tools/                几何提取、资源生成和主机预览脚本
vendor/sdata/         只读 MOIP/QNX 传输层
plugin.ini            CFW 插件元数据
build.sh              SH4 交叉编译和打包脚本
docs/                 预览图
licenses/             上游许可与声明
```

## 许可与第三方代码

本仓库包含或分发以下第三方组件的代码/二进制：

- CFW：PolyForm Noncommercial License 1.0.0，见 `licenses/LICENSE-CFW-PolyForm-Noncommercial-1.0.0.md` 与 `licenses/NOTICE-CFW.md`。
- SportData 衍生只读传输层：MITNC-NC-1.0，见 `licenses/LICENSE-SportData-MITNC-NC-1.0.txt`。

除非权利方另行书面授权，本项目及衍生安装包仅限个人使用、学习研究和免费非商业社区分享，不允许收费安装、收费远程激活、预装 U 盘销售、打包进收费硬件或商业服务。

## 校验值

0.3.0 `app.so` SHA256：

```text
b6e1f34e323539c17a78e08c746cd311016f087d05f0bf3a8eb4bb79c0c52ed3
```

完整上车包 SHA256 见 Release 附件中的校验文件。
