# libs

把自己的预编译库放在这里，`CMakeLists.txt` 会自动使用：

- 头文件放在 `libs/include/`；
- 库文件放在 `libs/lib/`（`libxxx.a` 或 `libxxx.so`；同名时优先 `.a`）。

这些库必须用本工具链包编译（或用 1.0 的 Linux SDK 编译），并用 `tools\check-binary.cmd` 检查。用编译器默认设置编出的库需要 `GLIBCXX_3.4.29`，在 RK1 上无法加载或链接。用到 `.so` 时，还要把它和程序一起放到板子上。
