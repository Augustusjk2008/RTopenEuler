# 本机设置示例：复制为 project.local.psd1 后修改。只需写与 project.config.psd1 不同的项，
# 其余沿用共用配置。project.local.psd1 不要提交（.gitignore 已排除）。
@{
    SchemaVersion = 1

    Build = @{
        # Sysroot = 'D:\tc\rk1-sysroot'
        # ToolchainBin = 'D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1\bin'
        # MakePath = 'D:\Qt\Qt5.15.2\Tools\mingw810_64\bin\mingw32-make.exe'
        Jobs = 0
    }

    Debug = @{
        # 本机连接的板子与共用配置不同时改这里。
        RemoteHost = '192.168.137.100'
    }
}
