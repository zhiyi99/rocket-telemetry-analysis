# 火箭遥测数据分析

用 C++17 和 wxWidgets 实现的离线遥测分析程序。打开 UTF-8 CSV 后，可以按时间或样本顺序查看数值曲线、检查采样记录并复核可疑值。描述统计和 Pearson 相关系数由 OpenTURNS 计算。

## 运行本机已编译的版本

本机已有构建时，双击 `build\run-analysis.cmd`。刚克隆仓库时，请先按下文的 Windows 编译步骤生成程序。本机使用的 OpenTURNS 1.28 预编译 DLL 在中文目录下初始化失败，因此本机启动脚本把该 DLL 放到当前用户的临时目录，再启动程序。源代码和导入的 CSV 可以保存在中文目录中。

程序启动时显示模拟数据。“遥测曲线”页可以切换横轴和纵轴。自动识别到时间列时会默认使用该列，也可以手动选择。横轴选择数值列时，可查看相邻重复值、倒序值和正向间隔的中位数。曲线保持 CSV 行顺序，所选横轴出现重复或倒序时会断开连线。

## 数据质量

- **可疑值标记**。有四条及以上的可用记录时，对测量列分别计算 `IQR = Q3 − Q1`。超出 `Q1 − k×IQR` 到 `Q3 + k×IQR` 的观测值会被标记。默认 `k = 1.5`，也可以切换到 `k = 3`。自动识别的时间列用于采样检查。
- **复核与筛选**。“数据质量”页列出异常值在源 CSV 中的行号、字段、原始值和参考上下限。曲线用橙色标记所选变量的可疑点。默认保留这些观测。勾选“排除可疑行并重算”会在当前分析中排除命中的整行，取消勾选可以恢复。列表始终基于导入后完整的数值记录，便于对照。
- **查看原始采样**。点击一条异常明细，或选中后按“在曲线中查看”，会跳到对应测量曲线，显示该点和前后各最多 5 条完整记录。预览显示原始行号及时间或数据行序号，可在完成复核后回到原来的曲线视图，继续使用当前的筛选设置。
- **缺失值**。勾选“导入时跳过含缺失值的行”后，导入会跳过含空值、`NA`、`N/A`、`NULL` 或 `NaN` 的记录，并单独显示跳过的行数。其他非数值、无穷大和列数错误仍会报告位置。

## 在 Windows 上编译

需要 Visual Studio 2022 的“使用 C++ 的桌面开发”工作负载、CMake 3.27 或更新版本，以及 x64 版 OpenTURNS 和 wxWidgets 3.2 或更新版本。下面的命令使用已安装的 vcpkg，在项目目录中运行。依赖和程序使用相同的 x64 目标架构。 [OpenTURNS 安装文档](https://openturns.github.io/openturns/1.26/install.html)、[wxWidgets Windows 安装文档](https://github.com/wxWidgets/wxWidgets/blob/master/docs/msw/install.md)

```powershell
$vcpkgRoot = 'C:\vcpkg'  # 改成 vcpkg.exe 所在的目录
& "$vcpkgRoot\vcpkg.exe" install openturns:x64-windows wxwidgets:x64-windows
cmake -S . -B build-vcpkg -G 'Visual Studio 17 2022' -A x64 `
  "-DCMAKE_TOOLCHAIN_FILE=$vcpkgRoot/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build-vcpkg --config Release
.\build-vcpkg\Release\OpenTurnsDataAnalysis.exe
```

如果两个库已安装到同一个 CMake 前缀，配置时可以传 `-DCMAKE_PREFIX_PATH=安装前缀`。使用动态库时，从包含依赖 DLL 的环境启动程序。若遇到 OpenTURNS DLL 初始化失败，可将依赖和生成目录设在纯 ASCII 路径下，例如 `C:\dev\ot-build`。

## CSV 格式和结果

用逗号分隔字段，首行写唯一列名，数据行填有限数值。可以把单位写在列名中，程序使用原单位显示。时间列填写数值，通常是相对记录起点的秒或毫秒。支持 UTF-8 BOM 和科学计数法，小数点使用 `.`。默认严格校验缺失值，格式错误会报告 CSV 中的位置。

```csv
时间 (s),高度 (m),设备温度 (°C),电池电压 (V)
0,0,23.0,8.2
1,9,23.1,8.1
2,28,23.3,8.1
3,54,23.5,8.0
```

上面的数据中，相邻采样间隔中位数为 `1` 秒。常量列的样本标准差为 `0`，涉及该列的 Pearson 系数未定义。只有一条数据行时，样本标准差和 Pearson 系数均未定义。

## 代码结构

- `src/csv.cpp` 读取 CSV、校验数据并返回列名和数值行。
- `src/analysis.cpp` 将数据转换为 `OT::Sample`，计算均值、分位数、样本标准差和 Pearson 相关矩阵。 [OpenTURNS Sample 文档](https://openturns.github.io/openturns/1.26/user_manual/_generated/openturns.Sample.html)
- `src/telemetry.cpp` 识别常见时间列名，计算相邻采样间隔和重复、倒序计数。
- `src/outliers.cpp` 使用 OpenTURNS 的四分位数识别可疑值，按原始行生成可独立分析的筛选数据。
- `src/main.cpp` 提供文件选择和结果表格，`src/telemetry_panel.cpp` 提供遥测曲线和坐标轴选择。已有 wxWidgets 项目也可以直接链接 `data_analysis`，用 `read_csv()` 和 `analyze()` 把结果绑定到自己的界面。
