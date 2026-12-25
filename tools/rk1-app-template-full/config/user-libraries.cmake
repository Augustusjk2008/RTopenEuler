# 使用 sysroot 包中的 MB_DDF 1.2.1：ON 或 OFF。本模板的代码都用到它，保持 ON。
set(RK1_USE_MB_DDF ON)

# 板子上的 MB_DDF 从哪里来：
#   ON   随程序一起传到板上程序目录的 lib/，板子上不必另外安装；
#   OFF  用板子上已经安装的那一份（mb_ddf 包的 install.sh），要 1.2.0 或更新版本。
# 同一块板子上互相通信的程序，要用同一版本的 MB_DDF。
set(RK1_DEPLOY_MB_DDF ON)
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/DeployMbDdf.cmake")

# 额外链接的库，用分号分隔：sysroot 中的库写库名（如 "m;dl"），其他库写完整路径。
# 工程自己的 libs/lib 中的库会自动链接，不必写在这里。
set(RK1_USER_LINK_LIBRARIES "")
