# TABA TBA-560E00-AL-0043SD-L 大楼机项目交接

**先区分两个交付物：** `taba_datin/` 是给开发人员的整套工程；`AK37E_SDK_V1.03/upgrade/HALL_MACHINEOS` 是给大厅机的 SD 升级文件，不能当作源码备份。只编译应用可以不用运行 SDK；要从源码生成 `HALL_MACHINEOS`，必须同时有应用、配套 SDK 和 ARM 交叉工具链。楼层分支器是另一套 MCU 工程，不随大厅机升级。

## 1. 接手时先认目录

| 位置（相对工程根目录） | 用途 |
|---|---|
| `app_cu_datin/` | 大厅机应用。`system/layout/` 是页面，`system/src/` 是按键、音频、门锁和通信等业务；`*_lib/` 是公共库源码，`lib/` 是链接用库，`system/ui/` 含 UI 资源 `rom.bin`。 |
| `AK37E_SDK_V1.03/` | 对应板卡的 SDK。`os/` 是 U-Boot/内核，`rootfs/` 是文件系统及输入资源，`upgrade/` 制作现场升级包，`tools/` 含工具链和烧录工具。工程根目录没有 `build.sh`。 |
| `switch/` | 楼层分支器。用 Windows Keil C51 打开 `KeilPrj/kevin.uvproj` 执行 Rebuild。AP 固件 `KeilPrj/OBJ/kevin.hex` 已于 2026-12-28 重编，待双端实机联调。ISP 引导为同目录的 `b2000_bootloader.hex`。烧录工具、IAP 2.0K 设置见[分支器烧录步骤](switch/烧录步骤.md)。 |
| `tests/` | 在 Linux 主机上运行的回归脚本，不需要连接门锁或板卡。下方按日期排列的是历史变更，不是当前待办。 |

## 2. 换电脑或解压到新目录：先确认三个路径

1. **SDK 位置。** `app_cu_datin/autobuild.sh` 目前写死 `sdk_path="/home/xiaoxiao/workspace/taba_datin/AK37E_SDK_V1.03"`，不是自动找相邻目录，单独 `export sdk_path=...` 也会被覆盖。保留原路径可以直接用；否则，在接收方副本中把这行改为 `sdk_path="$(cd -- "$project_path/../AK37E_SDK_V1.03" && pwd -P)"`，或填写接收方 SDK 的绝对路径。**这两种做法选其一。** SDK 目录名和大小写要一致。不要让新工程继续指向机器上的另一份旧 SDK，否则编译会成功，升级包却写到了别处。
2. **ARM 工具链。** `app_cu_datin/Makefile` 的 `CROSS`，以及 SDK 的 `os/kernel/build_kernel.sh`、`os/uboot/build_uboot.sh`，默认使用 `/opt/arm-anykav500-linux-uclibcgnueabi/bin/arm-anykav500-linux-uclibcgnueabi-`。配套安装包已在 `AK37E_SDK_V1.03/tools/arm-anykav500-linux-uclibcgnueabi_V1.0.05.tar.bz2`，不需要从网上猜版本。新 Linux 主机可在确认 `/opt` 没有同名安装后将其解压到 `/opt`。不要覆盖其他项目的工具链；若另装到别处，按构建范围调整上述变量，仅改 `PATH` 不够。
3. **头文件、库与旧构建目录。** 应用 Makefile 的 `INCS`/`LIBS` 还列有 `/opt/lobby/.../sysroot/usr/{include,lib}`。当前构建机没有这两个目录也能成功，依靠工具链自身的 sysroot 和应用随附的库。若新机找不到头文件或链接库，先用下面的命令核实 sysroot，勿混用主机或其他 ARM ABI 的库。若要重编内核，SDK 自带的 `os/kbd/source` 链接和 `os/kbd/Makefile` 可能仍指向原机器；先备份预编译产物，再用新路径重新生成内核构建目录，不要把原机器的生成路径当作源码路径。

以下命令均从**解压后的工程根目录**执行（`()` 内切换目录不影响下一条）：

```bash
grep -n '^sdk_path=' app_cu_datin/autobuild.sh
test -x AK37E_SDK_V1.03/build.sh && test -s app_cu_datin/system/ui/rom.bin
cc_arm=/opt/arm-anykav500-linux-uclibcgnueabi/bin/arm-anykav500-linux-uclibcgnueabi-gcc
"$cc_arm" -dumpversion       # 参考构建机：4.9.4
"$cc_arm" -print-sysroot
```

建议用 x86-64 Linux 本地文件系统构建（保留可执行位和符号链接）。需要 Bash、make、本机 C 编译器、tar/bzip2、GNU 基础工具；回归脚本还用到 `rg`（ripgrep）、`pkg-config`、FreeType 开发包和主机版 `libiniparser.so.1`（Ubuntu 可用 `libfreetype6-dev`、`libiniparser1`）。SDK 调用随附的 `upgrade/mkfs.jffs2`（32 位 x86）和 `upgrade/mksquashfs`（64 位 x86）。如果文件明明存在却报 `No such file or directory`，检查执行权限、ELF 加载器及 32 位运行库。内核等完整 SDK 的额外依赖见[厂商入门说明](AK37E_SDK_V1.03/QuickStartGuide.md)。

## 3. 编译：按需要选入口

| 目的 | 从工程根目录运行 | 结果 / 注意 |
|---|---|---|
| 只编大厅机应用 | `(cd app_cu_datin && make)` | 生成 `ANYKA37E.BIN` 与 `ANYKA37EOS`，不生成 SD 升级包。使用应用随附的头文件和库，仍需要交叉工具链。 |
| 改了 `*_lib/` 公共库 | `(cd app_cu_datin && ./autobuild.sh -all-sdk)` | 应用链接前自动按依赖重建 `lib/leo/libleo_37e.a`。如只需重建公共库，在 `app_cu_datin/` 执行 `make lib`。 |
| **日常：改应用，出 SD 升级包** | **`(cd app_cu_datin && ./autobuild.sh -all-sdk)`** | 编译 → 复制 `ANYKA37E.BIN` 和 `system/ui/rom.bin` 到 SDK 的 `rootfs/resource/app/app/` → 在 SDK 内执行 `./build.sh -r`。可用 `BUILD_JOBS=8` 限制应用编译并行数。 |
| 仅供时钟老化联调 | `(cd app_cu_datin && CLOCK_AGING=1 ./autobuild.sh -all-sdk)` | `v2.1.18_dev_aging` 开机应用测试板的 −91 ppm。日常构建默认 `CLOCK_AGING=0`，`v2.1.18_dev` 不调频。 |
| 已有最新应用，只重新打包 | `(cd app_cu_datin && ./autobuild.sh -sdk)` | 跳过编译，使用现有 BIN/ROM；不能切换老化开关或验证刚改的源码。 |
| 改了 SDK | `(cd AK37E_SDK_V1.03 && ./build.sh -r)` | `-r` 重建文件系统并组包，不重编应用。其他目标：`-u` U-Boot、`-k` 内核、`-e` env、`-a` 全套 SDK、`-cp` 用 `upgrade/platform/` 替换 `tools/burntool/platform/`。 |

**应用升级时的分区选择：** SDK 会逐项询问 `y/n`。本次交接包只有 `app.sqsh4` 选 `y`，其余全选 `n`；不要顺手选 `config`、`data` 或引导分区。脚本即使只打 APP，也会重建 `upgrade/platform/`、刷新 env 和其他中间镜像。`git status` 出现这些产物不代表它们已进入升级包。不要用 `git add -A` 把它们混进源码提交；每次重新打包也会覆盖同名 `HALL_MACHINEOS`，请先保留待交付的原包。

## 4. 交付包、回归和上机

**当前大厅机包为 `v2.1.18_dev_aging`（老化联调，非量产版）**。文件 `AK37E_SDK_V1.03/upgrade/HALL_MACHINEOS`，包头 `20261230155754`，仅含 `app.sqsh4`（614400 字节，整包 614511 字节）。SHA-256：`f602e4068a280a0035a123fb6f855a61a1392c9d989d353c864fab21db1de9a3`。实机运行 `md5sum /app/app/ANYKA37E.BIN`，预期 `a05b45c727181eecac60ee77732f3812`。**应用版本未变，不能只看开机版本号。**

**配套分支器需单独烧录**：`switch/KeilPrj/OBJ/kevin.hex`，SHA-256：`7f419d86aa06389100df0d7a797ca584315a8d6642af9f4166f965ec9b2d64d5`。Keil 重编 0 错误，6 条警告与 12.18 相同（2 条 C280 参数未用、4 条 L16 函数未调用）。HEX 各条记录校验通过，10025 字节程序与同次链接文件 `kevin` 逐地址一致，最高地址 `0x272A`，不覆盖房号及拨码记录 `0x7200～0x7227`。烧录时仍需确认保留 IAP 数据，避免整片擦除。

本包可同时验证[时钟老化](#时钟老化)、[多户监控与退出提示](#多户监控与退出提示)及[分支器与门锁保护](#分支器与门锁保护)。**已刷 12.28 身份上报版的 OUT 1 不用重刷。** 本轮合入大厅机审计 #01～#09，保留多户显示、自动退页后新监控重显、通话中刷卡音结束不误关功放和 −91 ppm 老化补偿。不改分支器、总线协议、开锁时长及两套 120 秒计时。旧分支器不提供每路工作与退出身份。室内机远程开锁时的短响仍需定位。

此前客户文件见 [软件升级说明](TABA%20大厅机软件升级说明.txt) 和 [问题跟踪表](TABA大厅机问题跟踪表.xlsx)。本次仍不推断接听或挂断原因。

本版沿用 12.23 字形修正。波斯语拨号页 X 整句显示，放大恢复出厂及四路房号文字。房号页 ↑ 或 OK 按 M1 → M2 → M3 → M4 → M1 循环，↓ 反向；改号后读回一致再换格。首页输入大于 3099 时立即提示，保留数字可按 X 纠正，禁止超限起呼。长按 X 开锁时，错误保护到期后留在原页，清空六格并重新计 15 秒无操作待机；等待中退出重进仍按原截止时间处理。

保留 v2.1.11 的紧凑卡库和刷卡自动保存。刷卡登记页底部 X 仍为 `Delete all` / `حذف همه`。只调整两种删除确认页：移除多余问句，放大选择、确认、取消提示。两种删除仍默认 No，选 Yes 后按 OK 才删除；管理员键或 No + OK 取消。 管理员键（0 左侧人像）在输入页有输入时清空整框，空框时返回上一级。有效房号下 ↑↓ 加减 1，X 只发起本户清卡确认。房号为空时 ↓ 进入 TAG，刷卡（有效卡带提示音）或输入完整 10 位卡号后按 OK 查找。TAG 和确认页 X 均无效。

**T25 升级前停止改卡和设置，备份并核验 `/app/data/` 下的 `card_data`、`data.ini`、`user_data`（不存在则注明），记录每户卡数、原卡实刷、Guard、语言、各板实号和拨码。** 已用新格式卡库只测保留，不降级补测迁移。备份仅在受控位置保管。只在可恢复的隔离台验证删除和迁移。

下列旧包均已归档，不需要先刷中间版：

- `upgrade/archive/v2.1.10_dev_20261221111445/`：旧固定槽库。用旧库测试机做 T25 升级前记录，直接升当前联调包，核对卡数并逐张实刷，再做 T26。没有旧库时将迁移记为未测，不为补测降级。
- `upgrade/archive/v2.1.10_dev_card_v2_20261221142200/`：新卡库内部包。与 v2.1.11 解包对比，应用仅版本号不同，资源一致。
- `upgrade/archive/v2.1.11_dev_20261221145803/`：历史正式目录包（紧凑新卡库）。
- `upgrade/archive/v2.1.12_dev_20261222080847/`：历史正式目录包（新刷卡键位，SHA-256 `dc9c04f1610d42bd03a58c6470a1731c3175f18d8ee8386825dba39d682dbc6c`）。
- `upgrade/archive/v2.1.13_dev_20261223164717/`：历史字形修正版，SHA-256 `4d8e8e3893394e9a9a6eafd1b6f03671d5c6dedcd1a19d5f55490f405141b59f`。用户实机应用 MD5 `d931b97aab890b55c32fc4664c4e001b`，反馈字形正常。从 v2.1.13 升级只能验证同格式卡库保留，不代表旧库迁移通过。
- `upgrade/archive/v2.1.14_dev_20261228105843_rtc/`：RTC 老化包，SHA-256 `841eb70e635e0088581dad795a3ed7f4f95af48e2ac3c7a0ab8b0393f62fcfb9`。与本次联调包解包对比，仅 `ANYKA37E.BIN` 不同。
- `upgrade/archive/v2.1.15_dev_20261228152035_monitor/`：多户监控初版，尚无对讲开锁 5 秒保护。SHA-256 `be63ad62733973b13d931c03820417db87eaa1cebebb5e5d1a4989ffbb1be0fb`。
- `upgrade/archive/v2.1.15_dev_20261228165020_no_ppm/`：含多户监控和开锁保护，不调频。SHA-256 `686368bc4ac1f69ba4806b8a812fb2980c19a324dc1ebe66dd5c1ce05fd94845`。
- `upgrade/archive/v2.1.15_dev_aging_20261229135955/`：首个 −91 ppm 联调包，SHA-256 `87bd6776faffdb58f990e1b980282182756c8917fdcf911be8352de84cbcf4e7`。
- `upgrade/archive/v2.1.16_dev_aging_20261229155245/`：已支持多户被叫和工作台数，呼叫页超时后会漏显同一会话的新监控。SHA-256 `ce754e1c8fbf3d9b8c703c0cba1ded072286d56ba1e4aed461ebd1643585a529`。
- `upgrade/archive/v2.1.17_dev_aging_20261229175414/`：已修复超时后新监控重显，刷卡提示音仍会误关功放。SHA-256 `17bbd061bf1fa4ee5b1ad13abc96cd3f6e097640960f25629bc1d2c07fe0a9eb`。与本版解包对比仅 `ANYKA37E.BIN` 变化，ROM、字体和声音资源一致。
- `upgrade/archive/v2.1.18_dev_aging_20261230134844/`：同版本前包，已含刷卡音收尾修复，不含大厅机审计 #01～#09。SHA-256 `dbee99736dcec4a73b88564912d98d73d06cb1fd4bd10ba73e0c99377a92304e`。本轮不要使用此包。

同一版本在交付前可以重新打包，按包头和哈希区分。当前交付文件保留在 `upgrade/` 根目录，历史对照包统一放在本地 `upgrade/archive/` 下，目录名注明版本及用途。归档包和内部测试记录不随工程交付。

```bash
# 在根目录做主机回归；使用本机 cc，而不是 ARM 编译器
( set -e; for t in tests/test_*.sh; do CC=cc bash "$t"; done )
# 查看包头、分区与校验值；不要仅凭文件名判断是否为最新版本
pkg=AK37E_SDK_V1.03/upgrade/HALL_MACHINEOS
LC_ALL=C strings -n 4 "$pkg" | grep -E '^#(<upgrade_bin_version=| File Parttion:)'
sha256sum "$pkg" switch/KeilPrj/OBJ/kevin.hex
```

本次已在隔离副本执行 `CLOCK_AGING=1 ./autobuild.sh -all-sdk`，通过 18 项主机回归脚本，并解包核对应用、版本和界面资源。另编译普通版确认不导入 `adjtimex`。主机回放不代替实机验收：

- 本次新增 `tests/test_input_start.sh`（按键、启动和串口重试）、`tests/test_settings_store.sh`（隔离目录内的配置、索引、出厂恢复和异常重启）、`tests/test_settings_ui.sh`（设置及恢复页）。另覆盖 21,185 个日期双历往返、96 项波斯语、快速 X、迟到确认、跨板重号与重读。主机模拟不能替代实板时序、声音、NOR/JFFS2 掉电与恢复验证。
- 通话中刷卡：`tests/test_calling.sh` 在旧代码上复现提示音结束后功放关闭、通话仍在继续。本版覆盖通话、X 收起、跨板查询、纯监控、提示音播放中收到 B4 和空闲刷卡。主机模拟检查的是功放控制，不是实际听感。
- 同板超时后再监控：通道尚未关闭时，v2.1.16 的 108 组均未重新显示，v2.1.17 的 108 组均恢复显示（仍有被叫 12 组、只剩监控 96 组）。通道已关闭后再加入的 48 组两版均正常。
- 三户的 6 种拨号顺序 × 6 种退出顺序 × 3 种时序：v2.1.15 有 72 组误切标题，本版 108 组标题、台数和退页均符合预期。v2.1.16 已核对英波双语 48 组主机渲染与方案 A 一致。

2026-12-18 已在早期包（`20261218141404`）的大厅机实机确认波斯语多余方框消失。英文和波斯语 Output 页的在线、离线、按 OK 重试、恢复在线以及底部 TABA 标志仍按场景分别验收。

2026-12-18 测试人员反馈早期包（`20261218152856`）大厅机改号 T08～T10 实机验证通过，覆盖改号与同板重复号处理、慢改与连续快改、通信中断后恢复重读。写入后大厅机读回 M1～M4，目标房号一致才提示成功并切换输入框。断线恢复后按 OK 或铃铛键只重读，不重复写入。2026-12-21 反馈分支器已升级，T10-A、T11～T14、T15、T16 和 T16-A 通过。记录的是测试人员反馈，不代表取得每一项的总线数据或已通过 T05、T12-A/B、T14-A、T15-A。

在匹配的大厅机测试板上，将 `HALL_MACHINEOS` 放 SD 卡根目录，按设备原有流程进入 U-Boot 执行 `sd_upgrade`；等待进度完成并重启，全程保持供电。分支器不使用此文件。

### 时钟老化

- **仅限实测板。** 老化包在 `hwclock -s` 后用 `adjtimex(ADJ_FREQUENCY)` 设置 Linux 走时速率，不跳变当前时间。每次开机从未调频状态（`freq=0`、`status=64`、`tick=10000`）设置一次并回读；已设置则不叠加，其他频率或状态保留并打印日志。普通版不设置也不清零。要停止自动调频，用 `CLOCK_AGING=0` 重新编译打包并升级重启，不直接降级。
- **开机核对。** 预期串口出现 `[rtc_sync] SYS freq=-5963776 (-91 ppm) verified`，应用重启时也可能为 `already set`。只读执行 `/sbin/adjtimex`，确认 `freq.adjust: -5963776`，无需再加 `-f`。离线板的返回值 5 表示未同步，不代表调频失败。
- **手动调时（T53，老化前或另机）。** 开机不再强制改年。系统和 RTC 只存公历（1980～2037），波斯历只用于界面。手动先设 SYS 并核验，再写 RTC 并回读。开机取时或手动校时失败会暂停自动回写；查看 `[rtc_sync]` 日志，确认有效日期后手动设时并核对结果。
- **通电老化（T46）。** 重启、改号和调时测试全部结束后，复原设置并核对调频，重新记起点，不拼接上一次手动调频记录。用同一台电脑作参照，在起点、24、48、72 小时记录电脑时间及下面的输出，比较 `SYS − 电脑时间` 相对起点的变化。可同时试呼叫和监控，期间不要调时间或重启。两版都沿用 SYS → RTC 定期校准；RTC 被回写，不能当作独立参照。长时间断电时 RTC 自身走时需另测。

```sh
date '+SYS %Y-%m-%d %H:%M:%S'; head -n 2 /proc/driver/rtc; cat /proc/uptime; /sbin/adjtimex
```

### 卡库迁移与离线回退（工程员）

- 只在有备份和独立恢复手段的隔离台测试。升级包不带 DATA **不等于**不改 DATA：新程序首次启动时会分户读取 992000 字节的旧文件，临时快照写完、同步并逐字节核对后，在同目录替换正式库并同步目录。先确认 `/app/data` 已挂载、可写且有足够空间（快照本身最多 495872 字节，另外至少预留 64 KiB 和文件系统开销）。若旧库损坏、空间不足、卡数为 `-` 或与原记录不符，停测，保存文件及日志，禁止以清库或补录掩盖异常。
- `/app/data/card_data` 为单文件：32 字节文件头、按完整卡号排序的 16 字节有效卡记录、最多 256 笔 32 字节增量。普通操作先写并同步增量，核对后再更新并同步 32 字节提交头；两者均确认后才更新界面。第 257 笔前整理快照。字节数是应用层逻辑大小，不是 Flash 实际写入量。只有未提交尾部可跳过；若已提交数据截短、校验不符或提交状态无法确认，停用异常库，不拿过期备份自动恢复权限。手输 10 位 TAG 保留前导零；开门仍匹配读头全部 12 字节。清本户是一笔操作，恢复出厂以空快照替换，临时文件不作恢复来源。房号 1～3099 和每户 10 张限制不变。`user_data` 仍为 80,000 字节，房号索引增加了来源信息（见下）。
- 主机 `tests/test_card_store.sh` 使用模拟数据，检查迁移、写失败、进程中断、连续整理、满库和离线转换，不能替代实际 NOR/JFFS2 掉电和耗时测试。`tools/card_export.c` 只处理**停止写入后复制到受控主机的离线副本**，只传一个参数时验证并显示格式及总数，第二个参数必须为不存在的输出文件。不要将真实数据放进工程、压缩包、版本库或客户表。

```bash
# 在工程根目录编译；以下两个路径代表受控存放的离线副本和新输出，切勿直接对正在使用的设备操作。
src=app_cu_datin/system/src
cc -std=gnu11 -O2 -pthread -I"$src" tools/card_export.c "$src/card_store.c" "$src/card_file.c" -o /tmp/taba-card-export
/tmp/taba-card-export /path/to/latest-copy
/tmp/taba-card-export /path/to/latest-copy /path/to/new-legacy-file
```

回退目标仅为 `20261221111445`。禁止直接刷回旧 APP、使用升级前历史备份代替当前权限或在两个程序间共享写入。回退前停机并取得**最新**库，校验副本，离线导出并核对每户卡数及完整 ID。维护期间隔离门锁，保证匹配的旧 APP 与转换后的 `card_data` 同时就绪后才启动，实刷保留卡、新增卡和已删卡；转换失败停止回退。更早版本可能另依赖 `user_data` 房号索引，未验证，不在此回退范围内。

### 大厅机设置与恢复（T50、T51、T54、T64～T66）

- `data.ini` 与 `user_data` 分别在同目录写临时文件，刷新、同步并读回核对后替换，再同步目录。若出现保存错误，核对实际值与重启后结果，不假定旧值一定还在。开机配置不可用或恢复状态无法核对时停在 `Fail`，请保留文件和日志，不要自行删除标记或回灌旧卡库。
- `user_data` 中 `home_id` 数组尾部 514 个槽用于 128 块板 × 4 口的来源、有效数量和格式标记。只有读全四路才更新对应板；不能归属的旧号先保留，超出可用容量的旧库只读。`Index not saved` 表示本机提醒索引未保存，不代表分支器写号失败。先读回四路，不要为补索引重复写号。该索引既不参与拨号寻址，也不能证明全网无重号。
- 恢复出厂默认 **No**，联测板只看确认和取消。确认执行会重置配置、索引和测试卡库。先准备并核验文件，通过 `.factory.pending` 记录进度；重启核对卡库是否已替换，未提交则取消，已提交则续交剩余文件，不能确认时停止。仅 T65 在有独立恢复手段的可清空工程样机上验证。

### 呼叫状态的判断依据

大厅机 `system/src/intercom.c` 发出 B0。分支器 `switch/code/msg_event.c` 的 `intercom_receive_dial()` 命中房号且成功投递呼叫事件才回 AA 00。`switch/code/kevin_function.c` 的 `call_home()` 将对应的 RING 和 CALL 置高约 1 秒。快速改拨另一路先撤旧路触发，不改变各户工作状态。两根线由分支器驱动，不能当作室内机接听反馈。

拨号 B0 只有房号，不带分支器地址。同板 M1～M4 重号会被大厅机拒绝；跨板不扫描全网，本机索引已有该号时确认 Yes 仍可保存。跨板同号可能同时响铃或应答冲突，不同住户应使用不同房号。退出提示同样只显示房号，若另一块板仍有该号的已知活动则不报整户退出。

分支器 M1～M4 的工作脚为 P25、P26、P27、P32。M1 实测响铃亮屏时 P25 已低，接听时仍低，挂断后回高。只能报告端口进入或退出工作状态，不能区分响铃、接听、拒接或超时。若要显示接听状态，还需独立的室内机信号。

### 多户监控与退出提示

- **标题取决于仍在工作的被叫，不是最后拨的房号。** 依次拨 1 → X → 2 → X → 3，只要还有一户被叫在工作，就保持 `Calling ...`。全部被叫退出、只剩主动监控才切 `Monitoring ...`。管理员页保留 `Calling Guard ...`。未拨号的纯监控也在空拨号页和待机页显示，不发 B0、不覆盖输入、密码或设置。短按 X 只收起本地显示，不断开音视频、不清除工作口身份。
- **自动退页与手动收起分开处理。** 呼叫页从发出 B0 起计 120 秒，音视频通道从最近一次有效 B4 起计 120 秒。页面先超时时，不立即弹回旧画面；同一通道有新工作口加入或原口开始新一次监控，就重新显示。身份版 B4 重发、退出及 B9 忙回复不触发重显。手动按 X 仍收起当前会话，新加入不会打断操作。X 早于首个工作帧时，只让原匹配窗口内可归属的本次呼叫继承收起状态；改拨、无关监控及自动退页不共用这一标记。
- **方案 A 的右上角标签**为 `Active devices:` / `مانیتورهای فعال:`，数字为被叫和监控合计的工作台数，不是房号、已接听人数或总线在线数。分支器 SW1～SW7 地址必须唯一，按地址和 M 口计数。重发不加，跨板同号分别计，仍有同号工作时不报整户退出。旧板空闲不影响统计；旧板参与或检测到漏报工作口时，本轮隐藏台数，全部结束后下一轮重新统计。
- B0 和 AA 00 不增加台数。分支器确认房号且对应口工作才标为被叫；先收到 B4、拨号前已监控、按 X 重拨后前户 B4 才到均可关联。保留最近 32 次拨号的匹配记录，窗口为确认后 10 秒；一经关联，角色保持到该口退出或活动被替换。X 后原有的 300 ms 排空期内，旧确认仅能补记前户的显示身份，不推进新呼叫。应答本身仍不带地址或事务号。
- 新分支器对四路分别做约 150 ms 双向防抖。B4（开始）、B5（本板全退）和 BB（本板部分退出）携带四字节：拨码地址 0～127、`(活动序号 << 2) | (M 口号 - 1)`、实际房号除以 100 的商及余数。每口序号在 0～62 循环，63 保留以避开编码器的 `0xFF` 空值。重发和退出沿用本次 B4 的房号与序号；大厅机只提示与已知活动相符的退出，旧板空载 B4/B5 保留原控制流程。
- 同板仍有工作口时，匹配的 BB 更新台数和标题，黄色 `Unit XX left` 按先后显示，每条约 2 秒，最多排 4 条，8 秒过期。不回 ACK、不发 B8、不改变音视频和 120 秒保护。重新加入、重拨或会话结束会清理相应提示。BB 若丢失，台数可能暂时偏大；同板全退时由匹配的 B5 一并清除，不猜未上报的房号。
- B4/B5 沿用 AA 01。B5 后按原流程发 B8，约 800 ms 查询期间不闪 0、不提前切标题。收到 B9 忙或新 B4 后再显示更新及相应退出提示；无人再监控则直接结束，不额外等 2 秒。关闭通道不依赖大厅机统计的台数。
- 现场称 CAN，当前为 9600 8N1 串口帧，不能假定有标准 CAN 仲裁。无逐板轮询或新增周期广播，空闲板不回包。相对旧协议，B4/B5 各增加 4 字节（约 4.2 ms）；一次部分退出最多增加一个 10 字节 BB（约 10.4 ms，含帧尾附加长度）。BB 让开开锁、查号、监控查询和收发忙，按地址等错开 40～480 ms，2 秒仍忙则丢弃，不重发。主机已模拟 128 个地址、512 个活动记录，不能代替多板同时发送、现场线长和干扰测试。

### 分支器与门锁保护

- **切换 SW8 会清除四路自定义号，切回也不会恢复原号。** SW1～SW7 低有效，权重 1/2/4/8/16/32/64，SW8 不参与地址。拨码 2（OUT 3）时，SW8 高为连续 9/10/11/12，低为楼层 109/110/201/202。开机稳定约 40 ms、运行中稳定约 100 ms 后确认；换地址或换模式均恢复新默认号，断电期间改变也在下次开机处理。拨码不变重启保留自定义号。大厅机仍限 1～3099，楼层模式从 OUT 76 起的默认号超限，本次不改。
- 旧板首次升级时保持原拨码并保留 IAP。地址记录仍在 `0x7220`，模式记录追加在 `0x7224`。旧版没有模式记录，首次按当前 SW8 绑定，无法追溯升级前是否换过模式；没有已知地址变化时保留原号。B1 逐项回读校验后才回 AA 00；相同数据且存储一致不再擦写。写失败恢复旧内存值，最多再尝试一次恢复原页。仍为单页，擦写中掉电或持续故障不能保证重启后保留。
- 分支器开锁脚低约 100 ms 发 B2，高立即发 B3，即使 B2 没收到确认也要结束。B2/B3 优先，同板一次只允许一个命令等待 AA 01，每 800 ms 最多重发 3 次。被打断的 B4/B5 保留身份和剩余次数，端口稳定退出后不重发旧 B4。AA 仍无来源地址和事务序号，不能排除跨板或迟到应答误认。
- 大厅机仅接受空载 B2/B3。对讲从首次有效开锁起用单调时钟计时，重复 B2 不续期，收到 B3 立即释放对讲请求，丢 B3 最长约 5 秒。刷卡 1 秒、密码 0.9 秒不变，有重叠时等最后一个有效请求结束才拉低锁控脚。
- 本地刷卡、密码开锁和卡管理共用成功提示音。播放结束或被打断时按当时的公共通道状态判断，不看页面：通话、监控或 B8 查询期间不关功放，空闲时照常关闭。最后一路退出并确认空闲后，仍由对讲逻辑关闭功放并在约 2 秒后重新打开。
- B8 只由已上报且仍工作的板回复。高电平抖动期间推迟判断，约 150 ms 确认全退后取消 B9。两次 B9 按地址和运行计时错开，正常安排在解析 B8 后 20～320、360～660 ms，超过约 700 ms 不再补发。128 地址同起点模拟仅验证两轮时隙组合不同，不能保证多板同时发无碰撞。
- 大厅机 UART2 经 U105（82C250Y）接差分线；分支器仍用 UART1、原帧尾附加长度及两次 10 ms 接收等待。缓冲区满时不覆盖旧数据，不发送半帧，接收溢出后不拼接缺口两侧的字节。软件计时累计等待期间的毫秒数，取消或重设后已入队的旧回调失效。仅合法主站命令刷新在线，5 秒未收到则 LED 每 500 ms 翻转。

**双端台架步骤（未实测）：**

按本地 `test/TABA大厅机内部测试记录.xlsx` 的「本次联测」操作，点蓝色编号看步骤，在分表组末选择结论。沿用已升级的 OUT 1 和实际房号，不为常规测试改变拨码。

- **升级和重启**：先 T25 备份、核对卡库，再 T35 核对包头、应用 MD5 和单户。合用重启过程做 T47 Logo 期间首户监控、T52 两路串口。再做 T48 正式面板快拨、T55 房号超限重读、T51 出厂取消、T50 设置重启、T54 改号快退，最后 T53 双历并恢复时间。需要三块板的 T54-A 先于老化或另机做。
- **T46 老化**：记新起点后可并行测常规通话。分表「多户通话与台数」第 100～103 行填完整公历日期和时间，F 列计算 SYS 相对电脑的秒差及较起点的变化。

- **T56 通话中刷卡**：隔离台使用模拟负载。M1 接听后，在大厅机刷有效卡，确认开锁、成功音正常；提示音结束后不按键，让 M1 继续说话至少 10 秒，确认大厅机能听到，再核对反向声音。另测纯监控、按 X 收起后刷卡、空闲刷卡。**T57 室内机远程开锁短响另测**：同一户分别在通话、纯监控和不开锁对照下各做 3 次，记录哪端响、按下或松开时响、是否失声。有条件同步看功放和供电波形。不能用 T56 结果代替。
- **T43 ⑤～⑦ 超时再监控**：拨 M1 并保持通话，全程不按 X。拨出约 90 秒时让 M2 主动监控，再让 M1 退出。约第 120 秒大厅机自动回拨号页，M2 仍在监控。此时让同板 M3 加入，应重新显示 `Monitoring ...`、2 台。M2 退出后应显示 1 台及 `Unit XX left`（M2 实际房号），最后 M3 退出回拨号页。若加入时仍有被叫工作，标题应为 `Calling ...`。另起一轮改用 X 主动收起，新加入不弹回；全部退出再监控应正常显示。
- **T36 三户退序**：每轮重新拨三户，分别保持工作；先做 2→3→1 和 1→2→3 两种退出顺序，间隔超过 2 秒。前两次退出后应仍为 `Calling ...`，右上 3→2→1，最后退出才退页。旧版固定拨 1、2、3 后先退 1、2 的现场反馈在标准帧回放中未复现，若再现请保留从首次拨号开始的录像和串口日志。

- **T49 快速按 X**：在亮屏前、亮屏后各短按 X，核对原呼叫不重弹。另测未分配号后 X、另一户独立监控、新拨号及全退后重入。T58～T63 是审计 #10～#15 的观察项，本包不据此改策略。

**以下扩展操作与 T64～T69 故障、清库、脉宽、切换拨码等工程测试请另用可恢复的隔离台，不在老化板或现场设备上做。**

1. 扩展测试如需升级其他板，先记录原房号和拨码，保持拨码不变，保留 IAP 数据，单独烧录分支器并回读原房号。以下以拨码 2（OUT 3）为例，M1/M2/M3 设为 99/96/98。先核实三路同时工作时 P25/P26/P27 均低；M3 退后仅 P27 回高，M1 再退仅 P26 低，M2 最后退则全高。若工作脚不能独立变化，先排查接线、室内机和分支器硬件。
2. 大厅机拨 99，M2、M3 同时监控。M3 退：`Calling ...` + `Unit 98 left`；M1 退：`Monitoring ...` + `Unit 99 left`；M2 退：按 B5/B8 收尾。再不拨号，由 M1、M2 主动监控，M2 退：`Monitoring ...` + `Unit 96 left`。分别复查英文、波斯语、待机钟恢复和短按 X 后不重新弹出。
3. 将两户分到两块板，验证第一板全退时另一板回复 B9，最后一板全退时无 B9。混接旧板验证未知房号不提示，再测重入、读房号、开锁、心跳及多板并发。记录丢帧、重试和音视频是否中断。
4. 只在隔离台用模拟负载测开锁。覆盖按下后很快松手、丢开始确认、丢结束信号、监控与开锁相邻发生、再次按键、刷卡或密码重叠。快速改拨两路核对旧触发先撤；停止大厅机发送但保留其他分支器流量，核对离线闪灯及恢复。
5. 最后测试 SW8。记录四路自定义号，先确认同拨码重启不丢；通电切换后核对新模式四路默认号并试拨。重新写四路，断电切回，再上电核对另一模式默认号。结束后按原记录恢复设置。

## 5. 未完成／需接手人确认

| 状态 | 验收动作与通过条件 |
|---|---|
| **v2.1.18_dev_aging（待实机联调）** | 按「本次联测」核包、完成设置复测并记 T46 起点。优先 T43 ⑤～⑦ 自动退页和 X 对照、T36 六种退序、T49 快速收起、T38 混合、T39 纯监控、T56 通话中刷卡、T57 短响观察。再做 T41～T42 快退与重入和 T45 双语；有条件做 T37 四路、T40 跨板、T44 混用。−91 ppm 仅有单板手动试验数据，需多板实测后再定量产参数。旧版本反馈不代表本版通过。 |
| **v2.1.14_dev（历史回归项）** | 先做 T25 留卡、备份和升级后复核。T30 波斯语字形和菜单，T31 四路房号字号、方向与保存，T32 拨号上限，T33 删卡确认，T34 开锁等待后原页重试。T33 与 T22 合测，不重复删卡；T30 与 T24 共用照片。T21 在改号前做，T23 改钟与 T46 老化分开。T27、T28 由工程员执行。 |
| **T29 起呼时两声短响（本轮暂缓）** | 反馈有效户起呼时出现，空号没有。3 号视频中，铃铛按键音和持续铃声之间有两次冲击（原片 1.220、1.531 秒，相隔约 311 ms）。正常起呼模拟只请求一次键音，数字键已开功放，未再写 GPIO66；分支器正常发一次 B4，丢首次确认后才约 800 ms 重发。后续恢复时先按内部表 T29 ①② 对照同一户正常呼叫与主动监控，两端分别录音。记录 `monitor start` 次数，结合 GPIO66、61、7 和实际通道的 RING、CALL、工作脚波形确认声源。 |
| **大厅机监控期间改号（T10-A 反馈通过）** | T10-A 在 OUT 3 在线时测试。室内机保持监控，M1 从 9 改为 94 按 OK，预期显示 Online / Busy（波斯语 مشغول），恢复 9 并留在 M1。主机模拟确认占用及结束查询期间不发送写入，收到其他监控回复时仍忙。等全部监控结束约 2 秒，原页重新输入并按 OK，确认只写一次、回读一致才提示成功。退出重读并试拨。此前视频中的 Fail 仅作对照。M1 的 P25 在响铃亮屏时已拉低，不能据此判断住户已接听。 |
| **旧版大厅机呼叫（方案 A 反馈通过，精确状态暂缓）** | T11～T15 及加测项按方案 A 验收。住户和管理员响铃、接听时保持 Calling。结束后查询约 800 毫秒，无其他监控回复才返回。按 X 仅本地退页并清号。无房号确认约 3 秒，或空闲起呼匹配后约 10 秒仍无工作信号，显示 Unavailable 约 2 秒。另测快速重拨、已有监控、两路先后结束和通信中断后 120 秒退页。旧版回复没有呼叫标识，不能精确识别接听、某户挂断或极迟的旧回复。 |
| **12.18 分支器呼叫（已升级，T16、T16-A 反馈通过）** | 分支器单独升级，不随大厅机包下发。T14-A 核对多路先后退出时不再补发过期忙状态。T16、T16-A 仅在隔离台对照默认 1 与未配置 1025、楼层 201 与未配置 111。再实际设置 1025、111，核对回读与响铃通道，恢复原配置。主机模拟覆盖 512 万次拨号，不能代替实机验收。 |
| **分支器房号保存（12.28 新版待 T05 实测）** | `tests/test_brancher_rooms.sh` 已模拟拨码 0～127、SW8、写失败和主循环收发，未在 MCU 上验证。先记录原房号，验证旧板升级时需保留 IAP 数据且保持原拨码。按 T05 先确认拨码 2、编号 3 的房号 9/10/11/12 改为 99/96/98/93，分别重启大厅机和分支器后重读并试拨。最后在测试板上断电换拨码，核对新地址的默认房号。 |
| **待上机：正式面板键位** | 11 月 28 日的临时面板映射已撤回。以实际丝印验收：菜单 ↑/↓ 各移动一项，管理员键呼叫管理员，输入测试房号后铃键呼叫对应住户。四个逻辑键的扫描码依次为 `07 06 00 01`；`00` 是有效键码。记录面板批次，不能用临时面板的验证结果代替。 |
| **待台架：门锁实际脉宽** | 密码和刷卡复位已与页面、读卡轮询解耦，主机模拟已过。用隔离台架和模拟负载测锁控输出：正确密码约 0.9 秒，欢迎页立即退出仍准时释放，再进页面不重触发；已登记卡约 1.0 秒，无效凭据不动作。单独对讲收到 B3 立即释放，丢 B3 时约 5 秒自动释放，重发 B2 不延长，重叠时不被另一来源提前关闭。未测得实机波形前不要标记已验收。 |
| **观察项：首页连续短按 X** | 四位边界修复保留；`12345` 显示 `1234`，短按 X 松手后为 `123`，再按 `5` 为 `1235`。连续退格性能实验因手感无明显改善已撤回，不是交付功能。若仍明显迟滞，记录面板、包版本、按键次数及屏幕录像，再决定是否优化。顺便复查按键音一次、长按 X 仍进密码页。 |
| **待接收方：新机复建与联调** | 在另一目录解压后完成路径检查、18 项主机回归和一次 `-all-sdk`；核对新包只含预期分区。随后与匹配的室内机、分支器验证呼叫、对讲、读写测试房号及刷卡。记录板卡/分支器版本、包头版本、哈希和测试结果。另见 `switch/大楼机系统 压力测试表26.01.05.xlsx`。 |

## 6. 手动打包整套工程

交付压缩包可以命名为 `taba_batin`，仓库实际目录是 **`taba_datin`**。保留 `app_cu_datin/` 与 `AK37E_SDK_V1.03/` 同级，同时带上 `switch/`、`tests/`、`tools/card_export.c`、文档、UI 资源、预编译库、SDK 工具链压缩包和已核验的升级包。不要用 `autobuild.sh -bk` 做整项目交接：它只备份应用，不含旁边的 SDK 和分支器。

先确认交接源码已提交，记录 `git rev-parse --short HEAD`。在工程**上一级目录**操作；以下示例打包当前磁盘文件（包含当前参考固件，不依赖固件已提交），只交付给有对应 SDK 授权的接收人。先检查 SDK 的配置/数据分区、镜像和本地文件是否含现场住户、卡、凭据或个人配置，不交付未经审核的数据。使用 Linux `tar` 保留权限和链接，不用 `-h` 展开链接，也不要在工程目录内生成压缩包。

```bash
tar --exclude=.git --exclude=.claude --exclude=.codex --exclude=.agents \
    --exclude='taba_datin/AK37E_SDK_V1.03/upgrade/archive' \
    --exclude='taba_datin/test/TABA大厅机内部测试记录.xlsx' \
    -czf taba_batin-handoff.tar.gz taba_datin/
sha256sum taba_batin-handoff.tar.gz > taba_batin-handoff.tar.gz.sha256
```

将压缩包、校验文件及交接提交号一并给接收方。接收方先 `sha256sum -c taba_batin-handoff.tar.gz.sha256`，在空目录解压，再按第 2 节配置路径。若只提交了源码而没有提交构建产物，**不能用 `git archive HEAD` 代替以上步骤来取得当前固件**；应另附核过哈希的升级文件。

---

# 历史变更记录


以下为历史记录，旧版 RFID 的 UNIT、SAVE 和 ERASE 操作不再适用于当前版本。

## 2026-06-09（Output 房号设置页错误后按键和 X 删除行为修正）

### 问题描述：

在 Output 中输入分支器号后进入房号设置页，读到房号如 `9,10,11,12`，如果把其中一个房号改成重复房号，例如把 `10` 改成 `9`，系统会正确报错变黄并显示 fail，但报错后无法再通过上/下键移动焦点。另一个问题是房号输入框中已有数字时，按 `X/*` 应先删除一位，删完后再退出当前页，但旧逻辑会直接退出。

### 问题原因：

问题发生在 `layout_home_id_set.c`。重复房号或已存在校验失败后，`HomeIdSetClass.set_status` 会进入失败状态，而上/下/确认键在主层检测到 `set_status != HOME_ID_SET_STATUS_NONE` 后直接返回，导致错误提示显示期间焦点移动被锁住。同时，失败后当前输入框的 dirty 状态没有清除，提示消失后移动焦点仍可能再次保存同一个错误值并再次失败。`home_id_set_key_star_up()` 原先无条件返回 Output，没有先处理当前输入框退格。

### 解决方法：

将失败/已存在提示改为可被按键关闭的非阻塞提示，上/下/确认/X 操作会先关闭当前错误提示，再继续正常处理焦点移动或返回逻辑；重复房号或已存在校验失败时清除当前输入框 dirty，避免同一个错误值反复阻塞移动；`X/*` 在当前输入框有内容时先删除一位并重画输入框，删空后再次按才返回 Output。

### 涉及文件：

- `app_cu_datin/system/layout/layout_home_id_set.c`
- `tests/test_home_id_set_focus_replace.sh`
- `task_plan.md`
- `findings.md`
- `progress.md`

### 具体修改：

- 新增 `home_id_set_status_prompt_close()`，用于关闭失败/已存在提示并清理提示计数和重绘标志。
- 上/下/确认键进入主层处理时，先调用提示关闭函数，再判断是否仍有不可打断状态。
- 重复房号或已存在校验失败时清除 `home_id_input_dirty[HomeIdSetClass.cur_focus]`。
- `home_id_set_sub_number()` 改为删除光标前一位，避免清错下标。
- `home_id_set_key_star_up()` 改为有输入时先退格并刷新显示，输入为空时才返回 `layout_OutPUT`。
- 扩展 `tests/test_home_id_set_focus_replace.sh`，锁定错误提示关闭、dirty 清理、退格删除和 `X/*` 退出边界。


## 2026-06-09（大楼机通话结束后功放延时恢复）

### 问题描述：

大楼机当前通话或监控结束时会关闭摄像头和咪头，但功放仍保持打开状态。用户要求通话结束时同步关闭摄像头、咪头和功放，并在等待 2 秒后由软件重新打开功放。

### 问题原因：

通话/监控开始路径会打开摄像头、功放和咪头，但结束路径集中在 `monitor_status_check()` 中，`INT_READ_MONITOR_STATUS` 800ms 收尾和 `INT_TALK` 2 分钟超时强制关闭都只关闭了摄像头和咪头，没有关闭功放。直接在结束路径阻塞等待 2 秒会影响 CAN 收包、心跳检查和业务状态释放，因此不能使用 `ak_sleep_ms(2000)` 做同步等待。

### 解决方法：

在通话输出关闭时统一关闭摄像头、咪头和功放，并记录关闭时间；由 `intercom_event_detect()` 周期检查，超过 2 秒后重新打开功放。如果 2 秒内又开始新的通话/监控，先取消上一次延时恢复状态，再立即打开功放，避免影响新通话。

### 涉及文件：

- `app_cu_datin/system/src/intercom.c`
- `app_cu_datin/system/src/intercom.h`
- `tests/test_intercom_amplifier_recovery.sh`
- `docs/superpowers/specs/2026-06-09-intercom-amplifier-delayed-reopen-design.md`
- `docs/superpowers/plans/2026-06-09-intercom-amplifier-delayed-reopen.md`

### 具体修改：

- 新增 `INTERCOM_AMPLIFIER_REOPEN_DELAY_MS 2000`，明确功放延时恢复时间为 2 秒。
- 新增功放延时恢复 pending 状态和 `g_amplifier_reopen_time` 时间记录。
- 新增 `intercom_talk_output_close_then_reopen_amp()`，统一关闭摄像头灯、摄像头电源、咪头和功放。
- 新增 `intercom_amplifier_reopen_check()`，在事件循环中超过 2 秒后重新打开功放。
- `intercom_monitor_start_process()` 新增取消 pending 逻辑，新通话开始时立即恢复功放打开状态。
- `monitor_status_check()` 中两个通话结束路径统一改为调用关闭输出 helper。
- 新增 `tests/test_intercom_amplifier_recovery.sh`，静态校验关闭摄像头/咪头/功放、2 秒恢复、新通话取消 pending 和两个结束路径覆盖。


## 2026-06-09（波斯语设置页和密码等待提示显示修正）

### 问题描述：

波斯语下设置界面的 `کارت دسترسی` 显示区域不足，实际显示会被裁剪或错位，表现为类似 `شرب دسترسی` 的异常文本；输入进入设置密码时，如果连续三次密码错误，倒计时提示在英语 `Please wait %d seconds` 下正常，但波斯语会出现大量方框字符，只能看到数字部分。

### 问题原因：

设置页卡管理文本沿用了英语短文本坐标和宽度，波斯语文本更长且需要按 RTL 视觉方向显示，旧区域过窄并可能压到右侧焦点箭头。密码三次错误倒计时提示原先在代码里硬编码英语字符串，没有进入 `language.c` 的多语言表，也没有给波斯语预留更宽的显示区域。

### 解决方法：

为密码等待倒计时新增多语言字符串，波斯语下使用 `لطفا %d ثانیه صبر کنید` 并扩大显示区域；设置页 `کارت دسترسی` 在波斯语下使用独立坐标、更宽文本框、较小字号和右对齐显示，同时限制右边界不覆盖焦点箭头。

### 涉及文件：

- `app_cu_datin/system/layout/language.c`
- `app_cu_datin/system/layout/language.h`
- `app_cu_datin/system/layout/layout_password.c`
- `app_cu_datin/system/layout/layout_settings.c`

### 具体修改：

- 新增 `STR_PASSWORD_WAIT_SECONDS`，将 `Please wait %d seconds` 纳入多语言表。
- `language.c` 增加波斯语等待提示 `لطفا %d ثانیه صبر کنید`。
- `display_delay_message()` 改为通过 `font_str(STR_PASSWORD_WAIT_SECONDS)` 获取模板，不再硬编码英语。
- 波斯语密码等待提示区域从英语区域扩展为 `{{70, 150}, {340, 40}}`，避免长文本显示不全。
- `set_card_set_font_display()` 在波斯语下改用 `{{300, 96}, {120, 30}}`、字号 `18`、`RIGHT_MIDDLE` 对齐。
- 设置页波斯语卡管理文本会按右侧焦点箭头位置动态限制宽度，避免文字覆盖箭头。


## 2026-06-05（RFID TAG 单删状态返回和 ERASE 三态文案）

### 问题描述：

RFID 单张删卡流程中，TAG 输入或刷卡确认后会回填 `UNIT` 和 `SAVE`，但焦点仍停在 `TAG` 时，按返回键曾被当成 TAG 退格，可能把 `0015153840` 删除成 `001515383`；如果继续编辑已确认 TAG，也可能残留旧 UNIT/SAVE 上下文。另一个显示问题是 `ERASE` 行默认就显示整户删除含义，不利于区分默认状态、整户删除和单张删卡。

### 问题原因：

TAG 确认成功后没有切入与 UNIT 确认一致的确认层，`*` 键处理优先命中主层 TAG 输入退格逻辑；已确认 TAG 再编辑时，旧逻辑只取消 TAG 确认状态，没有同步清理由 TAG 反查出来的 UNIT/SAVE。`ERASE` 文案原先只按 TAG 是否确认做二分，未区分默认状态和 UNIT 房间操作状态。

### 解决方法：

TAG 确认成功后进入确认层并关闭主层 TAG 刷卡输入请求，使返回键走统一 reset 流程；已确认 TAG 被继续输入或退格前，先退出本次单删确认上下文并清理旧 UNIT/SAVE；`ERASE` 行改为三态显示：默认 `ERASE`，确认 UNIT 后显示 `ERASE ALL`，确认 TAG 后显示 `ERASE TAG`。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/layout/language.c`
- `app_cu_datin/system/layout/language.h`
- `tests/test_card_prompt_interaction.sh`

### 具体修改：

- 新增 `card_manage_cancel_confirmed_tag_context()`，已确认 TAG 被继续输入或退格前，清除旧 UNIT、旧 SAVE、删除用 TAG 缓存和房号缓存。
- TAG 确认成功后设置 `CardManageClass.cur_focus.layer = CARD_MANAGE_MAIN_LAYER_CONFIRM`，并调用 `card_manage_update_tag_fill_request()`，避免返回键继续按 TAG 输入退格处理。
- 默认 `ERASE` 文案去掉冒号，旧 `ERASE ROOM` 改为 `ERASE ALL`。
- `Erase_font_display()` 改为三态选择：默认显示 `ERASE`，`card_manage_room_operation_active` 时显示 `ERASE ALL`，`card_manage_tag_confirmed` 时显示 `ERASE TAG`。
- `STR_CARD_MANAGE_ERASE_ROOM` 重命名为 `STR_CARD_MANAGE_ERASE_ALL`，同步更新多语言表。
- 扩展静态测试，校验 TAG 确认后进入确认层、已确认 TAG 编辑会退出单删上下文、`ERASE` 文案三态显示，并禁止旧 `ERASE ROOM`。

## 2026-06-03（UNIT 房号设置页输入替换和 dirty 保存）

### 问题描述：

UNIT 房号设置页中，M1-M4 输入框上下或确认切换焦点时，原先会清空当前对话框里的房号；调整为不清空后，又发现已经输入或保存过的房号在第二次移动经过时仍会触发保存，可能因为重复校验导致输入框变黄，用户会误以为操作异常。

### 问题原因：

旧逻辑在 `home_id_set_key_up_up()`、`home_id_set_key_down_up()`、`home_id_set_key_ring_up()` 切换焦点时直接清空当前输入框；改为保留显示后，按键处理仍在切换前无条件调用 `set_home_id_number()`，无法区分“已有显示值”和“本次用户刚输入的值”，因此读出来的旧房号或已经保存过的房号也会被再次保存和校验。

### 解决方法：

焦点切换时不再清空已有房号，只在用户开始输入数字时替换旧值；同时为 M1-M4 增加本次输入标志，只有当前输入框本次按数字输入过，切换焦点时才允许触发保存。未输入过的旧房号只显示和移动焦点，不再重复保存。

### 涉及文件：

- `app_cu_datin/system/layout/layout_home_id_set.c`
- `tests/test_home_id_set_focus_replace.sh`

### 具体修改：

- 新增 `home_id_replace_on_next_input[]`，读房号刷新或切换到已有内容输入框后，标记下一次数字输入需要先清空旧值。
- 新增 `home_id_set_prepare_input_replace()` 和 `home_id_set_mark_replace_on_next_input()`，实现“选择不清空，输入时替换”。
- 新增 `home_id_input_dirty[]`，只有用户本次数字输入成功写入后才置为 dirty。
- 新增 `home_id_set_save_dirty_current()`，上/下/OK 切换焦点时未 dirty 直接移动，dirty 才调用保存逻辑。
- `set_home_id_number()` 从 `void` 改为 `bool`，返回是否真正发起 `Intercom.set_id()`，避免依赖旧的 `Intercom.status`。
- 保存失败或弹出房号已存在确认框时不移动焦点；真实发起保存或保存成功后清除 dirty，避免二次路过重复保存。
- `home_id_set_add_number()` 改为先判断 `index <= max_index` 再写 `show_id[index]`，避免满 4 位后继续按数字造成越界写入。
- 扩展静态测试，校验焦点切换不清空、数字输入前替换、输入后置 dirty、按键保存必须经过 dirty guard。
## 2026-06-04（RFID 房间操作状态隔离、残留清理和按键音修正）

### 问题描述：

确认 `UNIT` 进入房间操作后，如果焦点移动到 `TAG` 或刷卡，容易让用户误以为进入了单张删卡或卡未添加；确认 UNIT 后未保存直接返回，再进入 TAG 输入错误卡号，弹窗关闭后可能重画上一次留下的 `SAVE:0` 或旧 TAG 卡号；另外在 TAG 焦点刷入未保存卡后，错误提示消失可能导致按键音消失。

### 问题原因：

UNIT 房间操作和 TAG 单张删卡曾共用部分焦点和刷卡填充路径，房间操作中的刷卡显示可能写入 TAG 单删输入缓存；未保存退出路径没有统一清理房间卡数量、旧刷卡 TAG、TAG 输入和成功显示标志；`CARD_TAG_FILL_MODE` 结束时依赖可能已被提示框清掉的 `tag_fill_request` 判断返回模式，导致主层 TAG 刷卡失败后可能错误回到 `CARD_ADD_CARD_MODE`，而该模式会抑制普通按键音。

### 解决方法：

通过显式房间操作状态隔离 UNIT 路径和 TAG 单删路径：确认 UNIT 后进入房间操作模式，TAG 行只作为当前卡号显示，不再接收键盘输入、退格或刷卡填充；未保存返回和 TAG 错误关闭时统一清理临时结果；TAG 填充流程结束后按当前页面层级决定回到 idle 还是 add-card，避免错误提示后按键音丢失。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/src/swiping_card.c`
- `tests/test_card_prompt_interaction.sh`

### 具体修改：

- 新增 `card_manage_room_operation_active`，确认 UNIT 成功后进入房间操作模式，退出或成功提示关闭时离开该模式。
- 新增 `card_manage_tag_entry_enabled()`，只有 RFID 主层、TAG 焦点、未进入房间操作且无提示框时，才允许 TAG 键盘输入或刷卡填充。
- 房间操作模式下，TAG 行不再接收数字输入、退格或刷卡单删填充，避免客户误以为可以通过 TAG 输入添卡。
- TAG 单删准备成功不播放成功音；卡不存在或卡号错误时播放错误音并显示 `Card number error`。
- TAG 反查补全 UNIT 时，显示层按直接输入格式显示，短房号如 `9` 不再显示为 `0009`。
- 新增 `card_manage_clear_transient_result_state()`，统一清理 SAVE 数量、旧刷卡 TAG、TAG 输入、TAG 确认状态和刷卡成功标志。
- 新增 `card_manage_reset_main_input_state()`，从确认层按 `*` 返回主界面前回到 `UNIT_FOCUS`、`CARD_MANAGE_MAIN_LAYER`、`CARD_IDLE_MODE`，并清空旧房号输入和临时结果。
- TAG 错误提示关闭时不再按旧 `CARD_ADD_CARD_MODE` 缓存重画 TAG/SAVE，避免错误弹窗消失后旧值重新出现。
- 新增 `card_manage_card_result_display()`，房间操作中的刷卡结果只做原始卡 ID 到屏幕 TAG 数字的显示转换，不修改 TAG 单删输入状态。
- `CARD_TAG_FILL_MODE` 结束时按 `CardManageClass.cur_focus.layer` 返回：RFID 主层回 `CARD_IDLE_MODE`，确认层房间操作回 `CARD_ADD_CARD_MODE`，避免 TAG 错误提示后按键音消失。

## 2026-06-04（RFID TAG 单张删卡与同级输入）

### 问题描述：

RFID 原有删除逻辑主要面向整户删除，无法在主界面直接输入或刷入 `TAG` 后删除单张卡；早期单删方案还存在必须先确认 `UNIT`、`TAG` 输入区域遮挡右侧箭头、`TAG confirmed` 弹窗观感奇怪、单删错误显示房号错误、`ERASE ROOM` 显示不全等问题。

### 问题原因：

旧逻辑没有独立的 TAG 输入和确认状态，刷卡数据存储为原始 `ID:` 十六进制字符串，而界面显示的是转换后的纯数字 TAG；同时 TAG 操作路径曾绑定在 `CARD_MANAGE_MAIN_LAYER_CONFIRM`，导致 TAG 不能与 UNIT 同级输入，删除时也容易被当前 UNIT 输入框状态误导。

### 解决方法：

将 `TAG` 与 `UNIT` 作为 RFID 主界面同级入口：`TAG` 焦点可手动输入纯数字卡号，也可刷已保存卡自动填充；TAG 确认时从已保存卡数据中反查所属房号，自动补全 UNIT 并刷新该房号卡数；`ERASE` 行用 `ERASE ROOM` / `ERASE TAG` 区分整户删除和单张删除，TAG 错误统一显示 `Card number error`。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/layout/layout_card_manage.h`
- `app_cu_datin/system/layout/language.c`
- `app_cu_datin/system/layout/language.h`
- `app_cu_datin/system/src/swiping_card.c`
- `app_cu_datin/system/src/swiping_card.h`
- `tests/test_card_prompt_interaction.sh`
- `docs/superpowers/plans/2026-06-04-rfid-tag-peer-input.md`

### 具体修改：

- 新增 TAG 输入缓冲、TAG 确认状态和 TAG 输入替换标志，支持主界面直接输入纯数字 TAG。
- 新增原始卡 ID 到屏幕 TAG 纯数字的转换逻辑，TAG 格式保留前导 0，例如 `0014246460`。
- 新增按 TAG 反查已保存卡槽、按原始卡 ID 判断是否已保存、按 TAG 反查房号并回填 UNIT 的逻辑。
- 新增 `CARD_TAG_FILL_MODE` 和 `SwipingCard.tag_fill_request`，TAG 焦点刷卡只填充 TAG，不走普通开门验证。
- TAG 刷卡填充前先确认卡已保存；未保存卡显示 `Card number error` 并播放错误音。
- TAG 确认后不再弹出 `TAG confirmed`，而是刷新 UNIT、SAVE 卡数和 ERASE 文案。
- `ERASE` 行改为动态显示：TAG 未确认或无 TAG 时显示 `ERASE ROOM`，TAG 确认后显示 `ERASE TAG`。
- `ERASE` 删除逻辑调整为：TAG 为空时删除当前 UNIT 整户；TAG 有值且确认成功时删除反查到的单张卡；TAG 未确认或找不到时显示 `Card number error`。
- 删除单张卡后重新统计当前房号 10 个卡槽的非空数量，避免中间空槽导致数量显示错误；如果该房号已无卡，则从 `UserData.unit_number[]` 中移除该房号。
- TAG 显示区域收窄到 `{{160, 71}, {240, 40}}`，避免覆盖右侧选择箭头。
- `ERASE` 文案显示区域加宽到 `{{33, 114}, {200, 40}}`，避免 `ERASE ROOM` 显示不全。
- 新增 `Card number error`、`ERASE ROOM`、`ERASE TAG` 等多语言字符串。





## 2026-06-03（RFID 保存/删除提示关闭后焦点回 UNIT）

### 问题描述：

RFID 卡管理页中，输入房间号进入添卡或删卡操作后，如果在 `SAVE` 或 `ERASE` 上触发成功提示，提示关闭后选择箭头仍停留在 `SAVE` 或 `ERASE`，连续操作下一户时不够方便。

### 问题原因：

提示框关闭逻辑只清除状态并重绘页面，没有根据保存或删除成功场景重置当前焦点；如果在页面重绘后再单独移动焦点，还可能留下旧焦点箭头残影。

### 解决方法：

关闭保存或删除成功提示时，先将焦点状态切回 `UNIT_FOCUS` 和 `CARD_MANAGE_MAIN_LAYER`，再统一重绘 RFID 页面。错误提示不强制回 UNIT，避免用户处理当前错误时丢失操作位置。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`
- `tests/test_card_prompt_interaction.sh`

### 具体修改：

- 新增保存/删除成功提示关闭后的焦点重置逻辑。
- 仅在关闭 `CARD_MANAGE_STATUS_DELETE_CARD` 或 `CARD_MANAGE_STATUS_SAVE_CARD` 时回到 `UNIT`。
- 焦点状态先重置再整页重绘，避免旧 `SAVE/ERASE` 箭头残留。
- 扩展静态测试，校验提示关闭后回到 `UNIT_FOCUS` 和主层。






## 2026-06-02（待机时钟、字体缓冲和删卡越界修正）

### 问题描述：

新增卡管理提示框后，设备在待机或退出待机时可能出现时钟颜色异常、短暂白屏后死机等问题；同时卡管理删除房号时存在把卡号索引当作房号数组下标写入的风险，可能造成内存越界。

### 问题原因：

待机时钟释放逻辑中，`clock_dot_buffer` 分支错误释放了 `analog_clock_dst_buffer`，导致点缓冲泄漏并增加重复释放/错误释放风险；字体渲染临时缓冲未清零，旧像素可能参与红色或白色提示文字绘制；删卡线程参数实际为 `home_id * 10` 的卡片数据起始编号，旧逻辑却直接作为 `UserData.unit_number[]` 下标使用。

### 解决方法：

修正待机时钟各缓冲的释放对象和初始化逻辑；字体缓冲分配后先清零并增加分配失败处理；删卡时先按 `home_id` 在 `UserData.unit_number[]` 有效范围内查找真实位置，找到后前移后续房号并更新计数，不再直接使用卡片起始编号写房号数组。

### 涉及文件：

- `app_cu_datin/ui_lib/analog_clock.c`
- `app_cu_datin/ui_lib/font_decodec.c`
- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/layout/layout_card_number.c`

### 具体修改：

- 在 `analog_clock_dst_init()` 中对 `analog_clock_dst_buffer` 分配后的内存清零。
- 在 `analog_clock_deinit()` 中将 `clock_dot_buffer` 与 `analog_clock_dst_buffer` 分别释放并置空。
- 在 `font_decodec()` 中增加字体缓冲分配失败判断，并在分配成功后执行 `memset` 清零。
- 在卡管理页和删卡房号页新增按 `home_id` 删除 `UserData.unit_number[]` 的逻辑，避免 `home_id * 10` 作为数组下标造成越界。
- 删除卡槽前增加 `card_base` 范围检查，避免访问超过 `USER_CARD_TOTAL` 的卡片数据。
- 提示框显示区域同步 `rfid_focus.png` 实际尺寸，使用 `{{152, 73}, {236, 66}}`。



## 2026-06-01（RFID 提示框资源替换）

### 问题描述：

卡管理提示框使用纯色背景时辨识度不足，错误/成功提示不够清晰；用户新增 `rfid_focus.png` 作为 RFID 消息框背景，需要替换旧的纯色消息框，并按结果类型区分文字颜色。

### 问题原因：

旧提示框由程序绘制纯色矩形，容易与背景和底层文字混在一起；提示框尺寸和坐标未跟随新资源统一，且 UNIT、TAG、ERASE、SAVE 右侧输入/输出列位置过靠左，部分内容会压到 `ERASE:` 标签显示区域。

### 解决方法：

卡管理页和删卡房号页统一使用 `rfid_focus.png` 作为提示框背景；错误提示使用红色文字，成功提示使用白色文字；提示框按用户确认的位置显示，并统一右侧输入/输出列的横坐标。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/layout/layout_card_number.c`
- `app_cu_datin/system/ui/rom.h`
- `app_cu_datin/system/ui/r/img/card_maneage/rfid_focus.png`
- `tests/test_card_prompt_interaction.sh`

### 具体修改：

- 将卡管理页提示框改为绘制 `ROM_R_IMG_CARD_MANEAGE_RFID_FOCUS_PNG`。
- 将删卡房号页提示框同步改为绘制 `ROM_R_IMG_CARD_MANEAGE_RFID_FOCUS_PNG`。
- 错误提示文字颜色设置为 `0xFFFF0000`，成功提示文字颜色设置为 `0xFFFFFFFF`。
- 提示框位置使用 `left=152, top=73`，显示区域使用资源实际尺寸 `236x66`。
- 将 UNIT、TAG、ERASE、SAVE 右侧输入/输出列统一移动到 `x=160`。
- 静态测试禁止继续使用旧的纯色提示框宏，并校验 RFID 资源、提示颜色和位置。



## 2026-05-29（卡管理提示框缩小和残留清理）

### 问题描述：

卡管理提示框尺寸偏大、位置不够合适；保存或删除提示框消失后，`TAG:` 后的卡号以及 `SAVE:` 后的数量仍可能残留在界面上。

### 问题原因：

提示框关闭后只做局部擦除和重绘，未区分当前是否仍处于添卡模式；保存和删除操作已经将刷卡模式切回空闲，但旧的卡号缓存、房间卡数量和成功显示标记仍可能被定时刷新逻辑再次绘制出来。

### 解决方法：

缩小并调整提示框位置；提示框关闭时根据 `SwipingCard.mode` 判断是否仍在添卡模式，如果仍在添卡模式则重画当前卡号和数量，如果已经退出添卡模式则清空 TAG 和 SAVE 后面的结果信息。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/layout/layout_card_number.c`
- `tests/test_card_prompt_interaction.sh`

### 具体修改：

- 将卡管理页提示框调整为 `left=115, top=59, width=250, height=75`。
- 将删卡房号页提示框同步调整为 `left=115, top=59, width=250, height=75`。
- 新增结果字段清理逻辑，清除 `TAG:` 后的卡号和 `SAVE:` 后的数量显示。
- 保存或删除后清空 `SwipingCard.string_buf[10]`、房间卡数量缓存和 `SwipingCard.success_show`，避免旧值被定时重画。
- 提示框关闭时按 `SwipingCard.mode == CARD_ADD_CARD_MODE` 区分重画旧值还是清掉旧值。
- 当前 GUI 库没有圆角矩形 API，因此未实现真实 `border-radius: 6px`；如后续必须圆角，需要新增底层绘制能力或使用圆角图片资源。



## 2026-05-29（卡管理弹窗和 Logo 修正）

### 问题描述：

英文底部 `TABA Electronics` logo 中 `TABA` 最后一个 `A` 显示异常；卡管理错误/成功提示框与背景颜色接近，覆盖底字后不够像独立弹窗；弹窗关闭后可能留下输入框、卡号或标签残影；UNIT、TAG、ERASE、SAVE 右侧列位置不统一。

### 问题原因：

英文 `TABA` 文本框宽度过窄导致字体被裁剪；旧弹窗背景与页面背景接近，且只擦除局部区域时无法稳定清理底层文字；卡管理右侧输入/输出区域坐标不一致，`ERASE` 行更容易出现对齐和覆盖问题。

### 解决方法：

恢复 `TABA` 足够宽的文本显示区域，同时收紧 `Electronics` 与 `TABA` 的视觉间距；提示框改为更明显的背景色并覆盖底字；关闭弹窗后重绘上半页；统一卡管理右侧输入/输出列坐标。

### 涉及文件：

- `app_cu_datin/system/layout/layout_base.c`
- `app_cu_datin/system/layout/layout_card_manage.c`
- `app_cu_datin/system/layout/layout_card_number.c`
- `tests/test_bottom_logo_language.sh`
- `tests/test_card_prompt_interaction.sh`

### 具体修改：

- 英文 `TABA` 使用足够宽的文本框，避免最后一个 `A` 被裁剪。
- 调整 `Electronics` 坐标，使其与 `TABA` 更靠近但不重叠。
- 卡管理提示框背景改为 `#5D7798`，提高与原页面背景的区分度。
- 弹窗关闭后清理并重绘上半页，减少输入框、卡号和标签残影。
- 卡管理 UNIT、TAG、ERASE、SAVE 右侧输入/输出列统一对齐。
- 保持 `app_cu_datin/autobuild.sh` 和 `AK37E_SDK_V1.03/upgrade/make_image.sh` 不改动；需要只打 APP 分区时继续使用 `partition_image.sh app_resource`。



## 2026-05-26（心跳避让业务通信正式实现）

### 问题描述：

大楼机增加广播心跳后，用户实测在 Output 中连续读取分支器房号时，约第八次左右可能出现“房号不显示”；升级为无心跳版本后，连续几十次未再复现。需要将短期验证过的“业务通信期间暂停心跳”做成正式实现，同时避免分支器在长业务期误判断线闪灯。

### 问题原因：

当前读房号采用链式通信：大楼机发送 `CMD_READ_HOME_ID HOME_ID1`，收到 `CMD_SEND_HOME_ID` 后再继续读取 HOME_ID2/3/4。周期心跳若在业务帧之间插入，会放大链路时序竞争，导致后续房号刷新链条中断；同时分支器在线状态原先只依赖 `CMD_HEARTBEAT`，若业务期暂停心跳，则可能把主站误判为离线。

### 解决方法：

在大楼机侧引入正式的事务型 `bus busy` 机制：业务开始时进入 busy，事务显式结束后继续等待 `500ms` 再恢复心跳，若业务状态异常卡住超过 `4000ms` 才强制释放。分支器侧则把“主站在线刷新”从心跳专用扩展到任意成功解析的有效主站命令。

### 涉及文件：

- `app_cu_datin/system/src/intercom.h`
- `app_cu_datin/system/src/intercom.c`
- `switch/code/msg_event.c`
- `tests/test_intercom_heartbeat_deferral.sh`
- `tests/test_brancher_heartbeat.sh`

### 具体修改：

- 在大楼机协议头中新增 `INTERCOM_BUS_BUSY_TIMEOUT_MS 4000`，与已有 `INTERCOM_HEARTBEAT_DEFER_MS 500` 配合使用。
- 在 `intercom.c` 中增加事务型业务状态：呼叫、设房号、读房号、读监控状态等业务开始时进入 busy，收到完成回包或状态结束后进入 `500ms` 恢复窗口。
- 将 `intercom_event_detect()` 的顺序调整为“先处理接收到的业务帧，再做心跳检查”，减少已到达业务帧前插入心跳的概率。
- 心跳仍然通过底层 `send_can_cmd_encode()` 直接发送，且 defer 期间不再重置心跳时间戳，保证业务结束后约 `500ms` 即可恢复。
- 在分支器 `msg_event.c` 中新增 `intercom_refresh_link_online()`，只要成功解析任意有效主站命令就刷新在线时间；`CMD_HEARTBEAT` 仍保持只接收不回复。
- 收紧静态回归脚本，新增 busy 超时释放、收帧优先于心跳检查、任意有效主站命令刷新在线状态等断言。



## 2026-05-25（主站广播心跳与分支器断线 LED 闪烁）

### 问题描述：

需要在一台大楼机对应多个分支器的拓扑下，实现主站与分支器通信线路断开时，分支器当前常亮的电源 LED 自动改为闪烁；恢复通信后再回到常亮。

### 问题原因：

当前分支器程序只有业务命令的 ACK/重发处理，没有独立的“主站在线/离线”状态检测机制，无法覆盖总线空闲或中途拔线等场景；同时若要求每个分支器都回复心跳，在几十到上百个分支器场景下会造成总线流量随节点数线性增长。

### 解决方法：

采用方案A：由大楼机周期广播心跳命令，所有分支器只接收不回复。分支器本地记录最近一次收到心跳的时间，若超过阈值未收到心跳，则将 `POWER_LED` 从常亮切换为周期闪烁；收到心跳后立即恢复常亮。

### 涉及文件：

- `app_cu_datin/system/src/intercom.h`
- `app_cu_datin/system/src/intercom.c`
- `switch/code/include/kevin_function.h`
- `switch/code/msg_event.c`
- `tests/test_brancher_heartbeat.sh`

### 具体修改：

- 在大厅机和分支器协议头文件中同步新增 `CMD_HEARTBEAT = 0xBA`。
- 在大厅机 `intercom_event_detect()` 中增加周期心跳发送逻辑，默认每 `1000ms` 广播一次心跳。
- 在分支器接收处理 `sys_intercome_check()` 中增加 `CMD_HEARTBEAT` 分支，收到后仅刷新在线状态，不发送 ACK 或其他回复。
- 在分支器中增加基于 `cpu_count` 的离线检测与 LED 状态机：超过 `5000ms` 未收到心跳则进入离线闪烁，`POWER_LED` 每 `500ms` 翻转一次。
- 收到新的心跳后立即将 `POWER_LED` 恢复为常亮状态。
- 新增静态回归脚本 `tests/test_brancher_heartbeat.sh`，用于检查两端命令号一致、分支器不回复心跳，以及离线闪烁逻辑未占用 `TIMER0`。



## 2026-05-22（底部 Logo 语言切换与界面残留修复）

### 问题描述：

底部 `TABA` logo 改为纯图片后，需要由程序根据当前语言动态叠加文字。初始实现中，波斯语 `تابا` 与 `الکترونیک` 间距偏大；在系统设置界面切换语言时，底部 logo 的文字不会立即跟随切换，必须退出页面后才更新；另外在 `calling` 界面中，英语四位房号如 `1234` 无应答后，最右侧会残留一个 `.`。

### 问题原因：

底部 logo 文字坐标对英语和波斯语共用固定布局，导致波斯语排布不够紧凑；系统设置语言切换逻辑只刷新了界面文字和字库，没有重绘底部 logo；`calling` 界面呼叫中和无应答提示使用的文本清除区域不一致，四位房号带省略号时右侧残留未被完全擦除。

### 解决方法：

为底部 logo 保留纯图片背景，并按语言分支分别设置英语和波斯语文字坐标；在系统设置界面切换语言后立即清除底部区域并重绘 logo；在 `calling` 界面增加统一的文本清理区域，呼叫用户、呼叫警卫和无应答三种显示路径都先清理再绘制。

### 涉及文件：

- `app_cu_datin/system/layout/layout_base.c`
- `app_cu_datin/system/layout/layout_system_set.c`
- `app_cu_datin/system/layout/layout_calling.c`
- `app_cu_datin/system/layout/language.h`
- `app_cu_datin/system/layout/language.c`

### 具体修改：

- 在底部 logo 显示函数中增加 `TABA` / `Electronics` 的多语言文字叠加逻辑。
- 调整波斯语底部 logo 的 `تابا` 和 `الکترونیک` 坐标，缩小两者间距。
- 在系统设置语言上下切换分支中，切换语言和重载字库后立即重绘底部 logo。
- 在 `calling` 界面新增统一文本清理区域，修复英语四位房号无应答后右侧 `.` 残留。


## 2026-05-22（波斯语文案调整）

### 问题描述：

波斯语菜单中的部分文案不符合最新要求，包括设置标题、开锁密码标题、恢复出厂文案以及快捷功能栏中的擦除文案。

### 问题原因：

多语言表中仍保留旧版波斯语翻译，未同步为当前确认的目标文案。

### 解决方法：

直接更新波斯语多语言字符串表，将对应条目替换为新的目标翻译。

### 涉及文件：

- `app_cu_datin/system/layout/language.c`

### 具体修改：

- 将 `گذرواژه` / `تنظیم گذرواژه` 对应设置标题修改为 `تنظیمات رمز ورودی`。
- 将 `رمز باز کردن قفل` 对应开锁密码标题修改为 `تنظیمات رمز درب بازکن`。
- 将 `بازنشانی کارخانه` 修改为 `بازگشت به کارخانه`。
- 将快捷功能栏中的 `محو` 修改为 `پاک کردن`。



## 2026-05-21（卡管理房号错误提示修复）

### 问题描述：

在管理房号界面中，当输入非法房号后显示 `Room number error`，继续输入新房号会与错误提示重叠；如果直接退出该界面，再次进入后输入错误房号有时不会再次弹出错误提示。

### 问题原因：

错误状态显示期间，数字输入和删除操作没有被拦截，导致输入内容继续刷新对话框；同时错误提示计数 `card_number_status_count` 在进入/退出界面时未重置，可能错过错误状态的显示触发点。

### 解决方法：

在卡管理界面处于非空闲状态时禁止继续输入或删除房号，并在进入和退出卡管理界面时清零状态计数，保证错误提示每次都能正常显示。

### 涉及文件：

- `app_cu_datin/system/layout/layout_card_manage.c`

### 具体修改：

- 在 `card_manage_input_add_number()` 中增加状态判断，非空闲状态直接返回。
- 在 `card_manage_input_sub_number()` 中增加状态判断，非空闲状态直接返回。
- 在 `layout_card_manage_enter()` 中重置 `card_number_status_count`。
- 在 `layout_card_manage_quit()` 中重置 `card_number_status_count`。



## 2026-05-21

### 问题描述：

录入绑定大量带标签设备信息后，继续录入新房号会导致设备卡死。实测通过预置 255 个已绑定房号后，继续输入 1257，`/app/data/data.ini` 中 `index3` 增加到 256，随后设备卡死或重启后仍无法正常恢复。

### 问题原因：

部分遍历已绑定房号/单元号的循环使用 `unsigned char` 作为下标，同时循环上限来自 `get_int_conf(...)` 的整型配置值。当绑定数量达到 256 时，`unsigned char` 从 255 自增后回绕为 0，导致循环无法结束。

### 解决方法：

将相关循环下标由 `unsigned char` 改为 `int`，避免数量达到 256 后发生回绕死循环。

### 涉及文件：

- `app_cu_datin/system/src/swiping_card.c`
- `app_cu_datin/system/src/user_data.c`
- `app_cu_datin/system/layout/layout_logo.c`
- `app_cu_datin/system/layout/layout_home_id_set.c`
- `app_cu_datin/system/layout/layout_base.h`

### 具体修改：

- 修复 `unit_number_exist()` 中遍历 `UserData.unit_number` 的下标类型。
- 修复 `deleteAllCard()` 中打印单元号列表的下标类型。
- 修复 `printf_user_data()` 中打印房号和单元号列表的下标类型。
- 修复 `home_id_exist()` 中遍历 `UserData.home_id` 的下标类型。
- 版本号由 `v2.1.0_dev` 更新为 `v2.1.1_dev`，便于升级后确认版本。
