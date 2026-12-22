# 使用 sysroot 包中的 MB_DDF 1.2.0：ON 或 OFF。
# 打开后 CMake 加入 MB_DDF 的头文件和库，并为代码定义 RK1_MB_DDF_ENABLED（src/main.cpp 中的 MB_DDF 自检据此编入）；
# 只在代码中写 #define 不够。板子上要先用 mb_ddf 包的 install.sh 安装 MB_DDF。
set(RK1_USE_MB_DDF OFF)

# 额外链接的库，用分号分隔：sysroot 中的库写库名（如 "m;dl"），其他库写完整路径。
# 工程自己的 libs/lib 中的库会自动链接，不必写在这里。
set(RK1_USER_LINK_LIBRARIES "")
