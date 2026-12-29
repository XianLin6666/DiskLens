# DiskLens 技术说明

DiskLens 是使用 C++17 和 Win32 开发的本地磁盘分析工具。用户选择一个目录后，可以查看最大的 100 个文件、重复文件组、按扩展名汇总的逻辑大小和跳过记录，也可以把结果导出为新建的 UTF-8 CSV。

## 代码结构

| 文件 | 职责 |
|---|---|
| [src/scanner.hpp](src/scanner.hpp) | 定义 `File`、`Group`、`Result` 及扫描、格式化和导出接口。 |
| [src/scanner.cpp](src/scanner.cpp) | 遍历目录、汇总文件、筛选并核对重复内容、生成 CSV。 |
| [src/desktop.cpp](src/desktop.cpp) | 实现 Win32 窗口、后台任务、进度与取消、结果列表、文件定位和导出。 |
| [tests/test.cpp](tests/test.cpp) 与 [tests/benchmark.cpp](tests/benchmark.cpp) | 用临时样本验证正确性，用固定数据集测量扫描核心耗时。 |

## 扫描与重复判定

1. `scan` 用 `std::filesystem` 和显式目录栈遍历选定目录，记录普通文件的逻辑长度和修改时间。扩展名用于分组统计，`std::partial_sort` 用于取大文件排行。遇到符号链接、Windows 重解析点或部分不可访问项时，程序把原因写入跳过记录。
2. 文件字节数是查重的第一层筛选。同一份内容大小必然相同，因此可以只在同大小的文件中找候选。空文件计入扫描统计，查重候选采用非空的单硬链接文件。
3. `sample` 对文件首尾各最多 4 KiB 计算 FNV-1a 指纹。`equalBytes` 对同大小、同指纹的候选使用 64 KiB 缓冲逐块核对，全部字节相同才归入一组。示例中的 `similar-a.txt` 和 `similar-b.txt` 同大小且首尾相同，核对中间字节时被排除。首尾指纹相同而内容不同的候选集中时，逐字节比较次数最坏可达平方级。
4. `Group::extra()` 按每组保留一份估算重复量。若一组有三份 100 字节的文件，重复内容估算量就是 200 字节。UI 使用 KiB 等单位显示，CSV 保留字节数。

## 桌面调度与收尾

`startScan` 为一次扫描建立 `Task`，先设置进度定时器，再启动工作线程。只有界面线程操作控件。`worker` 执行 `scan`，并通过原子变量上报阶段与文件数。点击停止会设置取消标记，扫描器在遍历目录、处理候选及读取比对块之前检查这个标记。

界面处理 `WM_TIMER` 时用零超时的 `WaitForSingleObject` 检查线程句柄，定时间隔设为 160 ms。线程退出后，`finishScan` 停止定时器并关闭线程句柄，再读取结果、错误或取消状态。定时器建立失败会直接显示错误，线程启动失败会回收定时器。[Microsoft Learn 的等待函数说明](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject)

文件读流由 C++ 对象管理，目录对话框正常返回时会释放 COM 对象和路径缓冲区。程序退出时释放字体、注销窗口类并完成 COM 清理。窗口类注册成功后，背景画刷由窗口类在注销时释放。[Microsoft Learn 的窗口类说明](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-wndclassw)

## 数据口径与使用边界

- 文件统计和重复量均使用逻辑大小。压缩、分配单元和共享块会影响实际可释放的磁盘空间。
- 查重前后比较文件大小和修改时间。文件被替换或失去访问权限时会记录跳过。目录在扫描期间变化时，汇总和分组属于当次读到的结果，组代表文件失效可能使仍可读取的副本分散到不同组。
- 停止采用协作式取消，阻塞中的读操作返回后才能继续检查。生成大量结果时，界面线程批量填充列表可能短暂影响交互。
- CSV 采用带 BOM 的 UTF-8。文本字段用双引号包裹，字段内的双引号成对写出。通过 `CREATE_NEW` 新建报告文件，报告中的路径为绝对路径。

本机自动测试、用户验收及基准数据见 [Windows 本机验证记录](LOCAL_RESULTS.md)。
