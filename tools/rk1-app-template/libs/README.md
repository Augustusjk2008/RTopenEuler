# libs

把本工程用到的预编译库放在这里，CMake 会自动使用：

- 头文件放在 `libs/include/`（保持原有的子目录，例如 `libs/include/xxx/yyy.h`）；
- 库文件放在 `libs/lib/`（`libxxx.a`、`libxxx.so` 或 `libxxx.so.1`；同名时优先 `.a`）。

这些库必须是为 RK1 编译的：用 RK1 sysroot 包（或 openEuler 22.03 LTS SP3 的 Linux SDK）编译，并用 sysroot 包的
`tools\check-binary.cmd` 检查。用 Arm 编译器默认设置编出的库需要 `GLIBCXX_3.4.29`，在板子上无法加载或链接。

用到 `.so` 时，`debug.ps1` 会把 `libs/lib` 中的 `.so` 一起传到板上程序目录下的 `lib/`，程序从那里加载它们。
