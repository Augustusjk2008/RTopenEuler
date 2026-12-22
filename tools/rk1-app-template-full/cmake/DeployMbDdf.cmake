# RK1_DEPLOY_MB_DDF 为 ON 时，把 sysroot 包中的 libMB_DDF.so 复制到工程的 libs/lib/，以后就和其他工程库一样：
# 程序到自己所在目录的 lib/ 下找它（cmake/LocalLibraries.cmake），部署时 debug.ps1 把它一起上传。
# 复制出来的文件不必提交，每次编译都会按 sysroot 包更新。
#
# 模板的实时线程直接用 LOG_* 写日志，这要 MB_DDF 1.2.0 或更新版本：更早的版本会让它们等终端、文件和锁。
set(_rk1_mb_ddf_copy "${CMAKE_CURRENT_SOURCE_DIR}/libs/lib/libMB_DDF.so.1")
if(RK1_USE_MB_DDF)
  find_package(MB_DDF 1.2 CONFIG REQUIRED)
endif()
if(RK1_USE_MB_DDF AND RK1_DEPLOY_MB_DDF)
  get_target_property(_rk1_mb_ddf MB_DDF::MB_DDF LOCATION)
  configure_file("${_rk1_mb_ddf}" "${_rk1_mb_ddf_copy}" COPYONLY)
elseif(EXISTS "${_rk1_mb_ddf_copy}")
  file(REMOVE "${_rk1_mb_ddf_copy}")
endif()
