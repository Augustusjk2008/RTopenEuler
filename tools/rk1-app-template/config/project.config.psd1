# 工程共用配置（随工程提交）。本机的个别设置写在 project.local.psd1 中（由 project.local.example.psd1 复制），
# 它覆盖本文件中的同名项，不提交。优先级：命令行参数 > 环境变量 > project.local.psd1 > 本文件 > 自动查找。
@{
    SchemaVersion = 1

    Project = @{
        # 程序名：字母、数字、下划线开头，之后可含 . _ -
        Name = 'rk1_app'
    }

    Build = @{
        # 留空表示自动查找。
        # Sysroot：RK1 sysroot 包所在目录（含 rk1-toolchain.cmake 的那一层，例如 D:\tc\rk1-sysroot）。
        #          留空时用 sysroot 包的 setup.cmd 设置的用户环境变量 RK1_SYSROOT。
        Sysroot = ''
        # ToolchainBin：Arm GNU Toolchain 11.3.rel1 的 bin 目录（或安装目录）。留空时从 PATH 查找。
        ToolchainBin = ''
        # MakePath：留空时用 sysroot 包自带的 ninja.exe；也可以写 make.exe 的完整路径，
        #           例如 Qt 的 D:\Qt\Qt5.15.2\Tools\mingw810_64\bin\mingw32-make.exe。
        MakePath = ''
        # 并行编译数，0 表示本机处理器数。
        Jobs = 0
    }

    Debug = @{
        # 板子地址、登录用户，程序放在板上的目录（绝对路径，不能是 /）。
        RemoteHost = '192.168.137.100'
        RemoteUser = 'root'
        RemoteDir = '/data/app'
        # 板上 gdbserver 监听的端口。
        RemoteGdbPort = 2345
        # VS Code 中调试配置的名字（.vscode\launch.json 由 build.ps1、debug.ps1 按本配置生成）。
        LaunchConfigurationName = 'RK1 远程调试'
        # 部署前把板子时间设为本机时间（$true 或 $false），便于看日志。可以不写，默认 $true。
        SyncTime = $true
    }
}
